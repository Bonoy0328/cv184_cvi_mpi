#include "ky50_features.h"
#include "ui.h"
#include "settings.h"
#if KY50_UI_VERSION == 2
#include "ui_v2/screens.h"
#endif
#include "lvgl.h"
#include "user_ui.h"
#include "ui_theme.h"
#include "eth_ui.h"
#include "sip_ui.h"
#include "wlan.h"
#include "wlan_ui.h"
#include "factory_wifi.h"
#include "ports_ui.h"
#include "upgrade_ui.h"
#include "hand_overlay.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static lv_obj_t *link_icon, *date_label, *loading[3];
static lv_obj_t *license_panel,*license_title,*license_button,*license_caption;
static enum license_state license_status;
static int ignore_touch;
static uint64_t last_activity, boot_start;
static time_t last_second;
static int last_eth=-1;
static int last_cam;
static time_t last_clock;
static lv_display_t *display;
static lv_indev_t *pointer;
static uint32_t *framebuffer, *drawbuf;
static lv_obj_t *root, *link_label, *clock_label, *camera_label, *toast, *touch_label;
static lv_timer_t *toast_timer;
static lv_obj_t *factory_label, *source_label, *calibration_label, *calibration_progress;
static char calibration_text[192];
static int calibration_count=-1;
static lv_obj_t *light_buttons[2], *light_titles[2], *light_labels[2];
static int light_states[2]={-1,-1};
static lv_obj_t *recognition_label;
static lv_obj_t *angle_panel,*angle_values[3];
static AccessSnapshot access_view;
static PalmParameters parameter_draft;
static FaceParameters face_parameter_draft;
static AppParameters app_parameter_draft;
static lv_obj_t *parameter_value[3],*parameter_controls[6],*parameter_save,*parameter_message;
static lv_obj_t *parameter_cards[3],*parameter_title[3],*parameter_hint[3],*parameter_save_label,*parameter_page_label,*parameter_pages[2];
static int parameter_loaded[3],parameter_waiting[3],parameter_dirty[3],parameter_page;
static unsigned parameter_sequence[3];
static enum ui_action pending_action;
static lv_obj_t *rtsp_button,*rtsp_title;
static int rtsp_state;
#define FACTORY_PROMPT "请选择测试项目\n按下外接开门按键会触发继电器"
static char factory_text[160]=FACTORY_PROMPT,source_name[8]="RGB";
static unsigned screen_color;
static const uint32_t test_colors[]={0xff0000,0x00ff00,0x0000ff,0xffffff,0x000000,0x808080};
static enum ui_page page;
static unsigned generation;
static DisplayLight light=DISPLAY_LIGHT_DEFAULTS;
static const char *light_dir;
static int sleeping,lcd_level=255;
static int (*set_lcd)(int),(*set_white)(int);

void ui_light_init(const char *dir,int (*backlight)(int),int (*white)(int))
{
    light_dir=dir;set_lcd=backlight;set_white=white;sleeping=0;lcd_level=255;
    if(light_load(dir,&light))fprintf(stderr,"LIGHT invalid configuration, using defaults\n");
    printf("LIGHT config return=%d saver=%d sleep_min=%d lcd=%d auto=%d white=%d sensitivity=%d\n",
           light.back_s,light.saver_s,light.sleep_min,light.lcd,light.automatic,light.white,light.sensitivity);
}
const DisplayLight *ui_light_config(void){return &light;}
int ui_light_asleep(void){return sleeping;}
int ui_light_preview(int level)
{
    if(level==lcd_level)return 0;
    if(set_lcd && set_lcd(level)){
        lcd_level=255;
        fprintf(stderr,"LIGHT cannot apply level %d, using full backlight\n",level);
        return -1;
    }
    lcd_level=level;
    return 0;
}
int ui_light_commit(const DisplayLight *s)
{
    if(!light_valid(s)||!light_dir)return -1;
    if(s->lcd!=light.lcd && ui_light_preview(s->lcd))return -1;
    if(light_save(light_dir,s)){
        ui_light_preview(light.lcd);
        return -1;
    }
    light=*s;
    return 0;
}
static int px,py,pressed,link_state=-2,camera_state=-1;
static const char *names[]={"用户管理","数据管理","信息查询","U盘功能","门禁设置","考勤设置","通讯设置","高级设置"};
static const lv_image_dsc_t *const icons[]={
    &art_tile_users,&art_tile_data,&art_tile_query,&art_tile_usb,
    &art_tile_door,&art_tile_attendance,&art_tile_network,&art_tile_settings
};

