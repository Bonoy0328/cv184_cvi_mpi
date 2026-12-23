#include "tts_task.h"
#include "tts_channel.hpp"
#include "../tts_cv184x/tts_engine.hpp"
#include "../tts_cv184x/text_frontend.hpp"
#include <flite.h>
#include <atomic>
#include <condition_variable>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" cst_voice *register_cmu_us_kal16(const char *);
extern "C" void unregister_cmu_us_kal16(cst_voice *);
extern "C" decltype(bmrt_launch_data) __real_bmrt_launch_data;
namespace {
std::atomic<bool> cancelled{false};
std::mutex submit;
std::condition_variable available;
unsigned visionWaiting;
bool submitting;
void checkpoint() {
    if (cancelled.load()) throw std::runtime_error("cancelled");
}
// Only NPU launches occupy the slot. A pending vision request goes before
// the next speech window. Also release the slot if the child disconnects.
struct Slot {
    explicit Slot(bool speech) {
        std::unique_lock<std::mutex> guard(submit);
        if(!speech) ++visionWaiting;
        available.wait(guard,[speech] {
            return (speech && cancelled.load()) || (!submitting && (!speech || !visionWaiting));
        });
        if(!speech) --visionWaiting;
        else checkpoint();
        submitting=true;
    }
    ~Slot() {
        { std::lock_guard<std::mutex> guard(submit); submitting=false; }
        available.notify_all();
    }
};
}
// --wrap covers the statically linked vision SDK.
extern "C" bool __wrap_bmrt_launch_data(void *rt,const char *net,void *const inputs[],
    const bm_shape_t shapes[],int ni,void *outputs[],bm_shape_t actual[],int no,bool user) {
    Slot slot(false);
    return __real_bmrt_launch_data(rt,net,inputs,shapes,ni,outputs,actual,no,user);
}

