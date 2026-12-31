/* Board-only synthetic input; never captures or saves camera images.
 * Stop the media application first. Uses its exact preview scaling path. */
#include "media.h"
#include "fingerprint_image.h"
#include "ui.h"
#include "pixels.h"
#include "cvi_sys.h"
#include "cvi_vb.h"
#include "cvi_vpss.h"
#include "cvi_gdc.h"
#include "cvi_buffer.h"
#include <sys/file.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define CHECK(call) do{int error=(call);if(error){fprintf(stderr,"%s: %#x\n",#call,error);goto done;}}while(0)
static double ms(clockid_t id){struct timespec t;clock_gettime(id,&t);return t.tv_sec*1000.0+t.tv_nsec/1e6;}
static int rotation_check(const VIDEO_FRAME_INFO_S *input)
{
    int rc=1,attached=0;VB_POOL pool=VB_INVALID_POOLID;
    MMF_CHN_S channel={.enModId=CVI_ID_VPSS,.s32DevId=0,.s32ChnId=0};
    VB_POOL_CONFIG_S config={.u32BlkCnt=3,.enRemapMode=VB_REMAP_MODE_CACHED};
    config.u32BlkSize=COMMON_GetPicBufferSize(512,896,PIXEL_FORMAT_NV21,DATA_BITWIDTH_8,COMPRESS_MODE_NONE,DEFAULT_ALIGN);
    pool=CVI_VB_CreatePool(&config);if(pool==VB_INVALID_POOLID)goto done;
    CHECK(CVI_GDC_AttachVbPool(&channel,pool));attached=1;
    CHECK(CVI_VPSS_SetChnRotation(0,0,ROTATION_90));
    double wall=ms(CLOCK_MONOTONIC),cpu=ms(CLOCK_PROCESS_CPUTIME_ID);
    for(int i=0;i<300;i++) {
        VIDEO_FRAME_INFO_S output={0};CHECK(CVI_VPSS_SendFrame(0,input,300));
        CHECK(CVI_VPSS_GetChnFrame(0,0,&output,500));
        VIDEO_FRAME_S *v=&output.stVFrame;
        int width=v->u32Width-v->s16OffsetLeft-v->s16OffsetRight;
        int height=v->u32Height-v->s16OffsetTop-v->s16OffsetBottom;
        if(i==0)printf("GDC_OUTPUT width=%u height=%u stride=%u offsets=%d,%d,%d,%d effective=%dx%d\n",
            v->u32Width,v->u32Height,v->u32Stride[0],v->s16OffsetLeft,v->s16OffsetRight,v->s16OffsetTop,v->s16OffsetBottom,width,height);
        int ok=width==486&&height==864;
        if(ok) {
            uint8_t *y=CVI_SYS_MmapCache(v->u64PhyAddr[0],v->u32Length[0]);
            if(!y||y==MAP_FAILED)ok=0;
            else {
                if(CVI_SYS_IonInvalidateCache(v->u64PhyAddr[0],y,v->u32Length[0]))ok=0;
                const uint8_t expected[]={41,82,235,145};int n=0;
                for(int yy=100;yy<=700;yy+=600)for(int x=100;x<=380;x+=280) {
                    int value=y[(yy+v->s16OffsetTop)*v->u32Stride[0]+x+v->s16OffsetLeft];
                    if(abs(value-expected[n++])>1)ok=0;
                }
                CVI_SYS_Munmap(y,v->u32Length[0]);
            }
        }
        CHECK(CVI_VPSS_ReleaseChnFrame(0,0,&output));
        if(!ok){fprintf(stderr,"GDC_BAD frame=%d effective=%dx%d\n",i,width,height);goto done;}
    }
    printf("PASS GDC CW90 300 frames wall_ms=%.3f cpu_ms=%.3f dedicated_pool=%u\n",(ms(CLOCK_MONOTONIC)-wall)/300,(ms(CLOCK_PROCESS_CPUTIME_ID)-cpu)/300,pool);rc=0;
done:
    CVI_VPSS_SetChnRotation(0,0,ROTATION_0);
    if(attached)CVI_GDC_DetachVbPool(&channel);
    if(pool!=VB_INVALID_POOLID)CVI_VB_DestroyPool(pool);
    return rc;
}
/* The native DVP test pattern has a bright border and four different
 * quadrants. CCW90 maps its top-right quadrant to the LCD top-left. */
