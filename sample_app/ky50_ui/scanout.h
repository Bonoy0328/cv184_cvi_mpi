#pragma once
#include <stdint.h>

/* One producer, three private VBs. The CV184x VO worker releases the old
 * workq entry before the display IRQ latches its replacement. Never reuse
 * the active address, or one still waiting to reach the working register. */
typedef struct {
    uint32_t latest, previous;
} Scanout;

static inline int scanout_busy(Scanout s, uint32_t active, uint32_t candidate)
{
    return candidate == active || candidate == s.latest ||
           (candidate == s.previous && active != s.latest);
}

static inline void scanout_sent(Scanout *s, uint32_t addr)
{
    s->previous = s->latest;
    s->latest = addr;
}
