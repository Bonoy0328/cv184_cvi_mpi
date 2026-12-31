#include "settings.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { SPEAKER_BYTES=64+PLAY_FX_BYTES };
enum { BASIC, FX, DN };
static int playback_format(char *data,size_t size,const struct playback_settings *s,int version)
{
    char fx[PLAY_FX_BYTES];
    if(playback_fx_format(fx,&s->fx)<0)return -1;
    return snprintf(data,size,"filter=%d gain=%d peak=%d low=%d high=%d%s%s%s\n",
        s->filter,s->gain_percent,s->peak_percent,s->low_hz,s->high_hz,
        version>=FX?" fx=":"",version>=FX?fx:"",
        version>=DN?(s->dnvqe?" dnvqe=1":" dnvqe=0"):"");
}

int playback_load(const char *dir,struct playback_settings *s)
{
    *s=(struct playback_settings)PLAYBACK_DEFAULTS;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return errno==ENOENT?0:-1;
    int fd=openat(d,"speaker",O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    int err=errno;
    close(d);
    if(fd<0)return err==ENOENT?0:-1;
    char data[SPEAKER_BYTES],expected[SPEAKER_BYTES];
    ssize_t n=read(fd,data,sizeof(data)-1);
    close(fd);
    if(n<=0)return -1;
    data[n]=0;
    struct playback_settings tmp=PLAYBACK_DEFAULTS;
    int version=BASIC;
    char *extra=strstr(data," fx=");
    if(extra) {
        if(data[n-1]!='\n')return -1;
        version=FX;
        char *end=strstr(extra," dnvqe=");
        if(end) {
            if(sscanf(end," dnvqe=%1d",&tmp.dnvqe)!=1)return -1;
            version=DN;
        } else end=data+n-1;
        char saved=*end;
        *end=0;
        if(playback_fx_parse(extra+4,&tmp.fx))return -1;
        *end=saved;
    }
    if(sscanf(data,"filter=%1d gain=%3d peak=%3d low=%4d high=%5d",&tmp.filter,&tmp.gain_percent,
              &tmp.peak_percent,&tmp.low_hz,&tmp.high_hz)!=5 ||
       !playback_valid(&tmp) || playback_format(expected,sizeof(expected),&tmp,version)!=n ||
       memcmp(data,expected,n))return -1;
    *s=tmp;
    return 0;
}

int playback_save(const char *dir,const struct playback_settings *s)
{
    if(!playback_valid(s)){errno=EINVAL;return -1;}
    if(mkdir(dir,0755)&&errno!=EEXIST)return -1;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0)return -1;
    int fd=openat(d,"speaker.tmp",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);
    int rc=-1;
    if(fd>=0) {
        char data[SPEAKER_BYTES];
        int n=playback_format(data,sizeof(data),s,DN);
        int ok=write(fd,data,n)==n && !fsync(fd);
        if(close(fd))ok=0;
        if(ok && !renameat(d,"speaker.tmp",d,"speaker") && !fsync(d))rc=0;
        if(rc)unlinkat(d,"speaker.tmp",0);
    }
    close(d);
    return rc;
}

const char *camera_source_name(enum camera_source source)
{
    static const char *names[]={"RGB","IR","DVP"};
    return (unsigned)source<CAMERA_SOURCE_COUNT?names[source]:"unknown";
}
int settings_load(const char *dir,enum camera_source *source)
{
    *source=CAMERA_RGB;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(d<0) return errno==ENOENT?0:-1;
    int fd=openat(d,"display-source",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);close(d);
    if(fd<0) return errno==ENOENT?0:-1;
    char data[16]={0};ssize_t n=read(fd,data,sizeof(data)-1);close(fd);
    if(n<=0) return -1;
    for(int i=0;i<CAMERA_SOURCE_COUNT;i++) {
        char expected[16];snprintf(expected,sizeof(expected),"%s\n",camera_source_name(i));
        if(n==(ssize_t)strlen(expected)&&!memcmp(data,expected,n)) { *source=i;return 0; }
    }
    errno=EINVAL;return -1;
}
/* Only call after receiving and rendering a frame from the selected sensor.
 * No write on every frame/click. File+directory sync and atomic replacement. */
int settings_save(const char *dir,enum camera_source source)
{
    if((unsigned)source>=CAMERA_SOURCE_COUNT) { errno=EINVAL;return -1; }
    if(mkdir(dir,0755)&&errno!=EEXIST) return -1;
    int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(d<0) return -1;
    int fd=openat(d,"display-source.tmp",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);
    int rc=-1;
    if(fd>=0) {
        char data[16];int n=snprintf(data,sizeof(data),"%s\n",camera_source_name(source));
        int ok=write(fd,data,n)==n && !fsync(fd);
        if(close(fd)) ok=0;
        if(ok&&!renameat(d,"display-source.tmp",d,"display-source")&&!fsync(d)) rc=0;
    }
    if(rc) unlinkat(d,"display-source.tmp",0);
    close(d);return rc;
}
