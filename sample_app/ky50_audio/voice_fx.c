/* CV184X Linux musl ARM32 libcvi_ssp2.a. Its block APIs have no public
 * Linux prototypes. The RT-Thread headers use different create signatures.
 * Recheck against cvi_hpf.o and cvi_drc.o when updating the SDK. */
#include "voice_fx.h"
#include <cvi_comm_aio.h>
#include <math.h>
#include <stddef.h>

CVI_S32 cviaud_dbg;
extern void *cvitek_hpfilter_create(int rate,int channels,CVI_HPF_CONFIG_S *params);
extern int cvitek_hpfilter_process(void *ctx,float *data,int frames);
extern void cvitek_hpfilter_destroy(void *ctx);
extern void *cvitek_drc_create(int channels,int rate,void *params,int type);
extern int cvitek_drc_process(void *ctx,float *data,int frames);
extern void cvitek_drc_destroy(void *ctx);

/* ARM32 Linux backend, same ABI as ky50_dnvqe.c. The setter in
 * cvi_dn_interface.o takes an enable word BEFORE the public EQ fields. */
struct dn_eq_params { int enable; CVI_EQ_CONFIG_S band; };
extern void *CviAud_DnAlgo_Init(int mask, void *config);
extern int CviAud_DnAlgo_Process(void *handle, short *in, short *out, int samples);
extern void CviAud_DnAlgo_DeInit(void *handle);
extern int cvi_audio_pp_set_eq_params(void *handle,struct dn_eq_params *params);
enum { INPUT_RATE=24000, CVI_COMPRESSOR=0,
       DN_MASK=DNVQE_HPFILTER|DNVQE_EQ|DNVQE_DRC_EXPANDER_COMPRESS|DNVQE_DRC_LIMITER };
_Static_assert(sizeof(AO_VQE_CONFIG_S)==136 && offsetof(AO_VQE_CONFIG_S,stHpfParam)==48 &&
               offsetof(AO_VQE_CONFIG_S,stDrcExpander)==112 && sizeof(struct dn_eq_params)==20 &&
               DN_BLOCK==160 && DN_MASK==15,"CV184X Linux DnVQE ABI");
_Static_assert(sizeof(void *)==4 && E_FILTER_PEF==4 &&
               sizeof(CVI_HPF_CONFIG_S)==16 && offsetof(CVI_HPF_CONFIG_S,gainDb)==12 &&
               sizeof(CVI_DRC_COMPRESSOR_PARAM)==16 &&
               offsetof(CVI_DRC_COMPRESSOR_PARAM,thresholdDb)==12,"CV184X audio ABI");

void voice_fx_close(struct voice_fx *ctx)
{
    if(ctx->dn) {
        CviAud_DnAlgo_DeInit(ctx->dn);
        fprintf(stderr,"DnVQE mask=0x%02x blocks=%u changed=%u\n",DN_MASK,ctx->blocks,ctx->changed);
    }
    if(ctx->compressor)cvitek_drc_destroy(ctx->compressor);
    for(int i=0;i<PLAY_BANDS;i++)
        if(ctx->peak[i])cvitek_hpfilter_destroy(ctx->peak[i]);
    memset(ctx,0,sizeof(*ctx));
}

