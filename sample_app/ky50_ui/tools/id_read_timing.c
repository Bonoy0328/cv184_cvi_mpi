/* Cold reads on a stationary tag. Each close stops the carrier. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static int argument(const char *s, int min, int max)
{
    char *end;
    long v=strtol(s,&end,10);
    if(!*s || *end || v<min || v>max) {
        fprintf(stderr,"Expected an integer in [%d, %d]\n",min,max);
        exit(2);
    }
    return (int)v;
}

static uint64_t now_us(void)
{
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)) {
        perror("clock_gettime");
        exit(2);
    }
    return (uint64_t)ts.tv_sec*1000000+ts.tv_nsec/1000;
}

int main(int argc, char **argv)
{
    if(argc!=4) {
        fprintf(stderr,"Usage: %s count timeout_ms gap_after_close_ms\n",argv[0]);
        return 2;
    }
    int count=argument(argv[1],1,10000);
    int timeout=argument(argv[2],1,60000);
    int gap=argument(argv[3],0,60000);
    int missed=0;
    for(int i=1;i<=count;i++) {
        unsigned char uid[5];
        uint64_t start=now_us();
        int fd=open("/dev/ky50-id",O_RDONLY|O_NONBLOCK|O_CLOEXEC);
        if(fd<0) { perror("open");return 2; }
        uint64_t opened=now_us();
        struct pollfd pfd={.fd=fd,.events=POLLIN};
        int rc=poll(&pfd,1,timeout);
        if(rc<0) { perror("poll");close(fd);return 2; }
        if(rc) {
            ssize_t n=read(fd,uid,sizeof(uid));
            if(n!=(ssize_t)sizeof(uid)) {
                if(n>=0)errno=EIO;
                perror("read");close(fd);return 2;
            }
        }
        uint64_t end=now_us();
        if(close(fd)) { perror("close");return 2; }
        printf("trial=%d open_us=%llu time_us=%llu ",i,
               (unsigned long long)(opened-start),(unsigned long long)(end-start));
        if(rc)
            printf("uid=%02X%02X%02X%02X%02X\n",uid[0],uid[1],uid[2],uid[3],uid[4]);
        else {
            puts("none");
            missed++;
        }
        fflush(stdout);
        if(i<count && gap) {
            struct timespec delay={.tv_sec=gap/1000,.tv_nsec=(gap%1000)*1000000L};
            while(nanosleep(&delay,&delay) && errno==EINTR) {}
        }
    }
    return missed!=0;
}
