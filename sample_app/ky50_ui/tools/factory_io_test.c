/* Fake /dev/ky50-io and Wi-Fi. No GPIO or network access in this test. */
#include <unistd.h>
#include "factory_io.h"
#include "access.h"
#include "relay_control.h"
#include "rtc_clock.h"
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include "factory_wifi.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include "kernel/wiegand.h"
#include "kernel/bell.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
static struct ky50_inputs snapshot;
static int read_fault,relay_calls,relay_seconds,relay_error;
static char status[160];
static AccessSnapshot state;
const AccessSnapshot *ui_access_state(void){return &state;}
void ui_factory_status(const char *text){snprintf(status,sizeof(status),"%s",text);}
int relay_control_pulse(int seconds)
{
    relay_calls++;
    relay_seconds=seconds;
    return relay_error;
}
static char fields[IO_FIELDS][150];
static int tx=-1;
static int bell_count,bell_on,bell_stops,bell_error;
static int closed,rtc_reads;
static int tamper_raw,tamper_flags,tamper_fault,tamper_open,tamper_reads,tamper_level;
static enum tamper_stage stage;
static int locked, probe_loaded, response;
static atomic_int calls;
static struct wifi_report report;
int __wrap_mkdir(const char *path,mode_t mode)
{
    assert(!strcmp(path,"/run/ky50-wifi-test.lock") && mode==0700);
    if (locked) {errno=EEXIST;return -1;}
    locked=1;return 0;
}
int __wrap_rmdir(const char *path)
{
    assert(locked && !strcmp(path,"/run/ky50-wifi-test.lock"));
    locked=0;return 0;
}
int __wrap_access(const char *path,int mode)
{
    assert(!strcmp(path,"/sys/module/ky50_sdprobe") && mode==F_OK);
    return probe_loaded?0:-1;
}
void factory_wifi_state(struct wifi_state *s)
{
    *s=(struct wifi_state){.host=1,.loaded=1,.present=response==-ENXIO || !response,
                           .bound=!response,.wlan=!response};
}
int factory_wifi_scan(struct wifi_result *result,const atomic_int *cancel)
{
    atomic_fetch_add(&calls,1);
    if (response==-ECANCELED) while (!atomic_load(cancel)) usleep(500);
    *result=(struct wifi_result){0};
    if (!response) *result=(struct wifi_result){.count=3,.dbm=-54,.ssid="lab"};
    return response;
}
void ui_wifi_update(const struct wifi_report *r){report=*r;}
static void wait_wifi(enum ui_page page)
{
    for (int i=0;i<1000 && locked;i++) {
        usleep(1000);
        factory_io_poll(page,UI_ACTION_NONE,20000+i);
    }
    assert(!locked);
}
static void wifi_test(void)
{
    response=-ENODEV;
    factory_io_poll(UI_WIFI,UI_ACTION_NONE,18000);
    assert(report.phase==WIFI_IDLE && report.state.host && !calls);
    locked=1;
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI,18001);
    assert(locked && report.rc==-EBUSY && !calls);
    locked=0;probe_loaded=1;
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI,18002);
    assert(!locked && report.rc==-EBUSY && !calls);
    probe_loaded=0;
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI_REPEAT,18003);
    wait_wifi(UI_WIFI);
    assert(report.phase==WIFI_FINISHED && report.rc==-ENODEV &&
           report.attempt==WIFI_TEST_LIMIT && calls==WIFI_TEST_LIMIT);
    calls=0;response=-ENXIO;
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI_REPEAT,18004);
    wait_wifi(UI_WIFI);
    assert(report.state.present && report.rc==-ENXIO && !calls);
    response=0;
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI,18005);
    wait_wifi(UI_WIFI);
    assert(!report.rc && calls==1 && report.scan.count==3 && !strcmp(report.scan.ssid,"lab"));
    response=-ECANCELED;
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI_REPEAT,18006);
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI_STOP,18007);
    wait_wifi(UI_WIFI);
    assert(report.rc==-ECANCELED && !report.scan.count);
    factory_io_poll(UI_WIFI,UI_ACTION_WIFI,18008);
    wait_wifi(UI_FACTORY);
    assert(report.phase==WIFI_RUNNING); /* No delivery to the old page. */
    factory_io_poll(UI_WIFI,UI_ACTION_NONE,22000);
    assert(report.phase==WIFI_IDLE);
    factory_io_stop();
    puts("PASS Wi-Fi lock, capped retries, stop on enumeration, scan, cancel and back");
}
int __wrap_open(const char *path, int flags,...)
{
    if(!strcmp(path,"/dev/gpiochip0")||!strcmp(path,"/dev/gpiochip1")) {
        assert(flags==(O_RDONLY|O_CLOEXEC));
        return !strcmp(path,"/dev/gpiochip0")?900:901;
    }
    if(!strcmp(path,"/dev/i2c-0"))return 903;
    assert(!strcmp(path,"/dev/ky50-io"));
    return 899;
}
int __wrap_close(int fd)
{
    if(fd==902){assert(tamper_open);tamper_open=0;}
    else if(fd==899)closed++;
    else assert(fd==900||fd==901||fd==903);
    return 0;
}
int __wrap_ioctl(int fd,unsigned long request,...)
{
    if(fd==899){
        if(request==KY50_BELL_STOP){bell_stops++;bell_on=0;return 0;}
        if(bell_error){errno=bell_error;return -1;}
        if(request==KY50_BELL_ACTIVE)return bell_on;
        assert(request==KY50_BELL_PULSE && !bell_on);
        bell_count++;bell_on=1;return 0;
    }
    va_list ap;
    va_start(ap,request);
    if(fd==903) {
        if(request==I2C_SLAVE)assert(va_arg(ap,int)==0x51);
        else {
            assert(request==I2C_RDWR);
            struct i2c_rdwr_ioctl_data *x=va_arg(ap,struct i2c_rdwr_ioctl_data *);
            assert(x->nmsgs==2 && x->msgs[1].len==9 && (x->msgs[1].flags&I2C_M_RD));
            uint8_t data[9]={0,0,++rtc_reads,0,0,1,0,1,0x26};
            memcpy(x->msgs[1].buf,data,sizeof(data));
            va_end(ap);
            return 2;
        }
    } else if(request==GPIO_GET_CHIPINFO_IOCTL) {
        struct gpiochip_info *chip=va_arg(ap,struct gpiochip_info *);
        assert(fd==900||fd==901);
        strcpy(chip->label,fd==901?"3020000.gpio":"3021000.gpio");
    } else if(request==GPIO_GET_LINEINFO_IOCTL) {
        struct gpioline_info *info=va_arg(ap,struct gpioline_info *);
        assert(fd==901&&info->line_offset==14);
        info->flags=tamper_flags;
    } else if(request==GPIO_GET_LINEHANDLE_IOCTL) {
        struct gpiohandle_request *req=va_arg(ap,struct gpiohandle_request *);
        assert(fd==901&&req->lines==1&&req->lineoffsets[0]==14&&!tamper_open);
        assert(req->flags==GPIOHANDLE_REQUEST_INPUT);
        req->fd=902;tamper_open=1;
    } else {
        assert(fd==902&&tamper_open&&request==GPIOHANDLE_GET_LINE_VALUES_IOCTL);
        struct gpiohandle_data *data=va_arg(ap,struct gpiohandle_data *);
        data->values[0]=tamper_raw;
        tamper_reads++;
        if(tamper_fault){va_end(ap);errno=EIO;return -1;}
    }
    va_end(ap);
    return 0;
}
void ui_tamper_update(enum tamper_stage s,int level){stage=s;tamper_level=level;}
static void sample(uint64_t ms,int level)
{
    tamper_raw=level;
    factory_io_poll(UI_TAMPER,UI_ACTION_NONE,ms);
}
static void tamper_test(void)
{
    int old_tx=tx,old_closed=closed;
    tamper_flags=GPIOLINE_FLAG_IS_OUT;
    sample(0,1);
    assert(stage==TAMPER_BUSY&&!tamper_open&&!tamper_reads);
    tamper_flags=GPIOLINE_FLAG_KERNEL;
    factory_io_poll(UI_TAMPER,UI_ACTION_TAMPER_RESET,10);
    assert(stage==TAMPER_BUSY&&!tamper_open);
    tamper_flags=0;
    factory_io_poll(UI_TAMPER,UI_ACTION_TAMPER_RESET,20);
    assert(stage==TAMPER_WAIT&&tamper_open);
    sample(60,1);assert(stage==TAMPER_PRESS&&tamper_level==1);
    sample(70,0);sample(100,1);sample(160,1);
    assert(stage==TAMPER_PRESS&&tamper_level==1);
    sample(170,0);sample(210,0);assert(stage==TAMPER_RELEASE&&tamper_level==0);
    sample(220,1);sample(240,0);assert(stage==TAMPER_RELEASE);
    sample(270,1);sample(310,1);assert(stage==TAMPER_PASSED&&tamper_level==1);
    sample(330,0);sample(370,0);assert(stage==TAMPER_PASSED&&tamper_level==0);
    factory_io_poll(UI_TAMPER,UI_ACTION_TAMPER_RESET,380);
    sample(420,0);assert(stage==TAMPER_RELEASE_FIRST);
    sample(430,1);sample(470,1);assert(stage==TAMPER_PRESS);
    tamper_fault=1;sample(510,0);
    assert(stage==TAMPER_FAILED&&tamper_level==-1&&!tamper_open);
    int reads=tamper_reads;
    sample(560,1);assert(tamper_reads==reads);
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,580);
    tamper_fault=0;sample(600,1);sample(640,1);assert(stage==TAMPER_PRESS);
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,650);assert(!tamper_open);
    sample(700,0);factory_io_stop();assert(!tamper_open);
    assert(closed==old_closed+2&&tx==old_tx);
    puts("PASS SW2 input only, busy, debounce, held on entry, reset, failure, release");
}
ssize_t __wrap_read(int fd, void *buf,size_t n)
{
    assert(fd==899 && n==sizeof(snapshot));
    if(read_fault){errno=EIO;return -1;}
    memcpy(buf,&snapshot,n);snapshot.rx_count=0;snapshot.tx_done=0;
    return n;
}
ssize_t __wrap_write(int fd,const void *buf,size_t n)
{
    assert(fd==899 && n==1);
    tx=*(const unsigned char *)buf;
    return 1;
}
void ui_io_result(enum io_field f,const char *s){snprintf(fields[f],sizeof(fields[f]),"%s",s);}
static void key(uint64_t ms,int level)
{
    snapshot.level[0]=level;
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,ms);
}
static void open_key_test(void)
{
    factory_io_stop();
    state.app_parameters_ready=1;
    state.app_parameters.relay_seconds=APP_DEFAULT_RELAY_SECONDS;
    key(0,0);key(40,0);key(100,0);
    assert(!relay_calls && strstr(status,"先松开"));
    key(110,1);key(140,0);key(180,0); /* short release */
    key(190,1);key(230,1);
    snapshot.level[1]=snapshot.level[2]=0;
    key(240,1);key(290,1);
    key(300,0);key(330,1);key(340,0);key(370,0);
    assert(!relay_calls);
    key(380,0);key(6000,0); /* held beyond the timer */
    assert(relay_calls==1 && relay_seconds==5 && strstr(status,"输出 5 秒"));
    key(6010,1);key(6030,0);key(6070,0);
    assert(relay_calls==1);
    state.app_parameters.relay_seconds=12;
    key(6080,1);key(6120,1);key(6130,0);key(6170,0);
    assert(relay_calls==2 && relay_seconds==12 && strstr(status,"输出 12 秒"));

    /* Wiegand keeps the fd. Neither an incomplete press nor a new edge
     * on that page may carry over to the factory grid. */
    key(6180,1);key(6220,1);key(6230,0);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,6300);
    snapshot.level[0]=1;
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,6350);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,6400);
    snapshot.level[0]=0;
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,6450);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,6500);
    key(6600,0);key(6640,0);
    assert(relay_calls==2 && strstr(status,"先松开"));
    state.app_parameters_ready=0;
    key(6700,1);key(6740,1);key(6750,0);key(6790,0);
    state.app_parameters_ready=1;key(6900,0);
    assert(relay_calls==2 && strstr(status,"未触发"));
    relay_error=-1;
    key(7000,1);key(7040,1);key(7050,0);key(7090,0);key(7200,0);
    assert(relay_calls==3 && strstr(status,"输出失败"));
    relay_error=0;
    key(7300,1);key(7340,1);key(7350,0);
    read_fault=1;key(7390,0);read_fault=0;
    assert(!strcmp(fields[IO_KEY],"不可用"));
    factory_io_poll(UI_HOME,UI_ACTION_NONE,7400);
    key(7500,0);key(7540,0);
    assert(relay_calls==3);
    factory_io_stop();
    puts("PASS EXT-Hand_Lock grid only, entry, debounce, hold, rearm, duration, WG, config/relay/read failure");
}
int main(void){
    snapshot.level[0]=snapshot.level[1]=snapshot.level[2]=1;
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,0);
    assert(tx<0 && !strcmp(fields[IO_KEY],"高电平"));
    assert(!*fields[IO_WG_LEVEL]);
    snapshot.rx_level[0]=1;
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,50);
    assert(!*fields[IO_WG_LEVEL] && !*fields[IO_RX]);
    for (int i=0;i<3;i++){
        snapshot.level[i]=0;factory_io_poll(UI_FACTORY,UI_ACTION_NONE,100+i*50);
        for(int j=0;j<3;j++)assert(!strcmp(fields[IO_KEY+j],i==j?"低电平":"高电平"));
        snapshot.level[i]=1;
    }
    factory_io_poll(UI_FACTORY,UI_ACTION_WG26,250);
    factory_io_poll(UI_FACTORY,UI_ACTION_RTC,251);
    assert(tx<0 && !rtc_reads && !*fields[IO_WG_LEVEL]);
    assert(!bell_count && !*fields[IO_BELL]);
    bell_error=ENOTTY;
    factory_io_poll(UI_FACTORY,UI_ACTION_BELL,251);
    assert(!bell_on && !strcmp(fields[IO_BELL],"不可用"));
    bell_error=EBUSY;
    factory_io_poll(UI_FACTORY,UI_ACTION_BELL,251);
    assert(!bell_on && !strcmp(fields[IO_BELL],"设备占用"));
    bell_error=0;
    factory_io_poll(UI_FACTORY,UI_ACTION_BELL,251);
    factory_io_poll(UI_FACTORY,UI_ACTION_BELL,251);
    assert(bell_on && bell_count==1 && !strcmp(fields[IO_BELL],"输出中"));
    bell_on=0;
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,251);
    assert(!strcmp(fields[IO_BELL],"输出完成"));
    factory_io_poll(UI_FACTORY,UI_ACTION_BELL,251);
    bell_error=EIO;
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,251);
    assert(!bell_on && bell_stops==1 && !strcmp(fields[IO_BELL],"输出失败"));
    bell_error=0;
    factory_io_poll(UI_FACTORY,UI_ACTION_BELL,251);
    assert(bell_on && bell_count==3 && tx<0);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,252);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_BELL,252);
    assert(!bell_on && bell_stops==2 && bell_count==3 && tx<0 && !closed);
    puts("PASS bell: explicit trigger, repeated tap, timeout, old driver, busy, read fault and leave for WG");
    assert(tx<0 && !strcmp(fields[IO_WG_LEVEL],"D0=1   D1=0"));
    snapshot.rx_level[0]=0;
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,292);
    assert(!strcmp(fields[IO_WG_LEVEL],"D0=0   D1=0") && !*fields[IO_RX]);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_WG26,300);
    assert(tx==26);
    snapshot.tx_done=26;snapshot.rx_count=26;wg_encode(snapshot.bits,26,WG_TEST_ID);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,400);
    assert(strstr(fields[IO_RX],"WG26")&&strstr(fields[IO_RX],"12345")&&strstr(fields[IO_TX],"12345"));
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_WG34,500);
    assert(tx==34);
    snapshot.rx_count=34;wg_encode(snapshot.bits,34,0xffffffffU);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,600);
    assert(strstr(fields[IO_RX],"4294967295"));
    snapshot.rx_count=34;snapshot.bits[1]^=1;
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,700);
    assert(strstr(fields[IO_RX],"校验失败"));
    snapshot.rx_count=35;
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,800);
    assert(strstr(fields[IO_RX],"位数异常"));
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_WG_RX,900);
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_NONE,15901);
    assert(!strcmp(fields[IO_RX],"未收到韦根数据"));
    factory_io_poll(UI_WIEGAND_TEST,UI_ACTION_WG_RX,15902);
    fields[IO_KEY][0]=0;
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,15903);
    assert(!closed && !strcmp(fields[IO_KEY],"高电平"));
    factory_io_poll(UI_FACTORY,UI_ACTION_NONE,32000);
    assert(strstr(fields[IO_RX],"15s")); /* cancelled on Back */
    uint64_t now=ui_monotonic_ms();
    factory_io_poll(UI_RTC_TEST,UI_ACTION_NONE,now);
    assert(!rtc_reads && closed==1);
    factory_io_poll(UI_RTC_TEST,UI_ACTION_RTC,now);
    assert(rtc_reads==1 && rtc_clock_manual_begin()==-EBUSY);
    factory_io_poll(UI_RTC_TEST,UI_ACTION_RTC_SET,now+100);
    assert(rtc_reads==1);
    factory_io_poll(UI_ADVANCED,UI_ACTION_NONE,now+101);
    assert(!rtc_clock_manual_begin());
    rtc_clock_manual_end();
    factory_io_poll(UI_RTC_TEST,UI_ACTION_NONE,now+3000);
    assert(rtc_reads==1);
    factory_io_poll(UI_RTC_TEST,UI_ACTION_RTC,ui_monotonic_ms());
    factory_io_poll(UI_RTC_TEST,UI_ACTION_NONE,ui_monotonic_ms()+1300);
    assert(rtc_reads==3 && strstr(fields[IO_RTC],"走时正常"));
    assert(!rtc_clock_manual_begin());
    rtc_clock_manual_end();
    factory_io_poll(UI_ADVANCED,UI_ACTION_NONE,ui_monotonic_ms());
    puts("PASS RTC page routing, busy guard, cancel on Back and fresh read");
    assert(closed==1);
    tamper_test();
    wifi_test();
    open_key_test();
    puts("PASS synthetic input changes, WG26/34 UI delivery, corrupt frame, timeout and release");
}
