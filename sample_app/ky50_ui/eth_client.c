#include "eth_ui.h"
#include <errno.h>
#include <spawn.h>
#include <sys/wait.h>

static pid_t child;
extern char **environ;

void eth_client_read(EthConfig *saved,EthConfig *live)
{
    if(saved)eth_load(ETH_CONFIG_DIR,saved);
    eth_live(live);
}

int eth_client_start(EthConfig *cfg)
{
    if(child>0)return ETH_BUSY;
    char *args[]={"ky50_eth",cfg->manual?"static":"dhcp",
                  cfg->manual?cfg->value[ETH_IP]:NULL,cfg->value[ETH_GATEWAY],cfg->value[ETH_MASK],NULL};
    pid_t pid;
    if(posix_spawn(&pid,"./ky50_eth",NULL,NULL,args,environ))return ETH_APPLY_FAILED;
    child=pid;
    return ETH_OK;
}

int eth_client_poll(void)
{
    if(child<=0)return ETH_APPLY_FAILED;
    int status;
    pid_t done=waitpid(child,&status,WNOHANG);
    if(!done || (done<0 && errno==EINTR))return -1;
    child=0;
    return done>0 && WIFEXITED(status)?WEXITSTATUS(status):ETH_APPLY_FAILED;
}
