#include "ky50_features.h"
#include "media.h"
#include "ui.h"
#include "sip_ui.h"
#include "user_ui.h"
#include "input.h"
#include "factory.h"
#include "factory_mic.h"
#include "factory_io.h"
#include "factory_ports.h"
#include "rtc_clock.h"
#include "card_reader.h"
#include "rtsp_stream.h"
#include "relay_control.h"
#include "hand_overlay.h"
#include "access.h"
#include "biometric_worker.h"
#include "palm_queue.h"
#include <sys/resource.h>
#include <pthread.h>
#include <stdatomic.h>
#include <signal.h>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#if KY50_ISP_TUNING
#include <errno.h>
#include <spawn.h>
#include <sys/wait.h>
#endif

static volatile sig_atomic_t quit;
/* Only startup timings go to the serial console. Keep SDK output in the log. */
static void startup_timing(const char *stage,uint64_t ms,const char *field,uint64_t value)
{
    char line[128];
    snprintf(line,sizeof(line),"STARTUP %s_ms=%llu %s=%llu",stage,
             (unsigned long long)ms,field,(unsigned long long)value);
    puts(line);
    if(getenv("KY50_BOOT_TRACE")) {
        int fd=open("/dev/console",O_WRONLY|O_CLOEXEC|O_NOCTTY|O_NONBLOCK);
        if(fd>=0) {dprintf(fd,"KY50: %s\n",line);close(fd);}
    }
}
static volatile sig_atomic_t snapshot_requested,page_test_requested;
static atomic_int worker_stop;
/* One-shot completion includes the unlicensed and no-algorithm paths. */
static atomic_int startup_complete;
static atomic_int needs_license;
static atomic_int face_activity,hand_activity;
#if KY50_UI_VERSION == 2
static atomic_int lv_sample;
static int test_white_light(int level)
{
    int rc=factory_light_pwm(0,level);
    ui_factory_lights(factory_light_state(FACTORY_LIGHT_WHITE),factory_light_state(FACTORY_LIGHT_IR));
    return rc;
}
/* Consume presence events on the same thread as card/idle and GPIO control. */
static void auto_light(enum ui_page page,uint64_t now,int present)
{
    static LightMeter meter;
    static int output,manual;
    static uint64_t retry,show_at;
    const DisplayLight *cfg=ui_light_config();
    int sample=atomic_exchange(&lv_sample,0);
    if(sample){
        light_sample(&meter,sample-10000,now);
        if(now>=show_at && (page==UI_LIGHT || getenv("KY50_LIGHT_TRACE"))){
            printf("LIGHT rgb_lv100=%d avg=%d white=%d\n",sample-10000,meter.lv100,output);
            show_at=now+1000;
        }
    }
    int call=0;
#if KY50_LCD_RST_K13
    if(page==UI_BELL){
        enum call_state state=call_status().state;
        call=state>=CALL_DIALING && state<CALL_ENDING;
    }
#endif
    int enabled=page==UI_HOME || page==UI_STANDBY || page==UI_PALM_ENROLL || call;
    int desired=light_target(&meter,cfg,now,present,call,enabled && !KY50_ISP_TUNING);
    if(page==UI_FACTORY || page==UI_CAMERA_PREVIEW || page==UI_BACKLIGHT_TEST || page==UI_WHITE_TEST){
        manual=1;
        return;
    }
    if(manual){
        manual=0;
        output=factory_light_state(FACTORY_LIGHT_WHITE)>0?-1:0;
    }
    if(output==desired || now<retry)return;
    if(factory_light_pwm(0,desired)){
        factory_light_pwm(0,0);
        output=-1;retry=now+3000;
        return;
    }
    output=desired;
    ui_factory_lights(!!output,factory_light_state(FACTORY_LIGHT_IR));
    printf("LIGHT white=%d rgb_lv100=%d page=%d\n",output,meter.lv100,page);
}
#endif
static atomic_int source_request,source_current,source_busy,source_result;
static atomic_int rtsp_request=-1,rtsp_state;
static int finger_enabled;
static atomic_int dvp_online;
static uint64_t dvp_last_ms; /* capture thread only */
static int rtsp_mode; /* capture thread only */
static const char *settings_dir="/mnt/cfg/ky50-ui";
static const char *pva_config="pva/pvaConf.json";
static const char *user_data_dir="/mnt/system/ky50-data";
static int algorithms_enabled=1,frame_hand_state;
static atomic_int pva_ready,inference_stop,detection_gap;
static atomic_int on_bell,on_keypad;
static atomic_int result_stop;
static atomic_uint media_epoch;
static pthread_mutex_t algorithm_lock=PTHREAD_MUTEX_INITIALIZER;
static PalmQueue palm_queue;
static HandOverlayState overlay_state,face_overlay_state;
static int face_enabled, queue_initialized;
static unsigned overlay_epoch;
static atomic_int hand_dump_requested;
static unsigned hand_frames,hand_hits,ir_failures;
static unsigned face_frames,face_hits,face_errors;
static uint64_t hand_time_us;

static pthread_mutex_t video_lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned char *latest;
static uint64_t video_ms;
static unsigned frames;
static int trace_stall;
static void signal_stop(int s) { (void)s;quit=1; }
static void signal_snapshot(int s) { (void)s;snapshot_requested=1; }
static void signal_page_test(int s) { (void)s;page_test_requested=1; }
/* Diagnostic only: real LVGL pointer callbacks, with video still running.
 * This does not replace the separate physical-finger acceptance test. */
static int page_test_step(uint64_t now)
{
    static unsigned step;
    static int active,down;
    static uint64_t next;
    static int x,y;
    if(page_test_requested) {
        page_test_requested=0;active=1;step=0;down=0;next=now+200;
        ui_show(UI_HOME,0);printf("PAGE_TEST start cycles=100 synthetic_pointer\n");
    }
    if(!active||now<next) return 0;
    unsigned phase=step%4,feature=(step/4)%8;
    if(!down) {
#if KY50_UI_VERSION == 2
        x=phase==0?404:phase==1?(feature==0||feature==7?240:128+((feature-1)%2)*224):44;
        y=phase==0?775:phase==1?(feature==0?185:feature==7?782:355+((feature-1)/2)*149):44;
#else
        int placeholder=feature>0&&feature<6&&feature!=3;
        x=phase==0?390:phase==1?110+(feature%2)*224:phase==2&&placeholder?240:52;
        y=phase==0?790:phase==1?230+(feature/2)*158:phase==2&&placeholder?522:100;
#endif
        ui_pointer(x,y,1);down=1;next=now+40;
    } else {
        ui_pointer(x,y,0);down=0;next=now+100;
#if KY50_UI_VERSION == 2
        const enum ui_page pages[]={UI_USERS,UI_DOOR,UI_ATTENDANCE,UI_QUERY,UI_DATA,UI_NET,UI_USB_TOOLS,UI_ADVANCED};
        enum ui_page expected[]={UI_MENU,pages[feature],UI_MENU,UI_HOME};
#else
        enum ui_page expected[]={UI_MENU,feature==7?UI_ADVANCED:feature==0?UI_USERS:UI_FEATURE,UI_MENU,UI_HOME};
#endif
        if(ui_current_page()!=expected[phase]) {
            printf("PAGE_TEST FAILED step=%u page=%d\n",step,ui_current_page());active=0;return -1;
        }
        if(++step==400) { active=0;printf("PAGE_TEST PASS cycles=100 transitions=400\n"); }
    }
    return 0;
}
/* Diagnostics retain the exact IR input / selected preview pair. Normal
 * preview runs independently and draws the most recent non-expired result. */
