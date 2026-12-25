#include "factory_io.h"
#include "access.h"
#include "relay_control.h"
#include "factory_rtc.h"
#include "factory_time.h"
#include "rtc_clock.h"
#include "factory_wifi.h"
#include "kernel/wiegand.h"
#include "kernel/bell.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <net/if.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static enum ui_page input_page=UI_HOME;
static int fd=-1, old_levels=-1;
static int bell_active;
static uint64_t next_read, rx_timeout;
static pthread_t scan_thread;
static atomic_int scan_done, scan_cancel, scan_attempt;
static int scanning, scan_status, repeat_scan;
static enum ui_page scan_page;
static int on_wifi_page, shown_attempt;
#define WIFI_LOCK "/run/ky50-wifi-test.lock"
static struct wifi_result hotspots;
static struct factory_rtc_sample first;
static uint64_t first_ms;
static int checking, calibrated, clock_owned;

static void ethernet(void)
{
    int link=ui_carrier("/sys/class/net/eth0/carrier");
    if (link!=1) {
        ui_io_result(IO_ETH,link<0?"网口不可用":"网线未连接");
        printf("FACTORY_ETH link=%d\n",link);
        return;
    }
    char ip[INET_ADDRSTRLEN]="无 IPv4", duplex[12]="", result[96];
    struct ifreq req={.ifr_name="eth0"};
    int sock=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if (sock>=0) {
        if (!ioctl(sock,SIOCGIFADDR,&req))
            inet_ntop(AF_INET,&((struct sockaddr_in *)&req.ifr_addr)->sin_addr,ip,sizeof(ip));
        close(sock);
    }
    int speed=0;
    FILE *file=fopen("/sys/class/net/eth0/speed","r");
    if (file) { if (fscanf(file,"%d",&speed)!=1) speed=0; fclose(file); }
    file=fopen("/sys/class/net/eth0/duplex","r");
    if (file) { if (fscanf(file,"%11s",duplex)!=1) duplex[0]=0; fclose(file); }
    if (speed>0)
        snprintf(result,sizeof(result),"%dM %s\n%s",speed,!strcmp(duplex,"full")?"全双工":
                 !strcmp(duplex,"half")?"半双工":"已连接",ip);
    else snprintf(result,sizeof(result),"已连接\n%s",ip);
    printf("FACTORY_ETH link=1 speed=%d duplex=%s ip=%s\n",speed,duplex,ip);
    ui_io_result(IO_ETH,result);
}

static void *scan_worker(void *arg)
{
    (void)arg;
    /* Only repeat when the host exists and no SDIO device was found.
     * Leave a newly enumerated but unbound function available for probing. */
    int limit=repeat_scan?WIFI_TEST_LIMIT:1;
    scan_status=-ECANCELED;
    for (int i=1;i<=limit && !atomic_load(&scan_cancel);i++) {
        atomic_store(&scan_attempt,i);
        struct wifi_state state;
        if (repeat_scan) {
            factory_wifi_state(&state);
            if (state.present && !state.wlan) { scan_status=-ENXIO; break; }
        }
        scan_status=factory_wifi_scan(&hotspots,&scan_cancel);
        if (!repeat_scan || scan_status!=-ENODEV) break;
        factory_wifi_state(&state);
        if (!state.host || state.present || state.wlan) break;
    }
    atomic_store(&scan_done,1);
    return NULL;
}

/* LVGL and the progress snapshot belong to the main thread. The worker's
 * result buffer is only consumed after pthread_join. */
static void report_wifi(enum wifi_phase phase,int rc)
{
    struct wifi_report report={.phase=phase,.rc=rc};
    factory_wifi_state(&report.state);
    if (phase!=WIFI_IDLE) {
        report.repeat=repeat_scan;
        report.attempt=atomic_load(&scan_attempt);
    }
    if (phase==WIFI_FINISHED && !rc) report.scan=hotspots;
    shown_attempt=report.attempt;
    ui_wifi_update(&report);
}