namespace {
constexpr const char *Dir="tts/";
constexpr size_t MaxSamples=Rate*55;
std::atomic<bool> hasPcm{false};
int streamFd=-1;
Time requested;
// The single CPU is shared with camera conversion and LVGL. Favor the
// first block only. NPU submissions still yield to waiting vision jobs.
int originalNice;
struct Output {
    size_t total=0;
    // Only the offline reference tool needs a complete WAV.
    std::vector<int16_t> samples;
    void emit(const int16_t *data,size_t n) {
        checkpoint();
        if(n>MaxSamples-total) throw std::length_error("audio too long");
        if(!total) {
            printf("TTS first_pcm_ms=%.1f samples=%zu\n",ms(requested),n);
            if(streamFd>=0) setpriority(PRIO_PROCESS,0,originalNice);
        }
        if(streamFd>=0) check(zh::sendBytes(streamFd,data,n*sizeof(*data)),"stream PCM");
        else samples.insert(samples.end(),data,data+n);
        total+=n;
        hasPcm.store(true);
    }
};
struct SplitPhrase {};
struct MandarinProcess {
    pid_t pid=-1;
    int fd=-1;
    MandarinProcess(const MandarinProcess&)=delete;
    MandarinProcess& operator=(const MandarinProcess&)=delete;
    MandarinProcess() {
        int pair[2];
        check(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair),"speech socket");
        timeval timeout{8,0};
        int rc=setsockopt(pair[0],SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
        posix_spawn_file_actions_t actions;
        if(!rc && !(rc=posix_spawn_file_actions_init(&actions))) {
            char path[]="./tts/ky50_zh";
            char *args[]={path,nullptr};
            rc=posix_spawn_file_actions_adddup2(&actions,pair[1],STDIN_FILENO);
            if(!rc) rc=posix_spawn(&pid,path,&actions,nullptr,args,environ);
            posix_spawn_file_actions_destroy(&actions);
        }
        close(pair[1]);
        if(rc) { close(pair[0]); throw std::runtime_error("start Mandarin helper"); }
        fd=pair[0];
    }
    bool finish() {
        int status=0;
        pid_t rc;
        do { rc=waitpid(pid,&status,0); } while(rc<0 && errno==EINTR);
        pid=-1;
        return rc>0 && WIFEXITED(status) && WEXITSTATUS(status)==0;
    }
    ~MandarinProcess() {
        close(fd);
        if(pid>0) {
            // On cancellation the child is blocked waiting for a grant.
            // EOF lets it unwind normally. Terminate a hung launch on timeout.
            if(cancelled.load()) {
                for(int i=0;i<50;++i) {
                    int rc=waitpid(pid,nullptr,WNOHANG);
                    if(rc==pid || (rc<0 && errno==ECHILD)) return;
                    usleep(10000);
                }
            }
            kill(pid,SIGKILL);
            finish();
        }
    }
    void append(const std::string& phones,Output& output) {
        zh::Request req{};
        check(phones.size()<sizeof(req.phones),"phoneme limit");
        memcpy(req.phones,phones.data(),phones.size());
        check(zh::sendBytes(fd,&req,sizeof(req)),"send phones");
        int32_t count;
        size_t sent=0;
        std::vector<int16_t> block;
        for(;;) {
            check(zh::readWord(fd,count),"Mandarin helper disconnected");
            if(count==zh::Begin) {
                Slot slot(true);
                check(zh::sendWord(fd,zh::Grant) && zh::readWord(fd,count) && count==zh::End,
                      "Mandarin launch");
            } else if(count==zh::Split && !sent) {
                check(finish(),"Mandarin duration");
                throw SplitPhrase{};
            } else if(count==0) {
                check(sent && finish(),"Mandarin completion");
                return;
            } else {
                check(count>0 && count<=Window*Hop && sent+count<=Frames*Hop,"PCM length");
                block.resize(count);
                check(zh::receive(fd,block.data(),count*sizeof(int16_t)),"Mandarin PCM");
                output.emit(block.data(),block.size());
                sent+=count;
            }
        }
    }
};
struct Synth : Output {
    std::unique_ptr<cst_voice,decltype(&unregister_cmu_us_kal16)> voice{nullptr,unregister_cmu_us_kal16};
    void latin(const std::string& text) {
        if (!voice) {
            flite_init();
            voice.reset(register_cmu_us_kal16(nullptr));
            check(!!voice,"English voice");
            feat_set_float(voice->features,"int_f0_target_mean",135.0f);
            feat_set_float(voice->features,"int_f0_target_stddev",14.0f);
            feat_set_float(voice->features,"duration_stretch",1.20f);
        }
        std::unique_ptr<cst_wave,decltype(&delete_wave)> w(flite_text_to_wave(text.c_str(),voice.get()),delete_wave);
        check(w && w->num_channels==1 && w->sample_rate==16000 && w->num_samples>0,"English waveform");
        // The small speaker attenuates the low male voice. Match speech levels
        // before the shared limiter, measuring voiced blocks rather than pauses.
        const int n=w->num_samples;
        std::vector<float> filtered(n);
        double energy=0;
        int active=0, first=n, last=0;
        float peak=0;
        for (int i=0;i<n;i+=320) {
            double block=0;
            const int end=std::min(i+320,n);
            for (int j=i;j<end;j++) {
                float y=w->samples[j]-0.55f*(j?w->samples[j-1]:0);
                filtered[j]=y;
                block+=y*y;
                peak=std::max(peak,std::abs(y));
            }
            if (block>(end-i)*80.0*80.0) {
                first=std::min(first,i);last=end;
                energy+=block;active+=end-i;
            }
        }
        check(active>0,"silent English waveform");
        double gain=std::min({12.0,28000.0/peak,4000.0/std::sqrt(energy/active)});
        first=std::max(first-1280,0);
        last=std::min(last+1280,n);
        // Keep 80 ms of context at each end and resample 16 to 24 kHz.
        size_t frames=size_t(last-first)*3/2;
        if(frames>MaxSamples-total) throw std::length_error("audio too long");
        std::vector<int16_t> chunk(frames);
        for (size_t i=0;i<frames;++i) {
            int k=first+int(i*2/3), r=int(i*2%3);
            float a=filtered[k], b=filtered[std::min(k+1,last-1)];
            chunk[i]=int16_t((a*(3-r)+b*r)*gain/3);
        }
        emit(chunk.data(),frames);
        printf("TTS English samples=%zu gain=%.2f peak=%.0f\n",frames,gain,peak*gain);
    }
    void mandarin(const std::vector<std::string>& s,size_t a,size_t b) {
        while (a<b && s[a]=="sp") ++a;
        while (b>a && s[b-1]=="sp") --b;
        if (a==b) return;
        checkpoint();
        std::string phones;
        for (size_t i=a;i<b;++i) phones+=s[i]+" ";
        try {
            MandarinProcess().append(phones+"sp",*this);
        } catch (const SplitPhrase&) {
            if (b-a<=1) throw std::length_error("Mandarin duration");
            size_t mid=(a+b)/2;
            mandarin(s,a,mid);
            mandarin(s,mid,b);
            return;
        }
    }
    FILE *run(const std::string& text,bool greeting) {
        const std::string dict=std::string(Dir)+"mandarin.tsv";
        auto phrases=greeting?ky50::prepareGreeting(text,dict):ky50::prepare(text,dict);
        for (auto& part:phrases) {
            checkpoint();
            static const int16_t silence[Rate/20]={};
            if (total) emit(silence,Rate/20);
            if (part.english.empty()) mandarin(part.syllables,0,part.syllables.size());
            else latin(part.english);
        }
        checkpoint();
        check(total>0,"empty speech");
        printf("TTS segments=%zu samples=%zu\n",phrases.size(),total);
        if(streamFd>=0) return nullptr;
        const uint32_t bytes=uint32_t(samples.size()*2);
        const uint32_t header[]={0x46464952,36+bytes,0x45564157,0x20746d66,16,0x00010001,
                                 Rate,Rate*2,0x00100002,0x61746164,bytes};
        std::unique_ptr<FILE,decltype(&fclose)> f(tmpfile(),fclose);
        check(f && fwrite(header,1,sizeof(header),f.get())==sizeof(header) &&
              fwrite(samples.data(),1,bytes,f.get())==bytes && !fseek(f.get(),0,SEEK_SET),"temporary WAV");
        return f.release();
    }
};
pthread_t tid;
std::atomic<int> result{0};
FILE *audio;
std::string request;
bool greetingRequest;
void *worker(void *) {
    int rc=-EIO;
    auto start=Clock::now();
    if(streamFd>=0) {
        originalNice=getpriority(PRIO_PROCESS,0);
        if(originalNice>-6) setpriority(PRIO_PROCESS,0,-6);
    }
    try {
        Synth synth;
        audio=synth.run(request,greetingRequest);
        rc=1;
    } catch (const std::length_error&) {
        rc=-E2BIG;
    } catch (const std::exception& e) {
        fprintf(stderr,"TTS %s\n",e.what());
    }
    if(streamFd>=0) shutdown(streamFd,SHUT_WR);
    printf("TTS %s=%.1f rc=%d\n",streamFd>=0?"producer_ms":"synthesis_ms",ms(start),rc);
    result.store(rc);
    return nullptr;
}
bool active;
}

