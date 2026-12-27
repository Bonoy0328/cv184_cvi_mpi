/* Outbound direct SIP only. The connected UDP sockets pin signalling and
 * media to the configured peer. There is no incoming call or relay command. */
#define _GNU_SOURCE
#include "intercom.h"
#include "sip_config.h"
#include "call_media.h"
#include "../ky50_audio/ky50_stream.h"
#include <arpa/inet.h>
#include <errno.h>
#include <sys/random.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { SIP_PORT=5060, AUDIO_PORT=24000, VIDEO_PORT=24002 };
struct dialog {
    int fd,offer_video;
    char local[16],ip[16],user[24],uri[80],target[192];
    char id[64],tag[20],branch[40],to[256],remote_tag[96];
    struct sockaddr_in peer;
    struct call_media media;
};
static struct dialog call;
static pthread_t thread;
static int started;
static atomic_int state,cancelled;
static atomic_uint seconds;

static uint64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}

static enum call_state destination(const char *dir,struct dialog *d)
{
    struct sip_config cfg;
    if(sip_config_load(dir,&cfg))return CALL_CONFIG;
    atomic_store(&d->media.level,cfg.volume);
    if(!cfg.enabled)return CALL_DISABLED;
    strcpy(d->ip,cfg.ip);
    strcpy(d->user,cfg.extension);
    int port=atoi(cfg.port);
    if(inet_pton(AF_INET,d->ip,&d->peer.sin_addr)!=1)return CALL_CONFIG;
    d->peer.sin_family=AF_INET;
    d->peer.sin_port=htons(port);
    snprintf(d->uri,sizeof(d->uri),"sip:%s@%s:%d",d->user,d->ip,port);
    strcpy(d->target,d->uri);
    return CALL_DIALING;
}

static int udp(int port)
{
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(fd>=0&&bind(fd,(struct sockaddr *)&addr,sizeof(addr))) { close(fd);return -1; }
    return fd;
}

static int prepare(struct dialog *d)
{
    struct sockaddr_in addr;
    socklen_t len=sizeof(addr);
    uint32_t ids[10];
    if(getrandom(ids,sizeof(ids),GRND_NONBLOCK)!=sizeof(ids))return -1;
    d->fd=udp(SIP_PORT);
    if(d->fd<0||connect(d->fd,(struct sockaddr *)&d->peer,sizeof(d->peer))||
       getsockname(d->fd,(struct sockaddr *)&addr,&len)||
       !inet_ntop(AF_INET,&addr.sin_addr,d->local,sizeof(d->local)))return -1;
    snprintf(d->tag,sizeof(d->tag),"%08x%08x",ids[0],ids[1]);
    snprintf(d->id,sizeof(d->id),"%08x%08x%08x@%s",ids[2],ids[3],ids[4],d->local);
    snprintf(d->branch,sizeof(d->branch),"z9hG4bK%08x%08x",ids[5],ids[6]);
    d->media.audio=(struct rtp_session){.fd=udp(AUDIO_PORT),.seq=ids[7],.ssrc=ids[8],.ts=ids[9]};
    if(d->offer_video)
        d->media.video=(struct rtp_session){.fd=udp(VIDEO_PORT),.pt=96,.seq=ids[7]>>16,.ssrc=ids[6],.ts=ids[5]};
    return d->media.audio.fd<0||(d->offer_video&&d->media.video.fd<0)?-1:0;
}

static int transmit(struct dialog *d,const char *buf,int n,size_t limit)
{
    return n>0&&(size_t)n<limit&&send(d->fd,buf,n,MSG_NOSIGNAL)==n?0:-1;
}