static void scan_start(enum ui_page page,int repeat)
{
    if (scanning) {
        if (atomic_load(&scan_cancel)) {
            if (page==UI_WIFI) report_wifi(WIFI_FINISHED,-EBUSY);
            else ui_io_result(IO_WIFI,"请稍后重试");
        }
        return;
    }
    scan_page=page;
    repeat_scan=repeat;
    atomic_store(&scan_attempt,0);
    atomic_store(&scan_cancel,0);
    atomic_store(&scan_done,0);
    hotspots=(struct wifi_result){0};
    /* Same exclusive directory as /usr/bin/wifi-test (scope/query/meter).
     * Never rescan the bus while the measurement module owns the pins. */
    int err=0;
    if (mkdir(WIFI_LOCK,0700)) err=errno==EEXIST?EBUSY:errno;
    else {
        if (!access("/sys/module/ky50_sdprobe",F_OK)) err=EBUSY;
        else err=pthread_create(&scan_thread,NULL,scan_worker,NULL);
        if (err) rmdir(WIFI_LOCK);
    }
    if (err) {
        if (page==UI_WIFI) report_wifi(WIFI_FINISHED,-err);
        else ui_io_result(IO_WIFI,err==EBUSY?"其他测试进行中":"无法启动扫描");
        return;
    }
    scanning=1;
    if (page==UI_WIFI) report_wifi(WIFI_RUNNING,0);
    else ui_io_result(IO_WIFI,"扫描中...");
}

static void scan_finish(enum ui_page page)
{
    char text[96];
    pthread_join(scan_thread,NULL);
    rmdir(WIFI_LOCK);
    scanning=0;
    if (page!=scan_page) return;
    if (page==UI_WIFI) {
        int rc=atomic_load(&scan_cancel)?-ECANCELED:scan_status;
        report_wifi(WIFI_FINISHED,rc);
        printf("FACTORY_WIFI rc=%d count=%u strongest=%d attempts=%d\n",
               rc,hotspots.count,hotspots.dbm,shown_attempt);
        return;
    }
    if (atomic_load(&scan_cancel)) return;
    printf("FACTORY_WIFI rc=%d count=%u strongest=%d\n",scan_status,hotspots.count,hotspots.dbm);
    if (scan_status==-ENODEV || scan_status==-ENXIO) {
        ui_io_result(IO_WIFI,scan_status==-ENODEV?"未识别无线模块":"无线网卡未就绪");
    } else if (scan_status) {
        snprintf(text,sizeof(text),"扫描失败 (%d)",-scan_status);
        ui_io_result(IO_WIFI,text);
    } else if (!hotspots.count) ui_io_result(IO_WIFI,"未发现热点");
    else {
        snprintf(text,sizeof(text),"%u AP  %d dBm\n%.13s",hotspots.count,hotspots.dbm,
                 hotspots.ssid[0]?hotspots.ssid:"隐藏热点");
        ui_io_result(IO_WIFI,text);
    }
}

static void sync_system_time(uint64_t now)
{
    int rc=factory_time_start(now);
    printf("FACTORY_TIME start rc=%d\n",rc);
    ui_io_result(IO_RTC,rc?"无法启动网络校时":"正在网络校时，请稍候...");
}

static void poll_system_time(uint64_t now)
{
    struct tm t;
    int rc=factory_time_poll(now,&t);
    if (rc==-EINPROGRESS) return;
    char success[96];
    const char *text;
    if (!rc) {
        snprintf(success,sizeof(success),"系统校时成功  %04d-%02d-%02d %02d:%02d:%02d",
                 t.tm_year+1900,t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min,t.tm_sec);
        text=success;
    } else if (rc==-ETIMEDOUT) text="校时超时，请检查网络";
    else if (rc==-ENETUNREACH) text="校时失败，请检查网络和 NTP 服务";
    else if (rc==-EAGAIN) text="系统时间已变化，请重试";
    else if (rc==-EBADMSG || rc==-ERANGE) text="网络时间无效，请重试";
    else text="系统校时失败，请重试";
    printf("FACTORY_TIME result rc=%d %s\n",rc,text);
    ui_io_result(IO_RTC,text);
}

