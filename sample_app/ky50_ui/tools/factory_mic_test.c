/* Synthetic periods only. No real ADC, speaker, recording file or wall clock. */
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <string.h>
#include <cvi_comm_aio.h>
#include <cviaudio_algo_interface.h>
static uint64_t now;
static int fail_open,fail_read,source,again,reference_only,stuck;
static int test_open(const char *path,int flags);
static ssize_t test_read(int fd,void *buf,size_t size);
#define open test_open
#define read test_read
#include "../factory_mic.c"
#undef open
#undef read

/* Exercise the one-hop delay and writable SDK buffers on a non-ARM host.
 * The algorithm itself is tested separately with the real ARM archive. */
static int live,fail_anr;
static short pending[160];
void *CviAud_Algo_Init(int mask,void *param)
{
    AI_TALKVQE_CONFIG_S *cfg=param;
    assert(!live && mask==AI_TALKVQE_MASK_ANR && cfg->u32OpenMask==(unsigned)mask);
    assert(cfg->s32WorkSampleRate==16000 && cfg->stAnrCfg.para_nr_snr_coeff==11);
    if(fail_anr==1)return NULL;
    memset(pending,0,sizeof(pending));
    live=1;
    return pending;
}
int CviAud_Algo_Process(void *handle,short *in,short *ref,short *out,int len)
{
    assert(live && handle==pending && !ref && len==160);
    if(fail_anr==2)return -1;
    memcpy(out,pending,sizeof(pending));
    memcpy(pending,in,sizeof(pending));
    memset(in,0,sizeof(pending)*2);
    return len;
}
void CviAud_Algo_DeInit(void *handle)
{
    assert(live && handle==pending);
    live=0;
}

static int busy,replay,cancels,plays;
static unsigned shown_ms,shown_peak;
static enum mic_state shown;
static int test_open(const char *path,int flags)
{
    assert(path && (flags&O_NONBLOCK));
    if(fail_open){errno=ENODEV;return -1;}
    return source=memfd_create("simulated-adc",MFD_CLOEXEC);
}
static ssize_t test_read(int fd,void *buf,size_t size)
{
    assert(fd==source && size==FRAMES*4);
    if(fail_read){errno=EPIPE;return -1;}
    if(stuck||again){errno=EAGAIN;return -1;}
    int16_t *s=buf;
    for(int i=0;i<FRAMES;i++){
        s[2*i]=reference_only?0:(i%48<24?1600:-1600);
        s[2*i+1]=i%32<16?28000:-28000;
    }
    again=1;
    return size;
}
uint64_t ui_monotonic_ms(void){return now;}
int ui_mic_level(void){return 4;}
void ui_mic_state(enum mic_state s,unsigned ms,unsigned p){shown=s;shown_ms=ms;shown_peak=p;}
int factory_audio_busy(void){return busy;}
int factory_replay_result(void){return replay;}
void factory_speaker_cancel(void){cancels++;replay=-ECANCELED;}
int factory_play_recording(int level,int fd)
{
    assert(level==4 && fd==clip && lseek(fd,0,SEEK_CUR)==0);
    assert(lseek(fd,0,SEEK_END)==periods*FRAMES);
    plays++;
    replay=0;
    return 0;
}
static void tick(int blocks)
{
    while(blocks--){now+=20;again=0;factory_mic_poll(UI_ACTION_NONE);}
}
static void start(void){factory_mic_poll(UI_ACTION_MIC_RECORD);}
static void stop(void){factory_mic_poll(UI_ACTION_MIC_STOP);}
static void play(void){factory_mic_poll(UI_ACTION_MIC_PLAY);}
int main(void)
{
    unsetenv("KY50_MIC_EXPORT");
    tick(10);play();assert(clip<0 && input<0 && !plays);
    fail_anr=1;start();assert(shown==MIC_FAILED && clip<0 && !live);
    fail_anr=2;start();tick(1);assert(shown==MIC_FAILED && clip<0 && !live);
    fail_anr=0;start();tick(15);fail_anr=2;stop();
    assert(shown==MIC_FAILED && clip<0 && !live);fail_anr=0;
    fail_open=1;start();assert(shown==MIC_FAILED && clip<0);
    fail_open=0;busy=1;start();assert(shown==MIC_BUSY && input<0);
    busy=0;start();tick(1);stop();assert(shown==MIC_SHORT && clip<0);
    reference_only=1;start();tick(50);assert(!shown_peak && !peak);
    reference_only=0;tick(50);assert(shown_peak>1000 && shown_peak<2600);
    play();assert(!plays && input>=0);
    stop();assert(shown==MIC_READY && shown_ms==2000 && input<0);
    play();assert(shown==MIC_PLAYING);stop();assert(shown==MIC_READY && cancels==1);
    play();replay=1;tick(1);assert(shown==MIC_DONE && plays==2);
    play();replay=-EIO;tick(1);assert(shown==MIC_PLAY_FAILED);
    play();factory_mic_leave();assert(cancels==2 && clip<0);
    start();tick(1499);assert(shown==MIC_RECORDING);
    tick(1);assert(shown==MIC_READY && shown_ms==30000 && input<0);
    tick(10);assert(periods==1500);
    play();factory_mic_leave();assert(clip<0 && input<0);
    start();tick(16);int old=clip;factory_mic_leave();
    assert(fcntl(old,F_GETFD)<0 && errno==EBADF);
    assert(fcntl(source,F_GETFD)<0 && errno==EBADF);
    start();tick(20);fail_read=1;tick(1);assert(shown==MIC_FAILED && clip<0 && input<0);
    fail_read=0;stuck=1;start();tick(26);assert(shown==MIC_FAILED && clip<0 && input<0);
    assert(!live);
    puts("factory mic tests passed");
}
