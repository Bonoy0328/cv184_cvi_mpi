/* RAM process with its own VO buffers. Only the top of the LVGL settings
 * page is handed over; never read a camera buffer or follow a DMA address. */
#include "online.h"
#include "messages.h"
#include "../../ky50_sensor/display.c"

static uint32_t upper[KY_SCREEN_ROWS][WIDTH];

static void color(unsigned x,unsigned y,unsigned r,unsigned g,unsigned b)
{
    unsigned char *p=canvas+OUT_STRIDE*y+x*3;
    p[0]=r;p[1]=g;p[2]=b;
}

static void text_mask(unsigned x,unsigned y,unsigned w,unsigned h,const unsigned char *m)
{
    for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++){
        unsigned a=*m++;
        color(x+i,y+j,9+246*a/255,23+232*a/255,40+215*a/255);
    }
}

static int draw(unsigned n)
{
    if(camera_display_begin())return -1;
    for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++){
        unsigned c=y<KY_SCREEN_ROWS?upper[y][x]:0xff091728;
        if(!(c>>24))c=0xff091728;
        color(x,y,c>>16,c>>8,c);
    }
    if(!upper[314][240]){
        text_mask(16,240,448,52,msg_TITLE);
        text_mask(16,562,448,52,msg_WARN);
    }
    const unsigned char *msg=n==102?msg_INTERRUPT:n==101?msg_RETURN:
        n==100?msg_FINISH:n>=96?msg_VERIFY:n>=81?msg_BOOT:n>=78?msg_VERIFY:
        n>=30?msg_ROOT:n>=26?msg_SWITCH:msg_CHECK;
    text_mask(16,647,448,52,msg);
    if(n<=100){
        for(unsigned y=716;y<730;y++)for(unsigned x=0;x<400;x++){
            if(x<4*n)color(40+x,y,108,202,250);
            else color(40+x,y,27,53,85);
        }
        char number[8];
        int len=snprintf(number,sizeof(number),"%u%%",n);
        for(int i=0;i<len;i++)
            text_mask(240-len*16+32*i,751,32,44,digits[number[i]=='%'?10:number[i]-'0']);
    }
    return camera_display_end();
}

int online_display(int in,int ready)
{
    int fd=open(KY_SCREEN,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd>=0){
        if(read(fd,upper,sizeof(upper))!=sizeof(upper))memset(upper,0,sizeof(upper));
        close(fd);
    }
    VB_CONFIG_S cfg={.u32MaxPoolCnt=1};
    cfg.astCommPool[0].u32BlkSize=OUT_SIZE;
    cfg.astCommPool[0].u32BlkCnt=2;
    cfg.astCommPool[0].enRemapMode=VB_REMAP_MODE_CACHED;
    if(CVI_SYS_Init() || CVI_VB_SetConfig(&cfg) || CVI_VB_Init() ||
       start_panel(PANEL_KEEP_STREAM) || draw(15))return 1;
    if(write(ready,"1",1)!=1)return 1;
    close(ready);
    unsigned char n;
    while(read(in,&n,1)==1){
        if(n>102)break;
        int tries=0;
        while(draw(n)){
            if(++tries>5)return 1;
            usleep(20000);
        }
    }
    return 0;
}
