/* The LVGL thread only sends commands and reads complete, nonblocking snapshots. */
#include "wlan.h"
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int channel=-1;
static pid_t agent;
extern char **environ;

static int start(void)
{
    if(channel>=0)return 0;
    int fd[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fd))return -1;
    char *args[]={"ky50_wlan",NULL};
    posix_spawn_file_actions_t act;
    int rc=posix_spawn_file_actions_init(&act);
    if(!rc) {
        rc=posix_spawn_file_actions_adddup2(&act,fd[1],STDIN_FILENO);
        if(!rc)rc=posix_spawn(&agent,"./wifi/ky50_wlan",&act,NULL,args,environ);
        posix_spawn_file_actions_destroy(&act);
    }
    close(fd[1]);
    if(rc) {close(fd[0]);return -1;}
    channel=fd[0];
    return 0;
}

void wlan_init(void)
{
    if(!access(WLAN_FILE,F_OK) && start())fprintf(stderr,"WLAN service unavailable\n");
}

int wlan_send(const struct wlan_request *req)
{
    if(start())return -1;
    return send(channel,req,sizeof(*req),MSG_DONTWAIT|MSG_NOSIGNAL)==sizeof(*req)?0:-1;
}
int wlan_poll(struct wlan_status *state)
{
    if(channel<0)return 0;
    int changed=0;
    for(;;) {
        ssize_t n=recv(channel,state,sizeof(*state),MSG_DONTWAIT);
        if(n==sizeof(*state)) {changed=1;continue;}
        if(n<0 && errno==EINTR)continue;
        if(n<0 && errno==EAGAIN)return changed;
        close(channel);channel=-1;
        waitpid(agent,NULL,WNOHANG);
        *state=(struct wlan_status){.error=WLAN_SERVICE};
        return 1;
    }
}
void wlan_exit(void)
{
    if(channel>=0) {
        close(channel);channel=-1;
        while(waitpid(agent,NULL,0)<0 && errno==EINTR) {}
    }
}
