#define _GNU_SOURCE
#include "factory_mic.h"
#include "factory.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

/* One hardware period is 20 ms. Keep only the microphone channel, at the
 * 24 kHz mono rate consumed by ky50_play --stream. No pathname or Flash. */
enum { PERIOD_MS=20, FRAMES=960, LIMIT=30000/PERIOD_MS };
static int input=-1,clip=-1,playing;
static unsigned periods,peak,meter,clipped;
static uint64_t start_ms;
static int dc,history[4];

static void clear_clip(void)
{
    if(input>=0)close(input);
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
    input=open("/dev/ky50-ai",O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if(input<0) {capture_error("open",errno);return;}
    start_ms=ui_monotonic_ms();
    dc=0;
    for(int i=0;i<4;i++)history[i]=0;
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
    ui_mic_state(MIC_READY,duration,0);
}

/* Remove DC, then low-pass before 2:1 decimation. Mute ADC settling and
 * fade in over one period to avoid playing the microphone bias transient. */
static int append_period(const int16_t *stereo)
{
    int16_t mono[FRAMES/2];
    for(int i=0;i<FRAMES;i++) {
        int sample=stereo[2*i];
        dc+=sample-dc/128;
        int x=sample-dc/128;
        if(i&1) {
            int v=(history[0]+4*history[1]+6*history[2]+4*history[3]+x)/16;
            if(periods<5)v=0;
            else if(periods==5)v=v*i/FRAMES;
            if(v>32767)v=32767;
            if(v< -32768)v=-32768;
            mono[i/2]=(int16_t)v;
            unsigned a=(unsigned)abs(v);
            if(a>meter)meter=a;
            if(a>peak)peak=a;
        }
        if(periods>=5 && abs(sample)>=32767)clipped++;
        history[0]=history[1];history[1]=history[2];history[2]=history[3];history[3]=x;
    }
    ssize_t n;
    do n=write(clip,mono,sizeof(mono));while(n<0&&errno==EINTR);
    if(n!=sizeof(mono))return n<0?-errno:-EIO;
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
        if(rc) {capture_error("write",-rc);return;}
        if(periods==LIMIT) {finish_recording(1);return;}
    }
    uint64_t elapsed=ui_monotonic_ms()-start_ms;
    if(elapsed>periods*PERIOD_MS+500)capture_error("timeout",ETIMEDOUT);
    else if(elapsed>=30000)finish_recording(1);
}
