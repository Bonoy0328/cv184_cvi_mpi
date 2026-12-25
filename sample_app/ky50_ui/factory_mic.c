#define _GNU_SOURCE
#include "factory_mic.h"
#include "factory.h"
#include "mic_anr.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

enum { PERIOD_MS=MIC_PERIOD_MS, FRAMES=MIC_PERIOD_FRAMES, LIMIT=MIC_PERIOD_LIMIT };
static int input=-1,clip=-1,playing;
static unsigned periods,peak,meter,clipped;
static uint64_t start_ms;
static int dc;
static struct mic_anr *anr;

static void clear_clip(void)
{
    if(input>=0)close(input);
    mic_anr_close(anr);
    anr=NULL;
    if(clip>=0)close(clip);
    input=clip=-1;
    periods=peak=meter=clipped=0;
}

void factory_mic_leave(void)
{
    if(playing)factory_speaker_cancel();
    if(playing||clip>=0||input>=0)puts("FACTORY_MIC cleared");
    playing=0;
    clear_clip();
}

static void capture_error(const char *stage,int error)
{
    fprintf(stderr,"FACTORY_MIC error=%s errno=%d periods=%u\n",stage,error,periods);
    clear_clip();
    ui_mic_state(MIC_FAILED,0,0);
}

static void start_recording(void)
{
    if(factory_audio_busy()) {
        ui_mic_state(MIC_BUSY,periods*PERIOD_MS,0);
        return;
    }
    clear_clip();
    clip=memfd_create("ky50-mic",MFD_CLOEXEC);
    if(clip<0) {capture_error("memfd",errno);return;}
    anr=mic_anr_open(clip);
    if(!anr) {capture_error("anr_init",errno);return;}
    input=open("/dev/ky50-ai",O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if(input<0) {capture_error("open",errno);return;}
    start_ms=ui_monotonic_ms();
    dc=0;
    ui_mic_state(MIC_RECORDING,0,0);
    puts("FACTORY_MIC recording");
}

static void finish_recording(int automatic)
{
    close(input);
    input=-1;
    unsigned duration=periods*PERIOD_MS;
    printf("FACTORY_MIC stop=%s ms=%u elapsed=%llu peak=%u clipped=%u\n",
           automatic?"auto":"manual",duration,(unsigned long long)(ui_monotonic_ms()-start_ms),
           peak,clipped);
    if(duration<200) {
        clear_clip();
        ui_mic_state(MIC_SHORT,0,0);
        return;
    }
    int rc=mic_anr_finish(anr);
    if(rc) {capture_error("anr_flush",-rc);return;}
    mic_anr_close(anr);
    anr=NULL;
    ui_mic_state(MIC_READY,duration,0);
}

/* Keep the existing left channel, DC removal and ADC settling envelope.
 * The meter measures the signal before ANR, independently of replay gain. */
static int append_period(const int16_t *stereo)
{
    int16_t mono[FRAMES];
    for(int i=0;i<FRAMES;i++) {
        int sample=stereo[2*i];
        dc+=sample-dc/128;
        int x=sample-dc/128;
        if(periods<5)x=0;
        else if(periods==5)x=x*i/FRAMES;
        mono[i]=x>32767?32767:x< -32768?-32768:x;
        if(periods>=5 && abs(sample)>=32767)clipped++;
    }
    int rc=mic_anr_push(anr,mono,&meter);
    if(rc)return rc;
    if(meter>peak)peak=meter;
    periods++;
    if(periods%5==0) {
        ui_mic_state(MIC_RECORDING,periods*PERIOD_MS,meter);
        meter=0;
    }
    return 0;
}

void factory_mic_poll(enum ui_action action)
{
    if(playing) {
        if(action==UI_ACTION_MIC_STOP)factory_speaker_cancel();
        int result=factory_replay_result();
        if(result) {
            playing=0;
            ui_mic_state(result==-ECANCELED?MIC_READY:result>0?MIC_DONE:MIC_PLAY_FAILED,
                         periods*PERIOD_MS,0);
        }
        return;
    }
    if(input<0) {
        if(action==UI_ACTION_MIC_RECORD)start_recording();
        else if(action==UI_ACTION_MIC_PLAY && clip>=0) {
            if(lseek(clip,0,SEEK_SET)<0 || factory_play_recording(ui_mic_level(),clip))
                ui_mic_state(MIC_PLAY_FAILED,periods*PERIOD_MS,0);
            else {
                playing=1;
                ui_mic_state(MIC_PLAYING,periods*PERIOD_MS,0);
            }
        }
        return;
    }
    if(action==UI_ACTION_MIC_STOP) {finish_recording(0);return;}
    /* Never wait for DMA in the touch/render loop. Drain any complete
     * periods accumulated while LVGL was flushing a frame. */
    for(int j=0;j<16;j++) {
        int16_t stereo[2*FRAMES];
        ssize_t n=read(input,stereo,sizeof(stereo));
        if(n<0 && (errno==EAGAIN || errno==EINTR))break;
        if(n==0) {finish_recording(1);return;}
        if(n!=sizeof(stereo)) {capture_error("read",n<0?errno:EIO);return;}
        int rc=append_period(stereo);
        if(rc) {capture_error("anr_stream",-rc);return;}
        if(periods==LIMIT) {finish_recording(1);return;}
    }
    uint64_t elapsed=ui_monotonic_ms()-start_ms;
    if(elapsed>periods*PERIOD_MS+500)capture_error("timeout",ETIMEDOUT);
    else if(elapsed>=30000)finish_recording(1);
}
