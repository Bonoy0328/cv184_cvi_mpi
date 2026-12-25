/* CV184X downlink VQE listening test. The output is exactly the 24 kHz
 * S16LE mono stream used by the MIC replay page, before ky50_play. */
#include <cvi_comm_aio.h>
#include <stddef.h>
#include <unistd.h>
#include "wave_reader.h"
#include "voice_rate.h"

/* Linux libcvi_ssp2.a backend used by libcvi_dnvqe. This SDK ships the
 * AO config but no Linux header for these three block-processing symbols. */
extern void *CviAud_DnAlgo_Init(int mask, void *config);
extern int CviAud_DnAlgo_Process(void *handle, short *in, short *out, int samples);
extern void CviAud_DnAlgo_DeInit(void *handle);
CVI_S32 cviaud_dbg;
_Static_assert(sizeof(AO_VQE_CONFIG_S) == 136 &&
               offsetof(AO_VQE_CONFIG_S, stHpfParam) == 48 &&
               offsetof(AO_VQE_CONFIG_S, stDrcExpander) == 112 &&
               VOICE_HOP == 160, "CV184X Linux DnVQE ABI");

/* Initialize even the disabled blocks. The SDK builds their handles at init.
 * The only active effect is the 70 Hz HPF from cvi_sample_audio.c. */
static AO_VQE_CONFIG_S config = {
    .s32WorkSampleRate = 16000, .s32channels = 1,
    .stHpfParam = {.type=E_FILTER_HPF, .f0=70, .Q=0.707f},
    .stEqParam = {.bandIdx=5, .freq=150, .QValue=0.707f, .gainDb=0},
    .stDrcCompressor = {.attackTimeMs=5, .releaseTimeMs=200, .thresholdDb=-2, .ratio=2},
    .stDrcLimiter = {.attackTimeMs=10, .releaseTimeMs=100, .thresholdDb=-2, .postGain=0},
    .stDrcExpander = {.attackTimeMs=5, .releaseTimeMs=180, .holdTimeMs=80,
                      .thresholdDb=-38, .minDb=-60, .ratio=2}
};

static int convert(FILE *out, const int16_t *pcm, unsigned n, void *handle)
{
    int16_t history[VOICE_HISTORY_SIZE] = {0};
    unsigned changed = 0, peak = 0, clipped = 0;
    for (unsigned pos = 0; pos < n; pos += VOICE_HOP) {
        int16_t in[VOICE_HOP] = {0}, filtered[VOICE_HOP] = {0}, replay[VOICE_HOP*3/2];
        unsigned count = n-pos < VOICE_HOP ? n-pos : VOICE_HOP;
        memcpy(in, pcm+pos, count*sizeof(*in));
        if (handle && CviAud_DnAlgo_Process(handle, in, filtered, VOICE_HOP) != VOICE_HOP) {
            fprintf(stderr, "DnVQE failed at sample %u\n", pos);
            return 1;
        }
        const int16_t *block = handle ? filtered : in;
        for (unsigned i = 0; i < count; ++i) {
            unsigned v = abs(block[i]);
            if (v > peak) peak = v;
            clipped += block[i] == INT16_MIN || block[i] == INT16_MAX;
            changed += block[i] != pcm[pos+i];
        }
        voice_16_to_24(history, block, replay);
        size_t len = (3 * count + 1) / 2;
        if (fwrite(replay, sizeof(*replay), len, out) != len) return 1;
    }
    fprintf(stderr, "DnVQE mask=%u samples=%u blocks=%u changed=%u peak=%u rails=%u\n",
            config.u32OpenMask, n, (n+VOICE_HOP-1)/VOICE_HOP, changed, peak, clipped);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3 || (strcmp(argv[1], "off") && strcmp(argv[1], "hpf"))) {
        fprintf(stderr, "Usage: %s off|hpf mono16k.wav > replay.s16le\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "off")) config.u32OpenMask = DNVQE_HPFILTER;

    /* The vendor code prints to stdout even with debugging disabled. */
    if (isatty(STDOUT_FILENO)) {
        fprintf(stderr, "Redirect the raw PCM output to a file or pipe.\n");
        return 2;
    }
    FILE *out = fdopen(dup(STDOUT_FILENO), "wb");
    if (!out || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) return 1;
    FILE *f = fopen(argv[2], "rb");
    if (!f) { perror("WAV"); return 1; }
    unsigned n = 0, rate = 0;
    int16_t *pcm = NULL;
    int rc = read_wave(f, &pcm, &n, &rate);
    fclose(f);
    if (rc || rate != 16000) {
        fprintf(stderr, "Need 16 kHz mono S16LE WAV, up to 60 seconds\n");
        free(pcm);
        return 1;
    }
    void *handle = NULL;
    if (config.u32OpenMask) {
        handle = CviAud_DnAlgo_Init(config.u32OpenMask, &config);
        if (!handle) { fprintf(stderr, "DnVQE init failed\n"); free(pcm); return 1; }
    }
    rc = convert(out, pcm, n, handle);
    if (handle) CviAud_DnAlgo_DeInit(handle);
    free(pcm);
    return fclose(out) || rc;
}
