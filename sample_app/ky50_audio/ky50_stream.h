#ifndef KY50_STREAM_H
#define KY50_STREAM_H
#include <linux/ioctl.h>
#include <linux/types.h>

/* One stream per open. Write 48 kHz stereo S16_LE after START. DRAIN waits
 * for the last frame. Closing without DRAIN cancels queued audio. */
struct ky50_stream_stats {
	__u64 first_ns;   /* CLOCK_MONOTONIC, first active DMA period */
	__u32 frames;
	__u32 gaps;       /* silent periods inserted after playback started */
};
#define KY50_STREAM_START _IO('K', 0x50)
#define KY50_STREAM_DRAIN _IOR('K', 0x51, struct ky50_stream_stats)
/* K13 duplex session. The kernel hard limit outlives the 180 s call timer
 * slightly, and does not change the factory recording or TTS limits. */
#define KY50_CALL_SECONDS 180
#define KY50_CALL_INPUT  _IO('K', 0x52)
#define KY50_CALL_OUTPUT _IO('K', 0x53)
#endif