static uint32_t tick(void) { return (uint32_t)ui_monotonic_ms(); }
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p)
{
    int w=a->x2-a->x1+1;
    for (int y=a->y1;y<=a->y2;y++)
        memcpy(framebuffer+(size_t)y*UI_WIDTH+a->x1,p+(size_t)(y-a->y1)*w*4,(size_t)w*4);
    if(lv_display_flush_is_last(d)) ++generation;
    lv_display_flush_ready(d);
}
static void read_pointer(lv_indev_t *in,lv_indev_data_t *d)
{
    (void)in; d->point.x=px; d->point.y=py;
    d->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
static void nav(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(id==100) ui_show(UI_USERS,0);
    else if(id==107) ui_show(UI_ADVANCED,0);
    else if(id>=100) ui_show(UI_FEATURE,id-100);
    else ui_show((enum ui_page)id,0);
}
static void topbar(void)
{
    if(page==UI_HOME) {
        theme_gradient(theme_box(root,0,0,480,146,0x050d18,255,0),0x050d18,181,0);
        theme_gradient(theme_box(root,0,657,480,197,0x030911,255,0),0x030911,0,224);
        /* Match the design's large time and compact date. Keep both colons
         * and all six digits in one run, centered on the same row as the date. */
        clock_label=theme_text(root,"",24,40-art_number.line_height/2,142,&art_number,TEXT);
        lv_obj_set_style_text_align(clock_label,LV_TEXT_ALIGN_LEFT,0);
        date_label=theme_text(root,"",174,40-art_date.line_height/2,210,&art_date,TEXT);
        lv_obj_set_style_text_align(date_label,LV_TEXT_ALIGN_LEFT,0);
        link_icon=theme_icon(root,&art_lan,404,39,TEXT);
        wlan_ui_badge(root,443,39,1);
        return;
    }
    int y=page==UI_STANDBY?36:27;
    if(page!=UI_STANDBY)theme_box(root,0,0,480,55,HEADER,255,0);
    link_icon=theme_icon(root,&art_lan,36,y,ONLINE);
    link_label=theme_text(root,"检测网线",58,y-14,180,&art_small,ONLINE);
    lv_obj_set_style_text_align(link_label,LV_TEXT_ALIGN_LEFT,0);
    if (page==UI_WIFI) {
        lv_obj_t *chip=theme_text(root,"RTL8189FTV",248,y-14,208,&ky50_font_20,MUTED);
        lv_obj_set_style_text_align(chip,LV_TEXT_ALIGN_RIGHT,0);
        return;
    }
    wlan_ui_badge(root,372,y,0);
}

static void heading(const char *title,enum ui_page back)
{
    theme_heading(root,title,nav,back);
}
static void rest_layer(void)
{
    lv_obj_t *bg=theme_icon(root,&art_rest,120,213,TEXT);
    lv_image_set_pivot(bg,0,0);
    lv_image_set_scale(bg,512);
}

static void boot_page(void)
{
    rest_layer();
    theme_icon(root,&art_boot_door,240,337,TEXT);
    lv_obj_t *brand=theme_text(root,"智能门禁",0,431,480,&art_brand,TEXT);
    lv_obj_set_style_text_letter_space(brand,6,0);
    for(int i=0;i<3;i++)loading[i]=theme_box(root,217+19*i,716,9,9,ACCENT,255,5);
    theme_text(root,"正在启动",0,742,480,&ky50_font_20,0xd8e6f6);
    boot_start=ui_monotonic_ms();
}

static void standby_page(void)
{
    rest_layer();
    if(KY50_UI_VERSION==1)topbar();
    clock_label=theme_text(root,"",0,237,480,&art_clock,0xf5faff);
    date_label=theme_text(root,"",0,378,480,&ky50_font_24,0xd8e6f6);
    theme_icon(root,&art_touch,168,754,0x94d7ff);
    theme_text(root,"轻触屏幕唤醒",194,739,142,&ky50_font_20,0xd8e6f6);
}

/* Palm, three face pages, then two application pages. */
static const struct {const char *title,*hint;int min,max,toggle;} parameter_rows[]={
    {"手掌检测阈值","范围 0.00-1.00，步长 0.01",0,100,0},
    {"识别相似度阈值","范围 0.00-1.00，步长 0.01",0,100,0},
    {"动态注册等级","范围 0-4，等级越高越严格",0,4,0},
    {"人脸检测阈值","范围 0.01-1.00，步长 0.01",1,100,0},
    {"人脸质量检测","关闭 / 开启",0,1,1},
    {"人脸质量阈值","范围 0.00-1.00，步长 0.01",0,100,0},
    {"RGB活体检测","仅控制RGB，红外单独设置",0,1,1},
    {"人脸活体阈值","范围 0.00-1.00，步长 0.01",0,100,0},
    {"人脸认证阈值","范围 -1.00-1.00，步长 0.01",-100,100,0},
    {"人脸过滤阈值","范围 -1.00-1.00，步长 0.01",-100,100,0},
    {"掌静脉离场帧数","连续未检测到，范围 1-100 帧",1,APP_MAX_LEAVE_FRAMES,0},
    {"人脸离场帧数","连续未检测到，范围 1-100 帧",1,APP_MAX_LEAVE_FRAMES,0},
    {"继电器开启秒数","识别成功后开启，范围 1-60 秒",1,APP_MAX_RELAY_SECONDS,0},
    {"匹配确认次数","范围 1-10 次",1,APP_MAX_MATCH_CONFIRMATIONS,0},
    {"成功冷却秒数","0 秒不额外等待",0,APP_MAX_SUCCESS_COOLDOWN_SECONDS,0},
    {"强活体检测","仅控制IR，可与RGB同时开启",0,1,1}
};
/* Each page contains controls saved by the same backend. */
static const struct { int kind,rows[3]; } parameter_pages_config[]={
#if KY50_ENABLE_PALM
    {0,{0,1,2}},
#endif
#if KY50_ENABLE_FACE
    {1,{3,4,5}}, {1,{6,7,8}}, {1,{9,-1,-1}},
#endif
#if KY50_ENABLE_PALM || KY50_ENABLE_FACE
    {2,{KY50_ENABLE_PALM?10:11,KY50_ENABLE_PALM&&KY50_ENABLE_FACE?11:12,
        KY50_ENABLE_PALM&&KY50_ENABLE_FACE?12:-1}},
    {2,{13,14,KY50_ENABLE_FACE?15:-1}},
#else
    {2,{12,13,14}},
#endif
};
#define PARAMETER_PAGE_COUNT ((int)(sizeof(parameter_pages_config)/sizeof(parameter_pages_config[0])))
static int parameter_kind(void){return parameter_pages_config[parameter_page].kind;}
static int *parameter_field(int row)
{
    int *fields[]={&parameter_draft.hand_threshold,&parameter_draft.auth_threshold,&parameter_draft.dynamic_level,
        &face_parameter_draft.detection_threshold,&face_parameter_draft.quality_enable,&face_parameter_draft.quality_threshold,
        &face_parameter_draft.liveness_enable,&face_parameter_draft.liveness_threshold,
        &face_parameter_draft.auth_threshold,&face_parameter_draft.filter_threshold,
        &app_parameter_draft.palm_leave_frames,&app_parameter_draft.face_leave_frames,&app_parameter_draft.relay_seconds,
        &app_parameter_draft.match_confirmations,&app_parameter_draft.success_cooldown_seconds,&app_parameter_draft.strong_liveness};
    return fields[row];
}
static void parameter_refresh(void)
{
    if(page!=UI_PARAMETERS||!parameter_message)return;
    int ready[]={access_view.parameters_ready,access_view.face_parameters_ready,access_view.app_parameters_ready};
    unsigned sequence[]={access_view.parameters_sequence,access_view.face_parameters_sequence,access_view.app_parameters_sequence};
    for(int k=0;k<3;k++) {
        if(parameter_waiting[k]&&sequence[k]!=parameter_sequence[k])parameter_waiting[k]=parameter_dirty[k]=0;
        if(!parameter_dirty[k]&&!parameter_waiting[k]&&ready[k]) {
            if(k==2)app_parameter_draft=access_view.app_parameters;
            else if(k)face_parameter_draft=access_view.face_parameters;else parameter_draft=access_view.parameters;
            parameter_loaded[k]=1;
        }
    }
    int kind=parameter_kind();
    int enabled=parameter_loaded[kind]&&ready[kind]&&!parameter_waiting[kind]&&!access_view.registering;
    for(int i=0;i<3;i++) {
        int row=parameter_pages_config[parameter_page].rows[i];
        lv_obj_set_hidden(parameter_cards[i],row<0);if(row<0)continue;
        int value=*parameter_field(row);
        lv_label_set_text(parameter_title[i],parameter_rows[row].title);
        lv_label_set_text(parameter_hint[i],parameter_rows[row].hint);
        lv_obj_set_style_text_font(parameter_value[i],parameter_rows[row].toggle?&ky50_font_24:&lv_font_montserrat_32,0);
        if(!parameter_loaded[kind])lv_label_set_text(parameter_value[i],"--");
        else if(parameter_rows[row].toggle)lv_label_set_text(parameter_value[i],value?"开启":"关闭");
        else if(row==2||row>=10)lv_label_set_text_fmt(parameter_value[i],"%d",value);
        else lv_label_set_text_fmt(parameter_value[i],"%s%d.%02d",value<0?"-":"",abs(value)/100,abs(value)%100);
        for(int k=0;k<2;k++)lv_obj_set_state(parameter_controls[2*i+k],LV_STATE_DISABLED,
            !enabled||(k?value>=parameter_rows[row].max:value<=parameter_rows[row].min));
    }
    lv_label_set_text_fmt(parameter_page_label,"%s %d/%d",kind==2?"应用":kind?"人脸":"掌静脉",parameter_page+1,PARAMETER_PAGE_COUNT);
    for(int k=0;k<2;k++)lv_obj_set_state(parameter_pages[k],LV_STATE_DISABLED,k?parameter_page==PARAMETER_PAGE_COUNT-1:parameter_page==0);
    lv_obj_set_state(parameter_save,LV_STATE_DISABLED,!enabled);
    lv_label_set_text(parameter_save_label,kind==2?"保存应用参数":kind?"保存人脸":"保存掌静脉");
    const char *message=kind==2?access_view.app_parameters_message:kind?access_view.face_parameters_message:access_view.parameters_message;
    lv_label_set_text(parameter_message,parameter_waiting[kind]?"正在保存，请稍候":
        parameter_dirty[kind]?"尚未保存":*message?message:"算法启动中，请稍候");
}
static void parameter_adjust(lv_event_t *e)
{
    int kind=parameter_kind();
    if(!parameter_loaded[kind]||parameter_waiting[kind]||access_view.registering)return;
    int id=(int)(intptr_t)lv_event_get_user_data(e),row=parameter_pages_config[parameter_page].rows[id/2];
    if(row<0)return;
    int *value=parameter_field(row),next=*value+(id%2?1:-1);
    if(next>=parameter_rows[row].min&&next<=parameter_rows[row].max){*value=next;parameter_dirty[kind]=1;}
    parameter_refresh();
}
static void parameter_turn(lv_event_t *e)
{
    int next=parameter_page+((intptr_t)lv_event_get_user_data(e)?1:-1);
    if(next>=0&&next<PARAMETER_PAGE_COUNT){parameter_page=next;parameter_refresh();}
}
static void parameter_submit(lv_event_t *e)
{
    (void)e;
    int kind=parameter_kind();
    if(!parameter_loaded[kind]||parameter_waiting[kind])return;
    AccessCommand c={.type=kind==2?ACCESS_APP_PARAMETERS:kind?ACCESS_FACE_PARAMETERS:ACCESS_PARAMETERS,
        .parameters=parameter_draft,.face_parameters=face_parameter_draft,.app_parameters=app_parameter_draft};
    parameter_sequence[kind]=kind==2?access_view.app_parameters_sequence:kind?access_view.face_parameters_sequence:access_view.parameters_sequence;
    if(access_submit(&c)){lv_label_set_text(parameter_message,"操作繁忙，请重试");return;}
    parameter_waiting[kind]=1;parameter_refresh();
}
static void parameters_page(void)
{
    heading(KY50_UI_VERSION==2?"生物识别":"参数设置",UI_ADVANCED);
    memset(parameter_loaded,0,sizeof(parameter_loaded));memset(parameter_waiting,0,sizeof(parameter_waiting));
    memset(parameter_dirty,0,sizeof(parameter_dirty));parameter_page=0;
    parameter_draft=(PalmParameters){0};face_parameter_draft=(FaceParameters){0};app_parameter_draft=(AppParameters){0};
    for(int i=0;i<3;i++) {
        int y=168+i*166;lv_obj_t *card=theme_box(root,24,y,432,152,CARD,240,16);
        parameter_cards[i]=card;parameter_title[i]=theme_text(card,"",16,12,400,&ky50_font_24,TEXT);
        for(int k=0;k<2;k++) {
            lv_obj_t *b=theme_button(card,k?326:24,52,82,58,parameter_adjust,2*i+k);
            parameter_controls[2*i+k]=b;
            theme_text(b,k?"+":"-",0,10,82,&lv_font_montserrat_32,ACCENT);
            lv_obj_set_style_bg_opa(b,80,LV_STATE_DISABLED);
        }
        parameter_value[i]=theme_text(card,"--",120,62,192,&lv_font_montserrat_32,TEXT);
        parameter_hint[i]=theme_text(card,"",8,120,416,&ky50_font_20,MUTED);
    }
    parameter_message=theme_text(root,"",24,682,432,&ky50_font_20,ACCENT);
    for(int k=0;k<2;k++) {
        parameter_pages[k]=theme_button(root,k?328:24,716,128,46,parameter_turn,k);
        theme_text(parameter_pages[k],k?"下一页":"上一页",0,8,128,&ky50_font_20,TEXT);
    }
    parameter_page_label=theme_text(root,"",152,724,176,&ky50_font_20,MUTED);
    parameter_save=theme_button(root,24,774,208,64,parameter_submit,0);
    theme_primary(parameter_save);
    parameter_save_label=theme_text(parameter_save,"",0,18,208,&ky50_font_24,TEXT);
    lv_obj_t *back=theme_button(root,248,774,208,64,nav,UI_ADVANCED);
    theme_text(back,"返回",0,18,208,&ky50_font_24,TEXT);
    parameter_refresh();
}
static void request_license(lv_event_t *event)
{
    (void)event;
    if(page==UI_HOME && !pending_action && license_status!=LICENSE_REQUESTING &&
       license_status!=LICENSE_VERIFIED && license_status!=LICENSE_HIDDEN)
        pending_action=UI_ACTION_AUTHORIZE;
}

static void show_license(void)
{
    if(!KY50_DEVICE_LICENSE || page!=UI_HOME)return;
    if(license_status==LICENSE_HIDDEN) {
        if(license_panel)lv_obj_set_hidden(license_panel,true);
        return;
    }
    if(!license_panel) {
        license_panel=theme_box(root,72,474,336,152,HEADER,238,20);
        lv_obj_set_style_border_width(license_panel,1,0);
        lv_obj_set_style_border_color(license_panel,lv_color_hex(LINE),0);
        license_title=theme_text(license_panel,"",16,18,302,&ky50_font_24,TEXT);
        license_button=theme_button(license_panel,22,67,290,62,request_license,0);
        theme_primary(license_button);
        license_caption=theme_text(license_button,"",4,15,280,&ky50_font_20,TEXT);
    }
    lv_obj_set_hidden(license_panel,false);
    int verified=license_status==LICENSE_VERIFIED;
    lv_label_set_text(license_title,verified?"设备已授权":"设备未授权");
    lv_obj_set_state(license_button,LV_STATE_DISABLED,verified||license_status==LICENSE_REQUESTING);
    const char *caption="请求设备授权";
    switch(license_status) {
    case LICENSE_NO_NETWORK: caption="请连接网线或 Wi-Fi 后重试";break;
    case LICENSE_REQUESTING: caption="正在申请授权";break;
    case LICENSE_FAILED: caption="授权失败，点击重试";break;
    case LICENSE_TIMEOUT: caption="授权超时，点击重试";break;
    case LICENSE_VERIFIED: caption="正在重启应用";break;
    default: break;
    }
    lv_label_set_text(license_caption,caption);
}

void ui_license_update(enum license_state state)
{
    if(!KY50_DEVICE_LICENSE || state==license_status)return;
    license_status=state;
    show_license();
}

static void hide_toast(lv_timer_t *timer)
{
    (void)timer; if(toast) lv_obj_set_hidden(toast,true); toast_timer=NULL;
}
static void bell(lv_event_t *e)
{
    (void)e;
    if(KY50_LCD_RST_K13){ui_show(UI_BELL,0);return;}
    if(!toast) {
        toast=theme_text(root,"",112,642,256,&ky50_font_20,TEXT);
        lv_obj_set_style_bg_color(toast,lv_color_hex(HEADER),0);
        lv_obj_set_style_bg_opa(toast,230,0);
        lv_obj_set_style_pad_all(toast,12,0);
        lv_obj_set_style_radius(toast,12,0);
    }
    lv_label_set_text(toast,"门铃暂未实现");
    lv_obj_set_hidden(toast,false);
    if(toast_timer) lv_timer_delete(toast_timer);
    toast_timer=lv_timer_create(hide_toast,1500,NULL); lv_timer_set_repeat_count(toast_timer,1);
}
void ui_factory_status(const char *text)
{
    snprintf(factory_text,sizeof(factory_text),"%s",text);
    if(factory_label) lv_label_set_text(factory_label,factory_text);
    if(page==UI_HOME && toast) lv_label_set_text(toast,text);
}
void ui_face_ir_calibration_status(const FaceIrCalibrationStatus *state)
{
    if(!state||!calibration_label||!calibration_progress)return;
    if(strcmp(calibration_text,state->message)) {
        snprintf(calibration_text,sizeof(calibration_text),"%s",state->message);
        lv_label_set_text(calibration_label,calibration_text);++generation;
    }
    if(calibration_count!=state->count) {
        calibration_count=state->count;
        lv_label_set_text_fmt(calibration_progress,"有效配对：%d / %d",state->count,FACE_IR_CALIBRATION_FRAMES);++generation;
    }
}
void ui_factory_lights(int white,int infrared)
{
    light_states[0]=white;light_states[1]=infrared;
    for(int i=0;i<2;i++) {
        if(!light_labels[i]) continue;
        int state=light_states[i];
        lv_label_set_text_fmt(light_titles[i],"%s%s",state>0?"关闭":"开启",i?"红外灯":"白光灯");
        lv_label_set_text(light_labels[i],state<0?"设备不可用":state?"当前：开启":"当前：关闭");
        lv_obj_set_style_text_color(light_labels[i],lv_color_hex(state>0?ACCENT:MUTED),0);
        lv_obj_set_style_border_color(light_buttons[i],lv_color_hex(state>0?ACCENT:LINE),0);
    }
}
void ui_factory_rtsp(int state)
{
    rtsp_state=state;
    if(!rtsp_button)return;
    lv_label_set_text(rtsp_title,state==2?"关闭RTSP":state==1?"正在开启":state==3?"正在关闭":"开启RTSP");
    lv_obj_set_state(rtsp_button,LV_STATE_DISABLED,state==1||state==3);
    lv_obj_set_style_border_color(rtsp_button,lv_color_hex(state==2?ACCENT:LINE),0);
}
void ui_set_source(const char *name)
{
    snprintf(source_name,sizeof(source_name),"%s",name);
    if(source_label) lv_label_set_text_fmt(source_label,page==UI_FACTORY?"显示 %s":"当前显示：%s",source_name);
}
static uint64_t tts_pressed;
uint64_t ui_tts_request_ms(void) { return tts_pressed; }
void ui_tts_request(int stop)
{
    if(page!=UI_TTS||pending_action)return;
    if(!stop)tts_pressed=ui_monotonic_ms();
    pending_action=stop?UI_ACTION_TTS_STOP:UI_ACTION_TTS;
    ui_tts_state(stop?TTS_STOPPING:TTS_SYNTH);
}
enum ui_action ui_take_action(void)
{
    enum ui_action a=pending_action;pending_action=UI_ACTION_NONE;return a;
}
static lv_obj_t *io_fields[IO_FIELDS], *formats[2];
static int wg34;
void ui_io_result(enum io_field field, const char *text)
{
    if((unsigned)field>=IO_FIELDS)return;
    if(page==UI_FACTORY && (field==IO_WIFI || field==IO_ETH))ui_factory_status(text);
    /* Only the active page has labels. TX and RX can complete in the same poll. */
    lv_obj_t *o=io_fields[field];
    if(o && strcmp(lv_label_get_text(o),text)) {
        lv_label_set_text(o,text);
        int error=!strcmp(text,"不可用") || (field==IO_BELL &&
                  (!strcmp(text,"设备占用") || !strcmp(text,"输出失败")));
        lv_obj_set_style_text_color(o,lv_color_hex(!strcmp(text,"高电平")?ONLINE:
            error?ERROR_FG:ACCENT),0);
    }
}

static void select_format(int index)
{
    wg34=index;
    for(int i=0;i<2;i++) {
        theme_choice(formats[i],i==index);
    }
}

static void format_action(lv_event_t *e)
{
    select_format((int)(intptr_t)lv_event_get_user_data(e));
}

static void io_action(lv_event_t *e)
{
    enum ui_action action=(enum ui_action)(intptr_t)lv_event_get_user_data(e);
    if(pending_action)return;
    if(action==UI_ACTION_BELL)ui_factory_status("门铃输出  J19  12 脚 BL+   14 脚 BL-");
    pending_action=action==UI_ACTION_WG26 && wg34 ? UI_ACTION_WG34 : action;
}

static lv_obj_t *call_title,*call_detail,*call_mic,*call_mic_label,*call_level,*call_end;
static void intercom_page(void)
{
    lv_obj_t *bar=theme_box(root,14,20,452,106,HEADER,234,22);
    theme_icon(bar,&art_bell,54,53,ACCENT);
    call_title=theme_text(bar,"正在呼叫",100,16,328,&ky50_font_24,TEXT);
    call_detail=theme_text(bar,"可视对讲",100,59,328,&ky50_font_20,MUTED);
    lv_obj_t *ctrl=theme_box(root,14,654,452,180,HEADER,239,22);
    call_mic=theme_button(ctrl,14,14,134,64,io_action,UI_ACTION_MUTE);
    call_mic_label=theme_text(call_mic,"静音",0,18,134,&ky50_font_20,TEXT);
    lv_obj_t *down=theme_button(ctrl,166,14,68,64,io_action,UI_ACTION_QUIETER);
    theme_text(down,"-",0,15,68,&ky50_font_24,TEXT);
    call_level=theme_text(ctrl,"音量 4",234,32,136,&ky50_font_20,TEXT);
    lv_obj_t *up=theme_button(ctrl,370,14,68,64,io_action,UI_ACTION_LOUDER);
    theme_text(up,"+",0,15,68,&ky50_font_24,TEXT);
    lv_obj_t *end=theme_button(ctrl,14,92,424,74,io_action,UI_ACTION_HANGUP);
    lv_obj_set_style_bg_color(end,lv_color_hex(0xcc3849),LV_PART_MAIN);
    call_end=theme_text(end,"取消呼叫",0,20,424,&ky50_font_24,0xffffff);
}

void ui_call_update(struct call_view v)
{
    if(page!=UI_BELL||!KY50_LCD_RST_K13)return;
    static const char *const title[]={
        "可视对讲","正在呼叫","等待接听","视频通话中","语音通话中","正在挂断",
        "通话结束","对方忙","对方拒绝","无人接听","网络连接失败","音视频异常",
        "对讲配置无效","对讲暂不可用","对讲已关闭"
    };
#if KY50_UI_VERSION == 2
    if(gate_current()==GATE_BELL){
        if(v.state!=CALL_ACTIVE && v.state!=CALL_AUDIO){
            lv_obj_t *label=qy_node(7);
            lv_obj_set_pos(label,16,405);lv_obj_set_width(label,448);
            lv_label_set_text(label,title[v.state]);
            lv_label_set_text(qy_node(8),v.state>=CALL_ENDED?"":"请稍候");
            lv_label_set_text(qy_node(10),v.state>=CALL_ENDED?"即将返回首页":
                v.state==CALL_RINGING?"正在等待室内响应":"可视对讲");
            lv_label_set_text(qy_node(13),v.state>=CALL_ENDED?"返回首页":"取消呼叫");
            return;
        }
        /* Change the presentation without leaving UI_BELL or redialling. */
        gate_destroy();
        intercom_page();
    }
#endif
    lv_label_set_text(call_title,title[v.state]);
    if(v.state==CALL_ACTIVE||v.state==CALL_AUDIO)
        lv_label_set_text_fmt(call_detail,"%02u:%02u   %s",v.seconds/60,v.seconds%60,v.muted?"麦克风已静音":"麦克风已开启");
    else lv_label_set_text(call_detail,v.state>=CALL_ENDED?"即将返回首页":"可视对讲");
    lv_label_set_text(call_mic_label,v.muted?"取消静音":"静音");
    theme_choice(call_mic,v.muted);
    lv_label_set_text_fmt(call_level,"音量 %d",v.level);
    lv_label_set_text(call_end,v.state>=CALL_ENDED?"返回":v.state<CALL_ACTIVE?"取消呼叫":"挂断");
}

static void rtc_test_page(void)
{
    static const struct {const char *title,*hint;enum ui_action action;} tests[]={
        {"RTC 走时测试","读取外置 RTC，检查走时",UI_ACTION_RTC},
        {"校准系统时间","通过网线或 Wi-Fi 获取北京时间",UI_ACTION_TIME_SYNC},
        {"校准 RTC","将系统时间写入外置 RTC",UI_ACTION_RTC_SET}
    };
    heading("",UI_FACTORY);
    theme_subtitle(root,"RTC测试");
    lv_obj_t *card=theme_box(root,24,166,432,152,LIST,255,20);
    theme_text(card,"测试结果",0,22,432,&ky50_font_20,MUTED);
    io_fields[IO_RTC]=theme_text(card,"请选择测试项目",8,68,416,&ky50_font_20,ACCENT);
    for(int i=0;i<3;i++) {
        lv_obj_t *b=theme_button(root,24,344+i*164,432,140,io_action,tests[i].action);
        theme_text(b,tests[i].title,0,29,430,&ky50_font_24,TEXT);
        theme_text(b,tests[i].hint,0,79,430,&ky50_font_20,MUTED);
    }
}

static void wiegand_test_page(void)
{
    heading("",UI_FACTORY);
    theme_subtitle(root,"韦根测试");
    lv_obj_t *card=theme_box(root,24,166,432,118,LIST,255,20);
    theme_text(card,"韦根电平",0,17,432,&ky50_font_20,MUTED);
    io_fields[IO_WG_LEVEL]=theme_text(card,"读取中",0,60,432,&ky50_font_24,ACCENT);

    lv_obj_t *rx=theme_button(root,24,304,432,128,io_action,UI_ACTION_WG_RX);
    theme_text(rx,"韦根输入",0,20,430,&ky50_font_24,TEXT);
    io_fields[IO_RX]=theme_text(rx,"等待输入",0,72,430,&ky50_font_20,ACCENT);

    theme_text(root,"韦根输出",24,468,432,&ky50_font_24,TEXT);
    for(int i=0;i<2;i++) {
        formats[i]=theme_button(root,24+i*224,524,208,84,format_action,i);
        theme_text(formats[i],i?"WG34":"WG26",0,25,206,&ky50_font_24,TEXT);
    }
    select_format(0);
    io_fields[IO_TX]=theme_text(root,"待发送",24,649,432,&ky50_font_20,ACCENT);
    lv_obj_t *send=theme_button(root,24,727,432,84,io_action,UI_ACTION_WG26);
    theme_primary(send);
    theme_text(send,"发送 12345",0,25,430,&ky50_font_24,TEXT);
}

static struct {
    lv_obj_t *switch_state,*level,*step[2],*result;
} tamper_ui;

void ui_tamper_update(enum tamper_stage stage,int level)
{
    if(page!=UI_TAMPER)return;
    static const char *const messages[]={
        [TAMPER_WAIT]="正在读取防拆开关",
        [TAMPER_RELEASE_FIRST]="请先松开 SW2，再开始测试",
        [TAMPER_PRESS]="请按下防拆开关 SW2",
        [TAMPER_RELEASE]="已检测到按下，请松开 SW2",
        [TAMPER_PASSED]="防拆输入测试通过",
        [TAMPER_BUSY]="GPIOA14 已被占用",
        [TAMPER_FAILED]="无法读取防拆开关"
    };
    int pressed=stage==TAMPER_RELEASE || stage==TAMPER_PASSED;
    int passed=stage==TAMPER_PASSED;
    int error=stage==TAMPER_BUSY || stage==TAMPER_FAILED;
    lv_label_set_text(tamper_ui.switch_state,level<0?"--":level?"已松开":"已按下");
    lv_label_set_text(tamper_ui.level,level<0?"--":level?"高电平  1":"低电平  0");
    lv_label_set_text(tamper_ui.result,messages[stage]);
    lv_obj_set_style_text_color(tamper_ui.result,lv_color_hex(error?ERROR_FG:passed?ONLINE:TEXT),0);
    for(int i=0;i<2;i++) {
        int done=i?passed:pressed;
        lv_label_set_text(tamper_ui.step[i],done?"已检测":error?"不可用":"等待");
        lv_obj_set_style_text_color(tamper_ui.step[i],lv_color_hex(done?ONLINE:MUTED),0);
    }
}

static void tamper_page(void)
{
    heading("",UI_FACTORY);
    theme_subtitle(root,"防拆报警测试");
    lv_obj_t *card=theme_box(root,24,166,432,170,LIST,255,20);
    theme_text(card,"防拆开关 SW2",12,29,200,&ky50_font_20,MUTED);
    theme_text(card,"GPIOA14",220,29,200,&ky50_font_20,MUTED);
    theme_box(card,215,28,1,112,LINE,255,0);
    tamper_ui.switch_state=theme_text(card,"",12,89,200,&ky50_font_24,ACCENT);
    tamper_ui.level=theme_text(card,"",220,89,200,&ky50_font_24,ACCENT);
    tamper_ui.result=theme_text(root,"",16,370,448,&ky50_font_24,TEXT);
    for(int i=0;i<2;i++) {
        card=theme_box(root,24+i*224,443,208,128,CARD,255,16);
        theme_text(card,i?"2  松开":"1  按下",0,19,206,&ky50_font_20,TEXT);
        tamper_ui.step[i]=theme_text(card,"",0,67,206,&ky50_font_24,MUTED);
    }
    theme_text(root,"报警继电器 K1 由开关直接控制",16,608,448,&ky50_font_20,MUTED);
    theme_text(root,"请听按下和松开时是否有动作声",16,648,448,&ky50_font_20,MUTED);
    lv_obj_t *reset=theme_button(root,24,727,432,84,io_action,UI_ACTION_TAMPER_RESET);
    theme_primary(reset);
    theme_text(reset,"重新测试",0,24,430,&ky50_font_24,TEXT);
    ui_tamper_update(TAMPER_WAIT,-1);
}

static struct {
    lv_obj_t *title, *detail, *values[4], *count, *ssid, *scan, *repeat, *caption;
    int busy;
} wifi;

static void wifi_action(lv_event_t *e)
{
    if (pending_action) return;
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    pending_action=wifi.busy?UI_ACTION_WIFI_STOP:(enum ui_action)id;
}

static void wifi_value(int row,const char *value,uint32_t color)
{
    lv_label_set_text(wifi.values[row],value);
    lv_obj_set_style_text_color(wifi.values[row],lv_color_hex(color),0);
}

void ui_wifi_update(const struct wifi_report *r)
{
    if (page!=UI_WIFI) return;
    const struct wifi_state *s=&r->state;
    char id[32], detail[96], title[80], count[96];
    int busy=r->phase==WIFI_RUNNING || r->phase==WIFI_STOPPING;
    wifi.busy=busy;
    lv_obj_set_state(wifi.scan,LV_STATE_DISABLED,busy);
    lv_obj_set_state(wifi.repeat,LV_STATE_DISABLED,r->phase==WIFI_STOPPING);
    lv_label_set_text(wifi.caption,busy?"停止测试":"连续探测");
    wifi_value(0,s->host?"已注册":"未注册",s->host?ONLINE:ERROR_FG);
    snprintf(id,sizeof(id),"%04X:%04X",s->vendor,s->device);
    wifi_value(1,s->present?(s->vendor?id:"已识别"):busy?"探测中":"未发现",
               s->present?ONLINE:busy?ACCENT:MUTED);
    wifi_value(2,s->bound?"已绑定":!s->loaded?"未加载":s->present?"已加载，未绑定":"已加载",
               s->bound?ONLINE:!s->loaded?ERROR_FG:ACCENT);
    wifi_value(3,s->wlan?"已就绪":"未就绪",s->wlan?ONLINE:MUTED);

    const char *summary="等待测试", *hint="扫描附近的 2.4 GHz 热点";
    const char *stats="热点数量    --       最强信号    --", *ssid="--";
    uint32_t color=ACCENT;
    if (r->phase==WIFI_STOPPING) {
        summary="正在停止"; hint="等待本轮测试结束";
    } else if (busy) {
        summary=s->wlan?"正在扫描热点":"正在检测无线模块";
        if (r->repeat) {
            snprintf(title,sizeof(title),"连续探测   %d / %d",r->attempt?r->attempt:1,WIFI_TEST_LIMIT);
            summary=title;
        }
        hint=s->wlan?"扫描完成后显示最强热点":"请观察 U15 的 CLK 和 CMD";
    } else if (r->phase==WIFI_FINISHED) {
        if (r->rc==-ECANCELED) {
            summary="测试已停止"; hint="可重新开始测试";
        } else if (r->rc) {
            color=ERROR_FG;
            summary=r->rc==-EBUSY?"测试通道忙":!r->attempt?"无法启动测试":!s->host?"SDIO1 主机未就绪":
                    !s->present?"未发现 SDIO 设备":!s->loaded?"无线驱动未加载":
                    !s->bound?"无线驱动未绑定":!s->wlan?"无线网卡未就绪":"热点扫描失败";
            if (r->attempt) snprintf(detail,sizeof(detail),"第 %d 次    返回码 %d",r->attempt,r->rc);
            else snprintf(detail,sizeof(detail),"返回码 %d",r->rc);
            hint=r->rc==-EBUSY?"请等待其他测试完成后重试":detail;
        } else if (!r->scan.count) {
            summary="未发现热点"; hint="请确认附近有 2.4 GHz 热点";
            stats="热点数量    0       最强信号    --";
        } else {
            summary="扫描成功"; hint="已发现附近的 2.4 GHz 热点"; color=ONLINE;
            snprintf(count,sizeof(count),"热点数量    %u       最强信号    %d dBm",r->scan.count,r->scan.dbm);
            stats=count;
            ssid=r->scan.ssid[0]?r->scan.ssid:"隐藏热点";
        }
    }
    lv_label_set_text(wifi.title,summary);
    lv_obj_set_style_text_color(wifi.title,lv_color_hex(color),0);
    lv_label_set_text(wifi.detail,hint);
    lv_label_set_text(wifi.count,stats);
    lv_label_set_text(wifi.ssid,ssid);
}

static void wifi_page(void)
{
    heading("",UI_FACTORY);
    theme_subtitle(root,"Wi-Fi 测试");
    lv_obj_t *card=theme_box(root,24,162,432,110,CARD,255,18);
    theme_gradient(card,LIST,255,255);
    wifi.title=theme_text(card,"读取中",10,17,412,&ky50_font_24,ACCENT);
    wifi.detail=theme_text(card,"",10,63,412,&ky50_font_20,TEXT);
    card=theme_box(root,24,290,432,240,LIST,255,16);
    static const char *labels[]={"SDIO1 主机","SDIO 设备","8189fs 驱动","wlan0 网卡"};
    for (int i=0;i<4;i++) {
        if (i) theme_box(card,20,60*i,392,1,LINE,155,0);
        lv_obj_t *key=theme_text(card,labels[i],20,60*i+16,172,&ky50_font_20,TEXT);
        lv_obj_set_style_text_align(key,LV_TEXT_ALIGN_LEFT,0);
        wifi.values[i]=theme_text(card,"--",192,60*i+16,220,&ky50_font_20,MUTED);
        lv_obj_set_style_text_align(wifi.values[i],LV_TEXT_ALIGN_RIGHT,0);
    }
    card=theme_box(root,24,548,432,104,LIST,255,16);
    wifi.count=theme_text(card,"",10,14,412,&ky50_font_20,TEXT);
    theme_text(card,"最强热点",12,60,96,&ky50_font_20,MUTED);
    wifi.ssid=theme_text(card,"--",115,60,297,&ky50_font_20,ACCENT);
    lv_obj_set_style_text_align(wifi.ssid,LV_TEXT_ALIGN_RIGHT,0);
    lv_label_set_long_mode(wifi.ssid,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(wifi.ssid,28);
    theme_text(root,"连续探测最多 30 次，发现设备后停止重扫",12,682,456,&ky50_font_20,MUTED);
    wifi.busy=0;
    wifi.scan=theme_button(root,24,742,208,76,wifi_action,UI_ACTION_WIFI);
    theme_primary(wifi.scan);
    theme_text(wifi.scan,"单次扫描",0,21,206,&ky50_font_24,TEXT);
    wifi.repeat=theme_button(root,248,742,208,76,wifi_action,UI_ACTION_WIFI_REPEAT);
    wifi.caption=theme_text(wifi.repeat,"连续探测",0,21,206,&ky50_font_24,TEXT);
}

/* The UI thread owns both the live settings and the player launch. The eight
 * output levels remain independent of the shared EQ, gain and limiter. */
enum { SPK_FILTER_OFF=9, SPK_FILTER_ON, SPK_DEFAULTS, SPK_ADVANCED, SPK_DN, SPK_SELECT, SPK_STRESS,
       SPK_EQ_OFF, SPK_EQ_ON, SPK_COMP_OFF, SPK_COMP_ON, SPK_PRESET,
       SPK_BAND, SPK_STEP=SPK_BAND+PLAY_BANDS };
enum { SPK_LOW, SPK_HIGH, SPK_GAIN, SPK_PEAK, SPK_CENTER, SPK_DB, SPK_Q, SPK_ROWS };
enum { SPK_BASIC_PAGE, SPK_FX_PAGE, SPK_TRACK_PAGE };
static const struct { const char *path,*name; } speaker_tracks[]={
    {"./spk/long.wav","默认"},
#define SPK_CLIP(file,label) {"./spk/" file,label},
#include "assets/spk/tracks.def"
#undef SPK_CLIP
};
enum { SPK_TRACKS=sizeof(speaker_tracks)/sizeof(*speaker_tracks) };
_Static_assert(SPK_TRACKS==19,"Check track grid when changing the prompt set");
static struct {
    struct playback_settings cfg;
    const char *dir;
    uint64_t save_at;
    int level,save_error,saved,advanced,band,track;
    unsigned stress_round;  /* zero outside a test; keep the manual selection intact */
    int stress_track;
    enum speaker_state state;
    lv_obj_t *level_key[8], *filter[2], *slider[SPK_ROWS], *value[SPK_ROWS], *step[2*SPK_ROWS];
    lv_obj_t *label[SPK_ROWS];
    lv_obj_t *reset,*stress,*play,*caption,*status,*source,*dn,*dn_label;
    lv_obj_t *more,*fx_switch[4],*band_key[PLAY_BANDS],*hz[PLAY_BANDS],*db[PLAY_BANDS];
} spk={.cfg=PLAYBACK_DEFAULTS,.level=4};
static struct {
    const char *name;
    int *value,min,max,step;
} spk_row[SPK_ROWS]={
    [SPK_LOW]={"低频截止",&spk.cfg.low_hz,PLAY_LOW_MIN,PLAY_LOW_MAX,PLAY_LOW_STEP},
    [SPK_HIGH]={"高频截止",&spk.cfg.high_hz,PLAY_HIGH_MIN,PLAY_HIGH_MAX,PLAY_HIGH_STEP},
    [SPK_GAIN]={"软件增益",&spk.cfg.gain_percent,1,PLAY_GAIN_MAX,1},
    [SPK_PEAK]={"限峰",&spk.cfg.peak_percent,1,PLAY_PEAK_MAX,1},
    [SPK_CENTER]={"中心频率",NULL,PLAY_HZ_MIN,PLAY_HZ_MAX,PLAY_HZ_STEP},
    [SPK_DB]={"频段增益",NULL,-PLAY_DB_MAX,PLAY_DB_MAX,1},
    [SPK_Q]={"Q 值",NULL,PLAY_Q_MIN,PLAY_Q_MAX,1}
};

static void speaker_band(int i)
{
    spk.band=i;
    struct playback_band *b=&spk.cfg.fx.band[i];
    spk_row[SPK_CENTER].value=&b->hz;
    spk_row[SPK_DB].value=&b->db;
    spk_row[SPK_Q].value=&b->q10;
}

static void speaker_band_text(int i)
{
    const struct playback_band *b=&spk.cfg.fx.band[i];
    lv_label_set_text_fmt(spk.hz[i],"%d",b->hz);
    lv_label_set_text_fmt(spk.db[i],b->db>0?"+%d dB":"%d dB",b->db);
}

int ui_speaker_level(void) { return spk.level; }
static int speaker_index(void) { return spk.stress_round?spk.stress_track:spk.track; }
const char *ui_speaker_track(void) { return speaker_tracks[speaker_index()].path; }
const struct playback_settings *ui_speaker_settings(void) { return &spk.cfg; }

void ui_speaker_init(const char *dir)
{
    spk.dir=dir;
    spk.saved=spk.save_error=0;
    spk.save_at=0;
    if(playback_load(dir,&spk.cfg))fprintf(stderr,"SPK invalid settings, using defaults\n");
    char fx[PLAY_FX_BYTES];
    playback_fx_format(fx,&spk.cfg.fx);
    printf("SPK init filter=%d gain=%d peak=%d low=%d high=%d fx=%s dnvqe=%d\n",spk.cfg.filter,
           spk.cfg.gain_percent,spk.cfg.peak_percent,spk.cfg.low_hz,spk.cfg.high_hz,fx,spk.cfg.dnvqe);
}

static void speaker_status(void)
{
    if(spk.advanced==SPK_BASIC_PAGE)
        lv_label_set_text_fmt(lv_obj_get_child(spk.source,0),"音频  %s  >",speaker_tracks[speaker_index()].name);
    if(spk.stress_round) {
        lv_label_set_text_fmt(spk.status,"第 %u 轮    正在播放  %d / %d",
                              spk.stress_round,spk.stress_track+1,SPK_TRACKS);
        lv_obj_set_style_text_color(spk.status,lv_color_hex(ACCENT),0);
        return;
    }
    int failed=spk.save_error || spk.state==SPK_FAILED;
    lv_label_set_text(spk.status,spk.save_error?"设置保存失败，仅本次有效":
        spk.state==SPK_FAILED?"播放失败，请重试":spk.state==SPK_PLAYING?"正在播放":
        spk.state==SPK_DONE?"播放完成":spk.save_at?"正在保存设置":
        spk.saved?"设置已保存":"调整后自动保存");
    lv_obj_set_style_text_color(spk.status,lv_color_hex(failed?ERROR_FG:
        spk.state==SPK_DONE||spk.saved?ONLINE:MUTED),0);
}

/* Coalesce slider changes, but flush on Play, navigation and shutdown. */
static void speaker_flush(void)
{
    if(!spk.save_at)return;
    spk.save_at=0;
    spk.save_error=spk.dir && playback_save(spk.dir,&spk.cfg);
    spk.saved=!spk.save_error;
    if(spk.save_error)fprintf(stderr,"SPK save failed\n");
    if(page==UI_SPEAKER)speaker_status();
}

static int speaker_locked(int i)
{
    return spk.state==SPK_PLAYING || (!spk.cfg.filter && (i==SPK_LOW||i==SPK_HIGH)) ||
           (i>=SPK_CENTER&&!spk.cfg.fx.eq);
}

static void speaker_value(int i)
{
    int v=*spk_row[i].value, locked=speaker_locked(i);
    lv_slider_set_value(spk.slider[i],v/spk_row[i].step,LV_ANIM_OFF);
    if(i==SPK_HIGH)lv_label_set_text_fmt(spk.value[i],"%d.%d kHz",v/1000,v%1000/100);
    else if(i==SPK_DB)lv_label_set_text_fmt(spk.value[i],v>0?"+%d dB":"%d dB",v);
    else if(i==SPK_Q)lv_label_set_text_fmt(spk.value[i],"%d.%d",v/10,v%10);
    else lv_label_set_text_fmt(spk.value[i],i==SPK_LOW||i==SPK_CENTER?"%d Hz":"%d%%",v);
    if(i==SPK_CENTER||i==SPK_DB)speaker_band_text(spk.band);
    lv_obj_set_style_text_color(spk.label[i],lv_color_hex(locked?MUTED:TEXT),0);
    lv_obj_set_style_text_color(spk.value[i],lv_color_hex(locked?MUTED:ACCENT),0);
    lv_obj_set_state(spk.slider[i],LV_STATE_DISABLED,locked);
    lv_obj_set_state(spk.step[2*i],LV_STATE_DISABLED,locked||v<=spk_row[i].min);
    lv_obj_set_state(spk.step[2*i+1],LV_STATE_DISABLED,locked||v>=spk_row[i].max);
}

void ui_speaker_state(enum speaker_state state)
{
    /* Only a successful player exit advances the test. Dispatch on the next
     * UI tick so Stop and navigation can still cancel the queued track. */
    if(state==SPK_DONE && spk.stress_round && page==UI_SPEAKER &&
       spk.advanced==SPK_BASIC_PAGE && !pending_action) {
        if(++spk.stress_track==SPK_TRACKS) {
            spk.stress_track=0;
            spk.stress_round++;
        }
        pending_action=UI_ACTION_SPEAKER;
        speaker_status();
        return;
    }
    int test_failed=state==SPK_FAILED && spk.stress_round;
    if(state!=SPK_PLAYING)spk.stress_round=0;
    spk.state=state;
    if(page!=UI_SPEAKER || spk.advanced==SPK_TRACK_PAGE)return;
    int busy=state==SPK_PLAYING;
    if(spk.advanced) {
        for(int i=0;i<4;i++) {
            theme_choice(spk.fx_switch[i],i%2==(i<2?spk.cfg.fx.eq:spk.cfg.fx.compress));
            lv_obj_set_state(spk.fx_switch[i],LV_STATE_DISABLED,busy);
        }
        for(int i=0;i<PLAY_BANDS;i++) {
            speaker_band_text(i);
            theme_choice(spk.band_key[i],spk.band==i);
            lv_obj_set_state(spk.band_key[i],LV_STATE_DISABLED,busy||!spk.cfg.fx.eq);
        }
        for(int i=SPK_CENTER;i<SPK_ROWS;i++)speaker_value(i);
    } else {
        lv_obj_t *label=lv_obj_get_child(spk.stress,0);
        lv_color_t color=lv_color_hex(spk.stress_round?ERROR_FG:ACCENT);
        lv_label_set_text(label,spk.stress_round?"停止测试":"压力测试");
        lv_obj_set_style_text_color(label,color,0);
        lv_obj_set_style_border_color(spk.stress,color,0);
        lv_obj_set_state(spk.stress,LV_STATE_DISABLED,busy&&!spk.stress_round);
        lv_obj_set_state(spk.play,LV_STATE_DISABLED,spk.stress_round!=0);
        lv_obj_set_state(spk.source,LV_STATE_DISABLED,busy);
        lv_obj_set_state(spk.dn,LV_STATE_DISABLED,busy);
        lv_label_set_text(spk.dn_label,spk.cfg.dnvqe?"DnVQE  开":"DnVQE  关");
        theme_choice(spk.dn,spk.cfg.dnvqe);
        theme_choice(spk.more,spk.cfg.fx.eq||spk.cfg.fx.compress);
        lv_obj_set_state(spk.more,LV_STATE_DISABLED,busy);
        for(int i=0;i<8;i++) {
            theme_choice(spk.level_key[i],i+1==spk.level);
            lv_obj_set_state(spk.level_key[i],LV_STATE_DISABLED,busy);
        }
        for(int i=0;i<2;i++) {
            theme_choice(spk.filter[i],i==spk.cfg.filter);
            lv_obj_set_state(spk.filter[i],LV_STATE_DISABLED,busy);
        }
        for(int i=0;i<SPK_CENTER;i++)speaker_value(i);
    }
    lv_obj_set_state(spk.reset,LV_STATE_DISABLED,busy);
    if(spk.advanced&&!busy)lv_label_set_text_fmt(spk.caption,"播放  %d 档",spk.level);
    else lv_label_set_text(spk.caption,busy&&!spk.stress_round?"停止":"播放");
    speaker_status();
    if(test_failed)lv_label_set_text_fmt(spk.status,"播放失败  %s",speaker_tracks[spk.stress_track].name);
}

static void speaker_changed(void)
{
    spk.state=SPK_IDLE;
    spk.saved=spk.save_error=0;
    spk.save_at=ui_monotonic_ms()+650;
    speaker_status();
}

static void speaker_slide(lv_event_t *e)
{
    if(spk.state==SPK_PLAYING || pending_action)return;
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(speaker_locked(i))return;
    *spk_row[i].value=lv_slider_get_value(spk.slider[i])*spk_row[i].step;
    speaker_changed();
    speaker_value(i);
}

static void speaker_action(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(spk.state==SPK_PLAYING) {
        if(id!=(spk.stress_round?SPK_STRESS:0))return;
        spk.stress_round=0;
        if(pending_action==UI_ACTION_SPEAKER) {
            pending_action=UI_ACTION_NONE;
            ui_speaker_state(SPK_IDLE);
        } else if(!pending_action)pending_action=UI_ACTION_SPEAKER_STOP;
        return;
    }
    if(pending_action)return;
    if(!id || id==SPK_STRESS) {
        speaker_flush();
        if(id==SPK_STRESS) {
            spk.stress_round=1;
            spk.stress_track=0;
        }
        pending_action=UI_ACTION_SPEAKER;
        ui_speaker_state(SPK_PLAYING);
        return;
    }
    if(id==SPK_ADVANCED){ui_show(UI_SPEAKER,SPK_FX_PAGE);return;}
    if(id==SPK_SELECT){ui_show(UI_SPEAKER,SPK_TRACK_PAGE);return;}
    if(id>=SPK_BAND && id<SPK_STEP)speaker_band(id-SPK_BAND);
    else if(id>=1 && id<=8)spk.level=id;
    else {
        if(id==SPK_DN)spk.cfg.dnvqe=!spk.cfg.dnvqe;
        else if(id==SPK_DEFAULTS)spk.cfg=(struct playback_settings)PLAYBACK_DEFAULTS;
        else if(id==SPK_PRESET) {
            const struct playback_band preset[]=SPEECH_BANDS;
            memcpy(spk.cfg.fx.band,preset,sizeof(preset));
            spk.cfg.fx.eq=1;
            speaker_band(0);
        } else if(id==SPK_EQ_ON||id==SPK_EQ_OFF)spk.cfg.fx.eq=id==SPK_EQ_ON;
        else if(id==SPK_COMP_ON||id==SPK_COMP_OFF)spk.cfg.fx.compress=id==SPK_COMP_ON;
        else if(id==SPK_FILTER_ON || id==SPK_FILTER_OFF) {
            if(spk.cfg.filter==id-SPK_FILTER_OFF)return;
            spk.cfg.filter=id-SPK_FILTER_OFF;
        } else {
            int k=id-SPK_STEP,i=k/2;
            if(k<0||i>=SPK_ROWS||speaker_locked(i))return;
            int next=*spk_row[i].value+(k%2?1:-1)*spk_row[i].step;
            if(next<spk_row[i].min || next>spk_row[i].max)return;
            *spk_row[i].value=next;
            speaker_changed();
            speaker_value(i);
            return;
        }
        speaker_changed();
    }
    ui_speaker_state(SPK_IDLE);
}

static lv_obj_t *speaker_button(lv_obj_t *p,int x,int y,int w,int h,const char *text,int id)
{
    lv_obj_t *b=theme_button(p,x,y,w,h,speaker_action,id);
    theme_text(b,text,0,(h-ky50_font_24.line_height)/2-1,w-2,&ky50_font_24,TEXT);
    return b;
}

static void speaker_select(lv_event_t *e)
{
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(pending_action || spk.state==SPK_PLAYING || (unsigned)i>=SPK_TRACKS)return;
    spk.track=i;
    ui_show(UI_SPEAKER,SPK_BASIC_PAGE);
}

static void speaker_tracks_page(int y)
{
    theme_subtitle(root,"选择播放音频");
    lv_obj_t *b=theme_button(root,24,y,432,60,speaker_select,0);
    theme_text(b,"默认音频  text2audio.wav",0,13,430,&ky50_font_24,TEXT);
    theme_choice(b,!spk.track);
    for(int lang=0;lang<2;lang++) {
        int top=y+76+lang*399;
        lv_obj_t *title=theme_text(root,lang?"英文":"中文",26,top,220,&ky50_font_24,TEXT);
        lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_LEFT,0);
        int first=lang?14:1,end=lang?SPK_TRACKS:14;
        for(int i=first;i<end;i++) {
            int j=i-first;
            b=theme_button(root,24+147*(j%3),top+41+70*(j/3),138,60,speaker_select,i);
            theme_text(b,speaker_tracks[i].name,0,13,136,&ky50_font_24,TEXT);
            theme_choice(b,spk.track==i);
        }
    }
}

static void speaker_adjust(lv_obj_t *card,int y,int i)
{
    spk.label[i]=theme_text(card,spk_row[i].name,22,y,200,&ky50_font_24,TEXT);
    lv_obj_set_style_text_align(spk.label[i],LV_TEXT_ALIGN_LEFT,0);
    spk.value[i]=theme_text(card,"",282,y,128,&ky50_font_24,ACCENT);
    lv_obj_set_style_text_align(spk.value[i],LV_TEXT_ALIGN_RIGHT,0);
    for(int j=0;j<2;j++) {
        int k=2*i+j;
        spk.step[k]=speaker_button(card,18+j*338,y+35,58,50,j?"+":"-",SPK_STEP+k);
        lv_obj_add_event_cb(spk.step[k],speaker_action,LV_EVENT_LONG_PRESSED_REPEAT,(void *)(intptr_t)(SPK_STEP+k));
    }
    lv_obj_t *slider=spk.slider[i]=lv_slider_create(card);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider,103,y+55);
    lv_obj_set_size(slider,226,10);
    lv_obj_set_ext_click_area(slider,21);
    lv_slider_set_range(slider,spk_row[i].min/spk_row[i].step,spk_row[i].max/spk_row[i].step);
    lv_obj_set_style_anim_duration(slider,0,0);
    lv_obj_set_style_opa(slider,140,LV_STATE_DISABLED);
    const lv_part_t parts[]={LV_PART_MAIN,LV_PART_INDICATOR,LV_PART_KNOB};
    for(int j=0;j<3;j++) {
        lv_obj_set_style_radius(slider,LV_RADIUS_CIRCLE,parts[j]);
        lv_obj_set_style_bg_color(slider,lv_color_hex(j?PRIMARY:LINE),parts[j]);
        lv_obj_set_style_bg_opa(slider,255,parts[j]);
    }
    lv_obj_set_style_pad_all(slider,9,LV_PART_KNOB);
    lv_obj_add_event_cb(slider,speaker_slide,LV_EVENT_VALUE_CHANGED,(void *)(intptr_t)i);
}

