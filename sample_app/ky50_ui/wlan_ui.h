#pragma once
#include "lvgl.h"
void wlan_ui_open(lv_obj_t *root);
void wlan_ui_leave(void);
void wlan_ui_tick(void);
void wlan_ui_badge(lv_obj_t *root,int x,int y,int home);
void wlan_icon(lv_obj_t *parent,int x,int y,uint32_t color);
int wlan_ui_online(void);
