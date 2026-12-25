#define _GNU_SOURCE
#include "mic_anr.h"
#include "../ky50_audio/voice_rate.h"
#include <cvi_comm_aio.h>
#include <cviaudio_algo_interface.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* libcvi_ssp normally gets its debug flag from the TinyALSA frontend.
 * This board owns ADC/I2S directly, so keep that frontend out of the link. */
CVI_S32 cviaud_dbg;
_Static_assert(sizeof(AI_TALKVQE_CONFIG_S)==100 &&
               offsetof(AI_TALKVQE_CONFIG_S,stAnrCfg)==18,"CV184X SSP ABI");

enum { RATE=16000, HOP=VOICE_HOP, COEFF=11, MAX_SAMPLES=MIC_PERIOD_LIMIT*2*HOP };
_Static_assert(MIC_PERIOD_FRAMES==6*HOP,"two 10 ms SSP blocks per DMA period");

struct wav_pair { int16_t before[MAX_SAMPLES], after[MAX_SAMPLES]; };
struct mic_anr {
    void *handle;
    int replay;
    unsigned received, emitted;
    int16_t decim[VOICE_HISTORY+3*HOP], interp[VOICE_HISTORY_SIZE];
    struct wav_pair *wav;
};
static int exported;

static int write_full(int fd,const void *data,size_t size)
{
    const unsigned char *p=data;
    while(size) {
        ssize_t n=write(fd,p,size);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)return n<0?-errno:-EIO;
        p+=n;
        size-=(size_t)n;
    }
    return 0;
}

static void le32(unsigned char *dst,uint32_t n)
{
    for(int i=0;i<4;i++)dst[i]=(unsigned char)(n>>(8*i));
}

/* The CV184X ADC and playback API both use little endian signed PCM. */
static int save_wav(const char *path,const int16_t *pcm,unsigned samples)
{
    unsigned char header[44]="RIFF....WAVEfmt ";
    le32(header+4,36+samples*2);
    le32(header+16,16);
    header[20]=1; header[22]=1;
    le32(header+24,RATE);
    le32(header+28,RATE*2);
    header[32]=2; header[34]=16;
    memcpy(header+36,"data",4);
    le32(header+40,samples*2);
    int fd=open(path,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    if(fd<0)return -errno;
    int rc=write_full(fd,header,sizeof(header));
    if(!rc)rc=write_full(fd,pcm,samples*2);
    if(close(fd) && !rc)rc=-errno;
    return rc;
}

static void export_pair(struct mic_anr *s)
{
    char dir[]="/tmp/ky50-mic-XXXXXX",before[64],after[64];
    if(!mkdtemp(dir)){perror("FACTORY_MIC export directory");return;}
    snprintf(before,sizeof(before),"%s/before.wav",dir);
    snprintf(after,sizeof(after),"%s/anr.wav",dir);
    int rc=save_wav(before,s->wav->before,s->received);
    if(!rc)rc=save_wav(after,s->wav->after,s->emitted);
    if(rc) {
        unlink(before); unlink(after); rmdir(dir);
        fprintf(stderr,"FACTORY_MIC export failed errno=%d\n",-rc);
        return;
    }
    exported=1;
    printf("FACTORY_MIC exported=%s rate=%d samples=%u\n",dir,RATE,s->emitted);
    fflush(stdout);
}

struct mic_anr *mic_anr_open(int replay_fd)
{
    struct mic_anr *s=calloc(1,sizeof(*s));
    if(!s)return NULL;
    s->replay=replay_fd;
    AI_TALKVQE_CONFIG_S config={
        .s32WorkSampleRate=RATE, .u32OpenMask=AI_TALKVQE_MASK_ANR,
        .stAnrCfg={.para_nr_snr_coeff=COEFF,.para_nr_init_sile_time=0},
        .customize="none"
    };
    s->handle=CviAud_Algo_Init(config.u32OpenMask,&config);
    if(!s->handle){free(s);errno=EIO;return NULL;}
    /* Explicit one-shot lab export. No files in a normal boot, no NFS I/O
     * during capture, and no export for aborted or too short recordings. */
    const char *mode=getenv("KY50_MIC_EXPORT");
    if(!exported && mode && !strcmp(mode,"once")) {
        s->wav=malloc(sizeof(*s->wav));
        if(!s->wav)perror("FACTORY_MIC export buffers");
    }
    printf("FACTORY_MIC ANR rate=%d hop=%d coeff=%d export=%d\n",RATE,HOP,COEFF,s->wav!=NULL);
    return s;
}

void mic_anr_close(struct mic_anr *s)
{
    if(!s)return;
    CviAud_Algo_DeInit(s->handle);
    free(s->wav);
    free(s);
}

/* The SDK example reserves two channels of scratch space even in mono mode.
 * Exactly 160 samples per call are valid. Save input before SSP can modify it. */
static int process(struct mic_anr *s,short in[2*HOP])
{
    short out[2*HOP]={0};
    if(CviAud_Algo_Process(s->handle,in,NULL,out,HOP)!=HOP)return -EIO;
    if(!s->received)return 0; /* measured one-hop algorithm delay */
    if(s->wav)memcpy(s->wav->after+s->emitted,out,HOP*sizeof(short));
    s->emitted+=HOP;

    /* Reuse the unchanged 24 kHz mono player and its volume control. */
    int16_t replay[HOP*3/2];
    voice_16_to_24(s->interp,out,replay);
    return write_full(s->replay,replay,sizeof(replay));
}

int mic_anr_push(struct mic_anr *s,const int16_t *mono48,unsigned *peak)
{
    if(s->received>MAX_SAMPLES-2*HOP)return -EOVERFLOW;
    for(int block=0;block<2;block++) {
        short in[2*HOP]={0};
        int16_t *p=s->decim+VOICE_HISTORY;
        memcpy(p,mono48+block*3*HOP,3*HOP*sizeof(short));
        for(int i=0;i<HOP;i++) {
            int sum=0;
            for(int j=0;j<=VOICE_HISTORY;j++)sum+=voice_taps[j]*p[3*i-j];
            in[i]=voice_q15(sum);
            unsigned magnitude=(unsigned)abs(in[i]);
            if(magnitude>*peak)*peak=magnitude;
        }
        memcpy(s->decim,s->decim+3*HOP,VOICE_HISTORY*sizeof(short));
        if(s->wav)memcpy(s->wav->before+s->received,in,HOP*sizeof(short));
        int rc=process(s,in);
        if(rc)return rc;
        s->received+=HOP;
    }
    return 0;
}

int mic_anr_finish(struct mic_anr *s)
{
    short zeros[2*HOP]={0};
    int rc=process(s,zeros); /* flush the last real hop */
    if(rc)return rc;
    if(s->emitted!=s->received)return -EIO;
    if(s->wav)export_pair(s);
    return 0;
}
