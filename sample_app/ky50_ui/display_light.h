#pragma once
#include <stdint.h>

typedef struct {
    int back_s, saver_s, sleep_min; /* zero disables the timer */
    int lcd, automatic, white, sensitivity;
} DisplayLight;
#define DISPLAY_LIGHT_DEFAULTS {0,60,10,150,1,6,115}
int light_valid(const DisplayLight *s);
int light_load(const char *dir,DisplayLight *out);
int light_save(const char *dir,const DisplayLight *s);

/* Called on the UI thread. Only new RGB AE readings update the filter. */
typedef struct {
    uint64_t sampled, hold_until, lit_since, bright_since;
    int initialized, lv100, dark, active, before, rise;
} LightMeter;
void light_sample(LightMeter *m,int lv100,uint64_t now);
int light_target(LightMeter *m,const DisplayLight *s,uint64_t now,int presence,int call,int allowed);
