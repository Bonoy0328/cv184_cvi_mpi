#pragma once
// Shared model implementation. The demo holds all three graphs, KY50 loads one at a time.
#include <bmruntime_interface.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
using Shape = std::vector<int>;
constexpr int Width = 128, Tokens = 48, Frames = 384, Bins = 80;
constexpr int Window = 60, Margin = 14, Hop = 300, Rate = 24000;
constexpr char Long[] = "n in2 h ao3 sp sh iii2 b ie2 ch eng2 g ong1 sp q ing3 k ai1 m en2 sp";
constexpr char Short[] = "n in2 h ao3 sp";
static_assert(sizeof(float) == 4 && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "little endian required");

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
double ms(Time start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
long field(const char* file, const char* key) {
    std::ifstream f(file);
    std::string line;
    while (std::getline(f, line)) {
        if (line.compare(0, std::strlen(key), key) == 0)
            return std::strtol(line.c_str() + std::strlen(key), nullptr, 10);
    }
    return -1;
}
void memory(const char* stage) {
    long long used = -1;
    if (auto dir = std::getenv("TTS_ION_DIR"))
        std::ifstream(std::string(dir) + "/alloc_mem") >> used;
    std::printf("MEM stage=%s rss_kb=%ld hwm_kb=%ld available_kb=%ld ion_used_bytes=%lld\n",
        stage, field("/proc/self/status","VmRSS:"), field("/proc/self/status","VmHWM:"),
        field("/proc/meminfo","MemAvailable:"), used);
}

struct Device {
    bm_handle_t handle = nullptr;
    Device() { check(bm_dev_request(&handle, 0) == BM_SUCCESS, "bm_dev_request"); }
    ~Device() { bm_dev_free(handle); }
    Device(const Device&) = delete;
};

class Network {
    void* rt = nullptr;
    const bm_net_info_t* info = nullptr;
    std::string name;
    void validate(bool input, const std::vector<Shape>& expected) const {
        const auto& stage = info->stages[0];
        const auto* types = input ? info->input_dtypes : info->output_dtypes;
        const auto* shapes = input ? stage.input_shapes : stage.output_shapes;
        int count = input ? info->input_num : info->output_num;
        check(types && shapes && count == int(expected.size()), name + " tensor count");
        for (int i = 0; i < count; ++i) {
            const auto& e = expected[i];
            check(types[i] == BM_FLOAT32 && shapes[i].num_dims == int(e.size()) &&
                  std::equal(e.begin(), e.end(), shapes[i].dims), name + " dtype/shape");
        }
    }
public:
    Network() = default;
    Network(const Network&) = delete;
    void unload() {
        if (rt) bmrt_destroy(rt);
        rt = nullptr;
        info = nullptr;
    }
    ~Network() { unload(); }
    void load(Device& dev, const std::string& net, const std::vector<Shape>& inputs,
              const std::vector<Shape>& outputs, const std::string& root = "") {
        const auto start = Clock::now();
        name = net;
        rt = bmrt_create(dev.handle);
        check(rt && bmrt_load_bmodel(rt, (root + name + "_BF16.bmodel").c_str()), "load " + name);
        info = bmrt_get_network_info(rt, name.c_str());
        check(info && !info->is_dynamic && info->stage_num == 1 && info->stages, "bad net " + name);
        validate(true, inputs);
        validate(false, outputs);
        std::printf("LOAD model=%s ms=%.3f\n", name.c_str(), ms(start));
        memory(name.c_str());
    }
    double run(std::initializer_list<void*> inputs, std::initializer_list<void*> outputs) {
        void* out[2]{};
        bm_shape_t actual[2]{};
        check(int(inputs.size()) == info->input_num && int(outputs.size()) == info->output_num &&
              outputs.size() <= 2, "launch arity " + name);
        std::copy(outputs.begin(), outputs.end(), out);
        const auto start = Clock::now();
        bool ok = bmrt_launch_data(rt, name.c_str(), inputs.begin(), info->stages[0].input_shapes,
                                   info->input_num, out, actual, info->output_num, true);
        const double elapsed = ms(start);
        check(ok, "launch " + name);
        for (int i = 0; i < info->output_num; ++i)
            check(bmrt_shape_is_same(actual+i, info->stages[0].output_shapes+i), "output " + name);
        return elapsed;
    }
};

struct Token { int phone, tone; };
struct Frontend {
    std::vector<float> tables = std::vector<float>((94+6+Frames)*Width);
    std::array<std::string,94> vocab;
    explicit Frontend(const std::string& root = "") {
        std::ifstream f(root+"tables.f32", std::ios::binary);
        f.read(reinterpret_cast<char*>(tables.data()), tables.size()*sizeof(float));
        check(f.good() && f.peek() == EOF, "tables.f32 missing or wrong size");
        std::ifstream dict(root+"phone_id_map.txt");
        int id;
        for (int i=0; i<94; ++i)
            check((dict >> vocab[i] >> id) && id == i, "phone_id_map.txt");
    }
    std::vector<Token> parse(const std::string& sequence) const {
        std::istringstream words(sequence);
        std::vector<Token> result;
        std::string word;
        while (words >> word) {
            int tone = 0;
            if (word.back() >= '0' && word.back() <= '5') {
                tone = word.back()-'0';
                word.pop_back();
            }
            auto it = std::find(vocab.begin()+2, vocab.end(), word);
            check(it != vocab.end(), "unknown phone " + word);
            result.push_back({int(it-vocab.begin()),tone});
        }
        check(!result.empty() && result.size() <= Tokens, "need 1..48 tokens, split at a phrase boundary");
        return result;
    }
};

template<class T> void writeData(const std::string& path, const T* data, size_t n) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data), n*sizeof(T));
    out.close();
    check(out.good(), "write " + path);
}
struct Metrics {
    double enc=0, dec=0, voc=0, first=0, total=0, worstBlock=0;
    int blocks=0, clipped=0;
};

