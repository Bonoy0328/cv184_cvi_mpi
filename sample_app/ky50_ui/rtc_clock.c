#include "rtc_clock.h"
#include "factory_time.h"
#include "factory_rtc.h"
#include "ui.h"
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

enum { LAN=1, WLAN=2 };
static pthread_t worker;
static atomic_int stopping;
static _Atomic(time_t) display;
static int created;

/* Only the worker touches the bus during automatic operation. The main
 * thread can take ownership for the whole two-sample factory test. */
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static int manual;
static struct {
    unsigned links,failures;
    uint64_t check_at,sync_at,last_good;
    int sampled;
} plan;

time_t rtc_clock_display(void) { return atomic_load(&display); }

static int ready(int fd,const char *name)
{
    struct ifreq iface={0};
    snprintf(iface.ifr_name,sizeof(iface.ifr_name),"%s",name);
    if (ioctl(fd,SIOCGIFFLAGS,&iface) ||
        (iface.ifr_flags&(IFF_UP|IFF_RUNNING))!=(IFF_UP|IFF_RUNNING) ||
        ioctl(fd,SIOCGIFADDR,&iface)) return 0;
    return ((struct sockaddr_in *)&iface.ifr_addr)->sin_addr.s_addr!=INADDR_ANY;
}

static unsigned links_up(void)
{
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if (fd<0) return 0;
    unsigned mask=(ready(fd,"eth0")?LAN:0)|(ready(fd,"wlan0")?WLAN:0);
    close(fd);
    return mask;
}

static void publish(int rc,const struct factory_rtc_sample *t,uint64_t now)
{
    time_t old=rtc_clock_display();
    int64_t utc=rc?0:factory_rtc_utc(t);
    if ((time_t)utc!=utc) utc=0;
    if (utc) plan.last_good=now;
    /* A transient I2C error must not flash the pending label. An explicit
     * invalid date, VL or STOP flag invalidates the display immediately. */
    else if (rc && rc!=-EBADMSG && old && now-plan.last_good<3000) return;
    if (!plan.sampled || !!utc!=!!old) {
        if (utc)
            printf("RTC_DISPLAY source=U7 %04d-%02d-%02d %02d:%02d:%02d\n",
                   t->year,t->month,t->day,t->hour,t->minute,t->second);
        else printf("RTC_DISPLAY pending rc=%d\n",rc);
    }
    plan.sampled=1;
    atomic_store(&display,(time_t)utc);
}

static void retry(uint64_t now,int rc)
{
    unsigned seconds=plan.failures==0?10:plan.failures==1?60:300;
    plan.failures++;
    plan.sync_at=now+seconds*1000;
    printf("RTC_AUTO rc=%d retry_sec=%u\n",rc,seconds);
}

static void tick(uint64_t now)
{
    struct factory_rtc_sample t;
    int rc=factory_rtc_read(&t);
    publish(rc,&t,now);
    if (now>=plan.check_at) {
        unsigned links=links_up();
        plan.check_at=now+500;
        if (links!=plan.links) {
            /* Discard an in-flight result if its route changed. Allow DHCP
             * a moment to install routes and DNS before the first query. */
            factory_time_cancel();
            plan.links=links;
            plan.failures=0;
            plan.sync_at=links?now+1000:0;
            printf("RTC_AUTO eth=%d wifi=%d\n",!!(links&LAN),!!(links&WLAN));
        }
    }
    if (factory_time_running()) {
        struct tm local;
        rc=factory_time_poll(now,&local);
        if (rc==-EINPROGRESS) return;
        if (!rc) {
            rc=factory_rtc_calibrate(&t);
            if (!rc) {
                publish(0,&t,now);
                printf("RTC_AUTO verified U7 %04d-%02d-%02d %02d:%02d:%02d\n",
                       t.year,t.month,t.day,t.hour,t.minute,t.second);
                plan.failures=0;
            }
        }
        if (rc) retry(now,rc);
    } else if (plan.sync_at && now>=plan.sync_at) {
        plan.sync_at=0;
        rc=factory_time_start(now);
        if (rc) retry(now,rc);
        else printf("RTC_AUTO querying NTP\n");
    }
}

static void *clock_worker(void *arg)
{
    (void)arg;
    while (!atomic_load(&stopping)) {
        pthread_mutex_lock(&gate);
        if (!manual) tick(ui_monotonic_ms());
        pthread_mutex_unlock(&gate);
        usleep(250000);
    }
    return NULL;
}

void rtc_clock_start(void)
{
    atomic_store(&stopping,0);
    atomic_store(&display,0);
    int rc=pthread_create(&worker,NULL,clock_worker,NULL);
    created=!rc;
    if (rc) fprintf(stderr,"RTC_DISPLAY worker rc=%d\n",rc);
}

int rtc_clock_manual_begin(void)
{
    if (pthread_mutex_trylock(&gate)) return -EBUSY;
    if (manual) { pthread_mutex_unlock(&gate); return -EBUSY; }
    manual=1;
    if (factory_time_running()) {
        factory_time_cancel();
        plan.sync_at=ui_monotonic_ms()+10000;
    }
    pthread_mutex_unlock(&gate);
    return 0;
}

void rtc_clock_manual_end(void)
{
    pthread_mutex_lock(&gate);
    if (manual) {
        factory_time_cancel();
        manual=0;
    }
    pthread_mutex_unlock(&gate);
}

void rtc_clock_stop(void)
{
    atomic_store(&stopping,1);
    if (created) pthread_join(worker,NULL);
    created=0;
    factory_time_cancel();
}
