#pragma once
#include "lvgl.h"
#include "pages.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
#define QY_PACK_BYTES 2251868u
#define QY_PACK_CRC32 0xEADF16ADu
typedef enum { GATE_BAY=0 } gate_theme_t;
/* Return true to consume an event. Unhandled field, biometric, bell and
 * admin actions do nothing. Only page navigation is built in. */
typedef bool (*gate_event_cb)(gate_page_t page, const char *action, void *ctx);
/* key is the preceding action if present. Index is local to the page.
 * Return NULL for the built-in text. A returned string is copied immediately. */
typedef const char *(*gate_text_cb)(gate_page_t page, const char *key,
                                     unsigned index, const char *sample, void *ctx);
typedef struct {
    gate_event_cb event;
    gate_text_cb text;
    void *ctx;
    bool reduced_motion;
    /* After drawing, before first refresh. No nested navigation.
     * list is non-NULL only for USERS (y=0) or LOGS (y=219).
     * The list and its children are deleted when leaving the page. */
    void (*bind)(gate_page_t page, lv_obj_t *list, void *ctx);
} gate_options_t;

/* Single display, LVGL thread only. Keep assets mapped while the UI exists. */
lv_obj_t *gate_create(lv_obj_t *parent, gate_theme_t theme, const uint8_t *assets,
                      size_t bytes, const gate_options_t *options);
void gate_destroy(void);
bool gate_show(gate_page_t page);
gate_page_t gate_current(void);
const char *gate_key(gate_page_t page);
void gate_set_time(unsigned hours, unsigned minutes, unsigned seconds, const char *date);
void gate_set_status(const char *place, bool online, bool locked);
void gate_pin_length(unsigned digits);
bool gate_switch(const char *key, bool enabled);
bool gate_rgb(const lv_image_dsc_t *frame);
/* Refresh non-camera pages after an asynchronous model change. Keeps Back
 * history, resets scroll position. Never call from bind or text. */
bool gate_refresh(void);
enum { QY_FACE=1, QY_PALM=2, QY_CARD=4, QY_PIN=8 };
typedef struct {
    const char *initial,*name,*id_label;
    bool admin;
    unsigned icons; /* up to two icons in the approved compact row */
    void *ref;      /* stable host reference valid for this page */
} qy_user_t;
typedef struct {
    const char *initial,*name,*method_direction,*time;
    bool passed;
} qy_log_t;
/* Optional row renderers. Call once in bind on the corresponding page.
 * Pass a host-owned LVGL click callback to handle a user row; its event
 * user_data is the row's ref. Strings are copied during this call. */
bool gate_users(const qy_user_t *rows, size_t count, lv_event_cb_t on_click);
bool gate_logs(const qy_log_t *rows, size_t count);
#ifdef __cplusplus
}
#endif