static void speaker_basic(int y)
{
    theme_icon(root,&art_speaker,44,y+17,ACCENT);
    lv_obj_t *title=theme_text(root,"播放音量",72,y,200,&ky50_font_24,TEXT);
    lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_LEFT,0);
    spk.more=speaker_button(root,270,y-3,186,44,"高级音效设置",SPK_ADVANCED);
    for(int i=0;i<8;i++) {
        char digit[]={(char)('1'+i),0};
        spk.level_key[i]=speaker_button(root,24+i*55,y+48,47,50,digit,i+1);
    }
    spk.source=speaker_button(root,24,y+107,244,48,"",SPK_SELECT);
    spk.dn=theme_button(root,278,y+107,178,48,speaker_action,SPK_DN);
    spk.dn_label=theme_text(spk.dn,"",0,(48-ky50_font_24.line_height)/2-1,176,&ky50_font_24,TEXT);
    lv_obj_t *card=theme_box(root,24,y+164,432,425,CARD,255,20);
    lv_obj_t *t=theme_text(card,"播放滤波器",22,13,166,&ky50_font_24,TEXT);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
    spk.filter[0]=speaker_button(card,222,6,92,46,"关",SPK_FILTER_OFF);
    spk.filter[1]=speaker_button(card,322,6,92,46,"开",SPK_FILTER_ON);
    for(int i=0;i<SPK_CENTER;i++) {
        theme_box(card,22,57+90*i,388,1,LINE,255,0);
        speaker_adjust(card,60+90*i,i);
    }
}

