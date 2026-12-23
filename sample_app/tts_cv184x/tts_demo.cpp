#include "tts_engine.hpp"

namespace {
int run(int argc, char** argv) {
    std::string dir = ".", custom;
    int count = 1;
    bool both = true;
    for (int i=1; i<argc; ++i) {
        const std::string key = argv[i];
        if (key == "--help") {
            std::puts("tts_demo [--out existing_dir] [--repeat 1..10000] [--phones 'n in2 h ao3 sp']");
            return 0;
        }
        check(i+1 < argc, "missing value " + key);
        std::string value = argv[++i];
        if (key == "--out") dir = value;
        else if (key == "--phones") { custom = value; both = false; }
        else if (key == "--repeat") {
            char* end;
            long n = std::strtol(value.c_str(), &end, 10);
            check(*end == 0 && n >= 1 && n <= 10000, "bad repeat");
            count = int(n);
        } else throw std::runtime_error("unknown option " + key);
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    memory("start");
    const auto boot = Clock::now();
    Frontend front;
    std::vector<std::vector<Token>> tests{front.parse(both ? Long : custom)};
    if (both) tests.push_back(front.parse(Short));
    Device dev;
    {
        Tts tts(dev);
        std::printf("READY load_ms=%.3f\n", ms(boot));
        uint32_t expected[2]{};
        for (int i=0; i<count; ++i) {
            for (size_t j=0; j<tests.size(); ++j) {
                const char* tag = both ? (j ? "short" : "long") : "custom";
                Metrics t = tts.synthesize(front, tests[j]);
                double ready = ms(boot);
                auto hash = tts.fingerprint();
                std::printf("RUN case=%s iter=%d frames=%d blocks=%d enc_ms=%.3f dec_ms=%.3f voc_ms=%.3f "
                            "max_block_ms=%.3f first_ms=%.3f total_ms=%.3f rtf=%.6f since_load_ms=%.3f "
                            "clip=%d pcm_hash=%08x\n", tag, i+1, tts.length, t.blocks, t.enc, t.dec,
                            t.voc, t.worstBlock, t.first, t.total, t.total/(tts.length*12.5), ready, t.clipped, hash);
                if (i == 0) {
                    expected[j] = hash;
                    tts.save(dir + "/" + tag);
                } else check(hash == expected[j], "non-repeatable PCM");
            }
            if (!i || (i+1)%10 == 0 || i+1 == count) memory("loop");
        }
    }
    memory("unloaded");
    std::printf("DONE utterances=%zu\n", tests.size()*count);
    return 0;
}
}
int main(int argc, char** argv) {
    try { return run(argc,argv); }
    catch (const std::exception& e) {
        std::fprintf(stderr,"TTS error: %s\n",e.what());
        return 1;
    }
}
