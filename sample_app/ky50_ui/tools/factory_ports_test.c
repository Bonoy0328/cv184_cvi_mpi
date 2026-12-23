/* Host only. No board UART, host USB or actual block device is opened. */
#include <assert.h>
#include <pty.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include "../factory_ports.c"

static struct serial_report displayed;
void ui_serial_update(const struct serial_report *s) {displayed=*s;}

static void test_port(enum ui_page page)
{
    int master,slave;
    assert(!openpty(&master,&slave,NULL,NULL,NULL));
    port=(struct serial_test){.page=page,.fd=slave,.guard=-1};
    assert(!tcgetattr(slave,&port.saved));
    port.restore=1;
    clear_records();
    assert(!configure());
    char frame[24],previous[24];
    for(int i=0;i<5;i++) {
        unsigned now=10000*(i+1);
        if(i)factory_ports_poll(page,UI_ACTION_BAUD,now);
        struct termios raw;
        assert(!tcgetattr(slave,&raw)&&cfgetospeed(&raw)==rates[i].speed);
        assert((raw.c_cflag&(CSIZE|PARENB|CSTOPB|CRTSCTS))==CS8);
        assert(!(raw.c_lflag&(ICANON|ECHO|ISIG)));
        factory_ports_poll(page,UI_ACTION_SERIAL_SEND,now);
        int n=read(master,frame,sizeof(frame));
        assert(n==(page==UI_UART1?14:15)&&!memcmp(frame+n-2,"\r\n",2));
        assert(displayed.tx==(unsigned)n&&displayed.rx==0&&displayed.state==SER_WAIT);
        assert(write(master,frame,5)==5);
        factory_ports_poll(page,UI_ACTION_NONE,now+125);
        assert(displayed.state==SER_WAIT&&displayed.rx==5);
        assert(write(master,frame+5,n-5)==n-5);
        factory_ports_poll(page,UI_ACTION_NONE,now+250);
        assert(displayed.state==SER_MATCH&&displayed.rx==(unsigned)n);
        memcpy(previous,frame,n);
        factory_ports_poll(page,UI_ACTION_SERIAL_SEND,now+300);
        assert(read(master,frame,sizeof(frame))==n&&memcmp(previous,frame,n));
        assert(write(master,previous,n)==n);
        factory_ports_poll(page,UI_ACTION_NONE,now+400);
        assert(displayed.state==SER_WAIT);
        factory_ports_poll(page,UI_ACTION_NONE,now+2301);
        assert(displayed.state==SER_TIMEOUT);
        factory_ports_poll(page,UI_ACTION_SERIAL_CLEAR,now+2400);
        assert(displayed.state==SER_READY&&!displayed.tx&&!displayed.rx);
        assert(write(master,"A\x00\xFF",3)==3);
        factory_ports_poll(page,UI_ACTION_NONE,now+2600);
        assert(!strcmp(displayed.text,"A..")&&!strcmp(displayed.hex,"41 00 FF"));
    }
    factory_ports_stop();
    assert(port.fd==-1&&port.guard==-1);
    close(master);
}

/* Redirect production paths into the temporary directory, including /dev.
 * The fixture allows a regular file to emulate only block device 8:0. */
static int test_open(const char *path,int flags)
{
    assert((flags&O_ACCMODE)==O_RDONLY && !(flags&(O_CREAT|O_TRUNC)));
    assert(!strncmp(path,"/sys/",5)||!strcmp(path,"/dev/sda"));
    return open(path+1,flags);
}
static int test_stat(int fd,struct stat *st)
{
    if(fstat(fd,st))return -1;
    st->st_mode=S_IFBLK;
    st->st_rdev=makedev(8,0);
    return 0;
}
#define opendir(path) opendir((path)+1)
#define realpath(path,out) realpath((path)+1,out)
#define open test_open
#define fstat test_stat
#include "../factory_usb.c"
#undef fstat
#undef open
#undef realpath
#undef opendir
static struct usb_report usb;
void ui_usb_update(const struct usb_report *r) {usb=*r;}
static void put(const char *name,const char *s)
{
    FILE *f=fopen(name,"w");assert(f);
    assert(fputs(s,f)>=0);
    assert(!fclose(f));
}
static void wait_reader(void)
{
    for(int i=0;i<500&&atomic_load(&running);i++)usleep(1000);
    assert(!atomic_load(&running));
}
#define TREE "sys/bus/usb/devices/"
#define DISK TREE "1-1/1-1:1.0/block/sda"
static void test_usb(void)
{
    char tmp[]="/tmp/ky50-ports-test-XXXXXX";
    assert(mkdtemp(tmp)&&!chdir(tmp));
    factory_usb_poll(1,0,1);assert(usb.state==USB_NO_HOST);
    assert(!system("mkdir -p " TREE "usb1 " TREE "1-0:1.0 sys/block dev"));
    factory_usb_poll(1,0,500);assert(usb.state==USB_EMPTY);
    assert(!system("mkdir -p " DISK));
    put(TREE "1-1/devnum","2");
    put(TREE "1-1/bConfigurationValue","1");
    put(TREE "1-1/idVendor","ab12");
    put(TREE "1-1/idProduct","0034");
    put(TREE "1-1/1-1:1.0/bInterfaceClass","03");
    factory_usb_poll(1,0,1000);
    assert(usb.state==USB_FOUND&&usb.vid==0xab12&&usb.pid==0x34&&usb.type==3);
    put(TREE "1-1/1-1:1.0/bInterfaceClass","08");
    put(DISK "/dev","8:0");
    put(DISK "/size","15728640");
    assert(!mkdir("sys/block/sdb",0700));
    put("sys/block/sdb/dev","8:16");put("sys/block/sdb/size","2097152");
    factory_usb_poll(1,0,1500);assert(usb.state==USB_DISK_WAIT);
    assert(!symlink("../bus/usb/devices/1-1/1-1:1.0/block/sda","sys/block/sda"));
    put("dev/sda","short");
    factory_usb_poll(1,0,2000);assert(usb.state==USB_DISK_READ);
    wait_reader();factory_usb_poll(1,0,2500);assert(usb.state==USB_DISK_ERROR);
    assert(!truncate("dev/sda",4096));
    factory_usb_poll(1,1,2510);assert(usb.state==USB_DISK_READ);
    wait_reader();factory_usb_poll(1,0,3000);assert(usb.state==USB_DISK_OK&&usb.mib==7680);
    factory_usb_poll(0,0,3100);
    put(TREE "1-1/bConfigurationValue","0");
    factory_usb_poll(1,0,3200);assert(usb.state==USB_EMPTY&&!usb.vid&&!usb.mib);
    assert(!chdir("/"));
    char cleanup[100];
    snprintf(cleanup,sizeof(cleanup),"rm -r -- %s",tmp);
    assert(!system(cleanup));
}
int main(void)
{
    test_port(UI_RS485);test_port(UI_RS232);test_port(UI_UART1);
    test_usb();
    puts("PASS UART PTYs, baud, fragmented echo, stale echo, timeout, binary RX, USB hotplug and read-only verification");
    return 0;
}
