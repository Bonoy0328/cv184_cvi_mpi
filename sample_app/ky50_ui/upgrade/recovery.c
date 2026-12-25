#define _GNU_SOURCE
#include "flash.h"
#include "usb.h"
#include "messages.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <time.h>
#include <unistd.h>

#define STRIDE 1472
static volatile unsigned char *frame;

/* The ST7102 boot buffer is mapped as device memory. RGB888 pixels start
 * on alternating even/odd addresses. A 3-byte memcpy can become STRH+STRB
 * and SIGBUS PID 1 on ARM. Keep all three stores explicitly byte-wide. */
static void pixel(volatile unsigned char *p,unsigned char r,unsigned char g,unsigned char b)
{
    p[0]=r;
    p[1]=g;
    p[2]=b;
}

static void line(int y,const unsigned char *mask)
{
    if(!frame)return;
    for(int j=0;j<52;j++){
        volatile unsigned char *p=frame+(y+j)*STRIDE+16*3;
        for(int i=0;i<448;i++){
            unsigned a=*mask++;
            pixel(p,9+246*a/255,23+232*a/255,40+215*a/255);
            p+=3;
        }
    }
}

static void draw_screen(void)
{
    for(int y=0;y<854;y++)for(int x=0;x<480;x++)
        pixel(frame+STRIDE*y+3*x,9,23,40);
    line(240,msg_TITLE);
    line(542,msg_WARN);
}

static void display_init(void)
{
    int fd=open("/sys/bus/platform/devices/ky50-startup/active",O_RDONLY);
    char active=0;
    if(fd<0)return;
    int ok=read(fd,&active,1)==1 && active=='1';
    close(fd);
    if(!ok)return;
    fd=open("/dev/mem",O_RDWR|O_SYNC);
    if(fd<0)return;
    void *p=mmap(NULL,STRIDE*854,PROT_WRITE|PROT_READ,MAP_SHARED,fd,0x88000000LL);
    close(fd);
    if(p==MAP_FAILED)return;
    frame=p;
    draw_screen();
}

static void progress(unsigned n)
{
    static unsigned last=101;
    if(n==last)return;
    last=n;
    if(n%5==0)printf("KY50 recovery %u%%\n",n);
    line(346,n==100?msg_FINISH:n>=81?msg_BOOT:n>=30?msg_ROOT:
             n>=2?msg_CHECK:n==1?msg_SIGN:msg_USB);
    if(frame)for(int y=435;y<451;y++)for(unsigned x=0;x<400;x++){
        volatile unsigned char *p=frame+y*STRIDE+3*(40+x);
        if(x<4*n)pixel(p,96,206,255);
        else pixel(p,27,53,85);
    }
}

static void halt_recovery(int rc)
{
    printf("KY50 recovery stopped rc=%d\n",rc);
    line(346,msg_STOP);
    for(;;)pause();
}

static void restart(void)
{
    sync();
    sleep(3);
    reboot(RB_AUTOBOOT);
    halt_recovery(E_REBOOT);
}

/* Only the main thread can draw, clear UPSTATE or program NAND. A stalled
 * read cannot reach install_images, even if the device later responds. */
struct media_job {
    uint32_t current;
    struct bundle bundle;
    unsigned char *cache;
    int rc;
    atomic_int done;
};
static atomic_uint media_progress;
static void checking(unsigned n)
{
    atomic_store(&media_progress,n?2+27*n/100:1);
}

static void *read_media(void *arg)
{
    struct media_job *j=arg;
    j->rc=usb_read(j->current,&j->bundle,checking,&j->cache);
    atomic_store(&j->done,1);
    return NULL;
}

static time_t monotonic_seconds(void)
{
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts))halt_recovery(E_SYSTEM);
    return ts.tv_sec;
}

