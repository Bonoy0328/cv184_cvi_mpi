#ifndef KY50_WLAN_H
#define KY50_WLAN_H
#include <stdint.h>

#ifndef WLAN_DIR
#define WLAN_DIR "/mnt/cfg/ky50-ui"
#endif
#define WLAN_FILE WLAN_DIR "/wlan0.conf"
#define WLAN_MAX 48
enum wlan_security { WLAN_OPEN, WLAN_PSK, WLAN_OTHER };
enum wlan_command { WLAN_SCAN, WLAN_JOIN, WLAN_DISCONNECT, WLAN_FORGET, WLAN_REJOIN };
enum wlan_phase { WLAN_IDLE, WLAN_ASSOC, WLAN_DHCP, WLAN_ONLINE, WLAN_RETRY };
enum wlan_error { WLAN_OK, WLAN_RADIO, WLAN_SERVICE, WLAN_SCAN_FAIL, WLAN_AUTH,
                  WLAN_TIMEOUT, WLAN_NO_LEASE, WLAN_SAVE_FAIL, WLAN_FORGET_FAIL, WLAN_BAD_KEY };
/* Preserve SSID bytes independently of their human-readable representation. */
struct wlan_ap {
    char name[33],hex[65];
    int dbm;
    enum wlan_security security;
};
struct wlan_request {
    enum wlan_command cmd;
    struct wlan_ap ap;
    char pass[65];
};
struct wlan_status {
    enum wlan_phase phase;
    enum wlan_error error;
    int scanning, count;
    char ip[16];
    struct wlan_ap current,saved,ap[WLAN_MAX];
};
static inline int wlan_valid_pass(const char *s)
{
    int hex=1,n=0;
    for(;n<=64 && s[n];n++) {
        char c=s[n];
        if(c<32 || c>126)return 0;
        if(!(c>='0'&&c<='9') && !(c>='A'&&c<='F') && !(c>='a'&&c<='f'))hex=0;
    }
    return (n>=8 && n<=63) || (n==64 && hex);
}
int wlan_send(const struct wlan_request *req);
int wlan_poll(struct wlan_status *state);
void wlan_init(void);
void wlan_exit(void);
#endif