static void clock_start(int set)
{
    calibrated=set;
    checking=0;
    int rc=set?factory_rtc_calibrate(&first):factory_rtc_read(&first);
    printf("FACTORY_RTC %s rc=%d\n",set?"calibrate":"read",rc);
    if (set && rc==-ENODATA) ui_io_result(IO_RTC,"请先校准系统时间，未写入 RTC");
    else if (rc==-EBADMSG || (!rc && first.invalid)) ui_io_result(IO_RTC,"日期或时钟无效，请校准 RTC");
    else if (rc) ui_io_result(IO_RTC,set?"校准或读回失败":"外置 RTC 读取失败");
    else if (first.stopped) ui_io_result(IO_RTC,"RTC 已停止");
    else {
        first_ms=ui_monotonic_ms();
        checking=1;
        ui_io_result(IO_RTC,"正在检查走时...");
    }
}

static void clock_finish(void)
{
    char text[128];
    struct factory_rtc_sample last;
    checking=0;
    if (factory_rtc_read(&last) || last.invalid || last.stopped) {
        ui_io_result(IO_RTC,"RTC 读回异常");
        return;
    }
    int delta=factory_rtc_elapsed(&first,&last);
    int elapsed=(int)((ui_monotonic_ms()-first_ms)/1000);
    int good=delta>0 && (delta==elapsed || delta==elapsed+1);
    snprintf(text,sizeof(text),"%s  %04d-%02d-%02d %02d:%02d:%02d",
             !good?"走时异常":calibrated?"校准成功":"走时正常",
             last.year,last.month,last.day,last.hour,last.minute,last.second);
    printf("FACTORY_RTC delta=%d %s\n",delta,text);
    ui_io_result(IO_RTC,text);
}

static void unavailable(void)
{
    printf("FACTORY_J19 unavailable errno=%d\n",errno);
    if (bell_active) ui_io_result(IO_BELL,"不可用");
    bell_active=0;
    if (fd>=0) close(fd);
    fd=-1;
    if (input_page==UI_WIEGAND_TEST) {
        ui_io_result(IO_WG_LEVEL,"不可用");
        ui_io_result(IO_RX,"韦根输入不可用");
    } else {
        for (int i=0;i<3;i++) ui_io_result(IO_KEY+i,"不可用");
    }
    rx_timeout=0;
}

/* J19-21 EXT-Hand_Lock through U24, active low. Require a debounced
 * release on this page before each press, even if the previous pulse failed. */
static struct {
    int candidate, stable, held_on_entry;
    uint64_t since;
} open_key;

static void open_key_sample(int level,uint64_t now)
{
    if (level!=open_key.candidate) {
        open_key.candidate=level;
        open_key.since=now;
        return;
    }
    if (level==open_key.stable || now-open_key.since<40) return;
    int previous=open_key.stable;
    open_key.stable=level;
    if (level) {
        if (open_key.held_on_entry) ui_factory_status("开门按键已松开，请重新按下");
        open_key.held_on_entry=0;
        return;
    }
    if (previous!=1) {
        open_key.held_on_entry=1;
        ui_factory_status("开门按键已按住，请先松开");
        return;
    }

    const AccessSnapshot *state=ui_access_state();
    int seconds=state->app_parameters.relay_seconds;
    if (!state->app_parameters_ready || seconds<1 || seconds>APP_MAX_RELAY_SECONDS) {
        ui_factory_status("开门时长未就绪，未触发继电器");
        printf("FACTORY_OPEN_KEY relay settings unavailable\n");
        return;
    }
    int rc=relay_control_pulse(seconds);
    printf("FACTORY_OPEN_KEY GPIOA21 seconds=%d rc=%d\n",seconds,rc);
    char text[96];
    snprintf(text,sizeof(text),"开门按键已按下，继电器输出 %d 秒",seconds);
    ui_factory_status(rc?"开门按键已按下，继电器输出失败":text);
}

