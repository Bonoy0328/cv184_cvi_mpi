#include "sip_config.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const struct sip_config defaults={"192.168.31.57","5060","1001",1,4};

static int digits(const char *s)
{
    return *s && !s[strspn(s,"0123456789")];
}

enum sip_field sip_validate(const struct sip_config *cfg)
{
    struct in_addr addr;
    if(inet_pton(AF_INET,cfg->ip,&addr)!=1)return SIP_IP;
    unsigned first=ntohl(addr.s_addr)>>24;
    if(!first || first>=224)return SIP_IP;
    if(!digits(cfg->port) || atoi(cfg->port)<1 || atoi(cfg->port)>65535)return SIP_REMOTE_PORT;
    if(!digits(cfg->extension))return SIP_EXTENSION;
    return SIP_FIELDS;
}

/* The original one-line sip-peer is still a complete, enabled configuration. */
static int parse(char *text,struct sip_config *cfg)
{
    struct sip_config tmp=defaults;
    char *options=strchr(text,'\n');
    if(options)*options++=0;
    size_t n=strlen(text);
    if(n && text[n-1]=='\r')text[n-1]=0;
    char extra;
    if(sscanf(text,"%23[0123456789]@%15[0123456789.]:%5[0123456789]%c",
              tmp.extension,tmp.ip,tmp.port,&extra)!=3 || sip_validate(&tmp)!=SIP_FIELDS)return -1;
    if(options && *options) {
        char on,level;
        if(sscanf(options,"enabled=%c volume=%c %c",&on,&level,&extra)!=2 ||
           (on!='0' && on!='1') || level<'1' || level>'8')return -1;
        tmp.enabled=on-'0';tmp.volume=level-'0';
    }
    *cfg=tmp;
    return 0;
}

int sip_config_load(const char *dir,struct sip_config *cfg)
{
    *cfg=defaults;
    char text[128],path[512];
    if(snprintf(path,sizeof(path),"%s/sip-peer",dir)>=(int)sizeof(path))return -1;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0) {
        if(errno!=ENOENT)return -1;
        /* A saved setting, especially "off", must survive debug launches. */
        const char *peer=getenv("KY50_SIP_PEER");
        if(!peer)return 0;
        if(strlen(peer)>=sizeof(text))return -1;
        strcpy(text,peer);
    } else {
        struct stat st;
        int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>0 &&
               st.st_size<(off_t)sizeof(text) && read(fd,text,sizeof(text))==st.st_size;
        close(fd);
        if(!ok || memchr(text,0,st.st_size))return -1;
        text[st.st_size]=0;
    }
    return parse(text,cfg);
}

int sip_config_save(const char *dir,const struct sip_config *cfg)
{
    if(sip_validate(cfg)!=SIP_FIELDS || (unsigned)cfg->enabled>1 ||
       cfg->volume<1 || cfg->volume>8)return -1;
    if(mkdir(dir,0755) && errno!=EEXIST)return -1;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return -1;
    int fd=openat(d,"sip-peer.tmp",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);
    int rc=-1;
    if(fd>=0) {
        int ok=dprintf(fd,"%s@%s:%s\nenabled=%d volume=%d\n",cfg->extension,cfg->ip,
                       cfg->port,cfg->enabled,cfg->volume)>0 && !fsync(fd);
        if(close(fd))ok=0;
        if(ok && !renameat(d,"sip-peer.tmp",d,"sip-peer") && !fsync(d))rc=0;
        if(rc)unlinkat(d,"sip-peer.tmp",0);
    }
    close(d);
    return rc;
}
