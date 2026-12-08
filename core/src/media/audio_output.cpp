// Audio output through the system: WASAPI on Windows, PulseAudio (simple API) or ALSA on
// Linux (both loaded at run time), or a null device.

#include "media/audio_output.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

#include "io/dynlib.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#endif

namespace lmb::detail {

namespace {

// ---- null: consumes samples in real time, silently ----
class NullOutput : public AudioOutput {
public:
    bool write(const float*, int frames) override {
        using namespace std::chrono;
        if (next_.time_since_epoch().count() == 0)
            next_ = steady_clock::now();
        next_ += duration_cast<steady_clock::duration>(duration<double>(static_cast<double>(frames) / kAudioRate));
        std::this_thread::sleep_until(next_);
        return true;
    }
    double latency() override { return 0.0; }
    const char* name() const override { return "none"; }

private:
    std::chrono::steady_clock::time_point next_{};
};

#ifndef _WIN32
// ---- PulseAudio simple API (values from pulse/sample.h and pulse/def.h) ----
class PulseOutput : public AudioOutput {
public:
    static std::unique_ptr<AudioOutput> open() {
        std::unique_ptr<PulseOutput> p(new PulseOutput());
        if (!p->lib_.open({"libpulse-simple.so.0"}))
            return nullptr;
        p->new_ = reinterpret_cast<New>(p->lib_.symbol("pa_simple_new"));
        p->write_ = reinterpret_cast<Write>(p->lib_.symbol("pa_simple_write"));
        p->latency_ = reinterpret_cast<Latency>(p->lib_.symbol("pa_simple_get_latency"));
        p->free_ = reinterpret_cast<Free>(p->lib_.symbol("pa_simple_free"));
        if (!p->new_ || !p->write_ || !p->latency_ || !p->free_)
            return nullptr;
        struct SampleSpec {
            int format;
            std::uint32_t rate;
            std::uint8_t channels;
        } spec{5 /* PA_SAMPLE_FLOAT32LE */, kAudioRate, kAudioChannels};
        // a ~60 ms target buffer: low latency, few underruns
        const auto none = static_cast<std::uint32_t>(-1);
        const std::uint32_t attr[5] = {none, static_cast<std::uint32_t>(kAudioRate * kAudioChannels * 4 * 60 / 1000), none, none, none};
        int error = 0;
        p->stream_ = p->new_(nullptr, "LoupeMediaBox", 1 /* PA_STREAM_PLAYBACK */, nullptr, "playback", &spec, nullptr, attr, &error);
        if (!p->stream_)
            return nullptr;
        return p;
    }
    ~PulseOutput() override {
        if (stream_)
            free_(stream_);
    }
    bool write(const float* samples, int frames) override {
        int error = 0;
        return write_(stream_, samples, static_cast<std::size_t>(frames) * kAudioChannels * sizeof(float), &error) == 0;
    }
    double latency() override {
        int error = 0;
        return static_cast<double>(latency_(stream_, &error)) / 1e6;
    }
    const char* name() const override { return "pulse"; }

private:
    using New = void* (*)(const char*, const char*, int, const char*, const char*, const void*, const void*, const void*, int*);
    using Write = int (*)(void*, const void*, std::size_t, int*);
    using Latency = std::uint64_t (*)(void*, int*);
    using Free = void (*)(void*);
    PulseOutput() = default;
    DynamicLibrary lib_;
    New new_ = nullptr;
    Write write_ = nullptr;
    Latency latency_ = nullptr;
    Free free_ = nullptr;
    void* stream_ = nullptr;
};

// ---- ALSA (values from alsa/pcm.h) ----
class AlsaOutput : public AudioOutput {
public:
    static std::unique_ptr<AudioOutput> open() {
        std::unique_ptr<AlsaOutput> a(new AlsaOutput());
        if (!a->lib_.open({"libasound.so.2"}))
            return nullptr;
        auto open = reinterpret_cast<int (*)(void**, const char*, int, int)>(a->lib_.symbol("snd_pcm_open"));
        auto setParams = reinterpret_cast<int (*)(void*, int, int, unsigned, unsigned, int, unsigned)>(a->lib_.symbol("snd_pcm_set_params"));
        a->writei_ = reinterpret_cast<long (*)(void*, const void*, unsigned long)>(a->lib_.symbol("snd_pcm_writei"));
        a->recover_ = reinterpret_cast<int (*)(void*, int, int)>(a->lib_.symbol("snd_pcm_recover"));
        a->delay_ = reinterpret_cast<int (*)(void*, long*)>(a->lib_.symbol("snd_pcm_delay"));
        a->close_ = reinterpret_cast<int (*)(void*)>(a->lib_.symbol("snd_pcm_close"));
        if (!open || !setParams || !a->writei_ || !a->recover_ || !a->delay_ || !a->close_)
            return nullptr;
        if (open(&a->pcm_, "default", 0 /* SND_PCM_STREAM_PLAYBACK */, 0) < 0) {
            a->pcm_ = nullptr;
            return nullptr;
        }
        if (setParams(a->pcm_, 14 /* SND_PCM_FORMAT_FLOAT_LE */, 3 /* SND_PCM_ACCESS_RW_INTERLEAVED */, kAudioChannels, kAudioRate, 1,
                      60000 /* us */) < 0)
            return nullptr;
        return a;
    }
    ~AlsaOutput() override {
        if (pcm_)
            close_(pcm_);
    }
    bool write(const float* samples, int frames) override {
        while (frames > 0) {
            long n = writei_(pcm_, samples, static_cast<unsigned long>(frames));
            if (n < 0) {
                if (recover_(pcm_, static_cast<int>(n), 1) < 0)
                    return false;
                continue;
            }
            samples += n * kAudioChannels;
            frames -= static_cast<int>(n);
        }
        return true;
    }
    double latency() override {
        long frames = 0;
        return delay_(pcm_, &frames) == 0 && frames > 0 ? static_cast<double>(frames) / kAudioRate : 0.0;
    }
    const char* name() const override { return "alsa"; }

private:
    AlsaOutput() = default;
    DynamicLibrary lib_;
    void* pcm_ = nullptr;
    long (*writei_)(void*, const void*, unsigned long) = nullptr;
    int (*recover_)(void*, int, int) = nullptr;
    int (*delay_)(void*, long*) = nullptr;
    int (*close_)(void*) = nullptr;
};
#else
// ---- WASAPI shared mode; Windows converts our 48 kHz float to the mix format ----
class WasapiOutput : public AudioOutput {
public:
    static std::unique_ptr<AudioOutput> open() {
        std::unique_ptr<WasapiOutput> w(new WasapiOutput());
        w->comInit_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        IMMDeviceEnumerator* enumerator = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                    reinterpret_cast<void**>(&enumerator))))
            return nullptr;
        IMMDevice* device = nullptr;
        const HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        enumerator->Release();
        if (FAILED(hr))
            return nullptr;
        const HRESULT act = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&w->client_));
        device->Release();
        if (FAILED(act))
            return nullptr;
        WAVEFORMATEXTENSIBLE f{};
        f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        f.Format.nChannels = kAudioChannels;
        f.Format.nSamplesPerSec = kAudioRate;
        f.Format.wBitsPerSample = 32;
        f.Format.nBlockAlign = static_cast<WORD>(kAudioChannels * 4);
        f.Format.nAvgBytesPerSec = kAudioRate * f.Format.nBlockAlign;
        f.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        f.Samples.wValidBitsPerSample = 32;
        f.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT (not exported by every toolchain's import libraries)
        f.SubFormat = GUID{0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        const DWORD flags = 0x80000000 /* AUTOCONVERTPCM */ | 0x08000000 /* SRC_DEFAULT_QUALITY */;
        if (FAILED(w->client_->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 600000 /* 60 ms */, 0,
                                          reinterpret_cast<WAVEFORMATEX*>(&f), nullptr)) ||
            FAILED(w->client_->GetBufferSize(&w->bufferFrames_)) ||
            FAILED(w->client_->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&w->render_))) ||
            FAILED(w->client_->Start()))
            return nullptr;
        return w;
    }
    ~WasapiOutput() override {
        if (client_)
            client_->Stop();
        if (render_)
            render_->Release();
        if (client_)
            client_->Release();
        if (comInit_)
            CoUninitialize();
    }
    bool write(const float* samples, int frames) override {
        while (frames > 0) {
            UINT32 padding = 0;
            if (FAILED(client_->GetCurrentPadding(&padding)))
                return false;
            const UINT32 room = bufferFrames_ - padding;
            if (room == 0) {
                Sleep(2);
                continue;
            }
            const UINT32 n = std::min<UINT32>(room, static_cast<UINT32>(frames));
            BYTE* dst = nullptr;
            if (FAILED(render_->GetBuffer(n, &dst)))
                return false;
            std::memcpy(dst, samples, static_cast<std::size_t>(n) * kAudioChannels * sizeof(float));
            render_->ReleaseBuffer(n, 0);
            samples += n * kAudioChannels;
            frames -= static_cast<int>(n);
        }
        return true;
    }
    double latency() override {
        UINT32 padding = 0;
        REFERENCE_TIME stream = 0;
        client_->GetCurrentPadding(&padding);
        client_->GetStreamLatency(&stream);
        return static_cast<double>(padding) / kAudioRate + static_cast<double>(stream) / 1e7;
    }
    const char* name() const override { return "wasapi"; }

private:
    WasapiOutput() = default;
    bool comInit_ = false;
    IAudioClient* client_ = nullptr;
    IAudioRenderClient* render_ = nullptr;
    UINT32 bufferFrames_ = 0;
};
#endif

} // namespace

std::unique_ptr<AudioOutput> openAudioOutput() {
    const char* env = std::getenv("LMB_AUDIO");
    const std::string want = env ? env : "";
    std::unique_ptr<AudioOutput> out;
    if (want == "none")
        return std::make_unique<NullOutput>();
#ifdef _WIN32
    out = WasapiOutput::open();
#else
    if (want.empty() || want == "pulse")
        out = PulseOutput::open();
    if (!out && (want.empty() || want == "alsa"))
        out = AlsaOutput::open();
#endif
    return out ? std::move(out) : std::make_unique<NullOutput>();
}

} // namespace lmb::detail
