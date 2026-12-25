/* Host-only simulation. Use a memory framebuffer and a regular ZIP. Never
 * invoke a real reboot, mount a filesystem or open a device. */
#define _GNU_SOURCE
#include <assert.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "trust.h"

static int expired,cleared;
static int test_clock(clockid_t id,struct timespec *ts)
{
    static time_t t;
    if(!expired)return clock_gettime(id,ts);
    ts->tv_sec=(t+=60);
    return 0;
}
static int test_restart(int how)
{
    assert(expired==1 && cleared==1 && how==RB_AUTOBOOT);
    _exit(0);
}
static int test_pause(void)
{
    assert(expired==2 && !cleared);
    _exit(0);
}

#define clock_gettime test_clock
#define reboot test_restart
#define pause test_pause
#define main recovery_main
#include "recovery.c"
#undef main

static int zip_fd;
int usb_read(uint32_t current,struct bundle *b,progress_fn notify,unsigned char **cache)
{
    if(expired)for(;;)sleep(10);
    if(zip_fd<0)return E_DISK;
    return check_bundle(zip_fd,ky_public_key,current,b,notify,cache);
}

int clear_request(const struct flash *f)
{
    assert(f && expired==1);
    cleared++;
    return 0;
}

static void panel(void)
{
    static unsigned char guarded[STRIDE*854+64];
    memset(guarded,0xa5,sizeof(guarded));
    frame=guarded+32;
    draw_screen();
    assert(435*STRIDE+3*41==0x9c5bb);
    for(unsigned n=0;n<=100;n++){
        progress(n);
        for(int y=435;y<451;y++){
            const unsigned char *row=guarded+32+y*STRIDE;
            for(unsigned x=0;x<480;x++){
                const char *rgb=(x<40 || x>=440)?"\x09\x17\x28":
                    x<40+4*n?"\x60\xce\xff":"\x1b\x35\x55";
                assert(!memcmp(row+3*x,rgb,3));
            }
        }
    }
    for(int y=0;y<854;y++)for(int i=480*3;i<STRIDE;i++)
        assert(frame[STRIDE*y+i]==0xa5);
    for(unsigned i=0;i<32;i++)
        assert(guarded[i]==0xa5 && guarded[sizeof(guarded)-1-i]==0xa5);
    puts("PASS RGB888 progress 0..100, odd pixels, stride padding and guards");
}

int main(int argc,char **argv)
{
    assert(argc==3 && strlen(argv[2])==64);
    panel();
    struct flash state={0};
    /* In children only, freeze the reader and advance the clock by 60 s.
     * Unlocked must cancel, locked must stop with the request retained. */
    for(int i=1;i<=2;i++){
        fflush(stdout);
        pid_t pid=fork();
        assert(pid>=0);
        if(!pid){
            alarm(8);
            expired=i;
            struct media_job j={.current=1};
            verify_media(&j,&state,i==2);
            _exit(1);
        }
        int status;
        assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    puts("PASS media timeout before write and after interrupted install");
    zip_fd=-1;
    struct media_job absent={.current=1};
    assert(verify_media(&absent,&state,0)==E_DISK && !absent.cache);
    zip_fd=open(argv[1],O_RDONLY);
    assert(zip_fd>=0);
    struct bundle scanned;
    assert(!check_bundle(zip_fd,ky_public_key,1,&scanned,NULL,NULL));
    assert(!strcmp(scanned.id,argv[2]));
    struct media_job valid={.current=1};
    assert(verify_media(&valid,&state,0)==OK && valid.cache && media_progress==29);
    assert(valid.bundle.version==scanned.version && !strcmp(valid.bundle.id,argv[2]));
    struct ky_request req={.target=scanned.version};
    memcpy(req.id,scanned.id,sizeof(req.id));
    assert(compare_request(&req,&valid.bundle)==OK);
    req.target--;
    assert(compare_request(&req,&valid.bundle)==E_CHANGED);
    req.target++;
    req.id[63]^=1;
    assert(compare_request(&req,&valid.bundle)==E_CHANGED);
    free(valid.cache);
    close(zip_fd);
    puts("PASS missing disk, signed ZIP and matching scan/recovery manifest IDs");
}
