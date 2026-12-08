// AudioEngine: one mixer thread per box. It mixes the media layers' audio streams (delay,
// volume) at the timeline's position and sends the result to the audio output.

#include "media/audio_engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include "thread_name.h"

namespace lmb::detail {

namespace {
constexpr int kBlock = 480; // 10 ms
std::mutex captureMutex;
std::function<void(const float*, int)> capture;

double steadyNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
} // namespace

void AudioEngine::setCaptureForTests(std::function<void(const float*, int)> c) {
    std::lock_guard<std::mutex> lock(captureMutex);
    capture = std::move(c);
}

AudioEngine::AudioEngine() : out_(openAudioOutput()) { thread_ = std::thread([this] {
        setThreadName("lmb mixer");
        run();
    }); }

AudioEngine::~AudioEngine() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

const char* AudioEngine::outputName() const {
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(m_));
    return out_->name();
}

void AudioEngine::setTracks(std::vector<Track> tracks) {
    {
        std::lock_guard<std::mutex> lock(m_);
        tracks_ = std::move(tracks);
    }
    cv_.notify_all();
}

void AudioEngine::setState(bool playing, double time, double speed, double volume, bool muted) {
    {
        std::lock_guard<std::mutex> lock(m_);
        playing_ = playing;
        time_ = time;
        speed_ = speed;
        // a squared curve: equal steps of the slider sound roughly equally loud
        const double v = std::clamp(volume / 100.0, 0.0, 1.0);
        gain_ = muted ? 0.0 : v * v;
        stamp_ = steadyNow();
    }
    cv_.notify_all();
}

void AudioEngine::run() {
    std::vector<float> block(static_cast<std::size_t>(kBlock) * kAudioChannels);
    double mixPos = 0; // timeline time of the next sample written
    bool synced = false;
    for (;;) {
        std::vector<Track> tracks;
        double time, speed, gain, stamp;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [&] { return stop_ || (playing_ && !tracks_.empty()); });
            if (stop_)
                return;
            tracks = tracks_;
            time = time_;
            speed = speed_;
            gain = gain_;
            stamp = stamp_;
        }
        // what should be heard when this block leaves the device (out_ is only replaced by this thread)
        const double latency = out_->latency();
        const double expected = time + (steadyNow() - stamp) * speed + latency * speed;
        const double drift = expected - mixPos;
        double rate = speed;
        if (!synced || std::abs(drift) > 0.05) {
            mixPos = expected;
            synced = true;
        } else {
            rate = speed * (1.0 + std::clamp(drift * 0.5, -0.005, 0.005)); // inaudible correction
        }
        std::fill(block.begin(), block.end(), 0.0f);
        const double blockSpan = kBlock * rate / kAudioRate;
        for (const Track& tr : tracks) {
            const double t = mixPos - tr.delay;
            const auto g = static_cast<float>(gain * tr.volume);
            if (t + blockSpan <= 0 || t >= tr.stream->duration() || g <= 0.0f)
                continue;
            int offset = 0; // the track starts inside this block
            if (t < 0)
                offset = std::min(kBlock, static_cast<int>(std::ceil(-t / rate * kAudioRate)));
            tr.stream->mixInto(block.data() + static_cast<std::size_t>(offset) * kAudioChannels, kBlock - offset,
                               t + offset * rate / kAudioRate, rate, g);
        }
        for (float& s : block)
            s = std::clamp(s, -1.0f, 1.0f);
        mixPos += blockSpan;
        {
            std::lock_guard<std::mutex> lock(captureMutex);
            if (capture)
                capture(block.data(), kBlock);
        }
        const bool ok = out_->write(block.data(), kBlock);
        std::lock_guard<std::mutex> lock(m_);
        if (!ok)
            out_ = openAudioOutput(); // device lost: reopen (falls back to the null device)
        if (!playing_)
            synced = false; // resume: resync
    }
}

} // namespace lmb::detail
