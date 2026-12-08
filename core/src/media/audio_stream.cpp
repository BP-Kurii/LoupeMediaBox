// AudioStream: decodes one file's audio on its own thread to 48 kHz stereo float. At
// speeds other than 1 a WSOLA time stretch keeps the pitch.

#include "media/audio_stream.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "media/audio_output.h"
#include "thread_name.h"

namespace lmb::detail {

namespace {
constexpr double kAhead = 2.0;  // seconds decoded ahead of the read position
constexpr double kKeep = 0.25;  // seconds kept behind it (small backwards jitter)

// WSOLA: Hann frames of kFrame samples, output hop kFrame/2 (the windows sum
// to 1), the next frame is searched within +-kSearch samples of its nominal
// input position for the best match with the natural continuation.
constexpr int kFrame = 1024;    // ~21 ms
constexpr int kHop = kFrame / 2;
constexpr int kSearch = 256;    // ~5 ms
constexpr double kStretchMin = 0.02; // |speed - 1| below this: no stretching (drift correction)

const std::vector<float>& hann() {
    static const std::vector<float> w = [] {
        std::vector<float> v(kFrame);
        for (int i = 0; i < kFrame; ++i)
            v[static_cast<std::size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * i / kFrame)); // periodic
        return v;
    }();
    return w;
}
} // namespace

std::shared_ptr<AudioStream> AudioStream::open(const std::string& pathUtf8) {
    std::unique_ptr<AudioDecoder> decoder = openAudioDecoder(pathUtf8);
    if (!decoder)
        return nullptr;
    std::shared_ptr<AudioStream> s(new AudioStream(std::move(decoder)));
    s->worker_ = std::thread([p = s.get()] {
        setThreadName("lmb audio dec");
        p->run();
    });
    return s;
}

AudioStream::~AudioStream() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

void AudioStream::run() {
    std::vector<float> chunk;
    double trimBefore = -1; // after a seek: drop samples before the target
    bool positioned = false; // the next chunk's start time is known
    double nextStart = 0;
    for (;;) {
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [&] {
                const double end = bufferStart_ + static_cast<double>(buffer_.size() / kAudioChannels) / kAudioRate;
                return stop_ || seekRequested_ || (!eof_ && (!haveBuffer_ || end < readPos_ + kAhead));
            });
            if (stop_)
                return;
            if (seekRequested_) {
                seekRequested_ = false;
                seeking_ = true;
                buffer_.clear();
                haveBuffer_ = false;
                eof_ = false;
                const double target = seekTarget_;
                lock.unlock();
                decoder_->seekTo(target);
                trimBefore = target;
                positioned = false;
                continue;
            }
        }
        double pts = -1;
        const int n = decoder_->decodeSome(chunk, pts);
        std::lock_guard<std::mutex> lock(m_);
        if (stop_ || seekRequested_)
            continue;
        if (n <= 0) {
            eof_ = true;
            seeking_ = false;
            continue;
        }
        double start = positioned ? nextStart : (pts >= 0 ? pts : 0.0);
        positioned = true;
        nextStart = start + static_cast<double>(n) / kAudioRate;
        std::size_t skip = 0;
        if (trimBefore >= 0) { // the exact seek target
            if (nextStart <= trimBefore)
                continue;
            if (start < trimBefore) {
                skip = static_cast<std::size_t>((trimBefore - start) * kAudioRate);
                start += static_cast<double>(skip) / kAudioRate;
            }
            trimBefore = -1;
        }
        if (!haveBuffer_) {
            bufferStart_ = start;
            haveBuffer_ = true;
            seeking_ = false;
        }
        buffer_.insert(buffer_.end(), chunk.begin() + static_cast<std::ptrdiff_t>(skip * kAudioChannels), chunk.end());
        // drop what the mixer has passed
        const double keepFrom = readPos_ - kKeep;
        if (keepFrom > bufferStart_) {
            const auto drop = std::min(buffer_.size() / kAudioChannels, static_cast<std::size_t>((keepFrom - bufferStart_) * kAudioRate));
            buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(drop * kAudioChannels));
            bufferStart_ += static_cast<double>(drop) / kAudioRate;
        }
    }
}

