#include "eth_ui.h"
#include "ui.h"
#include "ui_theme.h"
#include <string.h>

/* Only an explicit save changes the interface. A draft must never be shown
 * as a lease, even while waiting for the first DHCP reply. */
static EthConfig saved,live,draft;
static int manual,active,replace,pending,notice;
static uint64_t refresh_at;
static lv_obj_t *modes[2],*rows[ETH_FIELDS],*values[ETH_FIELDS],*clear[ETH_FIELDS];
static lv_obj_t *message,*keypad,*info,*save_button,*description;

static const char *error_text(int result)
{
    switch(result) {
    case ETH_BAD_IP:return "请输入有效的 IP 地址";
    case ETH_BAD_GATEWAY:return "请输入有效的网关地址";
    case ETH_BAD_MASK:return "请输入有效的子网掩码";
    case ETH_OFF_SUBNET:return "网关和 IP 地址必须在同一网段";
    case ETH_SAVE_FAILED:return "配置保存失败，请重试";
    case ETH_BUSY:return "正在设置网络，请稍后重试";
    case ETH_RESTORE_FAILED:return "网络恢复失败，请检查配置";
    default:return "网络设置失败，请重试";
    }
}

static void render(void)
{
    int changed=manual!=saved.manual;
    if(manual)for(int i=0;i<ETH_FIELDS;i++)changed|=strcmp(draft.value[i],saved.value[i])!=0;
    for(int i=0;i<2;i++) {
        lv_obj_set_style_bg_color(modes[i],lv_color_hex(i==manual?PRIMARY:CARD),0);
        lv_obj_set_style_border_color(modes[i],lv_color_hex(i==manual?ACCENT:LINE),0);
        lv_obj_set_state(modes[i],LV_STATE_DISABLED,pending);
    }
    for(int i=0;i<ETH_FIELDS;i++) {
        int selected=manual && i==active;
        const char *value=manual?draft.value[i]:saved.manual?"":live.value[i];
        lv_label_set_text(values[i],*value?value:manual?"请输入":"--");
        lv_obj_set_style_text_color(values[i],lv_color_hex(*value?TEXT:MUTED),0);
        lv_obj_set_style_border_color(rows[i],lv_color_hex(selected?ACCENT:LINE),0);
        lv_obj_set_style_border_width(rows[i],selected?2:1,0);
        lv_obj_set_style_bg_color(rows[i],lv_color_hex(manual?CARD:LIST),0);
        lv_obj_set_clickable(rows[i],manual && !pending);
        lv_obj_set_hidden(clear[i],!selected || pending);
    }
    lv_obj_set_hidden(keypad,!manual);
    lv_obj_set_hidden(info,manual);
    lv_obj_set_state(save_button,LV_STATE_DISABLED,pending || !changed);
    const char *text="";
    uint32_t color=MUTED;
    if(pending)text="正在应用网络设置";
    else if(notice>0) {text=error_text(notice);color=ERROR_FG;}
    else if(!manual && !saved.manual && !live.value[ETH_IP][0])text="等待 DHCP 分配地址";
    else if(notice<0) {text="网络设置已保存";color=ONLINE;}
    else if(manual)text=changed?"保存后网络连接将重新建立":"点击上方地址编辑，保存后生效";
    else if(saved.manual)text="保存后自动获取地址";
    else {text="DHCP 已获取地址";color=ONLINE;}
    lv_obj_set_style_text_color(message,lv_color_hex(color),0);
    lv_label_set_text(message,text);
    lv_label_set_text(description,saved.manual?"切换后将断开当前网络连接":"IP 地址、网关和子网掩码仅可查看");
}

