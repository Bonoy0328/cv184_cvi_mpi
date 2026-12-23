#include "factory_ports.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/serial.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

/* J19 RS485 is auto-direction hardware. There is no direction/select GPIO.
 * Do not touch UART0 (console) or UART4 (LCD reset on K13). */
static const struct { unsigned baud; speed_t speed; } rates[]={
    {9600,B9600},{19200,B19200},{38400,B38400},{57600,B57600},{115200,B115200}
};
static struct serial_test {
    enum ui_page page;
    int fd,guard,restore,exclusive;
    struct termios saved;
    struct serial_report report;
    unsigned rate,matched,length,written;
    char frame[24];
    uint8_t recent[20];
    unsigned used;
    uint64_t deadline,refresh;
    int dirty;
} port={.fd=-1,.guard=-1};
static unsigned sequence;

static void release_port(void)
{
    if(port.guard>=0)close(port.guard);
    if(port.fd>=0) {
        if(port.restore)tcflush(port.fd,TCIOFLUSH);
        if(port.restore)tcsetattr(port.fd,TCSANOW,&port.saved);
        if(port.exclusive)ioctl(port.fd,TIOCNXCL);
        close(port.fd);
    }
    port.fd=port.guard=-1;
    port.restore=port.exclusive=0;
}

static int configure(void)
{
    speed_t speed=rates[port.rate].speed;
    struct termios config=port.saved;
    cfmakeraw(&config);
    config.c_cflag &= ~(CSIZE|CSTOPB|PARENB|CRTSCTS);
    config.c_cflag |= CS8|CLOCAL|CREAD;
    config.c_cc[VMIN]=config.c_cc[VTIME]=0;
    if(cfsetispeed(&config,speed)||cfsetospeed(&config,speed)||
       tcsetattr(port.fd,TCSANOW,&config))return -1;
    return tcflush(port.fd,TCIFLUSH);
}

static void clear_records(void)
{
    port.matched=port.length=port.written=port.used=0;
    port.report=(struct serial_report){.baud=rates[port.rate].baud,.state=SER_READY};
    port.dirty=1;
    port.refresh=0;
}

