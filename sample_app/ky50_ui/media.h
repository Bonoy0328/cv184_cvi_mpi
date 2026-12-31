#ifndef KY50_MEDIA_H
#define KY50_MEDIA_H
#include <stdint.h>
#include "cvi_comm_video.h"
#include "settings.h"
#include "hand_overlay.h"
#include "ir_exposure.h"
extern const IrExposureBackend media_ir_exposure_backend;
int media_system_start(void);
void media_system_stop(void);
int media_camera_start(enum camera_source source);
int media_camera_start_mode(enum camera_source source,int all);
/* On parallel start the MIPI pair is mandatory. A missing DVP selects
 * RGB instead of DVP. Status is 0 only after a verified pipe2 frame. */
int media_camera_dvp_status(void);
/* Capture thread only. Retry an offline J7 while both MIPI pipes are live. */
int media_camera_probe_dvp(void);
int media_camera_get_dvp(VIDEO_FRAME_INFO_S *frame);
int media_camera_try_get_dvp(VIDEO_FRAME_INFO_S *frame);
int media_camera_release_dvp(VIDEO_FRAME_INFO_S *frame);
int media_camera_select_preview(enum camera_source source);
int media_camera_get(VIDEO_FRAME_INFO_S *frame);
int media_camera_release(VIDEO_FRAME_INFO_S *frame);
int media_camera_get_ir(VIDEO_FRAME_INFO_S *frame);
int media_ir_sample(const VIDEO_FRAME_INFO_S *frame,IrExposureSample *sample);
int media_camera_release_ir(VIDEO_FRAME_INFO_S *frame);
int media_camera_get_rgb(VIDEO_FRAME_INFO_S *frame);
int media_camera_release_rgb(VIDEO_FRAME_INFO_S *frame);
void media_camera_stop(void);
int media_scale_start(enum camera_source source);
int media_scale_select_preview(enum camera_source source);
int media_scale_start_mode(enum camera_source source,int compact);
int media_scale_frame(const VIDEO_FRAME_INFO_S *input,unsigned char *rgb,HandViewport *view,int monochrome);
int media_ir_half_frame(const VIDEO_FRAME_INFO_S *input,unsigned char *gray);
int media_rgb_half_frame(const VIDEO_FRAME_INFO_S *input,unsigned char *nv12);
int media_fingerprint_frame(const VIDEO_FRAME_INFO_S*,uint8_t*);
void media_scale_stop(void);
int media_face_color_nv12(const uint8_t *nv12,uint16_t width,uint16_t height,uint8_t *bgr,uint32_t stride);
void media_face_color_stop(void);
int media_display_has_splash(void);
int media_backlight(int level);
int media_rgb_lv(int *lv100);
int media_display_start(void);
enum { MEDIA_DISPLAY_RETRY = 1 }; /* Previous scanout still owns the VB. */
int media_display_present(const unsigned char *rgb,const uint32_t *argb);
void media_display_stop(void);
void media_display_snapshot(const char *path);
#endif
