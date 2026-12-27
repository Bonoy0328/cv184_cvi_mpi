#ifndef KY50_INTERCOM_H
#define KY50_INTERCOM_H
#include <stdint.h>

/* Direct outbound SIP/UDP, one peer on a trusted LAN. */
enum call_state {
    CALL_IDLE, CALL_DIALING, CALL_RINGING, CALL_ACTIVE, CALL_AUDIO,
    CALL_ENDING, CALL_ENDED, CALL_BUSY, CALL_DECLINED, CALL_TIMEOUT,
    CALL_NETWORK, CALL_MEDIA, CALL_CONFIG, CALL_UNAVAILABLE, CALL_DISABLED
};
struct call_view {
    enum call_state state;
    unsigned seconds;
    int muted, level;
};
void call_start(const char *config_dir, int video);
void call_stop(void);
void call_control(int mute, int volume);
struct call_view call_status(void);
void call_close(void);
int call_wants_rgb(void);
void call_rgb(const uint8_t *nv12, uint64_t ms);
#endif
