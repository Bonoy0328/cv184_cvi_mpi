/* Normal system: no writable MTDs. Only a locally installed executable can
 * become PID 1. Removable media is copied as data and never executed. */
#define _GNU_SOURCE
#include "flash.h"
#include "online.h"
#include "release.h"
#include "trust.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

static int copy_data(int fd,int out,off_t size,progress_fn progress)
{
    unsigned char buf[32768];
    for(off_t off=0;off<size;){
        ssize_t n=read(fd,buf,size-off<(off_t)sizeof(buf)?(size_t)(size-off):sizeof(buf));
        if(n<=0)return E_DISK;
        if(write(out,buf,n)!=n)return E_SPACE;
        off+=n;
        if(progress)progress(off*100/size);
    }
    return OK;
}

int copy_zip(int fd,int out,progress_fn progress)
{
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<4096 ||
       st.st_size>KY_MAX_ZIP)return E_FORMAT;
    FILE *fp=fopen("/proc/meminfo","r");
    if(!fp)return E_SYSTEM;
    char line[128];
    unsigned long kb=0;
    while(fgets(line,sizeof(line),fp) && sscanf(line,"MemAvailable: %lu",&kb)!=1){}
    fclose(fp);
    if(kb*1024ULL<(unsigned long long)st.st_size+16u*1024*1024)return E_SPACE;
    return copy_data(fd,out,st.st_size,progress);
}

static int copy_writer(void)
{
    int fd=open(KY_WRITER,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return E_SYSTEM;
    struct stat st;
    int out=open(KY_RAM "/writer",O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0700);
    int rc=E_SYSTEM;
    if(out>=0 && !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>0 &&
       st.st_size<=6*1024*1024)rc=copy_data(fd,out,st.st_size,NULL);
    if(out>=0 && close(out))rc=E_SYSTEM;
    close(fd);
    return rc;
}

static int preflight(const struct bundle *b)
{
    struct flash state,rec,root,boot;
    struct pending p;
    if(open_flash(&rec,REC,0) || open_flash(&state,STATE,0) ||
       open_flash(&root,ROOT,0) || open_flash(&boot,BOOT,0) ||
       state.good<2*KY_ERASE || rec.good<KY_REC_LIMIT ||
       root.good<b->root.size || boot.good<b->boot.size || matches(&rec,&ky_recovery))
        return E_LAYOUT;
    if(read_request(&state,&p) || p.copies)return E_BUSY;
    return OK;
}

int online_stage(uint32_t current,const char *id,struct bundle *b,progress_fn progress)
{
    struct stat root,dev,dir;
    if(stat("/",&root) || stat("/dev/ubiblock0_0",&dev) || !S_ISBLK(dev.st_mode) ||
       root.st_dev!=dev.st_rdev || lstat(KY_RAM,&dir) || !S_ISDIR(dir.st_mode) ||
       dir.st_dev!=root.st_dev || access(KY_WRITER,X_OK))return E_LAYOUT;
    if(mount("tmpfs",KY_RAM,"tmpfs",MS_NODEV|MS_NOSUID,"size=84m,mode=0700"))return E_SPACE;
    int rc=E_SYSTEM;
    if(mkdir(KY_RAM "/old",0700) || mkdir(KY_RAM "/dev",0755) ||
       mkdir(KY_RAM "/sys",0755) || mkdir(KY_RAM "/proc",0755) ||
       mkdir(KY_RAM "/tmp",0700) || mkdir(KY_RAM "/run",0700))goto fail;
    rc=copy_writer();
    if(rc)goto fail;
    int fd=open(KY_RAM KY_ARCHIVE,O_CREAT|O_EXCL|O_RDWR|O_CLOEXEC,0400);
    if(fd<0){rc=E_SPACE;goto fail;}
    rc=usb_stage(fd,progress);
    if(!rc)rc=check_bundle(fd,ky_public_key,current,b,NULL,NULL);
    if(close(fd) && !rc)rc=E_SYSTEM;
    if(!rc && strcmp(id,b->id))rc=E_CHANGED;
    if(!rc)rc=preflight(b);
    if(rc)goto fail;
    /* Publish the restart target only after validating all input. */
    fd=open(KY_RAM "/expected",O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0400);
    rc=E_SYSTEM;
    if(fd<0)goto fail;
    ssize_t n=write(fd,id,64);
    if(close(fd) || n!=64 || rename(KY_RAM "/writer",KY_RAM "/init"))goto fail;
    return OK;
fail:
    if(umount(KY_RAM))perror("KY50 discard tmpfs");
    return rc;
}