static void sample_inputs(uint64_t now)
{
    struct ky50_inputs s;
    char text[96];
    if (read(fd,&s,sizeof(s))!=sizeof(s)) { unavailable(); return; }
    int levels=s.level[0] | (s.level[1]<<1) | (s.level[2]<<2) |
               (s.rx_level[0]<<3) | (s.rx_level[1]<<4);
    if (levels!=old_levels) {
        printf("FACTORY_J19 key=%d door=%d fire=%d D0=%d D1=%d\n",
               s.level[0],s.level[1],s.level[2],s.rx_level[0],s.rx_level[1]);
        if (input_page==UI_WIEGAND_TEST) {
            snprintf(text,sizeof(text),"D0=%u   D1=%u",s.rx_level[0],s.rx_level[1]);
            ui_io_result(IO_WG_LEVEL,text);
        } else {
            for (int i=0;i<3;i++) ui_io_result(IO_KEY+i,s.level[i]?"高电平":"低电平");
        }
        old_levels=levels;
    }
    if (input_page==UI_FACTORY) {
        open_key_sample(s.level[0],now);
        return;
    }
    if (s.tx_done) {
        snprintf(text,sizeof(text),"WG%u 已发 %u",s.tx_done,WG_TEST_ID);
        ui_io_result(IO_TX,text);
        printf("FACTORY_WG tx_done=%u id=%u\n",s.tx_done,WG_TEST_ID);
    }
    if (s.rx_count) {
        unsigned int id=0;
        int rc=wg_decode(s.bits,s.rx_count,&id);
        if (rc==-1) snprintf(text,sizeof(text),"位数异常 (%u%s)",s.rx_count,s.rx_count>WG_MAX?"+":"");
        else if (rc) snprintf(text,sizeof(text),"WG%u 校验失败",s.rx_count);
        else snprintf(text,sizeof(text),"WG%u %u",s.rx_count,id);
        printf("FACTORY_WG rx_bits=%u rc=%d\n",s.rx_count,rc);
        ui_io_result(IO_RX,text);
        rx_timeout=0;
    }
}

/* N1 / XGPIOA14 is shared by SW2 and the K1 transistor. SW2 connects
 * this net directly to 3V3 when released. Never drive it or alter its bias.
 * Keep this separate from /dev/ky50-io, which also configures WG outputs. */
static struct {
    int active, line, candidate, level;
    uint64_t next, since;
    enum tamper_stage stage;
} tamper={.line=-1};

static int tamper_request(void)
{
    for(int i=0;i<5;i++) {
        char path[32];
        snprintf(path,sizeof(path),"/dev/gpiochip%d",i);
        int chip=open(path,O_RDONLY|O_CLOEXEC);
        if(chip<0)continue;
        struct gpiochip_info info={0};
        if(ioctl(chip,GPIO_GET_CHIPINFO_IOCTL,&info) || strcmp(info.label,"3020000.gpio")) {
            close(chip);
            continue;
        }
        struct gpioline_info line={.line_offset=14};
        struct gpiohandle_request req={
            .lineoffsets={14},.lines=1,.flags=GPIOHANDLE_REQUEST_INPUT,
            .consumer_label="ky50-tamper"
        };
        int rc;
        if(ioctl(chip,GPIO_GET_LINEINFO_IOCTL,&line)<0)rc=-errno;
        else if(line.flags&(GPIOLINE_FLAG_KERNEL|GPIOLINE_FLAG_IS_OUT))rc=-EBUSY;
        else rc=ioctl(chip,GPIO_GET_LINEHANDLE_IOCTL,&req)<0?-errno:req.fd;
        close(chip);
        return rc;
    }
    return -ENODEV;
}

static void tamper_stop(void)
{
    if(tamper.line>=0)close(tamper.line);
    tamper.line=-1;
    tamper.active=0;
}

static void tamper_error(int error)
{
    if(tamper.line>=0)close(tamper.line);
    tamper.line=-1;
    fprintf(stderr,"FACTORY_TAMPER GPIOA14 error=%d\n",error);
    ui_tamper_update(error==-EBUSY?TAMPER_BUSY:TAMPER_FAILED,-1);
}

