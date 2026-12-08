#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#include "box_impl.h"
#include "lmbtest.h"
#include "media_backends.h"
#include "lmb/lmb.h"
#include "media/audio_engine.h"
#include "media/ffmpeg_api.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

// Records what the mixer sends to the (null) device.
struct Recorder {
    std::mutex m;
    std::vector<float> left;
    Recorder() {
        detail::AudioEngine::setCaptureForTests([this](const float* s, int frames) {
            std::lock_guard<std::mutex> lock(m);
            for (int i = 0; i < frames; ++i)
                left.push_back(s[i * 2]);
        });
    }
    ~Recorder() { detail::AudioEngine::setCaptureForTests(nullptr); }
    void clear() {
        std::lock_guard<std::mutex> lock(m);
        left.clear();
    }
    // the last `seconds` of the recording
    std::vector<float> tail(double seconds) {
        std::lock_guard<std::mutex> lock(m);
        const auto n = std::min(left.size(), static_cast<std::size_t>(seconds * 48000));
        return {left.end() - static_cast<std::ptrdiff_t>(n), left.end()};
    }
};

double rms(const std::vector<float>& s) {
    double e = 0;
    for (float v : s)
        e += double{v} * v;
    return s.empty() ? 0 : std::sqrt(e / static_cast<double>(s.size()));
}
double frequency(const std::vector<float>& s) { // zero crossings
    int crossings = 0;
    for (std::size_t i = 1; i < s.size(); ++i)
        crossings += (s[i - 1] < 0) != (s[i] < 0);
    return s.empty() ? 0 : crossings / 2.0 / (static_cast<double>(s.size()) / 48000);
}
// Plays for `seconds` with the real clock, ticking like an adapter.
void run(LoupeMediaBox& box, double seconds) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
} // namespace

TEST_CASE("audio: plays the right part of the file, follows seeks") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        Recorder rec;
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/tones.ogg")); // 0.75 s 440 Hz, then 0.75 s 1760 Hz
        CHECK(std::abs(box.controlPanel.duration() - 1.5) < 0.05);
        box.controlPanel.play();
        run(box, 0.5);
        std::vector<float> s = rec.tail(0.2);
        CHECK(rms(s) > 0.05); // ffmpeg's sine: amplitude 1/8, RMS 0.088
        if (std::abs(frequency(s) - 440) > 20)
            lmbtest::fail(__FILE__, __LINE__, "first tone at " + std::to_string(frequency(s)) + " Hz");
        box.controlPanel.currentTime = 1.0; // into the second tone
        run(box, 0.3);
        s = rec.tail(0.15);
        if (std::abs(frequency(s) - 1760) > 60)
            lmbtest::fail(__FILE__, __LINE__, "after the seek: " + std::to_string(frequency(s)) + " Hz");
        run(box, 0.6); // past the end
        CHECK(!box.controlPanel.isPlaying());
    });
}

TEST_CASE("audio: volume, mute and layer volume scale the mix; no gaps in real time") {
    forEachMediaBackend([&](const char* backend) {
        Recorder rec;
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/tone.ogg")); // 440 Hz, 1.5 s
        box.controlPanel.play();
        run(box, 0.4);
        const double full = rms(rec.tail(0.15));
        CHECK(full > 0.05); // ffmpeg's sine: amplitude 1/8, RMS 0.088
        // the mix is continuous: no silent hole inside the last 0.3 s
        {
            const std::vector<float> s = rec.tail(0.3);
            int longestSilence = 0, run0 = 0;
            for (float v : s) {
                run0 = std::abs(v) < 1e-4f ? run0 + 1 : 0;
                longestSilence = std::max(longestSilence, run0);
            }
            if (longestSilence >= 48) // < 1 ms (zero crossings only)
                lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": a silent gap of " + std::to_string(longestSilence) + " samples");
        }
        box.controlPanel.volume = 50.0; // squared curve: a quarter of the amplitude
        run(box, 0.2);
        const double half = rms(rec.tail(0.1));
        CHECK(std::abs(half / full - 0.25) < 0.05);
        box.controlPanel.volume = 100.0;
        l.volume = 50.0; // the layer's own volume is linear
        run(box, 0.2);
        CHECK(std::abs(rms(rec.tail(0.1)) / full - 0.5) < 0.07);
        box.controlPanel.muted = true;
        run(box, 0.2);
        CHECK(rms(rec.tail(0.1)) < 1e-4);
    });
}

TEST_CASE("audio: delay shifts a layer's sound; video files with sound") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        Recorder rec;
        LoupeMediaBox box;
        Layer& tone = box.layers.add();
        REQUIRE(tone.load(kData + "/video/tone.ogg"));
        tone.delay = 0.6;
        box.controlPanel.play();
        run(box, 0.35);
        CHECK(rms(rec.tail(0.2)) < 1e-4); // before its delay: silent
        run(box, 0.6);
        CHECK(rms(rec.tail(0.2)) > 0.05); // ffmpeg's sine: amplitude 1/8, RMS 0.088
        box.controlPanel.pause();

        Recorder rec2;
        LoupeMediaBox box2;
        Layer& av = box2.layers.add();
        REQUIRE(av.load(kData + "/video/av_h264_aac.mp4"));
        CHECK(av.size() == Size(64, 48));
        box2.controlPanel.play();
        run(box2, 0.5);
        const std::vector<float> s = rec2.tail(0.2);
        CHECK(rms(s) > 0.05); // ffmpeg's sine: amplitude 1/8, RMS 0.088
        if (std::abs(frequency(s) - 660) > 30)
            lmbtest::fail(__FILE__, __LINE__, "video sound at " + std::to_string(frequency(s)) + " Hz");
    });
}

TEST_CASE("audio: other speeds keep the pitch (WSOLA) and the position") {
    forEachMediaBackend([&](const char* backend) {
        Recorder rec;
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/tones.ogg")); // 0.75 s 440 Hz, then 0.75 s 1760 Hz
        // twice as fast: still 440 Hz (resampling would give 880), and after 0.5 s the second tone
        box.controlPanel.speed = 2.0;
        box.controlPanel.play();
        run(box, 0.25);
        std::vector<float> s = rec.tail(0.12);
        if (std::abs(frequency(s) - 440) > 20)
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": 2x: " + std::to_string(frequency(s)) + " Hz");
        CHECK(rms(s) > 0.06 && rms(s) < 0.11); // the level stays (0.088)
        run(box, 0.3);                           // media time ~1.1 s
        s = rec.tail(0.1);
        if (std::abs(frequency(s) - 1760) > 60)
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": 2x, second tone: " + std::to_string(frequency(s)) + " Hz");
        // half speed: 1760 Hz, not 880
        box.controlPanel.pause();
        box.controlPanel.speed = 0.5;
        box.controlPanel.currentTime = 0.85;
        rec.clear();
        box.controlPanel.play();
        run(box, 0.4);
        s = rec.tail(0.2);
        if (std::abs(frequency(s) - 1760) > 60)
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": 0.5x: " + std::to_string(frequency(s)) + " Hz");
        CHECK(rms(s) > 0.06 && rms(s) < 0.11);
        // no dropouts: every 10 ms window has sound
        int silent = 0;
        for (std::size_t i = 0; i + 480 <= s.size(); i += 480)
            silent += rms({s.begin() + static_cast<std::ptrdiff_t>(i), s.begin() + static_cast<std::ptrdiff_t>(i + 480)}) < 0.03 ? 1 : 0;
        CHECK_EQ(silent, 0);
    });
}
