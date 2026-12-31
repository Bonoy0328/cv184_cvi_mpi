#ifndef KY50_SETTINGS_H
#define KY50_SETTINGS_H
#include "../ky50_audio/playback.h"
int playback_load(const char *dir,struct playback_settings *s);
int playback_save(const char *dir,const struct playback_settings *s);
enum camera_source { CAMERA_RGB, CAMERA_IR, CAMERA_DVP, CAMERA_SOURCE_COUNT };
const char *camera_source_name(enum camera_source source);
int settings_load(const char *dir,enum camera_source *source);
int settings_save(const char *dir,enum camera_source source);
#endif
