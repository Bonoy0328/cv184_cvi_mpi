#ifndef KY50_FACTORY_RTC_H
#define KY50_FACTORY_RTC_H

#include <stdint.h>

/* U7 SD8564 stores Beijing civil time. Only calibrate from a trusted clock. */
struct factory_rtc_sample {
    int year, month, day, hour, minute, second;
    int stopped, invalid;
};

int factory_rtc_decode(const uint8_t registers[9], struct factory_rtc_sample *out);
int factory_rtc_read(struct factory_rtc_sample *out);
int64_t factory_rtc_utc(const struct factory_rtc_sample *sample);
int factory_rtc_calibrate(struct factory_rtc_sample *out);
int factory_rtc_elapsed(const struct factory_rtc_sample *a, const struct factory_rtc_sample *b);
#endif
