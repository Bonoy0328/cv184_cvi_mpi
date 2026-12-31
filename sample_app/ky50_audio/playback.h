#ifndef KY50_PLAYBACK_H
#define KY50_PLAYBACK_H
#include <stdio.h>
#include <string.h>

/* Shared by the UI settings reader and the standalone PCM player. */
enum { PLAY_BANDS=5, PLAY_FX_BYTES=96,
       PLAY_HZ_MIN=100, PLAY_HZ_MAX=10000, PLAY_HZ_STEP=50,
       PLAY_DB_MAX=6, PLAY_Q_MIN=3, PLAY_Q_MAX=50 };
struct playback_band { int hz,db,q10; };
struct playback_fx {
    int eq,compress;
    struct playback_band band[PLAY_BANDS];
};
#define SPEECH_BANDS {{250,-4,10},{500,-2,10},{1000,0,10},{2500,2,10},{4000,2,10}}
#define PLAY_FX_DEFAULTS {0,0,SPEECH_BANDS}
struct playback_settings {
    int filter;
    int gain_percent;
    int peak_percent;
    int low_hz,high_hz;
    struct playback_fx fx;
    int dnvqe;
};
enum { PLAY_GAIN_MAX=400, PLAY_PEAK_MAX=100,
       PLAY_LOW_MIN=100, PLAY_LOW_MAX=1000, PLAY_LOW_STEP=10,
       PLAY_HIGH_MIN=3000, PLAY_HIGH_MAX=10000, PLAY_HIGH_STEP=100 };
#define PLAYBACK_DEFAULTS {0,200,100,580,3900,PLAY_FX_DEFAULTS,1}

static inline int playback_fx_valid(const struct playback_fx *fx)
{
    if((unsigned)fx->eq>1 || (unsigned)fx->compress>1)return 0;
    for(int i=0;i<PLAY_BANDS;i++) {
        const struct playback_band *b=&fx->band[i];
        if(b->hz<PLAY_HZ_MIN || b->hz>PLAY_HZ_MAX || b->hz%PLAY_HZ_STEP ||
           b->db < -PLAY_DB_MAX || b->db>PLAY_DB_MAX ||
           b->q10<PLAY_Q_MIN || b->q10>PLAY_Q_MAX)return 0;
    }
    return 1;
}

/* Same canonical representation in the settings file and the child argv.
 * Integer tenths keep Q independent of the process locale. */
static inline int playback_fx_format(char *dst,const struct playback_fx *fx)
{
    if(!playback_fx_valid(fx))return -1;
    int n=snprintf(dst,PLAY_FX_BYTES,"%d,%d",fx->eq,fx->compress);
    if(n!=3)return -1;
    for(int i=0;i<PLAY_BANDS;i++) {
        const struct playback_band *b=&fx->band[i];
        int r=snprintf(dst+n,PLAY_FX_BYTES-n,",%d:%d:%d",b->hz,b->db,b->q10);
        if(r<0 || r>=PLAY_FX_BYTES-n)return -1;
        n+=r;
    }
    return n;
}

static inline int playback_fx_parse(const char *src,struct playback_fx *fx)
{
    char expected[PLAY_FX_BYTES];
    struct playback_fx x;
    if(strlen(src)>=PLAY_FX_BYTES || sscanf(src,"%1d,%1d",&x.eq,&x.compress)!=2)return -1;
    const char *p=src+3;
    for(int i=0;i<PLAY_BANDS;i++) {
        struct playback_band *b=&x.band[i];
        int used=0;
        if(sscanf(p,",%5d:%2d:%2d%n",&b->hz,&b->db,&b->q10,&used)!=3 || !used)return -1;
        p+=used;
    }
    if(*p || playback_fx_format(expected,&x)<0 || strcmp(src,expected))return -1;
    *fx=x;
    return 0;
}

static inline int playback_valid(const struct playback_settings *s)
{
    return playback_fx_valid(&s->fx) && (unsigned)s->dnvqe<=1 && (s->filter==0 || s->filter==1) &&
           s->gain_percent>=1 && s->gain_percent<=PLAY_GAIN_MAX &&
           s->peak_percent>=1 && s->peak_percent<=PLAY_PEAK_MAX &&
           s->low_hz>=PLAY_LOW_MIN && s->low_hz<=PLAY_LOW_MAX && !(s->low_hz%PLAY_LOW_STEP) &&
           s->high_hz>=PLAY_HIGH_MIN && s->high_hz<=PLAY_HIGH_MAX && !(s->high_hz%PLAY_HIGH_STEP);
}
#endif
