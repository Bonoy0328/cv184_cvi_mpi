/* BusyBox ::restart hands PID 1 to this statically linked executable on
 * tmpfs. No USB or persistent filesystem is needed after that handoff. */
#define _GNU_SOURCE
#include "online.h"
#include "flash.h"
#include "release.h"
#include "trust.h"
#include <errno.h>
#include <fcntl.h>
#include <mtd/ubi-user.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <linux/magic.h>

static int channel=-1;
static pid_t display_pid;
static void progress(unsigned n)
{
    static unsigned last=255;
    if(n==last)return;
    last=n;
    if(n%5==0 || n>100)printf("KY50 online %u%%\n",n);
    unsigned char v=n;
    if(channel>=0 && write(channel,&v,1)!=1){
        close(channel);
        channel=-1;
    }
}

static void finish(int rc,unsigned phase) __attribute__((noreturn));
static void finish(int rc,unsigned phase)
{
    printf("KY50 online result=%d screen=%u errno=%d\n",rc,phase,errno);
    progress(phase);
    sync();
    sleep(rc?6:3);
    if(phase!=102)reboot(RB_AUTOBOOT);
    /* Install failure after arming: no erase/reboot loop. Leave the
     * independent Recovery request intact for the next boot. */
    for(;;)pause();
}

static int start_display(void)
{
    int data[2],ready[2];
    if(pipe2(data,O_CLOEXEC) || pipe2(ready,O_CLOEXEC))return -1;
    pid_t pid=fork();
    if(pid<0)return -1;
    if(!pid){
        close(data[1]);close(ready[0]);
        _exit(online_display(data[0],ready[1]));
    }
    close(data[0]);close(ready[1]);
    display_pid=pid;
    channel=data[1];
    struct pollfd p={.fd=ready[0],.events=POLLIN};
    char v;
    int ok=poll(&p,1,10000)>0 && read(p.fd,&v,1)==1 && v=='1';
    close(p.fd);
    return ok?0:-1;
}

static int is_rootfs(void)
{
    struct stat st,blk;
    struct statfs fs;
    if(stat("/",&st) || stat("/dev/ubiblock0_0",&blk) || !S_ISBLK(blk.st_mode) ||
       st.st_dev!=blk.st_rdev || statfs(KY_RAM,&fs) || fs.f_type!=TMPFS_MAGIC)return 0;
    unsigned mtd=0;
    FILE *fp=fopen("/sys/class/ubi/ubi0/mtd_num","r");
    if(!fp)return 0;
    int valid=fscanf(fp,"%u",&mtd)==1 && mtd==ROOT;
    fclose(fp);
    return valid;
}

static int move_root(void)
{
    if(!is_rootfs() || mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL) ||
       chdir(KY_RAM) || syscall(SYS_pivot_root,".","old") || chdir("/") ||
       mount("/old/dev","/dev",NULL,MS_MOVE,NULL) ||
       mount("/old/proc","/proc",NULL,MS_MOVE,NULL) ||
       mount("/old/sys","/sys",NULL,MS_MOVE,NULL))return -1;
    struct statfs fs;
    return statfs("/",&fs) || fs.f_type!=TMPFS_MAGIC?-1:0;
}

/* Only detach the old system. No lazy/forced unmount and no writes to
 * MTD if any mount, open reference or block-device user remains. */
static int release_root(void)
{
    sync();
    const char *paths[]={"/old/mnt/system","/old/mnt/cfg","/old/mnt/data",
                         "/old/var/empty","/old/tmp","/old/run"};
    for(size_t i=0;i<sizeof(paths)/sizeof(paths[0]);i++){
        /* Board fstab mounts /run twice via the /var/run symlink. */
        while(!umount(paths[i])){}
        if(errno!=EINVAL && errno!=ENOENT){
            perror(paths[i]);
            return -1;
        }
    }
    if(umount("/old")){perror("umount /old");return -1;}
    puts("KY50 online old root unmounted");
    int fd=open("/dev/ubi0_0",O_RDONLY|O_CLOEXEC);
    if(fd<0 || ioctl(fd,UBI_IOCVOLRMBLK,0)){perror("remove ubiblock");return -1;}
    close(fd);
    int number=0;
    fd=open("/dev/ubi_ctrl",O_RDWR|O_CLOEXEC);
    if(fd<0 || ioctl(fd,UBI_IOCDET,&number)){perror("detach ubi0");return -1;}
    close(fd);
    struct stat st;
    if(!lstat("/sys/class/ubi/ubi0",&st) || errno!=ENOENT ||
       !lstat("/sys/class/block/ubiblock0_0",&st) || errno!=ENOENT)return -1;
    puts("KY50 online ROOTFS detached");
    return 0;
}

static void checking(unsigned n){progress(15+n/10);}

int main(void)
{
    if(getpid()!=1)return E_SYSTEM;
    int con=open("/dev/console",O_RDWR);
    if(con>=0){for(int i=0;i<3;i++)dup2(con,i);}
    for(int i=3;i<1024;i++)close(i);
    setvbuf(stdout,NULL,_IOLBF,0);
    signal(SIGPIPE,SIG_IGN);
    signal(SIGCHLD,SIG_DFL);
    puts("KY50 online RAM init");
    if(move_root())finish(E_LAYOUT,101);
    if(start_display())finish(E_SYSTEM,101);
    int fd=open("/expected",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    char id[64];
    if(fd<0 || read(fd,id,sizeof(id))!=sizeof(id))finish(E_CHANGED,101);
    close(fd);
    fd=open(KY_ARCHIVE,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat st;
    struct bundle b;
    if(fd<0 || fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size>KY_MAX_ZIP ||
       st.st_size<4096 || unlink(KY_ARCHIVE))finish(E_FORMAT,101);
    int rc=check_bundle(fd,ky_public_key,KY_VERSION,&b,checking,NULL);
    if(rc || memcmp(id,b.id,64))finish(rc?rc:E_CHANGED,101);
    unsigned char *zip=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if(zip==MAP_FAILED)finish(E_SPACE,101);
    printf("KY50 online verified %u -> %u id=%.64s\n",KY_VERSION,b.version,b.id);
    progress(26);
    if(release_root())finish(E_LAYOUT,101);
    struct flash state,boot,root,rec;
    if(open_flash(&rec,REC,0) || matches(&rec,&ky_recovery) ||
       open_flash(&root,ROOT,1) || open_flash(&boot,BOOT,1) || open_flash(&state,STATE,1) ||
       root.good<b.root.size || boot.good<b.boot.size || state.good<2*KY_ERASE)
        finish(E_LAYOUT,101);
    progress(29);
    if(channel<0 || waitpid(display_pid,NULL,WNOHANG)!=0)finish(E_SYSTEM,101);
    rc=prepare_request(&state,KY_VERSION,&b);
    if(rc)finish(rc,101);
    puts("KY50 online UPSTATE armed");
    progress(30);
    rc=install_images(&state,&boot,&root,&b,zip+KY_PAYLOAD_OFFSET,progress);
    if(rc)finish(rc,102);
    puts("KY50 online BOOT and ROOTFS readback OK, UPSTATE cleared");
    finish(OK,100);
}
