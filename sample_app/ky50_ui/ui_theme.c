#include "ui_theme.h"
#include <string.h>
#if KY50_UI_VERSION == 2
#include "ui_v2/screens.h"
static void go_home(lv_event_t *e) { (void)e; ui_show(UI_HOME,0); }
#endif

lv_obj_t *theme_box(lv_obj_t *p,int x,int y,int w,int h,uint32_t color,int opa,int radius)
{
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,opa,0);
    lv_obj_set_style_radius(o,radius,0);
    lv_obj_set_scrollable(o,false);
    lv_obj_set_clickable(o,false);
    return o;
}

lv_obj_t *theme_text(lv_obj_t *p,const char *s,int x,int y,int w,const lv_font_t *font,uint32_t color)
{
#if KY50_UI_VERSION == 2
    if(lv_color_to_u32(lv_obj_get_style_bg_color(p,0))==lv_color_to_u32(lv_color_hex(PRIMARY)))color=0xffffff;
#endif
    lv_obj_t *o=lv_label_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_width(o,w);
    lv_label_set_text(o,s);
    lv_obj_set_clickable(o,false);
    return o;
}

lv_obj_t *theme_icon(lv_obj_t *p,const lv_image_dsc_t *src,int cx,int cy,uint32_t color)
{
    lv_obj_t *o=lv_image_create(p);
    lv_image_set_src(o,src);
    lv_obj_set_pos(o,cx-src->header.w/2,cy-src->header.h/2);
    if(src->header.cf==LV_COLOR_FORMAT_A8)
        lv_obj_set_style_image_recolor(o,lv_color_hex(color),0);
    lv_obj_set_clickable(o,false);
    return o;
}

lv_obj_t *theme_button(lv_obj_t *p,int x,int y,int w,int h,lv_event_cb_t cb,intptr_t id)
{
    lv_obj_t *o=theme_box(p,x,y,w,h,CARD,255,h<65?12:16);
    lv_obj_set_clickable(o,true);
    lv_obj_set_style_border_width(o,1,0);
    lv_obj_set_style_border_color(o,lv_color_hex(LINE),0);
    lv_obj_set_style_bg_color(o,lv_color_hex(PRESSED),LV_STATE_PRESSED);
    lv_obj_set_style_border_color(o,lv_color_hex(ACCENT),LV_STATE_PRESSED);
    lv_obj_set_style_opa(o,140,LV_STATE_DISABLED);
    lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,(void *)id);
    return o;
}

void theme_clear_button(lv_obj_t *o)
{
    lv_obj_set_style_border_width(o,0,0);
    lv_obj_set_style_bg_opa(o,0,0);
    lv_obj_set_style_bg_opa(o,150,LV_STATE_PRESSED);
}

void theme_choice(lv_obj_t *o,int selected)
{
    lv_obj_set_style_bg_color(o,lv_color_hex(selected?PRIMARY:CARD),0);
    lv_obj_set_style_border_color(o,lv_color_hex(selected?ACCENT:LINE),0);
#if KY50_UI_VERSION == 2
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++)
        lv_obj_set_style_text_color(lv_obj_get_child(o,i),lv_color_hex(selected?0xffffff:TEXT),0);
#endif
}

void theme_primary(lv_obj_t *o)
{
#if KY50_UI_VERSION == 2
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++)
        lv_obj_set_style_text_color(lv_obj_get_child(o,i),lv_color_hex(0xffffff),0);
#endif
    lv_obj_set_style_bg_color(o,lv_color_hex(PRIMARY),0);
    lv_obj_set_style_border_color(o,lv_color_hex(0x4099ec),0);
    lv_obj_set_style_bg_color(o,lv_color_hex(0x0c59ac),LV_STATE_PRESSED);
}

void theme_heading(lv_obj_t *p,const char *title,lv_event_cb_t cb,int back)
{
#if KY50_UI_VERSION == 2
    lv_obj_t *bar=theme_box(p,0,0,480,88,ui_current_page()==UI_USERS?CARD:HEADER,255,0);
    lv_obj_t *b=theme_button(bar,12,13,64,64,cb,back);
    theme_clear_button(b);
    theme_icon(b,qy_image(QY_BACK),32,32,TEXT);
    lv_obj_t *t=theme_text(bar,title,85,44-ky_31.line_height/2,315,&ky_31,TEXT);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
    b=theme_button(bar,402,13,64,64,go_home,0);
    theme_clear_button(b);
    theme_icon(b,qy_image(QY_HOME),32,32,TEXT);
#else
    lv_obj_t *b=theme_button(p,6,62,72,72,cb,back);
    theme_clear_button(b);
    theme_icon(b,&art_back,36,36,TEXT);
    lv_obj_t *t=theme_text(p,title,82,80,316,&art_title,TEXT);
    lv_obj_set_style_text_letter_space(t,2,0);
    theme_box(p,0,141,480,1,0xb0ceff,38,0);
#endif
}

void theme_subtitle(lv_obj_t *p,const char *title)
{
#if KY50_UI_VERSION==2
    lv_obj_t *t=theme_text(p,title,85,44-ky_31.line_height/2,313,&ky_31,TEXT);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
#else
    theme_text(p,title,82,82,316,&ky50_font_24,TEXT);
#endif
}

void theme_gradient(lv_obj_t *o,uint32_t end,int from_opa,int to_opa)
{
    lv_obj_set_style_bg_grad_dir(o,LV_GRAD_DIR_VER,0);
    lv_obj_set_style_bg_grad_color(o,lv_color_hex(end),0);
    lv_obj_set_style_bg_main_opa(o,from_opa,0);
    lv_obj_set_style_bg_grad_opa(o,to_opa,0);
}

lv_obj_t *theme_ip_keypad(lv_obj_t *root,lv_event_cb_t click)
{
    lv_obj_t *keypad=theme_box(root,22,510,436,242,BG,0,0);
    const char *keys="123456789.0<";
    for(int i=0;i<12;i++) {
        lv_obj_t *button=theme_button(keypad,(i%3)*148,(i/3)*62,140,56,click,keys[i]);
        char text[]={keys[i],0};
        if(keys[i]=='.')theme_box(button,66,29,8,8,TEXT,255,4);
        else theme_key(button,text,keys[i]=='<');
    }
    return keypad;
}

void theme_key(lv_obj_t *key,const char *value,int erase)
{
    if(erase) {
        lv_obj_t *icon=theme_icon(key,&art_erase,0,0,(KY50_UI_VERSION==2?ACCENT:0xc7e2ff));
        lv_obj_center(icon);
    } else {
        int digit=strlen(value)==1;
        lv_obj_t *t=theme_text(key,value,0,0,126,digit?&art_number:&ky50_font_20,digit?TEXT:(KY50_UI_VERSION==2?ACCENT:0xc7e2ff));
        lv_obj_center(t);
    }
}
