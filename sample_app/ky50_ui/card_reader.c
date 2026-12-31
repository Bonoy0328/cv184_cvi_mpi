#include "card_reader.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

enum { COMMAND=1, IRQ=4, ERROR_REG=6, FIFO=9, FIFO_LEVEL=10,
       CONTROL=12, FRAMING=13, TX_CONTROL=0x14, VERSION=0x37 };
static pthread_t worker;
static int running;
static enum card_kind selected;
static atomic_int cancelled, done;
static char result[112];
static uint64_t id_started_ms;

static uint64_t millis(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}

static int reg_write(int fd,uint8_t reg,uint8_t value)
{
    return pwrite(fd,&value,1,reg)==1?0:-1;
}

static int reg_read(int fd,uint8_t reg,uint8_t *data,size_t size)
{
    return pread(fd,data,size,reg)==(ssize_t)size?0:-1;
}

/* ISO/IEC 14443-A CRC, transmitted low byte first. */
static uint16_t crc_a(const uint8_t *data,size_t n)
{
    uint16_t crc=0x6363;
    while(n--) {
        uint8_t b=*data++ ^ (uint8_t)crc;
        b^=(uint8_t)(b<<4);
        crc=(crc>>8)^((uint16_t)b<<8)^((uint16_t)b<<3)^(b>>4);
    }
    return crc;
}

static int init_ic(int fd,int factory)
{
    uint8_t version,command;
    if(reg_read(fd,VERSION,&version,1))return -1;
    if(factory)printf("FACTORY_CARD IC version=0x%02X\n",version);
    if(!version||version==0xff){errno=ENODEV;return -1;}
    if(reg_write(fd,COMMAND,0x0f))return -1;
    usleep(50000);
    if(reg_read(fd,COMMAND,&command,1))return -1;
    if(command&0x10){errno=ETIMEDOUT;return -1;}
    /* 25 ms frame timeout, ASK 100%, 106 kbit/s and antenna drivers on. */
    static const uint8_t config[][2]={{0x2a,0x80},{0x2b,0xa9},{0x2c,0x03},{0x2d,0xe8},
        {0x12,0},{0x13,0},{0x24,0x26},{0x15,0x40},{0x11,0x3d}};
    for(size_t i=0;i<sizeof(config)/sizeof(config[0]);i++)
        if(reg_write(fd,config[i][0],config[i][1]))return -1;
    if(reg_read(fd,TX_CONTROL,&command,1)||reg_write(fd,TX_CONTROL,command|3))return -1;
    usleep(10000);
    return 0;
}

/* Returns 1 for the expected complete response, 0 for no/invalid RF frame,
 * -1 on host interface failure. A test reads one card in the field. */
static int exchange(int fd,const uint8_t *tx,size_t n,unsigned bits,uint8_t *rx,size_t expected,
                    unsigned retry_us)
{
    uint8_t irq=0,errors,count,control;
    if(reg_write(fd,COMMAND,0)||reg_write(fd,IRQ,0x7f)||reg_write(fd,FIFO_LEVEL,0x80))
        return -1;
    for(size_t i=0;i<n;i++)
        if(reg_write(fd,FIFO,tx[i]))return -1;
    if(reg_write(fd,FRAMING,bits)||reg_write(fd,COMMAND,0x0c)||reg_write(fd,FRAMING,0x80|bits))
        return -1;
    uint64_t deadline=millis()+45;
    do {
        if(reg_read(fd,IRQ,&irq,1))return -1;
        if(irq&0x33)break;
        usleep(retry_us);
    } while(!atomic_load(&cancelled)&&millis()<deadline);
    if(!(irq&0x20))return 0;
    if(reg_read(fd,ERROR_REG,&errors,1)||reg_read(fd,FIFO_LEVEL,&count,1)||
       reg_read(fd,CONTROL,&control,1))return -1;
    if((errors&0xdf)||count!=expected||(control&7))return 0;
    return reg_read(fd,FIFO,rx,expected)?-1:1;
}

