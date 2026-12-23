#ifndef KY50_FACTORY_IO_H
#define KY50_FACTORY_IO_H
#include "ui.h"
void factory_io_poll(enum ui_page page, enum ui_action action, uint64_t now);
void factory_io_stop(void);
#endif
