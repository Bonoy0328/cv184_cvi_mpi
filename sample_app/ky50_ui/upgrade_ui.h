#ifndef KY50_UPGRADE_UI_H
#define KY50_UPGRADE_UI_H
#include "lvgl.h"
void upgrade_ui_show(lv_obj_t *root);
void upgrade_ui_tick(void);
int upgrade_ui_leave(void);
int upgrade_ui_busy(void);
unsigned upgrade_current_version(void);
#endif