static int read_uid(int fd,uint8_t *uid,size_t *length,uint8_t atqa[2],uint8_t *sak,int background)
{
    const uint8_t wake=0x52;
    /* Empty fields are common at idle. Avoid continuously bit-banging I2C
     * while waiting for the reader's 25 ms WUPA timeout. */
    int rc=exchange(fd,&wake,1,7,atqa,2,background?8000:500);
    *length=0;
    if(rc!=1)return rc;
    for(unsigned cascade=0;cascade<3;cascade++) {
        uint8_t packet[9]={0x93+2*cascade,0x20}, ack[3];
        rc=exchange(fd,packet,2,0,&packet[2],5,500);
        if(rc!=1)return rc;
        if((packet[2]^packet[3]^packet[4]^packet[5])!=packet[6])return 0;
        packet[1]=0x70;
        uint16_t crc=crc_a(packet,7);
        packet[7]=crc;packet[8]=crc>>8;
        rc=exchange(fd,packet,sizeof(packet),0,ack,3,500);
        if(rc!=1)return rc;
        crc=crc_a(ack,1);
        if(ack[1]!=(uint8_t)crc||ack[2]!=(crc>>8))return 0;
        if(!(ack[0]&4)) {
            memcpy(uid+*length,packet+2,4);*length+=4;*sak=ack[0];return 1;
        }
        if(packet[2]!=0x88||cascade==2)return 0;
        memcpy(uid+*length,packet+3,3);*length+=3;
    }
    return 0;
}

static void report_id(const char *name,const uint8_t *bytes,size_t n)
{
    char hex[21];
    for(size_t i=0;i<n;i++)snprintf(hex+2*i,3,"%02X",bytes[i]);
    snprintf(result,sizeof(result),"%s %s",name,hex);
}

static int scan_id(int fd,uint64_t deadline)
{
    struct pollfd pfd={.fd=fd,.events=POLLIN};
    while(millis()<deadline&&!atomic_load(&cancelled)) {
        int rc=poll(&pfd,1,50);
        if(rc<0&&errno==EINTR)continue;
        if(rc<0)return -1;
        if(rc) {
            uint8_t id[5];
            if(read(fd,id,sizeof(id))!=(ssize_t)sizeof(id))return -1;
            report_id("ID",id,sizeof(id));return 1;
        }
    }
    return 0;
}

static int scan_ic(int fd,uint64_t deadline)
{
    while(millis()<deadline&&!atomic_load(&cancelled)) {
        uint8_t uid[10],atqa[2],sak;
        size_t n;
        int rc=read_uid(fd,uid,&n,atqa,&sak,0);
        if(rc<0)return -1;
        if(rc==1) {
            report_id("IC UID",uid,n);
            printf("FACTORY_CARD IC ATQA=%02X%02X SAK=%02X\n",atqa[0],atqa[1],sak);
            return 1;
        }
        usleep(50000);
    }
    return 0;
}

static void *run_test(void *unused)
{
    (void)unused;
    const int ic=selected==CARD_IC;
    const char *name=ic?"IC":"ID";
    const char *stage="设备";
    int rc=-1,saved_errno=0;
    uint64_t started=millis();
    int lease=open(ic?"/dev/ky50-ic":"/dev/ky50-id",(ic?O_RDWR:O_RDONLY)|O_CLOEXEC|O_NONBLOCK);
    if(lease>=0) {
        uint64_t deadline=millis()+15000;
        if(ic) {
            stage="I2C";
            if(init_ic(lease,1)==0)
                rc=scan_ic(lease,deadline);
        } else rc=scan_id(lease,deadline);
    }
    if(!saved_errno)saved_errno=errno;
    id_started_ms=(!ic && rc==1)?started:0;
    if(id_started_ms)
        printf("FACTORY_ID_READ elapsed_ms=%llu\n",(unsigned long long)(millis()-started));
    if(lease>=0)close(lease);
    if(rc<0)snprintf(result,sizeof(result),"%s %s失败 (%d)",name,stage,saved_errno);
    else if(!rc)snprintf(result,sizeof(result),"%s 未读到卡",name);
    if(!atomic_load(&cancelled))printf("FACTORY_CARD %s\n",result);
    atomic_store(&done,1);
    return NULL;
}

const char *card_test_start(enum card_kind kind)
{
    card_watch_poll(0);
    if(running)return "正在读卡，请稍候";
    selected=kind;
    atomic_store(&cancelled,0);atomic_store(&done,0);
    if(pthread_create(&worker,NULL,run_test,NULL))return "读卡测试启动失败";
    running=1;
    return kind==CARD_IC?"请刷 IC 卡 (15s)":"请刷 ID 卡 (15s)";
}

const char *card_test_poll(uint64_t *id_start)
{
    if(!running||!atomic_load(&done))return NULL;
    pthread_join(worker,NULL);running=0;
    *id_start=id_started_ms;
    return result;
}

void card_test_cancel(void)
{
    if(running) {
        atomic_store(&cancelled,1);
        pthread_join(worker,NULL);running=0;
    }
}

/* A continuous presentation generates one access attempt, while each
 * valid frame still renews the home idle timer. Preserve latch across pages. */
