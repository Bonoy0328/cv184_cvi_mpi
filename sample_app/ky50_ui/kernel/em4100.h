/* EM4100-compatible 64-bit Manchester frames, RF/32 and RF/64. */
#ifndef KY50_EM4100_H
#define KY50_EM4100_H

struct em_phase {
    unsigned long long bits;
    unsigned int count;
};
struct em_rate {
    struct em_phase phase[2];
    unsigned int index, previous, started, precise;
    int last_error;
};
struct em_decoder {
    struct em_rate rate[2];
};

static inline int em_unpack(unsigned long long frame, unsigned char id[5])
{
    unsigned int column = 0, row;
    if ((frame >> 55) != 0x1ff || (frame & 1))
        return 0;
    for (row = 0; row < 10; row++) {
        unsigned int group = (frame >> (50 - 5 * row)) & 31;
        unsigned int nibble = group >> 1;
        if (((0x6996U >> nibble) & 1) != (group & 1))
            return 0;
        column ^= nibble;
        if (row & 1)
            id[row / 2] |= nibble;
        else
            id[row / 2] = nibble << 4;
    }
    return column == ((frame >> 1) & 15);
}

/* A single damaged bit can affect a row and a column together. Check
 * competing alignments before allowing a single period to identify a tag. */
static inline int em_near_frame(unsigned long long bits)
{
    unsigned int fixed = ((bits >> 55) ^ 0x1ff) | ((bits & 1) << 9);
    unsigned int row, bad = 0, col = (bits >> 1) & 15;
    if (fixed & (fixed - 1))
        return 0;
    for (row = 0; row < 10; row++) {
        unsigned int group = (bits >> (50 - 5 * row)) & 31;
        unsigned int data = group >> 1;
        col ^= data;
        bad += ((0x6996U >> data) ^ group) & 1;
        if (bad > 1)
            return 0;
    }
    if (fixed)
        return !bad && !col;
    return !(col & (col - 1));
}

static inline int em_unique_frame(unsigned long long bits, unsigned char id[5])
{
    unsigned int i, other;
    for (i = 0; i < 64; i++) {
        if (em_unpack(bits, id) || em_unpack(~bits, id)) {
            for (other = 1; other < 64; other++) {
                bits = (bits << 1) | (bits >> 63);
                if (em_near_frame(bits) || em_near_frame(~bits))
                    return 0;
            }
            return 1;
        }
        bits = (bits << 1) | (bits >> 63);
    }
    return 0;
}

/* Interpret the edge as the end of the first Manchester half. A gap of two
 * half bits skips a boundary, ruling out that phase as the data midpoint. */
enum em_result { EM4100_NONE, EM4100_CANDIDATE, EM4100_CLEAN };

static inline enum em_result em_direct(struct em_rate *r, unsigned int dt,
                                       unsigned int level, unsigned int half,
                                       unsigned char id[5])
{
    struct em_phase *p;
    unsigned int cells = dt < half + half / 2 ? 1 : 2;
    unsigned int expected = cells * half;
    unsigned int error = dt >= expected ? dt - expected : expected - dt;

    if (!r->started || r->previous == level || error > half / 2) {
        *r = (struct em_rate){.started = 1};
    } else {
        int delta = (int)dt - (int)expected;
        int pair = r->last_error + delta;
        int limit = half / 3;

        if (cells == 2)
            r->phase[r->index ^ 1].count = 0;
        else
            r->index ^= 1;
        /* An early sample followed by a late one can exaggerate one gap.
         * Accept moderate jitter only if the two adjacent gaps agree with
         * the clock. Never fast-track a gap near the 1 vs 2 cell boundary. */
        if (error >= half * 7 / 16 ||
            (error > half / 3 && (pair > limit || pair < -limit)))
            r->precise = 0;
        else if (r->precise < 128)
            r->precise += cells;
        r->last_error = delta;
    }
    r->previous = level;
    p = &r->phase[r->index];
    p->bits = (p->bits << 1) | level;
    if (p->count < 64)
        p->count++;
    if (p->count < 64)
        return EM4100_NONE;
    /* 64 consecutive Manchester midpoints span 63 full bits. */
    if (r->precise >= 126 && em_unique_frame(p->bits, id))
        return EM4100_CLEAN;
    if (em_unpack(p->bits, id) || em_unpack(~p->bits, id))
        return EM4100_CANDIDATE;
    return EM4100_NONE;
}

static inline enum em_result em_edge(struct em_decoder *decoder, unsigned int us,
                                     unsigned int level, unsigned char id[5])
{
    enum em_result result = em_direct(&decoder->rate[0], us, level, 128, id);
    if (result != EM4100_NONE)
        return result;
    return em_direct(&decoder->rate[1], us, level, 256, id);
}

/* A weak envelope can suppress edges for several bit cells. The tag repeats
 * its 64-bit code on the same carrier-derived clock. Accumulate the direction
 * of observed mid-bit edges across up to 40 repetitions. Every decoded bit needs
 * multiple agreeing physical observations; missing slots are never filled. */
struct em_window {
    unsigned int started_us;
    unsigned char seen[128], high[128];
    unsigned int next_check_us; /* zero until the first edge */
};

static inline int em_window_result(const struct em_window *w, unsigned char id[5])
{
    unsigned int phase, bit, rotation;
    for (phase = 0; phase < 2; phase++) {
        unsigned long long bits = 0;
        for (bit = 0; bit < 64; bit++) {
            unsigned int slot = 2 * bit + phase;
            unsigned int total = w->seen[slot], ones = w->high[slot];
            unsigned int majority = ones * 2 > total ? ones : total - ones;
            if (majority < 3 || majority * 4 < total * 3)
                break;
            bits = (bits << 1) | (ones * 2 > total);
        }
        if (bit == 64) {
            for (rotation = 0; rotation < 64; rotation++) {
                if (em_unpack(bits, id) || em_unpack(~bits, id))
                    return 1;
                bits = (bits << 1) | (bits >> 63);
            }
        }
    }
    return 0;
}

/* Phase in microseconds uses an unsigned difference across timer wrap.
 * These card rates have exact 128 / 256 us Manchester half-bit periods. */
static inline int em_observe(struct em_window *w, unsigned int now_us,
                             unsigned int level, unsigned int shift, unsigned char id[5])
{
    unsigned int half = 1U << shift, frame_us = 128 * half;
    unsigned int age = now_us - w->started_us, slot, remainder;
    int valid = 0;
    if (w->next_check_us && age >= w->next_check_us) {
        valid = em_window_result(w, id);
        if (!valid && age < 40 * frame_us)
            w->next_check_us = (age & ~(frame_us - 1)) + frame_us;
    }
    if (!w->next_check_us || valid || age >= 40 * frame_us) {
        /* Start a fresh vote after each result, preserving its RF phase.
         * A full unsuccessful window reacquires phase from the current edge. */
        age = valid ? age & (frame_us - 1) : 0;
        *w = (struct em_window){.started_us = now_us - age, .next_check_us = 3 * frame_us};
    }
    remainder = age & (half - 1);
    if (remainder > half / 3 && remainder < half - half / 3)
        return valid;
    slot = ((age + half / 2) >> shift) & 127;
    if (w->seen[slot] < 255) {
        w->seen[slot]++;
        w->high[slot] += level;
    }
    return valid;
}
#endif
