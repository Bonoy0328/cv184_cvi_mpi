#include "call_media.h"
#include "../ky50_audio/ky50_stream.h"
#include "../ky50_audio/voice_rate.h"
#include <cvi_comm_aio.h>
#include <cviaudio_algo_interface.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* 20 ms per hardware DMA period and per outbound speech packet. The
 * ADC clock also paces playout. Keep a 40 ms network reorder window. */
enum { PERIOD=960,SPEECH=160,WINDOW=2048 };
struct playout {
    uint32_t cursor;
    int ready,previous;
    int16_t samples[WINDOW];
    unsigned packets,missing;
    uint8_t present[WINDOW];
};

static int receive(struct playout *j,struct rtp_session *session)
{
    int got=0;
    for(int k=0;k<16;k++) {
        uint8_t packet[1536];
        ssize_t n=recv(session->fd,packet,sizeof(packet),MSG_DONTWAIT|MSG_TRUNC);
        if(n<0)break;
        if(n>(ssize_t)sizeof(packet))continue;
        const uint8_t *p;
        uint32_t ts;
        int count=rtp_voice(packet,n,session->pt,&ts,&p);
        if(count<0)continue;
        int32_t delta=(int32_t)(ts-j->cursor);
        if(!j->ready||delta>WINDOW-count||delta< -WINDOW) {
            memset(j->present,0,sizeof(j->present));
            j->cursor=ts-2*SPEECH;
            j->ready=1;
        }
        for(int i=0;i<count;i++) {
            if((uint32_t)(ts+i-j->cursor)>=WINDOW)continue;
            unsigned index=(ts+i)%WINDOW;
            j->samples[index]=g711_decode(p[i],session->pt);
            j->present[index]=1;
        }
        j->packets++;got=1;
    }
    return got;
}

static int render(struct playout *j,int fd,int level)
{
    int16_t stereo[2*PERIOD];
    for(int i=0;i<SPEECH;i++) {
        unsigned index=j->cursor++%WINDOW;
        int sample=j->present[index]?j->samples[index]*level/8:0;
        if(j->ready&&!j->present[index])j->missing++;
        j->present[index]=0;
        for(int k=1;k<=6;k++) {
            int x=j->previous+(sample-j->previous)*k/6;
            stereo[i*12+2*k-2]=stereo[i*12+2*k-1]=x;
        }
        j->previous=sample;
    }
    size_t off=0;
    while(off<sizeof(stereo)) {
        ssize_t n=write(fd,(char *)stereo+off,sizeof(stereo)-off);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return -1;
        off+=n;
    }
    return 0;
}

struct decimator {
    int dc,peak;
    short data[VOICE_HISTORY+3*VOICE_HOP];
    short filtered[32+VOICE_HOP];
};

static void downsample(struct decimator *d,const short *src,short *dst,unsigned period)
{
    short *p=d->data+VOICE_HISTORY;
    for(int i=0;i<3*VOICE_HOP;i++) {
        int x=src[i*2];
        d->dc+=x-d->dc/128;
        if(period>5&&abs(x)>d->peak)d->peak=abs(x);
        x-=d->dc/128;
        p[i]=period<5?0:x>32767?32767:x< -32768?-32768:x;
    }
    for(int i=0;i<VOICE_HOP;i++) {
        int sum=0;
        for(int k=0;k<=VOICE_HISTORY;k++)sum+=voice_taps[k]*p[3*i-k];
        dst[i]=voice_q15(sum);
    }
    memcpy(d->data,d->data+3*VOICE_HOP,VOICE_HISTORY*sizeof(short));
}

/* 16 -> 8 kHz low-pass. Preserve history across packet boundaries. */
static short decimate2(short *p)
{
    /* 33-tap Hamming window, cutoff 3528 Hz, Q15. */
    static const short taps[]={-9,58,44,-94,-148,122,364,-51,-700,-253,1115,995,-1522,-2720,1821,10147,
                               14430,10147,1821,-2720,-1522,995,1115,-253,-700,-51,364,122,-148,-94,44,58,-9};
    int sum=0;
    for(unsigned i=0;i<sizeof(taps)/sizeof(*taps);i++)sum+=p[-(int)i]*taps[i];
    return voice_q15(sum);
}