static void tamper_poll(enum ui_action action,uint64_t now)
{
    if(!tamper.active || action==UI_ACTION_TAMPER_RESET) {
        if(tamper.line<0)tamper.line=tamper_request();
        tamper.active=1;
        tamper.candidate=tamper.level=-1;
        tamper.next=now;
        tamper.stage=TAMPER_WAIT;
        if(tamper.line<0) {tamper_error(tamper.line);return;}
        ui_tamper_update(TAMPER_WAIT,-1);
    }
    if(tamper.line<0 || now<tamper.next)return;
    tamper.next=now+10;
    struct gpiohandle_data data={0};
    if(ioctl(tamper.line,GPIOHANDLE_GET_LINE_VALUES_IOCTL,&data)<0) {
        tamper_error(-errno);
        return;
    }
    int level=data.values[0]!=0;
    if(level!=tamper.candidate) {
        tamper.candidate=level;
        tamper.since=now;
        return;
    }
    if(level==tamper.level || now-tamper.since<40)return;
    tamper.level=level;
    /* A held switch on entry must first return to the released baseline.
     * Latch the verdict but keep showing live levels until the user leaves. */
    switch(tamper.stage) {
    case TAMPER_WAIT: tamper.stage=level?TAMPER_PRESS:TAMPER_RELEASE_FIRST;break;
    case TAMPER_RELEASE_FIRST: if(level)tamper.stage=TAMPER_PRESS;break;
    case TAMPER_PRESS: if(!level)tamper.stage=TAMPER_RELEASE;break;
    case TAMPER_RELEASE: if(level)tamper.stage=TAMPER_PASSED;break;
    default: break;
    }
    printf("FACTORY_TAMPER GPIOA14=%d SW2=%s input=%s\n",level,level?"released":"pressed",
           tamper.stage==TAMPER_PASSED?"pass":"pending");
    ui_tamper_update(tamper.stage,level);
}

static void end_clock_test(void)
{
    if (clock_owned) rtc_clock_manual_end();
    clock_owned=checking=0;
}

static void clock_poll(enum ui_action action,uint64_t now)
{
    if (clock_owned) {
        if (factory_time_running()) poll_system_time(now);
        if (checking && now>=first_ms+1200) clock_finish();
    } else if (action==UI_ACTION_TIME_SYNC || action==UI_ACTION_RTC || action==UI_ACTION_RTC_SET) {
        if (rtc_clock_manual_begin()) {
            ui_io_result(IO_RTC,"正在自动校时，请稍后重试");
            return;
        }
        clock_owned=1;
        if (action==UI_ACTION_TIME_SYNC) sync_system_time(now);
        else clock_start(action==UI_ACTION_RTC_SET);
    }
    if (clock_owned && !checking && !factory_time_running()) end_clock_test();
}

/* The kernel bounds the pulse even if the UI stalls. A second tap never
 * extends an active pulse. There is no feedback from beyond U20. */
static void bell_poll(int pressed)
{
    if (!bell_active && !pressed) return;
    int rc=fd<0 ? -ENODEV : ioctl(fd,bell_active?KY50_BELL_ACTIVE:KY50_BELL_PULSE,0);
    if (rc<0) {
        int error=fd<0 ? ENODEV : errno;
        if (bell_active) ioctl(fd,KY50_BELL_STOP,0);
        bell_active=0;
        fprintf(stderr,"FACTORY_BELL error=%d\n",error);
        ui_io_result(IO_BELL,error==EBUSY?"设备占用":
                     error==ENOTTY || error==ENODEV?"不可用":"输出失败");
    } else if (!bell_active) {
        bell_active=1;
        printf("FACTORY_BELL GPIOB2 on 1000ms\n");
        ui_io_result(IO_BELL,"输出中");
    } else if (!rc) {
        bell_active=0;
        printf("FACTORY_BELL GPIOB2 off\n");
        ui_io_result(IO_BELL,"输出完成");
    }
}