static pthread_mutex_t token_lock=PTHREAD_MUTEX_INITIALIZER;
static char pending_card[33],held[2][33];
static uint64_t last_seen[2];
static void observe_card(int kind,const uint8_t *data,size_t len)
{
    if(!len||len>10)return;
    char token[33]={kind==CARD_IC?'C':'D',':'};
    for(size_t i=0;i<len;i++)snprintf(token+2+i*2,3,"%02X",data[i]);
    uint64_t now=millis();
    if(strcmp(held[kind],token)||now-last_seen[kind]>1400){
        pthread_mutex_lock(&token_lock);
        if(!*pending_card)memcpy(pending_card,token,sizeof token);
        pthread_mutex_unlock(&token_lock);
    }
    last_seen[kind]=now;
    memcpy(held[kind],token,sizeof token);
}
int card_take(char token[33])
{
    pthread_mutex_lock(&token_lock);
    memcpy(token,pending_card,33);memset(pending_card,0,sizeof pending_card);
    pthread_mutex_unlock(&token_lock);
    return !!*token;
}
static pthread_t watch_thread;
static atomic_int watch_events;
static int watching;
static uint64_t watch_retry_ms;

static void *watch_cards(void *unused)
{
    (void)unused;
    int ic=-1,id=-1;
    uint64_t next_ic=0,next_id=0;
    int id_status=-2,ic_status=-2;
    while(!atomic_load(&cancelled)) {
        uint64_t now=millis();
        if(id<0 && now>=next_id) {
            id=open("/dev/ky50-id",O_RDONLY|O_NONBLOCK|O_CLOEXEC);
            int status=id<0?-errno:0;
            if(status!=id_status)printf("WAKE_READER ID rc=%d\n",status);
            id_status=status;
            next_id=now+2000;
        }
        if(now>=next_ic) {
            int rc=0;
            if(ic<0) {
                ic=open("/dev/ky50-ic",O_RDWR|O_NONBLOCK|O_CLOEXEC);
                if(ic<0 || init_ic(ic,0))rc=-1;
            }
            if(!rc && !atomic_load(&cancelled)) {
                uint8_t uid[10],atqa[2],sak;
                size_t length;
                rc=read_uid(ic,uid,&length,atqa,&sak,1);
                if(rc>0)observe_card(CARD_IC,uid,length);
            }
            int status=rc<0?-errno:0;
            if(status!=ic_status)printf("WAKE_READER IC rc=%d\n",status);
            ic_status=status;
            if(rc>0)atomic_fetch_or(&watch_events,CARD_EVENT_IC);
            /* A card selected by read_uid must leave ACTIVE before the next
             * presence check. Closing the device switches its field off. */
            if(rc && ic>=0) {close(ic);ic=-1;}
            next_ic=millis()+(rc<0?2000:rc?260:85);
        }
        struct pollfd pfd={.fd=id,.events=POLLIN};
        int ready=poll(&pfd,1,20);
        if(ready<0 && errno==EINTR)continue;
        if(ready && id>=0) {
            uint8_t data[5];
            int valid=ready>0 && (pfd.revents&POLLIN) && read(id,data,sizeof(data))==(ssize_t)sizeof(data);
            if(valid){observe_card(CARD_ID,data,sizeof data);atomic_fetch_or(&watch_events,CARD_EVENT_ID);}
            /* The kernel stops its sampler on the first complete EM4100 ID. */
            close(id);id=-1;
            next_id=millis()+(valid?260:2000);
        }
    }
    if(id>=0)close(id);
    if(ic>=0)close(ic);
    return NULL;
}

/* The UI thread serializes monitor and factory ownership. Join before
 * returning to the menu so the existing tests can open either reader. */
int card_watch_poll(int enable)
{
    if(!enable) {
        if(watching) {
            atomic_store(&cancelled,1);
            pthread_join(watch_thread,NULL);
            watching=0;
            memset(pending_card,0,sizeof pending_card);
        }
        return 0;
    }
    if(!watching && !running && millis()>=watch_retry_ms) {
        atomic_store(&cancelled,0);
        atomic_store(&watch_events,0);
        for(int i=0;i<2;i++)if(*held[i])last_seen[i]=millis();
        int rc=pthread_create(&watch_thread,NULL,watch_cards,NULL);
        if(rc) {
            fprintf(stderr,"WAKE_READER worker rc=%d\n",rc);
            watch_retry_ms=millis()+2000;
            return 0;
        }
        watching=1;
    }
    return watching?atomic_exchange(&watch_events,0):0;
}
