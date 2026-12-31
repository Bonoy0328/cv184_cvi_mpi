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
#include "playback.h"
#include "voice_fx.h"
#include "ky50_stream.h"
#include "wave_reader.h"

#define RATE 48000u
static const struct playback_settings defaults = PLAYBACK_DEFAULTS;
static int16_t clear_taps[513];

static void select_filter(const struct playback_settings *s)
{
    _Static_assert(sizeof(low_taps)/sizeof(low_taps[0]) == 1+(PLAY_LOW_MAX-PLAY_LOW_MIN)/PLAY_LOW_STEP, "low range");
    _Static_assert(sizeof(high_delta)/sizeof(high_delta[0]) == 1+(PLAY_HIGH_MAX-PLAY_HIGH_MIN)/PLAY_HIGH_STEP, "high range");
    int lo = (s->low_hz - PLAY_LOW_MIN) / PLAY_LOW_STEP;
    int hi = (s->high_hz - PLAY_HIGH_MIN) / PLAY_HIGH_STEP;
    for (int i = 0; i <= 256; i++)
        clear_taps[i] = clear_taps[512-i] = low_taps[lo][i] + high_delta[hi][i];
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
static int playback_sample(const int16_t *mono, const int32_t *fx, unsigned frames, unsigned k, int filter)
{
    if (!filter && !(k & 1)) return fx ? fx[k / 2] : mono[k / 2];
    const int16_t *taps = filter ? clear_taps : flat_taps[0];
    unsigned count = (filter ? sizeof(clear_taps) : sizeof(flat_taps)) / sizeof(*taps);
    unsigned center = k + count / 2;
    unsigned first = center / 2 < frames ? center % 2 : center - 2 * (frames - 1);
    if (fx) {
        int64_t wide = 0;
        for (unsigned t = first; t < count && t <= center; t += 2)
            wide += (int64_t)fx[(center - t) / 2] * taps[t];
        return (int)((wide + 8192) >> 14);
    }
    int sum = 0;
    for (unsigned t = first; t < count && t <= center; t += 2)
        sum += mono[(center - t) / 2] * taps[t];
    return (sum + 8192) >> 14;
}

/* Limit both file and stream peaks before level scaling. A 2.5 ms
   block looks five blocks each way. Smoothing +/-5 ms keeps every
   contributing gain bounded by the current sample's peak constraint. */
static int limit_playback(int32_t *pcm, int n, const struct playback_settings *s)
{
    enum { BLOCK = 120, RADIUS = 5, HALF = 240, WIDTH = 2 * HALF + 1, Q = 32768 };
    _Static_assert((int64_t)PLAY_GAIN_MAX * Q * WIDTH / 100 <= INT32_MAX, "gain sum");
    int ceiling = INT16_MAX * s->peak_percent / 100;
    int blocks = (n + BLOCK - 1) / BLOCK;
    int *g = malloc(blocks * sizeof(*g));
    if (!g) return -1;
    for (int b = 0; b < blocks; ++b)
        g[b] = s->gain_percent * Q / 100;
    for (int b = 0; b < blocks; ++b) {
        int peak = 1;
        for (int i = b * BLOCK; i < (b+1) * BLOCK && i < n; ++i)
            if (abs(pcm[i]) > peak) peak = abs(pcm[i]);
        int cap = ceiling * Q / peak;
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

/* Preserve 30 ms of history for FIR + limiter. Round lookahead up to a
 * complete SDK hop so only EOF ever needs padding. Never feed history twice. */
static int stream_pcm(FILE *input, int dump_fd, int level, long long request_ms, const struct playback_settings *s)
{
    const char *kind = input==stdin ? "TTS" : "SPK";
    enum { STEP = 2400, SIDE = 720, AHEAD = (SIDE+DN_BLOCK-1)/DN_BLOCK*DN_BLOCK,
           CAP = STEP + SIDE + AHEAD };
    _Static_assert(STEP%DN_BLOCK==0 && STEP%60==0 && SIDE%60==0,"VQE and limiter phase");
    const unsigned ahead = s->dnvqe ? AHEAD : SIDE;
    int16_t mono[CAP];
    int32_t processed[CAP];
    int32_t *fx = s->dnvqe || s->fx.eq || s->fx.compress ? processed : NULL;
    struct voice_fx ctx;
    if (voice_fx_init(&ctx, &s->fx, s->dnvqe)) return 1;
    int32_t stereo[CAP * 2];
    unsigned kept = 0, left = 0, total = 0;
    int dump = dump_fd >= 0, fd = dump_fd, rc = 1;
    if (!dump) {
        /* Recognition keeps vision workers busy even after the first write.
         * Keep the 100 ms FIR blocks ahead of DMA for this one-shot player. */
        if (getpriority(PRIO_PROCESS, 0) > -5 && setpriority(PRIO_PROCESS, 0, -5))
            perror("stream nice");
    }
    for (;;) {
        size_t need = (left + STEP + ahead - kept) * 2;
        size_t bytes = fread(mono + kept, 1, need, input);
        if (ferror(input) || (bytes & 1)) goto out;
        unsigned frames = kept + bytes / 2;
        unsigned emit = bytes < need ? frames - left : STEP;
        if (!emit || total + emit > 60 * 24000) goto out;
        /* The driver aborts after 8 s with no queued PCM. A cold TTS model
         * can take longer. Only arm DMA once we have a valid first block,
         * overlapping DAC warm-up with DSP work, never with model loading. */
        if (!total && !dump) {
            fd = open("/dev/ky50-ao", O_WRONLY | O_CLOEXEC);
            if (fd < 0) { perror("stream open"); goto out; }
            if (ioctl(fd, KY50_STREAM_START)) { perror("stream start"); goto out; }
        }
        if (fx && voice_fx_process(&ctx,mono+kept,fx+kept,frames-kept)) goto out;
        for (unsigned i = 0; i < 2 * frames; ++i)
            stereo[i] = playback_sample(mono, fx, frames, i, s->filter);
        if (limit_playback(stereo, frames * 2, s) < 0) goto out;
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
            fprintf(stderr, "%s first_write_ms=%lld\n", kind, now_ms() - request_ms);
        }
        total += emit;
        if (bytes < need) break;
        kept = SIDE + ahead;
        if (fx) memmove(fx, fx + frames - kept, kept * sizeof(*fx));
        else memmove(mono, mono + frames - kept, kept * sizeof(*mono));
        left = SIDE;
    }
    if (!dump) {
        struct ky50_stream_stats stats;
        if (ioctl(fd, KY50_STREAM_DRAIN, &stats)) { perror("stream drain"); goto out; }
        fprintf(stderr, "%s first_dma_ms=%lld frames=%u gap_ms=%u total_ms=%lld\n",kind,
                stats.first_ns ? (long long)(stats.first_ns / 1000000) - request_ms : -1LL,
                stats.frames, stats.gaps * 20, now_ms() - request_ms);
        if (stats.frames != total * 2) goto out;
    }
    rc = 0;
out:
    if (!dump && fd >= 0) close(fd);
    voice_fx_close(&ctx);
    return rc;
}

static int positive(const char *arg, int max)
{
    if (!*arg || strspn(arg, "0123456789") != strlen(arg)) return 0;
    long n = strtol(arg, NULL, 10);
    return n >= 1 && n <= max ? (int)n : 0;
}

int main(int argc, char **argv)
{
    long long launch_ms = now_ms();
    int dump = argc > 1 && !strcmp(argv[1], "--stdout");
    int arg = 1 + dump;
    int speech = argc > arg && !strcmp(argv[arg], "--speech");
    int flat = argc > arg && !strcmp(argv[arg], "--flat");
    int tuned = flat || (argc > arg && !strcmp(argv[arg], "--clear"));
    struct playback_settings settings = defaults;
    /* The UI explicitly passes its saved choice. Preserve legacy CLI renders. */
    settings.dnvqe = 0;
    settings.filter = !flat;
    arg += speech || tuned;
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
    int gain_set = 0, peak_set = 0, low_set = 0, high_set = 0, fx_set = 0;
    int dn_set = 0;
    while (tuned && arg < argc) {
        if (!strcmp(argv[arg], "--gain")) {
            if (gain_set || arg + 1 >= argc) return 2;
            settings.gain_percent = positive(argv[arg + 1], PLAY_GAIN_MAX);
            gain_set = 1;
        } else if (!strcmp(argv[arg], "--peak")) {
            if (peak_set || arg + 1 >= argc) return 2;
            settings.peak_percent = positive(argv[arg + 1], PLAY_PEAK_MAX);
            peak_set = 1;
        } else if (!strcmp(argv[arg], "--low-hz")) {
            if (low_set || arg + 1 >= argc) return 2;
            settings.low_hz = positive(argv[arg + 1], PLAY_LOW_MAX);
            low_set = 1;
        } else if (!strcmp(argv[arg], "--high-hz")) {
            if (high_set || arg + 1 >= argc) return 2;
            settings.high_hz = positive(argv[arg + 1], PLAY_HIGH_MAX);
            high_set = 1;
        } else if (!strcmp(argv[arg], "--dnvqe")) {
            if (dn_set || arg+1 >= argc || (strcmp(argv[arg+1],"1") && strcmp(argv[arg+1],"0"))) return 2;
            settings.dnvqe = argv[arg+1][0] == '1';
            dn_set = 1;
        } else if (!strcmp(argv[arg], "--fx")) {
            if (fx_set || arg+1 >= argc || playback_fx_parse(argv[arg+1],&settings.fx)) return 2;
            fx_set = 1;
        } else break;
        arg += 2;
    }
    if (!playback_valid(&settings)) return 2;
    /* The SDK prints to stdout, including during initialization. Keep the
     * binary PCM sink separate even for --stdout --stream. */
    int dump_fd = dump ? STDOUT_FILENO : -1;
    if (dump && settings.dnvqe) {
        dump_fd = dup(STDOUT_FILENO);
        if (dump_fd < 0 || dup2(STDERR_FILENO,STDOUT_FILENO)<0) return 1;
    }
    if (tuned && !flat) select_filter(&settings);
    if (tuned && argc == arg + 2 && !strcmp(argv[arg], "--stream")) {
        char *end;
        long long start = strtoll(argv[arg+1], &end, 10);
        if (!*argv[arg+1] || *end || start < 0) return 2;
        return stream_pcm(stdin, dump_fd, level, start ? start : now_ms(), &settings);
    }
    long gain = tuned ? settings.gain_percent : 100;
    if (argc == arg + 2) {
        if (gain_set) return 2;
        gain = positive(argv[arg + 1], 200); /* legacy positional gain */
    }
    if ((argc != arg + 1 && argc != arg + 2) || gain < 1) {
        fprintf(stderr, "Usage: %s [--stdout] [--speech|--clear|--flat] [--level 1..8] "
                "[--gain 1..%d] [--peak 1..100] [--low-hz N] [--high-hz N] "
                "[--dnvqe 0|1] [--fx eq,drc,hz:db:q10,...] (mono.wav [1..200] | --stream start_ms)\n",
                argv[0], PLAY_GAIN_MAX);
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
    if ((speech || tuned) && rate != 24000) {
        fprintf(stderr, "Speech, clear and flat modes require 24 kHz input\n");
        free(mono);
        return 1;
    }
    /* Factory WAV: validate the RIFF first, then render in the same short
     * periods as speech. Keep --stdout as the independent whole-file check. */
    if (dn_set && !dump) {
        FILE *pcm=fmemopen(mono,frames*sizeof(*mono),"rb");
        settings.gain_percent=(int)gain;
        rc=pcm ? stream_pcm(pcm,-1,level,launch_ms,&settings) : 1;
        if (pcm) fclose(pcm);
        free(mono);
        return rc;
    }
    /* The CV184X DAC driver has no 24 kHz mode. Interpolate at an integer
       ratio and duplicate the samples so the wired right channel gets audio. */
    unsigned ratio = RATE / rate, n = frames * ratio;
    int32_t *samples = malloc(n * sizeof(*samples));
    if (!samples) { perror("PCM"); free(mono); return 1; }
    int32_t *fx = NULL;
    if (settings.dnvqe || settings.fx.eq || settings.fx.compress) {
        struct voice_fx ctx = {0};
        fx = malloc(frames * sizeof(*fx));
        int failed = !fx || voice_fx_init(&ctx,&settings.fx,settings.dnvqe) ||
                     voice_fx_process(&ctx,mono,fx,frames);
        voice_fx_close(&ctx);
        if (failed) {
            fprintf(stderr,"DSP processing failed\n");
            free(mono); free(fx); free(samples);
            return 1;
        }
    }
    int peak = 0;
    for (unsigned i = 0, k = 0; i < frames; ++i) {
        int a = mono[i], b = i + 1 < frames ? mono[i + 1] : a;
        for (int j = 0; j < (int)ratio; ++j, ++k) {
            if (tuned)
                samples[k] = playback_sample(mono, fx, frames, k, settings.filter);
            else if (speech)
                samples[k] = speech_sample(mono, frames, k);
            else
                samples[k] = a + (b - a) * j / (int)ratio;
            if (abs(samples[k]) > peak) peak = abs(samples[k]);
        }
    }
    free(fx);
    free(mono);
    if (tuned) {
        settings.gain_percent = (int)gain;
        peak = limit_playback(samples, n, &settings);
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
        int32_t sample = tuned ? samples[i] : samples[i] * gain / 100;
        uint16_t s = (uint16_t)(sample * level / 8);
        samples[i] = (int32_t)((uint32_t)s << 16 | s);
    }
    fprintf(stderr, "WAV %u Hz mono S16LE -> 48000 Hz stereo frames=%u duration=%.4f s filter=%s gain=%ld%% peak=%d\n",
            rate, n, (double)n / RATE, flat ? "flat" : tuned ? "clear" : speech ? "speech" : "linear", gain, peak);
    if (dump) {
        FILE *sink = dump_fd==STDOUT_FILENO ? stdout : fdopen(dump_fd,"wb");
        rc = !sink || fwrite(samples, 4, n, sink) != n || fflush(sink);
        if (sink && sink!=stdout && fclose(sink)) rc=1;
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