static int dn_init(struct voice_fx *ctx,int strong)
{
    AO_VQE_CONFIG_S cfg={
        .u32OpenMask=DN_MASK,.s32WorkSampleRate=INPUT_RATE,.s32channels=1,
        .stHpfParam={.type=E_FILTER_HPF,.f0=70,.Q=0.707f},
        .stEqParam={.bandIdx=5,.freq=8000,.QValue=0.707f,.gainDb=0},
        .stDrcExpander={.attackTimeMs=5,.releaseTimeMs=180,.holdTimeMs=80,
                        .thresholdDb=-52,.minDb=-72,.ratio=2},
        .stDrcCompressor={.attackTimeMs=5,.releaseTimeMs=150,.ratio=2,
                          .thresholdDb=strong?-12:-6},
        /* This Linux build uses a linear multiplier. Zero mutes the output. */
        .stDrcLimiter={.attackTimeMs=5,.releaseTimeMs=100,.thresholdDb=-2,.postGain=1}
    };
    ctx->dn=CviAud_DnAlgo_Init(DN_MASK,&cfg);
    if(!ctx->dn)return -1;
    /* Override every SDK preset, including the two shelves. Gentle speech
     * voicing here, the user's five independent PEQs remain fine controls. */
    static const CVI_EQ_CONFIG_S bands[]={
        {0,150,0.707f,0},{1,500,1,-1},{2,1000,1,0},
        {3,2200,1,1},{4,4800,1,-1},{5,8000,0.707f,0}
    };
    for(unsigned i=0;i<sizeof(bands)/sizeof(*bands);i++) {
        struct dn_eq_params p={1,bands[i]};
        if(cvi_audio_pp_set_eq_params(ctx->dn,&p))return -1;
    }
    return 0;
}

int voice_fx_init(struct voice_fx *ctx,const struct playback_fx *fx,int dnvqe)
{
    memset(ctx,0,sizeof(*ctx));
    if(!playback_fx_valid(fx))return -1;
    if(dnvqe && dn_init(ctx,fx->compress))goto fail;
    /* The five user-adjustable bands always use peaking filters. */
    for(int i=0;fx->eq && i<PLAY_BANDS;i++) {
        const struct playback_band *b=&fx->band[i];
        if(!b->db)continue;
        CVI_HPF_CONFIG_S p={.type=E_FILTER_PEF,.f0=b->hz,.Q=b->q10*0.1f,.gainDb=b->db};
        ctx->peak[i]=cvitek_hpfilter_create(INPUT_RATE,1,&p);
        if(!ctx->peak[i])goto fail;
    }
    if(fx->compress && !dnvqe) {
        CVI_DRC_COMPRESSOR_PARAM p={.attackTimeMs=5,.releaseTimeMs=150,.ratio=2,.thresholdDb=-12};
        ctx->compressor=cvitek_drc_create(1,INPUT_RATE,&p,CVI_COMPRESSOR);
        if(!ctx->compressor)goto fail;
    }
    return 0;
fail:
    voice_fx_close(ctx);
    return -1;
}

int voice_fx_process(struct voice_fx *ctx,const int16_t *in,int32_t *out,unsigned frames)
{
    float samples[DN_BLOCK];
    for(unsigned off=0;off<frames;off+=DN_BLOCK) {
        unsigned n=frames-off<DN_BLOCK?frames-off:DN_BLOCK;
        int16_t block[DN_BLOCK],processed[DN_BLOCK];
        const int16_t *src=in+off;
        if(ctx->dn) {
            memcpy(block,src,n*sizeof(*block));
            memset(block+n,0,(DN_BLOCK-n)*sizeof(*block));
            if(CviAud_DnAlgo_Process(ctx->dn,block,processed,DN_BLOCK)!=DN_BLOCK)return -1;
            ctx->blocks++;
            for(unsigned j=0;j<n;j++)ctx->changed+=processed[j]!=src[j];
            src=processed;
        }
        for(unsigned j=0;j<n;j++)samples[j]=src[j]*(1.0f/32768);
        for(int i=0;i<PLAY_BANDS;i++)
            if(ctx->peak[i] && cvitek_hpfilter_process(ctx->peak[i],samples,n))return -1;
        if(ctx->compressor && cvitek_drc_process(ctx->compressor,samples,n))return -1;
        for(unsigned j=0;j<n;j++) {
            /* Do not clip boosted peaks to S16 here. The lookahead limiter
             * downstream applies the user's ceiling after interpolation. */
            float v=samples[j]*32768;
            if(!isfinite(v) || fabsf(v)>128*32768)return -1;
            out[off+j]=(int32_t)(v+(v>=0?0.5f:-0.5f));
        }
    }
    return 0;
}
