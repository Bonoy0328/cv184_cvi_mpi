#ifndef KY50_TTS_TASK_H
#define KY50_TTS_TASK_H
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Single owner on the UI thread. No LVGL calls in the worker. */
int tts_start(const char *text);
/* Stream raw mono S16LE at 24 kHz to a socket. Caller closes its copy. */
int tts_start_stream(const char *text, int socket_fd);
/* Copies the name immediately. An empty name means an anonymous greeting. */
int tts_start_greeting(const char *name, int socket_fd);
int tts_has_pcm(void);
void tts_cancel(void);
/* 0 still running, 1 completed (WAV only for tts_start), negative errno on error. */
int tts_finish(int wait, FILE **wav);
#ifdef __cplusplus
}
#endif
#endif
