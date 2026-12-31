#ifndef KY50_ETH_UI_H
#define KY50_ETH_UI_H
#include "lvgl.h"
#include "eth_config.h"

void eth_ui_open(lv_obj_t *root);
void eth_ui_tick(void);
int eth_ui_writing(void);
/* The host preview supplies an in-memory client, never host network changes. */
void eth_client_read(EthConfig *saved,EthConfig *live);
int eth_client_start(EthConfig *cfg);
int eth_client_poll(void);
#endif
