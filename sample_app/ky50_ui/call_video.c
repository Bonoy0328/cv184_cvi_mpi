#include "intercom.h"
#include "call_media.h"
#include "rtsp_stream.h"
#include "hand_overlay.h"
#include "cvi_buffer.h"
#include "cvi_sys.h"
#include "cvi_vb.h"
#include "cvi_venc.h"
#include <sys/mman.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { W=HAND_INPUT_WIDTH,H=HAND_INPUT_HEIGHT,CHANNEL=3,LIMIT=512*1024 };
/* No VI/VB references cross the capture-thread boundary. Only keep the
 * newest RGB frame and never wait for a network write in capture_rgb. */
static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;
static atomic_int requested;
static uint8_t *latest;
static uint64_t stamp;

int call_wants_rgb(void) { return atomic_load(&requested); }
void call_rgb(const uint8_t *nv12,uint64_t ms)
{
    if(!call_wants_rgb()||pthread_mutex_trylock(&guard))return;
    if(latest&&ms>stamp) {
        memcpy(latest,nv12,W*H*3/2);
        stamp=ms;
    }
    pthread_mutex_unlock(&guard);
}

static int encode(struct call_media *m,VIDEO_FRAME_INFO_S *frame,uint8_t *au)
{
    VENC_PACK_S packs[64];
    VENC_STREAM_S stream={.pstPack=packs,.u32PackCount=64};
    if(CVI_VENC_SendFrame(CHANNEL,frame,100)||CVI_VENC_GetStream(CHANNEL,&stream,500))return -1;
    size_t n=0;
    int valid=stream.u32PackCount<=64;
    for(unsigned i=0;valid&&i<stream.u32PackCount;i++) {
        VENC_PACK_S *p=packs+i;
        if(!p->pu8Addr||p->u32Offset>p->u32Len||p->u32Len-p->u32Offset>LIMIT-n) {
            valid=0;
            break;
        }
        memcpy(au+n,p->pu8Addr+p->u32Offset,p->u32Len-p->u32Offset);
        n+=p->u32Len-p->u32Offset;
    }
    if(CVI_VENC_ReleaseStream(CHANNEL,&stream)||!valid||!n)return -1;
    return rtp_h264(&m->video,au,n);
}

void *call_video(void *arg)
{
    struct call_media *m=arg;
    uint32_t start=m->video.ts;
    int made=0,started=0;
    unsigned count=0,idle=0;
    uint64_t last=0;
    VB_BLK block=VB_INVALID_HANDLE;
    VIDEO_FRAME_INFO_S frame={0};
    VIDEO_FRAME_S *f=&frame.stVFrame;
    VB_CAL_CONFIG_S cfg;
    COMMON_GetPicBufferConfig(W,H,PIXEL_FORMAT_NV12,DATA_BITWIDTH_8,
                              COMPRESS_MODE_NONE,DEFAULT_ALIGN,&cfg);
    VB_POOL_CONFIG_S attr={.u32BlkCnt=1,.u32BlkSize=cfg.u32VBSize,.enRemapMode=VB_REMAP_MODE_CACHED};
    VB_POOL pool=CVI_VB_CreatePool(&attr);
    uint8_t *map=NULL,*au=malloc(LIMIT),*data=malloc(W*H*3/2);
    if(!au||!data||pool==VB_INVALID_POOLID)goto done;
    block=CVI_VB_GetBlock(pool,cfg.u32VBSize);
    if(block==VB_INVALID_HANDLE)goto done;
    frame.u32PoolId=CVI_VB_Handle2PoolId(block);
    f->u32Width=W; f->u32Height=H; f->enPixelFormat=PIXEL_FORMAT_NV12;
    f->u32Stride[0]=cfg.u32MainStride; f->u32Stride[1]=cfg.u32CStride;
    f->u32Length[0]=cfg.u32MainYSize; f->u32Length[1]=cfg.u32MainCSize;
    f->u64PhyAddr[0]=CVI_VB_Handle2PhysAddr(block);
    unsigned offset=ALIGN(cfg.u32MainYSize,cfg.u16AddrAlign);
    f->u64PhyAddr[1]=f->u64PhyAddr[0]+offset;
    map=CVI_SYS_MmapCache(f->u64PhyAddr[0],cfg.u32VBSize);
    if(!map||map==MAP_FAILED)goto done;
    memset(map,128,cfg.u32VBSize);
    if(media_avc_start(CHANNEL,W,H,1100,&made,&started))goto done;
    pthread_mutex_lock(&guard);
    stamp=0;
    latest=data;
    atomic_store(&requested,1);
    pthread_mutex_unlock(&guard);
    while(!atomic_load(&m->stop)) {
        pthread_mutex_lock(&guard);
        if(stamp<last+65) {
            pthread_mutex_unlock(&guard);
            if(++idle>800)break;
            usleep(5000);
            continue;
        }
        idle=0;
        last=stamp;
        for(int y=0;y<H;y++)memcpy(map+y*f->u32Stride[0],data+y*W,W);
        for(int y=0;y<H/2;y++)memcpy(map+offset+y*f->u32Stride[1],data+(H+y)*W,W);
        pthread_mutex_unlock(&guard);
        f->u64PTS=last*1000;
        f->u32TimeRef=count;
        m->video.ts=start+(uint32_t)(last*90);
        if(CVI_SYS_IonFlushCache(f->u64PhyAddr[0],map,cfg.u32VBSize)||encode(m,&frame,au))break;
        count++;
    }
done:
    if(!atomic_load(&m->stop))atomic_store(&m->failed,1);
    pthread_mutex_lock(&guard);
    atomic_store(&requested,0);
    latest=NULL;
    pthread_mutex_unlock(&guard);
    if(started)CVI_VENC_StopRecvFrame(CHANNEL);
    if(made)CVI_VENC_DestroyChn(CHANNEL);
    if(map&&map!=MAP_FAILED)CVI_SYS_Munmap(map,cfg.u32VBSize);
    if(block!=VB_INVALID_HANDLE)CVI_VB_ReleaseBlock(block);
    if(pool!=VB_INVALID_POOLID)CVI_VB_DestroyPool(pool);
    free(au);free(data);
    printf("SIP video frames=%u packets=%u bytes=%u\n",count,m->video.packets,m->video.bytes);
    return NULL;
}
