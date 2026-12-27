/* Reopen both production GC2083 pipes. Never save images or open the LCD. */
#include <fcntl.h>
#include "media.h"
#include <stdio.h>
#include <sys/file.h>
#include <unistd.h>

int main(void)
{
    int lock=open("/tmp/ky50-sensor.lock",O_CREAT|O_CLOEXEC|O_RDWR,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB))return 2;
    setvbuf(stdout,NULL,_IOLBF,0);
    puts("CAMTEST SYS");
    int rc=media_system_start();
    if(!rc) {
        puts("CAMTEST start IR + RGB");
        rc=media_camera_start(CAMERA_RGB);
        unsigned n=0;
        for(int i=0;!rc&&i<90&&n<50;i++) {
            VIDEO_FRAME_INFO_S f={0};
            if(media_camera_get(&f))continue;
            if(media_camera_release(&f)){rc=1;break;}
            if(media_camera_get_ir(&f))continue;
            if(media_camera_release_ir(&f)){rc=1;break;}
            if(!n)puts("CAMTEST first RGB + IR");
            ++n;
        }
        printf("CAMTEST pairs=%u stop\n",n);
        media_camera_stop();
        if(n!=50)rc=1;
    }
    media_system_stop();
    printf("CAMTEST exit rc=%d\n",rc);
    close(lock);
    return rc!=0;
}
