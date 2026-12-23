#include "factory_ports.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define USB_BUS "/sys/bus/usb/devices"
#define BLOCKS "/sys/block"

struct usb_device {
    struct usb_report report;
    char port[48],disk[32];
    unsigned devnum;
    dev_t dev;
};

static int attr(const char *dir,const char *key,char *value,size_t len)
{
    char path[256];
    if(snprintf(path,sizeof(path),"%s/%s",dir,key)>=(int)sizeof(path))return -1;
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if(fd<0)return -1;
    ssize_t n=read(fd,value,len-1);
    close(fd);
    if(n<=0)return -1;
    value[n]=0;
    return 0;
}

static unsigned long long number(const char *dir,const char *key,int radix)
{
    char value[40];
    return attr(dir,key,value,sizeof(value))?0:strtoull(value,NULL,radix);
}

static unsigned device_class(const char *dir)
{
    unsigned type=number(dir,"bDeviceClass",16);
    DIR *d=opendir(dir);
    if(!d)return type;
    struct dirent *entry;
    while((entry=readdir(d))) {
        if(!strchr(entry->d_name,':')||strlen(entry->d_name)>64)continue;
        char path[192];
        snprintf(path,sizeof(path),"%s/%.64s",dir,entry->d_name);
        unsigned part=number(path,"bInterfaceClass",16);
        if(part==8) {type=8;break;}
        if(!type||type==0xef)type=part;
    }
    closedir(d);
    return type;
}

/* Only whole SCSI disks below the selected USB port. An unrelated sda,
 * partition, UBI volume or a second USB device must never satisfy this test. */
static void find_disk(struct usb_device *u)
{
    char parent[PATH_MAX],path[128],target[PATH_MAX],value[40];
    snprintf(path,sizeof(path),USB_BUS "/%s",u->port);
    if(!realpath(path,parent))return;
    size_t prefix=strlen(parent);
    DIR *d=opendir(BLOCKS);
    if(!d)return;
    struct dirent *entry;
    while((entry=readdir(d))) {
        const char *name=entry->d_name;
        if(strncmp(name,"sd",2)||!name[2]||strlen(name)>=sizeof(u->disk)||
           strspn(name+2,"abcdefghijklmnopqrstuvwxyz")!=strlen(name+2))continue;
        snprintf(path,sizeof(path),BLOCKS "/%.31s",name);
        if(!realpath(path,target)||strncmp(parent,target,prefix)||target[prefix]!='/')continue;
        unsigned major_id,minor_id;
        if(attr(path,"dev",value,sizeof(value))||sscanf(value,"%u:%u",&major_id,&minor_id)!=2)continue;
        unsigned long long sectors=number(path,"size",10);
        if(sectors<8)continue;
        u->dev=makedev(major_id,minor_id);
        snprintf(u->disk,sizeof(u->disk),"%.31s",name);
        u->report.mib=sectors/2048;
        break;
    }
    closedir(d);
}

static void scan_usb(struct usb_device *u)
{
    *u=(struct usb_device){0};
    DIR *d=opendir(USB_BUS);
    if(!d)return;
    struct dirent *entry;
    int host=0;
    while((entry=readdir(d))) {
        const char *name=entry->d_name;
        if(!strncmp(name,"usb",3)&&isdigit((unsigned char)name[3]))host=1;
        if(!isdigit((unsigned char)name[0])||!strchr(name,'-')||
           strchr(name,':')||strlen(name)>=sizeof(u->port))continue;
        char dir[96];
        snprintf(dir,sizeof(dir),USB_BUS "/%.47s",name);
        unsigned num=number(dir,"devnum",10);
        if(!num||!number(dir,"bConfigurationValue",10))continue;
        unsigned type=device_class(dir);
        if(type==9)continue; /* hub */
        unsigned vid=number(dir,"idVendor",16),pid=number(dir,"idProduct",16);
        if(!vid)continue;
        ++u->report.count;
        if(u->report.type==8 || (u->devnum && type!=8))continue;
        u->report.vid=vid;u->report.pid=pid;u->report.type=type;
        u->devnum=num;
        snprintf(u->port,sizeof(u->port),"%.47s",name);
    }
    closedir(d);
    if(!u->devnum)u->report.state=host?USB_EMPTY:USB_NO_HOST;
    else if(u->report.type!=8)u->report.state=USB_FOUND;
    else {
        find_disk(u);
        u->report.state=u->dev?USB_DISK_READ:USB_DISK_WAIT;
    }
}

static int verify_disk(const struct usb_device *u)
{
    char path[64];
    snprintf(path,sizeof(path),"/dev/%s",u->disk);
    int fd=open(path,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return 0;
    struct stat st;
    unsigned char buf[4096];
    int ok=!fstat(fd,&st)&&S_ISBLK(st.st_mode)&&st.st_rdev==u->dev&&
           pread(fd,buf,sizeof(buf),0)==(ssize_t)sizeof(buf);
    close(fd);
    return ok;
}

/* At most one read. Slow or removed media must not stall LVGL or page exit.
 * A result belongs only to the enumeration that started it. */
static struct usb_device job,current;
static atomic_int running;
static int verified,started,active;
static uint64_t next_scan,since;
static enum usb_state result;

static void *read_disk(void *arg)
{
    (void)arg;
    verified=verify_disk(&job);
    atomic_store(&running,0);
    return NULL;
}

static int same_disk(const struct usb_device *a,const struct usb_device *b)
{
    return a->devnum==b->devnum && a->dev==b->dev && !strcmp(a->port,b->port) &&
           a->report.vid==b->report.vid && a->report.pid==b->report.pid &&
           a->report.type==b->report.type && a->report.mib==b->report.mib;
}

void factory_usb_poll(int show,int refresh,uint64_t now)
{
    if(!show) {active=0;return;}
    if(active && !refresh && now<next_scan)return;
    next_scan=now+400;
    struct usb_device found;
    scan_usb(&found);
    int changed=!active||refresh||!same_disk(&current,&found);
    if(changed) {
        started=0;
        since=now;
        result=found.report.state;
    }
    if(found.report.state==USB_DISK_READ) {
        if(!atomic_load(&running)) {
            if(started)result=verified?USB_DISK_OK:USB_DISK_ERROR;
            else if(result==USB_DISK_READ) {
                pthread_t worker;
                job=found;
                atomic_store(&running,1);
                if(pthread_create(&worker,NULL,read_disk,NULL)) {
                    atomic_store(&running,0);
                    result=USB_DISK_ERROR;
                } else {
                    started=1;
                    pthread_detach(worker);
                }
            }
        }
        if(result==USB_DISK_READ && now-since>=5000)result=USB_DISK_TIMEOUT;
        found.report.state=result;
    } else if(found.report.state==USB_DISK_WAIT && now-since>=8000) {
        found.report.state=USB_DISK_TIMEOUT;
    }
    if(changed||found.report.state!=current.report.state||found.report.count!=current.report.count) {
        ui_usb_update(&found.report);
        printf("USB_HOST state=%u devices=%u type=%u size_mib=%llu\n",found.report.state,
               found.report.count,found.report.type,(unsigned long long)found.report.mib);
    }
    current=found;
    active=1;
}
