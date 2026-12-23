#ifndef KY50_FACTORY_MIC_H
#define KY50_FACTORY_MIC_H
#include "ui.h"
/* Main loop only. Leaving the page also releases the anonymous clip. */
void factory_mic_poll(enum ui_action action);
void factory_mic_leave(void);
#endif
