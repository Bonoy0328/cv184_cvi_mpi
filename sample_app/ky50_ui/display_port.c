/* Reuse the verified panel transport, timing, CRC workaround and three VB
 * blocks. Never overwrite a buffer after submitting it to VO.
 */
#include "ky50_features.h"
#include "../ky50_sensor/display.c"
#include "media.h"
#include "pixels.h"
#include "factory.h"
#include "scanout.h"
static const char *snapshot_path;
void media_display_snapshot(const char *path) { snapshot_path=path; }
static int splash_fd = -1;
static int first_frame;
static int keep_stream;
/* Same working DISP_ADDR0_L as linux_5.10/drivers/video/ky50_startup.c.
 * The panel and its DMA buffers are below 4 GiB on KY50. */
enum { DISP_BASE = 0x0a094000, DISP_SIZE = 4096, DISP_ADDR0_L = 0x34 };
static volatile const uint32_t *disp_regs;
static Scanout scanout;
static int trace_scanout;
static unsigned deferred, submitted, late_hits;

static void release_splash(void)
{
    if(splash_fd<0) return;
    if(write(splash_fd,"0",1)!=1) perror("release startup display");
    close(splash_fd);
    splash_fd=-1;
}

int media_display_has_splash(void) { return keep_stream; }

int media_backlight(int level)
{
    /* Keep the GPIO owner and the boot/upgrade handoff unchanged. The
     * driver selects this fallback only at off/full or if PWM fails. */
    if(backlight_fd<0 || first_frame || gpio_set(backlight_fd,level!=0,0))return -1;
    if(factory_light_pwm(1,level)) {
        gpio_set(backlight_fd,1,0);
        factory_light_pwm(1,255);
        return -1;
    }
    return 0;
}

int media_display_start(void)
{
    /* The startup driver checks the reserved DMA address, stride, timing,
     * running timing generator and DSI HS mode. Never reconfigure that link. */
    splash_fd=open("/sys/bus/platform/devices/ky50-startup/active",O_RDWR|O_CLOEXEC);
    char state=0;
    keep_stream=splash_fd>=0 && pread(splash_fd,&state,1,0)==1 && state=='1';
    printf("STARTUP panel=%s splash=%d\n",keep_stream?"keep-dsi":"reset",keep_stream);
    first_frame=1;
    if(start_panel(keep_stream?PANEL_KEEP_STREAM:PANEL_COLD_DEFER_BL))return -1;
    int fd=open("/dev/mem",O_RDONLY|O_SYNC|O_CLOEXEC);
    if(fd<0){perror("open DISP");return -1;}
    void *regs=mmap(NULL,DISP_SIZE,PROT_READ,MAP_SHARED,fd,DISP_BASE);
    close(fd);
    if(regs==MAP_FAILED){perror("map DISP");return -1;}
    disp_regs=regs;
    scanout=(Scanout){0};
    trace_scanout=getenv("KY50_TRACE_STALL")!=NULL;
    deferred=submitted=late_hits=0;
    return 0;
}

/* Try a different block before deferring. In particular, after a hot start
 * DISP may still point at the first address of the newly created pool. */
static int acquire_canvas(void)
{
    for(unsigned i=0;i<3;i++) {
        if(camera_display_acquire())return -1;
        uint32_t addr=output.stVFrame.u64PhyAddr[0];
        if(!scanout_busy(scanout,disp_regs[DISP_ADDR0_L/4],addr))
            return camera_display_map();
        int rc=CVI_VB_ReleaseBlock(output_block);
        output_block=VB_INVALID_HANDLE;
        if(rc)return -1;
        ++deferred;
    }
    return MEDIA_DISPLAY_RETRY;
}

int media_display_present(const unsigned char *rgb,const uint32_t *argb)
{
    int rc=acquire_canvas();
    if(rc)return rc;
    uint32_t addr=output.stVFrame.u64PhyAddr[0];
    /* pixels_blend covers all 480 RGB pixels. Clear only the stride padding,
     * never expose a temporary all-black frame to the display engine. */
    for(unsigned y=0;y<HEIGHT;y++) {
        unsigned char *dst=canvas+y*OUT_STRIDE;
        const unsigned char *src=rgb+y*WIDTH*3;
        const uint32_t *ui=argb+y*WIDTH;
        pixels_blend(dst,src,ui,WIDTH);
        memset(dst+WIDTH*3,0,OUT_STRIDE-WIDTH*3);
    }
    if(snapshot_path) {
        FILE *f=fopen(snapshot_path,"wb");
        int ok=f!=NULL;
        if(f) {
            if(fprintf(f,"P6\n480 854\n255\n")<0) ok=0;
            for(unsigned y=0;y<HEIGHT;y++)
                if(fwrite(canvas+y*OUT_STRIDE,3,WIDTH,f)!=WIDTH) ok=0;
            if(fclose(f)) ok=0;
        }
        printf("SNAPSHOT %s %s\n",snapshot_path,ok?"OK":"FAILED");snapshot_path=NULL;
    }
    if(trace_scanout && disp_regs[DISP_ADDR0_L/4]==addr)++late_hits;
    rc=camera_display_end();
    if(rc)return -1;
    scanout_sent(&scanout,addr);
    ++submitted;
    if(trace_scanout && (submitted==1 || submitted%300==0))
        printf("DISPLAY scanout submitted=%u busy_blocks=%u late_hits=%u\n",
               submitted,deferred,late_hits);
    if(first_frame) {
        /* Allow one 60 Hz scan before releasing the startup clock references. */
        if(reset_delay(20) || (!keep_stream && gpio_set(backlight_fd,1,0))) return -1;
        release_splash();
        first_frame=0;
    }
    return 0;
}
void media_display_stop(void)
{
    if(disp_regs){munmap((void *)disp_regs,DISP_SIZE);disp_regs=NULL;}
    release_splash();
    if(!access("/ky50-ram/init",X_OK)){
        /* The RAM installer reopens VO with the current link timing. Leave
         * DSI, LCD/TP reset, pin mux and backlight untouched on this exit. */
        release_video_frame();
        if(vo_enabled)CVI_VO_Disable(0);
        return;
    }
    camera_display_stop();
}