static int request(struct dialog *d,const char *method,int established)
{
    char body[760]="",msg[2048],to[256];
    if(!strcmp(method,"INVITE")) {
        snprintf(body,sizeof(body),
            "v=0\r\no=ky50 %u 1 IN IP4 %s\r\ns=KY50\r\nc=IN IP4 %s\r\nt=0 0\r\n"
            "m=audio %d RTP/AVP 8 0\r\na=rtpmap:8 PCMA/8000\r\na=rtpmap:0 PCMU/8000\r\n"
            "a=ptime:20\r\na=sendrecv\r\n%s",d->media.audio.ssrc,d->local,d->local,AUDIO_PORT,
            d->offer_video?"m=video 24002 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n"
            "a=fmtp:96 packetization-mode=1;profile-level-id=42e01f;level-asymmetry-allowed=1\r\na=sendonly\r\n":"");
    }
    if(d->to[0]&&strcmp(method,"CANCEL"))strcpy(to,d->to);
    else snprintf(to,sizeof(to),"<%s>",d->uri);
    int bye=!strcmp(method,"BYE");
    int n=snprintf(msg,sizeof(msg),
        "%s %s SIP/2.0\r\nVia: SIP/2.0/UDP %s:%d;branch=%s%s;rport\r\nMax-Forwards: 70\r\n"
        "From: <sip:ky50@%s>;tag=%s\r\nTo: %s\r\nCall-ID: %s\r\nCSeq: %d %s\r\n"
        "Contact: <sip:ky50@%s:%d>\r\n%sContent-Length: %zu\r\n\r\n%s",
        method,established?d->target:d->uri,d->local,SIP_PORT,d->branch,bye?"bye":established?"ack":"",
        d->local,d->tag,to,d->id,bye?2:1,method,d->local,SIP_PORT,
        body[0]?"Content-Type: application/sdp\r\n":"",strlen(body),body);
    return transmit(d,msg,n,sizeof(msg));
}

/* Parse bounded datagrams in-place. Never use SDP to redirect RTP to
 * another machine. A rejected video m-line allows a voice-only call. */
static int media_connect(struct dialog *d,char *body)
{
    int audio=0,video=0,pt=-1,section=0,mode=0,h264=0,connection=0;
    char *save=NULL;
    for(char *s=strtok_r(body,"\r\n",&save);s;s=strtok_r(NULL,"\r\n",&save)) {
        if(!strncmp(s,"c=",2)) {
            if(strncmp(s,"c=IN IP4 ",9)||strcmp(s+9,d->ip))return -1;
            connection=1;
        } else if(!strncmp(s,"m=",2)) {
            char type[16];
            int port=0,off=0;
            section=0;
            if(sscanf(s,"m=%15s %5d RTP/AVP %n",type,&port,&off)!=2||!off||port<1||port>65535)continue;
            char *list=NULL;
            for(char *p=strtok_r(s+off," \t",&list);p;p=strtok_r(NULL," \t",&list)) {
                if(!strcmp(type,"audio")&&pt<0&&(!strcmp(p,"0")||!strcmp(p,"8"))) {
                    audio=port;pt=p[0]-'0';section=1;
                }
                if(d->offer_video&&!strcmp(type,"video")&&!strcmp(p,"96")){video=port;section=2;}
            }
        } else if(!strcmp(s,"a=inactive")||!strcmp(s,"a=sendonly")||(!strcmp(s,"a=recvonly")&&section==1)) {
            if(section==1||!section)return -1;
            video=0;
        } else if(section==2) {
            if(!strcasecmp(s,"a=rtpmap:96 H264/90000"))h264=1;
            if(!strncmp(s,"a=fmtp:96 ",10)&&strstr(s,"packetization-mode=1"))mode=1;
        }
    }
    if(!connection||!audio||(video&&(!h264||!mode)))return -1;
    struct sockaddr_in target=d->peer;
    target.sin_port=htons(audio);
    d->media.audio.pt=pt;
    if(connect(d->media.audio.fd,(struct sockaddr *)&target,sizeof(target)))return -1;
    if(!video)return 0;
    target.sin_port=htons(video);
    return connect(d->media.video.fd,(struct sockaddr *)&target,sizeof(target))?-1:1;
}

