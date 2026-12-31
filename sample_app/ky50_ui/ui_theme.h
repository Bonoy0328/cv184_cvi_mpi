#ifndef KY50_UI_THEME_H
#define KY50_UI_THEME_H
#include "design_assets.h"

#include "ky50_features.h"
#if KY50_UI_VERSION == 2
/* Shared editors use the same Medium text styles as native Qingyu rows. */
extern const lv_font_t ky_extra_16, gate_font_19, gate_font_23;
#define ky50_font_16 ky_extra_16
#define ky50_font_20 gate_font_19
#define ky50_font_24 gate_font_23
#define BG        0xeef4fb
#define HEADER    BG
#define CARD      0xffffff
#define PRESSED   0xdcecff
#define LIST      0xe8eef8
#define PRIMARY   0x1956b9
#define SECONDARY 0xe3edff
#define ACCENT    0x1956b9
#define ONLINE    0x006e60
#define OFFLINE   0x607088
#define TEXT      0x102844
#define MUTED     0x4a627e
#define LINE      0xdee8f6
#define ERROR_FG  0xbb303a
#else
extern const lv_font_t ky50_font_16, ky50_font_20, ky50_font_24;
#define BG        0x091728
#define HEADER    0x081426
#define CARD      0x1b3555
#define PRESSED   0x255682
#define LIST      0x152b46
#define PRIMARY   0x1071d5
#define SECONDARY 0x203e60
#define ACCENT    0x6ccafa
#define ONLINE    0x68ddc8
#define OFFLINE   0xb6c4d4
#define TEXT      0xffffff
#define MUTED     0xaabdd4
#define LINE      0x345473
#define ERROR_FG  0xffb7ae
#endif

lv_obj_t *theme_box(lv_obj_t *p,int x,int y,int w,int h,uint32_t color,int opa,int radius);
lv_obj_t *theme_text(lv_obj_t *p,const char *s,int x,int y,int w,const lv_font_t *font,uint32_t color);
lv_obj_t *theme_icon(lv_obj_t *p,const lv_image_dsc_t *src,int cx,int cy,uint32_t color);
lv_obj_t *theme_button(lv_obj_t *p,int x,int y,int w,int h,lv_event_cb_t cb,intptr_t id);
void theme_choice(lv_obj_t *button,int selected);
void theme_primary(lv_obj_t *obj);
void theme_clear_button(lv_obj_t *obj);
void theme_subtitle(lv_obj_t *p,const char *title);
void theme_heading(lv_obj_t *p,const char *title,lv_event_cb_t cb,int back);
void theme_gradient(lv_obj_t *o,uint32_t end,int from_opa,int to_opa);
void theme_key(lv_obj_t *key,const char *value,int erase);
lv_obj_t *theme_ip_keypad(lv_obj_t *root,lv_event_cb_t click);
#endif
