#ifndef KY50_DEVICE_LICENSE_H
#define KY50_DEVICE_LICENSE_H
#include <stdint.h>

/* SDK device_authorize 1 writes this path on CV184X. */
#define KY50_LICENSE_DIR "/mnt/cfg/ky50-ui/pva"
#define KY50_LICENSE_KEY KY50_LICENSE_DIR "/deviceID.key"
enum license_state {
    LICENSE_HIDDEN, LICENSE_REQUIRED, LICENSE_NO_NETWORK, LICENSE_REQUESTING,
    LICENSE_FAILED, LICENSE_TIMEOUT, LICENSE_VERIFIED
};

/* The main thread polls only after an explicit SDK licence check failure. */
enum license_state license_poll(uint64_t now,int request);
void license_stop(void);
#endif
