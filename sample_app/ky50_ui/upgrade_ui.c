#define _GNU_SOURCE
#include <stdlib.h>
#include "ui.h"
#include "ui_theme.h"
#include "upgrade_ui.h"
#include "upgrade/package.h"
#include "upgrade/online.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifdef ARCH_CV184X
#include <fcntl.h>
#include <spawn.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static lv_obj_t *notice,*version,*scan,*start,*scan_text,*start_text;
enum mode { IDLE, CHECKING, READY, CONFIRM, PREPARING, INSTALLING };
static enum mode mode;
static int visible;
static char id[65];
static unsigned target;

static const char *reason(int rc)
{
    switch(rc){
    case E_DISK:return "请检查 J8 接口和 U 盘";
    case E_FAT:return "无法挂载，请使用 FAT32 格式";
    case E_MISSING:return "U 盘根目录未找到升级包";
    case E_SIGNATURE:return "签名无效，请使用本机升级包";
    case E_BOARD:return "硬件型号或恢复版本不匹配";
    case E_VERSION:return "只允许升级到更高版本";
    case E_FORMAT:case E_DIGEST:return "升级包损坏或格式不正确";
    case E_CHANGED:return "升级包已更换，请重新检测";
    case E_LAYOUT:return "请先安装配套的恢复版固件";
    case E_COMMIT:return "升级请求写入失败，请检查设备";
    case E_BUSY:return "设备忙，请只连接一个 U 盘";
    case E_SPACE:return "可用内存不足，未写入系统";
    default:return "升级服务不可用，请重试";
    }
}

static void render(enum mode next,const char *msg,uint32_t color)
{
    mode=next;
    if(!visible)return;
    lv_label_set_text(notice,msg);
    lv_obj_set_style_text_color(notice,lv_color_hex(color),0);
    lv_obj_set_state(scan,LV_STATE_DISABLED,mode==CHECKING || mode>=PREPARING);
    lv_obj_set_state(start,LV_STATE_DISABLED,mode!=READY && mode!=CONFIRM);
    lv_label_set_text(scan_text,mode==CONFIRM?"取消":mode==READY?"重新检测":"检测升级包");
    lv_label_set_text(start_text,mode==CONFIRM?"确认安装":mode==INSTALLING?"正在安装":"开始升级");
    if(target)lv_label_set_text_fmt(version,"V%u",target);
    else lv_label_set_text(version,"--");
}

static void finish(int rc)
{
    if(rc!=OK || !target || strlen(id)!=64){
        if(rc!=E_LAYOUT)target=0;
        render(IDLE,reason(rc),ERROR_FG);
    }else if(mode==CHECKING){
        render(READY,"签名和文件校验通过",ONLINE);
    }else{
        render(INSTALLING,"正在准备升级环境，请勿断电",ONLINE);
#ifdef ARCH_CV184X
        /* Keep the USB page header and version card, never a camera frame.
         * BusyBox's restart action execs the RAM installer as PID 1. */
        if(!access(KY_RAM "/init",X_OK)){
            lv_refr_now(NULL);
            int fd=open(KY_RAM KY_SCREEN,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0400);
            if(fd>=0){
                size_t bytes=UI_WIDTH*KY_SCREEN_ROWS*sizeof(uint32_t);
                if(write(fd,ui_pixels(),bytes)!=(ssize_t)bytes)unlink(KY_RAM KY_SCREEN);
                close(fd);
            }
            sync();
            if(!kill(1,SIGQUIT))return;
            umount(KY_RAM);
        }
        render(IDLE,"升级环境不可用，未写入系统",ERROR_FG);
#endif
    }
}

#ifdef ARCH_CV184X
#define AGENT "/system/ky50-ui/ky50_update"
static pid_t pid;
static int reader;
static char output[1024];
static size_t used;
unsigned upgrade_current_version(void)
{
    unsigned v=0;
    FILE *f=fopen("/etc/ky50-version","r");
    if(f){if(fscanf(f,"%u",&v)!=1)v=0;fclose(f);}
    return v;
}

static void launch(int prepare)
{
    int pipefd[2];
    char *args[]={AGENT,prepare?"stage":"check",prepare?id:NULL,NULL};
    char *env[]={"PATH=/sbin:/bin:/usr/sbin:/usr/bin",NULL};
    posix_spawn_file_actions_t fa;
    if(pipe2(pipefd,O_CLOEXEC)){finish(E_SYSTEM);return;}
    reader=pipefd[0];used=0;output[0]=0;
    int rc=posix_spawn_file_actions_init(&fa);
    if(!rc){
        rc=fcntl(reader,F_SETFL,O_NONBLOCK) ||
           posix_spawn_file_actions_adddup2(&fa,pipefd[1],STDOUT_FILENO) ||
           posix_spawn(&pid,AGENT,&fa,NULL,args,env);
        posix_spawn_file_actions_destroy(&fa);
    }
    close(pipefd[1]);
    if(rc){pid=0;close(reader);finish(E_SYSTEM);}
}

