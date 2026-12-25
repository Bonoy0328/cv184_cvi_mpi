#ifndef KY50_WAVE_READER_H
#define KY50_WAVE_READER_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned le16(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

/* Scan the RIFF container, including unknown and odd-sized padded chunks. */
static int read_wave(FILE *f, int16_t **pcm, unsigned *frames, unsigned *rate)
{
    struct stat st;
    uint8_t h[16];
    if (fstat(fileno(f), &st) || fread(h, 1, 12, f) != 12 ||
        memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return -1;
    uint64_t end = 8ULL + le32(h + 4);
    if (end > (uint64_t)st.st_size || end > INT32_MAX)
        return -1;
    unsigned freq = 0;
    for (uint64_t pos = 12; pos + 8 <= end;) {
        if (fseek(f, pos, SEEK_SET) || fread(h, 1, 8, f) != 8)
            return -1;
        unsigned len = le32(h + 4);
        pos += 8ULL + len + (len & 1);
        if (pos > end)
            return -1;
        if (!memcmp(h, "fmt ", 4)) {
            if (len < 16 || fread(h, 1, 16, f) != 16 ||
                le16(h) != 1 || le16(h + 2) != 1 || le16(h + 12) != 2 || le16(h + 14) != 16)
                return -1;
            freq = le32(h + 4);
            if ((freq != 16000 && freq != 24000 && freq != 48000) || le32(h + 8) != 2 * freq)
                return -1;
        } else if (!memcmp(h, "data", 4)) {
            if (!freq || !len || len % 2 || len / 2 > 60 * freq)
                return -1;
            *pcm = malloc(len);
            if (!*pcm || fread(*pcm, 1, len, f) != len)
                return -1;
            *frames = len / 2;
            *rate = freq;
            return 0;
        }
    }
    return -1;
}

#endif