/* Keep the microphone and hardware reference sample-aligned. At 8 kHz
 * the SDK consumes one 160-sample block per RTP packet, not two. */
static void speech_block(struct decimator *d,const short *stereo,short *dst,unsigned period)
{
    for(int b=0;b<2;b++) {
        short *p=d->filtered+32;
        downsample(d,stereo+b*PERIOD,p,period);
        for(int i=0;i<SPEECH/2;i++)dst[b*SPEECH/2+i]=decimate2(p+2*i);
        memcpy(d->filtered,d->filtered+VOICE_HOP,32*sizeof(short));
    }
}

void *call_sound(void *arg)
{
    struct call_media *m=arg;
    struct playout j={0};
    struct decimator mic={0},ref={0};
    int ai=-1,ao=-1;
    unsigned periods=0,quiet=0;
    const char *stage="ssp_init";
    AI_TALKVQE_CONFIG_S config={
        .s32WorkSampleRate=8000,
        .u32OpenMask=AI_TALKVQE_MASK_AEC|AI_TALKVQE_MASK_ANR,
        .stAecCfg={.para_aec_filter_len=13,.para_aes_std_thrd=37,.para_aes_supp_coeff=60},
        .stAecDelayCfg={.para_aec_init_filter_len=2,.para_dg_target=1,.para_delay_sample=1},
        .stAnrCfg={.para_nr_snr_coeff=11},
        .customize="none"
    };
    /* Linux nice is per thread. Prefer the 20 ms DMA deadline over the
     * preview/encoder, without elevating the entire UI to real time. */
    if(setpriority(PRIO_PROCESS,0,-12))perror("SIP audio priority");
    void *ssp=CviAud_Algo_Init(config.u32OpenMask,&config);
    if(!ssp)goto done;
    stage="ai_open";
    ai=open("/dev/ky50-ai",O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if(ai<0||ioctl(ai,KY50_CALL_INPUT))goto done;
    stage="ao_open";
    ao=open("/dev/ky50-ao",O_WRONLY|O_CLOEXEC);
    if(ao<0||ioctl(ao,KY50_CALL_OUTPUT))goto done;
    while(!atomic_load(&m->stop)) {
        short input[PERIOD*2];
        stage="ai_read";
        ssize_t n=read(ai,input,sizeof(input));
        if(n<0&&(errno==EAGAIN||errno==EINTR)){usleep(2000);continue;}
        if(n!=sizeof(input))goto done;
        if(receive(&j,&m->audio))quiet=0;
        if(++quiet>600) {atomic_store(&m->failed,2);break;}
        /* Wait for the amp warmup, then queue audio ~80 ms ahead of DMA. */
        stage="ao_write";
        if(periods>=8&&render(&j,ao,atomic_load(&m->level)))goto done;
        stage="ssp_process";
        uint8_t packet[SPEECH];
        short raw[SPEECH],echo[SPEECH],out[SPEECH];
        speech_block(&mic,input,raw,periods);
        speech_block(&ref,input+1,echo,periods);
        if(CviAud_Algo_Process(ssp,raw,echo,out,SPEECH)!=SPEECH)goto done;
        int mute=atomic_load(&m->mute);
        for(int i=0;i<SPEECH;i++)packet[i]=g711_encode(mute?0:out[i],m->audio.pt);
        stage="rtp_send";
        if(atomic_load(&m->stop)||rtp_send(&m->audio,!periods,packet,SPEECH))break;
        m->audio.ts+=SPEECH;
        periods++;
    }
done:
    if(!atomic_load(&m->stop)&&!atomic_load(&m->failed)){
        fprintf(stderr,"SIP sound failure stage=%s errno=%d\n",stage,errno);
        atomic_store(&m->failed,1);
    }
    if(ao>=0)close(ao);
    if(ai>=0)close(ai);
    if(ssp)CviAud_Algo_DeInit(ssp);
    printf("SIP sound tx=%u rx=%u missing_samples=%u mic_peak=%d ref_peak=%d\n",
           periods,j.packets,j.missing,mic.peak,ref.peak);
    return NULL;
}
