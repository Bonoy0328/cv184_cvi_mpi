/* Qingyu V2-01. KY50 keeps one page lifecycle for the native templates and
 * the device-specific editors. The component never runs its own back stack. */
#include "screens.h"
#include "ui_theme.h"
#include "access.h"
#include "user_ui.h"
#include "upgrade_ui.h"
#include "wlan_ui.h"
#include <stdio.h>
#include <string.h>

typedef lv_obj_t O;
static struct {
    O *root,*users,*result,*result_text,*notice,*delay,*feedback,*save;
    O *date_value,*time_value;
    int ethernet,wifi,camera_state,seconds,waiting;
    unsigned sequence;
    uint32_t toast_start,boot_floor;
    time_t updated;
    enum ui_page back;
} u;

static void unavailable(void)
{
    if(!u.notice) {
        u.notice=theme_box(u.root,114,674,252,64,TEXT,242,20);
        O *t=theme_text(u.notice,"暂未开放",0,0,252,&ky_23,0xffffff);
        lv_obj_center(t);
    }
    lv_obj_set_hidden(u.notice,false);
    u.toast_start=lv_tick_get();
}

static void nav(lv_event_t *e)
{
    ui_show((enum ui_page)(intptr_t)lv_event_get_user_data(e),0);
}

#include "maintenance.inc"

/* "go" actions are whitelisted. In particular a template may never authorize
 * a person, trigger a relay, or simulate a successful credential. */
static const struct route {
    enum ui_page page, back;
    gate_page_t layout;
} routes[]={
    {UI_BOOT,UI_HOME,GATE_BOOT},{UI_STANDBY,UI_HOME,GATE_STANDBY},
    {UI_HOME,UI_HOME,GATE_HOME},{UI_MENU,UI_HOME,GATE_MENU},
    {UI_INPUT,UI_HOME,GATE_PIN},{UI_QR,UI_HOME,GATE_QR},{UI_BELL,UI_HOME,GATE_BELL},
    {UI_USERS,UI_MENU,GATE_USERS},{UI_DOOR,UI_MENU,GATE_DOOR},
    {UI_ATTENDANCE,UI_MENU,GATE_ATTENDANCE},{UI_QUERY,UI_MENU,GATE_RECORD},
    {UI_DATA,UI_MENU,GATE_DATA},{UI_NET,UI_MENU,GATE_NET},
    {UI_USB_TOOLS,UI_MENU,GATE_USB},{UI_ADVANCED,UI_MENU,GATE_SYSTEM},
    {UI_ALARM,UI_DOOR,GATE_ALARM},{UI_PORT,UI_DOOR,GATE_PORT},
    {UI_SHIFT,UI_ATTENDANCE,GATE_SHIFT},{UI_DEPARTMENT,UI_ATTENDANCE,GATE_DEPARTMENT},
    {UI_RULES,UI_ATTENDANCE,GATE_RULES},{UI_HISTORY,UI_QUERY,GATE_LOGS},
    {UI_STATS,UI_QUERY,GATE_COUNT},{UI_INFO,UI_QUERY,GATE_INFO},
    {UI_LIGHT,UI_ADVANCED,GATE_LIGHT},{UI_SOUND,UI_ADVANCED,GATE_SOUND},
    {UI_TIME,UI_ADVANCED,GATE_TIME},{UI_PARAMETERS,UI_ADVANCED,GATE_BIO},
    {UI_FACTORY,UI_ADVANCED,GATE_TEST},{UI_DOWNLOAD,UI_USB_TOOLS,GATE_DOWNLOAD},
    {UI_UPLOAD,UI_USB_TOOLS,GATE_UPLOAD}
};
static bool action(gate_page_t page,const char *key,void *ctx)
{
    (void)ctx;
    if(page==GATE_BELL && KY50_LCD_RST_K13)v2_cancel_call();
    else if(!strcmp(key,"back"))ui_show(u.back,0);
    else if(!strcmp(key,"admin"))ui_show(UI_MENU,0);
    else if(!strcmp(key,"bell"))ui_show(UI_BELL,0);
    else if(page==GATE_DATA&&!strncmp(key,"set:0:",6)&&key[6]>='1'&&key[6]<='4'&&!key[7])
        ui_show(UI_DATA_CONFIRM,key[6]-'0');
    else if(page==GATE_LIGHT && !strncmp(key,"set:",4))light_page_action(key);
    else if(page==GATE_DOOR && !strcmp(key,"set:0:2"))ui_show(UI_DELAY,0);
    else if(page==GATE_NET && !strcmp(key,"set:0:1"))ui_show(UI_ETH,0);
    else if(page==GATE_NET && !strcmp(key,"set:0:2"))ui_show(UI_WLAN,0);
    else if(page==GATE_NET && !strcmp(key,"set:0:3"))
        ui_show(KY50_LCD_RST_K13?UI_INTERCOM_SETTINGS:UI_ETH,0);
    else if(page==GATE_USB && !strcmp(key,"set:1:1"))ui_show(UI_FEATURE,3);
    else if(!strncmp(key,"go:",3)){
        for(size_t i=0;i<sizeof routes/sizeof routes[0];i++){
            if(strcmp(key+3,gate_key(routes[i].layout)))continue;
            if(routes[i].page==UI_PARAMETERS&&!KY50_BIOMETRICS)unavailable();
            else ui_show(routes[i].page,0);
            return true;
        }
        unavailable();
    } else unavailable();
    return true;
}

