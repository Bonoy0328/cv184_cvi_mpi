/* KY50 RGB handoff adapted to the application page and video lifecycle. */
#include "screens.h"
#include "ui_theme.h"
#include "art.h"
#include "theme.h"
#include "access.h"
#include "upgrade_ui.h"
#include "wlan_ui.h"
#include <stdio.h>
#include <string.h>
LV_FONT_DECLARE(ky_94);
LV_FONT_DECLARE(ky_62);
#define INK 0x152441
#define SUB 0x647892
#define BLUE 0x2262f4
#define DARK 0x06152e
#define WHITE 0xffffff
#define CLEAR 0x1000000
#define A(n) (&ky_art_##n)
typedef lv_obj_t O;
typedef const lv_image_dsc_t I;

static struct {
    O *root,*time,*date,*dot,*online,*users,*lost,*prompt,*result,*result_text;
    O *ray,*left,*right,*word,*caption,*loading,*dots[3],*corners[4];
    O *notice,*delay,*feedback,*save,*date_value,*time_value;
    int settled,network,camera_state,seconds,waiting;
    unsigned sequence;
    uint32_t toast_start;
    time_t updated;
} u;
static void unavailable(void);
static void on_action(lv_event_t *e){
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(id<0)unavailable();
    else ui_show(id,id==UI_FEATURE?3:0);
}
static O *box(O *p,int x,int y,int w,int h,int color,int radius){
    O *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o,false); lv_obj_set_clickable(o,false);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    if(color!=CLEAR){
        lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
        lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    }
    lv_obj_set_style_radius(o,radius,0);
    return o;
}
static O *txt(O *p,int x,int cy,int w,const char *text,const lv_font_t *font,int color,lv_text_align_t align){
    O *o=lv_label_create(p);
    lv_label_set_text(o,text);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_width(o,w);
    lv_obj_set_style_text_align(o,align,0);
    lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(o,font->line_height);
    lv_obj_set_pos(o,x,cy-font->line_height/2);
    return o;
}
#define L(p,x,y,w,t,z,c) txt(p,x,y,w,t,&ky_##z,c,LV_TEXT_ALIGN_LEFT)
#define M(p,x,y,w,t,z,c) txt(p,x,y,w,t,&ky_##z,c,LV_TEXT_ALIGN_CENTER)
static O *img(O *p,int x,int y,I *pic){
    O *o=lv_image_create(p);
    lv_image_set_src(o,pic);
    lv_obj_set_pos(o,x,y);
    return o;
}
static O *tap(O *o,int id){
    lv_obj_set_clickable(o,true);
    lv_obj_set_style_outline_color(o,lv_color_hex(0x61b4ff),LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(o,2,LV_STATE_PRESSED);
    lv_obj_add_event_cb(o,on_action,LV_EVENT_CLICKED,(void *)(intptr_t)id);
    return o;
}
static O *hit(O *p,int x,int y,int w,int h,int id){
    return tap(box(p,x,y,w,h,CLEAR,12),id);
}

static void title(const char *name,int back){
    theme_heading(u.root,name,on_action,back);
}
static void online(void){
    u.dot=box(u.root,367,50,11,11,0x40ebbe,6);
    u.online=L(u.root,388,54,86,"",18,0xe1f5ff);
}
static void veil(int y,int h,int a,int b){
    O *o=box(u.root,0,y,480,h,DARK,0);
    lv_obj_set_style_bg_grad_color(o,lv_color_hex(DARK),0);
    lv_obj_set_style_bg_grad_dir(o,LV_GRAD_DIR_VER,0);
    lv_obj_set_style_bg_main_opa(o,(lv_opa_t)a,0);
    lv_obj_set_style_bg_grad_opa(o,(lv_opa_t)b,0);
}
static void home(void){
    u.lost=M(u.root,0,389,480,"等待摄像头画面",23,0xd1eaff);
    veil(0,223,213,0);
    veil(535,319,0,249);
    u.time=L(u.root,27,56,278,"--:--",62,WHITE);
    u.date=L(u.root,31,114,410,"",23,WHITE);
    online();
    O *pill=box(u.root,119,627,242,58,0x04152c,29);
    lv_obj_set_style_bg_opa(pill,185,0);
    u.prompt=M(pill,0,28,242,"可用密码或刷卡",23,WHITE);

    u.result=box(u.root,24,152,432,90,0x006d59,22);
    lv_obj_set_style_bg_opa(u.result,235,0);
    u.result_text=theme_text(u.result,"",14,0,404,&ky50_font_24,WHITE);
    lv_obj_set_height(u.result_text,ky50_font_24.line_height*2+2);
    lv_label_set_long_mode(u.result_text,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(u.result_text);
    lv_obj_set_hidden(u.result,true);
    O *dock=box(u.root,22,713,436,115,0x142844,25);
    static I *const icons[]={A(pin),A(qr),A(bell),A(grid)};
    static const char *const labels[]={"密码","扫码","门铃","管理"};
    const int act[]={UI_INPUT,UI_QR,UI_BELL,UI_MENU};
    for(int i=0;i<4;i++){
        O *btn=hit(dock,i*109,0,109,115,act[i]);
        if(i)box(btn,0,37,1,41,0x364861,0);
        img(btn,36,19,icons[i]);
        M(btn,0,81,109,labels[i],23,WHITE);
    }
}
static void menu(void){
    title("管理中心",UI_HOME);
    O *hero=hit(u.root,24,111,432,158,UI_USERS);
    img(hero,0,0,A(badge));
    L(hero,26,57,208,"人员管理",31,WHITE);
    u.users=L(hero,27,105,230,"",23,WHITE);
    static const char *const labels[]={"门禁设置","考勤设置","信息查询","数据管理","通信设置","U 盘工具"};
    static I *const icons[]={A(door),A(attendance),A(record),A(data),A(net),A(usb)};
    const int acts[]={UI_DOOR,UI_ATTENDANCE,UI_QUERY,UI_DATA,UI_NET,UI_USB_TOOLS};
    for(int i=0;i<6;i++){
        O *btn=tap(box(u.root,24+(i%2)*224,290+(i/2)*149,208,133,WHITE,22),acts[i]);
        img(btn,78,16,icons[i]);
        M(btn,0,98,208,labels[i],23,INK);
    }
    O *sys=tap(box(u.root,24,740,432,88,WHITE,22),UI_ADVANCED);
    img(sys,19,18,A(system));
    L(sys,86,43,240,"系统设置",23,INK);
    img(sys,385,31,A(right));
}
static O *scroller(int y,int h){
    O *o=box(u.root,0,y,480,h,CLEAR,0);
    lv_obj_set_scrollable(o,true);
    lv_obj_set_scroll_dir(o,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(o,LV_SCROLLBAR_MODE_AUTO);
    return o;
}
static void standby(void){
    img(u.root,0,311,&ky_theme_wave);
    L(u.root,30,54,255,"KY50",23,0xc0d8f0);
    online();
    u.time=M(u.root,0,213,480,"--:--",94,WHITE);
    u.date=M(u.root,0,303,480,"",23,0xc3def8);
    img(u.root,213,668,&ky_theme_touch);
    M(u.root,0,754,480,"轻触屏幕唤醒",23,0xe4f3ff);
}
static int progress(uint32_t t,int start,int span){
    int x=(int)t-start;
    if(x<=0)return 0;
    if(x>=span)return 255;
    int v=(span-x)*255/span;
    return 255-v*v/255;
}
static void set_image(O *o,int x,int y,int a){
    lv_obj_set_pos(o,x,y);
    lv_obj_set_style_image_opa(o,(lv_opa_t)a,0);
}
void v2_frame(uint32_t t){
    if(!u.ray)return;
    if(!u.settled){
        u.settled=t>=1940;
        int a=progress(t,0,580),b=progress(t,330,840),c=progress(t,940,720);
        int d=progress(t,1260,600);
        int height=4+150*a/255;
        lv_obj_set_size(u.ray,4,height);
        lv_obj_set_y(u.ray,328-height/2);
        lv_obj_set_style_bg_opa(u.ray,255-b,0);
        set_image(u.left,154-(255-b)*44/255,248,b);
        set_image(u.right,254+(255-b)*44/255,248,b);
        for(int i=0;i<4;i++){
            int off=(255-a)*64/255+progress(t,570,680)*12/255;
            int x=(i&1)?338+off:102-off,y=(i&2)?422+off:194-off;
            lv_obj_set_pos(u.corners[i],x,y);
            lv_obj_set_style_opa(u.corners[i],a*165/255,0);
        }
        set_image(u.word,145,531-c*28/255,c);
        lv_obj_set_style_text_opa(u.caption,d,0);
        lv_obj_set_style_text_opa(u.loading,d,0);
    }
    int fade=u.settled?255:progress(t,1300,450);
    for(int i=0;i<3;i++){
        int phase=(int)((t+1200u-i*180u)%1200u);
        int v=phase<600?phase:1200-phase;
        lv_obj_set_style_bg_opa(u.dots[i],(60+195*v/600)*fade/255,0);
    }
}
static void boot(void){
    u.ray=box(u.root,238,327,4,4,0x8dffff,2);
    u.left=img(u.root,154,248,&ky_theme_left);
    u.right=img(u.root,254,248,&ky_theme_right);
    u.word=img(u.root,145,503,&ky_theme_word);
    u.caption=M(u.root,0,594,480,"智能门禁终端",23,0xb7d7f6);
    u.loading=M(u.root,0,776,480,"系统启动中",18,0xacc6e4);
    for(int i=0;i<4;i++){
        O *p=u.corners[i]=box(u.root,0,0,40,40,CLEAR,0);
        box(p,0,i&2?37:0,40,3,0x59d6ff,1);
        box(p,i&1?37:0,0,3,40,0x59d6ff,1);
    }
    for(int i=0;i<3;i++)u.dots[i]=box(u.root,217+19*i,716,9,9,0x5fe6ff,5);
    v2_frame(0);
}
static void unavailable(void)
{
    if(!u.notice){
        u.notice=box(u.root,116,713,248,64,DARK,22);
        M(u.notice,0,32,248,"暂未开放",23,WHITE);
    }
    lv_obj_set_hidden(u.notice,false);
    u.toast_start=lv_tick_get();
}

static void prompt_page(int qr)
{
    lv_obj_set_style_bg_color(u.root,lv_color_hex(DARK),0);
    title(qr?"扫码验证":"呼叫门铃",UI_HOME);
    O *circle=box(u.root,148,233,184,184,0x142844,92);
    lv_obj_set_style_outline_color(circle,lv_color_hex(0x294e7e),0);
    lv_obj_set_style_outline_width(circle,2,0);
    O *icon=img(circle,74,74,qr?A(qr):A(bell));
    lv_image_set_scale(icon,640);
    M(u.root,0,488,480,qr?"扫码暂未开放":"门铃暂未开放",31,WHITE);
    M(u.root,0,545,480,qr?"请使用其他通行方式":"请联系管理人员",23,0xb6cee9);
    O *btn=tap(box(u.root,24,750,432,74,0x1e3455,20),UI_HOME);
    M(btn,0,37,432,"返回首页",23,WHITE);
}

/* Rows without a handler are visibly unavailable. No demo state is persisted. */
struct row { const char *label; int target; const char *value; };
#define SECTION(s) {s,-2,NULL}
#define NA(s) {s,-1,"暂未开放"}
#define GO(s,id) {s,id,NULL}
#define VALUE(s,v) {s,-3,v}
#define END {NULL,0,NULL}
static const struct row door[]={
    SECTION("通行策略"),NA("同时确认人数"),GO("开门延时",UI_DELAY),NA("进出方向"),NA("防潜回"),
    SECTION("识别选项"),NA("口罩检测"),NA("二维码模式"),
    SECTION("联动设置"),GO("报警与门磁",UI_ALARM),GO("外设接口",UI_PORT),NA("远程密码"),END};
static const struct row alarm[]={
    SECTION("门磁监测"),NA("门磁类型"),NA("门磁延时"),SECTION("报警"),NA("报警延时"),
    NA("防拆报警"),NA("火灾警报"),NA("解除报警"),END};
static const struct row port[]={
    SECTION("韦根"),NA("接口模式"),NA("数据格式"),SECTION("串口"),NA("串口通信"),END};
static const struct row attendance[]={
    SECTION("组织与班次"),GO("部门管理",UI_DEPARTMENT),GO("排班设置",UI_SHIFT),
    SECTION("出勤规则"),NA("允许迟到"),NA("允许早退"),
    SECTION("打卡与记录"),GO("识别规则",UI_RULES),GO("通行记录",UI_HISTORY),GO("报表下载",UI_DOWNLOAD),END};
static const struct row shift[]={
    SECTION("第一时段"),NA("上午上班"),NA("上午下班"),SECTION("第二时段"),NA("下午上班"),NA("下午下班"),
    SECTION("加班时段"),NA("开启加班"),NA("加班开始"),NA("加班结束"),END};
static const struct row department[]={SECTION("部门名称"),NA("01"),NA("02"),NA("03"),END};
static const struct row rules[]={
    SECTION("验证方式"),NA("人脸"),NA("掌静脉"),NA("门禁卡"),NA("密码"),NA("指纹"),
    SECTION("重复打卡"),NA("重复确认时间"),NA("连续识别"),SECTION("记录"),NA("满记录警告"),NA("下载原始记录加密"),END};
static const struct row net[]={
    SECTION("网络连接"),GO("ETH 设置",UI_ETH),GO("Wi-Fi 连接",UI_WLAN),NA("显示 IP 地址"),
    SECTION("云端连接"),NA("云端推送"),NA("服务器地址"),NA("推送间隔"),
    SECTION("本机标识"),VALUE("设备名称","KY50"),NA("云序列号"),END};
static const struct row system_rows[]={
    SECTION("设备偏好"),GO("日期与时间",UI_TIME),GO("显示与补光",UI_LIGHT),GO("声音与响铃",UI_SOUND),VALUE("语言","简体中文"),
    SECTION("识别与维护"),
#if KY50_BIOMETRICS
    GO("生物识别",UI_PARAMETERS),
#else
    NA("生物识别"),
#endif
    GO("硬件自检",UI_FACTORY),GO("设备信息",UI_INFO),
    SECTION("系统操作"),NA("重启设备"),NA("恢复出厂设置"),END};
static const struct row time_rows[]={SECTION("时间同步"),VALUE("自动校时","已开启"),VALUE("时区","北京时间 GMT+8"),
    NA("NTP 地址"),SECTION("当前时间"),VALUE("日期","--"),VALUE("时间","--"),END};
static const struct row light[]={SECTION("显示"),NA("界面返回"),VALUE("屏幕保护","60 秒"),NA("睡眠时间"),NA("屏幕亮度"),
    SECTION("补光"),NA("自动补光"),NA("亮度"),NA("灵敏度"),END};
static const struct row sound[]={SECTION("提示音"),NA("语音播报"),NA("成功提示"),NA("音量"),
    SECTION("定时响铃"),NA("响铃时间"),NA("次数"),END};
static const struct row query[]={SECTION("记录与统计"),GO("通行记录",UI_HISTORY),GO("登记统计",UI_STATS),GO("设备信息",UI_INFO),END};
static const struct row data[]={SECTION("数据维护"),NA("删除全部记录"),NA("删除全部用户"),NA("清除管理员权限"),NA("删除全部数据"),END};
static const struct row usb[]={SECTION("文件传输"),GO("U 盘下载",UI_DOWNLOAD),GO("U 盘上传",UI_UPLOAD),
    SECTION("设备维护"),GO("固件升级",UI_FEATURE),END};
static const struct row download[]={SECTION("报表范围"),NA("开始日期"),NA("结束日期"),SECTION("下载到 U 盘"),
    NA("考勤报表"),NA("用户数据"),NA("排班数据"),NA("用户信息表"),END};
static const struct row upload[]={SECTION("从 U 盘导入"),NA("用户数据"),NA("排班数据"),END};

static const struct section { enum ui_page page,back; const char *name; const struct row *rows; } pages[]={
    {UI_DOOR,UI_MENU,"门禁设置",door},{UI_ALARM,UI_DOOR,"报警与门磁",alarm},{UI_PORT,UI_DOOR,"外设接口",port},
    {UI_ATTENDANCE,UI_MENU,"考勤设置",attendance},{UI_SHIFT,UI_ATTENDANCE,"排班设置",shift},
    {UI_DEPARTMENT,UI_ATTENDANCE,"部门管理",department},{UI_RULES,UI_ATTENDANCE,"识别规则",rules},
    {UI_NET,UI_MENU,"通信设置",net},{UI_ADVANCED,UI_MENU,"系统设置",system_rows},
    {UI_TIME,UI_ADVANCED,"日期与时间",time_rows},{UI_LIGHT,UI_ADVANCED,"显示与补光",light},
    {UI_SOUND,UI_ADVANCED,"声音与响铃",sound},{UI_QUERY,UI_MENU,"信息查询",query},
    {UI_DATA,UI_MENU,"数据管理",data},{UI_USB_TOOLS,UI_MENU,"U 盘工具",usb},{UI_UPLOAD,UI_USB_TOOLS,"U 盘上传",upload}
};

static void settings(const char *name,int back,const struct row *rows)
{
    title(name,back);
    O *list=scroller(90,764);
    int y=0;
    while(rows->label){
        L(list,27,y+31,400,rows->label,18,SUB);
        rows++;
        y+=58;
        int count=0;
        while(rows[count].label && rows[count].target!=-2)count++;
        O *card=box(list,24,y,432,76*count,WHITE,21);
        for(int i=0;i<count;i++,rows++){
            int id=rows->target,cy=i*76+38;
            if(i)box(card,16,i*76,400,1,LINE,0);
            L(card,18,cy,215,rows->label,23,INK);
            if(rows->value || id==UI_DELAY){
                O *v=txt(card,205,cy,id>=0?170:207,rows->value?rows->value:"--",&ky_23,
                         id==-1?0x7788a1:SUB,LV_TEXT_ALIGN_RIGHT);
                if(id==UI_DELAY)u.delay=v;
                if(ui_current_page()==UI_TIME && !strcmp(rows->label,"日期"))u.date_value=v;
                if(ui_current_page()==UI_TIME && !strcmp(rows->label,"时间"))u.time_value=v;
            }
            if(id>=0)img(card,389,cy-13,A(right));
            if(id!=-3)hit(card,0,i*76,432,76,id);
        }
        y+=76*count;
    }
    box(list,0,y,1,24,CLEAR,0);
}

static void stats(void)
{
    const AccessSnapshot *view=ui_access_state();
    static const char *const names[]={"人员","管理员","人脸","掌静脉","指纹","门禁卡","密码"};
    int counts[7]={view->count};
    char values[7][32];
    struct row rows[9]={SECTION("容量使用情况")};
    for(int i=0;i<view->count;i++){
        counts[1]+=!!view->users[i].is_admin;
        for(int j=0;j<5;j++)counts[j+2]+=!!(view->users[i].registered&(1u<<j));
    }
    for(int i=0;i<7;i++){
        if(!view->ready)snprintf(values[i],32,"未就绪");
        else if(i==0)snprintf(values[i],32,"%d / %d",counts[i],APP_MAX_USERS);
        else snprintf(values[i],32,"%d",counts[i]);
        rows[i+1]=(struct row)VALUE(names[i],values[i]);
    }
    settings("登记统计",UI_QUERY,rows);
}

static void info(enum ui_page back)
{
    unsigned version=upgrade_current_version();
    char fw[24]="--";
    if(version)snprintf(fw,sizeof fw,"V%u",version);
    const struct row rows[]={SECTION("设备信息"),VALUE("名称","KY50"),VALUE("处理器","CV1842HP"),
        VALUE("屏幕尺寸","480 x 854"),VALUE("界面版本","V2"),VALUE("固件版本",fw),END};
    settings("设备信息",back,rows);
}

static void change_delay(lv_event_t *e)
{
    int delta=(int)(intptr_t)lv_event_get_user_data(e);
    const AccessSnapshot *s=ui_access_state();
    if(u.waiting || !s->app_parameters_ready || !u.seconds)return;
    if(delta){
        int value=u.seconds+delta;
        if(value>=1 && value<=APP_MAX_RELAY_SECONDS)u.seconds=value;
        lv_label_set_text_fmt(u.delay,"%d 秒",u.seconds);
        lv_label_set_text(u.feedback,"保存后立即生效");
        return;
    }
    AccessCommand cmd={.type=ACCESS_APP_PARAMETERS,.app_parameters=s->app_parameters};
    cmd.app_parameters.relay_seconds=u.seconds;
    if(access_submit(&cmd)){lv_label_set_text(u.feedback,"操作繁忙，请重试");return;}
    u.sequence=s->app_parameters_sequence;
    u.waiting=1;
    lv_obj_add_state(u.save,LV_STATE_DISABLED);
    lv_label_set_text(u.feedback,"正在保存");
}
static void delay_editor(void)
{
    title("开门延时",UI_DOOR);
    L(u.root,28,136,417,"开门继电器保持时间",18,SUB);
    O *card=box(u.root,24,166,432,188,WHITE,21);
    u.delay=M(card,100,74,232,"--",31,INK);
    M(card,0,146,432,"可设置 1 至 60 秒",18,SUB);
    for(int i=0;i<2;i++){
        O *b=theme_button(card,20+i*316,32,76,82,change_delay,i?1:-1);
        M(b,0,40,76,i?"+":"-",31,BLUE);
    }
    u.feedback=M(u.root,24,409,432,"",18,SUB);
    u.save=theme_button(u.root,24,750,432,76,change_delay,0);
    theme_primary(u.save);
    M(u.save,0,37,432,"保存",23,WHITE);
}

void v2_access(const AccessSnapshot *s)
{
    if(u.users){
        if(s->ready)lv_label_set_text_fmt(u.users,"已登记 %d 人",s->count);
        else lv_label_set_text(u.users,"人员库未就绪");
    }
    if(u.result){
        lv_obj_set_hidden(u.result,!*s->recognition);
        lv_obj_set_style_bg_color(u.result,lv_color_hex(s->matched>0?0x007d69:0xbd394a),0);
        lv_label_set_text(u.result_text,s->recognition);
    }
    if(u.delay){
        if(u.waiting && u.sequence!=s->app_parameters_sequence){
            u.waiting=0;
            lv_label_set_text(u.feedback,s->app_parameters_message);
            if(!s->app_parameters_result)u.seconds=0;
        }
        if(u.save)lv_obj_set_state(u.save,LV_STATE_DISABLED,u.waiting || !s->app_parameters_ready);
        if(!s->app_parameters_ready){lv_label_set_text(u.delay,"未就绪");return;}
        if(!u.save || !u.seconds)u.seconds=s->app_parameters.relay_seconds;
        lv_label_set_text_fmt(u.delay,"%d 秒",u.seconds);
    }
}

void v2_update(int ethernet,time_t now,int camera)
{
    if(u.online){
        int net=ethernet>0 || wlan_ui_online();
        if(net!=u.network){
            u.network=net;
            lv_label_set_text(u.online,net?"在线":"离线");
            lv_obj_set_style_bg_color(u.dot,lv_color_hex(net?0x40ebbe:0xffb486),0);
        }
    }
    if(u.lost && camera!=u.camera_state){
        u.camera_state=camera;
        lv_obj_set_hidden(u.lost,camera);
        lv_label_set_text(u.prompt,camera?"请正对屏幕":"可使用管理功能");
    }
    if((!u.time && !u.time_value) || u.updated==now)return;
    u.updated=now;
    time_t local=now+8*3600;
    struct tm t;
    static const char *const days[]={"日","一","二","三","四","五","六"};
    char stamp[32]="--:--",day[80]="北京时间待校准";
    if(now>=1704067200 && gmtime_r(&local,&t)){
        strftime(stamp,sizeof stamp,u.time?"%H:%M":"%H:%M:%S",&t);
        if(u.time)snprintf(day,sizeof day,"%d月%d日    星期%s",t.tm_mon+1,t.tm_mday,days[t.tm_wday]);
        else strftime(day,sizeof day,"%Y-%m-%d",&t);
    }
    O *clock=u.time?u.time:u.time_value,*date=u.date?u.date:u.date_value;
    if(strcmp(stamp,lv_label_get_text(clock)))lv_label_set_text(clock,stamp);
    if(strcmp(day,lv_label_get_text(date)))lv_label_set_text(date,day);
}
void v2_tick(void)
{
    if(u.notice && lv_tick_elaps(u.toast_start)>=1600)lv_obj_set_hidden(u.notice,true);
    if(ui_current_page()==UI_HISTORY)history_tick();
}

int v2_build(O *root,enum ui_page page,enum ui_page previous,time_t now)
{
    memset(&u,0,sizeof u);
    u.root=root;u.camera_state=u.network=-1;u.updated=-1;
    if(page==UI_BOOT || page==UI_STANDBY)lv_obj_set_style_bg_color(root,lv_color_hex(DARK),0);
    switch(page){
    case UI_BOOT:boot();break;
    case UI_STANDBY:standby();break;
    case UI_HOME:home();break;
    case UI_MENU:menu();break;
    case UI_BELL:case UI_QR:prompt_page(page==UI_QR);break;
    case UI_DELAY:delay_editor();break;
    case UI_STATS:stats();break;
    case UI_INFO:info(previous==UI_ADVANCED?UI_ADVANCED:UI_QUERY);break;
    case UI_DOWNLOAD:settings("U 盘下载",previous==UI_ATTENDANCE?previous:UI_USB_TOOLS,download);break;
    case UI_HISTORY:
        title("通行记录",previous==UI_ATTENDANCE?previous:UI_QUERY);
        history_open(root,now);break;
    default:
        for(unsigned i=0;i<sizeof pages/sizeof pages[0];i++){
            if(pages[i].page!=page)continue;
            settings(pages[i].name,pages[i].back,pages[i].rows);
            v2_access(ui_access_state());
            return 1;
        }
        return 0;
    }
    v2_access(ui_access_state());
    return 1;
}
