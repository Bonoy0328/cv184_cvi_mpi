#ifndef KY50_UI_H
#define KY50_UI_H
#include <stdint.h>
#include <time.h>
#include "face_ir_calibration.h"
#include "device_license.h"
#include "intercom.h"
#include "display_light.h"
void ui_light_init(const char *dir,int (*backlight)(int),int (*white)(int));
const DisplayLight *ui_light_config(void);
int ui_light_commit(const DisplayLight *s);
int ui_light_preview(int level);
int ui_light_asleep(void);
void ui_call_update(struct call_view v);
#define UI_WIDTH 480
#define UI_HEIGHT 854
enum ui_page { UI_HOME, UI_MENU, UI_INPUT, UI_FEATURE, UI_TOUCH_TEST,
    UI_ADVANCED, UI_FACTORY, UI_SCREEN_TEST, UI_CAMERA_PREVIEW,
    UI_USERS, UI_USER_ID, UI_USER_NAME, UI_USER_TYPES, UI_PALM_ENROLL, UI_USERS_MANAGE, UI_PARAMETERS, UI_FACE_IR_CALIBRATE,
    /* Keep existing diagnostic page numbers after removing the old IO page. */
    UI_BOOT=18, UI_STANDBY, UI_SPEAKER, UI_TTS, UI_ETH, UI_WIFI, UI_WLAN, UI_MIC, UI_TAMPER,
    UI_RTC_TEST, UI_WIEGAND_TEST, UI_RS485, UI_RS232, UI_UART1, UI_USB_HOST,
    UI_DOOR, UI_ATTENDANCE, UI_QUERY, UI_DATA, UI_NET, UI_USB_TOOLS, UI_QR, UI_BELL,
    UI_ALARM, UI_PORT, UI_SHIFT, UI_DEPARTMENT, UI_RULES, UI_HISTORY, UI_STATS,
    UI_INFO, UI_LIGHT, UI_SOUND, UI_TIME, UI_DOWNLOAD, UI_UPLOAD, UI_USER_SEARCH, UI_DELAY,
    UI_INTERCOM_SETTINGS, /* Keep diagnostic IDs after removing the two admin pages. */
    UI_PIN_SET=59, UI_CARD_SET, UI_WAY,
    UI_CONFIRM, UI_ROLE, UI_PERIOD, UI_NUMBER_EDIT, UI_GROUP_LIST, UI_GROUP_EDIT, UI_WEEK,
    UI_PROFILE_TEXT, UI_GROUP_TEXT, UI_EMPLOYEE_EDIT, UI_BACKLIGHT_TEST, UI_WHITE_TEST,
    UI_USER_PROFILE, UI_DATA_CONFIRM };
enum ui_action { UI_ACTION_NONE, UI_ACTION_RGB, UI_ACTION_IR, UI_ACTION_DVP,
    UI_ACTION_RELAY, UI_ACTION_BELL, UI_ACTION_SPEAKER,
    UI_ACTION_WHITE_LIGHT, UI_ACTION_IR_LIGHT, UI_ACTION_FACE_IR_CALIBRATE, UI_ACTION_RTSP, UI_ACTION_IC, UI_ACTION_ID,
    UI_ACTION_WIFI, UI_ACTION_ETH, UI_ACTION_RTC, UI_ACTION_RTC_SET, UI_ACTION_TIME_SYNC,
    UI_ACTION_WG26, UI_ACTION_WG34, UI_ACTION_WG_RX, UI_ACTION_AUTHORIZE,
    UI_ACTION_TTS, UI_ACTION_TTS_STOP, UI_ACTION_WIFI_REPEAT, UI_ACTION_WIFI_STOP,
    UI_ACTION_MIC_RECORD, UI_ACTION_MIC_STOP, UI_ACTION_MIC_PLAY, UI_ACTION_TAMPER_RESET,
    UI_ACTION_BAUD, UI_ACTION_SERIAL_CLEAR, UI_ACTION_SERIAL_SEND, UI_ACTION_USB_RESCAN,
    UI_ACTION_MUTE, UI_ACTION_QUIETER, UI_ACTION_LOUDER, UI_ACTION_HANGUP,
    UI_ACTION_SPEAKER_STOP };
enum tamper_stage { TAMPER_WAIT, TAMPER_RELEASE_FIRST, TAMPER_PRESS, TAMPER_RELEASE,
    TAMPER_PASSED, TAMPER_BUSY, TAMPER_FAILED };
void ui_tamper_update(enum tamper_stage stage,int level);
struct wifi_report;
void ui_wifi_update(const struct wifi_report *report);
void ui_license_update(enum license_state state);
enum io_field { IO_WIFI, IO_ETH, IO_RTC, IO_TX, IO_RX, IO_KEY, IO_DOOR, IO_FIRE, IO_WG_LEVEL, IO_BELL, IO_FIELDS };
void ui_io_result(enum io_field field, const char *text);
/* All functions run in the UI thread. Snapshot is straight ARGB8888. */
int ui_init(void);
void ui_destroy(void);
void ui_pointer(int x, int y, int pressed);
void ui_cancel_pointer(void);
/* UI thread only. A physical event refreshes idle time or dismisses standby. */
enum ui_activity { UI_FACE_PRESENT, UI_HAND_PRESENT, UI_ID_PRESENT, UI_IC_PRESENT };
void ui_activity(enum ui_activity reason);
void ui_resume_boot_frame(void);
void ui_boot_tick(uint64_t now,int init_done);
void ui_idle_tick(uint64_t now);
void ui_update(int ethernet, time_t now, int camera_ok);
struct HandOverlay;
void ui_palm_angles(const struct HandOverlay *hand);
void ui_process(void);
void ui_render(void);
void ui_show(enum ui_page page, int feature);
enum ui_page ui_current_page(void);
const uint32_t *ui_pixels(void);
unsigned ui_generation(void);
int ui_time_text(time_t now, char *out, unsigned size);
int ui_carrier(const char *path);
uint64_t ui_monotonic_ms(void);
enum ui_action ui_take_action(void);
void ui_factory_status(const char *text);
enum speaker_state { SPK_IDLE, SPK_PLAYING, SPK_DONE, SPK_FAILED };
int ui_speaker_level(void);
const char *ui_speaker_track(void);
void ui_speaker_init(const char *dir);
const struct playback_settings *ui_speaker_settings(void);
void ui_speaker_state(enum speaker_state state);
enum mic_state { MIC_IDLE, MIC_RECORDING, MIC_READY, MIC_PLAYING, MIC_DONE,
    MIC_SHORT, MIC_FAILED, MIC_PLAY_FAILED, MIC_BUSY };
void ui_mic_state(enum mic_state state, unsigned duration_ms, unsigned peak);
int ui_mic_level(void);
enum tts_status { TTS_IDLE, TTS_SYNTH, TTS_PLAYING, TTS_DONE, TTS_FAILED, TTS_TOO_LONG, TTS_STOPPING };
void ui_tts_state(enum tts_status state);
const char *ui_tts_text(void);
int ui_tts_level(void);
void ui_tts_request(int stop);
uint64_t ui_tts_request_ms(void);
void ui_factory_lights(int white, int infrared);
/* -1 failed, 0 off, 1 starting, 2 running, 3 stopping. */
void ui_factory_rtsp(int state);
void ui_face_ir_calibration_status(const FaceIrCalibrationStatus *status);
void ui_set_source(const char *name);
void ui_access_poll(void);
struct AccessSnapshot;
/* Same immutable UI-thread copy used by the recognition label this frame. */
const struct AccessSnapshot *ui_access_state(void);
#endif