/* Indices correspond to the page-local nodes in V2-01 文本与开关.csv. */
static const char *caption(gate_page_t page,const char *key,unsigned i,const char *sample,void *ctx)
{
    (void)key;(void)sample;(void)ctx;
    switch(page) {
    case GATE_QR:
        if(i==15)return "扫码验证";
        if(i==16)return "暂未开放";
        break;
    case GATE_BELL:
        if(i==7)return KY50_LCD_RST_K13?"正在呼叫":"门铃";
        if(i==8)return KY50_LCD_RST_K13?"请稍候":"";
        if(i==10)return KY50_LCD_RST_K13?"可视对讲":"暂未开放";
        if(i==13&&!KY50_LCD_RST_K13)return "返回首页";
        break;
    case GATE_NET:
        if(i==9)return "ETH 设置";
        if(i==14)return "Wi-Fi 连接";
        if(i==19&&KY50_LCD_RST_K13)return "可视对讲";
        if(i==20)return "";
        if(i==47)return "KY50";
        break;
    case GATE_SYSTEM: if(i==22)return "简体中文";break;
    case GATE_SHIFT:
        if(i==20)return "下午上班";
        if(i==25)return "下午下班";
        if(i==21||i==26)return "--";
        break;
    case GATE_TIME:
        if(i==30)return "时间";
        if(i==15)return "GMT+8";
        if(i==22)return "当前时间";
        if(i==31)return "--:--:--";
        break;
    case GATE_INFO:
        if(i==9)return "KY50";
        if(i==11)return "处理器";
        if(i==12)return "CV1842HP";
        if(i==14)return "屏幕尺寸";
        if(i==18)return "晴屿 V2-01";
        break;
    default:break;
    }
    return NULL;
}

static void stats(const AccessSnapshot *view)
{
    const unsigned types[]={CREDENTIAL_FACE,CREDENTIAL_PALM,CREDENTIAL_CARD,CREDENTIAL_PASSWORD,CREDENTIAL_FINGER};
    int counts[7]={view->count};
    for(int i=0;i<view->count;i++){
        counts[1]+=!!view->users[i].is_admin;
        for(int j=0;j<5;j++)counts[j+2]+=!!(view->users[i].registered&types[j]);
    }
    for(int i=0;i<7;i++){
        O *value=qy_node(9+3*i);
        if(!view->ready)lv_label_set_text(value,"--");
        else if(!i)lv_label_set_text_fmt(value,"%d / %d",counts[i],APP_MAX_USERS);
        else lv_label_set_text_fmt(value,"%d",counts[i]);
    }
}

