#include "factory.h"
#include "settings.h"
#include "ky50_features.h"
#include "access_store.h"
#include "tts_task.h"
#include "relay_control.h"
#include "ui.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
static int lights_fd=-1,light_state[FACTORY_LIGHT_COUNT];
static uint64_t relay_until;
int factory_lights_init(void)
{
    if(lights_fd>=0) return 0;
    lights_fd=open("/dev/ky50-lights",O_RDWR|O_CLOEXEC);
    if(lights_fd<0) { perror("factory lights");return -1; }
    /* The exclusive device open resets both GPIO outputs to low. */
    memset(light_state,0,sizeof(light_state));
    return 0;
}
int factory_light_state(enum factory_light light)
{
    if(light<0||light>=FACTORY_LIGHT_COUNT||lights_fd<0) return -1;
    return light_state[light];
}
int factory_light_pwm(int lcd,int level)
{
    if(lights_fd<0 || level<0 || level>(lcd?255:10))return -1;
    unsigned char cmd[]={lcd?'L':'W',(unsigned char)level};
    ssize_t n;
    do {n=write(lights_fd,cmd,sizeof cmd);} while(n<0&&errno==EINTR);
    if(n!=sizeof cmd){perror("LIGHT PWM");return -1;}
    if(!lcd)light_state[FACTORY_LIGHT_WHITE]=!!level;
    return 0;
}
int factory_light_toggle(enum factory_light light)
{
    if(light<0||light>=FACTORY_LIGHT_COUNT) return -1;
    if(factory_lights_init()) return -1;
    int on=!light_state[light];
    char command[]={light==FACTORY_LIGHT_IR?'i':'w',on?'1':'0'};
    ssize_t n;
    do { n=write(lights_fd,command,sizeof(command)); } while(n<0&&errno==EINTR);
    if(n!=(ssize_t)sizeof(command)) {
        perror("factory light switch");
        /* Closing also puts both lamps in a known off state in the driver. */
        close(lights_fd);lights_fd=-1;return -1;
    }
    light_state[light]=on;
    printf("FACTORY_LIGHT %s=%s\n",light==FACTORY_LIGHT_IR?"IR":"WHITE",on?"ON":"OFF");
    return on;
}
int factory_relay(void)
{
    if(relay_until) return -1;
    if(relay_control_pulse(5))return -1;
    relay_until=ui_monotonic_ms()+5000;return 0;
}
/* The player blocks in the DAC write. Only the main loop owns and reaps it. */
static pid_t speaker_pid;
static int speaker_cancelled;
static int replaying,replay_result;
static int synthesizing,tts_volume,tts_error,tts_playing;
/* Only home/standby recognize. A new match can arrive while the preceding
 * greeting is still audible. Never wait in the relay or video path. */
struct greeting {
    unsigned sequence;
    uint64_t requested_ms;
    char name[APP_NAME_BYTES];
};
enum { GREETING_CAPACITY=4 };
static struct greeting greetings[GREETING_CAPACITY];
static unsigned greeting_head,greeting_count,playing_sequence;

