/* Use the real spawn, wait and cancellation paths, with no network or clock writes. */
#include "../factory_time.h"
#include <assert.h>
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timex.h>
#include <sys/wait.h>
#include <unistd.h>

static struct timespec wall={0,500000000},boot={10,0};
static int status=STA_UNSYNC,writes,fail_write;

int __wrap_clock_gettime(clockid_t id,struct timespec *ts)
{
    assert(id==CLOCK_BOOTTIME || id==CLOCK_REALTIME);
    *ts=id==CLOCK_BOOTTIME?boot:wall;
    return 0;
}
int __wrap_clock_settime(clockid_t id,const struct timespec *ts)
{
    assert(id==CLOCK_REALTIME);
    if (fail_write) { errno=EPERM; return -1; }
    writes++;
    wall=*ts;
    return 0;
}
int __wrap_adjtimex(struct timex *tx)
{
    assert(!tx->modes);
    tx->status=status;
    return status?TIME_ERROR:TIME_OK;
}

extern int __real_posix_spawn(pid_t *,const char *,const posix_spawn_file_actions_t *,
    const posix_spawnattr_t *,char *const[],char *const[]);
int __wrap_posix_spawn(pid_t *p,const char *path,const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attr,char *const args[],char *const env[])
{
    assert(!strcmp(path,"/bin/ntpdate") && !strcmp(args[2],"-q") && !strcmp(args[3],"-u"));
    if (!strcmp(getenv("FIXTURE"),"missing")) return ENOENT;
    return __real_posix_spawn(p,"/proc/self/exe",actions,attr,args,env);
}

static int ntpdate(void)
{
    const char *mode=getenv("FIXTURE");
    if (!strcmp(mode,"timeout")) { sleep(5); return 1; }
    puts("server 192.0.2.1, stratum 2, offset +12.000000, delay 0.1");
    if (!strcmp(mode,"fail")) return 1;
    if (!strcmp(mode,"no-selection")) return 0;
    if (!strcmp(mode,"epoch"))
        fprintf(stderr,"1 Jan 00:00:00 ntpdate[10]: step time server 192.0.2.1 offset +1797924599.500000 sec\n");
    else
        printf("22 Dec 07:30:00 ntpdate[11]: adjust time server 192.0.2.2 offset %s sec\n",mode);
    return 0;
}

static struct tm t;
static int query(const char *fixture,int jump)
{
    setenv("FIXTURE",fixture,1);
    assert(!factory_time_start(10));
    assert(factory_time_running() && factory_time_start(11)==-EBUSY);
    wall.tv_sec+=jump;
    int rc=-EINPROGRESS;
    for (int i=0;i<1500 && rc==-EINPROGRESS;i++) {
        usleep(1000);
        rc=factory_time_poll(12+i,&t);
    }
    assert(!factory_time_running());
    return rc;
}

int main(int argc,char **argv)
{
    (void)argv;
    if (argc>1) return ntpdate();
    assert(factory_time_for_rtc(&t)==-ENODATA);
    setenv("FIXTURE","missing",1);
    assert(factory_time_start(0)==-ENOENT && !factory_time_running());
    setenv("FIXTURE","timeout",1);
    assert(!factory_time_start(10));
    assert(factory_time_poll(20010,&t)==-ETIMEDOUT);
    assert(!factory_time_start(30));
    factory_time_cancel();
    assert(!factory_time_running() && waitpid(-1,NULL,WNOHANG)==-1 && errno==ECHILD);
    assert(query("fail",0)==-ENETUNREACH);
    assert(query("no-selection",0)==-EBADMSG);
    assert(query("nan",0)==-EBADMSG);
    assert(query("+10.00",0)==-ERANGE);
    fail_write=1;
    assert(query("epoch",0)==-EPERM && !writes);
    fail_write=0;
    assert(!query("epoch",0) && writes==1);
    assert(wall.tv_sec==1797924600 && !wall.tv_nsec);
    assert(!factory_time_for_rtc(&t) && t.tm_year==126 && t.tm_mon==11 && t.tm_mday==22 &&
           t.tm_hour==15 && t.tm_min==30 && t.tm_sec==0);
    status|=STA_CLOCKERR;
    assert(factory_time_for_rtc(&t)==-ENODATA);
    status=STA_UNSYNC;
    wall.tv_sec+=301;boot.tv_sec+=301;
    assert(factory_time_for_rtc(&t)==-ENODATA);
    assert(!query("-0.031250",0) && wall.tv_nsec==968750000 && writes==2);
    assert(query("+0.031250",3)==-EAGAIN && writes==2);
    assert(factory_time_for_rtc(&t)==-ENODATA);
    status=0;
    assert(!factory_time_for_rtc(&t));
    puts("PASS NTP selection, cancellation, expiry, wall step, UTC+8 and RTC guard");
    return 0;
}
