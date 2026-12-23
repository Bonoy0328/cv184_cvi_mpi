/* Single owner of eth0 address changes, called by S20network and the UI. */
#include "eth_config.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <net/route.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef ETH_UDHCPC
#define ETH_UDHCPC "/sbin/udhcpc"
#endif
#ifndef ETH_LOCK
#define ETH_LOCK "/run/ky50-eth0.lock"
#endif

/* The UI may have open camera, touch, database and streaming handles.
 * Do not let the long-lived DHCP client keep any of them alive. */
static void close_inherited_fds(void)
{
    DIR *dir=opendir("/proc/self/fd");
    if(!dir)return;
    struct dirent *entry;
    while((entry=readdir(dir))) {
        int fd=atoi(entry->d_name);
        if(fd>STDERR_FILENO && fd!=dirfd(dir))close(fd);
    }
    closedir(dir);
}

/* Also recognize the original S20network client, which has no pidfile.
 * Never signal another interface's DHCP client or udhcpc's lease script. */
static int is_client(pid_t pid)
{
    char path[64],args[512]={0};
    snprintf(path,sizeof(path),"/proc/%d/cmdline",pid);
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if(fd<0)return 0;
    ssize_t bytes=read(fd,args,sizeof(args)-1);close(fd);
    if(bytes<=0 || bytes==(ssize_t)sizeof(args)-1)return 0;
    const char *name=strrchr(args,'/');
    if(strcmp(name?name+1:args,"udhcpc"))return 0;
    for(char *p=args+strlen(args)+1;p<args+bytes;p+=strlen(p)+1)
        if(!strcmp(p,"-i") && p+3<args+bytes)return !strcmp(p+3,"eth0");
    return 0;
}

static pid_t client(void)
{
    DIR *dir=opendir("/proc");
    if(!dir)return -1;
    struct dirent *entry;
    pid_t found=0;
    while((entry=readdir(dir))) {
        pid_t pid=atoi(entry->d_name);
        if(pid>1 && is_client(pid)) {found=pid;break;}
    }
    closedir(dir);
    return found;
}

static int stop_client(void)
{
    pid_t pid=client();
    if(!pid)return 0;
    if(pid<0 || !is_client(pid) || kill(pid,SIGTERM))return -1;
    for(int n=0;n<60;n++) {
        if(!is_client(pid))return client()==0?0:-1;
        usleep(50000);
    }
    return -1;
}

static int start_client(void)
{
    pid_t pid=fork();
    if(pid<0)return -1;
    if(!pid) {
        if(setsid()<0)_exit(1);
        int fd=open("/dev/null",O_RDWR);
        if(fd<0)_exit(1);
        for(int i=0;i<3;i++)dup2(fd,i);
        if(fd>2)close(fd);
        execl(ETH_UDHCPC,"udhcpc","-f","-i","eth0","-R",(char *)NULL);
        _exit(1);
    }
    /* A disconnected cable must not delay the UI or the boot sequence. */
    usleep(100000);
    return waitpid(pid,NULL,WNOHANG)==0 && is_client(pid)?0:-1;
}

static int address(int fd,unsigned long op,uint32_t value)
{
    struct ifreq req={.ifr_name="eth0"};
    struct sockaddr_in a={.sin_family=AF_INET,.sin_addr={.s_addr=value}};
    memcpy(&req.ifr_addr,&a,sizeof(a));
    return ioctl(fd,op,&req);
}

static int configure(int fd,const EthConfig *cfg)
{
    if(!cfg->manual && client()>0)return 0;
    if(stop_client())return -1;
    /* Remove the previous IPv4 address and its dependent routes only.
     * Leave carrier, hardware address, IPv6 and all other interfaces up. */
    if(address(fd,SIOCSIFADDR,0) && errno!=EADDRNOTAVAIL)return -1;
    if(!cfg->manual)return start_client();
    uint32_t ip=inet_addr(cfg->value[ETH_IP]),mask=inet_addr(cfg->value[ETH_MASK]);
    uint32_t gateway=inet_addr(cfg->value[ETH_GATEWAY]);
    if(address(fd,SIOCSIFADDR,ip) || address(fd,SIOCSIFNETMASK,mask) ||
       address(fd,SIOCSIFBRDADDR,ip|~mask))return -1;
    if(gateway) {
        struct rtentry route={.rt_flags=RTF_UP|RTF_GATEWAY,.rt_dev="eth0"};
        route.rt_dst.sa_family=route.rt_genmask.sa_family=AF_INET;
        struct sockaddr_in gw={.sin_family=AF_INET,.sin_addr={.s_addr=gateway}};
        memcpy(&route.rt_gateway,&gw,sizeof(gw));
        if(ioctl(fd,SIOCADDRT,&route))return -1;
    }
    EthConfig live;
    return eth_live(&live) || strcmp(live.value[ETH_IP],cfg->value[ETH_IP]) ||
        strcmp(live.value[ETH_MASK],cfg->value[ETH_MASK]) ||
        strcmp(live.value[ETH_GATEWAY],gateway?cfg->value[ETH_GATEWAY]:"") ? -1:0;
}

int main(int argc,char **argv)
{
    close_inherited_fds();
    int boot=argc==2 && !strcmp(argv[1],"start");
    int lock=open(ETH_LOCK,O_CREAT|O_RDWR|O_CLOEXEC,0600);
    if(lock<0 || flock(lock,LOCK_EX|LOCK_NB))return ETH_BUSY;
    EthConfig old,next={0};
    if(eth_load(ETH_CONFIG_DIR,&old))fprintf(stderr,"KY50: invalid eth0 config, using DHCP\n");
    if(boot)next=old;
    else if(argc==5 && !strcmp(argv[1],"static")) {
        next.manual=1;
        for(int i=0;i<ETH_FIELDS;i++) {
            if(strlen(argv[i+2])>=sizeof(next.value[i]))return ETH_BAD_IP;
            strcpy(next.value[i],argv[i+2]);
        }
    } else if(argc!=2 || strcmp(argv[1],"dhcp"))return ETH_BAD_IP;
    int result=eth_validate(&next);
    if(result)return result;
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if(fd<0)return ETH_APPLY_FAILED;
    if(configure(fd,&next))result=ETH_APPLY_FAILED;
    else if(!boot && eth_store(ETH_CONFIG_DIR,&next))result=ETH_SAVE_FAILED;
    if(result && !boot && configure(fd,&old))result=ETH_RESTORE_FAILED;
    close(fd);
    return result;
}
