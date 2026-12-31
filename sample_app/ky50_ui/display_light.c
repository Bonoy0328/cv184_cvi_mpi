#include "display_light.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int light_valid(const DisplayLight *s)
{
    return s->back_s>=0 && s->back_s<=3600 && s->saver_s>=0 && s->saver_s<=3600 &&
           s->sleep_min>=0 && s->sleep_min<=120 &&
           (!s->sleep_min || s->sleep_min*60>s->saver_s) &&
           s->lcd>=1 && s->lcd<=255 && (s->automatic==0 || s->automatic==1) &&
           s->white>=1 && s->white<=10 && s->sensitivity>=1 && s->sensitivity<=255;
}

static int encode(char buf[64],const DisplayLight *s)
{
    return snprintf(buf,64,"v1 %d %d %d %d %d %d %d\n",s->back_s,s->saver_s,s->sleep_min,
                    s->lcd,s->automatic,s->white,s->sensitivity);
}

int light_load(const char *dir,DisplayLight *out)
{
    *out=(DisplayLight)DISPLAY_LIGHT_DEFAULTS;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return errno==ENOENT?0:-1;
    int fd=openat(d,"display-light",O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    int err=errno;
    close(d);
    if(fd<0)return err==ENOENT?0:-1;
    char buf[65],canonical[64];
    ssize_t n=read(fd,buf,sizeof(buf)-1);
    close(fd);
    if(n<=0)return -1;
    buf[n]=0;
    DisplayLight t;
    if(sscanf(buf,"v1 %4d %4d %3d %3d %1d %2d %3d",&t.back_s,&t.saver_s,&t.sleep_min,
              &t.lcd,&t.automatic,&t.white,&t.sensitivity)!=7 || !light_valid(&t) ||
       encode(canonical,&t)!=n || memcmp(canonical,buf,n))return -1;
    *out=t;
    return 0;
}

int light_save(const char *dir,const DisplayLight *s)
{
    if(!light_valid(s)){errno=EINVAL;return -1;}
    if(mkdir(dir,0755)&&errno!=EEXIST)return -1;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return -1;
    int fd=openat(d,"display-light.tmp",O_WRONLY|O_CREAT|O_TRUNC|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC,0600);
    int rc=-1;
    if(fd>=0){
        char buf[64];int n=encode(buf,s);
        int ok=write(fd,buf,n)==n && !fsync(fd);
        if(close(fd))ok=0;
        if(ok&&!renameat(d,"display-light.tmp",d,"display-light")&&!fsync(d))rc=0;
        if(rc)unlinkat(d,"display-light.tmp",0);
    }
    close(d);
    return rc;
}

void light_sample(LightMeter *m,int lv100,uint64_t now)
{
    if(!m->initialized||now-m->sampled>1200)m->lv100=lv100;
    else m->lv100=(2*m->lv100+lv100)/3;
    m->initialized=1;
    m->sampled=now;
}

/* The light is in the camera's field of view. Estimate its contribution
 * during settling and require sustained extra light before switching off. */
int light_target(LightMeter *m,const DisplayLight *s,uint64_t now,int presence,int call,int allowed)
{
    int threshold=400+(s->sensitivity-115)*5;
    if(!allowed || !s->automatic || !m->initialized || now-m->sampled>1200){
        m->hold_until=0;m->active=m->dark=0;
        return 0;
    }
    /* A call never carries a previous detection into the hang-up screen. */
    if(call)m->hold_until=0;
    if(!m->active){
        if(m->lv100<=threshold)m->dark=1;
        if(m->lv100>=threshold+70)m->dark=0;
        if(!m->dark||(!call&&!presence))return 0;
        m->active=1;m->lit_since=now;m->before=m->lv100;
        m->rise=0;m->bright_since=0;
    }
    if(presence && !call)m->hold_until=now+3000;
    if(now-m->lit_since<1600){
        if(m->lv100-m->before>m->rise)m->rise=m->lv100-m->before;
    }else if(m->lv100-m->rise>threshold+100){
        if(!m->bright_since)m->bright_since=now;
        if(now-m->bright_since>=1500)m->dark=0;
    }else m->bright_since=0;
    if(!m->dark || (!call && now>=m->hold_until)){
        m->active=0;
        return 0;
    }
    return s->white;
}
