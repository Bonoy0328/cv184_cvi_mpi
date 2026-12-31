#pragma once
#include "gate.h"

/* KY50 owns navigation, tick and the camera plane. All calls on the LVGL thread. */
enum qy_image_id {
    QY_BACK=11, QY_HOME=12, QY_SEARCH=22, QY_FACE_ICON=23, QY_PALM_ICON=24,
    QY_RIGHT=25, QY_CARD_ICON=26, QY_PIN_ICON=27, QY_PLUS=28
};
bool qy_init(void);
const lv_image_dsc_t *qy_image(unsigned index);
lv_obj_t *qy_page(lv_obj_t *parent, gate_page_t page, const gate_options_t *options);
lv_obj_t *qy_node(unsigned index);
void qy_boot_frame(unsigned ms);
void qy_video_ready(bool ready);
void qy_network(bool ethernet, bool wifi);
void qy_clear_time(void);