struct message {
    char *via,*from,*to,*id,*seq,*body,*contact,*type;
    int status;
};
static int has_tag(const char *field,const char *tag)
{
    const char *s=strstr(field,";tag=");
    if(!s||!*tag)return 0;
    size_t len=strcspn(s+5,"; \t");
    return strlen(tag)==len&&!strncmp(s+5,tag,len);
}
static int parse(char *s,struct message *m,struct dialog *d)
{
    char *end=strstr(s,"\r\n\r\n");
    if(!end)return -1;
    *end=0;m->body=end+4;
    char *rest=NULL;
    char *line=strtok_r(s,"\r\n",&rest);
    if(!line)return -1;
    if(!strncmp(line,"BYE sip:",8))m->status=0;
    else if(sscanf(line,"SIP/2.0 %3d",&m->status)!=1||m->status<100||m->status>699)return -1;
    while((line=strtok_r(NULL,"\r\n",&rest))) {
        char *p=strchr(line,':');
        if(!p)return -1;
        *p++=0;
        p+=strspn(p," \t");
        if(!strcasecmp(line,"Via")&&!m->via)m->via=p;
        else if(!strcasecmp(line,"From"))m->from=p;
        else if(!strcasecmp(line,"To"))m->to=p;
        else if(!strcasecmp(line,"Call-ID"))m->id=p;
        else if(!strcasecmp(line,"CSeq"))m->seq=p;
        else if(!strcasecmp(line,"Contact"))m->contact=p;
        else if(!strcasecmp(line,"Content-Type"))m->type=p;
        else if(!strcasecmp(line,"Content-Length")) {
            char *tail;
            if(strtoul(p,&tail,10)!=strlen(m->body)||tail==p||*tail)return -1;
        }
    }
    if(!m->id||strcmp(m->id,d->id)||!m->via||!m->seq||!m->from||!m->to||
       strlen(m->to)>=sizeof(d->to))return -1;
    if(!m->status) {
        unsigned seq;
        char method[8];
        return has_tag(m->from,d->remote_tag)&&has_tag(m->to,d->tag)&&
            sscanf(m->seq,"%9u %7s",&seq,method)==2&&!strcmp(method,"BYE")?0:-1;
    }
    if(!has_tag(m->from,d->tag)||!strstr(m->via,d->branch))return -1;
    return 0;
}

static void respond_bye(struct dialog *d,struct message *m)
{
    char reply[3072];
    int n=snprintf(reply,sizeof(reply),"SIP/2.0 200 OK\r\nVia: %s\r\nFrom: %s\r\nTo: %s\r\n"
                   "Call-ID: %s\r\nCSeq: %s\r\nContent-Length: 0\r\n\r\n",
                   m->via,m->from,m->to,m->id,m->seq);
    transmit(d,reply,n,sizeof(reply));
}

static int remote_target(struct dialog *d,const struct message *m)
{
    char *tag=strstr(m->to,";tag=");
    if(!tag)return -1;
    tag+=5;
    size_t n=strcspn(tag,"; \t");
    if(!n||n>=sizeof(d->remote_tag))return -1;
    memcpy(d->remote_tag,tag,n);
    d->remote_tag[n]=0;
    strcpy(d->to,m->to);
    const char *s=m->contact?strstr(m->contact,"sip:"):NULL;
    if(s) {
        n=strcspn(s,"> \t,");
        if(n<sizeof(d->target)) {
            memcpy(d->target,s,n);
            d->target[n]=0;
        }
    }
    return 0;
}

