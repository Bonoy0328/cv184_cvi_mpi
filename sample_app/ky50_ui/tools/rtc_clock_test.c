/* Simulate both interfaces and U7 without changing a system or hardware clock. */
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdarg.h>
#include <string.h>
#include <assert.h>
static int fake_ioctl(int fd,unsigned long request,...);
#define ioctl fake_ioctl
#define socket(domain,type,protocol) 900
#define close(fd) ((void)assert((fd)==900))
#include "../rtc_clock.c"
#undef close
#undef socket
#undef ioctl

static struct factory_rtc_sample rtc={2026,12,31,23,59,59,0,0};
static unsigned carrier,ipv4;
static int reading,query,query_rc,starts,writes,write_error;
static uint64_t ms;

static int fake_ioctl(int fd,unsigned long req,...)
{
    (void)fd;
    va_list args;
    va_start(args,req);
    struct ifreq *i=va_arg(args,struct ifreq *);
    va_end(args);
    unsigned bit=!strcmp(i->ifr_name,"eth0")?LAN:WLAN;
    assert(bit==LAN || !strcmp(i->ifr_name,"wlan0"));
    if (req==SIOCGIFFLAGS) i->ifr_flags=IFF_UP|((carrier&bit)?IFF_RUNNING:0);
    else {
        assert(req==SIOCGIFADDR);
        if (!(ipv4&bit)) return -1;
        ((struct sockaddr_in *)&i->ifr_addr)->sin_addr.s_addr=htonl(0xc0000201);
    }
    return 0;
}

uint64_t ui_monotonic_ms(void) { return ms; }
int factory_time_for_rtc(struct tm *t) { (void)t; assert(0); return -1; }
int __wrap_factory_rtc_read(struct factory_rtc_sample *s) { *s=rtc; return reading; }
int __wrap_factory_rtc_calibrate(struct factory_rtc_sample *s)
{
    assert(!query && !manual);
    writes++;
    if (write_error) return -EIO;
    rtc=(struct factory_rtc_sample){2027,1,1,0,0,0,0,0};
    *s=rtc;
    return 0;
}
int factory_time_running(void) { return query; }
void factory_time_cancel(void) { query=0; }
int factory_time_start(uint64_t now)
{
    assert(!manual && !query && (carrier&ipv4) && now==ms);
    query=1; starts++; return 0;
}
int factory_time_poll(uint64_t now,struct tm *local)
{
    (void)local;
    assert(!manual && query && now==ms);
    if (query_rc!=-EINPROGRESS) query=0;
    return query_rc;
}
static void advance(unsigned delta)
{
    ms+=delta;
    if (!manual) tick(ms);
}
int main(void)
{
    advance(0);
    assert(rtc_clock_display()==1798732799 && !starts && !writes);
    rtc.invalid=1; advance(500); assert(!rtc_clock_display());
    rtc.invalid=0; rtc.stopped=1; advance(500); assert(!rtc_clock_display());
    rtc.stopped=0; rtc.year=2000; advance(500); assert(!rtc_clock_display());
    rtc.year=2026; advance(500); assert(rtc_clock_display()==1798732799);
    reading=-EIO; advance(500); assert(rtc_clock_display()==1798732799);
    advance(3000); assert(!rtc_clock_display());
    reading=0; carrier=LAN; advance(500); advance(2000); assert(!starts);
    ipv4=LAN; advance(500); advance(1000); assert(query && starts==1);
    query_rc=-EINPROGRESS; advance(500); assert(!writes);
    query_rc=-ENETUNREACH; advance(500);
    assert(!query && !writes && rtc_clock_display()==1798732799);
    advance(9999); assert(!query);
    advance(1); assert(query && starts==2);
    query_rc=0; advance(500);
    assert(writes==1 && rtc_clock_display()==1798732800);
    advance(3600000); assert(starts==2 && writes==1);
    carrier=0; advance(500);
    carrier=ipv4=WLAN; advance(500); advance(1000); assert(query);
    carrier=0; advance(500); assert(!query && writes==1);
    carrier=WLAN; advance(500); advance(1000); advance(500);
    assert(starts==4 && writes==2);
    carrier=ipv4=LAN|WLAN; advance(500); advance(1000);
    assert(query && !rtc_clock_manual_begin() && !query);
    assert(rtc_clock_manual_begin()==-EBUSY);
    advance(11000); assert(!query && writes==2);
    rtc_clock_manual_end(); advance(500); assert(query);
    write_error=1; advance(500); assert(writes==3 && !query);
    write_error=0; advance(10000); advance(500); assert(writes==4);
    rtc_clock_stop();
    puts("PASS U7 offline display, UTC+8 midnight, LAN/WLAN reconnect, no duplicate writes, retry, manual exclusion");
}
