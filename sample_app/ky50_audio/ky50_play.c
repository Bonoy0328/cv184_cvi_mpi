/* Fixed prompts and streaming TTS for the KY50 CV1842HP. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "clear_taps.h"
#include "ky50_stream.h"

#define RATE 48000u
enum {
    CLEAR_GAIN_PERCENT = 200,
    CLEAR_PEAK_PERCENT = 100,
    CLEAR_PEAK = INT16_MAX * CLEAR_PEAK_PERCENT / 100
};
_Static_assert(CLEAR_PEAK_PERCENT > 0 && CLEAR_PEAK_PERCENT <= 100, "invalid S16 ceiling");
_Static_assert(CLEAR_GAIN_PERCENT > 0 && CLEAR_GAIN_PERCENT <= 200, "invalid clear gain");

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
            if ((freq != 16000 && freq != 24000 && freq != RATE) || le32(h + 8) != 2 * freq)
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

/* Optional 24 -> 48 kHz speech interpolator. 63-tap Blackman-windowed
   sinc at 8 kHz, Q15, each phase normalized to unity DC gain. Centering
   at the current sample compensates the FIR delay. Each phase's absolute
   coefficient sum is <= 56100, so the accumulator fits in int32_t. */
static int speech_sample(const int16_t *mono, unsigned frames, unsigned k)
{
    static const int16_t taps[] = {
        0, 0, -2, -6, 0, 17, 27, 0, -56, -77, 0, 136, 177, 0, -285, -356,
        0, 541, 661, 0, -971, -1173, 0, 1717, 2094, 0, -3250, -4221, 0,
        8882, 17989, 21848, 17989, 8882, 0, -4221, -3250, 0, 2094, 1717,
        0, -1173, -971, 0, 661, 541, 0, -356, -285, 0, 177, 136, 0, -77,
        -56, 0, 27, 17, 0, -6, -2, 0, 0
    };
    int sum = 0;
    for (unsigned t = (k + 31) & 1; t < 63; t += 2) {
        unsigned src = (k + 31 - t) / 2;
        if (src < frames) sum += mono[src] * taps[t];
    }
    return (sum + 16384) >> 15;
}

/* 24 -> 48 kHz, centered, zero outside the file. Only one polyphase
   branch is needed per output sample. design_clear.py checks Q14 bounds. */
static int clear_sample(const int16_t *mono, unsigned frames, unsigned k)
{
    enum { NTAPS = sizeof(clear_taps) / sizeof(clear_taps[0]) };
    unsigned center = k + NTAPS / 2;
    unsigned first = center / 2 < frames ? center % 2 : center - 2 * (frames - 1);
    int sum = 0;
    for (unsigned t = first; t < NTAPS && t <= center; t += 2)
        sum += mono[(center - t) / 2] * clear_taps[t];
    return (sum + 8192) >> 14;
}

/* Limit both file and stream peaks before level scaling. A 2.5 ms
   block looks five blocks each way. Smoothing +/-5 ms keeps every
   contributing gain bounded by the current sample's peak constraint. */
