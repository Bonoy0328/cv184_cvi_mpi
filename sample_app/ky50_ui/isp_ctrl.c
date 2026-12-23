/* KY50 CviPQTool controller. Use the running UI's ISP IPC server. This
 * process must never initialize sensors, VI, VO or a second ISP pipeline. */
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "cvi_isp.h"
#include "cvi_ispd2.h"

static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig;stopping=1; }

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

/* Client_Init maps each pipe. The daemon's Top selection is independent
 * and initially points at pipe 0. Select RGB once, then leave Top to the PC. */
static int select_rgb(struct sockaddr_in addr)
{
    static const char request[]=
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"CVI_SetTopInfo\","
        "\"params\":{\"ViPipe\":1,\"ViChn\":0,\"VpssGrp\":0,\"VpssChn\":0,\"VoDev\":0}}";
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0)return -1;
    struct timeval timeout={.tv_usec=300000};
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int rc=-1;
    if(!connect(fd,(struct sockaddr *)&addr,sizeof(addr)) &&
       send(fd,request,sizeof(request)-1,MSG_NOSIGNAL)==(ssize_t)sizeof(request)-1) {
        char reply[512];
        size_t used=0;
        while(used<sizeof(reply)-1) {
            ssize_t n=recv(fd,reply+used,sizeof(reply)-1-used,0);
            if(n<=0)break;
            size_t end=used+n;
            for(size_t i=used;i<end;i++)
                if(!isspace((unsigned char)reply[i]))reply[used++]=reply[i];
            reply[used]=0;
            if(strstr(reply,"\"status\":0}")) {rc=0;break;}
        }
    }
    close(fd);
    return rc;
}

int main(int argc,char **argv)
{
    int port=5566;
    if(argc==3 && !strcmp(argv[1],"-p"))port=atoi(argv[2]);
    else if(argc!=1)return 2;
    if(port<1024 || port>65535)return 2;
    signal(SIGINT,stop);
    signal(SIGTERM,stop);
    signal(SIGPIPE,SIG_IGN);
    if(prctl(PR_SET_PDEATHSIG,SIGTERM) || getppid()==1)return 1;
    close_inherited_fds();
    setvbuf(stdout,NULL,_IOLBF,0);
    /* Don't change the Top page of an already running service. */
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    int fd=socket(AF_INET,SOCK_STREAM,0),one=1;
    if(fd<0)return 1;
    setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
    if(bind(fd,(struct sockaddr *)&addr,sizeof(addr))) {perror("ISP tuning bind");return 1;}
    close(fd);
    if(CVI_ISP_Client_Init(0))return 1;
    if(CVI_ISP_Client_Init(1)) {CVI_ISP_Client_Exit(0);return 1;}
    isp_daemon2_init(port);
    /* ky50_ui feeds VPSS itself. Top changes must never rebind its preview. */
    isp_daemon2_enable_device_bind_control(0);
    int ready=0;
    for(int n=0;n<20 && !stopping;n++) {
        if(!select_rgb(addr)) {ready=1;break;}
        usleep(50000);
    }
    if(ready)printf("ISP tuning ready port=%d Top ViPipe=1 RGB, 0 IR\n",port);
    else fprintf(stderr,"ISP tuning failed to select RGB on port %d\n",port);
    while(ready && !stopping)usleep(100000);
    isp_daemon2_uninit();
    CVI_ISP_Client_Exit(1);
    CVI_ISP_Client_Exit(0);
    return ready?0:1;
}
