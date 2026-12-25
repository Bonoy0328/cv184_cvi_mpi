#include "usb.h"
#include "flash.h"
#include "release.h"
#ifdef KY_ONLINE
#include "online.h"
#endif
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

static void progress(unsigned n)
{
    static unsigned prev;
    if(prev!=n){printf("P %u\n",n);prev=n;}
}

int main(int argc,char **argv)
{
#ifdef KY_ONLINE
    int install=argc==3 && !strcmp(argv[1],"stage") && strlen(argv[2])==64;
#else
    int install=argc==3 && !strcmp(argv[1],"prepare") && strlen(argv[2])==64;
#endif
    if(!install && !(argc==2 && !strcmp(argv[1],"check")))return E_SYSTEM;
    setvbuf(stdout,NULL,_IOLBF,0);
    int lock=open("/run/ky50-update.lock",O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);
    if(lock<0 || flock(lock,LOCK_EX|LOCK_NB))return E_BUSY;
    struct bundle b;
#ifdef KY_ONLINE
    if(install){
        int result=online_stage(KY_VERSION,argv[2],&b,progress);
        if(!result)printf("V %u %s\n",b.version,b.id);
        return result;
    }
#endif
    int rc=usb_read(KY_VERSION,&b,progress,NULL);
    if(rc)return rc;
    if(install && strcmp(b.id,argv[2]))return E_CHANGED;
    printf("V %u %s\n",b.version,b.id);
    struct flash state,rec,root,boot;
    if(open_flash(&rec,REC,0) || open_flash(&state,STATE,install) ||
       open_flash(&root,ROOT,0) || open_flash(&boot,BOOT,0) ||
       state.good<2*KY_ERASE || rec.good<KY_REC_LIMIT ||
       root.good<b.root.size || boot.good<b.boot.size || matches(&rec,&ky_recovery))
        return E_LAYOUT;
    struct pending p;
    if(read_request(&state,&p) || p.copies)return E_BUSY;
#ifdef KY_ONLINE
    return OK;
#else
    if(!install)return OK;
    rc=prepare_request(&state,KY_VERSION,&b);
    if(rc)return rc;
    close(state.fd);
    sync();
    return OK;
#endif
}
