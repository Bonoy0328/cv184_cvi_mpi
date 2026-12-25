#define _GNU_SOURCE
#include "usb.h"
#include "online.h"
#include "trust.h"
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

/* J8: one USB disk, first partition or superfloppy. Never mount eMMC/SD. */
static int read_disk(uint32_t current,struct bundle *b,progress_fn progress,
                     unsigned char **cache,int out)
{
    char path[PATH_MAX],dir[]="/tmp/ky50-usb-XXXXXX";
    if(!realpath("/sys/class/block/sda",path) || !strstr(path,"/usb"))return E_DISK;
    if(!access("/sys/class/block/sdb",F_OK))return E_BUSY;
    const char *dev=access("/sys/class/block/sda1",F_OK)?"/dev/sda":"/dev/sda1";
    struct stat st;
    if(stat(dev,&st) || !S_ISBLK(st.st_mode))return E_DISK;
    if(!mkdtemp(dir))return E_SYSTEM;
    int rc=E_FAT;
    if(!mount(dev,dir,"vfat",MS_RDONLY|MS_NOSUID|MS_NODEV|MS_NOEXEC|MS_NOATIME,
              "codepage=437,iocharset=iso8859-1")){
        snprintf(path,sizeof(path),"%s/" KY_NAME,dir);
        int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        rc=E_MISSING;
        if(fd>=0){
            if(out<0)rc=check_bundle(fd,ky_public_key,current,b,progress,cache);
#ifdef KY_ONLINE
            else rc=copy_zip(fd,out,progress);
#endif
            close(fd);
        }
        if(umount2(dir,MNT_DETACH))rc=E_SYSTEM;
    }
    rmdir(dir);
    return rc;
}

int usb_read(uint32_t current,struct bundle *b,progress_fn progress,unsigned char **cache)
{
    return read_disk(current,b,progress,cache,-1);
}

#ifdef KY_ONLINE
int usb_stage(int out,progress_fn progress)
{
    return read_disk(0,NULL,progress,NULL,out);
}
#endif