static void info(void)
{
    unsigned version=upgrade_current_version();
    char fw[24]="--";
    if(version)snprintf(fw,sizeof fw,"V%u",version);
    O *row=theme_box(qy_node(5),24,382,432,76,CARD,255,20);
    O *t=theme_text(row,"固件版本",19,38-ky_23.line_height/2,112,&ky_23,TEXT);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
    t=theme_text(row,fw,223,38-ky_18.line_height/2,190,&ky_18,MUTED);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_RIGHT,0);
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
    theme_heading(u.root,"开门延时",nav,UI_DOOR);
    theme_text(u.root,"开门继电器保持时间",24,120,432,&ky_18,MUTED);
    O *card=theme_box(u.root,24,166,432,188,CARD,255,20);
    u.delay=theme_text(card,"--",100,54,232,&ky_31,TEXT);
    theme_text(card,"可设置 1 至 60 秒",0,133,432,&ky_18,MUTED);
    for(int i=0;i<2;i++){
        O *b=theme_button(card,20+i*316,32,76,82,change_delay,i?1:-1);
        theme_text(b,i?"+":"-",0,20,76,&ky_31,PRIMARY);
    }
    u.feedback=theme_text(u.root,"",24,396,432,&ky_18,MUTED);
    u.save=theme_button(u.root,24,750,432,76,change_delay,0);
    theme_primary(u.save);
    theme_text(u.save,"保存",0,22,432,&ky_23,0xffffff);
}

