/* SPDX-License-Identifier: GPL-2.0-or-later
 * GC0328 640x480 BT.601 / onboard ISP / 8-bit I2C register protocol.
 * KY50 wiring follows sheet 2/7, never the GC0308 register protocol.
 */
#include "gc0328.h"
#include "gc0328_regs.h"
#include "media.h"
#include "cvi_mipi.h"
#include "cvi_vi.h"
#include "cvi_vb.h"
#include "cvi_buffer.h"
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
static unsigned long long sensor_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000ULL+t.tv_nsec/1000000;
}
static int bus=-1,gpio=-1,clock_up,dev_up,pipe_up,started,channel_up;
static int capture_dev, shared_clocks, receiver_up;
static VB_POOL dvp_pool=VB_INVALID_POOLID;
static int pool_attached;
static volatile uint32_t *mux;
static const unsigned offsets[]={0xb8,0xbc,0xf0,0x138,0x13c,0x140,0x144,0x148,
    0x14c,0x150,0x154,0x158,0x15c,0x160,0x164};
static uint32_t saved[sizeof(offsets)/sizeof(offsets[0])];
#define CHECK(x) do { int r=(x);if(r){fprintf(stderr,"GC0328 %s failed %#x\n",#x,r);return -1;} }while(0)
static int reg_write(unsigned char addr,unsigned char value)
{
    unsigned char data[]={addr,value};return write(bus,data,2)==2?0:-1;
}
static int reg_read(unsigned char addr)
{
    unsigned char value=0;
    struct i2c_msg messages[]={{.addr=0x21,.len=1,.buf=&addr},
        {.addr=0x21,.flags=I2C_M_RD,.len=1,.buf=&value}};
    struct i2c_rdwr_ioctl_data rd={.msgs=messages,.nmsgs=2};
    return ioctl(bus,I2C_RDWR,&rd)==2?value:-1;
}
static int power_down(int value)
{
    struct gpiohandle_data data={.values={value}};
    return ioctl(gpio,GPIOHANDLE_SET_LINE_VALUES_IOCTL,&data);
}
static int receiver_yuyv(void)
{
    /* BT.601 defaults to Cb Y Cr Y even when the VI frame is labelled YUYV.
     * Use the SDK CIF ioctl to make the actual DMA order match VI/VPSS. */
    int fd=open("/dev/cv184x-mipi-rx",O_RDWR|O_CLOEXEC);
    if(fd<0) return -1;
    struct bt_fmt_out_s format={.devno=capture_dev,.fmt_out=BT_FMT_OUT_YCBYCR};
    int rc=ioctl(fd,CVI_MIPI_SET_BT_FMT_OUT,&format);
    close(fd);return rc;
}
static int board_prepare(void)
{
    for(int i=0;i<16;i++) {
        char path[40];struct gpiochip_info info={0};
        snprintf(path,sizeof(path),"/dev/gpiochip%d",i);
        int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0) continue;
        if(!ioctl(fd,GPIO_GET_CHIPINFO_IOCTL,&info)&&!strcmp(info.label,"3021000.gpio")) {
            struct gpiohandle_request req={.lineoffsets={1},.lines=1,
                .flags=GPIOHANDLE_REQUEST_OUTPUT,.default_values={1}};
            strcpy(req.consumer_label,"ky50-gc0328");
            int rc=ioctl(fd,GPIO_GET_LINEHANDLE_IOCTL,&req);close(fd);
            if(rc) return -1;
            gpio=req.fd;break;
        }
        close(fd);
    }
    if(gpio<0) return -1;
    int fd=open("/dev/mem",O_RDWR|O_SYNC|O_CLOEXEC);if(fd<0) return -1;
    void *p=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0x03001000);close(fd);
    if(p==MAP_FAILED) return -1;
    mux=p;
    for(unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++) saved[i]=mux[offsets[i]/4];
    mux[0xb8/4]&=~7U;mux[0xbc/4]&=~7U;
    mux[0xf0/4]=(mux[0xf0/4]&~7U)|3;
    return 0;
}
static int start(int parallel)
{
    unsigned long long begin=sensor_ms();
    capture_dev=parallel?2:0;shared_clocks=parallel;
    const char *wiring=getenv("KY50_DVP_CLOCK_WIRING");
    int swapped=wiring && !strcmp(wiring,"swapped");
    CHECK(board_prepare());
    struct combo_dev_attr_s attr={.input_mode=INPUT_MODE_BT601,.mac_clk=RX_MAC_CLK_400M,
        .mclk={.cam=0,.freq=CAMPLL_FREQ_24M},.devno=capture_dev,
        /* VI copies active_w/h into its crop, independently of width/height. */
        .img_size={.width=640,.height=480,.max_width=640,.max_height=480,
            .active_w=640,.active_h=480},
        .ttl_attr={.vi=TTL_VI_SRC_VI1,.ttl_fmt=TTL_VSDE_11B,.raw_data_type=RAW_DATA_8BIT,
        .func={6,-1,-1,5,3,8,9,7,1,2,0,4,-1,-1,-1,-1,-1,-1,-1,-1}}};
    CHECK(CVI_MIPI_SetMipiReset(capture_dev,1));
    CHECK(CVI_MIPI_SetMipiAttr(capture_dev,&attr));receiver_up=1;
    CHECK(receiver_yuyv());
    /* KY50 J7.13 FP-CLK -> module pin 12 IM_MCK; J7.17 FP-PCLK <-
     * module pin 8 IM_PCLK (24-position cable reverses numbering).
     * Schematic places MCLK on VIVO_CLK and PCLK on VIVO_D10; this differs
     * from SDK's fixed VI1_CLK pad. Preserve sensor clock while verifying
     * actual board reception; a missing frame must fail and roll back. */
    mux[0x164/4]=(mux[0x164/4]&~7U)|(swapped?1:5);
    mux[0x138/4]=(mux[0x138/4]&~7U)|(swapped?5:1);
    CHECK(CVI_MIPI_SetSensorClock(0,1));clock_up=1;
    usleep(10000);CHECK(power_down(0));usleep(20000);
    bus=open("/dev/i2c-2",O_RDWR|O_CLOEXEC);if(bus<0) return -1;
    CHECK(ioctl(bus,I2C_SLAVE,0x21));
    /* The first read can NACK after releasing PWDN. Keep the MIPI pipes
     * running while waiting for the sensor instead of restarting all three. */
    int id=reg_read(0xf0);
    for(int attempt=1;id<0 && attempt<=5;attempt++) {
        usleep(20000);
        id=reg_read(0xf0);
        printf("GC0328 ID retry=%d result=%#x\n",attempt,id);
    }
    printf("GC0328 I2C2/0x21 chip_id=%#x expected=0x9d\n",id);
    if(id!=0x9d) return -1;
    unsigned long long probed=sensor_ms();
    for(unsigned i=0;i<sizeof(gc0328_regs)/sizeof(gc0328_regs[0]);i++) {
        /* Keep clock/sync/data outputs off until the VI receiver is ready. */
        unsigned char addr=gc0328_regs[i][0];
        CHECK(reg_write(addr,(addr==0xf1||addr==0xf2)?0:gc0328_regs[i][1]));
        if(gc0328_regs[i][0]==0xfe && gc0328_regs[i][1]==0x80) usleep(5000);
    }
    /* KY50 J7: page 0 pad drive 0x11 -> 0x13 changes only PCLK
     * (4 -> 10 mA). Keep DATA at 4 mA, SYNC at 8 mA and MCLK unchanged.
     * Some modules produce line-width errors at 4 mA even at half speed.
     * Y Cb Y Cr; VS low-valid, HREF high-valid, falling-edge data launch.
     * 0x46=0x03 gives SOF but no complete frames with this TTL receiver.
     * Page0 0x43 bit0 inverts luminance too: white-background fingerprint.
     * Exact 640x480 crop; outputs stay disabled during VI setup. */
    static const unsigned char format[][2]={{0xfe,0},{0x24,0x13},{0x43,0x01},{0x44,0x22},{0x46,0x02},
        {0x50,1},{0x51,0},{0x52,0},{0x53,0},{0x54,0},{0x55,1},{0x56,0xe0},
        {0x57,2},{0x58,0x80},{0xf1,0},{0xf2,0}};
    for(unsigned i=0;i<sizeof(format)/sizeof(format[0]);i++) CHECK(reg_write(format[i][0],format[i][1]));
    if(!swapped) {
        fprintf(stderr,"GC0328 initialized, but schematic PCLK=VIVO_D10 cannot feed VI1_CLK. "
            "Rewire clocks and set verified KY50_DVP_CLOCK_WIRING=swapped before capture.\n");
        return -2;
    }
    unsigned long long configured=sensor_ms();
    VI_DEV_ATTR_S dev={.snrFps=20,.stSize={640,480},.enIntfMode=VI_MODE_BT601,
        .enScanMode=VI_SCAN_PROGRESSIVE,
        .enInputDataType=VI_DATA_TYPE_YUV,.enDataSeq=VI_DATA_SEQ_YUYV,
        .enWorkMode=VI_WORK_MODE_1Multiplex,.enYuvSceneMode=VI_ISP_YUV_SCENE_BYPASS};
    VI_DEV_BIND_PIPE_S bind={.u32Num=1,.MipiDev=capture_dev};
    for(int i=0;i<VI_MAX_PIPE_NUM;i++) bind.PipeId[i]=i?-1:capture_dev;
    CHECK(CVI_VI_SetDevAttr(capture_dev,&dev));CHECK(CVI_VI_SetDevBindAttr(capture_dev,&bind));
    CHECK(CVI_VI_EnableDev(capture_dev));dev_up=1;
    VI_PIPE_ATTR_S pipe={.u32MaxW=640,.u32MaxH=480,.enPixFmt=PIXEL_FORMAT_RGB_BAYER_12BPP,
        .enBitWidth=DATA_BITWIDTH_12,.stFrameRate={-1,-1},.bNrEn=CVI_TRUE,
        .bYuvBypassPath=CVI_TRUE,.enCompressMode=COMPRESS_MODE_NONE};
    CHECK(CVI_VI_CreatePipe(capture_dev,&pipe));pipe_up=1;
    CHECK(CVI_VI_StartPipe(capture_dev));started=1;
    VI_CHN_ATTR_S channel={.stSize={640,480},.enPixelFormat=PIXEL_FORMAT_YUYV,
        .enDynamicRange=DYNAMIC_RANGE_SDR8,.enVideoFormat=VIDEO_FORMAT_LINEAR,
        .enCompressMode=COMPRESS_MODE_NONE,.u32Depth=parallel?1:2,.u32BindVbPool=(unsigned)-1};
    CHECK(CVI_VI_SetChnAttr(capture_dev,0,&channel));
    if(parallel) {
        /* Keep YUYV out of the shared 1080p pool. SetChnAttr resets the
         * binding, EnableChn immediately queues VI_CHN_0_BUF blocks. */
        VB_POOL_CONFIG_S pool={
            .u32BlkSize=COMMON_GetPicBufferSize(640,480,PIXEL_FORMAT_YUYV,
                DATA_BITWIDTH_8,COMPRESS_MODE_NONE,DEFAULT_ALIGN),
            .u32BlkCnt=VI_CHN_0_BUF+channel.u32Depth+1, /* one application frame */
            .enRemapMode=VB_REMAP_MODE_CACHED};
        strcpy(pool.acName,"ky50-dvp");
        dvp_pool=CVI_VB_CreatePool(&pool);
        if(dvp_pool==VB_INVALID_POOLID) {
            fprintf(stderr,"GC0328 cannot allocate DVP pool\n");
            return -1;
        }
        CHECK(CVI_VI_AttachVbPool(capture_dev,0,dvp_pool));pool_attached=1;
    }
    CHECK(CVI_VI_EnableChn(capture_dev,0));channel_up=1;
    CHECK(reg_write(0xf2,1));CHECK(reg_write(0xf1,7));
    printf("GC0328 probe_ms=%llu config_ms=%llu vi_ms=%llu\n",
        probed-begin,configured-probed,sensor_ms()-configured);
    printf("GC0328 streaming 640x480 YUYV BT601, VS low-valid/HREF high-valid, wiring=swapped, inverse=on\n");
    return 0;
}
int gc0328_start(void) { return start(0); }
int gc0328_start_parallel(void) { return start(1); }
void gc0328_stop(void)
{
    if(channel_up) CVI_VI_DisableChn(capture_dev,0);
    if(pool_attached){CVI_VI_DetachVbPool(capture_dev,0);pool_attached=0;}
    /* VI needs the final frame boundary to stop; keep PCLK/sync running. */
    if(started) CVI_VI_StopPipe(capture_dev);
    if(pipe_up) CVI_VI_DestroyPipe(capture_dev);
    if(dev_up) CVI_VI_DisableDev(capture_dev);
    if(dvp_pool!=VB_INVALID_POOLID) {
        if(CVI_VB_DestroyPool(dvp_pool))fprintf(stderr,"GC0328 release DVP pool failed\n");
        dvp_pool=VB_INVALID_POOLID;
    }
    if(bus>=0) { reg_write(0xfe,0);reg_write(0xf1,0);reg_write(0xf2,0);close(bus);bus=-1; }
    if(gpio>=0) power_down(1);
    if(receiver_up) { CVI_MIPI_SetMipiReset(capture_dev,1);receiver_up=0; }
    if(clock_up&&!shared_clocks) CVI_MIPI_SetSensorClock(0,0);
    if(mux) {
        for(unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++) mux[offsets[i]/4]=saved[i];
        munmap((void *)mux,4096);mux=NULL;
    }
    if(gpio>=0) { close(gpio);gpio=-1; }
    clock_up=dev_up=pipe_up=started=channel_up=0;
}
