#include "device_license.h"
#include "hand_overlay.h"
#include "ui.h"
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
static pid_t child;
static uint64_t deadline;
static enum license_state state=LICENSE_REQUIRED;

static int ethernet_ready(void)
{
    if(ui_carrier("/sys/class/net/eth0/carrier")!=1)return 0;
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if(fd<0)return 0;
    struct ifreq eth={.ifr_name="eth0"};
    int ok=ioctl(fd,SIOCGIFADDR,&eth)==0 &&
        ((struct sockaddr_in *)&eth.ifr_addr)->sin_addr.s_addr!=INADDR_ANY;
    close(fd);
    return ok;
}

static int launch(void)
{
    char *args[]={"device_authorize","1",NULL};
    /* Keep SDK diagnostics and device identifiers out of application logs. */
    posix_spawn_file_actions_t actions;
    int rc=posix_spawn_file_actions_init(&actions);
    if(rc)return rc;
    rc=posix_spawn_file_actions_addopen(&actions,STDOUT_FILENO,"/dev/null",O_WRONLY,0);
    if(!rc)rc=posix_spawn_file_actions_adddup2(&actions,STDOUT_FILENO,STDERR_FILENO);
    pid_t pid;
    if(!rc)rc=posix_spawn(&pid,"./device_authorize",&actions,NULL,args,environ);
    posix_spawn_file_actions_destroy(&actions);
    if(!rc)child=pid;
    return rc;
}

void license_stop(void)
{
    if(child<=0)return;
    kill(child,SIGKILL);
    while(waitpid(child,NULL,0)<0 && errno==EINTR) {}
    child=0;
}

enum license_state license_poll(uint64_t now,int request)
{
    if(state==LICENSE_VERIFIED)return state;
    if(child>0) {
        int status=0;
        pid_t rc=waitpid(child,&status,WNOHANG);
        if(rc<0 && errno==EINTR)return state;
        if(!rc && now<deadline)return state;
        if(!rc)license_stop();
        else child=0;
        /* Even a failed SDK request can exit with status 0. Only the local
         * SDK validation of this device's key permits a restart. */
        if(handpose_license_valid())state=LICENSE_VERIFIED;
        else if(!rc)state=LICENSE_TIMEOUT;
        else state=ethernet_ready()?LICENSE_FAILED:LICENSE_NO_ETH;
        printf("DEVICE_LICENSE verified=%d timeout=%d\n",state==LICENSE_VERIFIED,!rc);
        deadline=now+3500;
        return state;
    }
    if(now>=deadline)state=LICENSE_REQUIRED;
    if(!request)return state;
    deadline=now+3500;
    if(!ethernet_ready())return state=LICENSE_NO_ETH;
    if(handpose_license_valid())return state=LICENSE_VERIFIED;
    if(access(KY50_LICENSE_DIR,W_OK))return state=LICENSE_FAILED;
    int rc=launch();
    if(rc) {
        fprintf(stderr,"DEVICE_LICENSE launch failed rc=%d\n",rc);
        return state=LICENSE_FAILED;
    }
    printf("DEVICE_LICENSE request via eth0\n");
    deadline=now+45000;
    return state=LICENSE_REQUESTING;
}
