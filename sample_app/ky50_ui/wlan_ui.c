#include "wlan_ui.h"
#include "wlan.h"
#include "ui.h"
#include "ui_theme.h"
#include <stdio.h>
#include <string.h>

enum { ROWS=5, REFRESH=100, PREV, NEXT, FORGET, CONFIRM, CANCEL, TOGGLE, CONNECT,
       DISCONNECT, REJOIN, SHIFT, SYMBOLS, SPACE, ERASE, RESET, CHARACTER=200 };
static struct wlan_status state;
static struct wlan_ap selected;
static lv_obj_t *panel,*input,*submit,*count_label,*show_label,*badge;
static int offset,upper,symbols,visible,home_badge;
static enum { LISTING, ENTRY, CONFIRMING } mode;
static char password[65];
static void click(lv_event_t *e);
static void render(void);
static int equal(const struct wlan_ap *a,const struct wlan_ap *b)
{
    return a->hex[0] && !strcmp(a->hex,b->hex) && a->security==b->security;
}
static void clear_password(void)
{
    volatile char *p=password;
    for(size_t i=0;i<sizeof(password);i++)p[i]=0;
    visible=upper=symbols=0;
}
static void issue(enum wlan_command cmd)
{
    struct wlan_request req={.cmd=cmd};
    if(cmd==WLAN_JOIN) {req.ap=selected;memcpy(req.pass,password,sizeof(password));}
    if(wlan_send(&req))state.error=WLAN_SERVICE;
    else {
        state.error=WLAN_OK;
        if(cmd==WLAN_SCAN)state.scanning=1;
        if(cmd==WLAN_JOIN || cmd==WLAN_REJOIN) {
            state.current=cmd==WLAN_JOIN?selected:state.saved;
            state.phase=WLAN_ASSOC;state.ip[0]=0;
        }
    }
    volatile char *p=req.pass;
    for(size_t i=0;i<sizeof(req.pass);i++)p[i]=0;
}
void wlan_icon(lv_obj_t *p,int x,int y,uint32_t color)
{
    for(int r=9;r<=19;r+=5) {
        lv_obj_t *arc=lv_arc_create(p);
        lv_obj_remove_style_all(arc);
        lv_obj_set_clickable(arc,false);
        lv_obj_set_size(arc,r*2,r*2);
        lv_obj_set_pos(arc,x-r,y+9-r);
        lv_arc_set_bg_angles(arc,224,316);
        lv_arc_set_angles(arc,224,224);
        lv_obj_set_style_arc_width(arc,3,LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc,0,LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc,lv_color_hex(color),LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(arc,true,LV_PART_MAIN);
    }
    theme_box(p,x-2,y+6,5,5,color,255,3);
}
static void refresh_badge(void)
{
    if(!badge)return;
    lv_obj_clean(badge);
    int up=state.phase==WLAN_ONLINE;
    uint32_t color=up?(home_badge?TEXT:ONLINE):home_badge?TEXT:OFFLINE;
    if(up)wlan_icon(badge,20,20,color);
    else theme_icon(badge,&art_wifi_off,20,20,color);
    if(!home_badge)theme_text(badge,up?"已连接":state.phase==WLAN_IDLE?"未连接":"连接中",
                              40,6,72,&ky50_font_20,color);
}
void wlan_ui_badge(lv_obj_t *root,int x,int y,int home)
{
    home_badge=home;
    badge=theme_box(root,x-20,y-20,home?40:114,40,BG,0,0);
    refresh_badge();
}
static lv_obj_t *left(lv_obj_t *p,const char *s,int x,int y,int w,const lv_font_t *font,uint32_t color)
{
    lv_obj_t *t=theme_text(p,s,x,y,w,font,color);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
    lv_label_set_long_mode(t,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(t,font->line_height+2);
    return t;
}
static lv_obj_t *button(lv_obj_t *p,int x,int y,int w,int h,int id,const char *label)
{
    lv_obj_t *b=theme_button(p,x,y,w,h,click,id);
    if(label)theme_text(b,label,0,(h-28)/2,w,&ky50_font_20,TEXT);
    return b;
}
static void listing(void)
{
    const char *const errors[]={"","未检测到无线网卡","无线服务未就绪，请刷新","扫描失败，请刷新",
        "认证失败，请检查密码","连接超时，请检查热点和密码","获取 IP 地址超时",
        "连接成功，保存失败","忘记网络失败","密码格式错误"};
    const char *const status[]={"未连接","正在连接","正在获取 IP 地址","已连接","自动重连中"};
    int active=state.phase!=WLAN_IDLE,stored=state.saved.hex[0]!=0;
    const struct wlan_ap *ap=active?&state.current:&state.saved;
    lv_obj_t *card=theme_box(panel,22,14,436,126,LIST,255,16);
    theme_gradient(card,CARD,255,255);
    left(card,ap->hex[0]?ap->name:"Wi-Fi",16,10,222,&ky50_font_24,TEXT);
    lv_obj_t *tip=left(card,!active && stored?"已保存":status[state.phase],242,12,176,&ky50_font_20,
                        state.phase==WLAN_ONLINE?ONLINE:ACCENT);
    lv_obj_set_style_text_align(tip,LV_TEXT_ALIGN_RIGHT,0);
    char ip[64];
    snprintf(ip,sizeof(ip),"IP  %s",state.ip[0]?state.ip:"--");
    if(active || stored) {
        left(card,ip,16,64,188,&ky50_font_20,TEXT);
        button(card,208,57,100,53,active?DISCONNECT:REJOIN,active?"断开":"重连");
        if(stored)button(card,318,57,100,53,FORGET,"忘记");
    } else left(card,"请选择下方的 2.4 GHz 网络",16,68,406,&ky50_font_20,MUTED);
    left(panel,state.error?errors[state.error]:state.scanning?"正在扫描附近的热点":"可用网络",
        24,161,316,&ky50_font_20,state.error?ERROR_FG:MUTED);
    lv_obj_t *scan=button(panel,348,148,110,52,REFRESH,"刷新");
    lv_obj_set_state(scan,LV_STATE_DISABLED,state.scanning);
    if(offset>=state.count)offset=0;
    for(int i=0;i<ROWS && offset+i<state.count;i++) {
        const struct wlan_ap *b=&state.ap[offset+i];
        lv_obj_t *row=button(panel,22,211+i*81,436,73,i,NULL);
        int online=state.phase==WLAN_ONLINE && equal(b,&state.current);
        int bars=b->dbm>=-55?4:b->dbm>=-68?3:b->dbm>=-80?2:1;
        for(int j=0;j<4;j++)theme_box(row,16+j*7,47-6*(j+1),5,6*(j+1),j<bars?ACCENT:LINE,255,2);
        left(row,b->name,56,5,345,&ky50_font_24,online?ONLINE:TEXT);
        char info[80];
        const char *security=b->security==WLAN_PSK?"加密":b->security==WLAN_OPEN?"开放":"暂不支持";
        snprintf(info,sizeof(info),"%s   %d dBm%s",security,b->dbm,online?"   已连接":equal(b,&state.saved)?"   已保存":"");
        left(row,info,56,37,338,&ky50_font_20,MUTED);
        theme_icon(row,&art_arrow,408,36,MUTED);
        lv_obj_set_state(row,LV_STATE_DISABLED,b->security==WLAN_OTHER || state.scanning);
    }
    if(!state.count) {
        wlan_icon(panel,240,350,ACCENT);
        theme_text(panel,state.scanning?"扫描中":"未发现可用的热点",10,390,460,&ky50_font_24,MUTED);
    }
    lv_obj_t *prev=button(panel,22,633,144,60,PREV,"上一页");
    lv_obj_t *next=button(panel,314,633,144,60,NEXT,"下一页");
    lv_obj_set_state(prev,LV_STATE_DISABLED,!offset);
    lv_obj_set_state(next,LV_STATE_DISABLED,offset+ROWS>=state.count);
    char num[32];
    snprintf(num,sizeof(num),"%d / %d",state.count?offset/ROWS+1:0,(state.count+ROWS-1)/ROWS);
    theme_text(panel,num,166,649,148,&ky50_font_20,MUTED);
}

static void password_changed(void)
{
    int n=strlen(password);
    char buf[40];
    snprintf(buf,sizeof(buf),"%d / 64",n);
    lv_label_set_text(count_label,buf);
    char masked[65];
    memset(masked,'*',n);masked[n]=0;
    const char *str=visible?password:masked;
    /* Retain the last characters at the right edge, including wide W keys. */
    int width=0,start=n;
    while(start>0) {
        width+=lv_font_get_glyph_width(&ky50_font_24,(unsigned char)str[start-1],0);
        if(width>300)break;
        start--;
    }
    lv_label_set_text(input,n?str+start:"请输入密码");
    lv_label_set_text(show_label,visible?"隐藏":"显示");
    lv_obj_set_state(submit,LV_STATE_DISABLED,!wlan_valid_pass(password));
}
static void entry(void)
{
    int stored=equal(&selected,&state.saved);
    lv_obj_t *info=theme_box(panel,22,18,436,102,LIST,255,16);
    left(info,selected.name,16,12,405,&ky50_font_24,TEXT);
    left(info,selected.security==WLAN_OPEN?"开放网络，无需密码":stored?"已保存，可重新输入密码":"WPA / WPA2 个人网络",
         16,55,405,&ky50_font_20,ACCENT);
    if(selected.security==WLAN_OPEN) {
        theme_text(panel,"确认连接此开放网络?",22,190,436,&ky50_font_24,TEXT);
        theme_primary(button(panel,22,300,436,68,CONNECT,"连接"));
        return;
    }
    left(panel,"密码",24,142,112,&ky50_font_20,MUTED);
    count_label=theme_text(panel,"",330,142,128,&ky50_font_20,MUTED);
    lv_obj_t *field=theme_box(panel,22,178,436,74,CARD,255,12);
    input=left(field,"",16,21,308,&ky50_font_24,TEXT);
    lv_obj_t *show=button(field,331,10,94,54,TOGGLE,NULL);
    show_label=theme_text(show,"显示",0,12,94,&ky50_font_20,ACCENT);
    left(panel,"8-63 个字符或 64 位十六进制密钥",24,264,432,&ky50_font_20,MUTED);
    submit=button(panel,22,310,stored?210:436,62,CONNECT,"连接");theme_primary(submit);
    if(stored)button(panel,246,310,212,62,REJOIN,"使用已保存密码");
    const char *rows[]={"1234567890",upper?"QWERTYUIOP":"qwertyuiop",upper?"ASDFGHJKL":"asdfghjkl",
                        upper?"ZXCVBNM":"zxcvbnm"};
    const char *punct[]={"!@#$%^&*()","-_=+[]{}\\|",";:'\",.<>/?","~`"};
    for(int i=0;i<4;i++) {
        const char *s=symbols?punct[i]:rows[i];
        int n=strlen(s);
        int x=(480-n*46+4)/2;
        for(int j=0;j<n;j++) {
            char c[]={s[j],0};
            button(panel,x+j*46,395+i*60,42,54,CHARACTER+s[j],c);
        }
    }
    button(panel,12,636,86,56,SHIFT,upper?"小写":"大写");
    button(panel,104,636,88,56,SYMBOLS,symbols?"字母":"符号");
    button(panel,198,636,94,56,SPACE,"空格");
    button(panel,298,636,76,56,RESET,"清空");
    theme_key(button(panel,380,636,88,56,ERASE,NULL),"",1);
    password_changed();
}
static void render(void)
{
    lv_obj_clean(panel);
    if(mode==ENTRY)entry();
    else if(mode==CONFIRMING) {
        theme_text(panel,"忘记此网络?",16,98,448,&ky50_font_24,TEXT);
        left(panel,state.saved.name,28,175,424,&ky50_font_24,ACCENT);
        theme_text(panel,"断开连接并删除已保存的密码",20,235,440,&ky50_font_20,MUTED);
        button(panel,22,326,210,66,CANCEL,"取消");
        theme_primary(button(panel,248,326,210,66,CONFIRM,"确认忘记"));
    } else listing();
}
static void back(lv_event_t *e)
{
    (void)e;
    if(mode==LISTING) {ui_show(UI_FEATURE,6);return;}
    mode=LISTING;clear_password();render();
}
static void click(lv_event_t *e)
{
    int key=(intptr_t)lv_event_get_user_data(e);
    if(mode==ENTRY) {
        size_t n=strlen(password);
        if(key==CONNECT || key==REJOIN) {
            if(key==CONNECT && selected.security==WLAN_PSK && !wlan_valid_pass(password))return;
            issue(key==CONNECT?WLAN_JOIN:WLAN_REJOIN);
            clear_password();mode=LISTING;render();return;
        }
        if(key==SHIFT) {upper=!upper;symbols=0;render();return;}
        if(key==SYMBOLS) {symbols=!symbols;render();return;}
        if(key==TOGGLE)visible=!visible;
        else if(key==RESET)memset(password,0,sizeof(password));
        else if(key==ERASE && n)password[n-1]=0;
        else if(n<64 && (key==SPACE || key>=CHARACTER))password[n]=key==SPACE?' ':key-CHARACTER;
        password_changed();return;
    }
    if(key>=0 && key<ROWS) {
        if(state.scanning || offset+key>=state.count || state.ap[offset+key].security==WLAN_OTHER)return;
        selected=state.ap[offset+key];clear_password();mode=ENTRY;
    } else if(key==REFRESH) {offset=0;issue(WLAN_SCAN);}
    else if(key==DISCONNECT)issue(WLAN_DISCONNECT);
    else if(key==REJOIN)issue(WLAN_REJOIN);
    else if(key==PREV && offset>=ROWS)offset-=ROWS;
    else if(key==NEXT && offset+ROWS<state.count)offset+=ROWS;
    else if(key==FORGET)mode=CONFIRMING;
    else if(key==CANCEL || key==CONFIRM) {
        if(key==CONFIRM)issue(WLAN_FORGET);
        mode=LISTING;
    }
    render();
}
void wlan_ui_open(lv_obj_t *root)
{
    mode=LISTING;offset=0;
    theme_heading(root,"",back,0);
    theme_subtitle(root,"Wi-Fi 连接");
    panel=theme_box(root,0,142,480,712,BG,0,0);
    if(!state.scanning)issue(WLAN_SCAN);
    render();
}
void wlan_ui_tick(void)
{
    static int last=-1;
    if(wlan_poll(&state) && panel && mode==LISTING)render();
    if(last!=(int)state.phase) {refresh_badge();last=state.phase;}
}
void wlan_ui_leave(void)
{
    badge=panel=NULL;clear_password();
}

int wlan_ui_online(void) { return state.phase==WLAN_ONLINE; }
