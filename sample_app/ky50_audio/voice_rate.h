#ifndef KY50_VOICE_RATE_H
#define KY50_VOICE_RATE_H

#include <stdint.h>
#include <string.h>

/* 7 kHz low-pass at 48 kHz, 97-tap Blackman-windowed sinc, unity DC, Q15.
 * sum(abs(voice_taps)) = 60297. Also use its three phases for 16 -> 24 kHz.
 * Each phase's absolute sum times 3 is <= 61269, safe for signed int32. */
static const int16_t voice_taps[]={
    0,0,0,0,1,2,3,-1,-6,-9,-3,9,19,14,-8,-33,-37,-7,42,70,41,-37,-108,-102,
    0,134,187,84,-125,-282,-227,47,356,429,136,-361,-672,-465,226,928,1008,178,
    -1154,-1979,-1268,1310,5002,8260,9557,8260,5002,1310,-1268,-1979,-1154,
    178,1008,928,226,-465,-672,-361,136,429,356,47,-227,-282,-125,84,187,134,
    0,-102,-108,-37,41,70,42,-7,-37,-33,-8,14,19,9,-3,-9,-6,-1,3,2,1,0,0,0,0
};
enum { VOICE_HISTORY=sizeof(voice_taps)/sizeof(voice_taps[0])-1 };
static int16_t voice_q15(int v)
{
    v=(v+16384)>>15;
    return v>32767?32767:v< -32768?-32768:v;
}

/* Keep one zero-initialized history per mono stream. */
enum { VOICE_HOP=160, VOICE_HISTORY_SIZE=VOICE_HISTORY/3+VOICE_HOP };
static inline void voice_16_to_24(int16_t history[VOICE_HISTORY_SIZE],
                                  const int16_t input[VOICE_HOP],
                                  int16_t replay[VOICE_HOP*3/2])
{
    int16_t *p=history+VOICE_HISTORY/3;
    memcpy(p,input,VOICE_HOP*sizeof(short));
    for(int i=0;i<3*VOICE_HOP;i+=2) {
        int sum=0;
        for(int j=i%3;j<=VOICE_HISTORY;j+=3)sum+=voice_taps[j]*p[(i-j)/3];
        replay[i/2]=voice_q15(sum*3);
    }
    memcpy(history,history+VOICE_HOP,VOICE_HISTORY/3*sizeof(short));
}

#endif