static void speaker_advanced(int y)
{
    speaker_band(spk.band);
    lv_obj_t *card=theme_box(root,24,y,432,141,CARD,255,20);
    for(int i=0;i<2;i++) {
        const char *name=i?(spk.cfg.dnvqe?"加强压缩":"动态压缩"):"五段均衡";
        lv_obj_t *label=theme_text(card,name,22,19+70*i,184,&ky50_font_24,TEXT);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
        for(int j=0;j<2;j++)
            spk.fx_switch[2*i+j]=speaker_button(card,222+100*j,10+70*i,92,50,
                                                 j?"开":"关",SPK_EQ_OFF+2*i+j);
    }
    theme_box(card,22,70,388,1,LINE,255,0);
    lv_obj_t *tip=theme_text(root,"选择频段  (Hz)",26,y+150,420,&ky50_font_20,MUTED);
    lv_obj_set_style_text_align(tip,LV_TEXT_ALIGN_LEFT,0);
    for(int i=0;i<PLAY_BANDS;i++) {
        lv_obj_t *b=theme_button(root,24+88*i,y+185,80,76,speaker_action,SPK_BAND+i);
        spk.band_key[i]=b;
        spk.hz[i]=theme_text(b,"",0,8,78,&ky50_font_20,TEXT);
        spk.db[i]=theme_text(b,"",0,39,78,&ky50_font_20,TEXT);
    }
    card=theme_box(root,24,y+274,432,315,CARD,255,20);
    for(int i=0;i<3;i++) {
        if(i)theme_box(card,22,6+100*i,388,1,LINE,255,0);
        speaker_adjust(card,13+100*i,SPK_CENTER+i);
    }
}

