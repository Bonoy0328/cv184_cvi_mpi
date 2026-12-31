#ifndef KY50_VOICE_FX_H
#define KY50_VOICE_FX_H

#include <stdint.h>
#include "playback.h"

/* One instance per playback. Feed each source sample exactly once, before
 * the overlapping FIR and limiter windows. A null output means bypass. */
struct voice_fx {
    void *peak[PLAY_BANDS], *compressor, *dn;
    unsigned blocks, changed;
};
enum { DN_BLOCK=160 };

#ifdef KY50_CVI_FX
int voice_fx_init(struct voice_fx *ctx,const struct playback_fx *fx,int dnvqe);
int voice_fx_process(struct voice_fx *ctx,const int16_t *in,int32_t *out,unsigned frames);
void voice_fx_close(struct voice_fx *ctx);
#else
/* The SDK supplies no x86 library. Host tests should never report an
 * enhanced render as successful when only the FIR path is available. */
static inline int voice_fx_init(struct voice_fx *ctx,const struct playback_fx *fx,int dnvqe)
{
    (void)ctx;
    if(!dnvqe && !fx->eq && !fx->compress)return 0;
    fprintf(stderr,"CV184X DSP requires an ARM build\n");
    return -1;
}
static inline int voice_fx_process(struct voice_fx *ctx,const int16_t *in,int32_t *out,unsigned frames)
{
    (void)ctx;(void)in;(void)out;(void)frames;
    return -1;
}
static inline void voice_fx_close(struct voice_fx *ctx){(void)ctx;}
#endif
#endif
