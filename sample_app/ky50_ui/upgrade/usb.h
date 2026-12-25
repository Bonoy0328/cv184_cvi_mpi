#ifndef KY_USB_H
#define KY_USB_H
#include "package.h"
int usb_read(uint32_t current,struct bundle *b,progress_fn progress,unsigned char **cache);
#endif
