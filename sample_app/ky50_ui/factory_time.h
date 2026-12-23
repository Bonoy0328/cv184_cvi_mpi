#ifndef KY50_FACTORY_TIME_H
#define KY50_FACTORY_TIME_H

#include <stdint.h>
#include <time.h>

/* Single owner, shared between automatic and manual mode via rtc_clock.
 * The network child is query-only, including on cancellation. */
int factory_time_start(uint64_t now_ms);
int factory_time_running(void);
int factory_time_poll(uint64_t now_ms, struct tm *beijing);
void factory_time_cancel(void);
int factory_time_for_rtc(struct tm *beijing);

#endif
