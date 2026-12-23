/* One owner of the K15 station. Only fd 0 connects to the UI. Keep the
 * supplicant control socket, credentials and DHCP client private to wlan0. */
#include "wlan.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RUN "/run/ky50-wlan"
#define LEASE "/tmp/ky50-ui/wifi/lease.sh"
struct profile {struct wlan_ap ap; char psk[65];};
static struct profile saved,target;
static struct wlan_status view,previous;
static pid_t supplicant,dhcp;
static int ctrl=-1,events=-1,joining,network=-1,dirty;
static int64_t scan_deadline,join_deadline,next_poll;
static volatile sig_atomic_t stopped;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return 1000LL*t.tv_sec+t.tv_nsec/1000000;
}

static void hex_encode(char *out,const unsigned char *in,size_t n)
{
    const char digits[]="0123456789abcdef";
    for(size_t i=0;i<n;i++) {
        *out++=digits[in[i]>>4];
        *out++=digits[in[i]&15];
    }
    *out=0;
}
static int digit(char c)
{
    if(c>='0' && c<='9')return c-'0';
    if(c>='a' && c<='f')return c-'a'+10;
    if(c>='A' && c<='F')return c-'A'+10;
    return -1;
}
static int unhex(unsigned char *out,const char *text)
{
    size_t n=strnlen(text,65);
    if(!n || n>64 || n%2)return -1;
    for(size_t i=0;i<n;i+=2) {
        int a=digit(text[i]),b=digit(text[i+1]);
        if(a<0 || b<0)return -1;
        out[i/2]=(a<<4)|b;
    }
    return (int)n/2;
}

/* No control bytes, truncated UTF-8 or untrusted formatting in LVGL. */
static void label(char *out,const unsigned char *p,int len)
{
    for(int i=0;i<len;) {
        unsigned char c=p[i];
        int n=c<128?1:c>=194 && c<=223?2:c>=224 && c<=239?3:c>=240 && c<=244?4:0;
        int valid=n && i+n<=len && c>=32 && c!=127;
        for(int j=1;valid && j<n;j++)valid=(p[i+j]&192)==128;
        if(valid && n>1)valid=!(c==224 && p[i+1]<160) && !(c==237 && p[i+1]>=160)
            && !(c==240 && p[i+1]<144) && !(c==244 && p[i+1]>=144);
        if(!valid) { *out++='?';i++;continue; }
        memcpy(out,p+i,n);out+=n;i+=n;
    }
    *out=0;
}
static int decode_ssid(struct wlan_ap *ap,const char *s)
{
    unsigned char raw[32];
    int len=0;
    while(*s) {
        if(len==32)return -1;
        unsigned char c=*s++;
        if(c=='\\') {
            if(!*s)return -1;
            c=*s++;
            if(c=='x') {
                if(digit(s[0])<0 || digit(s[1])<0)return -1;
                c=(digit(s[0])<<4)|digit(s[1]);s+=2;
            } else if(c=='n')c='\n';
            else if(c=='r')c='\r';
            else if(c=='t')c='\t';
            else if(c=='e')c=27;
            else if(c!='\\' && c!='"')return -1;
        }
        raw[len++]=c;
    }
    if(!len || !memcmp(raw,(unsigned char[32]){0},len))return -1;
    hex_encode(ap->hex,raw,len);
    label(ap->name,raw,len);
    return 0;
}

