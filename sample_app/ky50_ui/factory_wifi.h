#ifndef KY50_FACTORY_WIFI_H
#define KY50_FACTORY_WIFI_H
#include <stdatomic.h>

struct wifi_result {
    unsigned count;
    int dbm;
    char ssid[33];
};
#define WIFI_TEST_LIMIT 30
struct wifi_state {
    int host, loaded, present, bound, wlan;
    unsigned vendor, device;
};
enum wifi_phase { WIFI_IDLE, WIFI_RUNNING, WIFI_STOPPING, WIFI_FINISHED };
struct wifi_report {
    struct wifi_state state;
    struct wifi_result scan;
    enum wifi_phase phase;
    int rc, repeat, attempt;
};
void factory_wifi_state(struct wifi_state *state);
int factory_wifi_scan(struct wifi_result *result, const atomic_int *cancel);
#endif
