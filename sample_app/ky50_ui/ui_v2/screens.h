#pragma once
#include "ui.h"
#include "lvgl.h"
LV_FONT_DECLARE(ky_extra_16);
LV_FONT_DECLARE(ky_18);
LV_FONT_DECLARE(ky_23);
LV_FONT_DECLARE(ky_31);
int v2_build(lv_obj_t *root,enum ui_page page,enum ui_page previous,time_t now);
void v2_update(int ethernet,time_t now,int camera);
void v2_access(const struct AccessSnapshot *view);
void v2_frame(uint32_t age);
void v2_tick(void);
void history_open(lv_obj_t *root,time_t now);
void history_tick(void);
void history_shutdown(void);
