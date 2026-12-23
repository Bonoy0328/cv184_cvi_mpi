#include "factory_rtc.h"
#include "factory_time.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <time.h>

static int bcd(unsigned raw)
{
    if ((raw & 15) > 9 || (raw >> 4) > 9) return -1;
    return (int)((raw >> 4) * 10 + (raw & 15));
}

static int days_in_month(int year, int month)
{
    static const int days[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    return days[month] + (month == 2 && year % 4 == 0);
}

int factory_rtc_decode(const uint8_t r[9], struct factory_rtc_sample *t)
{
    *t = (struct factory_rtc_sample){
        .year = 2000 + bcd(r[8]), .month = bcd(r[7] & 31), .day = bcd(r[5] & 63),
        .hour = bcd(r[4] & 63), .minute = bcd(r[3] & 127), .second = bcd(r[2] & 127),
        .stopped = !!(r[0] & 0x20), .invalid = !!(r[2] & 0x80)
    };
    if (t->year < 2000 || t->month < 1 || t->month > 12 || t->day < 1 ||
        t->day > days_in_month(t->year,t->month) || t->hour < 0 || t->hour > 23 ||
        t->minute < 0 || t->minute > 59 || t->second < 0 || t->second > 59)
        return -EBADMSG;
    return 0;
}

int factory_rtc_read(struct factory_rtc_sample *out)
{
    enum { SD8564 = 0x51 };
    uint8_t first = 0, data[9];
    struct i2c_msg msgs[] = {
        {.addr=SD8564,.len=1,.buf=&first},
        {.addr=SD8564,.flags=I2C_M_RD,.len=sizeof(data),.buf=data}
    };
    struct i2c_rdwr_ioctl_data xfer = {.msgs=msgs,.nmsgs=2};
    int fd = open("/dev/i2c-0",O_RDWR|O_CLOEXEC);
    if (fd < 0) return -errno;
    /* I2C_SLAVE checks ownership. Only set the register pointer before reading. */
    int rc = ioctl(fd,I2C_SLAVE,SD8564);
    if (rc >= 0) rc = ioctl(fd,I2C_RDWR,&xfer);
    int err = rc < 0 ? -errno : rc == 2 ? 0 : -EIO;
    close(fd);
    return err ? err : factory_rtc_decode(data,out);
}

static int64_t seconds(const struct factory_rtc_sample *t)
{
    int years = t->year - 2000;
    int days = years * 365 + (years + 3)/4 + t->day - 1;
    for (int m = 1; m < t->month; m++) days += days_in_month(t->year,m);
    return (int64_t)days * 86400 + t->hour * 3600 + t->minute * 60 + t->second;
}

/* The UI takes Unix seconds and adds UTC+8 when formatting. Use the
 * decoded calendar, independent of the process timezone and RTC weekday. */
int64_t factory_rtc_utc(const struct factory_rtc_sample *t)
{
    if (t->invalid || t->stopped || t->year<2024 || t->year>2099) return 0;
    return seconds(t)+946684800LL-8*3600;
}

int factory_rtc_elapsed(const struct factory_rtc_sample *a, const struct factory_rtc_sample *b)
{
    int64_t delta = seconds(b) - seconds(a);
    return delta < 0 || delta > 60 ? -1 : (int)delta;
}

static uint8_t to_bcd(int n)
{
    return (uint8_t)((n/10 << 4) | (n%10));
}

/* Same UTC+8 convention as ui_time_text(). Never write a boot-time default
 * or use the SoC RTC as an independent time reference. */
int factory_rtc_calibrate(struct factory_rtc_sample *out)
{
    struct tm now;
    int sync = factory_time_for_rtc(&now);
    if (sync) return sync;
    uint8_t data[] = {2, to_bcd(now.tm_sec), to_bcd(now.tm_min), to_bcd(now.tm_hour),
                      to_bcd(now.tm_mday), (uint8_t)now.tm_wday, to_bcd(now.tm_mon+1),
                      to_bcd(now.tm_year-100)};
    int fd = open("/dev/i2c-0",O_RDWR|O_CLOEXEC);
    if (fd < 0) return -errno;
    int rc = ioctl(fd,I2C_SLAVE,0x51);
    if (!rc) rc = write(fd,data,sizeof(data));
    int err = rc < 0 ? -errno : rc == sizeof(data) ? 0 : -EIO;
    close(fd);
    if (err) return err;
    err = factory_rtc_read(out);
    if (err) return err;
    struct factory_rtc_sample target = {
        .year=now.tm_year+1900, .month=now.tm_mon+1, .day=now.tm_mday,
        .hour=now.tm_hour, .minute=now.tm_min, .second=now.tm_sec
    };
    int dt = factory_rtc_elapsed(&target,out);
    return out->invalid || out->stopped || dt < 0 || dt > 1 ? -EIO : 0;
}
