/* Reuse the verified panel transport, timing, CRC workaround and three VB
 * blocks. Never overwrite a buffer after submitting it to VO.
 */
#include "ky50_features.h"
#include "../ky50_sensor/display.c"
#include "media.h"
#include "pixels.h"
static const char *snapshot_path;
void media_display_snapshot(const char *path) { snapshot_path=path; }
static int splash_fd = -1;
static int first_frame;
static int keep_stream;

static void release_splash(void)
{
    if(splash_fd<0) return;
    if(write(splash_fd,"0",1)!=1) perror("release startup display");
    close(splash_fd);
    splash_fd=-1;
}

int media_display_has_splash(void) { return keep_stream; }

int media_display_start(void)
{
    /* The startup driver checks the reserved DMA address, stride, timing,
     * running timing generator and DSI HS mode. Never reconfigure that link. */
    splash_fd=open("/sys/bus/platform/devices/ky50-startup/active",O_RDWR|O_CLOEXEC);
    char state=0;
    keep_stream=splash_fd>=0 && pread(splash_fd,&state,1,0)==1 && state=='1';
    printf("STARTUP panel=%s splash=%d\n",keep_stream?"keep-dsi":"reset",keep_stream);
    first_frame=1;
    return start_panel(keep_stream?PANEL_KEEP_STREAM:PANEL_COLD_DEFER_BL);
}
int media_display_present(const unsigned char *rgb,const uint32_t *argb)
{
    if(camera_display_begin()) return -1;
    for(unsigned y=0;y<HEIGHT;y++) {
        unsigned char *dst=canvas+y*OUT_STRIDE;
        const unsigned char *src=rgb+y*WIDTH*3;
        const uint32_t *ui=argb+y*WIDTH;
        pixels_blend(dst,src,ui,WIDTH);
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
    int rc=camera_display_end();
    if(!rc && first_frame) {
        /* Allow one 60 Hz scan before releasing the startup clock references. */
        if(reset_delay(20) || (!keep_stream && gpio_set(backlight_fd,1,0))) return -1;
        release_splash();
        first_frame=0;
    }
    return rc;
}
void media_display_stop(void)
{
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
