#ifndef KY50_CALL_MEDIA_H
#define KY50_CALL_MEDIA_H
#include <stdint.h>
#include <stdatomic.h>
#include <stddef.h>

struct rtp_session {
    int fd, pt;
    uint16_t seq;
    uint32_t ssrc, ts, packets, bytes;
};
struct call_media {
    struct rtp_session audio, video;
    atomic_int stop, failed, mute, level;
};
int rtp_send(struct rtp_session *r,int marker,const uint8_t *p,size_t n);
int rtp_h264(struct rtp_session *r,const uint8_t *data,size_t n);
int rtp_voice(const uint8_t *data,size_t n,int pt,uint32_t *ts,const uint8_t **payload);
uint8_t g711_encode(int sample, int pt);
int16_t g711_decode(uint8_t code, int pt);
void *call_sound(void *);
void *call_video(void *);
#endif
