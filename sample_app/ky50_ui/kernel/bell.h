#ifndef KY50_BELL_H
#define KY50_BELL_H
#include <linux/ioctl.h>

/* /dev/ky50-io: no parameters, no changes to the existing Wiegand ABI. */
#define KY50_BELL_PULSE  _IO('K', 0x50) /* one second, non-retriggerable */
#define KY50_BELL_ACTIVE _IO('K', 0x51) /* 1 active, 0 off, negative on fault */
#define KY50_BELL_STOP   _IO('K', 0x52)
#endif