static int same(const struct wlan_ap *a,const struct wlan_ap *b)
{
    return a->hex[0] && !strcmp(a->hex,b->hex) && a->security==b->security;
}
static void parse_scan(char *buf)
{
    view.count=0;
    while(buf) {
        char *row=strsep(&buf,"\n");
        if(!buf)break; /* Truncated reply. */
        char *bssid=strsep(&row,"\t");
        char *freq=strsep(&row,"\t"), *signal=strsep(&row,"\t"), *flags=strsep(&row,"\t");
        if(!row || strlen(bssid)!=17 || !strstr(flags,"[ESS]") || atoi(freq)>2500)continue;
        struct wlan_ap ap={.dbm=atoi(signal)};
        if(decode_ssid(&ap,row))continue;
        if(strstr(flags,"PSK"))ap.security=WLAN_PSK;
        else if(strstr(flags,"WPA") || strstr(flags,"WEP") || strstr(flags,"RSN") ||
                strstr(flags,"OWE") || strstr(flags,"SAE") || strstr(flags,"EAP") ||
                strstr(flags,"WAPI") || strstr(flags,"DPP"))ap.security=WLAN_OTHER;
        int i=0;
        while(i<view.count && !same(&view.ap[i],&ap))i++;
        if(i<view.count && ap.dbm<=view.ap[i].dbm)continue;
        if(i==view.count && view.count<WLAN_MAX)view.count++;
        else if(i==WLAN_MAX) {
            if(ap.dbm<=view.ap[i-1].dbm)continue;
            i--;
        }
        while(i>0 && view.ap[i-1].dbm<ap.dbm) {view.ap[i]=view.ap[i-1];i--;}
        view.ap[i]=ap;
    }
}

/* The derived key is as sensitive as a password. Only keep the last
 * successful profile, never the text entered on the screen. */
