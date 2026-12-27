#include "sip_ui.h"
#include "sip_config.h"
#include "ui.h"
#include "ui_theme.h"
#include <string.h>

static const char *directory="/mnt/cfg/ky50-ui";
static struct sip_config draft,saved;
static char *const fields[]={draft.ip,draft.port,draft.extension};
static const size_t sizes[]={sizeof(draft.ip),sizeof(draft.port),sizeof(draft.extension)};
static int active,replace,load_error;
static lv_obj_t *modes[2],*rows[SIP_FIELDS],*values[SIP_FIELDS],*clear[SIP_FIELDS];
static lv_obj_t *volume,*down,*up,*dot,*message,*save_button;

void sip_ui_set_directory(const char *dir) {directory=dir;}
static int id(lv_event_t *e) {return (int)(intptr_t)lv_event_get_user_data(e);}
static void back(lv_event_t *e) {(void)e;ui_show(UI_FEATURE,6);}

static void render(const char *notice,uint32_t color)
{
    for(int i=0;i<2;i++)theme_choice(modes[i],i==draft.enabled);
    for(int i=0;i<SIP_FIELDS;i++) {
        lv_label_set_text(values[i],*fields[i]?fields[i]:"请输入");
        lv_obj_set_style_text_color(values[i],lv_color_hex(*fields[i]?TEXT:MUTED),0);
        lv_obj_set_style_border_color(rows[i],lv_color_hex(i==active?ACCENT:LINE),0);
        lv_obj_set_style_border_width(rows[i],i==active?2:1,0);
        lv_obj_set_hidden(clear[i],i!=active);
    }
    lv_obj_set_state(dot,LV_STATE_DISABLED,active!=SIP_IP);
    lv_obj_set_state(down,LV_STATE_DISABLED,draft.volume==1);
    lv_obj_set_state(up,LV_STATE_DISABLED,draft.volume==8);
    lv_label_set_text_fmt(volume,"%d",draft.volume);
    int changed=load_error || draft.enabled!=saved.enabled || draft.volume!=saved.volume ||
                strcmp(draft.ip,saved.ip) || strcmp(draft.port,saved.port) ||
                strcmp(draft.extension,saved.extension);
    lv_obj_set_state(save_button,LV_STATE_DISABLED,!changed);
    lv_label_set_text(message,notice?notice:"保存后下次呼叫生效");
    lv_obj_set_style_text_color(message,lv_color_hex(color),0);
}

static void edit(lv_event_t *e)
{
    active=id(e);replace=1;render(NULL,MUTED);
}
static void mode(lv_event_t *e)
{
    draft.enabled=id(e);render(NULL,MUTED);
}
static void adjust(lv_event_t *e)
{
    int level=draft.volume+id(e);
    if(level>=1 && level<=8)draft.volume=level;
    render(NULL,MUTED);
}
static void key(lv_event_t *e)
{
    char *s=fields[active];
    size_t n=strlen(s);
    int k=id(e);
    if(k=='C')s[0]=0;
    else if(k=='<') {if(n)s[n-1]=0;}
    else {
        if(replace)n=0;
        if(k=='.' && (active!=SIP_IP || !n || s[n-1]=='.'))return;
        if(n+1>=sizes[active])return;
        s[n]=(char)k;s[n+1]=0;
    }
    replace=0;render(NULL,MUTED);
}
static void save(lv_event_t *e)
{
    (void)e;
    static const char *const errors[]={"请输入有效的 IP 地址","端口范围 1 - 65535","请输入数字分机号"};
    enum sip_field invalid=sip_validate(&draft);
    replace=1;
    if(invalid!=SIP_FIELDS) {
        active=invalid;render(errors[invalid],ERROR_FG);
    } else if(sip_config_save(directory,&draft))render("配置保存失败",ERROR_FG);
    else {saved=draft;load_error=0;render("设置已保存",ONLINE);}
}

void sip_ui_open(lv_obj_t *root)
{
    load_error=sip_config_load(directory,&draft);
    if(load_error)draft.enabled=0;
    saved=draft;active=SIP_IP;replace=1;
    theme_heading(root,"",back,0);
    theme_subtitle(root,"可视对讲");
    for(int i=0;i<2;i++) {
        modes[i]=theme_button(root,i?22:245,154,213,54,mode,i);
        theme_text(modes[i],i?"开启":"关闭",0,11,213,&ky50_font_24,TEXT);
    }
    const char *titles[]={"接听 IP","SIP 端口","分机号"};
    for(int i=0;i<SIP_FIELDS;i++) {
        rows[i]=theme_button(root,22,218+64*i,436,56,edit,i);
        lv_obj_t *label=theme_text(rows[i],titles[i],16,14,100,&ky50_font_20,MUTED);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
        values[i]=theme_text(rows[i],"",119,14,242,&ky50_font_20,TEXT);
        lv_obj_set_style_text_align(values[i],LV_TEXT_ALIGN_LEFT,0);
        lv_label_set_long_mode(values[i],LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        clear[i]=theme_button(rows[i],362,4,68,48,key,'C');
        theme_clear_button(clear[i]);
        theme_text(clear[i],"清空",0,10,68,&ky50_font_20,ACCENT);
    }
    theme_text(root,"通话音量",25,424,108,&ky50_font_20,MUTED);
    down=theme_button(root,144,411,104,54,adjust,-1);
    theme_text(down,"-",0,11,104,&ky50_font_24,TEXT);
    volume=theme_text(root,"",248,422,106,&ky50_font_24,TEXT);
    up=theme_button(root,354,411,104,54,adjust,1);
    theme_text(up,"+",0,11,104,&ky50_font_24,TEXT);
    message=theme_text(root,"",18,472,444,&ky50_font_20,MUTED);
    dot=lv_obj_get_child(theme_ip_keypad(root,key),9);
    save_button=theme_button(root,22,772,436,64,save,0);
    theme_primary(save_button);
    theme_text(save_button,"保存并应用",0,16,436,&ky50_font_24,TEXT);
    render(load_error?"读取配置失败，请重新设置":NULL,load_error?ERROR_FG:MUTED);
}