class Tts {
    Network encoder, decoder, vocoder;
    std::vector<float> input = std::vector<float>(Frames*Width);
    std::vector<float> valid = std::vector<float>(Frames);
    std::vector<float> hidden = std::vector<float>(Tokens*Width);
    std::array<float, Tokens> logDuration{};
    std::vector<float> mel = std::vector<float>(Frames*Bins);
    std::vector<float> block = std::vector<float>(Window*Hop);
    std::vector<float> wave = std::vector<float>(Frames*Hop);
    std::vector<int16_t> pcm = std::vector<int16_t>(Frames*Hop);
    std::vector<int32_t> duration;
    Device& device;
    const std::string root;
    void (*checkpoint)();
    void loadEncoder() {
        encoder.load(device,"enc",{{1,Tokens,Width},{1,1,1,Tokens}},{{1,Tokens,Width},{1,Tokens}},root);
    }
    void loadDecoder() {
        decoder.load(device,"dec",{{1,Frames,Width},{1,1,1,Frames}},{{Frames,Bins}},root);
    }
    void loadVocoder() {
        vocoder.load(device,"voc4",{{Window,Bins}},{{Window*Hop,1}},root);
    }
public:
    int length = 0;
    const int16_t *samples() const { return pcm.data(); }
    explicit Tts(Device& dev, const std::string& directory = "", void (*checkStop)() = nullptr)
        : device(dev), root(directory), checkpoint(checkStop) {
        if (!checkpoint) { loadEncoder(); loadDecoder(); loadVocoder(); }
    }