static void dump_hand_frame(const unsigned char *yuv,const unsigned char *rgb,
                            const HandPoseRes_t *pose,int found,enum camera_source preview,
                            const HandViewport *view)
{
    FILE *f=fopen("/tmp/ky50-ui/palm-ir.pgm","wb");
    if(f) { fprintf(f,"P5\n540 960\n255\n");fwrite(yuv,1,HAND_INPUT_WIDTH*HAND_INPUT_HEIGHT,f);fclose(f); }
    f=fopen("/tmp/ky50-ui/palm-overlay.ppm","wb");
    if(f) { fprintf(f,"P6\n480 854\n255\n");fwrite(rgb,3,UI_WIDTH*UI_HEIGHT,f);fclose(f); }
    f=fopen("/tmp/ky50-ui/palm-result.json","w");
    if(f) {
        fprintf(f,"{\"algorithm_source\":\"IR\",\"pipe\":0,\"preview\":\"%s\",\"width\":540,\"height\":960,\"found\":%d,\"status\":%d,\"rect\":[%u,%u,%u,%u],\"keypoints\":[",
            camera_source_name(preview),found,pose->status,pose->rect.centerX,pose->rect.centerY,
            pose->rect.centerWidth,pose->rect.centerHeight);
        for(int i=0;i<14;++i) fprintf(f,"%s%u",i?",":"",pose->keypoints[i]);
        fprintf(f,"],\"viewport\":{\"scaled_width\":%u,\"scaled_height\":%u,\"crop_x\":%d,\"crop_y\":%d}",
            view->scaled_width,view->scaled_height,view->crop_x,view->crop_y);
        if(found>0) {
            HandPoseRes_t copy=*pose;HandOverlay drawing;
            if(!hand_map(&copy,view,&drawing)) {
                fprintf(f,",\"screen_rect\":[%d,%d,%d,%d],\"screen_keypoints\":[",
                    drawing.left,drawing.top,drawing.right,drawing.bottom);
                for(int i=0;i<14;++i) fprintf(f,"%s%d",i?",":"",drawing.points[i]);
                fprintf(f,"]");
            }
        }
        fprintf(f,"}\n");fclose(f);
    }
    printf("PALM_DUMP source=IR pipe=0 preview=%s found=%d\n",camera_source_name(preview),found);
}
static uint64_t monotonic_us(void)
{
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
/* Explicit, bounded DVP-only diagnostic. Never enabled during normal startup.
 * The operator must arrange an empty collector before setting this directory.
 * No RGB/IR frame, template, or qualified fingerprint is saved. */
static void finger_empty_diagnostic(const PalmFrame *frame,int status)
{
    const char *dir=getenv("KY50_FINGER_EMPTY_DIAG");
    static unsigned empty,small;static uint64_t started,last_id;static int done;
    if(!dir||!*dir||done||!frame->have_finger||!frame->finger_id)return;
    uint64_t now=monotonic_us();if(!started)started=now;
    if(now-started>=60000000||(empty>=8&&small>=16)) {
        printf("FINGER_EMPTY_DIAG done empty=%u small=%u\n",empty,small);done=1;return;
    }
    if(frame->finger_id==last_id)return;
    last_id=frame->finger_id;
    unsigned *count=status==STATUS_FINGERPRINT_NO_FINGER?&empty:status==STATUS_FINGERPRINT_AREA_TOO_SMALL?&small:NULL;
    if(!count||*count>=(status==STATUS_FINGERPRINT_NO_FINGER?8u:16u))return;
    char path[512];int n=snprintf(path,sizeof(path),"%s/status%d_%llu.gray",dir,status,(unsigned long long)frame->finger_id);
    if(n<0||(size_t)n>=sizeof(path)){done=1;return;}
    FILE *f=fopen(path,"wbx");if(!f){perror("FINGER_EMPTY_DIAG open");done=1;return;}
    size_t bytes=fwrite(frame->finger_gray,1,FINGER_BYTES,f);int rc=fclose(f);
    if(bytes!=FINGER_BYTES||rc){unlink(path);done=1;fprintf(stderr,"FINGER_EMPTY_DIAG write failed\n");return;}
    ++*count;printf("FINGER_EMPTY_DIAG saved status=%d sample_id=%llu\n",status,(unsigned long long)frame->finger_id);
}
typedef struct { uint64_t total,max;unsigned count; } Perf;
static Perf cap_perf[7],algorithm_perf[3],ui_perf[3];
static void perf_add(Perf *p,uint64_t us) { p->total+=us;if(us>p->max)p->max=us;++p->count; }
static void perf_log(const char *name,Perf *p) {
    printf("PERF %s n=%u avg_ms=%.2f max_ms=%.2f\n",name,p->count,p->count?p->total/(1000.0*p->count):0,p->max/1000.0);
    memset(p,0,sizeof(*p));
}
static void hide_overlay(void)
{
    pthread_mutex_lock(&video_lock);hand_overlay_reset(&overlay_state);hand_overlay_reset(&face_overlay_state);pthread_mutex_unlock(&video_lock);
}
static void *result_worker(void *unused)
{
    (void)unused;
    if(setpriority(PRIO_PROCESS,0,1))perror("BIO result consumer nice");
    while(!atomic_load(&result_stop)&&!atomic_load(&worker_stop)) {
        if(!bio_worker_wait_result(50))continue;
        pthread_mutex_lock(&algorithm_lock);
        if(!atomic_load(&result_stop)&&!atomic_load(&worker_stop)) {
            if(atomic_exchange(&detection_gap,0)){access_detection_gap();hide_overlay();}
            access_consume_results(ui_monotonic_ms());
        }
        pthread_mutex_unlock(&algorithm_lock);
    }
    return NULL;
}
static void finish_startup(void)
{
    startup_timing("init_done",ui_monotonic_ms(),"biometrics",atomic_load(&pva_ready));
    atomic_store(&startup_complete,1);
}
static void *inference_worker(void *unused)
{
    (void)unused;PalmFrame frame;
    if(!KY50_BIOMETRICS || !atomic_load(&pva_ready)) {
        /* Profile management must stay responsive even without any algorithm. */
        finish_startup();
        while(!atomic_load(&inference_stop)&&!atomic_load(&worker_stop)) {
            pthread_mutex_lock(&algorithm_lock);
            access_poll(ui_monotonic_ms());
            pthread_mutex_unlock(&algorithm_lock);
            usleep(20000);
        }
        return NULL;
    }
    if(palm_frame_init(&frame)){atomic_store(&worker_stop,2);return NULL;}
    /* Linux nice is per-thread: UI and live capture keep normal priority. */
    if(setpriority(PRIO_PROCESS,0,3))perror("PALM worker nice");
    if(atomic_load(&pva_ready)&&access_start_async()){fprintf(stderr,"BIO worker start failed\n");palm_frame_free(&frame);atomic_store(&worker_stop,2);return NULL;}
    pthread_t results;int results_started=0;
    if(atomic_load(&pva_ready)) {
        if(pthread_create(&results,NULL,result_worker,NULL)){
            fprintf(stderr,"BIO result consumer start failed\n");palm_frame_free(&frame);atomic_store(&worker_stop,2);return NULL;
        }
        results_started=1;
    }
    finish_startup();
    uint64_t hand_log=ui_monotonic_ms()+5000;
    unsigned last_hand_frames=0,last_hand_hits=0;uint64_t last_hand_us=0;
    int previous_found=-99,previous_quality=-99,calibration_was_active=0;
    int previous_finger_status=-99;unsigned finger_observations=0;
    while(!atomic_load(&inference_stop)&&!atomic_load(&worker_stop)) {
        int have=palm_queue_take(&palm_queue,&frame);
        pthread_mutex_lock(&algorithm_lock);
        uint64_t now=ui_monotonic_ms();access_poll(now);
        if(atomic_exchange(&detection_gap,0)){access_detection_gap();hide_overlay();}
        if(have&&frame.epoch==atomic_load(&media_epoch)&&atomic_load(&pva_ready)) {
            if(now<frame.captured_ms||now-frame.captured_ms>250) {
                access_detection_gap();hide_overlay();
            } else {
                HandPoseRes_t pose={0};uint64_t begin=monotonic_us();
                /* Pose uses owned CPU images. Camera transitions may invalidate
                 * their epoch, but model teardown joins this thread first. */
                pthread_mutex_unlock(&algorithm_lock);
                FingerprintRes_t finger_res={0};
                int finger_status=KY50_ENABLE_FINGERPRINT&&finger_enabled&&frame.have_finger?ky50_finger_backend.detect(frame.finger_gray,FINGER_WIDTH,FINGER_HEIGHT,frame.finger_id,&finger_res):STATUS_FINGERPRINT_DEVICE_FAILED;
                finger_empty_diagnostic(&frame,finger_status);
                if(finger_enabled&&atomic_load(&dvp_online)&&(finger_status!=previous_finger_status||++finger_observations%60==0)) {
                    printf("FINGER_PRESENCE status=%d present=%d qualified=%d sample_id=%llu elapsed_us=%llu\n",finger_status,finger_status==STATUS_OK||finger_status==STATUS_FINGERPRINT_AREA_TOO_SMALL,finger_status==STATUS_OK,
                        (unsigned long long)frame.finger_id,(unsigned long long)(monotonic_us()-begin));previous_finger_status=finger_status;
                }
                pthread_mutex_lock(&algorithm_lock);
                if(frame.epoch!=atomic_load(&media_epoch))goto stale_frame;
                if(finger_enabled&&atomic_load(&dvp_online)) {
                    access_observe_finger(finger_status==STATUS_OK?1:finger_status==STATUS_FINGERPRINT_AREA_TOO_SMALL?2:finger_status==STATUS_FINGERPRINT_NO_FINGER?0:-1,frame.finger_id,ui_monotonic_ms());
                    if(!face_ir_calibration_active())access_fingerprint_frame(frame.finger_gray,FINGER_WIDTH,FINGER_HEIGHT,frame.finger_id,frame.source==CAMERA_DVP,ui_monotonic_ms());
                }
                pthread_mutex_unlock(&algorithm_lock);
                int raw_found=0;
                if(KY50_ENABLE_PALM)
                    raw_found=frame.have_ir?handpose_detect(frame.yuv,HAND_INPUT_WIDTH,HAND_INPUT_HEIGHT,&pose):-1;
                uint64_t hand_elapsed=monotonic_us()-begin;
                pthread_mutex_lock(&algorithm_lock);
                if(frame.epoch!=atomic_load(&media_epoch))goto stale_frame;
                if(raw_found>0) atomic_store(&hand_activity,1);
                access_observe_hand(raw_found,ui_monotonic_ms());
                pthread_mutex_unlock(&algorithm_lock);
                FacePoseRes_t face_pose={0};
                int raw_face=0;
                if(KY50_ENABLE_FACE&&face_enabled)
                    raw_face=frame.have_face?facepose_detect(frame.face_nv12,HAND_INPUT_WIDTH,HAND_INPUT_HEIGHT,&face_pose):-1;
                pthread_mutex_lock(&algorithm_lock);
                if(frame.epoch!=atomic_load(&media_epoch))goto stale_frame;
                if(raw_face>0) atomic_store(&face_activity,1);
                /* Detect both on their own camera data, regardless of priority.
                 * Only the raw hand result selects the recognition modality. */
                FacePoseRes_t face_copy=face_pose;face_pose.sharpness=-2;
                if(frame.have_face){++face_frames;if(raw_face>0)++face_hits;else if(raw_face<0)++face_errors;}
                uint64_t elapsed=monotonic_us()-begin;
                /* Publish geometry before any database or result processing.
                 * Feature quality is a separate, recent-session annotation. */
                HandOverlay early_hand,early_face;
                HandPoseRes_t early_pose=pose;early_pose.status=-1;
                FacePoseRes_t early_face_pose=face_pose;early_face_pose.status=-1;
                int early_h=frame.source!=CAMERA_DVP&&raw_found>0&&!hand_map(&early_pose,&frame.view,&early_hand);
                int early_f=frame.source!=CAMERA_DVP&&raw_face>0&&!face_map(&early_face_pose,&frame.view,&early_face);
                pthread_mutex_lock(&video_lock);
                if(early_h&&overlay_state.valid)early_hand.status=overlay_state.drawing.status;
                if(early_f&&face_overlay_state.valid)early_face.status=face_overlay_state.drawing.status;
                hand_overlay_update(&overlay_state,early_h?&early_hand:NULL,raw_found==0?0:early_h?1:-1,ui_monotonic_ms());
                hand_overlay_update(&face_overlay_state,early_f?&early_face:NULL,raw_face==0?0:early_f?1:-1,ui_monotonic_ms());
                if(frame.source==CAMERA_DVP){hand_overlay_reset(&overlay_state);hand_overlay_reset(&face_overlay_state);}
                overlay_epoch=frame.epoch;
                pthread_mutex_unlock(&video_lock);
                hand_time_us+=hand_elapsed;++hand_frames;perf_add(&algorithm_perf[0],elapsed);
                /* The algorithm owns its YUV buffer until this whole call is
                 * finished. Drawing gets a separate, unmodified geometry copy. */
                HandPoseRes_t draw_copy=pose;begin=monotonic_us();
                access_set_ir_sample(&frame.ir_sample);
                access_set_face_pair(&frame.face_pair);
                int calibrating=face_ir_calibration_active();
                if(calibrating) {
                    if(!calibration_was_active)access_detection_gap();
                    PvaFaceGeometry ir_geometry={0};
                    int ir_found=KY50_ENABLE_FACE&&raw_face>0&&frame.have_ir&&face_ir_pair_valid(&frame.face_pair)?
                        facepose_detect_ir(frame.yuv,HAND_INPUT_WIDTH,HAND_INPUT_HEIGHT,&ir_geometry):0;
                    face_ir_calibration_feed(raw_face>0?&face_pose:NULL,ir_found>0?&ir_geometry:NULL,
                        HAND_INPUT_WIDTH,HAND_INPUT_HEIGHT,&frame.face_pair,ui_monotonic_ms());
                } else {
                    if(calibration_was_active){access_detection_gap();printf("FACE_IR_CAL resumed\n");}
                    access_biometrics_frame(frame.have_ir?frame.yuv:NULL,frame.face_nv12,HAND_INPUT_WIDTH,HAND_INPUT_HEIGHT,
                        &pose,raw_found,&face_pose,raw_face,frame.source==CAMERA_RGB,ui_monotonic_ms());
                }
                calibration_was_active=calibrating;
                int found=raw_found>0;
                face_copy.status=face_pose.status==STATUS_OK&&face_pose.sharpness==-2?-1:face_pose.status;
                HandOverlay face_drawing;
                int face_visible=frame.source!=CAMERA_DVP&&raw_face>0&&!face_map(&face_copy,&frame.view,&face_drawing);
                perf_add(&algorithm_perf[1],monotonic_us()-begin);
                draw_copy.status=pose.status;
                if(found!=previous_found||(found>0&&pose.status!=previous_quality)) {
                    printf("PALM_QUALITY found=%d status=%d sample=%s raw_found=%d age_ms=%llu\n",found,pose.status,
                        found<=0?"hidden":pose.status==STATUS_OK?"green":"red",raw_found,
                        (unsigned long long)(ui_monotonic_ms()-frame.captured_ms));
                    previous_found=found;previous_quality=pose.status;
                }
                perf_add(&algorithm_perf[2],(ui_monotonic_ms()-frame.captured_ms)*1000);
                HandOverlay drawing;int visible=frame.source!=CAMERA_DVP&&found>0&&!hand_map(&draw_copy,&frame.view,&drawing);
                pthread_mutex_lock(&video_lock);
                /* Do not count a miss twice or replace this frame's geometry
                 * with coordinates belonging to a completed background job. */
                if(visible&&overlay_state.valid)overlay_state.drawing.status=drawing.status;
                if(face_visible&&face_overlay_state.valid)face_overlay_state.drawing.status=face_drawing.status;
                pthread_mutex_unlock(&video_lock);
                if(raw_found<0){if(frame.have_ir)atomic_store(&pva_ready,0);frame_hand_state=-1;}
                else {frame_hand_state=found?2:1;if(found)++hand_hits;}
                if(frame.dump) {
                    if(face_visible)face_draw(frame.rgb,UI_WIDTH,UI_HEIGHT,&face_drawing);
                    if(visible)hand_draw(frame.rgb,UI_WIDTH,UI_HEIGHT,&drawing);
                    dump_hand_frame(frame.yuv,frame.rgb,&draw_copy,found,frame.source,&frame.view);
                }
            }
        }
        goto frame_done;
stale_frame:
        access_detection_gap();hide_overlay();
frame_done:
        now=ui_monotonic_ms();
        access_idle_maintenance(now);
        if(now>=hand_log) {
            unsigned n=hand_frames-last_hand_frames;
            printf("PALM_STATS source=IR pipe=0 input=540x960 Y-only uncropped frames=%u hits=%u infer_ms=%.2f state=%d\n",
                n,hand_hits-last_hand_hits,n?(hand_time_us-last_hand_us)/(1000.0*n):0,frame_hand_state);
            printf("FACE_STATS source=RGB pipe=1 input=540x960 NV12 frames=%u hits=%u errors=%u\n",face_frames,face_hits,face_errors);
            access_log_pipeline();perf_log("biometric.detect",&algorithm_perf[0]);perf_log("palm.access",&algorithm_perf[1]);perf_log("palm.age",&algorithm_perf[2]);
            pthread_mutex_lock(&palm_queue.lock);
            printf("PALM_QUEUE posted=%u taken=%u replaced=%u depth=%d\n",palm_queue.posted,palm_queue.taken,palm_queue.replaced,palm_queue.ready);
            pthread_mutex_unlock(&palm_queue.lock);
            last_hand_frames=hand_frames;last_hand_hits=hand_hits;last_hand_us=hand_time_us;hand_log=now+5000;
        }
        pthread_mutex_unlock(&algorithm_lock);
        if(!have)usleep(3000);
    }
    atomic_store(&result_stop,1);if(results_started)pthread_join(results,NULL);
    palm_frame_free(&frame);return NULL;
}
static void set_dvp_online(int online)
{
    if(online)dvp_last_ms=ui_monotonic_ms();
    pthread_mutex_lock(&algorithm_lock);
    atomic_store(&dvp_online,online);
    if(finger_enabled)access_set_finger_online(online);
    pthread_mutex_unlock(&algorithm_lock);
}
static int capture_rgb(enum camera_source source,unsigned char *rgb,unsigned char *ir_yuv,unsigned char *face_nv12)
{
    IrExposureSample ir_sample={0};FaceIrPair pair={0};
    static uint8_t finger_gray[FINGER_BYTES];
    static uint64_t finger_sequence,last_finger_pts,finger_cached_ms;
    static unsigned finger_epoch;
    unsigned epoch=atomic_load(&media_epoch);
    if(epoch!=finger_epoch){finger_cached_ms=0;finger_epoch=epoch;}
    uint64_t finger_id=0;int have_finger=0;
    int calling=KY50_LCD_RST_K13&&atomic_load(&on_bell);
    int want_video=KY50_LCD_RST_K13&&call_wants_rgb();
    int drain_ir=atomic_load(&pva_ready)&&(KY50_ENABLE_PALM||face_enabled);
    /* Keep all camera queues and streaming alive. The opaque PIN page
     * doesn't consume detection results. Give that CPU budget to Argon2. */
    int keypad=atomic_load(&on_keypad);
    int need_ir=drain_ir&&!calling&&!keypad;
    int need_face=face_enabled&&!calling&&!keypad;
    VIDEO_FRAME_INFO_S f={0};int have_ir=0,have_face=0;uint64_t tick=monotonic_us();
    int rc=media_camera_get(&f);
    if(rc){atomic_store(&detection_gap,1);hide_overlay();return rc;}
    uint64_t captured_ms=ui_monotonic_ms();
#if KY50_UI_VERSION == 2 && !KY50_ISP_TUNING
    static uint64_t next_sample;
    if(captured_ms>=next_sample){
        int value;
        if(!media_rgb_lv(&value))atomic_store(&lv_sample,10000+value);
        next_sample=captured_ms+200;
    }
#endif
    if(rtsp_mode)rtsp_stream_send(source,&f);
    if(source==CAMERA_IR)pair.ir_pts_us=f.stVFrame.u64PTS;
    else if(source==CAMERA_RGB)pair.rgb_pts_us=f.stVFrame.u64PTS;
    if(source==CAMERA_IR&&need_ir)media_ir_sample(&f,&ir_sample);
    perf_add(&cap_perf[0],monotonic_us()-tick);tick=monotonic_us();
    HandViewport view={0};
    rc=media_scale_frame(&f,rgb,&view,source==CAMERA_IR);
    perf_add(&cap_perf[1],monotonic_us()-tick);tick=monotonic_us();
    if(!rc&&source==CAMERA_IR&&need_ir)have_ir=media_ir_half_frame(&f,ir_yuv)==0;
    if(!rc&&source==CAMERA_RGB&&(need_face||want_video)&&face_nv12) {
        int scaled=media_rgb_half_frame(&f,face_nv12)==0;
        if(scaled&&want_video)call_rgb(face_nv12,captured_ms);
        have_face=scaled&&need_face;
    }
    if(source==CAMERA_DVP)dvp_last_ms=captured_ms;
    if(source==CAMERA_DVP&&finger_enabled) {
        have_finger=media_fingerprint_frame(&f,finger_gray)==0;
        if(have_finger){if(!finger_sequence||last_finger_pts!=f.stVFrame.u64PTS){last_finger_pts=f.stVFrame.u64PTS;++finger_sequence;finger_cached_ms=ui_monotonic_ms();}finger_id=finger_sequence;}
        else finger_cached_ms=0;
    }
    if(media_camera_release(&f))rc=-1;
    if(rc){atomic_store(&detection_gap,1);hide_overlay();return rc;}
    if(source!=CAMERA_IR&&(source!=CAMERA_DVP||finger_enabled||rtsp_mode)&&(drain_ir||rtsp_mode)) {
        memset(&f,0,sizeof(f));int ir_rc=media_camera_get_ir(&f);
        if(!ir_rc) {
            pair.ir_pts_us=f.stVFrame.u64PTS;
            if(rtsp_mode)rtsp_stream_send(CAMERA_IR,&f);
            if(need_ir) {
                media_ir_sample(&f,&ir_sample);
                ir_rc=media_ir_half_frame(&f,ir_yuv);
            }
            if(media_camera_release_ir(&f))ir_rc=-1;
        }
        have_ir=need_ir&&!ir_rc;
    }
    if(source!=CAMERA_RGB&&(want_video||((source!=CAMERA_DVP||finger_enabled||rtsp_mode)&&(face_enabled||rtsp_mode)))) {
        memset(&f,0,sizeof(f));int face_rc=media_camera_get_rgb(&f);
        if(!face_rc) {
            pair.rgb_pts_us=f.stVFrame.u64PTS;
            if(rtsp_mode)rtsp_stream_send(CAMERA_RGB,&f);
            if((want_video||need_face)&&face_nv12) {
                face_rc=media_rgb_half_frame(&f,face_nv12);
                if(!face_rc&&want_video)call_rgb(face_nv12,captured_ms);
            }
            if(media_camera_release_rgb(&f))face_rc=-1;
        }
        have_face=need_face&&!face_rc;
    }
    if(source!=CAMERA_DVP&&(finger_enabled||rtsp_mode)&&!media_camera_dvp_status()) {
        memset(&f,0,sizeof(f));
        uint64_t dvp_tick=monotonic_us();
        /* A missing or stalled optional sensor must never pace RGB/IR. */
        int dvp_rc=media_camera_try_get_dvp(&f);
        perf_add(&cap_perf[4],monotonic_us()-dvp_tick);
        if(!dvp_rc) {
            dvp_last_ms=ui_monotonic_ms();
            if(!atomic_load(&dvp_online))set_dvp_online(1);
            if(rtsp_mode)rtsp_stream_send(CAMERA_DVP,&f);
            if(finger_enabled) {
                dvp_tick=monotonic_us();
                have_finger=media_fingerprint_frame(&f,finger_gray)==0;
                perf_add(&cap_perf[5],monotonic_us()-dvp_tick);
                if(have_finger){if(!finger_sequence||last_finger_pts!=f.stVFrame.u64PTS){last_finger_pts=f.stVFrame.u64PTS;++finger_sequence;finger_cached_ms=ui_monotonic_ms();}finger_id=finger_sequence;}
                else finger_cached_ms=0;
            }
            dvp_tick=monotonic_us();
            if(media_camera_release_dvp(&f)){have_finger=0;finger_cached_ms=0;}
            perf_add(&cap_perf[6],monotonic_us()-dvp_tick);
        } else if(finger_enabled&&finger_cached_ms) {
            /* Own only a CPU copy, never retain a VI buffer. Repeated IDs do
             * not refresh access_observe_finger or count as confirmations /
             * departure frames. An outage beyond two DVP periods is unknown. */
            uint64_t now=ui_monotonic_ms();
            if(now>=finger_cached_ms&&now-finger_cached_ms<=100){have_finger=1;finger_id=finger_sequence;}
        }
    }
    perf_add(&cap_perf[2],monotonic_us()-tick);
    /* The bell page already inhibits recognition. Keep draining cameras
     * and feeding RTSP, but reserve CPU for duplex sound and H.264. */
    if(calling||keypad||!atomic_load(&pva_ready))return 0;
    if(need_ir&&source!=CAMERA_DVP&&!have_ir) {
        if(++ir_failures==1||ir_failures%100==0)fprintf(stderr,"PALM IR frame unavailable count=%u; overlay cleared\n",ir_failures);
    }
    if(!have_ir&&!have_face&&!have_finger){atomic_store(&detection_gap,1);hide_overlay();}
    else {
        int dump=atomic_exchange(&hand_dump_requested,0);
        if(!palm_queue_put_three(&palm_queue,have_ir?ir_yuv:NULL,have_face?face_nv12:NULL,rgb,&view,source,atomic_load(&media_epoch),captured_ms,dump,&ir_sample,&pair,have_finger?finger_gray:NULL,have_finger?finger_id:0)&&dump)
            atomic_store(&hand_dump_requested,1);
    }
    return 0;
}
static void publish_frame(const unsigned char *rgb)
{
    pthread_mutex_lock(&video_lock);
    uint64_t published=ui_monotonic_ms();
    uint64_t interval=video_ms?published-video_ms:0;
    if(video_ms)perf_add(&cap_perf[3],(published-video_ms)*1000);
    memcpy(latest,rgb,UI_WIDTH*UI_HEIGHT*3);video_ms=published;++frames;
    pthread_mutex_unlock(&video_lock);
    if(trace_stall&&interval>150)printf("CAPTURE_GAP uptime_ms=%llu interval_ms=%llu\n",
        (unsigned long long)published,(unsigned long long)interval);
}
static int start_source(int *selected,int fallback,unsigned char *rgb,unsigned char *ir_yuv,unsigned char *face_nv12,
                        int parallel)
{
    int source=*selected;
    int init=media_camera_start_mode(source,parallel||source==CAMERA_DVP);
    if(init)return init;
    set_dvp_online(!media_camera_dvp_status());
    if(source==CAMERA_DVP&&media_camera_dvp_status()) {
        source=fallback==CAMERA_IR?CAMERA_IR:CAMERA_RGB;
        if(media_camera_select_preview(source))return -1;
        *selected=source;
        printf("SOURCE DVP unavailable, using %s without changing settings\n",camera_source_name(source));
    }
    if(media_scale_start_mode(source,parallel)) return -1;
    if(rtsp_mode&&rtsp_stream_start())return -1;
    uint64_t deadline=ui_monotonic_ms()+3000;
    while(!atomic_load(&worker_stop)&&ui_monotonic_ms()<deadline) {
        if(!capture_rgb(source,rgb,ir_yuv,face_nv12)) return 0;
    }
    fprintf(stderr,"SOURCE %s first-frame timeout\n",camera_source_name(source));return -1;
}
static void invalidate_algorithm_input(void)
{
    atomic_fetch_add(&media_epoch,1);if(queue_initialized)palm_queue_clear(&palm_queue);hide_overlay();
    access_detection_gap();
}
#if KY50_ISP_TUNING
/* Only the capture thread owns the client. Never carry its ISP mappings
 * across a pipeline rebuild or an authorization-triggered execv. */
static pid_t pq_pid;
static uint64_t pq_next_check;
static void pq_poll(uint64_t now)
{
    if(now<pq_next_check)return;
    pq_next_check=now+1000;
    if(pq_pid>0) {
        pid_t done=waitpid(pq_pid,NULL,WNOHANG);
        if(!done || (done<0 && errno!=ECHILD))return;
        pq_pid=0;
        fprintf(stderr,"ISP tuning controller exited, retrying in 5s\n");
        pq_next_check=now+5000;
        return;
    }
    extern char **environ;
    char *args[]={"ky50_isp_ctrl",NULL};
    pid_t pid;
    int rc=posix_spawn(&pid,"./ky50_isp_ctrl",NULL,NULL,args,environ);
    if(!rc)pq_pid=pid;
    else {
        fprintf(stderr,"ISP tuning controller launch failed rc=%d\n",rc);
        pq_next_check=now+5000;
    }
}
static void pq_stop(void)
{
    pq_next_check=0;
    if(pq_pid<=0)return;
    kill(pq_pid,SIGTERM);
    for(int i=0;i<100;i++) {
        pid_t done=waitpid(pq_pid,NULL,WNOHANG);
        if(done==pq_pid || (done<0 && errno==ECHILD)){pq_pid=0;return;}
        usleep(10000);
    }
    kill(pq_pid,SIGKILL);
    while(waitpid(pq_pid,NULL,0)<0 && errno==EINTR) {}
    pq_pid=0;
}
#endif
/* The state lock protects ISP callbacks and source lifecycle transitions.
 * Pose may finish on an owned old image, but that epoch cannot enter business. */
static void stop_source(void)
{
#if KY50_ISP_TUNING
    pq_stop();
#endif
    pthread_mutex_lock(&algorithm_lock);invalidate_algorithm_input();
    rtsp_stream_stop();media_scale_stop();media_camera_stop();access_exposure_reset();
    pthread_mutex_unlock(&algorithm_lock);
}

struct model_load {
    atomic_int done;
    int result;
};
static void *load_models(void *arg)
{
    struct model_load *load=arg;
    load->result=handpose_start(pva_config);
    atomic_store(&load->done,1);
    return NULL;
}

/* Warm up capture while the UI waits for model loading and the personnel DB.
 * Keep VI and VPSS on their owner thread. Until the join, the capture path
 * publishes display frames only and cannot enqueue a biometric observation. */
static int load_with_preview(int *current,unsigned char *rgb)
{
    if(!KY50_BIOMETRICS||!algorithms_enabled)return -1;
    int requested=atomic_load(&source_request);
    struct model_load load={0};
    pthread_t loader;
    if(KY50_ISP_TUNING||atomic_load(&rtsp_request)>=0||
       requested<0||requested>=CAMERA_SOURCE_COUNT||
       pthread_create(&loader,NULL,load_models,&load))
        return handpose_start(pva_config);
    uint64_t begin=ui_monotonic_ms();
    int source=requested;
    if(start_source(&source,CAMERA_RGB,rgb,NULL,NULL,KY50_ENABLE_FINGERPRINT)) {
        /* Keep the original request for the normal retry/fallback path. */
        media_scale_stop();
        media_camera_stop();
    } else {
        *current=source;
        int expected=requested;
        atomic_compare_exchange_strong(&source_request,&expected,-1);
        atomic_store(&source_current,source);
        atomic_store(&source_result,source==requested?1:media_camera_dvp_status()==-2?5:6);
        publish_frame(rgb);
        printf("STARTUP preview_ms=%llu source=%s\n",
            (unsigned long long)(ui_monotonic_ms()-begin),camera_source_name(source));
        while(!atomic_load(&load.done)&&!atomic_load(&worker_stop)) {
            /* Leave CPU time for decompression on the single-core board. */
            usleep(50000);
            if(!capture_rgb(source,rgb,NULL,NULL))publish_frame(rgb);
        }
    }
    pthread_join(loader,NULL);
    printf("STARTUP preview_and_models_ms=%llu result=%d\n",
        (unsigned long long)(ui_monotonic_ms()-begin),load.result);
    return load.result;
}

static void *capture_worker(void *unused)
{
    (void)unused;
    unsigned char *rgb=malloc(UI_WIDTH*UI_HEIGHT*3);
    unsigned char *ir_yuv=NULL,*face_nv12=NULL;
    unsigned failures=0;int current=-1,attempted=0,inference_started=0;pthread_t inference;
    if(!rgb){atomic_store(&worker_stop,2);return NULL;}
    int sdk_result=load_with_preview(&current,rgb);
    attempted=current>=0;
    int sdk_started=sdk_result==0;
    int missing=sdk_result==HANDPOSE_UNAUTHORIZED;
    if(KY50_ISP_TUNING && (!KY50_BIOMETRICS || !algorithms_enabled))
        missing=!handpose_license_valid();
    atomic_store(&needs_license,missing);
    if(KY50_ISP_TUNING)printf("ISP tuning: device_license_required=%d app_ir_ae=off standby=off\n",missing);
    face_enabled=KY50_ENABLE_FACE&&sdk_started&&facepose_enabled();
    finger_enabled=KY50_ENABLE_FINGERPRINT&&sdk_started&&fingerprint_enabled();
    int palm_enabled=KY50_ENABLE_PALM&&sdk_started;
    pva_ready=palm_enabled||face_enabled||finger_enabled;
    if(KY50_BIOMETRICS&&pva_ready) {
        size_t pixels=HAND_INPUT_WIDTH*HAND_INPUT_HEIGHT;
        if(palm_enabled||face_enabled)ir_yuv=malloc(pixels*3/2);
        if(face_enabled)face_nv12=malloc(pixels*3/2);
        if(((palm_enabled||face_enabled)&&!ir_yuv)||(face_enabled&&!face_nv12)||palm_queue_init(&palm_queue)) {
            if(attempted){media_scale_stop();media_camera_stop();}
            handpose_stop();free(face_nv12);free(ir_yuv);free(rgb);
            atomic_store(&worker_stop,2);return NULL;
        }
        queue_initialized=1;
        if(ir_yuv)memset(ir_yuv+pixels,128,pixels/2);
    }
    access_open_modalities(user_data_dir,palm_enabled?&ky50_palm_backend:NULL,
        KY50_ENABLE_FACE&&face_enabled?&ky50_face_backend:NULL,
        KY50_ENABLE_FINGERPRINT&&finger_enabled?&ky50_finger_backend:NULL);
    if(attempted) {
        set_dvp_online(!media_camera_dvp_status());
        atomic_store(&source_busy,0);
    }
    printf("KY50 biometrics active: fingerprint=%d face=%d palm=%d\n",finger_enabled,face_enabled,palm_enabled);
    if(KY50_LCD_RST_K13&&!face_nv12)face_nv12=malloc(HAND_INPUT_WIDTH*HAND_INPUT_HEIGHT*3/2);
    if(face_enabled)face_ir_calibration_init(user_data_dir,"assets/face_ir_calibration.conf");
    if(palm_enabled && !KY50_ISP_TUNING)access_set_exposure_backend(&media_ir_exposure_backend);
    if(pthread_create(&inference,NULL,inference_worker,NULL))atomic_store(&worker_stop,2);
    else inference_started=1;
    uint64_t capture_log=ui_monotonic_ms()+5000;
    while(!atomic_load(&worker_stop)) {
        int target=atomic_exchange(&source_request,-1);
        int stream_change=atomic_exchange(&rtsp_request,-1);
        if(stream_change>=0) {
            rtsp_mode=stream_change;
            if(target<0)target=current<0?CAMERA_RGB:current;
            target|=0x100;
        }
        if(target>=0) {
            int transient=target&0x100;target&=0xff;
            int previous=current,boot=!attempted,rc,result;
            atomic_store(&source_busy,1);
            int select_only=stream_change<0&&attempted&&current>=0&&(rtsp_mode||finger_enabled||(current!=CAMERA_DVP&&target!=CAMERA_DVP));
            /* A failed boot probe used to latch DVP offline until a full
             * restart. Only retry on explicit selection, never on a timer
             * or under an active encoder. A live pipe recovers via drain. */
            if(select_only&&!rtsp_mode&&!transient&&target==CAMERA_DVP&&
               media_camera_dvp_status()==-1&&!media_camera_probe_dvp())
                set_dvp_online(1);
            if(select_only&&target==CAMERA_DVP&&!atomic_load(&dvp_online)) {
                /* Keep the running preview, scaler, epoch and saved selection. */
                atomic_store(&source_result,media_camera_dvp_status()==-2?5:6);
                atomic_store(&source_busy,0);
                continue;
            }
            int requested=target;
            if(attempted&&!select_only) stop_source();
            attempted=1;
            printf("SOURCE switching %s -> %s\n",previous<0?"none":camera_source_name(previous),camera_source_name(target));
            pthread_mutex_lock(&video_lock);video_ms=0;pthread_mutex_unlock(&video_lock);
            if(select_only) {
                pthread_mutex_lock(&algorithm_lock);invalidate_algorithm_input();
                rc=media_camera_select_preview(target);
                if(!rc&&((current==CAMERA_DVP)!=(target==CAMERA_DVP))) {
                    rc=media_scale_select_preview(target);
                }
                pthread_mutex_unlock(&algorithm_lock);
                if(!rc)rc=capture_rgb(target,rgb,ir_yuv,face_nv12);
            } else rc=start_source(&target,previous,rgb,ir_yuv,face_nv12,rtsp_mode||finger_enabled);
            if(!rc) {
                current=target;publish_frame(rgb);
                if(requested!=current)result=media_camera_dvp_status()==-2?5:6;
                else {
                    rc=(boot||transient)?0:settings_save(settings_dir,current);
                    result=rc?2:1;
                }
            } else {
                if(!select_only)stop_source();
                if(stream_change>=0) {rtsp_mode=0;atomic_store(&rtsp_state,-1);}
                current=-1;
                int fallback=previous<0?CAMERA_RGB:previous;
                if(target!=fallback || previous>=0 || stream_change>=0) {
                    int restored;
                    if(select_only) {
                        restored=media_camera_select_preview(fallback);
                        if(!restored&&((target==CAMERA_DVP)!=(fallback==CAMERA_DVP))) {
                            restored=media_scale_select_preview(fallback);
                        }
                    } else restored=start_source(&fallback,CAMERA_RGB,rgb,ir_yuv,face_nv12,rtsp_mode||finger_enabled);
                    if(select_only&&!restored)restored=capture_rgb(fallback,rgb,ir_yuv,face_nv12);
                    if(!restored) { current=fallback;publish_frame(rgb); }
                    else stop_source();
                }
                result=current<0?4:rc==-2?5:3;
            }
            atomic_store(&source_current,current);atomic_store(&source_busy,0);
            if(stream_change<0||requested!=current)atomic_store(&source_result,result);
            if(stream_change>=0&&current>=0&&atomic_load(&rtsp_state)>=0)
                atomic_store(&rtsp_state,rtsp_mode?1:0);
            failures=0;
        }
        if(rtsp_mode&&current>=0) {
            int health=rtsp_stream_health();
            if(health<0) {
                fprintf(stderr,"RTSP one or more streams stalled; stopping and restoring camera mode\n");
                stop_source();rtsp_mode=0;
                if(start_source(&current,CAMERA_RGB,rgb,ir_yuv,face_nv12,finger_enabled)){stop_source();current=-1;}
                atomic_store(&source_current,current);atomic_store(&rtsp_state,-1);
            } else if(health>0)atomic_store(&rtsp_state,2);
        }
        if(current<0) { usleep(10000);continue; }
#if KY50_ISP_TUNING
        pq_poll(ui_monotonic_ms());
#endif
        int rc=capture_rgb(current,rgb,ir_yuv,face_nv12);
        /* Keep short stalls as unknown observations. A sustained loss
         * must not lock out the other modalities or freeze DVP preview. */
        if((!rc||current==CAMERA_DVP)&&atomic_load(&dvp_online)&&ui_monotonic_ms()-dvp_last_ms>1200) {
            fprintf(stderr,"DVP stalled; disabling fingerprint until frames resume\n");
            set_dvp_online(0);
            if(current==CAMERA_DVP) {
                int idle=-1;
                atomic_compare_exchange_strong(&source_request,&idle,CAMERA_RGB|0x100);
            }
        }
        if(rc) {
            if(++failures==1||failures%100==0) fprintf(stderr,"CAMERA unavailable count=%u rc=%#x\n",failures,rc);
            usleep(10000);continue;
        }
        failures=0;publish_frame(rgb);
        uint64_t now=ui_monotonic_ms();
        if(now>=capture_log) {
            const char *names[]={"capture.vi","capture.preview","capture.ir","capture.interval","capture.dvp_wait","capture.dvp_gray","capture.dvp_release"};
            for(int i=0;i<7;i++)perf_log(names[i],&cap_perf[i]);
            capture_log=now+5000;
        }
    }
    atomic_store(&inference_stop,1);if(inference_started)pthread_join(inference,NULL);
    access_close();if(sdk_started)handpose_stop();
    if(attempted)stop_source();
    if(queue_initialized)palm_queue_destroy(&palm_queue);
    free(face_nv12);free(ir_yuv);free(rgb);return NULL;
}
int main(int argc,char **argv)
{
    const char *event=NULL;int test=0,override=-1;unsigned duration=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--touch-test")) test=1;
        else if(!strcmp(argv[i],"--no-handpose")) algorithms_enabled=0;
        else if(!strcmp(argv[i],"--rtsp")){atomic_store(&rtsp_request,1);atomic_store(&rtsp_state,1);}
        else if(!strcmp(argv[i],"--pva-config")&&i+1<argc) pva_config=argv[++i];
        else if(!strcmp(argv[i],"--data-dir")&&i+1<argc) user_data_dir=argv[++i];
        else if(!strcmp(argv[i],"--event")&&i+1<argc) event=argv[++i];
        else if(!strcmp(argv[i],"--source")&&i+1<argc) {
            const char *name=argv[++i];
            for(int k=0;k<CAMERA_SOURCE_COUNT;k++) if(!strcmp(name,camera_source_name(k))) override=k;
            if(override<0) return 2;
        }
        else if(!strcmp(argv[i],"--config-dir")&&i+1<argc) settings_dir=argv[++i];
        else if(!strcmp(argv[i],"--seconds")&&i+1<argc) duration=strtoul(argv[++i],NULL,10);
        else { fprintf(stderr,"Usage: %s [--event /dev/input/eventN] [--touch-test] [--seconds N] [--source RGB|IR|DVP] [--config-dir DIR] [--data-dir DIR] [--pva-config FILE] [--no-handpose] [--rtsp]\n",argv[0]);return 2; }
    }
    setvbuf(stdout,NULL,_IOLBF,0);
    trace_stall=getenv("KY50_TRACE_STALL")!=NULL;
    signal(SIGINT,signal_stop);signal(SIGTERM,signal_stop);signal(SIGHUP,signal_stop);
    signal(SIGUSR1,signal_snapshot);signal(SIGUSR2,signal_page_test);
    int rc=1,fd=-1,lock=-1,cam=0,disp=0,ui=0,thread=0;
    int restart=0;
    uint64_t restart_at=0;
    pthread_t worker;
    unsigned char *rgb=calloc(UI_WIDTH*UI_HEIGHT,3);
    latest=calloc(UI_WIDTH*UI_HEIGHT,3);
    if(!rgb||!latest) goto done;
    lock=open("/tmp/ky50-sensor.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB)) { perror("sensor lock");goto done; }
    enum camera_source initial;
    if(settings_load(settings_dir,&initial)) fprintf(stderr,"Invalid source settings; using RGB\n");
    if(override>=0) initial=override;
    atomic_store(&source_request,initial);atomic_store(&source_current,-1);atomic_store(&source_busy,1);
    cam=1;if(media_system_start()) goto done;
    /* Leave the boot animation running while LVGL loads its assets. */
    if(KY50_LCD_RST_K13)sip_ui_set_directory(settings_dir);
    if(KY50_LCD_RST_K13)ui_speaker_init(settings_dir);
    if(ui_init()) goto done;
    access_set_clock(rtc_clock_display);
    rtc_clock_start();
    ui=1;ui_set_source(camera_source_name(initial));if(test) ui_show(UI_TOUCH_TEST,0);
    ui_render();
    uint64_t display_begin=ui_monotonic_ms();
    disp=1;if(media_display_start()) goto done;
    if(KY50_UI_VERSION==2 && media_display_has_splash())ui_resume_boot_frame();
    if(media_display_present(rgb,ui_pixels())) goto done;
    uint64_t first_ui=ui_monotonic_ms();
    startup_timing("first_ui",first_ui,"display_start_ms",first_ui-display_begin);
    if(!touch_prepare()) fd=touch_open(event);
    if(fd<0) fprintf(stderr,"TOUCH unavailable; continuing LCD display without touch\n");
    /* Device open starts both low; apply the application default once. */
    if(!factory_lights_init()) factory_light_toggle(FACTORY_LIGHT_IR);
#if KY50_UI_VERSION == 2
    ui_light_init(settings_dir,media_backlight,test_white_light);
    ui_light_preview(ui_light_config()->lcd);
#endif
    ui_factory_lights(factory_light_state(FACTORY_LIGHT_WHITE),factory_light_state(FACTORY_LIGHT_IR));
    if(pthread_create(&worker,NULL,capture_worker,NULL)) goto done;
    thread=1;
    uint64_t start=ui_monotonic_ms(),next=0,net_next=0,log_last=start,log_next=start+5000,last_submit_ms=0;
    int eth=-1,last_draw=-1;unsigned shown=0,last_frames=0,last_shown=0;
    unsigned presented_frame=(unsigned)-1,presented_ui=(unsigned)-1;
    int presented_good=-1,presented_hand=0,presented_face=0;
    int home_shown=0,retry_display=0;
    unsigned relay_sequence=0,presented_success=0;
    uint64_t pending_id_ms=0;
    HandOverlay presented_hand_box={0},presented_face_box={0};
    enum ui_page last_page=ui_current_page();int before_enrollment=-1,before_calibration=-1;
    printf("KY50_UI LVGL 9.6.0 RGB/IR CW90 DVP CCW90 480x854\n");
    rc=0;
    while(!quit&&!atomic_load(&worker_stop)) {
        uint64_t now=ui_monotonic_ms();
        if(duration&&now-start>=(uint64_t)duration*1000) break;
        if(fd>=0 && touch_poll(fd)) {
            fprintf(stderr,"TOUCH disconnected; continuing LCD display without touch\n");
            close(fd);fd=-1;
            ui_cancel_pointer();
            touch_presented();
        }
        /* Pull success before choosing/copying this render's clean RGB frame.
         * Keep all LVGL work on this thread and preserve VO's minimum spacing. */
        ui_access_poll();
        const char *card_message=card_test_poll(&pending_id_ms);
        if(card_message && ui_current_page()==UI_FACTORY) ui_factory_status(card_message);
        if((pending_id_ms||ui_access_state()->success_sequence!=presented_success)&&next>last_submit_ms+20)
            next=last_submit_ms+20;
        if(now>=net_next) {
            int carrier=ui_carrier("/sys/class/net/eth0/carrier");
            if(carrier!=eth) printf("ETHERNET carrier=%d uptime_ms=%llu\n",carrier,(unsigned long long)now);
            eth=carrier;net_next=now+500;
        }
        {
            enum ui_page visible=ui_current_page();
            int keypad=visible==UI_INPUT||visible==UI_PIN_SET;
            if(atomic_exchange(&on_keypad,keypad)!=keypad)atomic_store(&detection_gap,1);
            int cards=card_watch_poll(visible==UI_HOME || (KY50_BIOMETRICS&&visible==UI_STANDBY) || visible==UI_CARD_SET);
            int face=atomic_exchange(&face_activity,0),hand=atomic_exchange(&hand_activity,0);
            if(face)ui_activity(UI_FACE_PRESENT);
            if(hand)ui_activity(UI_HAND_PRESENT);
#if KY50_UI_VERSION == 2
            auto_light(ui_current_page(),now,face||hand);
#endif
            if(cards&CARD_EVENT_ID)ui_activity(UI_ID_PRESENT);
            if(cards&CARD_EVENT_IC)ui_activity(UI_IC_PRESENT);
            char token[33];if(card_take(token))user_ui_card(token);
        }
        if(ui_current_page()==UI_BOOT)ui_boot_tick(now,atomic_load(&startup_complete));
        else ui_idle_tick(now);
        /* Resolve wake events first so the first visible frame is current.
         * Boot and standby are opaque. Capture, detection and RTSP continue. */
        int resting=ui_current_page()==UI_STANDBY || ui_current_page()==UI_BOOT;
        pthread_mutex_lock(&video_lock);
        int good=video_ms&&(now<=video_ms||now-video_ms<1000);
        uint64_t camera_age_ms=now>=video_ms?now-video_ms:0;
        unsigned count=frames;
        HandOverlay drawing={0},face_drawing={0};
        int draw_face=overlay_epoch==atomic_load(&media_epoch)&&hand_overlay_snapshot(&face_overlay_state,now,&face_drawing);
        int draw=overlay_epoch==atomic_load(&media_epoch)&&hand_overlay_snapshot(&overlay_state,now,&drawing);
        unsigned draw_misses=overlay_state.missing;
        uint64_t draw_age=now>=overlay_state.updated_ms?now-overlay_state.updated_ms:0;
        if(now>=next && !resting)memcpy(rgb,latest,UI_WIDTH*UI_HEIGHT*3);
        pthread_mutex_unlock(&video_lock);
        if(KY50_ENABLE_PALM&&now>=next) {
            if(last_draw!=(draw&&good)) {
                last_draw=draw&&good;
                printf("PALM_DRAW visible=%d misses=%u result_age_ms=%llu\n",last_draw,draw_misses,(unsigned long long)draw_age);
            }
        }
        uint64_t process_begin=monotonic_us();
        ui_update(eth,rtc_clock_display(),good);ui_process();ui_access_poll();
        uint64_t process_us=monotonic_us()-process_begin;
        perf_add(&ui_perf[2],process_us);
        if(trace_stall&&process_us>80000)printf("UI_SLOW stage=process uptime_ms=%llu elapsed_us=%llu\n",
            (unsigned long long)(process_begin/1000),(unsigned long long)process_us);
        enum ui_page active_page=ui_current_page();
        if(active_page==UI_PALM_ENROLL&&last_page!=UI_PALM_ENROLL) {
            if(user_ui_enrollment_kind()!=CREDENTIAL_FINGER) {
                before_enrollment=atomic_load(&source_current);
                if(before_enrollment<0)before_enrollment=initial;
                atomic_store(&source_request,CAMERA_RGB|0x100);
            }
        } else if(active_page!=UI_PALM_ENROLL&&last_page==UI_PALM_ENROLL&&before_enrollment>=0) {
            atomic_store(&source_request,before_enrollment|0x100);before_enrollment=-1;
        }
        if(active_page!=UI_FACE_IR_CALIBRATE&&last_page==UI_FACE_IR_CALIBRATE) {
            face_ir_calibration_cancel();
            if(before_calibration>=0)atomic_store(&source_request,before_calibration|0x100);
            before_calibration=-1;
        }
        if(active_page!=UI_FACTORY && last_page==UI_FACTORY) card_test_cancel();
        if(KY50_LCD_RST_K13 && active_page!=last_page && last_page==UI_MIC)factory_mic_leave();
        if(active_page!=last_page && (last_page==UI_SPEAKER||last_page==UI_TTS||
                                      active_page==UI_SPEAKER||active_page==UI_TTS||
                                      active_page==UI_MIC))factory_speaker_cancel();
        enum ui_action action=ui_take_action();
#if KY50_LCD_RST_K13
        if(active_page==UI_BELL) {
            static uint64_t back_at;
            static struct call_view prev;
            if(last_page!=UI_BELL) {
                atomic_store(&on_bell,1);
                atomic_store(&detection_gap,1);
                factory_speaker_cancel();
                call_start(settings_dir,good);
                prev.state=CALL_IDLE;
                back_at=0;
            }
            if(action==UI_ACTION_HANGUP)call_stop();
            if(action==UI_ACTION_MUTE||action==UI_ACTION_LOUDER||action==UI_ACTION_QUIETER)
                call_control(action==UI_ACTION_MUTE,(action==UI_ACTION_LOUDER)-(action==UI_ACTION_QUIETER));
            struct call_view v=call_status();
            if(v.state!=prev.state||v.seconds!=prev.seconds||v.level!=prev.level||v.muted!=prev.muted) {
                ui_call_update(v);prev=v;
            }
            if(v.state>=CALL_ENDED) {
                if(!back_at)back_at=now+2200;
                if(now>=back_at||action==UI_ACTION_HANGUP)ui_show(UI_HOME,0);
            }
            action=UI_ACTION_NONE;
        } else if(last_page==UI_BELL) {
            call_stop();
            atomic_store(&on_bell,0);
        }
#endif
        last_page=active_page;
        if(KY50_DEVICE_LICENSE && atomic_load(&needs_license)) {
            enum license_state status=license_poll(now,active_page==UI_HOME && action==UI_ACTION_AUTHORIZE);
            ui_license_update(status);
            /* Never interrupt a menu or registration workflow. Cleanly close
             * media, databases and workers, then keep the same PID and args. */
            if(status==LICENSE_VERIFIED && active_page==UI_HOME) {
                if(!restart_at)restart_at=now+1200;
                if(now>=restart_at){restart=1;break;}
            } else restart_at=0;
        }
        factory_io_poll(active_page,action,now);
        factory_ports_poll(active_page,action,now);
        if(KY50_LCD_RST_K13 && active_page==UI_MIC)factory_mic_poll(action);
        if(action>=UI_ACTION_RGB && action<=UI_ACTION_DVP) {
            if(atomic_load(&source_busy)) ui_factory_status("正在切换，请稍候");
            else {
                int target=action-UI_ACTION_RGB;
                if(target==atomic_load(&source_current)) {
                    if(settings_save(settings_dir,target)) ui_factory_status("配置保存失败");
                    else { ui_factory_status("当前显示已保存");ui_show(UI_CAMERA_PREVIEW,0); }
                } else {
                    atomic_store(&source_busy,1);atomic_store(&source_request,target);
                    ui_factory_status("正在切换，请稍候");
                }
            }
        } else if(action==UI_ACTION_IC||action==UI_ACTION_ID) {
            ui_factory_status(card_test_start(action==UI_ACTION_IC?CARD_IC:CARD_ID));
        } else if(action==UI_ACTION_RTSP) {
            int state=atomic_load(&rtsp_state);
            if(atomic_load(&source_busy)||state==1||state==3)ui_factory_status("正在处理，请稍候");
            else {
                atomic_store(&rtsp_state,state==2?3:1);
                atomic_store(&rtsp_request,state==2?0:1);
            }
        } else if(action==UI_ACTION_FACE_IR_CALIBRATE) {
            if(atomic_load(&source_busy)||!atomic_load(&pva_ready)||!face_enabled)
                ui_factory_status("人脸或摄像头尚未就绪");
            else if(face_ir_calibration_begin(now))ui_factory_status("校准模块尚未就绪");
            else {
                before_calibration=atomic_load(&source_current);
                if(factory_light_state(FACTORY_LIGHT_IR)==0)factory_light_toggle(FACTORY_LIGHT_IR);
                if(before_calibration!=CAMERA_RGB)atomic_store(&source_request,CAMERA_RGB|0x100);
                ui_show(UI_FACE_IR_CALIBRATE,0);last_page=UI_FACE_IR_CALIBRATE;
            }
        } else if(action==UI_ACTION_RELAY) {
            ui_factory_status(factory_relay()?"继电器设备不可用或正在测试":"继电器打开，五秒后自动关闭");
        } else if(action==UI_ACTION_TTS) {
            if(active_page==UI_TTS&&factory_tts(ui_tts_text(),ui_tts_level()))
                ui_tts_state(TTS_FAILED);
        } else if(action==UI_ACTION_TTS_STOP||action==UI_ACTION_SPEAKER_STOP) {
            factory_speaker_cancel();
        } else if(action==UI_ACTION_SPEAKER) {
            if(active_page!=UI_SPEAKER || factory_speaker(ui_speaker_level()))
                ui_speaker_state(SPK_FAILED);
        } else if(action==UI_ACTION_WHITE_LIGHT||action==UI_ACTION_IR_LIGHT) {
            enum factory_light light=action==UI_ACTION_IR_LIGHT?FACTORY_LIGHT_IR:FACTORY_LIGHT_WHITE;
            int on=factory_light_toggle(light);
            ui_factory_lights(factory_light_state(FACTORY_LIGHT_WHITE),factory_light_state(FACTORY_LIGHT_IR));
            if(on<0) ui_factory_status("灯控设备不可用或操作失败");
            else if(light==FACTORY_LIGHT_IR) ui_factory_status(on?"红外灯已开启":"红外灯已关闭");
            else ui_factory_status(on?"白光灯已开启":"白光灯已关闭");
        }
        static int shown_rtsp=-2;
        int stream_state=atomic_load(&rtsp_state);
        if(shown_rtsp!=stream_state) {
            ui_factory_rtsp(stream_state);
            if(stream_state==2)ui_factory_status(atomic_load(&dvp_online)?"RTSP已开启：8554 /rgb /ir /dvp":"RTSP已开启：8554 /rgb /ir");
            else if(stream_state<0)ui_factory_status("RTSP失败，请检查相机与网络");
            else if(stream_state==1||stream_state==3)ui_factory_status("RTSP正在处理，请稍候");
            else if(shown_rtsp!=-2)ui_factory_status("RTSP已关闭");
            shown_rtsp=stream_state;
        }
        int result=atomic_exchange(&source_result,0);
        if(result) {
            int source=atomic_load(&source_current);
            if(source>=0) ui_set_source(camera_source_name(source));
            if(result==1&&ui_current_page()==UI_FACTORY) ui_show(UI_CAMERA_PREVIEW,0);
            static const char *messages[]={"","显示切换成功","显示成功，配置保存失败",
                "切换失败，已恢复原画面","摄像头不可用","DVP时钟连线需调整，已恢复原画面","DVP不可用，已保留当前画面"};
            ui_factory_status(messages[result]);
        }
        if(ui_current_page()==UI_FACE_IR_CALIBRATE) {
            FaceIrCalibrationStatus calibration;face_ir_calibration_status(now,&calibration);
            ui_face_ir_calibration_status(&calibration);
        }
        const char *factory_message=factory_poll();
        if(factory_message) ui_factory_status(factory_message);
        if(ui_current_page()!=UI_FACTORY)pending_id_ms=0;
        if(page_test_step(now)) rc=1;
        if(now>=next) {
            const AccessSnapshot *state=ui_access_state();
            int enrolling=ui_current_page()==UI_PALM_ENROLL;
            drawing.status=hand_overlay_display_status(drawing.status,state->verified_modalities&CREDENTIAL_PALM,enrolling);
            face_drawing.status=hand_overlay_display_status(face_drawing.status,state->verified_modalities&CREDENTIAL_FACE,enrolling);
            const int show_hand=!resting&&draw&&good,show_face=!resting&&draw_face&&good;
            if(show_face)face_draw(rgb,UI_WIDTH,UI_HEIGHT,&face_drawing);
            if(show_hand)hand_draw(rgb,UI_WIDTH,UI_HEIGHT,&drawing);
            if(KY50_ENABLE_PALM&&KY50_SHOW_PALM_ANGLES)ui_palm_angles(show_hand?&drawing:NULL);
            if(state->success_sequence!=relay_sequence) {
                relay_sequence=state->success_sequence;
                int pulse=relay_control_pulse(state->success_relay_seconds);
                printf("ACCESS_RELAY sequence=%u modality=%u seconds=%d rc=%d age_ms=%llu\n",
                    relay_sequence,state->success_modality,state->success_relay_seconds,pulse,
                    (unsigned long long)(ui_monotonic_ms()-state->success_ms));
                if(KY50_LCD_RST_K13 && relay_sequence && active_page!=UI_MIC && active_page!=UI_BELL)
                    speaker_recognized(relay_sequence,state->success_name);
            }
            /* Submit fully updated labels and button states, not a snapshot
             * still waiting for LVGL's next refresh timer. */
            uint64_t render_begin=monotonic_us();ui_render();
            uint64_t render_us=monotonic_us()-render_begin;
            perf_add(&ui_perf[0],render_us);
            if(trace_stall&&render_us>80000)printf("UI_SLOW stage=render uptime_ms=%llu elapsed_us=%llu\n",
                (unsigned long long)(render_begin/1000),(unsigned long long)render_us);
            int snapshot_path_pending=snapshot_requested;
            if(snapshot_path_pending) {
                snapshot_requested=0;atomic_store(&hand_dump_requested,1);media_display_snapshot("/tmp/ky50-ui/screen.ppm");
            }
            /* Keep the regular 33 ms preparation cadence, but never catch up
             * with a burst after a slow redraw. VO has a one-frame wait queue;
             * the 20 ms lower bound leaves more than one 60 Hz scan period. */
            uint64_t submit=ui_monotonic_ms();
            const unsigned generation=ui_generation();
            uint64_t touch=touch_pending_ms();
            /* VO retains the current image. Reblending an identical camera,
             * UI and overlay wastes CPU needed by detection/feature work. */
            int changed=retry_display||snapshot_path_pending||generation!=presented_ui||touch||pending_id_ms||
                state->success_sequence!=presented_success;
            if(!resting)
                changed=changed||count!=presented_frame||good!=presented_good||
                    show_hand!=presented_hand||show_face!=presented_face||
                    (show_hand&&memcmp(&drawing,&presented_hand_box,sizeof(drawing)))||
                    (show_face&&memcmp(&face_drawing,&presented_face_box,sizeof(face_drawing)));
            if(changed) {
                static uint64_t last_present_us;
                uint64_t display_begin=monotonic_us();
                int present_rc=media_display_present(rgb,ui_pixels());
                if(present_rc==MEDIA_DISPLAY_RETRY) {
                    /* Keep touches and UI changes pending, including on a
                     * static page. Rebuild from the latest frame next time. */
                    retry_display=1;
                    next=ui_monotonic_ms()+5;
                    continue;
                }
                if(present_rc) { rc=1;break; }
                retry_display=0;
                last_submit_ms=submit;
                perf_add(&ui_perf[1],monotonic_us()-display_begin);
                uint64_t completed=monotonic_us();
                if(!home_shown && ui_current_page()==UI_HOME) {
                    startup_timing("home",completed/1000,"camera",good);
                    home_shown=1;
                }
                if(pending_id_ms) {
                    printf("FACTORY_ID_PRESENT elapsed_ms=%llu\n",
                        (unsigned long long)(completed/1000-pending_id_ms));
                    pending_id_ms=0;
                }
                if(trace_stall&&last_present_us&&completed-last_present_us>150000)
                    printf("PREVIEW_GAP uptime_ms=%llu interval_us=%llu present_us=%llu render_us=%llu camera_age_ms=%llu page=%d\n",
                        (unsigned long long)(completed/1000),(unsigned long long)(completed-last_present_us),
                        (unsigned long long)(completed-display_begin),(unsigned long long)render_us,
                        (unsigned long long)camera_age_ms,ui_current_page());
                if(state->success_sequence!=presented_success) {
                    presented_success=state->success_sequence;
                    printf("ACCESS_PRESENT sequence=%u modality=%u age_ms=%llu green_hand=%d green_face=%d\n",
                        presented_success,state->success_modality,
                        (unsigned long long)(completed/1000-state->success_ms),
                        show_hand&&drawing.status==STATUS_OK,show_face&&face_drawing.status==STATUS_OK);
                }
                last_present_us=completed;
                presented_frame=count;presented_ui=generation;presented_good=good;
                presented_hand=show_hand;presented_face=show_face;
                if(show_hand)presented_hand_box=drawing;
                if(show_face)presented_face_box=face_drawing;
                if(touch) {
                    printf("TOUCH_SUBMIT latency_ms=%llu page=%d\n",
                        (unsigned long long)(ui_monotonic_ms()-touch),ui_current_page());
                    touch_presented();
                }
                ++shown;
            }
            next=now+33;
            if(next<submit+20) next=submit+20;
        }
        if(now>=log_next) {
            perf_log("ui.render",&ui_perf[0]);perf_log("ui.present",&ui_perf[1]);perf_log("ui.process",&ui_perf[2]);
            double seconds=(now-log_last)/1000.0;
            printf("STATS elapsed=%llu capture_fps=%.2f display_fps=%.2f frames=%u page=%d eth=%d\n",
                   (unsigned long long)(now-start)/1000,(count-last_frames)/seconds,
                   (shown-last_shown)/seconds,count,ui_current_page(),eth);
            last_frames=count;last_shown=shown;log_last=now;log_next=now+5000;
        }
        usleep(3000);
    }
    if(atomic_load(&worker_stop)==2) rc=1;
done:
    atomic_store(&worker_stop,1);
    if(KY50_LCD_RST_K13){call_close();factory_mic_leave();}
    factory_speaker_cancel();
    if(KY50_DEVICE_LICENSE)license_stop();
    card_watch_poll(0);
    if(thread) pthread_join(worker,NULL);
    factory_io_stop();
    factory_ports_stop();
    rtc_clock_stop();
    if(ui) ui_destroy();
    card_test_cancel();
#if KY50_UI_VERSION == 2
    if(disp)ui_light_preview(255);
#endif
    factory_stop();
    if(disp) media_display_stop();
    if(cam) media_system_stop();
    if(fd>=0) close(fd);
    if(lock>=0) close(lock);
    free(latest);free(rgb);
    if(restart && !quit && !rc) {
        printf("DEVICE_LICENSE restarting ky50_ui\n");
        execv("/proc/self/exe",argv);
        perror("Cannot restart ky50_ui");
        return 1;
    }
    printf("KY50_UI stopped rc=%d\n",rc);return rc;
}