static void speaker_page(int advanced)
{
    spk.advanced=advanced;
    heading("",advanced?UI_SPEAKER:UI_FACTORY);
    int y=KY50_UI_VERSION==2?94:150;
    if(advanced==SPK_TRACK_PAGE){speaker_tracks_page(y);return;}
    theme_subtitle(root,advanced?"高级音效设置":"播放设置");
    if(advanced)speaker_advanced(y);
    else speaker_basic(y);
    spk.status=theme_text(root,"",24,KY50_UI_VERSION==2?702:742,432,&ky50_font_20,MUTED);
    int h=KY50_UI_VERSION==2?78:64,top=KY50_UI_VERSION==2?754:776;
    spk.reset=speaker_button(root,24,top,advanced?168:136,h,advanced?"推荐均衡":"恢复默认",
                             advanced?SPK_PRESET:SPK_DEFAULTS);
    if(!advanced)spk.stress=speaker_button(root,172,top,136,h,"",SPK_STRESS);
    spk.play=speaker_button(root,advanced?204:320,top,advanced?252:136,h,"",0);
    theme_primary(spk.play);
    spk.caption=lv_obj_get_child(spk.play,0);
    ui_speaker_state(spk.state==SPK_PLAYING?SPK_PLAYING:SPK_IDLE);
}
static struct {
    lv_obj_t *time,*status,*record,*play,*record_text,*play_text,*levels[8],*bars[16];
    enum mic_state state;
    unsigned duration;
    int level;
} mic;