void upgrade_ui_tick(void)
{
    if(!pid)return;
    int st;
    pid_t done=waitpid(pid,&st,WNOHANG);
    ssize_t n;
    while(used+1<sizeof(output) &&
          (n=read(reader,output+used,sizeof(output)-used-1))>0){
        used+=n;output[used]=0;
        if(visible){
            char *line=output,*end;
            unsigned pct=0;
            while((end=strchr(line,'\n'))){
                if(*line=='P')sscanf(line,"P %u",&pct);
                line=end+1;
            }
            if(mode==CHECKING)lv_label_set_text_fmt(notice,"正在校验  %u%%",pct);
            else lv_label_set_text_fmt(notice,"%s  %u%%",pct<100?"正在读取升级包":"正在验证升级包",pct/10);
        }
    }
    if(done==0 || (done<0 && errno==EINTR))return;
    close(reader);pid=0;
    char *v=strstr(output,"V ");
    int rc=done>0 && WIFEXITED(st)?WEXITSTATUS(st):E_SYSTEM;
    if(!v || sscanf(v,"V %u %64[0-9a-f]",&target,id)!=2){
        if(!rc)rc=E_SYSTEM;
    }
    finish(rc);
}
#else
unsigned upgrade_current_version(void)
{
    const char *version=getenv("KY50_PREVIEW_VERSION");
    return version?(unsigned)strtoul(version,NULL,10):2026122307u;
}
static void launch(int prepare)
{
    (void)prepare;
    target=upgrade_current_version()+1;
    memset(id,'1',64);id[64]=0;
    finish(OK);
}
void upgrade_ui_tick(void){}
#endif

int upgrade_ui_busy(void)
{
    return visible && (mode==CHECKING || mode>=PREPARING);
}
int upgrade_ui_leave(void)
{
    if(visible && mode>=PREPARING)return 0;
    visible=0;
    return 1;
}

static void back(lv_event_t *e)
{
    (void)e;
    ui_show(KY50_UI_VERSION==2?UI_USB_TOOLS:UI_MENU,0);
}

static void action(lv_event_t *e)
{
    int primary=(int)(intptr_t)lv_event_get_user_data(e);
    if(mode==CHECKING || mode>=PREPARING)return;
    if(!primary && mode!=CONFIRM){
        target=0;id[0]=0;
        render(CHECKING,"正在读取并验证升级包",ACCENT);
        launch(0);
    }else if(!primary){
        render(READY,"已取消，设备未升级",MUTED);
    }else if(mode==READY){
        render(CONFIRM,"确认后开始写入，完成后自动重启",ERROR_FG);
    }else if(mode==CONFIRM){
        render(PREPARING,"正在读取升级包，请勿断电",ACCENT);
        launch(1);
    }
}

void upgrade_ui_show(lv_obj_t *root)
{
    visible=1;
    theme_heading(root,KY50_UI_VERSION==2?"U 盘工具":"U盘功能",back,UI_MENU);
    theme_icon(root,&art_tile_usb,240,205,ACCENT);
    theme_text(root,"固件升级",16,252,448,&ky50_font_24,TEXT);
    lv_obj_t *card=theme_box(root,20,314,440,150,LIST,255,16);
    theme_box(card,20,74,400,1,LINE,255,0);
    unsigned v=upgrade_current_version();
    for(int i=0;i<2;i++){
        int y=22+i*74;
        lv_obj_t *name=theme_text(card,i?"升级版本":"当前版本",22,y,144,&ky50_font_20,MUTED);
        lv_obj_set_style_text_align(name,LV_TEXT_ALIGN_LEFT,0);
        version=theme_text(card,"--",160,y,258,&ky50_font_20,i?ONLINE:TEXT);
        lv_obj_set_style_text_align(version,LV_TEXT_ALIGN_RIGHT,0);
        if(!i && v)lv_label_set_text_fmt(version,"V%u",v);
    }
    theme_text(root,"将 KY50_UPDATE.zip 放在",10,500,460,&ky50_font_20,TEXT);
    theme_text(root,"FAT32 格式的 U 盘根目录，无需解压",8,536,464,&ky50_font_20,TEXT);
    theme_text(root,"升级期间请勿断电或拔出 U 盘",8,590,464,&ky50_font_20,MUTED);
    notice=theme_text(root,"",8,660,464,&ky50_font_20,ACCENT);
    scan=theme_button(root,20,730,212,84,action,0);
    scan_text=theme_text(scan,"",0,25,210,&ky50_font_24,TEXT);
    start=theme_button(root,248,730,212,84,action,1);
    theme_primary(start);
    start_text=theme_text(start,"",0,25,210,&ky50_font_24,TEXT);
    if(mode==CHECKING)render(CHECKING,"正在读取并验证升级包",ACCENT);
    else {target=0;render(IDLE,"请插入 U 盘后点击检测",ACCENT);}
}
