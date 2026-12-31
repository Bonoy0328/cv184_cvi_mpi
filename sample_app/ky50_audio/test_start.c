/* SPDX-License-Identifier: GPL-2.0 */
#include <assert.h>
#include <stdio.h>
#include "ao_start.h"

int main(void)
{
    _Static_assert(AO_ACKS_PER_PERIOD * AO_BURST_FRAMES == 960, "20 ms at 48 kHz");
    /* Data (including a very short clip with EOF) can precede amp enable. */
    for (unsigned p = 0; p < 20; ++p) {
        assert(ao_first_period(p, 0, 0) == 0);
        assert(ao_first_period(p, 0, 1) == (p + 3 > 12 ? p + 3 : 12));
    }
    /* Cover every sub-period phase, delayed GPIO and late input. */
    for (unsigned ack = 10 * AO_ACKS_PER_PERIOD; ack < 17 * AO_ACKS_PER_PERIOD; ++ack) {
        unsigned p = ack / AO_ACKS_PER_PERIOD;
        unsigned ready = ao_prompt_ready(ack);
        unsigned start = ao_first_period(p, ready, 0);
        unsigned quiet_frames = (start * AO_ACKS_PER_PERIOD - ack) * AO_BURST_FRAMES;
        assert(quiet_frames >= 240 * 48 && quiet_frames < 260 * 48);
        assert(ao_first_period(ready - 3, ready, 0) == ready);
        assert(ao_first_period(ready + 10, ready, 0) == ready + 13);
    }
    puts("Prompt startup guard and call scheduling passed");
    return 0;
}
