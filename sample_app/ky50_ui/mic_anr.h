#ifndef KY50_MIC_ANR_H
#define KY50_MIC_ANR_H
#include <stdint.h>

/* One session owns the SDK handle, resampler state and optional A/B samples.
 * The caller owns the 24 kHz replay descriptor. All calls run on the UI thread. */
enum { MIC_PERIOD_MS=20, MIC_PERIOD_FRAMES=960, MIC_PERIOD_LIMIT=30000/MIC_PERIOD_MS };
struct mic_anr;
struct mic_anr *mic_anr_open(int replay_fd);
int mic_anr_push(struct mic_anr *s,const int16_t *mono48,unsigned *peak);
int mic_anr_finish(struct mic_anr *s);
void mic_anr_close(struct mic_anr *s);
#endif