int ui_mic_level(void) {return mic.level;}

void ui_mic_state(enum mic_state state,unsigned duration_ms,unsigned peak)
{
    if(page!=UI_MIC)return;
    int recording=state==MIC_RECORDING,playing=state==MIC_PLAYING;
    int busy=recording||playing;
    int has_clip=duration_ms&&!recording;
    static const char *const messages[]={
        [MIC_IDLE]="点击开始录音，最长 30 秒",
        [MIC_RECORDING]="正在录音，请对着麦克风说话",
        [MIC_READY]="录音完成，可以回放",
        [MIC_PLAYING]="正在回放",
        [MIC_DONE]="回放完成",
        [MIC_SHORT]="录音太短，请重新录音",
        [MIC_FAILED]="录音失败，请检查麦克风设备",
        [MIC_PLAY_FAILED]="回放失败，请重试",
        [MIC_BUSY]="音频设备忙，请稍后重试"
    };
    unsigned seconds=(duration_ms+(!recording&&duration_ms?999:0))/1000;
    lv_label_set_text_fmt(mic.time,"00:%02u",seconds);
    /* 3 dB steps make quiet speech visible without displaying raw PCM. */
    for(int i=0;i<16;i++) {
        unsigned threshold=(i%2?180u:128u)<<(i/2);
        uint32_t color=peak>=threshold?(i>=14?ERROR_FG:ONLINE):LINE;
        lv_obj_set_style_bg_color(mic.bars[i],lv_color_hex(color),0);
    }
    if(recording && mic.state==state) return;
    mic.state=state;
    mic.duration=duration_ms;
    lv_label_set_text(mic.status,messages[state]);
    lv_obj_set_style_text_color(mic.status,lv_color_hex(state>=MIC_SHORT?ERROR_FG:
        state==MIC_IDLE?MUTED:ONLINE),0);
    lv_label_set_text(mic.record_text,recording?"停止录音":has_clip?"重新录音":"开始录音");
    lv_label_set_text(mic.play_text,playing?"停止回放":"回放");
    lv_obj_set_state(mic.record,LV_STATE_DISABLED,playing);
    lv_obj_set_state(mic.play,LV_STATE_DISABLED,!has_clip);
    lv_obj_set_style_opa(mic.record,playing?100:255,0);
    lv_obj_set_style_opa(mic.play,has_clip?255:100,0);
    for(int i=0;i<8;i++) {
        int selected=i+1==mic.level;
        theme_choice(mic.levels[i],selected);
        lv_obj_set_state(mic.levels[i],LV_STATE_DISABLED,busy);
    }
}

static void mic_action(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(pending_action)return;
    if(id>0) {
        mic.level=id;
        ui_mic_state(mic.state,mic.duration,0);
    } else if(mic.state==MIC_RECORDING||mic.state==MIC_PLAYING)
        pending_action=UI_ACTION_MIC_STOP;
    else pending_action=id==0?UI_ACTION_MIC_RECORD:UI_ACTION_MIC_PLAY;
}

static void mic_page(void)
{
    heading("",UI_FACTORY);
    theme_subtitle(root,"MIC 测试");
    lv_obj_t *card=theme_box(root,24,161,432,226,LIST,255,20);
    theme_icon(card,&art_mic,44,44,ACCENT);
    theme_text(card,"录音时长",64,28,110,&ky50_font_24,TEXT);
    mic.time=theme_text(card,"",257,22,154,&art_number,TEXT);
    for(int i=0;i<16;i++)
        mic.bars[i]=theme_box(card,26+24*i,99,19,28,LINE,255,5);
    mic.status=theme_text(card,"",10,161,410,&ky50_font_20,MUTED);
    theme_text(root,"回放音量",24,413,432,&ky50_font_24,TEXT);
    for(int i=0;i<8;i++) {
        char digit[]={(char)('1'+i),0};
        mic.levels[i]=theme_button(root,24+(i%4)*111,467+(i/4)*80,99,68,mic_action,i+1);
        theme_text(mic.levels[i],digit,0,12,97,&art_number,TEXT);
    }
    mic.record=theme_button(root,24,656,208,88,mic_action,0);
    theme_primary(mic.record);
    mic.record_text=theme_text(mic.record,"",0,26,206,&ky50_font_24,TEXT);
    mic.play=theme_button(root,248,656,208,88,mic_action,-1);
    mic.play_text=theme_text(mic.play,"",0,26,206,&ky50_font_24,TEXT);
    theme_text(root,"返回或重新录音将清除本次录音",15,778,450,&ky50_font_20,MUTED);
    mic.level=4;
    ui_mic_state(MIC_IDLE,0,0);
}

static void factory_action(lv_event_t *e)
{
    enum ui_action action=(enum ui_action)(intptr_t)lv_event_get_user_data(e);
    if(!pending_action) {
        pending_action=action;
        ui_factory_status("正在处理，请稍候");
    }
}

static void factory_nav(lv_event_t *e)
{
    enum ui_page dest=(enum ui_page)(intptr_t)lv_event_get_user_data(e);
    if(dest==UI_SCREEN_TEST)screen_color=0;
    ui_show(dest,0);
}

/* Keep the original grid anchored at the top. J19 follows the last key row. */
enum { GRID_X=14, GRID_Y=188, GRID_W=144, GRID_H=56, GRID_DX=154, GRID_DY=65,
       GRID_ROWS=9, INPUT_Y=GRID_Y+(GRID_ROWS-1)*GRID_DY+GRID_H+14 };
#if KY50_UI_VERSION == 2
#define GRID_FONT (&ky_extra_16)
#else
#define GRID_FONT (&ky50_font_16)
#endif
static lv_obj_t *factory_key(int slot,const char *title,const lv_image_dsc_t *icon,
                             lv_event_cb_t cb,int id)
{
    int x=GRID_X+slot%3*GRID_DX,y=GRID_Y+slot/3*GRID_DY;
    lv_obj_t *b=theme_button(root,x,y,GRID_W,GRID_H,cb,id);
    int light=cb==factory_action && (id==UI_ACTION_WHITE_LIGHT||id==UI_ACTION_IR_LIGHT);
    int is_bell=cb==io_action && id==UI_ACTION_BELL;
    if(icon) {
        lv_obj_t *img=theme_icon(b,icon,20,27,ACCENT);
        lv_image_set_scale(img,20*256/icon->header.w);
    }
    int wireless=cb==factory_nav && id==UI_WIFI;
    if(wireless)wlan_icon(b,20,27,ACCENT);
    int left=icon||wireless?31:0;
    lv_obj_t *label=theme_text(b,title,left,light||is_bell?3:15,GRID_W-left-2,
                               GRID_FONT,TEXT);
    if(light) {
        int i=id==UI_ACTION_IR_LIGHT;
        light_buttons[i]=b;
        light_titles[i]=label;
        light_labels[i]=theme_text(b,"",left,27,GRID_W-left-2,GRID_FONT,MUTED);
    } else if(is_bell) {
        io_fields[IO_BELL]=theme_text(b,"输出 1 秒",left,27,GRID_W-left-2,GRID_FONT,MUTED);
    } else if(cb==factory_action && id==UI_ACTION_RTSP) {
        rtsp_button=b;
        rtsp_title=label;
    }
    return b;
}

static void factory_page(void)
{
#if KY50_UI_VERSION == 2
    heading("硬件自检",UI_ADVANCED);
    source_label=theme_text(root,"",260,32,138,&ky_18,ACCENT);
#else
    lv_obj_t *back=theme_button(root,6,56,66,60,nav,UI_ADVANCED);
    theme_clear_button(back);
    theme_icon(back,&art_back,33,30,TEXT);
    theme_text(root,"工厂测试",140,70,200,&ky50_font_24,TEXT);
    source_label=theme_text(root,"",348,74,118,GRID_FONT,ACCENT);
#endif
    lv_label_set_text_fmt(source_label,"显示 %s",source_name);
    lv_obj_t *status=theme_box(root,GRID_X,119,452,60,LIST,255,12);
    factory_label=theme_text(status,factory_text,0,0,436,&ky50_font_20,ONLINE);
    lv_obj_set_style_text_line_space(factory_label,0,0);
    lv_obj_set_style_max_height(factory_label,56,0);
    lv_label_set_long_mode(factory_label,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(factory_label);

    factory_key(0,"RGB显示",&art_camera,factory_action,UI_ACTION_RGB);
    factory_key(1,"IR显示",&art_camera,factory_action,UI_ACTION_IR);
    factory_key(2,"DVP显示",&art_camera,factory_action,UI_ACTION_DVP);
    factory_key(3,"屏幕测试",&art_display,factory_nav,UI_SCREEN_TEST);
    if(KY50_ENABLE_FACE)
        factory_key(4,"人脸双摄对齐",&art_focus,factory_action,UI_ACTION_FACE_IR_CALIBRATE);
    factory_key(5,"",&art_signal,factory_action,UI_ACTION_RTSP);
    ui_factory_rtsp(rtsp_state);

    factory_key(6,"",&art_light,factory_action,UI_ACTION_WHITE_LIGHT);
    factory_key(7,"",&art_light,factory_action,UI_ACTION_IR_LIGHT);
    ui_factory_lights(light_states[0],light_states[1]);
    factory_key(8,"防拆报警测试",&art_bell,factory_nav,UI_TAMPER);
    if(KY50_LCD_RST_K13) {
        factory_key(9,"SPK测试",&art_speaker,factory_nav,UI_SPEAKER);
        factory_key(10,"MIC测试",&art_mic,factory_nav,UI_MIC);
        factory_key(11,"TTS测试",&art_speaker,factory_nav,UI_TTS);
    }
    factory_key(12,"IC刷卡测试",&art_card,factory_action,UI_ACTION_IC);
    factory_key(13,"ID刷卡测试",&art_card,factory_action,UI_ACTION_ID);
    factory_key(14,"门铃测试",&art_bell,io_action,UI_ACTION_BELL);
    factory_key(15,"Wi-Fi测试",NULL,factory_nav,UI_WIFI);
    factory_key(16,"Wi-Fi 扫描",&art_signal,io_action,UI_ACTION_WIFI);
    factory_key(17,"以太网测试",&art_lan,io_action,UI_ACTION_ETH);
    factory_key(18,"继电器测试",&art_power,factory_action,UI_ACTION_RELAY);
    factory_key(19,"RTC测试",&art_tile_attendance,factory_nav,UI_RTC_TEST);
    factory_key(20,"韦根测试",&art_signal,factory_nav,UI_WIEGAND_TEST);
    factory_key(21,"RS485测试",&art_lan,factory_nav,UI_RS485);
    factory_key(22,"RS232测试",&art_lan,factory_nav,UI_RS232);
    factory_key(23,"串口1测试(J6)",&art_lan,factory_nav,UI_UART1);
    factory_key(24,"USB Host测试",&art_tile_usb,factory_nav,UI_USB_HOST);
#if KY50_UI_VERSION == 2
    factory_key(25,"背光亮度测试",&art_display,factory_nav,UI_BACKLIGHT_TEST);
    factory_key(26,"补光亮度测试",&art_light,factory_nav,UI_WHITE_TEST);
#endif

    static const char *names[]={"开门按键","门磁","消防输入"};
    for(int i=0;i<3;i++) {
        lv_obj_t *card=theme_box(root,GRID_X+i*GRID_DX,INPUT_Y,GRID_W,62,LIST,255,12);
        theme_text(card,names[i],0,5,GRID_W,GRID_FONT,MUTED);
        io_fields[IO_KEY+i]=theme_text(card,"读取中",0,32,GRID_W,GRID_FONT,ACCENT);
    }
}

static void next_color(lv_event_t *e)
{
    (void)e;
    if(++screen_color==sizeof(test_colors)/sizeof(test_colors[0])) {
        ui_show(UI_FACTORY,0);ui_factory_status("屏幕测试完成");
    } else lv_obj_set_style_bg_color(root,lv_color_hex(test_colors[screen_color]),0);
}
#if KY50_UI_VERSION == 2
void v2_cancel_call(void)
{
    pending_action=UI_ACTION_HANGUP;
}
#endif
void ui_palm_angles(const HandOverlay *hand)
{
    if(!KY50_ENABLE_PALM||!KY50_SHOW_PALM_ANGLES)return;
    /* Leave the header, recognition messages and bottom controls unobstructed. */
    int y=KY50_UI_VERSION==2 && page==UI_HOME?573:694;
    if(page==UI_PALM_ENROLL) {
        if(user_ui_enrollment_kind()==CREDENTIAL_FINGER)return;
        y=616;
    } else if(page==UI_FACE_IR_CALIBRATE)y=568;
    else if(page!=UI_HOME&&page!=UI_CAMERA_PREVIEW)return;
    if(!hand) {
        if(angle_panel)lv_obj_set_hidden(angle_panel,true);
        return;
    }
    if(!angle_panel) {
        static const char *const axes[]={"Pitch","Yaw","Roll"};
        const lv_font_t *font=&lv_font_montserrat_20;
        int top=(44-font->line_height)/2;
        angle_panel=theme_box(root,12,y,456,44,HEADER,210,12);
        for(int i=0;i<3;i++) {
            int x=152*i;
            if(i)theme_box(angle_panel,x,11,1,22,LINE,255,0);
            lv_obj_t *label=theme_text(angle_panel,axes[i],x+4,top,58,font,ACCENT);
            lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_RIGHT,0);
            angle_values[i]=theme_text(angle_panel,"",x+69,top,82,font,TEXT);
            lv_obj_set_style_text_align(angle_values[i],LV_TEXT_ALIGN_LEFT,0);
        }
    }
    const float degrees[]={hand->pitch,hand->yaw,hand->roll};
    for(int i=0;i<3;i++) {
        char text[20]="--";
        if(hand->angles_valid) {
            float d=degrees[i];
            snprintf(text,sizeof(text),"%.1f°",d>-0.05f&&d<0.05f?0.f:d);
        }
        if(strcmp(text,lv_label_get_text(angle_values[i])))lv_label_set_text(angle_values[i],text);
    }
    lv_obj_set_hidden(angle_panel,false);
}

