#pragma once

// Audio output over the system APIs: PulseAudio's simple API
// (also served by PipeWire) or ALSA on Linux, both loaded with dlopen;
// WASAPI on Windows; a silent "null" device otherwise. Always 48 kHz,
// stereo, 32-bit float interleaved.
//
// LMB_AUDIO=none|pulse|alsa|wasapi forces a backend (tests use "none").

#include <memory>
#include <string>

namespace lmb::detail {

constexpr int kAudioRate = 48000;
constexpr int kAudioChannels = 2;

class AudioOutput {
public:
    virtual ~AudioOutput() = default;
    // Plays `frames` stereo frames; blocks while the device buffer is full.
    virtual bool write(const float* samples, int frames) = 0;
    // Seconds between writing a sample and hearing it.
    virtual double latency() = 0;
    virtual const char* name() const = 0;
};

// The best available device (never nullptr: falls back to the null device).
std::unique_ptr<AudioOutput> openAudioOutput();

} // namespace lmb::detail