static enum call_state session(struct dialog *d)
{
    pthread_t sound,video;
    int have_sound=0,have_video=0,up=0,provisional=0,ending=0,bye=0;
    struct call_media *m=&d->media;
    uint64_t begin=now_ms(),deadline=begin+30000,next=begin+500;
    int retry=500;
    enum call_state result=CALL_ENDED;
    if(prepare(d)||request(d,"INVITE",0))return CALL_NETWORK;
    printf("SIP INVITE sent video=%d\n",d->offer_video);
    for(;;) {
        uint64_t now=now_ms();
        if(up)atomic_store(&seconds,(unsigned)((now-begin)/1000));
        if(!ending&&(atomic_load(&cancelled)||now>=deadline||atomic_load(&m->failed))) {
            int fail=atomic_load(&m->failed);
            if(fail)result=fail==2?CALL_NETWORK:CALL_MEDIA;
            else if(!up&&now>=deadline)result=CALL_TIMEOUT;
            atomic_store(&state,CALL_ENDING);
            atomic_store(&m->stop,1);
            ending=1;bye=up;
            if(!provisional&&!up)break;
            request(d,bye?"BYE":"CANCEL",up);
            deadline=now+1800;next=now+500;retry=500;
        }
        if(ending&&now>=deadline)break;
        if(now>=next&&(ending||(!provisional&&!up))) {
            request(d,ending?(bye?"BYE":"CANCEL"):"INVITE",up);
            if(retry<4000)retry*=2;
            next=now+retry;
        }
        struct pollfd pollfd={d->fd,POLLIN,0};
        int rc=poll(&pollfd,1,40);
        if(!rc||(rc<0&&errno==EINTR))continue;
        if(rc<0||!(pollfd.revents&POLLIN)){if(!ending)result=CALL_NETWORK;break;}
        char packet[8192];
        ssize_t n=recv(d->fd,packet,sizeof(packet),MSG_TRUNC);
        if(n<=0||n>=(ssize_t)sizeof(packet)||memchr(packet,0,n))continue;
        packet[n]=0;
        struct message msg={0};
        if(parse(packet,&msg,d))continue;
        if(!msg.status) {
            if(up){atomic_store(&m->stop,1);respond_bye(d,&msg);break;}
            continue;
        }
        if(bye&&!strcmp(msg.seq,"2 BYE")&&msg.status>=200)break;
        if(strcmp(msg.seq,"1 INVITE"))continue;
        if(msg.status<200) {
            provisional=1;
            if(msg.status>=180&&!up&&!ending)atomic_store(&state,CALL_RINGING);
            continue;
        }
        if(up) {
            if(msg.status<300&&has_tag(msg.to,d->remote_tag))request(d,"ACK",1);
            continue;
        }
        printf("SIP final status=%d\n",msg.status);
        if(msg.status>=300) {
            strcpy(d->to,msg.to);
            request(d,"ACK",0);
            if(!ending)result=msg.status==486||msg.status==600?CALL_BUSY:CALL_DECLINED;
            break;
        }
        if(remote_target(d,&msg))continue;
        up=1;
        request(d,"ACK",1);
        if(ending) { bye=1;request(d,"BYE",1);continue; }
        begin=now_ms();deadline=begin+1000*KY50_CALL_SECONDS;
        int av=msg.type&&!strncasecmp(msg.type,"application/sdp",15)?media_connect(d,msg.body):-1;
        if(av<0||atomic_load(&cancelled)) {
            if(av<0)atomic_store(&m->failed,1);
            continue;
        }
        have_sound=!pthread_create(&sound,NULL,call_sound,m);
        if(av&&have_sound)have_video=!pthread_create(&video,NULL,call_video,m);
        if(!have_sound||(av&&!have_video))atomic_store(&m->failed,1);
        else atomic_store(&state,av?CALL_ACTIVE:CALL_AUDIO);
    }
    atomic_store(&m->stop,1);
    if(have_sound)pthread_join(sound,NULL);
    if(have_video)pthread_join(video,NULL);
    return result;
}
static void *worker(void *arg)
{
    struct dialog *d=arg;
    enum call_state result=session(d);
    if(d->fd>=0)close(d->fd);
    if(d->media.audio.fd>=0)close(d->media.audio.fd);
    if(d->media.video.fd>=0)close(d->media.video.fd);
    printf("SIP finished state=%d seconds=%u\n",result,atomic_load(&seconds));
    atomic_store(&state,result);
    return NULL;
}

/* All entry points below are called on the UI thread. */
void call_stop(void)
{
    atomic_store(&cancelled,1);
    atomic_store(&call.media.stop,1);
}
void call_close(void)
{
    call_stop();
    if(started)pthread_join(thread,NULL);
    started=0;
}
void call_start(const char *dir,int offer_video)
{
    if(started&&atomic_load(&state)<CALL_ENDED)return;
    call_close();
    memset(&call,0,sizeof(call));
    call.fd=call.media.audio.fd=call.media.video.fd=-1;
    call.offer_video=offer_video;
    atomic_init(&call.media.level,4);
    atomic_init(&call.media.stop,0);
    atomic_init(&call.media.failed,0);
    atomic_init(&call.media.mute,0);
    atomic_store(&seconds,0);
    atomic_store(&cancelled,0);
    enum call_state next=destination(dir,&call);
    atomic_store(&state,next);
    if(next!=CALL_DIALING)return;
    started=!pthread_create(&thread,NULL,worker,&call);
    if(!started)atomic_store(&state,CALL_UNAVAILABLE);
}
void call_control(int mute,int delta)
{
    if(mute)atomic_fetch_xor(&call.media.mute,1);
    int level=atomic_load(&call.media.level)+delta;
    if(level>=1&&level<=8)atomic_store(&call.media.level,level);
}
struct call_view call_status(void)
{
    return (struct call_view){atomic_load(&state),atomic_load(&seconds),
                              atomic_load(&call.media.mute),atomic_load(&call.media.level)};
}