    Metrics synthesize(const Frontend& front, const std::vector<Token>& text,
                       void (*emit)(const int16_t*, size_t) = nullptr) {
        const auto start = Clock::now();
        Metrics t;
        std::fill_n(input.begin(), Tokens*Width, 0);
        std::fill_n(valid.begin(), Tokens, 0);
        for (size_t i=0; i<text.size(); ++i) {
            const Token token = text[i];
            valid[i] = 1;
            for (int j=0; j<Width; ++j)
                input[i*Width+j] = front.tables[token.phone*Width+j] + front.tables[(94+token.tone)*Width+j];
        }
        if (checkpoint) { checkpoint(); loadEncoder(); checkpoint(); }
        t.enc = encoder.run({input.data(), valid.data()}, {hidden.data(), logDuration.data()});
        if (checkpoint) encoder.unload();
        std::fill(input.begin(), input.end(), 0);
        std::fill(valid.begin(), valid.end(), 0);
        length = 0;
        duration.clear();
        for (size_t i=0; i<text.size(); ++i) {
            float n = std::nearbyint(std::exp(logDuration[i]));
            check(std::isfinite(logDuration[i]) && std::isfinite(n), "invalid duration");
            if (n > Frames-length)
                throw std::length_error("duration >384 frames, split at a phrase boundary");
            duration.push_back(int(n));
            for (int k=0; k<int(n); ++k, ++length) {
                valid[length] = 1;
                for (int j=0; j<Width; ++j)
                    input[length*Width+j] = hidden[i*Width+j] + front.tables[(100+length)*Width+j];
            }
        }
        check(length > 0, "empty output");
        if (checkpoint) { checkpoint(); loadDecoder(); checkpoint(); }
        t.dec = decoder.run({input.data(), valid.data()}, {mel.data()});
        if (checkpoint) decoder.unload();
        for (int k=length; k<Window; ++k)
            std::copy_n(mel.data()+(length-1)*Bins, Bins, mel.data()+k*Bins);

        // Shift the final window left to align with the true end. Discard overlap by absolute frame index.
        if (checkpoint) { checkpoint(); loadVocoder(); }
        int pos = 0;
        while (pos < length) {
            int begin = std::max(0, std::min(pos-Margin, length-Window));
            int end = begin+Window >= length ? length : begin+Window-Margin;
            if (checkpoint) checkpoint();
            double cost = vocoder.run({mel.data()+begin*Bins}, {block.data()});
            t.voc += cost;
            t.worstBlock = std::max(t.worstBlock, cost);
            for (int i=pos*Hop; i<end*Hop; ++i) {
                const float y = block[i-begin*Hop];
                if (!std::isfinite(y)) throw std::runtime_error("non-finite waveform");
                wave[i] = y;
                t.clipped += std::abs(y) > 1;
                pcm[i] = int16_t(std::clamp(y,-1.f,1.f)*32767.f);
            }
            if (!t.blocks++) t.first = ms(start);
            // Send only the newly committed region. The next window uses
            // overlap for context and must never play those samples twice.
            if (emit) emit(pcm.data()+pos*Hop, (end-pos)*Hop);
            pos = end;
        }
        if (checkpoint) vocoder.unload();
        t.total = ms(start);
        return t;
    }

    uint32_t fingerprint() const {
        uint32_t h = 2166136261u;
        for (int i=0; i<length*Hop; ++i) h = (h ^ uint16_t(pcm[i]))*16777619u;
        return h;
    }
    void save(const std::string& prefix) const {
        uint32_t bytes = length*Hop*sizeof(int16_t);
        const uint32_t header[] = {0x46464952,36+bytes,0x45564157,0x20746d66,16,0x00010001,
                                   Rate,Rate*2,0x00100002,0x61746164,bytes};
        std::ofstream out(prefix+".wav",std::ios::binary);
        out.write(reinterpret_cast<const char*>(header),sizeof(header));
        out.write(reinterpret_cast<const char*>(pcm.data()),bytes);
        out.close();
        check(out.good(), "write WAV");
        writeData(prefix+".dur.i32", duration.data(), duration.size());
        writeData(prefix+".mel.f32", mel.data(), length*Bins);
        writeData(prefix+".wave.f32", wave.data(), length*Hop);
    }
};

} // namespace
