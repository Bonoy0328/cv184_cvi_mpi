#ifndef KY50_UI_THEME_H
#define KY50_UI_THEME_H
#include "design_assets.h"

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

lv_obj_t *theme_box(lv_obj_t *p,int x,int y,int w,int h,uint32_t color,int opa,int radius);
lv_obj_t *theme_text(lv_obj_t *p,const char *s,int x,int y,int w,const lv_font_t *font,uint32_t color);
lv_obj_t *theme_icon(lv_obj_t *p,const lv_image_dsc_t *src,int cx,int cy,uint32_t color);
lv_obj_t *theme_button(lv_obj_t *p,int x,int y,int w,int h,lv_event_cb_t cb,intptr_t id);
void theme_primary(lv_obj_t *obj);
void theme_clear_button(lv_obj_t *obj);
void theme_heading(lv_obj_t *p,const char *title,lv_event_cb_t cb,int back);
void theme_gradient(lv_obj_t *o,uint32_t end,int from_opa,int to_opa);
void theme_key(lv_obj_t *key,const char *value,int erase);
#endif
