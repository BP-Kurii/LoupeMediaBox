#pragma once

// The audio of a media file, decoded on its own thread (own decoder, so
// audio and video seek independently; FFmpeg libraries or the ffmpeg
// program, see media_decoder.h) into 48 kHz stereo float.
// The mixer reads at any media time; a read outside the buffered range makes
// the worker seek there (silence until the samples are ready).

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "media/media_decoder.h"

namespace lmb::detail {

class AudioStream {
public:
    // nullptr when the file has no audio (or it can't be decoded).
    static std::shared_ptr<AudioStream> open(const std::string& pathUtf8);
    ~AudioStream();

    double duration() const { return duration_; }
    // Adds `frames` stereo frames to `out`, starting at media time t and
    // advancing `speed` seconds of media per second of output, scaled by
    // `gain`. Called from the mixer thread. At speed 1 (within 2 %, the
    // mixer's drift correction) the samples are read directly; otherwise
    // WSOLA time stretching keeps the pitch.
    void mixInto(float* out, int frames, double t, double speed, float gain);

private:
    explicit AudioStream(std::unique_ptr<AudioDecoder> decoder) : decoder_(std::move(decoder)), duration_(decoder_->duration()) {}
    void run();
    // WSOLA (mixer thread, m_ held): one hop of output for media time t into stretch_.fifo
    void stretchHop(double t);
    void stretchInto(float* out, int frames, double t, double speed, float gain);

    // time stretching state, used by the mixer thread only (under m_)
    struct Stretch {
        bool active = false;
        double nextT = 0;            // media time the next mixInto is expected at (continuity)
        double hopT = 0;             // media time of the next hop to generate
        std::int64_t prevStart = -1; // absolute sample index of the previous frame's start, -1: none
        std::vector<float> tail;     // second half of the previous windowed frame (stereo)
        std::vector<float> fifo;     // generated output not mixed yet (stereo)
    } stretch_;

    std::unique_ptr<AudioDecoder> decoder_; // used by the worker only
    double duration_ = 0;

    mutable std::mutex m_;
    std::condition_variable cv_;
    std::vector<float> buffer_;  // interleaved stereo from bufferStart_
    double bufferStart_ = 0;     // media time of buffer_[0]
    bool haveBuffer_ = false;
    bool eof_ = false;
    bool seekRequested_ = false;
    // the worker took a seek and has no samples yet; a new stream counts as seeking to 0, so a
    // mix asked for before its first samples waits instead of restarting the decoder (with
    // the ffmpeg program a restart costs a process start: tens of ms on Windows)
    bool seeking_ = true;
    double seekTarget_ = 0;
    double readPos_ = 0;         // where the mixer reads now (the worker stays ahead of it)
    bool stop_ = false;
    std::thread worker_;
};

} // namespace lmb::detail
