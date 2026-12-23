#pragma once

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

enum { FLASH_SIZE = 0x20000, MAX_POINTS = 10, READ_TRIES = 3 };
enum phase { START, IDS, FLASH, RESET, LIVE };

struct probe {
    int tries, acks, valid, error;
    uint8_t data[16];
};

struct flash_check {
    uint8_t id[3], status;
    bool identified, complete, tfi3, cft1, crc_available;
    unsigned pass, blocks, non_ff, stored, computed, cfg_size, cfg_offset;
    int error;
};

struct point {
    int x, y;
    bool down;
};

struct diagnostic {
    enum phase phase;
    bool standalone, original_bound, mux_ok;
    bool eth_link;
    char ipv4[INET_ADDRSTRLEN];
    struct probe initial, after;
    int bus_error, id_error, id_count, reset_error;
    uint8_t chip, sfr;
    struct flash_check flash;
    int rst, irq, event, driver_error;
    bool irq_available, stats_available;
    unsigned falls, polls, updates, errors, consecutive, invalid;
    int last_error;
    unsigned presses, releases, reports, lost, active;
    int x, y;
    struct point points[MAX_POINTS];
};

static inline unsigned be16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

void draw_page(const struct diagnostic *d, uint8_t *pixels, unsigned stride, unsigned seconds);
void show_progress(void);
void check_controller(int fd, struct diagnostic *d);
void probe_runtime(int fd, struct probe *result);