static int start_player(int level,int input,const struct greeting *match,int replay)
{
    extern char **environ;
    if(!KY50_LCD_RST_K13)return -ENODEV;
    if(level<1||level>8)return -EINVAL;
    if(speaker_pid||synthesizing)return -EBUSY;
    char digit[]={(char)('0'+level),0};
    char stamp[24];
    uint64_t request=replay?ui_monotonic_ms():match?match->requested_ms:ui_tts_request_ms();
    snprintf(stamp,sizeof(stamp),"%llu",(unsigned long long)request);
    const struct playback_settings *cfg=ui_speaker_settings();
    if(!playback_valid(cfg))return -EINVAL;
    char gain[12],peak[12],low[12],high[12],fx[PLAY_FX_BYTES];
    if(playback_fx_format(fx,&cfg->fx)<0)return -EINVAL;
    snprintf(gain,sizeof(gain),"%d",cfg->gain_percent);
    snprintf(peak,sizeof(peak),"%d",cfg->peak_percent);
    snprintf(low,sizeof(low),"%d",cfg->low_hz);
    snprintf(high,sizeof(high),"%d",cfg->high_hz);
    char *args[]={"./spk/ky50_play",cfg->filter?"--clear":"--flat","--level",digit,
                  "--gain",gain,"--peak",peak,
                  "--low-hz",low,"--high-hz",high,"--fx",fx,
                  "--dnvqe",cfg->dnvqe?"1":"0",
                  input>=0?"--stream":(char *)ui_speaker_track(),input>=0?stamp:NULL,NULL};
    posix_spawn_file_actions_t actions;
    int rc=posix_spawn_file_actions_init(&actions);
    if(rc)return -rc;
    pid_t pid;
    if(input>=0)rc=posix_spawn_file_actions_adddup2(&actions,input,STDIN_FILENO);
    if(!rc)rc=posix_spawn(&pid,args[0],&actions,NULL,args,environ);
    posix_spawn_file_actions_destroy(&actions);
    if(rc) { fprintf(stderr,"SPK player: %s\n",strerror(rc));return -rc; }
    speaker_pid=pid;
    printf("SPK pid=%d filter=%d gain=%s peak=%s low=%s high=%s level=%d fx=%s dnvqe=%d source=%s\n",
           (int)pid,cfg->filter,gain,peak,low,high,level,fx,cfg->dnvqe,input>=0?"stream":ui_speaker_track());
    speaker_cancelled=0;
    playing_sequence=match?match->sequence:0;
    replaying=replay;
    tts_volume=input>=0&&!replay?level:0;
    tts_error=tts_playing=0;
    if(playing_sequence)
        printf("ACCESS_TTS sequence=%u level=%d pid=%d\n",playing_sequence,level,(int)pid);
    else printf("FACTORY_%s level=%d pid=%d\n",replay?"MIC_PLAY":tts_volume?"TTS":"SPK",level,(int)pid);
    return 0;
}
int factory_speaker(int level) {return start_player(level,-1,NULL,0);}
int factory_play_recording(int level,int input) {return start_player(level,input,NULL,1);}
int factory_audio_busy(void) {return speaker_pid||synthesizing;}
int factory_replay_result(void) {return replaying?0:replay_result;}
static int start_speech(const char *text,int level,const struct greeting *match)
{
    if(!KY50_LCD_RST_K13||level<1||level>8)return -EINVAL;
    if(speaker_pid||synthesizing)return -EBUSY;
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair))return -errno;
    int rc=start_player(level,pair[1],match,0);
    close(pair[1]);
    if(!rc) {
        rc=match?tts_start_greeting(match->name,pair[0]):tts_start_stream(text,pair[0]);
        if(rc) {tts_error=rc;kill(speaker_pid,SIGTERM);}
        else synthesizing=1;
    }
    close(pair[0]);
    return rc;
}
int factory_tts(const char *text,int level) { return start_speech(text,level,NULL); }
static void play_next_greeting(void)
{
    if(!KY50_LCD_RST_K13 || !greeting_count || speaker_pid || synthesizing)return;
    struct greeting *match=&greetings[greeting_head];
    int rc=start_speech(NULL,ui_tts_level(),match);
    if(rc)fprintf(stderr,"ACCESS_TTS sequence=%u start_error=%d\n",match->sequence,rc);
    memset(match,0,sizeof(*match));
    greeting_head=(greeting_head+1)%GREETING_CAPACITY;
    --greeting_count;
}
void speaker_recognized(unsigned sequence,const char *name)
{
    if(!KY50_LCD_RST_K13||!sequence)return;
    if(greeting_count==GREETING_CAPACITY) {
        fprintf(stderr,"ACCESS_TTS queue full, dropping sequence=%u\n",greetings[greeting_head].sequence);
        greeting_head=(greeting_head+1)%GREETING_CAPACITY;
        --greeting_count;
    }
    struct greeting *match=&greetings[(greeting_head+greeting_count)%GREETING_CAPACITY];
    match->sequence=sequence;
    match->requested_ms=ui_monotonic_ms();
    app_utf8_copy(match->name,sizeof(match->name),name?name:"");
    ++greeting_count;
    play_next_greeting();
}
void factory_speaker_cancel(void)
{
    memset(greetings,0,sizeof(greetings));
    greeting_head=greeting_count=0;
    if((!speaker_pid&&!synthesizing)||speaker_cancelled)return;
    speaker_cancelled=1;
    if(KY50_LCD_RST_K13&&synthesizing)tts_cancel();
    if(speaker_pid)kill(speaker_pid,SIGTERM);
}
static void speaker_reap(int stopping)
{
    if(KY50_LCD_RST_K13&&synthesizing) {
        if(!playing_sequence&&!stopping&&!speaker_cancelled&&!tts_playing&&tts_has_pcm()) {
            ui_tts_state(TTS_PLAYING);
            tts_playing=1;
        }
        int rc=tts_finish(stopping,NULL);
        if(!rc)return;
        synthesizing=0;
        if(rc<0&&!speaker_cancelled) {
            tts_error=rc;
            if(speaker_pid)kill(speaker_pid,SIGTERM);
        }
    }
    if(!speaker_pid)return;
    int status=0;
    pid_t rc;
    do { rc=waitpid(speaker_pid,&status,stopping?0:WNOHANG); } while(rc<0&&errno==EINTR);
    if(!rc)return;
    int ok=!tts_error&&rc>0&&WIFEXITED(status)&&WEXITSTATUS(status)==0;
    const char *result=speaker_cancelled?"cancel":ok?"done":"failed";
    if(playing_sequence)
        printf("ACCESS_TTS sequence=%u pid=%d result=%s status=%d\n",playing_sequence,(int)speaker_pid,result,status);
    else printf("FACTORY_%s pid=%d result=%s status=%d\n",replaying?"MIC_PLAY":tts_volume?"TTS":"SPK",(int)speaker_pid,result,status);
    speaker_pid=0;
    if(replaying) {
        replay_result=speaker_cancelled?-ECANCELED:ok?1:-EIO;
        replaying=0;
    } else if(!stopping&&!playing_sequence) {
        if(tts_volume)ui_tts_state(speaker_cancelled?TTS_IDLE:tts_error==-E2BIG?TTS_TOO_LONG:ok?TTS_DONE:TTS_FAILED);
        else ui_speaker_state(speaker_cancelled?SPK_IDLE:ok?SPK_DONE:SPK_FAILED);
    }
    playing_sequence=0;
}
const char *factory_poll(void)
{
    speaker_reap(0);
    play_next_greeting();
    if(relay_until&&ui_monotonic_ms()>=relay_until+30) {
        relay_until=0;return "继电器测试计时结束";
    }
    return NULL;
}
void factory_stop(void)
{
    factory_speaker_cancel();
    speaker_reap(1);
    if(lights_fd>=0) { close(lights_fd);lights_fd=-1; }
    relay_control_stop();
    relay_until=0;
}
