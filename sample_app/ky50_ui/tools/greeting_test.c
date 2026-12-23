/* Exercise the production queue without spawning a player or touching a relay. */
#include "factory.h"
#include "tts_task.h"
#include "ui.h"
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>

static int count,failed,playing,stopped;
static char spoken[12][129];
uint64_t ui_monotonic_ms(void){return 1000;}
uint64_t ui_tts_request_ms(void){return 0;}
int ui_tts_level(void){return 5;}
void ui_tts_state(enum tts_status s){(void)s;assert(0);}
void ui_speaker_state(enum speaker_state s){(void)s;assert(0);}
void relay_control_stop(void){}
int tts_has_pcm(void){return 1;}
void tts_cancel(void){stopped=1;}
int tts_finish(int wait,FILE **wav){(void)wait;(void)wav;return stopped?-ECANCELED:1;}
int tts_start_stream(const char *s,int fd){(void)s;(void)fd;assert(0);}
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
    assert(!strcmp(args[3],"5") && !strcmp(args[4],"--stream") && !strcmp(args[5],"1000") && !args[6]);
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
