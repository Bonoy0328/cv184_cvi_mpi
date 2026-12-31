/* Exercise the production pipes without saving images or opening the LCD. */
#include <fcntl.h>
#include "media.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/file.h>
#include <unistd.h>

static unsigned long long ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000ULL+t.tv_nsec/1000000;
}

static void channel_status(void)
{
    FILE *f=fopen("/proc/soph/vi","r");
    if(!f)return;
    char line[512];int channels=0;
    while(fgets(line,sizeof(line),f)) {
        if(strstr(line,"VI CHN STATUS"))channels=1;
        else if(channels)fputs(line,stdout);
    }
    fclose(f);
}

int main(int argc,char **argv)
{
    int paced=argc==2&&!strcmp(argv[1],"--dvp-paced");
    int late=argc==2&&!strcmp(argv[1],"--dvp-late");
    int dvp=late||paced||(argc==2&&!strcmp(argv[1],"--dvp"));
    if(argc!=1&&!dvp)return 2;
    int lock=open("/tmp/ky50-sensor.lock",O_CREAT|O_CLOEXEC|O_RDWR,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB))return 2;
    setvbuf(stdout,NULL,_IOLBF,0);
    puts("CAMTEST SYS");
    int rc=media_system_start();
    if(!rc) {
        puts(dvp?"CAMTEST start IR + RGB + DVP":"CAMTEST start IR + RGB");
        unsigned long long begin=ms(),last=0,gap=0;
        rc=media_camera_start_mode(CAMERA_RGB,dvp&&!late);
        if(!rc&&late){usleep(400000);rc=media_camera_probe_dvp();}
        if(!rc&&dvp)rc=media_camera_dvp_status();
        printf("CAMTEST start_ms=%llu rc=%d\n",ms()-begin,rc);
        unsigned n=0,third=0;
        for(int i=0;!rc&&i<90&&n<50;i++) {
            VIDEO_FRAME_INFO_S f={0};
            if(media_camera_get(&f))continue;
            if(media_camera_release(&f)){rc=1;break;}
            if(media_camera_get_ir(&f))continue;
            if(media_camera_release_ir(&f)){rc=1;break;}
            if(dvp&&!media_camera_try_get_dvp(&f)) {
                unsigned long long now=ms();
                if(last && now-last>gap)gap=now-last;
                last=now;
                if(f.stVFrame.u32Width!=640||f.stVFrame.u32Height!=480||
                   f.stVFrame.enPixelFormat!=PIXEL_FORMAT_YUYV)rc=1;
                if(paced)usleep(32000); /* hold the buffer during preview processing */
                if(media_camera_release_dvp(&f))rc=1;
                ++third;
            }
            if(paced)usleep(40000); /* approximate inference input conversion & UI */
            if(!n)puts("CAMTEST first RGB + IR");
            ++n;
        }
        if(dvp) {
            channel_status();
            printf("CAMTEST dvp=%u max_gap_ms=%llu elapsed_ms=%llu\n",third,gap,ms()-begin);
            if(third<25||gap>300)rc=1;
        }
        printf("CAMTEST pairs=%u stop\n",n);
        begin=ms();
        media_camera_stop();
        printf("CAMTEST stop_ms=%llu\n",ms()-begin);
        if(n!=50)rc=1;
    }
    media_system_stop();
    printf("CAMTEST exit rc=%d\n",rc);
    close(lock);
    return rc!=0;
}
