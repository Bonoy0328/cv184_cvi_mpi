#include "eth_config.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <net/if.h>
#include <net/route.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static int host_address(uint32_t ip,uint32_t mask)
{
    /* /31 point-to-point links have no reserved network/broadcast host. */
    return ip>>24 && ip>>24!=127 && ip>>24<224 &&
        (mask>=0xfffffffeu || ((ip&~mask)!=0 && (ip&~mask)!=~mask));
}

int eth_validate(const EthConfig *cfg)
{
    if(!cfg->manual)return ETH_OK;
    struct in_addr a;
    if(inet_pton(AF_INET,cfg->value[ETH_IP],&a)!=1)return ETH_BAD_IP;
    uint32_t ip=ntohl(a.s_addr);
    if(inet_pton(AF_INET,cfg->value[ETH_MASK],&a)!=1)return ETH_BAD_MASK;
    uint32_t mask=ntohl(a.s_addr);
    if(!mask || (~mask & (~mask+1)))return ETH_BAD_MASK;
    if(!host_address(ip,mask))return ETH_BAD_IP;
    if(inet_pton(AF_INET,cfg->value[ETH_GATEWAY],&a)!=1)return ETH_BAD_GATEWAY;
    uint32_t gw=ntohl(a.s_addr);
    if(!gw)return ETH_OK; /* isolated LAN without a default route */
    if(gw==ip || !host_address(gw,mask))return ETH_BAD_GATEWAY;
    return (ip&mask)==(gw&mask)?ETH_OK:ETH_OFF_SUBNET;
}

int eth_load(const char *dir,EthConfig *cfg)
{
    *cfg=(EthConfig){0}; /* first boot or damaged configuration: DHCP */
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return errno==ENOENT?0:-1;
    int fd=openat(d,"eth0.conf",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    int err=errno;close(d);
    if(fd<0)return err==ENOENT?0:-1;
    char buf[80]={0};
    ssize_t n=read(fd,buf,sizeof(buf)-1);close(fd);
    if(n<1 || n==(ssize_t)sizeof(buf)-1 || memchr(buf,0,n))return -1;
    if(!strcmp(buf,"dhcp\n"))return 0;
    EthConfig parsed={.manual=1};
    char extra;
    if(sscanf(buf,"static %15[0-9.] %15[0-9.] %15[0-9.] %c",
              parsed.value[ETH_IP],parsed.value[ETH_GATEWAY],parsed.value[ETH_MASK],&extra)!=3 ||
       eth_validate(&parsed)!=ETH_OK)return -1;
    *cfg=parsed;
    return 0;
}

int eth_store(const char *dir,const EthConfig *cfg)
{
    if(eth_validate(cfg)!=ETH_OK || (mkdir(dir,0755) && errno!=EEXIST))return -1;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return -1;
    int fd=openat(d,"eth0.tmp",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);
    int ok=0;
    if(fd>=0) {
        char buf[80]="dhcp\n";
        if(cfg->manual)snprintf(buf,sizeof(buf),"static %s %s %s\n",
            cfg->value[ETH_IP],cfg->value[ETH_GATEWAY],cfg->value[ETH_MASK]);
        ok=write(fd,buf,strlen(buf))==(ssize_t)strlen(buf) && !fsync(fd);
        if(close(fd))ok=0;
        if(ok)ok=!renameat(d,"eth0.tmp",d,"eth0.conf");
        if(ok)fsync(d);
        else unlinkat(d,"eth0.tmp",0);
    }
    close(d);
    return ok?0:-1;
}

int eth_live(EthConfig *cfg)
{
    *cfg=(EthConfig){0};
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    struct ifreq req={.ifr_name="eth0"};
    struct sockaddr_in addr;
    if(ioctl(fd,SIOCGIFADDR,&req)) {close(fd);return -1;}
    memcpy(&addr,&req.ifr_addr,sizeof(addr));
    if(!addr.sin_addr.s_addr) {close(fd);return -1;}
    inet_ntop(AF_INET,&addr.sin_addr,cfg->value[ETH_IP],16);
    if(!ioctl(fd,SIOCGIFNETMASK,&req)) {
        memcpy(&addr,&req.ifr_netmask,sizeof(addr));
        inet_ntop(AF_INET,&addr.sin_addr,cfg->value[ETH_MASK],16);
    }
    close(fd);
    /* /proc/net/route encodes addresses in native byte order. Ignore Wi-Fi. */
    FILE *f=fopen("/proc/net/route","re");
    if(!f)return 0;
    char line[512],iface[IFNAMSIZ];
    unsigned dest,gw,flags,metric,mask,best=UINT_MAX;
    while(fgets(line,sizeof(line),f)) {
        if(sscanf(line,"%15s %x %x %x %*u %*u %u %x",iface,&dest,&gw,&flags,&metric,&mask)!=6 ||
           strcmp(iface,"eth0") || dest || mask || !gw || metric>=best ||
           (flags&(RTF_UP|RTF_GATEWAY))!=(RTF_UP|RTF_GATEWAY))continue;
        best=metric;
        struct in_addr gateway={.s_addr=gw};
        inet_ntop(AF_INET,&gateway,cfg->value[ETH_GATEWAY],16);
    }
    fclose(f);
    return 0;
}