void AudioStream::mixInto(float* out, int frames, double t, double speed, float gain) {
    const double step = speed / kAudioRate;
    {
        std::lock_guard<std::mutex> lock(m_);
        const double end = bufferStart_ + static_cast<double>(buffer_.size() / kAudioChannels) / kAudioRate;
        const bool inside = haveBuffer_ && t >= bufferStart_ - 0.01 && t <= end + 0.05;
        // outside the buffer (seek, or a jump of the timeline): decode from t (unless t is past the end)
        if (seeking_ && (t < seekTarget_ - 0.05 || t > seekTarget_ + 1.0)) {
            seekRequested_ = true; // the timeline jumped again while seeking (not just played on)
            seekTarget_ = std::max(0.0, t);
        } else if (!inside && !seekRequested_ && !seeking_ && t < duration_ && !(eof_ && t >= end)) {
            seekRequested_ = true;
            seekTarget_ = std::max(0.0, t);
        } else if (seekRequested_) {
            seekTarget_ = std::max(0.0, t);
        }
        readPos_ = t + frames * step;
        if (!haveBuffer_ || seekRequested_ || seeking_ || gain <= 0.0f) {
            stretch_.active = false;
        } else if (std::abs(speed - 1.0) >= kStretchMin) {
            stretchInto(out, frames, t, speed, gain);
        } else {
            stretch_.active = false;
            const std::size_t count = buffer_.size() / kAudioChannels;
            for (int i = 0; i < frames; ++i) {
                const double pos = (t + i * step - bufferStart_) * kAudioRate;
                if (pos < 0)
                    continue;
                const auto i0 = static_cast<std::size_t>(pos);
                if (i0 + 1 >= count)
                    break;
                const auto frac = static_cast<float>(pos - static_cast<double>(i0)); // linear interpolation (drift correction)
                for (int c = 0; c < kAudioChannels; ++c) {
                    const float s0 = buffer_[i0 * kAudioChannels + static_cast<std::size_t>(c)];
                    const float s1 = buffer_[(i0 + 1) * kAudioChannels + static_cast<std::size_t>(c)];
                    out[i * kAudioChannels + c] += (s0 + (s1 - s0) * frac) * gain;
                }
            }
        }
    }
    cv_.notify_all();
}

void AudioStream::stretchInto(float* out, int frames, double t, double speed, float gain) {
    Stretch& st = stretch_;
    if (!st.active || std::abs(t - st.nextT) > 0.05) { // start, or the timeline jumped
        st.active = true;
        st.hopT = t;
        st.prevStart = -1;
        st.tail.assign(static_cast<std::size_t>(kHop) * kAudioChannels, 0.0f);
        st.fifo.clear();
    }
    std::size_t have = st.fifo.size() / kAudioChannels;
    for (int guard = 0; have < static_cast<std::size_t>(frames) && guard < 64; ++guard) {
        stretchHop(st.hopT);
        st.hopT += kHop * speed / kAudioRate;
        have = st.fifo.size() / kAudioChannels;
    }
    const std::size_t n = std::min(have, static_cast<std::size_t>(frames)) * kAudioChannels;
    for (std::size_t i = 0; i < n; ++i)
        out[i] += st.fifo[i] * gain;
    st.fifo.erase(st.fifo.begin(), st.fifo.begin() + static_cast<std::ptrdiff_t>(n));
    st.nextT = t + frames * speed / kAudioRate;
}

void AudioStream::stretchHop(double t) {
    Stretch& st = stretch_;
    const auto base = static_cast<std::int64_t>(std::llround(bufferStart_ * kAudioRate)); // absolute index of buffer_[0]
    const auto count = static_cast<std::int64_t>(buffer_.size() / kAudioChannels);
    auto sample = [&](std::int64_t abs, int c) { // 0 outside the buffer
        const std::int64_t i = abs - base;
        return i >= 0 && i < count ? buffer_[static_cast<std::size_t>(i) * kAudioChannels + static_cast<std::size_t>(c)] : 0.0f;
    };
    const auto nominal = static_cast<std::int64_t>(std::llround(t * kAudioRate));
    std::int64_t start = nominal;
    if (st.prevStart >= 0) {
        // the candidate whose first half matches the previous frame's natural continuation best
        const std::int64_t natural = st.prevStart + kHop;
        double best = -1e300;
        for (int d = -kSearch; d <= kSearch; d += 2) {
            const std::int64_t s = nominal + d;
            double dot = 0, energy = 1e-9;
            for (int i = 0; i < kHop; i += 2) {
                const float a = sample(natural + i, 0) + sample(natural + i, 1);
                const float b = sample(s + i, 0) + sample(s + i, 1);
                dot += double{a} * b;
                energy += double{b} * b;
            }
            const double score = dot / std::sqrt(energy);
            if (score > best) {
                best = score;
                start = s;
            }
        }
    }
    st.prevStart = start;
    // overlap-add: the first half onto the stored tail is output, the second half becomes the tail
    const std::vector<float>& w = hann();
    const std::size_t at = st.fifo.size();
    st.fifo.resize(at + static_cast<std::size_t>(kHop) * kAudioChannels);
    for (int i = 0; i < kHop; ++i)
        for (int c = 0; c < kAudioChannels; ++c) {
            const auto k = static_cast<std::size_t>(i) * kAudioChannels + static_cast<std::size_t>(c);
            st.fifo[at + k] = st.tail[k] + sample(start + i, c) * w[static_cast<std::size_t>(i)];
            st.tail[k] = sample(start + kHop + i, c) * w[static_cast<std::size_t>(kHop + i)];
        }
}

} // namespace lmb::detail