static int id(lv_event_t *event) {return (int)(intptr_t)lv_event_get_user_data(event);}
static void go_back(lv_event_t *event)
{
    (void)event;
    if(!pending)ui_show(UI_FEATURE,6);
}
static void mode_click(lv_event_t *event)
{
    if(pending || manual==id(event))return;
    manual=id(event);notice=0;
    if(manual && !draft.manual) {
        draft=live;draft.manual=1;
        if(!draft.value[ETH_MASK][0])strcpy(draft.value[ETH_MASK],"255.255.255.0");
        if(!draft.value[ETH_GATEWAY][0])strcpy(draft.value[ETH_GATEWAY],"0.0.0.0");
    }
    active=ETH_IP;replace=1;
    render();
}
static void field_click(lv_event_t *event)
{
    if(!manual || pending)return;
    active=id(event);replace=1;notice=0;render();
}
static void key_click(lv_event_t *event)
{
    if(!manual || pending)return;
    char *s=draft.value[active];
    int key=id(event);
    size_t n=strlen(s);
    if(key=='C')s[0]=0;
    else if(key=='<') {if(n)s[n-1]=0;}
    else {
        if(replace)n=0;
        if(n>=sizeof(draft.value[0])-1)return;
        if(key=='.' && (!n || s[n-1]=='.'))return;
        s[n]=(char)key;s[n+1]=0;
    }
    replace=0;notice=0;render();
}
static void save_click(lv_event_t *event)
{
    (void)event;
    if(pending)return;
    EthConfig request=manual?draft:(EthConfig){0};
    notice=eth_validate(&request);
    if(notice) {
        active=notice==ETH_BAD_MASK?ETH_MASK:notice==ETH_BAD_IP?ETH_IP:ETH_GATEWAY;
        replace=1;
    } else {
        notice=eth_client_start(&request);
        pending=notice==ETH_OK;
    }
    render();
}

void eth_ui_tick(void)
{
    if(pending) {
        int result=eth_client_poll();
        if(result<0)return;
        pending=0;
        if(ui_current_page()!=UI_ETH)return;
        notice=result?result:-1;
        eth_client_read(&saved,&live);
        if(!result) {draft=saved;manual=saved.manual;replace=1;}
        render();
    }
    if(ui_current_page()!=UI_ETH || manual || saved.manual)return;
    uint64_t now=ui_monotonic_ms();
    if(now<refresh_at)return;
    refresh_at=now+500;
    EthConfig next;
    eth_client_read(NULL,&next);
    if(memcmp(next.value,live.value,sizeof(live.value))) {live=next;render();}
}

void eth_ui_open(lv_obj_t *root)
{
    eth_client_read(&saved,&live);
    draft=saved;manual=saved.manual;active=ETH_IP;replace=1;notice=0;refresh_at=0;
    theme_heading(root,"",go_back,0);
    theme_text(root,"ETH 设置",82,82,316,&ky50_font_24,TEXT);
    for(int i=0;i<2;i++) {
        modes[i]=theme_button(root,22+223*i,160,213,60,mode_click,i);
        theme_text(modes[i],i?"手动设置":"DHCP 自动获取",0,14,213,&ky50_font_24,TEXT);
    }
    const char *titles[]={"IP 地址","网关","子网掩码"};
    for(int i=0;i<ETH_FIELDS;i++) {
        rows[i]=theme_button(root,22,238+76*i,436,66,field_click,i);
        lv_obj_t *label=theme_text(rows[i],titles[i],15,19,96,&ky50_font_20,MUTED);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
        values[i]=theme_text(rows[i],"",120,17,225,&ky50_font_24,TEXT);
        lv_obj_set_style_text_align(values[i],LV_TEXT_ALIGN_LEFT,0);
        clear[i]=theme_button(rows[i],357,7,72,52,key_click,'C');
        theme_clear_button(clear[i]);
        theme_text(clear[i],"清空",0,12,72,&ky50_font_20,ACCENT);
    }
    message=theme_text(root,"",18,470,444,&ky50_font_20,MUTED);
    info=theme_box(root,22,510,436,242,LIST,255,16);
    theme_icon(info,&art_tile_network,218,60,ACCENT);
    theme_text(info,"自动获取",0,110,436,&ky50_font_24,TEXT);
    description=theme_text(info,"",0,160,436,&ky50_font_20,MUTED);
    keypad=theme_box(root,22,510,436,242,BG,0,0);
    const char *keys="123456789.0<";
    for(int i=0;i<12;i++) {
        lv_obj_t *button=theme_button(keypad,(i%3)*148,(i/3)*62,140,56,key_click,keys[i]);
        char text[]={keys[i],0};
        if(keys[i]=='.')theme_box(button,66,29,8,8,TEXT,255,4);
        else theme_key(button,text,keys[i]=='<');
    }
    save_button=theme_button(root,22,772,436,64,save_click,0);
    theme_primary(save_button);
    theme_text(save_button,"保存并应用",0,16,436,&ky50_font_24,TEXT);
    render();
}
