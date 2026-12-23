// Run from a staged K13 application directory, with the main UI stopped.
// Only the two public Mandarin prompts are written, to a caller-supplied directory.
#include "../tts_task.h"
#include "../../tts_cv184x/text_frontend.hpp"
#include <cstdio>
#include <cstring>
#include <cassert>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <unistd.h>

static int rss() {
    FILE *f=fopen("/proc/self/status","r");
    assert(f);
    char line[160];
    int kb=0;
    while(fgets(line,sizeof(line),f) && sscanf(line,"VmRSS: %d",&kb)!=1) {}
    fclose(f);
    assert(kb>0);
    return kb;
}

// Compare the actual socket transport against the offline WAV. Read sizes
// deliberately cross both sample and vocoder window boundaries.
static void check_stream(const char *text, FILE *reference, bool greeting=false) {
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair));
    assert(!(greeting?tts_start_greeting(text,pair[1]):tts_start_stream(text,pair[1])));
    close(pair[1]);
    assert(!fseek(reference,44,SEEK_SET));
    unsigned char chunk[4093],expected[4093];
    int bytes=0;
    for(;;) {
        ssize_t n=read(pair[0],chunk,sizeof(chunk));
        assert(n>=0);
        if(!n)break;
        assert(fread(expected,1,n,reference)==size_t(n) && !memcmp(chunk,expected,n));
        bytes+=n;
    }
    close(pair[0]);
    assert(bytes && fgetc(reference)==EOF && tts_finish(1,nullptr)==1);
    printf("PASS stream_bytes=%d\n",bytes);
}

static void cancel_stream() {
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair));
    int size=4096;
    assert(!setsockopt(pair[1],SOL_SOCKET,SO_SNDBUF,&size,sizeof(size)));
    assert(!tts_start_stream("您好，识别成功，请开门。",pair[1]));
    close(pair[1]);
    char data[1024];
    assert(read(pair[0],data,sizeof(data))>0);
    tts_cancel();
    assert(tts_finish(1,nullptr)==-ECANCELED);
    close(pair[0]);
    printf("PASS cancel during streaming\n");
}

static void soak() {
    int base=0;
    for(int i=1;i<=64;++i) {
        FILE *wav=nullptr;
        assert(tts_start("您好")==0 && tts_finish(1,&wav)==1 && wav);
        assert(!fseek(wav,0,SEEK_END) && ftell(wav)==32444);
        fclose(wav);
        int kb=rss();
        if(i==1) base=kb;
        struct statvfs s{};
        assert(!statvfs("/tmp",&s));
        printf("SOAK n=%d rss_kb=%d tmp_free_kb=%llu\n",i,kb,
               (unsigned long long)s.f_bavail*s.f_frsize/1024);
        assert(kb<base+4096);
    }
    FILE *long_wav=nullptr;
    assert(!tts_start(std::string(64,'1').c_str()));
    assert(tts_finish(1,&long_wav)==1 && long_wav);
    assert(!fseek(long_wav,0,SEEK_END) && ftell(long_wav)>48000);
    printf("PASS digits=64 wav_bytes=%ld\n",ftell(long_wav));
    fclose(long_wav);
}

int main(int argc,char **argv) {
    assert(argc==2 || (argc==3 && !strcmp(argv[2],"--soak")));
    const char *text[]={"您好。","您好，识别成功，请开门。","Hello world","欢迎使用 KY50","工号00123",
                        "This is a test","你好 test 123","请重试", "ABCD"};
    setvbuf(stdout,nullptr,_IOLBF,0);
    cancel_stream();
    for(unsigned i=0;i<sizeof(text)/sizeof(text[0]);i++) {
        if(i==2) {
            assert(tts_start("测试取消")==0);
            usleep(20000);
            tts_cancel();
            FILE *unused=nullptr;
            assert(tts_finish(1,&unused)==-ECANCELED && !unused);
        }
        assert(!tts_start(text[i]));
        assert(tts_start("busy")<0);
        FILE *wav=nullptr;
        assert(tts_finish(1,&wav)==1 && wav);
        unsigned char header[44];
        assert(fread(header,1,44,wav)==44&&!memcmp(header,"RIFF",4));
        unsigned frames=0,peak=0;
        std::string path=std::string(argv[1])+(i?"/long.wav":"/short.wav");
        FILE *out=i<2?fopen(path.c_str(),"wb"):nullptr;
        if(i<2)assert(out&&fwrite(header,1,44,out)==44);
        short sample;
        while(fread(&sample,sizeof(sample),1,wav)) {
            peak=std::max(peak,unsigned(std::abs(int(sample))));
            frames++;
            if(out) assert(fwrite(&sample,sizeof(sample),1,out)==1);
        }
        if(out)assert(!fclose(out));
        check_stream(text[i],wav);
        fclose(wav);
        printf("PASS prompt=%u samples=%u peak=%u\n",i,frames,peak);
        assert(frames>1200&&peak>100);
    }
    const char *names[]={"张三","","  ","Alice 08"};
    const char *expected[]={"你好，张三，识别成功","你好，识别成功","你好，识别成功","你好，Alice 08，识别成功"};
    for(unsigned i=0;i<4;i++) {
        FILE *reference=nullptr;
        assert(!tts_start(expected[i]) && tts_finish(1,&reference)==1 && reference);
        check_stream(names[i],reference,true);
        fclose(reference);
        printf("PASS recognition greeting=%u\n",i);
    }
    if(argc==3) soak();
}
