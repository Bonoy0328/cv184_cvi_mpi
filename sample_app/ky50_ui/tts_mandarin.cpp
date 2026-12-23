// Run one phrase in a fresh process. On this musl target repeated BMRuntime
// loads retain mappings of deleted /tmp/firmware*.so until the process exits.
#include "tts_channel.hpp"
#include "../tts_cv184x/tts_engine.hpp"
#include <unistd.h>
#include <sys/resource.h>

extern "C" decltype(bmrt_launch_data) __real_bmrt_launch_data;
extern "C" bool __wrap_bmrt_launch_data(void *rt,const char *net,void *const inputs[],
    const bm_shape_t shapes[],int ni,void *outputs[],bm_shape_t actual[],int no,bool user) {
    int32_t reply=0;
    if(!zh::sendWord(STDIN_FILENO,zh::Begin) || !zh::readWord(STDIN_FILENO,reply) ||
       reply!=zh::Grant) return false;
    bool ok=__real_bmrt_launch_data(rt,net,inputs,shapes,ni,outputs,actual,no,user);
    return zh::sendWord(STDIN_FILENO,zh::End) && ok;
}

int main() {
    zh::Request request{};
    if(!zh::receive(STDIN_FILENO,&request,sizeof(request)) || request.phones[sizeof(request.phones)-1])
        return 1;
    try {
        Frontend front("tts/");
        Device device;
        // Load only one graph at a time. Cancellation is checked at every
        // launch, including each vocoder window, via the wrapper above.
        Tts tts(device,"tts/",[]{});
        tts.synthesize(front,front.parse(request.phones),[](const int16_t *pcm,size_t count) {
            // The first helper inherits the producer's short CPU boost.
            if(getpriority(PRIO_PROCESS,0)<0) setpriority(PRIO_PROCESS,0,0);
            check(zh::sendWord(STDIN_FILENO,count) &&
                  zh::sendBytes(STDIN_FILENO,pcm,count*sizeof(*pcm)),"send PCM");
        });
        printf("TTS Mandarin frames=%d pcm=%08x\n",tts.length,tts.fingerprint());
        return zh::sendWord(STDIN_FILENO,0) ? 0 : 1;
    } catch(const std::length_error&) {
        return zh::sendWord(STDIN_FILENO,zh::Split) ? 0 : 1;
    } catch(const std::exception& e) {
        fprintf(stderr,"TTS Mandarin: %s\n",e.what());
        return 1;
    }
}
