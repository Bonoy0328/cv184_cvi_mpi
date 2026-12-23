#ifndef KY50_FACTORY_PORTS_H
#define KY50_FACTORY_PORTS_H
#include "ui.h"

enum serial_state {
    SER_READY, SER_BUSY, SER_UNAVAILABLE, SER_IO_ERROR, SER_SENDING, SER_WAIT,
    SER_MATCH, SER_TIMEOUT, SER_RESERVED
};
struct serial_report {
    enum serial_state state;
    unsigned baud, tx, rx;
    char sent[24], text[21], hex[24];
};

enum usb_state {
    USB_NO_HOST, USB_EMPTY, USB_FOUND, USB_DISK_WAIT, USB_DISK_READ,
    USB_DISK_OK, USB_DISK_ERROR, USB_DISK_TIMEOUT
};
struct usb_report {
    enum usb_state state;
    unsigned vid, pid, type, count;
    uint64_t mib;
};

void ui_serial_update(const struct serial_report *report);
void ui_usb_update(const struct usb_report *report);
void factory_ports_poll(enum ui_page page, enum ui_action action, uint64_t now);
void factory_ports_stop(void);
void factory_usb_poll(int active, int refresh, uint64_t now);
#endif
