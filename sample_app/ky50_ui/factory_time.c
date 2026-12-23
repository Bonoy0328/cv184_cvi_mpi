#include "factory_time.h"
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/timex.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
enum { QUERY_MS=20000, TRUST_SEC=300 };
#define US_PER_SEC 1000000LL

/* Both clocks advance together, including across suspend. A wall clock step
 * invalidates an outstanding offset and any previous one-shot sync. */
struct sample { int64_t utc, boot; };
static struct sample started, verified;
static pid_t child;
static FILE *output;
static uint64_t deadline;

static int sample_clocks(struct sample *s)
{
    struct timespec utc,boot;
    if (clock_gettime(CLOCK_BOOTTIME,&boot) || clock_gettime(CLOCK_REALTIME,&utc))
        return -errno;
    s->utc=utc.tv_sec*US_PER_SEC+utc.tv_nsec/1000;
    s->boot=boot.tv_sec*US_PER_SEC+boot.tv_nsec/1000;
    return 0;
}

static int consistent(struct sample a,struct sample b)
{
    int64_t drift=(b.utc-a.utc)-(b.boot-a.boot);
    return b.boot>=a.boot && drift>=-250000 && drift<=250000;
}

static int local_time(int64_t utc_us,struct tm *date)
{
    int64_t local=utc_us/US_PER_SEC+8*3600;
    time_t t=(time_t)local;
    return (int64_t)t==local && gmtime_r(&t,date) && date->tm_year>=124 && date->tm_year<=199;
}

int factory_time_for_rtc(struct tm *beijing)
{
    struct timex tx={0};
    int state=adjtimex(&tx);
    if (state<0) return -errno;
    struct sample now;
    int rc=sample_clocks(&now);
    if (rc) return rc;
    if (!local_time(now.utc,beijing)) return -ENODATA;
    /* clock_settime marks Linux unsynchronised until ntpd catches up. Only
     * accept our own recent read-back in this gap. Never force kernel flags. */
    if (state!=TIME_ERROR && !(tx.status&STA_UNSYNC)) return 0;
    if (!(tx.status&STA_UNSYNC) || (tx.status&STA_CLOCKERR) || !verified.utc ||
        now.boot-verified.boot>TRUST_SEC*US_PER_SEC || !consistent(verified,now))
        return -ENODATA;
    return 0;
}

int factory_time_running(void) { return child>0; }

void factory_time_cancel(void)
{
    if (child>0) {
        kill(child,SIGKILL);
        while (waitpid(child,NULL,0)<0 && errno==EINTR) {}
        child=0;
    }
    if (output) fclose(output);
    output=NULL;
}

int factory_time_start(uint64_t now_ms)
{
    if (child) return -EBUSY;
    int rc=sample_clocks(&started);
    if (rc) return rc;
    /* Match the firmware's ntp.conf and use an unprivileged source port
     * alongside ntpd. -q leaves all clock writes to the verified UI path. */
    char *argv[]={"/bin/ntpdate","-4","-q","-u","-p","2","-t","2",
                  "0.pool.ntp.org","1.pool.ntp.org",NULL};
    output=tmpfile();
    if (!output) return -errno;
    posix_spawn_file_actions_t actions;
    rc=posix_spawn_file_actions_init(&actions);
    if (!rc) {
        rc=posix_spawn_file_actions_adddup2(&actions,fileno(output),STDOUT_FILENO);
        if (!rc) rc=posix_spawn_file_actions_adddup2(&actions,fileno(output),STDERR_FILENO);
        pid_t pid;
        if (!rc) rc=posix_spawn(&pid,argv[0],&actions,NULL,argv,environ);
        posix_spawn_file_actions_destroy(&actions);
        if (!rc) child=pid;
    }
    if (rc) { factory_time_cancel(); return -rc; }
    deadline=now_ms+QUERY_MS;
    return 0;
}

static int apply_result(struct tm *beijing)
{
    /* The SDK's ntpdate 4.2.8p15 prints individual samples, then one
     * selected "adjust/step time server ... offset ... sec" result. */
    char line[256];
    double offset=0;
    int selected=0;
    rewind(output);
    while (fgets(line,sizeof(line),output)) {
        char *p=strstr(line,"adjust time server ");
        if (!p) p=strstr(line,"step time server ");
        if (!p) continue;
        int end=0;
        if (sscanf(p,"%*s time server %*s offset %lf sec %n",&offset,&end)!=1 ||
            !end || p[end] || !isfinite(offset) || fabs(offset)>4102444800.0)
            return -EBADMSG;
        selected++;
    }
    if (selected!=1 || ferror(output)) return -EBADMSG;
    struct sample target,after;
    int rc=sample_clocks(&target);
    if (rc) return rc;
    if (!consistent(started,target)) return -EAGAIN;
    target.utc+=(int64_t)(offset*US_PER_SEC);
    if (!local_time(target.utc,beijing)) return -ERANGE;
    struct timespec set={.tv_sec=target.utc/US_PER_SEC,.tv_nsec=(target.utc%US_PER_SEC)*1000};
    if (clock_settime(CLOCK_REALTIME,&set)) return -errno;
    verified=(struct sample){0};
    rc=sample_clocks(&after);
    if (rc) return rc;
    if (!consistent(target,after) || !local_time(after.utc,beijing)) return -EIO;
    verified=after;
    return 0;
}

int factory_time_poll(uint64_t now_ms,struct tm *beijing)
{
    if (!child) return -ENOENT;
    if (now_ms>=deadline) {
        factory_time_cancel();
        return -ETIMEDOUT;
    }
    int status;
    pid_t done=waitpid(child,&status,WNOHANG);
    if (!done || (done<0 && errno==EINTR)) return -EINPROGRESS;
    child=0;
    int rc=done<0?-errno:!WIFEXITED(status)||WEXITSTATUS(status)?-ENETUNREACH:apply_result(beijing);
    factory_time_cancel();
    return rc;
}
