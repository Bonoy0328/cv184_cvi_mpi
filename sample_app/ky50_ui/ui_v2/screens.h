#pragma once
#include "ui.h"
#include "lvgl.h"
LV_FONT_DECLARE(ky_extra_16);
#include "qingyu/host.h"
LV_FONT_DECLARE(gate_font_17);
LV_FONT_DECLARE(gate_font_19);
LV_FONT_DECLARE(gate_font_21);
LV_FONT_DECLARE(gate_font_23);
LV_FONT_DECLARE(gate_font_25);
LV_FONT_DECLARE(gate_font_30);
#define ky_18 gate_font_19
#define ky_23 gate_font_23
#define ky_31 gate_font_30
int v2_build(lv_obj_t *root,enum ui_page page,enum ui_page previous,time_t now,int feature);
void v2_update(int ethernet,time_t now,int camera);
void v2_access(const struct AccessSnapshot *view);
void v2_frame(uint32_t age);
void v2_tick(void);
int v2_writing(void);
void light_page_open(void);
void light_page_action(const char *action);
void light_test_open(lv_obj_t *root,int initial,int (*apply)(int));
void light_test_leave(enum ui_page next);
void history_open(lv_obj_t *root,time_t now);
void history_tick(void);
void history_shutdown(void);
void v2_cancel_call(void);