void v2_access(const AccessSnapshot *s)
{
    if(ui_current_page()==UI_DATA_CONFIRM){maintenance_update(&s->review);return;}
    if(gate_current()==GATE_COUNT)stats(s);
    if(u.users){
        if(s->ready)lv_label_set_text_fmt(u.users,"已登记 %d 人",s->count);
        else lv_label_set_text(u.users,"人员库未就绪");
    }
    if(u.result){
        int positive;
        const char *text=user_ui_result(s,&positive);
        lv_obj_set_hidden(u.result,!*text);
        lv_obj_set_style_bg_color(u.result,lv_color_hex(positive?0x006e60:0xb33746),0);
        lv_obj_set_height(u.result_text,ky50_font_24.line_height*(strchr(text,'\n')?2:1));
        lv_label_set_text(u.result_text,text);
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
    gate_page_t p=gate_current();
    if(p==GATE_HOME && camera!=u.camera_state){
        u.camera_state=camera;
        qy_video_ready(camera>0);
    }
    if(p==GATE_HOME||p==GATE_STANDBY){
        int wired=ethernet>0,wifi=wlan_ui_online();
        if(wired!=u.ethernet || wifi!=u.wifi){
            u.ethernet=wired;
            u.wifi=wifi;
            qy_network(wired,wifi);
        }
    } else if(p!=GATE_TIME && p!=GATE_BELL)return;
    if(u.updated==now)return;
    u.updated=now;
    time_t local=now+8*3600;
    struct tm t;
    static const char *const days[]={"日","一","二","三","四","五","六"};
    char day[64]="--",stamp[24]="--:--";
    int valid=now>=1704067200&&gmtime_r(&local,&t)!=NULL;
    if(valid){
        strftime(stamp,sizeof stamp,p==GATE_TIME?"%H:%M:%S":"%H:%M",&t);
        if(p==GATE_TIME)strftime(day,sizeof day,"%Y-%m-%d",&t);
        else snprintf(day,sizeof day,"%d月%d日  星期%s",t.tm_mon+1,t.tm_mday,days[t.tm_wday]);
    }
    if(p==GATE_TIME){
        lv_label_set_text(u.date_value,day);
        lv_label_set_text(u.time_value,stamp);
    }else if(p==GATE_BELL)lv_label_set_text_fmt(qy_node(11),"KY50    %s",stamp);
    else if(valid)gate_set_time(t.tm_hour,t.tm_min,t.tm_sec,day);
    else qy_clear_time();
}

void v2_frame(uint32_t age)
{
    if(age<u.boot_floor)return;
    u.boot_floor=age;
    qy_boot_frame(age);
}
int v2_writing(void){return u.waiting;}
void v2_tick(void)
{
    if(u.notice && lv_tick_elaps(u.toast_start)>=1600)lv_obj_set_hidden(u.notice,true);
    if(ui_current_page()==UI_HISTORY)history_tick();
}

int v2_build(O *root,enum ui_page page,enum ui_page previous,time_t now,int feature)
{
    memset(&u,0,sizeof u);
    u.root=root;u.camera_state=u.ethernet=u.wifi=-1;u.updated=-1;
    /* Full device editors keep the original data model, lifetime and hardware
     * cleanup. ui_theme supplies the same palette, navigation and icons. */
    if(page==UI_DELAY)delay_editor();
    else if(page==UI_DATA_CONFIRM)maintenance_open(feature);
    else if(page==UI_HISTORY){
        theme_heading(root,"通行记录",nav,previous==UI_ATTENDANCE?previous:UI_QUERY);
        history_open(root,now);
    }else{
        if(page==UI_INPUT||page==UI_DEPARTMENT||page==UI_USERS||page==UI_PARAMETERS||page==UI_FACTORY)return 0;
        const struct route *route=NULL;
        for(size_t i=0;i<sizeof routes/sizeof routes[0];i++)
            if(routes[i].page==page){route=&routes[i];break;}
        if(!route)return 0;
        u.back=route->back;
        if((page==UI_INFO&&previous==UI_ADVANCED)||(page==UI_DOWNLOAD&&previous==UI_ATTENDANCE))u.back=previous;
        const gate_options_t opts={.event=action,.text=caption};
        O *body=qy_page(root,route->layout,&opts);
        if(!body)return 0;
        switch(page){
        case UI_HOME:
            u.result=theme_box(body,38,620,404,82,ONLINE,237,21);
            u.result_text=theme_text(u.result,"",12,8,380,&ky50_font_24,0xffffff);
            lv_label_set_long_mode(u.result_text,LV_LABEL_LONG_MODE_DOTS);
            lv_obj_center(u.result_text);
            break;
        case UI_STANDBY:lv_label_set_text(qy_node(0),"KY50");break;
        case UI_MENU:u.users=qy_node(7);lv_obj_set_width(u.users,220);break;
        case UI_LIGHT:light_page_open();break;

        case UI_NET:
            /* Reuse the three network slots for the actual editors. */
            lv_obj_set_width(qy_node(19),200);
            for(int y=94;y<=170;y+=76)theme_icon(qy_node(5),qy_image(QY_RIGHT),426,y,MUTED);
            break;
        case UI_TIME:
            gate_switch("set:0:1",true);
            u.date_value=qy_node(26);u.time_value=qy_node(31);
            lv_obj_set_x(u.time_value,266);lv_obj_set_width(u.time_value,139);
            break;
        case UI_DOOR:
            {
                O *b=theme_button(qy_node(5),24,890,432,76,nav,UI_GROUP_LIST);
                O *label=theme_text(b,"门禁时段",18,37-ky_23.line_height/2,112,&ky_23,TEXT);
                lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
                theme_icon(b,qy_image(QY_RIGHT),402,38,MUTED);
            }
            u.delay=qy_node(15);
            lv_obj_set_x(u.delay,310);lv_obj_set_width(u.delay,95);
            break;
        case UI_INFO:info();break;
        default:break;
        }
    }
    v2_access(ui_access_state());
    return 1;
}