static int make_profile(struct profile *p,const struct wlan_request *r)
{
    unsigned char raw[32],key[32];
    int len=unhex(raw,r->ap.hex);
    if(len<1)return -1;
    *p=(struct profile){.ap=r->ap};
    label(p->ap.name,raw,len);
    if(r->ap.security==WLAN_OPEN)return 0;
    if(r->ap.security!=WLAN_PSK || !wlan_valid_pass(r->pass))return -1;
    if(strlen(r->pass)==64)memcpy(p->psk,r->pass,65);
    else {
        if(PKCS5_PBKDF2_HMAC_SHA1(r->pass,-1,raw,len,4096,sizeof(key),key)!=1)return -1;
        hex_encode(p->psk,key,32);
        OPENSSL_cleanse(key,sizeof(key));
    }
    return 0;
}
static int load_profile(struct profile *p)
{
    int fd=open(WLAN_FILE,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return -1;
    unsigned char raw[32],key[32];
    struct stat st;
    char text[132]={0};
    ssize_t len=read(fd,text,sizeof(text)-1);
    int ok=len>0 && !fstat(fd,&st) && S_ISREG(st.st_mode) && !(st.st_mode&077) &&
        st.st_size==len && !memchr(text,0,len);
    close(fd);
    char *end=text,*name=strsep(&end,"\n"),*psk=strsep(&end,"\n");
    int n=unhex(raw,name);
    if(ok && n>0 && end && !*end && (!*psk || unhex(key,psk)==32)) {
        *p=(struct profile){0};
        label(p->ap.name,raw,n);hex_encode(p->ap.hex,raw,n);
        if(*psk) {p->ap.security=WLAN_PSK;hex_encode(p->psk,key,32);}
    } else ok=0;
    OPENSSL_cleanse(text,sizeof(text));OPENSSL_cleanse(key,sizeof(key));
    return ok?0:-1;
}
static int store_profile(const struct profile *p)
{
    if(mkdir(WLAN_DIR,0700) && errno!=EEXIST)return -1;
    char tmp[]=WLAN_FILE ".XXXXXX";
    int fd=mkstemp(tmp);
    if(fd<0)return -1;
    int rc=dprintf(fd,"%s\n%s\n",p->ap.hex,p->psk)<0 || fsync(fd);
    if(close(fd) || rc || rename(tmp,WLAN_FILE)) {unlink(tmp);return -1;}
    return 0;
}

static pid_t run(char *const args[])
{
    pid_t parent=getpid(),pid=fork();
    if(pid<0)return 0;
    if(!pid) {
        if(prctl(PR_SET_PDEATHSIG,SIGTERM) || getppid()!=parent)_exit(1);
        int fd=open("/dev/null",O_RDWR);
        if(fd<0)_exit(1);
        for(int i=0;i<3;i++)dup2(fd,i);
        if(fd>2)close(fd);
        execv(args[0],args);
        _exit(127);
    }
    return pid;
}
static int running(pid_t *pid)
{
    if(*pid<=0)return 0;
    pid_t result=waitpid(*pid,NULL,WNOHANG);
    if(!result || (result<0 && errno==EINTR))return 1;
    *pid=0;return 0;
}
static void terminate(pid_t *pid)
{
    if(!running(pid))return;
    kill(*pid,SIGTERM);
    for(int i=0;i<40;i++) {
        if(!running(pid))return;
        usleep(25000);
    }
    kill(*pid,SIGKILL);waitpid(*pid,NULL,0);*pid=0;
}
static int local_socket(const char *path)
{
    int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    struct sockaddr_un a={.sun_family=AF_UNIX};
    strcpy(a.sun_path,path);unlink(path);
    if(bind(fd,(struct sockaddr *)&a,sizeof(a)))goto fail;
    strcpy(a.sun_path,RUN "/wlan0");
    if(!connect(fd,(struct sockaddr *)&a,sizeof(a)))return fd;
fail:
    close(fd);unlink(path);return -1;
}
static int query(int fd,const char *command,char *reply,size_t cap)
{
    if(send(fd,command,strlen(command),MSG_DONTWAIT)<0)return -1;
    struct pollfd p={fd,POLLIN,0};
    if(poll(&p,1,1200)<=0)return -1;
    ssize_t n=recv(fd,reply,cap-1,MSG_DONTWAIT);
    if(n<0)return -1;
    reply[n]=0;
    return !strncmp(reply,"FAIL",4) || !strncmp(reply,"UNKNOWN COMMAND",15)?-1:0;
}
static int command(const char *fmt,...)
{
    va_list ap;char buf[180],reply[64];
    va_start(ap,fmt);
    int n=vsnprintf(buf,sizeof(buf),fmt,ap);
    va_end(ap);
    int rc=n<0 || n>=(int)sizeof(buf) || query(ctrl,buf,reply,sizeof(reply)) || strncmp(reply,"OK",2);
    OPENSSL_cleanse(buf,sizeof(buf));
    return rc?-1:0;
}
static void stop_lease(void)
{
    if(dhcp || view.ip[0] || !access(RUN "/bound",F_OK)) {
        terminate(&dhcp);
        char *args[]={LEASE,"cleanup",NULL};
        pid_t pid=run(args);
        if(pid)while(waitpid(pid,NULL,0)<0 && errno==EINTR) {}
    }
    view.ip[0]=0;
}
static int lease_ip(void)
{
    if(access(RUN "/bound",F_OK))return 0;
    struct ifreq req={.ifr_name="wlan0"};
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if(fd<0)return 0;
    int rc=ioctl(fd,SIOCGIFADDR,&req);
    close(fd);
    struct sockaddr_in *a=(struct sockaddr_in *)&req.ifr_addr;
    return !rc && a->sin_addr.s_addr && inet_ntop(AF_INET,&a->sin_addr,view.ip,sizeof(view.ip));
}
static void disconnect_station(void)
{
    stop_lease();
    if(ctrl>=0 && network>=0) {
        command("DISCONNECT");
        command("REMOVE_NETWORK all");
    }
    network=-1;joining=0;view.phase=WLAN_IDLE;
    view.current=(struct wlan_ap){0};
    OPENSSL_cleanse(&target,sizeof(target));
}
static void join(const struct profile *p,int manual)
{
    disconnect_station();
    char id[32];
    if(query(ctrl,"ADD_NETWORK",id,sizeof(id)) || digit(id[0])<0)goto fail;
    network=atoi(id);
    if(command("SET_NETWORK %d ssid %s",network,p->ap.hex) ||
       command("SET_NETWORK %d key_mgmt %s",network,p->psk[0]?"WPA-PSK":"NONE") ||
       (p->psk[0] && command("SET_NETWORK %d psk %s",network,p->psk)) ||
       command("SELECT_NETWORK %d",network))goto fail;
    target=*p;view.current=p->ap;
    joining=manual;view.phase=manual?WLAN_ASSOC:WLAN_RETRY;
    join_deadline=now_ms()+22000;next_poll=0;
    return;
fail:
    disconnect_station();view.error=WLAN_SERVICE;
}
static void failed(enum wlan_error error)
{
    disconnect_station();
    view.error=error;
    if(saved.ap.hex[0])join(&saved,0);
}
static void scan_results(void)
{
    char reply[8192];
    if(query(ctrl,"SCAN_RESULTS",reply,sizeof(reply)))view.error=WLAN_SCAN_FAIL;
    else parse_scan(reply);
    view.scanning=0;
}
static void handle_event(void)
{
    char buf[1024];
    ssize_t n;
    while((n=recv(events,buf,sizeof(buf)-1,MSG_DONTWAIT))>0) {
        buf[n]=0;
        char *msg=strchr(buf,'>');
        if(!msg)continue;
        msg++;
        if(!strncmp(msg,"CTRL-EVENT-SCAN-RESULTS",23) && view.scanning)scan_results();
        else if(!strncmp(msg,"CTRL-EVENT-SSID-TEMP-DISABLED ",30) && joining) {
            char prefix[80];
            snprintf(prefix,sizeof(prefix),"CTRL-EVENT-SSID-TEMP-DISABLED id=%d ",network);
            if(!strncmp(msg,prefix,strlen(prefix)))failed(WLAN_AUTH);
        } else if(!strncmp(msg,"CTRL-EVENT-DISCONNECTED",23))next_poll=0;
    }
}
static void update_link(void)
{
    int64_t now=now_ms();
    if(view.scanning && now>=scan_deadline)scan_results();
    if(network<0 || now<next_poll)return;
    next_poll=now+(view.phase==WLAN_ONLINE?1800:500);
    char buf[4096];
    if(query(ctrl,"STATUS",buf,sizeof(buf))) {view.error=WLAN_SERVICE;return;}
    char *line,*rest=buf;
    int up=0,id=-1;
    while((line=strsep(&rest,"\n"))) {
        if(!strcmp(line,"wpa_state=COMPLETED"))up=1;
        else if(!strncmp(line,"id=",3))id=atoi(line+3);
    }
    if(!up || id!=network) {
        stop_lease();
        view.phase=joining?WLAN_ASSOC:WLAN_RETRY;
        if(joining && now>=join_deadline)failed(WLAN_TIMEOUT);
        return;
    }
    if(!running(&dhcp)) {
        stop_lease();
        char *args[]={"/sbin/udhcpc","-f","-R","-i","wlan0","-s",LEASE,
                      "-t","4","-T","2","-A","4",NULL};
        dhcp=run(args);
        if(view.phase!=WLAN_DHCP)join_deadline=now+18000;
    }
    view.phase=WLAN_DHCP;
    if(!dhcp || !lease_ip()) {
        view.ip[0]=0;
        if(now>=join_deadline) {
            if(joining)failed(WLAN_NO_LEASE);
            else view.error=WLAN_NO_LEASE;
        }
        return;
    }
    view.phase=WLAN_ONLINE;
    if(view.error==WLAN_NO_LEASE && same(&target.ap,&saved.ap))view.error=WLAN_OK;
    if(joining) {
        joining=0;
        if(!same(&saved.ap,&target.ap) || strcmp(saved.psk,target.psk)) {
            if(store_profile(&target))view.error=WLAN_SAVE_FAIL;
            else {saved=target;view.saved=saved.ap;}
        }
    }
}
static void request(const struct wlan_request *r)
{
    view.error=WLAN_OK;dirty=1;
    if(r->cmd==WLAN_FORGET) {
        if(unlink(WLAN_FILE) && errno!=ENOENT) {view.error=WLAN_FORGET_FAIL;return;}
        OPENSSL_cleanse(&saved,sizeof(saved));view.saved=saved.ap;
        disconnect_station();return;
    }
    if(r->cmd==WLAN_DISCONNECT) {disconnect_station();return;}
    if(ctrl<0) {view.error=if_nametoindex("wlan0")?WLAN_SERVICE:WLAN_RADIO;return;}
    if(r->cmd==WLAN_SCAN) {
        char reply[64]={0};
        if(query(ctrl,"SCAN",reply,sizeof(reply)) && strncmp(reply,"FAIL-BUSY",9)) {
            view.error=WLAN_SCAN_FAIL;return;
        }
        view.scanning=1;scan_deadline=now_ms()+10000;
    } else if(r->cmd==WLAN_JOIN) {
        struct profile next;
        if(make_profile(&next,r))view.error=WLAN_BAD_KEY;
        else join(&next,1);
        OPENSSL_cleanse(&next,sizeof(next));
    } else if(r->cmd==WLAN_REJOIN && saved.ap.hex[0])join(&saved,1);
}

static void stop_radio(void)
{
    if(ctrl>=0)close(ctrl);
    if(events>=0)close(events);
    ctrl=events=-1;
    terminate(&supplicant);unlink(RUN "/cmd");unlink(RUN "/events");
    view.scanning=0;
}
static int start_radio(void)
{
    if(ctrl>=0)return 0;
    if(!if_nametoindex("wlan0")) {view.error=WLAN_RADIO;return -1;}
    char *args[]={"./wifi/wpa_supplicant","-Dnl80211","-iwlan0","-C" RUN,"-qq",NULL};
    supplicant=run(args);
    for(int i=0;i<60 && running(&supplicant) && !stopped;i++) {
        ctrl=local_socket(RUN "/cmd");
        if(ctrl>=0) {
            events=local_socket(RUN "/events");
            char reply[64]={0};
            if(events>=0 && !query(events,"ATTACH",reply,sizeof(reply)) &&
               !strncmp(reply,"OK",2)) {view.error=WLAN_OK;return 0;}
            break;
        }
        usleep(50000);
    }
    stop_radio();view.error=WLAN_SERVICE;return -1;
}
static void quit(int sig) {(void)sig;stopped=1;}
int main(void)
{
    /* Do not keep inherited camera, decoder, NFS or relay descriptors. */
    DIR *fds=opendir("/proc/self/fd");
    if(!fds)return 1;
    struct dirent *ent;
    while((ent=readdir(fds))) {
        int fd=atoi(ent->d_name);
        if(fd>2 && fd!=dirfd(fds))close(fd);
    }
    closedir(fds);
    umask(077);
    if(mkdir(RUN,0700) && errno!=EEXIST)return 1;
    int lock=open(RUN "/owner",O_CREAT|O_CLOEXEC|O_RDWR,0600);
    if(lock<0 || flock(lock,LOCK_EX|LOCK_NB))return 1;
    signal(SIGINT,quit);signal(SIGTERM,quit);
    setenv("LD_LIBRARY_PATH","/tmp/ky50-ui/wifi:/lib:/usr/lib",1);
    stop_lease();
    int automatic=!load_profile(&saved);
    view.saved=saved.ap;
    int64_t retry=0;
    dirty=1;
    while(!stopped) {
        if(ctrl>=0 && !running(&supplicant)) {
            stop_radio();disconnect_station();
            view.error=WLAN_SERVICE;automatic=saved.ap.hex[0]!=0;
        }
        if(automatic && now_ms()>=retry) {
            if(!start_radio()) {join(&saved,0);automatic=0;}
            retry=now_ms()+4000;
        }
        if(ctrl>=0)update_link();
        if(dirty || memcmp(&view,&previous,sizeof(view))) {
            if(send(0,&view,sizeof(view),MSG_DONTWAIT|MSG_NOSIGNAL)==sizeof(view)) {
                previous=view;dirty=0;
            } else if(errno!=EAGAIN && errno!=EINTR)break;
        }
        struct pollfd fds[2]={{0,POLLIN,0},{events,POLLIN,0}};
        if(poll(fds,2,250)<0 && errno!=EINTR)break;
        if(fds[0].revents&(POLLHUP|POLLERR|POLLNVAL))break;
        if(fds[1].revents&POLLIN)handle_event();
        if(fds[0].revents&POLLIN) {
            struct wlan_request r;
            if(recv(0,&r,sizeof(r),0)!=sizeof(r))break;
            if(r.cmd!=WLAN_SCAN)automatic=0;
            if(r.cmd!=WLAN_FORGET && r.cmd!=WLAN_DISCONNECT)start_radio();
            request(&r);
            OPENSSL_cleanse(&r,sizeof(r));
        }
    }
    stop_lease();stop_radio();
    return 0;
}