static void close_inputs(void)
{
    if (fd>=0) close(fd);
    bell_active=0;
    fd=-1;
    input_page=UI_HOME;
    rx_timeout=0;
}

void factory_io_stop(void)
{
    tamper_stop();
    end_clock_test();
    close_inputs();
    on_wifi_page=0;
    if (scanning) {
        atomic_store(&scan_cancel,1);
        scan_finish(UI_HOME);
    }
}

void factory_io_poll(enum ui_page page,enum ui_action action,uint64_t now)
{
    /* Wiegand keeps the same file open across page changes. */
    if (bell_active && page!=UI_FACTORY) {
        if (ioctl(fd,KY50_BELL_STOP,0)<0) close_inputs();
        bell_active=0;
        printf("FACTORY_BELL stopped on leave\n");
    }
    if(tamper.active && page!=UI_TAMPER)tamper_stop();
    if (clock_owned && page!=UI_RTC_TEST) end_clock_test();
    if (input_page!=UI_HOME && page!=UI_FACTORY && page!=UI_WIEGAND_TEST) close_inputs();
    if (page==UI_WIFI && !on_wifi_page) report_wifi(WIFI_IDLE,0);
    on_wifi_page=page==UI_WIFI;
    if (scanning) {
        if (page!=scan_page || action==UI_ACTION_WIFI_STOP) {
            atomic_store(&scan_cancel,1);
            if (page==UI_WIFI && page==scan_page) report_wifi(WIFI_STOPPING,0);
        }
        if (atomic_load(&scan_done)) scan_finish(page);
        else if (page==UI_WIFI && scan_page==page &&
                 shown_attempt!=atomic_load(&scan_attempt) && !atomic_load(&scan_cancel))
            report_wifi(WIFI_RUNNING,0);
    }
    if (page==UI_WIFI) {
        if (action==UI_ACTION_WIFI || action==UI_ACTION_WIFI_REPEAT)
            scan_start(page,action==UI_ACTION_WIFI_REPEAT);
        return;
    }
    if (page==UI_TAMPER) {tamper_poll(action,now);return;}
    if (page==UI_RTC_TEST) {clock_poll(action,now);return;}
    if (page!=UI_FACTORY && page!=UI_WIEGAND_TEST) return;
    /* Both screens share J19. Refresh the new labels even if no pin changed.
     * Closing the handle here could cut short an outgoing Wiegand frame. */
    if (input_page!=page) {
        input_page=page;
        rx_timeout=next_read=0;
        old_levels=-1;
        open_key.candidate=open_key.stable=-1;
        open_key.held_on_entry=0;
        if (fd<0) fd=open("/dev/ky50-io",O_RDWR|O_CLOEXEC);
        if (fd<0) unavailable();
    }
    if (fd>=0 && now>=next_read) {
        sample_inputs(now);
        next_read=now+(page==UI_FACTORY?10:40);
    }
    if (page==UI_FACTORY) {
        bell_poll(action==UI_ACTION_BELL);
        if (action==UI_ACTION_WIFI) scan_start(page,0);
        else if (action==UI_ACTION_ETH) ethernet();
        return;
    }
    if (fd>=0 && rx_timeout && now>=rx_timeout) {
        rx_timeout=0;
        ui_io_result(IO_RX,"未收到韦根数据");
    }
    switch (action) {
    case UI_ACTION_WG_RX:
        if (fd>=0) {
            rx_timeout=now+15000;
            ui_io_result(IO_RX,"等待韦根输入 (15s)");
        } else ui_io_result(IO_RX,"韦根输入不可用");
        break;
    case UI_ACTION_WG26:
    case UI_ACTION_WG34:
        if (fd>=0) {
            unsigned char n=action==UI_ACTION_WG26?26:34;
            if (write(fd,&n,1)==1) ui_io_result(IO_TX,n==26?"WG26 发送中":"WG34 发送中");
            else ui_io_result(IO_TX,errno==EBUSY?"正在发送，请稍候":"发送失败");
        } else ui_io_result(IO_TX,"韦根输出不可用");
        break;
    default: break;
    }
}