static void home_result(void)
{
#if KY50_UI_VERSION == 2
    v2_access(&access_view);
#else
    if(recognition_label){
        int positive;
        const char *text=user_ui_result(&access_view,&positive);
        lv_label_set_text(recognition_label,text);
        lv_obj_set_hidden(recognition_label,!*text);
        lv_obj_set_style_text_color(recognition_label,lv_color_hex(positive?0x36ff70:0xffdf38),0);
    }
#endif
}
void ui_show(enum ui_page next,int feature)
{
    if(!KY50_ENABLE_FACE&&next==UI_FACE_IR_CALIBRATE)next=UI_FACTORY;
    if(!KY50_BIOMETRICS&&next==UI_PARAMETERS)next=UI_ADVANCED;
#if KY50_UI_VERSION == 2
    enum ui_page previous=page;
    if(page==UI_DATA_CONFIRM&&v2_writing())return;
    if(next==UI_FEATURE && feature==6)next=UI_NET;
#endif
    if(!upgrade_ui_leave())return;
    enum ui_page requested=next;
    next=user_ui_guard(next);
    if(page==UI_HOME&&next==UI_HOME&&requested!=UI_HOME){
        /* Leave the live camera and all home controls in place. */
        home_result();
        return;
    }
    if(page==UI_SPEAKER) {
        speaker_flush();
        if(next!=UI_SPEAKER) {
            /* main cancels any live child; discard a start not yet dispatched. */
            if(pending_action==UI_ACTION_SPEAKER)pending_action=UI_ACTION_NONE;
            spk.stress_round=0;
            spk.state=SPK_IDLE;
        }
    }
    user_ui_before_page(next);
    wlan_ui_leave();
    if(toast_timer) { lv_timer_delete(toast_timer);toast_timer=NULL; }
    if(next==UI_HOME)last_activity=ui_monotonic_ms();
#if KY50_UI_VERSION == 2
    if(page==UI_WHITE_TEST || page==UI_BACKLIGHT_TEST)light_test_leave(next);
    if(page==UI_LIGHT || sleeping){
        ui_light_preview(light.lcd);
        sleeping=0;
    }
    if(next==UI_MENU && page==UI_HOME)last_activity=ui_monotonic_ms();
#endif
    link_icon=date_label=NULL;
    angle_panel=NULL;
    license_panel=license_title=license_button=license_caption=NULL;
    link_label=clock_label=camera_label=toast=touch_label=factory_label=source_label=NULL;
    rtsp_button=rtsp_title=NULL;
    calibration_label=calibration_progress=NULL;calibration_text[0]=0;calibration_count=-1;
    memset(light_buttons,0,sizeof(light_buttons));
    memset(light_titles,0,sizeof(light_titles));
    memset(light_labels,0,sizeof(light_labels));
    memset(io_fields,0,sizeof(io_fields));
    if(page==UI_FACTORY && next!=page)
        snprintf(factory_text,sizeof(factory_text),"%s",FACTORY_PROMPT);
    recognition_label=parameter_message=parameter_save=NULL;
    lv_obj_remove_event_cb(root,next_color);
    lv_obj_clean(root);page=next;last_second=(time_t)-1;link_state=-2;camera_state=-1;
    lv_obj_set_clickable(root,false);
    int video=(KY50_LCD_RST_K13&&page==UI_BELL)||page==UI_HOME||page==UI_CAMERA_PREVIEW||page==UI_FACE_IR_CALIBRATE||page==UI_PALM_ENROLL;
    lv_obj_set_style_bg_color(root,lv_color_hex(BG),0);
    lv_obj_set_style_bg_opa(root,video?0:255,0);
#if KY50_UI_VERSION == 1
    if(KY50_LCD_RST_K13&&page==UI_BELL){intercom_page();return;}
#else
    if(v2_build(root,page,previous,last_clock,feature)) {
        if(page==UI_BOOT)boot_start=ui_monotonic_ms();
        if(page==UI_HOME)show_license();
        ui_update(last_eth,last_clock,last_cam);
        printf("UI page=%d V2\n",page);
        return;
    }
#endif
    if(page==UI_BOOT) {boot_page();printf("UI boot\n");return;}
    if(page==UI_STANDBY) {
        standby_page();ui_update(last_eth,last_clock,last_cam);
        printf("UI standby idle_ms=%llu\n",(unsigned long long)(ui_monotonic_ms()-last_activity));return;
    }
    if(page==UI_SCREEN_TEST) {
        lv_obj_set_style_bg_opa(root,255,0);
        lv_obj_set_style_bg_color(root,lv_color_hex(test_colors[screen_color]),0);
        lv_obj_set_clickable(root,true);
        lv_obj_add_event_cb(root,next_color,LV_EVENT_CLICKED,NULL);
        printf("UI page=%d solid_color=%u\n",page,screen_color);return;
    }
    if(page==UI_CAMERA_PREVIEW) {
        lv_obj_t *bar=theme_box(root,0,0,480,70,BG,170,0);
        lv_obj_t *back=theme_button(bar,12,8,64,54,nav,UI_FACTORY);
        theme_clear_button(back);theme_icon(back,&art_back,32,27,TEXT);
        source_label=theme_text(bar,"",92,22,360,&ky50_font_24,TEXT);
        lv_label_set_text_fmt(source_label,"当前显示：%s",source_name);
        camera_label=theme_text(root,"等待摄像头",40,390,400,&ky50_font_24,TEXT);
        return;
    }
    if(page==UI_FACE_IR_CALIBRATE) {
        lv_obj_t *bar=theme_box(root,0,0,480,130,BG,220,0);
        lv_obj_t *back=theme_button(bar,12,10,64,54,nav,UI_FACTORY);
        theme_clear_button(back);theme_icon(back,&art_back,32,27,TEXT);
        theme_text(bar,"人脸双摄对齐",92,23,360,&ky50_font_24,TEXT);
        theme_text(bar,"请保持一人在画面中，正对摄像头",24,84,432,&ky50_font_20,TEXT);
        lv_obj_t *bottom=theme_box(root,0,626,480,228,BG,220,0);
        calibration_progress=theme_text(bottom,"",24,16,432,&ky50_font_24,ACCENT);
        calibration_label=theme_text(bottom,"",24,65,432,&ky50_font_20,TEXT);
        theme_text(bottom,"保持常用距离，缓慢小幅移动\n完成后返回，参数自动保存",24,151,432,&ky50_font_20,MUTED);
        return;
    }
    if(KY50_UI_VERSION==1 && !video)theme_gradient(theme_box(root,0,0,480,854,0x132946,255,0),BG,255,255);
    if(KY50_UI_VERSION==1)topbar();
    ui_update(last_eth,last_clock,last_cam);
    if(user_ui_build(root,page)) {printf("UI page=%d users\n",page);return;}
    if(page==UI_HOME) {
        camera_label=theme_text(root,"等待摄像头",60,395,360,&ky50_font_24,TEXT);
        recognition_label=theme_text(root,"",24,116,432,&ky50_font_24,0x36ff70);
        lv_obj_set_style_bg_color(recognition_label,lv_color_hex(BG),0);
        lv_obj_set_style_bg_opa(recognition_label,190,0);
        lv_obj_set_style_pad_all(recognition_label,8,0);
        lv_obj_set_hidden(recognition_label,true);
        show_license();
        const lv_image_dsc_t *glyphs[]={&art_keypad,&art_bell,&art_menu};
        const char *captions[]={"密码","门铃","菜单"};
        for(int i=0;i<3;i++) {
            lv_obj_t *bt=theme_button(root,12+i*184,754,88,88,i==1?bell:nav,i==0?UI_INPUT:UI_MENU);
            theme_clear_button(bt);
            theme_icon(bt,glyphs[i],44,28,TEXT);
            theme_text(bt,captions[i],0,50,88,&art_small,TEXT);
        }
    } else if(page==UI_MENU) {
        heading("功能菜单",UI_HOME);
        for(int i=0;i<8;i++) {
            lv_obj_t *bt=theme_button(root,21+(i%2)*226,163+(i/2)*170,212,155,nav,100+i);
            theme_icon(bt,icons[i],105,54,ACCENT);
            lv_obj_t *caption=theme_text(bt,names[i],0,92,210,&ky50_font_24,TEXT);
            lv_obj_set_style_text_letter_space(caption,1,0);
        }
    } else if(page==UI_ADVANCED) {
        heading("高级设置",UI_MENU);
        for(int i=0;i<(KY50_BIOMETRICS?2:1);i++) {
            lv_obj_t *bt=theme_button(root,22,176+i*130,436,112,nav,i?UI_PARAMETERS:UI_FACTORY);
            theme_icon(bt,i?&art_tune:&art_tile_settings,53,55,ACCENT);
            lv_obj_t *t=theme_text(bt,i?"参数设置":"工厂测试",101,38,258,&ky50_font_24,TEXT);
            lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
            theme_icon(bt,&art_arrow,397,55,MUTED);
        }
    } else if(page==UI_PARAMETERS) {
        parameters_page();
    } else if(page==UI_FACTORY) {
        factory_page();
#if KY50_UI_VERSION == 2
    } else if(page==UI_BACKLIGHT_TEST || page==UI_WHITE_TEST) {
        int white=page==UI_WHITE_TEST;
        heading(white?"补光灯亮度测试":"屏幕背光亮度测试",UI_FACTORY);
        light_test_open(root,white?light_states[0]*10:lcd_level,white?set_white:ui_light_preview);
#endif
    } else if(page==UI_RTC_TEST) {
        rtc_test_page();
    } else if(page==UI_WIEGAND_TEST) {
        wiegand_test_page();
    } else if(page==UI_RS485 || page==UI_RS232 || page==UI_UART1 || page==UI_USB_HOST) {
        heading("",UI_FACTORY);
        ports_page(root,page,io_action);
    } else if(page==UI_SPEAKER) {
        speaker_page(feature==SPK_TRACK_PAGE?SPK_TRACK_PAGE:feature==SPK_FX_PAGE);
    } else if(page==UI_MIC) {
        mic_page();
    } else if(page==UI_TAMPER) {
        tamper_page();
    } else if(page==UI_WIFI) {
        wifi_page();
    } else if(page==UI_ETH) {
        eth_ui_open(root);
    } else if(KY50_LCD_RST_K13 && page==UI_INTERCOM_SETTINGS) {
        sip_ui_open(root);
    } else if(page==UI_WLAN) {
        wlan_ui_open(root);
    } else if(page==UI_FEATURE && feature==3) {
        upgrade_ui_show(root);
    } else if(page==UI_FEATURE && feature==6) {
        heading(names[feature],UI_MENU);
        lv_obj_t *bt=theme_button(root,22,176,436,112,nav,UI_ETH);
        theme_icon(bt,&art_tile_network,53,55,ACCENT);
        lv_obj_t *caption=theme_text(bt,"ETH 设置",101,38,258,&ky50_font_24,TEXT);
        lv_obj_set_style_text_align(caption,LV_TEXT_ALIGN_LEFT,0);
        theme_icon(bt,&art_arrow,397,55,MUTED);
        bt=theme_button(root,22,306,436,112,nav,UI_WLAN);
        wlan_icon(bt,53,55,ACCENT);
        caption=theme_text(bt,"Wi-Fi 连接",101,38,258,&ky50_font_24,TEXT);
        lv_obj_set_style_text_align(caption,LV_TEXT_ALIGN_LEFT,0);
        theme_icon(bt,&art_arrow,397,55,MUTED);
        if(KY50_LCD_RST_K13) {
            bt=theme_button(root,22,436,436,112,nav,UI_INTERCOM_SETTINGS);
            theme_icon(bt,&art_bell,53,55,ACCENT);
            caption=theme_text(bt,"可视对讲",101,38,258,&ky50_font_24,TEXT);
            lv_obj_set_style_text_align(caption,LV_TEXT_ALIGN_LEFT,0);
            theme_icon(bt,&art_arrow,397,55,MUTED);
        }
    } else if(page==UI_FEATURE) {
        if(feature<0||feature>7) feature=0;
        heading(names[feature],UI_MENU);
        theme_icon(root,icons[feature],240,322,ACCENT);
        theme_text(root,"功能建设中",40,380,400,&ky50_font_24,TEXT);
        lv_obj_t *bt=theme_button(root,120,490,240,64,nav,UI_MENU);
        theme_primary(bt);
        theme_text(bt,"返回菜单",0,16,240,&ky50_font_24,TEXT);
    } else {
        heading("触控测试",UI_HOME);
        touch_label=theme_text(root,"请点击四角和中心",20,390,440,&ky50_font_24,TEXT);
        const int x[]={24,432,24,432,228},y[]={166,166,800,800,460};
        for(int i=0;i<5;i++) theme_box(root,x[i],y[i],24,24,ACCENT,255,12);
    }
    ui_update(last_eth,last_clock,last_cam);
    printf("UI page=%d feature=%d\n",page,feature);
}
int ui_init(void)
{
#if KY50_UI_VERSION == 2
    if(!qy_init()){fprintf(stderr,"KY50 invalid Qingyu V2-01 resource pack\n");return -1;}
#endif
    lv_init(); lv_tick_set_cb(tick);
    framebuffer=calloc(UI_WIDTH*UI_HEIGHT,4); drawbuf=calloc(UI_WIDTH*64,4);
    if(!framebuffer||!drawbuf) { free(framebuffer); free(drawbuf); return -1; }
    display=lv_display_create(UI_WIDTH,UI_HEIGHT);
    if(!display) return -1;
    lv_display_set_color_format(display,LV_COLOR_FORMAT_ARGB8888);
    lv_display_set_buffers(display,drawbuf,NULL,UI_WIDTH*64*4,LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    root=lv_screen_active(); lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root,false);
    pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_pointer);
    wlan_init();
    puts(KY50_UI_VERSION==2?"KY50 UI V2 Qingyu V2-01":"KY50 UI V1");
    ui_show(UI_BOOT,0); return 0;
}
void ui_pointer(int x,int y,int down)
{
    if(ignore_touch || page==UI_BOOT || page==UI_STANDBY) {
        ignore_touch=!!down;
        if(page==UI_STANDBY && down) {
            lv_indev_reset(pointer,NULL);
            ui_show(UI_HOME,0);
            printf("UI wake touch\n");
        }
        return;
    }
    last_activity=ui_monotonic_ms();
    px=x<0?0:x>=480?479:x; py=y<0?0:y>=854?853:y; pressed=!!down;
    if(touch_label) lv_label_set_text_fmt(touch_label,"%s  x=%d y=%d",down?"按下":"抬起",px,py);
    /* Preserve each evdev SYN_REPORT, even when DOWN and UP arrive together. */
    lv_indev_read(pointer);
}
void ui_cancel_pointer(void)
{
    pressed=ignore_touch=0;
    lv_indev_reset(pointer,NULL);
}
void ui_activity(enum ui_activity reason)
{
    static const char *const names[]={"face","hand","ID","IC"};
    if(!KY50_BIOMETRICS || (reason==UI_FACE_PRESENT && !KY50_ENABLE_FACE) ||
       (reason==UI_HAND_PRESENT && !KY50_ENABLE_PALM) ||
       (unsigned)reason>=sizeof(names)/sizeof(names[0]))return;
    if(page==UI_STANDBY) {
        printf("UI wake %s\n",names[reason]);
        ui_show(UI_HOME,0);
    }
    if(page==UI_HOME)last_activity=ui_monotonic_ms();
}

