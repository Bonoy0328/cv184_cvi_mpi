#ifndef KY50_ONLINE_H
#define KY50_ONLINE_H
#include "package.h"
#define KY_RAM "/ky50-ram"
#define KY_WRITER "/system/ky50-ui/ky50_ram_init"
#define KY_ARCHIVE "/firmware.zip"
#define KY_SCREEN "/screen.argb"
#define KY_SCREEN_ROWS 626
#define KY_MAX_ZIP (72u*1024*1024)
int copy_zip(int fd,int out,progress_fn progress);
int usb_stage(int out,progress_fn progress);
int online_stage(uint32_t current,const char *id,struct bundle *b,progress_fn progress);
int online_display(int in,int ready);
#endif