static void open_port(enum ui_page page)
{
    int j6=page==UI_UART1;
    struct serial_struct info;
    port.page=page;
    clear_records();
    if(j6) {
        char status[16]={0};
        int dt=open("/proc/device-tree/serial@04150000/status",O_RDONLY|O_CLOEXEC);
        if(dt<0)goto fail;
        ssize_t n=read(dt,status,sizeof(status)-1);
        close(dt);
        if(n<=0 || (strcmp(status,"okay") && strcmp(status,"ok"))) {
            port.report.state=SER_RESERVED;
            return;
        }
    }
    port.fd=open(j6?"/dev/ttyS1":"/dev/ttyS3",O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
    if(port.fd<0)goto fail;
    if(ioctl(port.fd,TIOCGSERIAL,&info)<0)goto fail;
    if((uintptr_t)info.iomem_base!=(j6?0x04150000u:0x04170000u)) {
        errno=ENODEV;goto fail;
    }
    if(ioctl(port.fd,TIOCEXCL)<0)goto fail;
    port.exclusive=1;
    if(tcgetattr(port.fd,&port.saved)<0)goto fail;
    port.restore=1;
    if(configure()<0)goto fail;
    port.guard=open(j6?"/dev/ky50-uart1":"/dev/ky50-uart3",O_RDONLY|O_CLOEXEC);
    if(port.guard<0 || tcflush(port.fd,TCIFLUSH)<0)goto fail;
    return;
fail:
    port.report.state=errno==EBUSY?SER_BUSY:SER_UNAVAILABLE;
    fprintf(stderr,"PORT page=%d open failed errno=%d\n",page,errno);
    release_port();
}

/* A nonce survives page returns. Compare the entire CRLF-terminated line,
 * including when a read splits the reply. Only the initial byte is 'K'. */
static void start_frame(uint64_t now)
{
    const char *name=port.page==UI_RS485?"485":port.page==UI_RS232?"232":"J6";
    sequence=(sequence+1)%10000;
    snprintf(port.report.sent,sizeof(port.report.sent),"KY50-%s-%04u",name,sequence);
    port.length=strlen(port.report.sent)+2;
    memcpy(port.frame,port.report.sent,port.length-2);
    memcpy(port.frame+port.length-2,"\r\n",2);
    port.matched=port.written=0;
    port.deadline=now+500;
    port.report.state=SER_SENDING;
}

static int write_frame(uint64_t now)
{
    if(now>=port.deadline)return -1;
    ssize_t n=write(port.fd,port.frame+port.written,port.length-port.written);
    if(n<0)return errno==EAGAIN||errno==EINTR?0:-1;
    port.written+=n;
    port.report.tx+=n;
    port.dirty=1;
    if(port.written==port.length) {
        port.report.state=SER_WAIT;
        port.deadline=now+2000;
    }
    return 0;
}

static void receive_bytes(const uint8_t *bytes,unsigned n)
{
    if(port.report.state==SER_WAIT) {
        for(unsigned i=0;i<n;i++) {
            if(bytes[i]==port.frame[port.matched])++port.matched;
            else port.matched=bytes[i]=='K';
            if(port.matched==port.length) {
                port.report.state=SER_MATCH;
                break;
            }
        }
    }
    port.report.rx+=n;
    unsigned take=n>sizeof(port.recent)?sizeof(port.recent):n;
    unsigned keep=sizeof(port.recent)-take;
    if(keep>port.used)keep=port.used;
    memmove(port.recent,port.recent+port.used-keep,keep);
    memcpy(port.recent+keep,bytes+n-take,take);
    port.used=keep+take;
    port.dirty=1;
}

static void show_serial(void)
{
    unsigned first=port.used>8?port.used-8:0;
    for(unsigned i=0;i<port.used;i++) {
        unsigned c=port.recent[i];
        port.report.text[i]=c>=32&&c<=126?(char)c:'.';
        if(i>=first) {
            unsigned off=3*(i-first);
            snprintf(port.report.hex+off,sizeof(port.report.hex)-off,
                     i+1<port.used?"%02X ":"%02X",c);
        }
    }
    port.report.text[port.used]=0;
    ui_serial_update(&port.report);
    port.dirty=0;
}

static int serial_tick(enum ui_action action,uint64_t now)
{
    if(action==UI_ACTION_SERIAL_CLEAR||action==UI_ACTION_BAUD) {
        if(action==UI_ACTION_BAUD)port.rate=(port.rate+1)%(sizeof(rates)/sizeof(*rates));
        if(port.fd<0)open_port(port.page);
        else {
            clear_records();
            if(configure())return -1;
        }
    }
    if(port.fd<0)return 0;
    if(port.report.state==SER_WAIT&&now>=port.deadline) {
        int queued=0;
        if(ioctl(port.fd,TIOCOUTQ,&queued)<0||queued)return -1;
        port.report.state=SER_TIMEOUT;
    }
    if(action==UI_ACTION_SERIAL_SEND&&port.report.state!=SER_SENDING&&port.report.state!=SER_WAIT) {
        start_frame(now);
    }
    if(port.report.state==SER_SENDING&&write_frame(now))return -1;
    /* Bound the work per UI frame even with a continuously transmitting peer. */
    for(int i=0;i<8;i++) {
        uint8_t buf[512];
        ssize_t n=read(port.fd,buf,sizeof(buf));
        if(n<0)return errno==EAGAIN||errno==EINTR?0:-1;
        if(!n)break;
        receive_bytes(buf,(unsigned)n);
    }
    return 0;
}

void factory_ports_poll(enum ui_page page,enum ui_action action,uint64_t now)
{
    factory_usb_poll(page==UI_USB_HOST,action==UI_ACTION_USB_RESCAN,now);
    int enter=page!=port.page;
    if(enter && port.page!=UI_HOME) {
        release_port();
        port=(struct serial_test){.fd=-1,.guard=-1};
    }
    if(page!=UI_RS485&&page!=UI_RS232&&page!=UI_UART1)return;
    if(enter)open_port(page);
    enum serial_state before=port.report.state;
    if(serial_tick(action,now)) {
        release_port();
        port.report.state=SER_IO_ERROR;
    }
    if(enter || action!=UI_ACTION_NONE || before!=port.report.state) {
        printf("PORT page=%d baud=%u state=%d tx=%u rx=%u\n",page,port.report.baud,
               port.report.state,port.report.tx,port.report.rx);
        port.dirty=1;
        port.refresh=0;
    }
    if(port.dirty&&now>=port.refresh) {
        show_serial();
        port.refresh=now+100;
    }
}

void factory_ports_stop(void)
{
    factory_ports_poll(UI_HOME,UI_ACTION_NONE,0);
}