static int limit_clear(int32_t *pcm, int n, int percent)
{
    enum { BLOCK = 120, RADIUS = 5, HALF = 240, WIDTH = 2 * HALF + 1, Q = 32768 };
    int blocks = (n + BLOCK - 1) / BLOCK;
    int *g = malloc(blocks * sizeof(*g));
    if (!g) return -1;
    for (int b = 0; b < blocks; ++b)
        g[b] = percent * Q / 100;
    for (int b = 0; b < blocks; ++b) {
        int peak = 1;
        for (int i = b * BLOCK; i < (b+1) * BLOCK && i < n; ++i)
            if (abs(pcm[i]) > peak) peak = abs(pcm[i]);
        int cap = CLEAR_PEAK * Q / peak;
        for (int j = b > RADIUS ? b - RADIUS : 0; j <= b + RADIUS && j < blocks; ++j)
            if (g[j] > cap) g[j] = cap;
    }
    int sum = HALF * g[0], peak = 0;
    for (int i = 0; i <= HALF; ++i)
        sum += g[i < n ? i / BLOCK : blocks - 1];
    for (int i = 0; i < n; ++i) {
        int64_t v = (int64_t)pcm[i] * (sum / WIDTH);
        pcm[i] = (v + Q / 2) >> 15;
        if (abs(pcm[i]) > peak) peak = abs(pcm[i]);
        sum -= g[i < HALF ? 0 : (i - HALF) / BLOCK];
        sum += g[i + HALF + 1 < n ? (i + HALF + 1) / BLOCK : blocks - 1];
    }
    free(g);
    return peak;
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Input is raw 24 kHz mono S16LE. Reuse the exact centered FIR and limiter.
 * Carry 30 ms on both sides (FIR radius 128, limiter 5+2 blocks plus
 * rounding). Cutting only on 60-sample boundaries preserves block phase. */
static int stream_pcm(int dump, int level, long long request_ms)
{
    enum { STEP = 2400, SIDE = 720, CAP = STEP + 2 * SIDE };
    int16_t mono[CAP];
    int32_t stereo[CAP * 2];
    unsigned kept = 0, left = 0, total = 0;
    int fd = STDOUT_FILENO, rc = 1;
    if (!dump) {
        /* Recognition keeps vision workers busy even after the first write.
         * Keep the 100 ms FIR blocks ahead of DMA for this one-shot player. */
        if (getpriority(PRIO_PROCESS, 0) > -5 && setpriority(PRIO_PROCESS, 0, -5))
            perror("stream nice");
        fd = open("/dev/ky50-ao", O_WRONLY | O_CLOEXEC);
        if (fd < 0) { perror("stream open"); return 1; }
        if (ioctl(fd, KY50_STREAM_START)) { perror("stream start"); goto out; }
    }
    for (;;) {
        size_t need = (left + STEP + SIDE - kept) * 2;
        size_t bytes = fread(mono + kept, 1, need, stdin);
        if (ferror(stdin) || (bytes & 1)) goto out;
        unsigned frames = kept + bytes / 2;
        unsigned emit = bytes < need ? frames - left : STEP;
        if (!emit || total + emit > 60 * 24000) goto out;
        for (unsigned i = 0; i < 2 * frames; ++i)
            stereo[i] = clear_sample(mono, frames, i);
        if (limit_clear(stereo, frames * 2, CLEAR_GAIN_PERCENT) < 0) goto out;
        for (unsigned i = 0; i < 2 * emit; ++i) {
            uint16_t v = (uint16_t)(stereo[2 * left + i] * level / 8);
            stereo[i] = (int32_t)((uint32_t)v << 16 | v);
        }
        for (size_t offset = 0; offset < emit * 8;) {
            ssize_t n = write(fd, (uint8_t *)stereo + offset, emit * 8 - offset);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { perror("stream write"); goto out; }
            offset += n;
        }
        if (!total) {
            fprintf(stderr, "TTS first_write_ms=%lld\n", now_ms() - request_ms);
        }
        total += emit;
        if (bytes < need) break;
        kept = SIDE * 2;
        memmove(mono, mono + frames - kept, kept * sizeof(*mono));
        left = SIDE;
    }
    if (!dump) {
        struct ky50_stream_stats stats;
        if (ioctl(fd, KY50_STREAM_DRAIN, &stats)) { perror("stream drain"); goto out; }
        fprintf(stderr, "TTS first_dma_ms=%lld frames=%u gap_ms=%u total_ms=%lld\n",
                stats.first_ns ? (long long)(stats.first_ns / 1000000) - request_ms : -1LL,
                stats.frames, stats.gaps * 20, now_ms() - request_ms);
        if (stats.frames != total * 2) goto out;
    }
    rc = 0;
out:
    if (!dump) close(fd);
    return rc;
}

int main(int argc, char **argv)
{
    int dump = argc > 1 && !strcmp(argv[1], "--stdout");
    int arg = 1 + dump;
    int speech = argc > arg && !strcmp(argv[arg], "--speech");
    int clear = argc > arg && !strcmp(argv[arg], "--clear");
    arg += speech || clear;
    int level = 8;
    if (argc > arg && !strcmp(argv[arg], "--level")) {
        if (argc <= arg + 1 || argv[arg + 1][0] < '1' || argv[arg + 1][0] > '8' ||
            argv[arg + 1][1]) {
            fprintf(stderr, "--level must be 1..8\n");
            return 2;
        }
        level = argv[arg + 1][0] - '0';
        arg += 2;
    }
    if (clear && argc == arg + 2 && !strcmp(argv[arg], "--stream")) {
        char *end;
        long long start = strtoll(argv[arg+1], &end, 10);
        if (*end || start < 0) return 2;
        return stream_pcm(dump, level, start ? start : now_ms());
    }
    long gain = clear ? CLEAR_GAIN_PERCENT : 100;
    if (argc == arg + 2) {
        char *end;
        gain = strtol(argv[arg + 1], &end, 10);
        if (*end) gain = 0;
    }
    if ((argc != arg + 1 && argc != arg + 2) || gain < 1 || gain > 200) {
        fprintf(stderr, "Usage: %s [--stdout] [--speech|--clear] [--level 1..8] mono.wav "
                "[gain_percent 1..200, default 100 or %d for --clear]\n", argv[0], CLEAR_GAIN_PERCENT);
        return 2;
    }
    FILE *f = fopen(argv[arg], "rb");
    if (!f) { perror("WAV"); return 1; }
    unsigned frames, rate;
    int16_t *mono = NULL;
    int rc = read_wave(f, &mono, &frames, &rate);
    fclose(f);
    if (rc) {
        fprintf(stderr, "Invalid WAV: need 16/24/48 kHz mono S16LE PCM, up to 60 s\n");
        free(mono);
        return 1;
    }
    if ((speech || clear) && rate != 24000) {
        fprintf(stderr, "Speech and clear filters require 24 kHz input\n");
        free(mono);
        return 1;
    }
    /* The CV184X DAC driver has no 24 kHz mode. Interpolate at an integer
       ratio and duplicate the samples so the wired right channel gets audio. */
    unsigned ratio = RATE / rate, n = frames * ratio;
    int32_t *samples = malloc(n * sizeof(*samples));
    if (!samples) { perror("PCM"); free(mono); return 1; }
    int peak = 0;
    for (unsigned i = 0, k = 0; i < frames; ++i) {
        int a = mono[i], b = i + 1 < frames ? mono[i + 1] : a;
        for (int j = 0; j < (int)ratio; ++j, ++k) {
            if (clear)
                samples[k] = clear_sample(mono, frames, k);
            else if (speech)
                samples[k] = speech_sample(mono, frames, k);
            else
                samples[k] = a + (b - a) * j / (int)ratio;
            if (abs(samples[k]) > peak) peak = abs(samples[k]);
        }
    }
    free(mono);
    if (clear) {
        peak = limit_clear(samples, n, gain);
        if (peak < 0) { perror("limiter"); free(samples); return 1; }
    } else {
        /* Both signed extremes are valid in the unfiltered unity-gain path. */
        if ((speech || gain > 100) && peak * gain > 3276700)
            gain = 3276700 / peak;
        peak = peak * gain / 100;
    }
    /* Attenuate after limiting. Keep the board DAC at its validated gain. */
    peak = peak * level / 8;
    for (unsigned i = 0; i < n; ++i) {
        int32_t sample = clear ? samples[i] : samples[i] * gain / 100;
        uint16_t s = (uint16_t)(sample * level / 8);
        samples[i] = (int32_t)((uint32_t)s << 16 | s);
    }
    fprintf(stderr, "WAV %u Hz mono S16LE -> 48000 Hz stereo frames=%u duration=%.4f s filter=%s gain=%ld%% peak=%d\n",
            rate, n, (double)n / RATE, clear ? "clear" : speech ? "speech" : "linear", gain, peak);
    if (dump) {
        rc = fwrite(samples, 4, n, stdout) != n || fflush(stdout);
    } else {
        int fd = open("/dev/ky50-ao", O_WRONLY | O_CLOEXEC);
        if (fd < 0) { perror("/dev/ky50-ao"); free(samples); return 1; }
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        ssize_t written = write(fd, samples, n * 4);
        if (written < 0) perror("play");
        clock_gettime(CLOCK_MONOTONIC, &b);
        close(fd);
        rc = written != (ssize_t)(n * 4);
        fprintf(stderr, "PLAY bytes=%zd elapsed=%.3f s (includes lead/tail silence) rc=%d\n",
                written, (b.tv_sec-a.tv_sec) + (b.tv_nsec-a.tv_nsec)/1e9, rc);
    }
    free(samples);
    return rc;
}
