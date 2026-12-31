/* Exercise the production queue without spawning a player or touching a relay. */
#include "factory.h"
#include "settings.h"
#include "tts_task.h"
#include "ui.h"
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>

static int count,failed,playing,stopped;
static struct playback_settings cfg={0,275,68,220,8000,{1,1,SPEECH_BANDS},1};
const char *ui_speaker_track(void){return "./spk/ch_060.wav";}
const struct playback_settings *ui_speaker_settings(void){return &cfg;}
enum {GREETING,SPK,TEST_TTS,MIC};
static int source;
static char spoken[12][129];
uint64_t ui_monotonic_ms(void){return 1000;}
uint64_t ui_tts_request_ms(void){return 0;}
int ui_tts_level(void){return 5;}
void ui_tts_state(enum tts_status s){assert(source==TEST_TTS&&(s==TTS_PLAYING||s==TTS_DONE));}
void ui_speaker_state(enum speaker_state s){assert(source==SPK&&s==SPK_DONE);}
void relay_control_stop(void){}
int tts_has_pcm(void){return 1;}
void tts_cancel(void){stopped=1;}
int tts_finish(int wait,FILE **wav){(void)wait;(void)wav;return stopped?-ECANCELED:1;}
int tts_start_stream(const char *s,int fd){assert(source==TEST_TTS&&s&&fd>=0);return 0;}
int tts_start_greeting(const char *s,int fd)
{
    assert(fd>=0 && count<12 && strlen(s)<sizeof(spoken[0]));
    strcpy(spoken[count++],s);
    return 0;
}
int __wrap_posix_spawn(pid_t *pid,const char *path,const posix_spawn_file_actions_t *a,
                       const posix_spawnattr_t *attr,char *const args[],char *const env[])
{
    (void)a;(void)attr;(void)env;
    assert(!playing && !strcmp(path,"./spk/ky50_play"));
    assert(!strcmp(args[1],cfg.filter?"--clear":"--flat")&&!strcmp(args[2],"--level"));
    assert(!strcmp(args[3],"5"));
    const char *options[]={"--gain","275","--peak","68","--low-hz","220","--high-hz","8000"};
    for(int i=0;i<8;i++)assert(!strcmp(args[i+4],options[i]));
    assert(!strcmp(args[12],"--fx")&&!strcmp(args[13],"1,1,250:-4:10,500:-2:10,1000:0:10,2500:2:10,4000:2:10"));
    assert(!strcmp(args[14],"--dnvqe")&&!strcmp(args[15],cfg.dnvqe?"1":"0"));
    if(source==SPK)assert(!strcmp(args[16],"./spk/ch_060.wav")&&!args[17]);
    else assert(!strcmp(args[16],"--stream")&&!strcmp(args[17],source==TEST_TTS?"0":"1000")&&!args[18]);
    if(failed)return ENOENT;
    *pid=111;
    playing=1;stopped=0;
    return 0;
}
int __wrap_kill(pid_t pid,int sig)
{
    assert(pid==111 && sig==SIGTERM);
    stopped=1;playing=0;
    return 0;
}
pid_t __wrap_waitpid(pid_t pid,int *status,int opts)
{
    (void)opts;
    assert(pid==111);
    *status=stopped?SIGTERM:0;
    return playing?0:pid;
}
static void complete(void){playing=0;factory_poll();}
int main(void)
{
    for(cfg.filter=0;cfg.filter<=1;cfg.filter++) {
        cfg.dnvqe=cfg.filter;
        source=SPK;assert(!factory_speaker(5));complete();
        source=MIC;assert(!factory_play_recording(5,0));complete();assert(factory_replay_result()==1);
        source=TEST_TTS;assert(!factory_tts("你好",5));complete();
    }
    source=GREETING;cfg.filter=1;
    puts("PASS shared SPK, MIC and TTS parameters");
    speaker_recognized(0,"ignored");
    char next[]="张三";
    speaker_recognized(1,"Alice");
    speaker_recognized(2,next);
    next[0]=0;
    speaker_recognized(3,"");
    factory_poll();
    assert(count==1 && !strcmp(spoken[0],"Alice"));
    complete();assert(count==2 && !strcmp(spoken[1],"张三"));
    complete();assert(count==3 && !spoken[2][0]);
    complete();assert(!playing);
    failed=1;speaker_recognized(4,"unavailable");
    failed=0;speaker_recognized(5,"恢复");
    assert(count==4 && !strcmp(spoken[3],"恢复"));
    speaker_recognized(6,"discard");
    factory_speaker_cancel();factory_poll();
    assert(stopped && count==4 && !playing);
    speaker_recognized(7,"first");
    for(unsigned i=8;i<=12;i++)speaker_recognized(i,i==8?"oldest":"queued");
    for(int i=0;i<5;i++)complete();
    assert(count==9 && !strcmp(spoken[5],"queued") && !playing);
    factory_stop();
    puts("PASS recognition audio: ordered snapshots, anonymous, busy, unavailable, cancel, bounded queue");
}
