#pragma once

// Mixes the audio of all media layers of a box into one output stream
//. The timeline (system clock, driven by the adapter's ticks) is
// the master: the mixer extrapolates the last reported position, plays what
// should be heard after the device latency, nudges its speed by up to 0.5 %
// for small drift and jumps when it is more than 50 ms off.

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "media/audio_output.h"
#include "media/audio_stream.h"

namespace lmb::detail {

class AudioEngine {
public:
    struct Track {
        std::shared_ptr<AudioStream> stream;
        double delay = 0;
        float volume = 1.0f; // 0..1
    };

    AudioEngine();
    ~AudioEngine();
    void setTracks(std::vector<Track> tracks);
    // The timeline state now (time in seconds; volume 0..100).
    void setState(bool playing, double time, double speed, double volume, bool muted);
    const char* outputName() const;

    // Tests: receives every mixed block (interleaved stereo float).
    static void setCaptureForTests(std::function<void(const float*, int)> capture);

private:
    void run();

    std::unique_ptr<AudioOutput> out_;
    std::mutex m_;
    std::condition_variable cv_;
    std::vector<Track> tracks_;
    bool playing_ = false;
    double time_ = 0, speed_ = 1, gain_ = 1;
    double stamp_ = 0; // steady seconds when time_ was reported
    bool stop_ = false;
    std::thread thread_;
};

} // namespace lmb::detail