static int startRequest(const char *text,int socket_fd,bool greeting) {
    if (!text || (!*text && !greeting) || active) return -1;
    try { request=text; } catch (...) { return -ENOMEM; }
    greetingRequest=greeting;
    audio=nullptr;
    requested=Clock::now();
    hasPcm.store(false);
    if(socket_fd>=0) {
        streamFd=fcntl(socket_fd,F_DUPFD_CLOEXEC,3);
        if(streamFd<0) return -errno;
    }
    cancelled.store(false);
    result.store(0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr,1024*1024);
    int rc=pthread_create(&tid,&attr,worker,nullptr);
    pthread_attr_destroy(&attr);
    active=!rc;
    if(rc && streamFd>=0) { close(streamFd);streamFd=-1; }
    return -rc;
}
int tts_start(const char *text) { return startRequest(text,-1,false); }
int tts_has_pcm(void) { return hasPcm.load(); }
int tts_start_stream(const char *text,int socket_fd) { return startRequest(text,socket_fd,false); }
int tts_start_greeting(const char *name,int socket_fd) {
    if(socket_fd<0) return -EINVAL;
    return startRequest(name,socket_fd,true);
}
void tts_cancel() {
    { std::lock_guard<std::mutex> guard(submit); cancelled.store(true); }
    if(streamFd>=0) shutdown(streamFd,SHUT_WR);
    available.notify_all();
}
int tts_finish(int wait,FILE **wav) {
    if (!active) return -EINVAL;
    if (!wait && !result.load()) return 0;
    pthread_join(tid,nullptr);
    active=false;
    if(streamFd>=0) { close(streamFd);streamFd=-1; }
    request.clear();
    if (cancelled.load()) {
        if (audio) fclose(audio);
        audio=nullptr;
        return -ECANCELED;
    }
    if(wav) *wav=audio;
    else if(audio) fclose(audio);
    audio=nullptr;
    return result.load();
}
