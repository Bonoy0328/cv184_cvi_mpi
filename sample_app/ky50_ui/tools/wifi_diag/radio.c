/* Run exactly the factory scan without starting a second UI or logging SSIDs. */
#include "factory_wifi.h"
#include <inttypes.h>
#include <stdio.h>
#include <time.h>

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int main(void)
{
    atomic_int cancel = 0;
    struct wifi_result result = {0};
    int64_t start = now_ms();
    int rc = factory_wifi_scan(&result, &cancel);
    printf("factory_wifi_scan rc=%d count=%u", rc, result.count);
    if (result.count)
        printf(" strongest_dbm=%d", result.dbm);
    printf(" time_ms=%" PRId64 "\n", now_ms() - start);
    return rc != 0;
}