static int check_dvp_preview(const uint8_t *rgb,const HandViewport *view)
{
    const unsigned top=(UI_HEIGHT-FINGER_HEIGHT)/2;
    if(view->scaled_width!=FINGER_WIDTH||view->scaled_height!=FINGER_HEIGHT||
       view->crop_x!=0||view->crop_y!=-(int)top)return -1;
    for(unsigned y=0;y<UI_HEIGHT;y++) {
        if(y>=top&&y<top+FINGER_HEIGHT)continue;
        for(unsigned x=0;x<UI_WIDTH*3;x++)if(rgb[y*UI_WIDTH*3+x]) {
            fprintf(stderr,"DVP stale margin y=%u byte=%u\n",y,x);return -1;
        }
    }
    const unsigned samples[][3]={
        {0,100,232},{479,100,232},{100,0,232},{100,639,232},
        {16,16,86},{463,16,203},{16,623,28},{463,623,144}
    };
    for(unsigned i=0;i<sizeof(samples)/sizeof(samples[0]);i++) {
        unsigned x=samples[i][0],y=top+samples[i][1];
        for(unsigned c=0;c<3;c++) {
            int val=rgb[(y*UI_WIDTH+x)*3+c];
            if(abs(val-(int)samples[i][2])>3) {
                fprintf(stderr,"DVP x=%u y=%u channel=%u got=%d expected=%u\n",x,y,c,val,samples[i][2]);
                return -1;
            }
        }
    }
    return 0;
}
static int switch_check(const VIDEO_FRAME_INFO_S *mipi,uint8_t *rgb)
{
    int rc=1;
    VB_BLK block=CVI_VB_GetBlock(VB_INVALID_POOLID,640*480*2);
    if(block==VB_INVALID_HANDLE)return 1;
    VIDEO_FRAME_INFO_S dvp={.u32PoolId=CVI_VB_Handle2PoolId(block)};
    VIDEO_FRAME_S *v=&dvp.stVFrame;
    v->u32Width=640;v->u32Height=480;v->enPixelFormat=PIXEL_FORMAT_YUYV;
    v->u32Stride[0]=1280;v->u32Length[0]=640*480*2;v->u64PhyAddr[0]=CVI_VB_Handle2PhysAddr(block);
    uint8_t *src=CVI_SYS_MmapCache(v->u64PhyAddr[0],v->u32Length[0]);
    uint8_t *alg=malloc(540*960*3/2);
    if(!src||src==MAP_FAILED||!alg)goto done;
    for(int y=0;y<480;y++)for(int x=0;x<640;x++) {
        int pos=y*1280+x*2;
        int border=x<8||x>=632||y<8||y>=472;
        src[pos]=border?215:40+50*((y>=240)*2+(x>=320));src[pos+1]=128;
    }
    CHECK(CVI_SYS_IonFlushCache(v->u64PhyAddr[0],src,v->u32Length[0]));
    CHECK(media_scale_start_mode(CAMERA_RGB,1));
    for(int step=0;step<21;step++) {
        int finger=step&1;
        if(step)CHECK(media_scale_select_preview(finger?CAMERA_DVP:CAMERA_RGB));
        for(int n=0;n<4;n++) {
            HandViewport view={0};
            CHECK(media_scale_frame(finger?&dvp:mipi,rgb,&view,0));
            if(finger&&check_dvp_preview(rgb,&view))goto done;
            if(!finger&&rgb[(100*UI_WIDTH+100)*3+2]<250)goto done;
            CHECK(media_ir_half_frame(mipi,alg));
            if(alg[100*540+100]!=41)goto done;
            CHECK(media_rgb_half_frame(mipi,alg));
            if(alg[100*540+100]!=41||alg[540*960+50*540+100]!=240)goto done;
            CHECK(media_fingerprint_frame(&dvp,alg));
            if(abs(alg[100*480+100]-90)>1||abs(alg[500*480+380]-140)>1)goto done;
        }
    }
    puts("PASS 20 switches, full 480x640 DVP CCW90 with 107-row margins, 84 RGB/IR CW90 + fingerprint CCW90 sets");
    rc=0;
done:
    media_scale_stop();
    if(src&&src!=MAP_FAILED)CVI_SYS_Munmap(src,v->u32Length[0]);
    CVI_VB_ReleaseBlock(block);free(alg);return rc;
}
int main(int argc,char **argv)
{
    int rc=1,system=0,vb=0,scaled=0;
    int lock=open("/tmp/ky50-sensor.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB)){perror("stop media application first");return 1;}
    VB_BLK block=VB_INVALID_HANDLE;uint8_t *input=NULL,*rgb=malloc(UI_WIDTH*UI_HEIGHT*3);
    VB_CAL_CONFIG_S calc;COMMON_GetPicBufferConfig(1920,1080,PIXEL_FORMAT_NV21,DATA_BITWIDTH_8,COMPRESS_MODE_NONE,DEFAULT_ALIGN,&calc);
    CHECK(CVI_SYS_Init());system=1;
    VI_VPSS_MODE_S mode={0};for(int i=0;i<VI_MAX_PIPE_NUM;i++)mode.aenMode[i]=VI_OFFLINE_VPSS_OFFLINE;
    CHECK(CVI_SYS_SetVIVPSSMode(&mode));
    VB_CONFIG_S config={.u32MaxPoolCnt=1};
    config.astCommPool[0]=(VB_POOL_CONFIG_S){.u32BlkSize=calc.u32VBSize,.u32BlkCnt=2,.enRemapMode=VB_REMAP_MODE_CACHED};
    CHECK(CVI_VB_SetConfig(&config));CHECK(CVI_VB_Init());vb=1;
    block=CVI_VB_GetBlock(VB_INVALID_POOLID,calc.u32VBSize);if(block==VB_INVALID_HANDLE||!rgb)goto done;
    VIDEO_FRAME_INFO_S frame={.u32PoolId=CVI_VB_Handle2PoolId(block)};
    VIDEO_FRAME_S *v=&frame.stVFrame;
    v->u32Width=1920;v->u32Height=1080;v->enPixelFormat=PIXEL_FORMAT_NV21;
    v->u32Stride[0]=calc.u32MainStride;v->u32Stride[1]=calc.u32CStride;
    v->u32Length[0]=calc.u32MainYSize;v->u32Length[1]=calc.u32MainCSize;
    v->u64PhyAddr[0]=CVI_VB_Handle2PhysAddr(block);
    v->u64PhyAddr[1]=v->u64PhyAddr[0]+ALIGN(calc.u32MainYSize,calc.u16AddrAlign);
    input=CVI_SYS_MmapCache(v->u64PhyAddr[0],calc.u32VBSize);if(!input||input==MAP_FAILED){input=NULL;goto done;}
    /* Four distinct quadrants check rotation, crop and RGB channel order. */
    const uint8_t yuv[4][3]={{82,240,90},{145,34,54},{41,110,240},{235,128,128}};
    for(unsigned y=0;y<1080;y++)for(unsigned x=0;x<1920;x++)input[y*v->u32Stride[0]+x]=yuv[(y>=540)*2+(x>=960)][0];
    uint8_t *uv=input+(v->u64PhyAddr[1]-v->u64PhyAddr[0]);
    for(unsigned y=0;y<540;y++)for(unsigned x=0;x<1920;x+=2){unsigned q=(y>=270)*2+(x>=960);uv[y*v->u32Stride[1]+x]=yuv[q][1];uv[y*v->u32Stride[1]+x+1]=yuv[q][2];}
    CHECK(CVI_SYS_IonFlushCache(v->u64PhyAddr[0],input,calc.u32VBSize));
    if(argc==2&&!strcmp(argv[1],"--switch")) {rc=switch_check(&frame,rgb);goto done;}
    if(argc==2&&!strcmp(argv[1],"--rotation")) {
        scaled=1;CHECK(media_scale_start(CAMERA_IR));
        rc=rotation_check(&frame);goto done;
    }
    uint8_t *reference=malloc(UI_WIDTH*UI_HEIGHT*3),*nv12=malloc(540*960*3/2),*ref_nv12=malloc(540*960*3/2),*gray=malloc(540*960),*ref_gray=malloc(540*960);
    if(!reference||!nv12||!ref_nv12||!gray||!ref_gray)goto done;
    for(int hardware=0;hardware<=1;hardware++) {
        if(hardware){unsetenv("KY50_PREVIEW_CSC");unsetenv("KY50_ROTATION");}
        else {setenv("KY50_PREVIEW_CSC","software",1);setenv("KY50_ROTATION","software",1);}
        scaled=1;CHECK(media_scale_start(CAMERA_RGB));
        VPSS_CHN_ATTR_S attr;CHECK(CVI_VPSS_GetChnAttr(0,0,&attr));
        if(attr.enPixelFormat!=PIXEL_FORMAT_NV21)goto done;
        double wall=ms(CLOCK_MONOTONIC),cpu=ms(CLOCK_PROCESS_CPUTIME_ID);
        int iterations=hardware?1000:60;
        for(int i=0;i<iterations;i++) {
            CHECK(media_scale_frame(&frame,rgb,NULL,0));
            if(hardware)for(int y=0;y<UI_HEIGHT;y+=8)for(int x=0;x<UI_WIDTH;x+=8) {
                if(abs(x-239)<4||abs(y-426)<4)continue;
                for(int c=0;c<3;c++)if(abs((int)rgb[(y*UI_WIDTH+x)*3+c]-reference[(y*UI_WIDTH+x)*3+c])>3) {
                    fprintf(stderr,"CSC_FRAME_BAD frame=%d x=%d y=%d c=%d old=%d new=%d\n",i,x,y,c,reference[(y*UI_WIDTH+x)*3+c],rgb[(y*UI_WIDTH+x)*3+c]);goto done;
                }
            }
        }
        printf("CSC_BENCH hardware=%d wall_ms=%.3f cpu_ms=%.3f\n",hardware,(ms(CLOCK_MONOTONIC)-wall)/iterations,(ms(CLOCK_PROCESS_CPUTIME_ID)-cpu)/iterations);
        if(hardware) {
            CHECK(CVI_VPSS_GetChnAttr(2,0,&attr));if(attr.enPixelFormat!=PIXEL_FORMAT_RGB_888)goto done;
            int errors=0;
            for(int y=0;y<UI_HEIGHT;y++)for(int x=0;x<UI_WIDTH;x++) {
                if(abs(x-239)<4||abs(y-426)<4)continue;
                for(int c=0;c<3;c++)if(abs((int)rgb[(y*UI_WIDTH+x)*3+c]-reference[(y*UI_WIDTH+x)*3+c])>3)++errors;
            }
            printf("CSC_SPATIAL errors=%d\n",errors);if(errors)goto done;
        } else memcpy(reference,rgb,UI_WIDTH*UI_HEIGHT*3);
        for(int i=0;i<30;i++) {
            CHECK(media_ir_half_frame(&frame,gray));CHECK(media_rgb_half_frame(&frame,nv12));
            if(!hardware){memcpy(ref_gray,gray,540*960);memcpy(ref_nv12,nv12,540*960*3/2);}
            else if(memcmp(ref_gray,gray,540*960)||memcmp(ref_nv12,nv12,540*960*3/2)) {
                fprintf(stderr,"ALGORITHM hardware rotation differs from software frame=%d\n",i);
                int gy=0,gc=0,first_y=-1,first_c=-1;
                for(int k=0;k<540*960;k++)if(ref_gray[k]!=gray[k]){++gy;if(first_y<0)first_y=k;}
                for(int k=0;k<540*960*3/2;k++)if(ref_nv12[k]!=nv12[k]){++gc;if(first_c<0)first_c=k;}
                fprintf(stderr,"DIFF gray_count=%d first=%d old=%d new=%d color_count=%d first=%d old=%d new=%d\n",gy,first_y,first_y<0?-1:ref_gray[first_y],first_y<0?-1:gray[first_y],gc,first_c,first_c<0?-1:ref_nv12[first_c],first_c<0?-1:nv12[first_c]);goto done;
            }
        }
        printf("PASS algorithm IR Y and RGB NV12 hardware=%d 30 paired frames byte-exact\n",hardware);
        /* Switching RGB/IR preview shares scalers without restarting them. */
        for(int i=0;i<30;i++)CHECK(media_scale_frame(&frame,rgb,NULL,1));
        for(int i=0;i<UI_WIDTH*UI_HEIGHT;i++)if(rgb[3*i]!=rgb[3*i+1]||rgb[3*i]!=rgb[3*i+2])goto done;
        /* Check against the source quadrants independently of agreement
         * between the two implementations. Also exercise IR-only preview. */
        for(unsigned y=100;y<=700;y+=600)for(unsigned x=100;x<=380;x+=280) {
            const uint8_t *q=yuv[(x<240)*2+(y>=427)];
            unsigned offset=540*y+x,chroma=540*960+540*(y/2)+x;
            if(abs(rgb[(y*UI_WIDTH+x)*3]-((298*(q[0]-16)+128)>>8))>1||abs(gray[offset]-q[0])>1||
               abs(nv12[offset]-q[0])>1||abs(nv12[chroma]-q[2])>1||abs(nv12[chroma+1]-q[1])>1) {
                fprintf(stderr,"Bad IR/RGB orientation or chroma at %u,%u\n",x,y);goto done;
            }
        }
        HandViewport view={0};
        CHECK(media_scale_frame(&frame,rgb,&view,0));
        if(view.crop_x!=4||view.crop_y!=6)goto done;
        int max_error=0;
        for(int y=100;y<=700;y+=600)for(int x=100;x<=380;x+=280) {
            unsigned quadrant=(x<240)*2+(y>=427);uint8_t ys[8],vus[8],expected[24];
            memset(ys,yuv[quadrant][0],8);for(int i=0;i<8;i+=2){vus[i]=yuv[quadrant][1];vus[i+1]=yuv[quadrant][2];}
            pixels_nv21(expected,ys,vus,8);
            printf("CSC_COLOR hardware=%d q=%u expected=%u,%u,%u actual=%u,%u,%u\n",hardware,quadrant,
                expected[0],expected[1],expected[2],rgb[(y*UI_WIDTH+x)*3],rgb[(y*UI_WIDTH+x)*3+1],rgb[(y*UI_WIDTH+x)*3+2]);
            for(int c=0;c<3;c++){int error=abs((int)rgb[(y*UI_WIDTH+x)*3+c]-expected[c]);if(error>max_error)max_error=error;}
        }
        printf("CSC_QUADRANTS hardware=%d max_error=%d\n",hardware,max_error);
        if(max_error>3)goto done;
        media_scale_stop();scaled=0;
    }
    free(reference);free(nv12);free(ref_nv12);free(gray);free(ref_gray);
    puts("PASS VPSS preview CSC, RGB channel order, CW rotation/crop and padded strides");rc=0;
done:
    if(scaled)media_scale_stop();
    if(input)CVI_SYS_Munmap(input,calc.u32VBSize);
    if(block!=VB_INVALID_HANDLE)CVI_VB_ReleaseBlock(block);
    if(vb)CVI_VB_Exit();
    if(system)CVI_SYS_Exit();
    free(rgb);close(lock);return rc;
}