void ui_resume_boot_frame(void)
{
#if KY50_UI_VERSION == 2
    /* The bootloader already drew the assembled logo. Do not fade it out
     * and restart from a blank first frame during the keep-DSI handoff. */
    if(page==UI_BOOT){v2_frame(2500);ui_render();}
#endif
}
void ui_boot_tick(uint64_t now,int init_done)
{
    if(page!=UI_BOOT)return;
    uint64_t age=now>=boot_start?now-boot_start:0;
#if KY50_UI_VERSION == 2
    v2_frame(age);
    if(age<2800)return;
#else
    for(int i=0;i<3;i++) {
        int phase=(int)((age+1350-i*180)%1350);
        int opacity=82+173*(675-abs(675-phase))/675;
        if(lv_obj_get_style_bg_opa(loading[i],0)!=opacity)
            lv_obj_set_style_bg_opa(loading[i],opacity,0);
    }
#endif
    /* Only the camera wait can time out. Model and DB setup may take longer. */
    if(init_done && (last_cam || age>=8000))ui_show(UI_HOME,0);
}
void ui_idle_tick(uint64_t now)
{
    if(page==UI_BOOT)return;
    if(page==UI_HOME&&user_ui_admin_tick(now))home_result();
    if(!pressed && !ignore_touch && now>=last_activity) {
        uint64_t idle=now-last_activity;
#if KY50_UI_VERSION == 2
        if(page!=UI_HOME && page!=UI_STANDBY){
            if(!light.back_s || page==UI_INPUT || page==UI_QR || page==UI_BELL)return;
            if(upgrade_ui_busy() || eth_ui_writing() || user_ui_writing() || access_view.busy ||
               (page==UI_PARAMETERS && (parameter_waiting[0]||parameter_waiting[1]||parameter_waiting[2])) ||
               v2_writing()){
                last_activity=now;
            }else if(idle>=(uint64_t)light.back_s*1000){
                printf("LIGHT timeout page=%d idle_ms=%llu\n",page,(unsigned long long)idle);
                pending_action=UI_ACTION_NONE;
                ui_show(UI_HOME,0);
            }
            return;
        }
        if(KY50_ISP_TUNING || sleeping)return;
        int sleep_due=light.sleep_min && idle>=(uint64_t)light.sleep_min*60000;
        if(page==UI_HOME && (sleep_due || (light.saver_s && idle>=(uint64_t)light.saver_s*1000))){
            printf("UI standby idle_ms=%llu\n",(unsigned long long)idle);
            ui_show(UI_STANDBY,0);
        }
        if(sleep_due && page==UI_STANDBY){
            if(!ui_light_preview(0)){
                sleeping=1;
                printf("LIGHT sleeping idle_ms=%llu\n",(unsigned long long)idle);
            }else last_activity=now;
        }
#else
        if(!KY50_ISP_TUNING && page==UI_HOME && idle>=60000)ui_show(UI_STANDBY,0);
#endif
    }
}

static void update_clock(time_t now)
{
    static const char *const days[]={"日","一","二","三","四","五","六"};
    struct tm t;time_t local=now+8*3600;
    if(now<1704067200 || !gmtime_r(&local,&t)) {
        lv_label_set_text(clock_label,page==UI_HOME?"--:--:--":"--:--");
        lv_label_set_text(date_label,"北京时间待校准");
        return;
    }
    char clock[16],date[80];
    if(page==UI_HOME) {
        snprintf(clock,sizeof(clock),"%02d:%02d:%02d",t.tm_hour,t.tm_min,t.tm_sec);
        snprintf(date,sizeof(date),"%04d年%02d月%02d日  星期%s",t.tm_year+1900,t.tm_mon+1,t.tm_mday,days[t.tm_wday]);
    } else {
        snprintf(clock,sizeof(clock),"%02d:%02d",t.tm_hour,t.tm_min);
        snprintf(date,sizeof(date),"%d月%d日    星期%s",t.tm_mon+1,t.tm_mday,days[t.tm_wday]);
    }
    if(strcmp(clock,lv_label_get_text(clock_label)))lv_label_set_text(clock_label,clock);
    if(strcmp(date,lv_label_get_text(date_label)))lv_label_set_text(date_label,date);
}

void ui_update(int eth,time_t now,int cam)
{
#if KY50_UI_VERSION == 2
    v2_update(eth,now,cam);
#endif
    last_eth=eth;last_clock=now;last_cam=cam;
    if(link_icon && link_state!=eth) {
        uint32_t color=eth>0?(page==UI_HOME?TEXT:ONLINE):(page==UI_HOME?ERROR_FG:OFFLINE);
        lv_image_set_src(link_icon,eth>0?&art_lan:&art_lan_off);
        lv_obj_set_style_image_recolor(link_icon,lv_color_hex(color),0);
        if(link_label) {
            lv_label_set_text(link_label,eth>0?"网线已连接":eth==0?"网线未连接":"网口不可用");
            lv_obj_set_style_text_color(link_label,lv_color_hex(color),0);
        }
        link_state=eth;
    }
    if(clock_label && last_second!=now) {update_clock(now);last_second=now;}
    if(camera_label&&cam!=camera_state) {
        if(cam) lv_obj_set_hidden(camera_label,true);
        else { lv_label_set_text(camera_label,"等待摄像头");lv_obj_set_hidden(camera_label,false); }
        camera_state=cam;
    }
}
void ui_process(void) { upgrade_ui_tick();eth_ui_tick();wlan_ui_tick();
#if KY50_UI_VERSION == 2
    v2_tick();
#endif
    lv_timer_handler();
    if(page==UI_SPEAKER && spk.save_at && ui_monotonic_ms()>=spk.save_at) {
        int end=spk.advanced?SPK_ROWS:SPK_CENTER;
        for(int i=spk.advanced?SPK_CENTER:0;i<end;i++)
            if(lv_slider_is_dragged(spk.slider[i]))return;
        speaker_flush();
    }
}
void ui_access_poll(void)
{
    if(access_snapshot(&access_view,access_view.revision)) {
        user_ui_update(&access_view);
        parameter_refresh();
        home_result();
    }
}
const AccessSnapshot *ui_access_state(void) { return &access_view; }
/* Flush after input, status and page callbacks have all been applied. */
void ui_render(void) { lv_refr_now(display); }
const uint32_t *ui_pixels(void) { return framebuffer; }
unsigned ui_generation(void) { return generation; }
enum ui_page ui_current_page(void) { return page; }
void ui_destroy(void)
{
    speaker_flush();
    wlan_ui_leave();
#if KY50_UI_VERSION == 2
    history_shutdown();
#endif
    wlan_exit();
    user_ui_shutdown();
    lv_deinit(); free(framebuffer);free(drawbuf);framebuffer=drawbuf=NULL;
    toast_timer=NULL;
}