static int verify_media(struct media_job *j,const struct flash *state,unsigned locked)
{
    pthread_t reader;
    unsigned last=0;
    time_t changed=monotonic_seconds();
    atomic_store(&media_progress,0);
    if(pthread_create(&reader,NULL,read_media,j))return E_SYSTEM;
    while(!atomic_load(&j->done)){
        unsigned n=atomic_load(&media_progress);
        if(n!=last){
            progress(n);
            last=n;
            changed=monotonic_seconds();
        }else if(monotonic_seconds()-changed>=60){
            printf("KY50 recovery USB timeout at %u%%, locked=%u\n",last,locked);
            if(locked){
                line(346,msg_RETRY);
                for(;;)pause();
            }
            if(clear_request(state))halt_recovery(E_COMMIT);
            line(346,msg_TIMEOUT);
            /* No writable mounts. Do not sync a blocked USB device. */
            sleep(3);
            reboot(RB_AUTOBOOT);
            halt_recovery(E_REBOOT);
        }
        usleep(50000);
    }
    if(pthread_join(reader,NULL))halt_recovery(E_SYSTEM);
    if(!j->rc)progress(29);
    return j->rc;
}

/* The request id on flash is a fixed-width field with no terminating NUL. */
static int compare_request(const struct ky_request *req,const struct bundle *b)
{
    if(req->target==b->version && !memcmp(req->id,b->id,sizeof(req->id)))return OK;
    printf("KY50 recovery mismatch target=%u USB=%u\n",req->target,b->version);
    printf("KY50 recovery request id=%.64s\n",req->id);
    printf("KY50 recovery USB id=%.64s\n",b->id);
    return E_CHANGED;
}

int main(void)
{
    if(getpid()!=1)return E_SYSTEM;
    if(mount("devtmpfs","/dev","devtmpfs",0,NULL) ||
       mount("proc","/proc","proc",0,NULL) || mount("sysfs","/sys","sysfs",0,NULL))
        halt_recovery(E_SYSTEM);
    int console=open("/dev/console",O_RDWR);
    if(console>=0){dup2(console,1);dup2(console,2);}
    setvbuf(stdout,NULL,_IOLBF,0);
    display_init();
    char cmd[1024];
    FILE *fp=fopen("/proc/cmdline","r");
    if(!fp || !fgets(cmd,sizeof(cmd),fp) || !strstr(cmd,"ky50.recovery=1") ||
       strstr(cmd,"ubi.mtd=") || !access("/sys/class/ubi/ubi0",F_OK))halt_recovery(E_LAYOUT);
    fclose(fp);
    struct flash state,root,boot;
    static struct pending p;
    if(open_flash(&state,STATE,1) || open_flash(&root,ROOT,1) || open_flash(&boot,BOOT,1) ||
       read_request(&state,&p) || !p.copies)halt_recovery(E_COMMIT);
    printf("KY50 recovery %u -> %u, locked=%u\n",p.req.current,p.req.target,p.locked);
    printf("KY50 recovery UPSTATE copies=%x crc=%08x id=%.64s\n",p.copies,p.req.crc,p.req.id);
    progress(0);
    puts("KY50 recovery looking for USB media");
    for(unsigned attempt=0;;attempt++){
        struct media_job job={.current=p.req.current};
        int rc=verify_media(&job,&state,p.locked);
        if(!rc){
            struct pending check;
            if(read_request(&state,&check) || check.copies!=p.copies || check.locked!=p.locked ||
               memcmp(&check.req,&p.req,sizeof(p.req))){
                puts("KY50 recovery UPSTATE changed during verification");
                halt_recovery(E_COMMIT);
            }
            rc=compare_request(&check.req,&job.bundle);
        }
        if(!rc && (p.locked || __builtin_popcount(p.copies)>=2)){
            printf("KY50 recovery matched v%u, installing\n",job.bundle.version);
            progress(30);
            rc=install_images(&state,&boot,&root,&job.bundle,job.cache,progress);
            free(job.cache);
            if(!rc){progress(100);restart();}
            /* Never auto-retry erase failures in a loop. */
            printf("KY50 recovery install error %d, request retained\n",rc);
            line(346,msg_FAIL);
            for(;;)pause();
        }
        free(job.cache);
        printf("KY50 recovery media error %d attempt=%u\n",rc,attempt);
        if(!p.locked && (rc==E_CHANGED || attempt>=14 || __builtin_popcount(p.copies)<2)){
            if(clear_request(&state))halt_recovery(E_COMMIT);
            line(346,rc!=E_CHANGED?msg_CANCEL:
                 p.req.target==job.bundle.version?msg_CHANGED:msg_VERSION);
            restart();
        }
        progress(0);
        line(346,p.locked?msg_LOCKED:msg_WAIT);
        sleep(2);
    }
}
