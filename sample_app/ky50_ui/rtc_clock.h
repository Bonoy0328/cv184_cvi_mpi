#ifndef KY50_RTC_CLOCK_H
#define KY50_RTC_CLOCK_H
#include <time.h>

void rtc_clock_start(void);
void rtc_clock_stop(void);
/* UTC seconds obtained from U7. Zero selects the existing pending display. */
time_t rtc_clock_display(void);
/* Reserve the shared NTP client and U7 for a factory operation. */
int rtc_clock_manual_begin(void);
void rtc_clock_manual_end(void);
#endif
