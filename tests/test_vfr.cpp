// Videos with a variable frame rate: frame steps and seeks follow the real
// frame times (from the container's frame index), not the average rate.

#include <chrono>
#include <cmath>
#include <string>
#include <thread>

#include "box_impl.h"
#include "lmbtest.h"
#include "media_backends.h"
#include "lmb/lmb.h"
#include "media/ffmpeg_source.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;
const char* const kClips[] = {"/video/frames_vfr.mp4", "/video/frames_vfr.webm"};

// generate_video_fixtures.py: frames 0-9 last 40 ms, 10-19 100 ms, 20-29 20 ms (stored to the millisecond)
double frameStart(int n) { return n < 10 ? n * 0.04 : n < 20 ? 0.4 + (n - 10) * 0.1 : 1.4 + (n - 20) * 0.02; }

int frameNumber(const Layer& l) {
    const Image& img = l.image();
    if (img.isNull())
        return -1;
    int n = 0;
    for (int k = 0; k < 6; ++k)
        if (img.scanLine(img.height() / 2)[(k * 10 + 5) * 4 + 1] > 127)
            n |= 1 << k;
    return n;
}

void settle(LoupeMediaBox& box) {
    const auto start = std::chrono::steady_clock::now();
    while (box.needsTick() && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

detail::FfmpegSource* waitForIndex(Layer& l) {
    auto* src = dynamic_cast<detail::FfmpegSource*>(detail::LayerAccess::media(l));
    const auto start = std::chrono::steady_clock::now();
    while (src && !src->frameIndexReady() && std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return src;
}
} // namespace

TEST_CASE("vfr: seeking shows the frame whose real interval contains the time") {
    forEachMediaBackend([&](const char* backend) {
        for (const char* f : kClips) {
            const std::string what = std::string(backend) + " " + f;
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            REQUIRE(l.load(kData + f));
            auto* src = waitForIndex(l);
            REQUIRE(src != nullptr);
            CHECK(src->frameIndexReady());
            // a little after each frame's start, and late inside the long frames (the average
            // frame time is 54 ms: on that grid these land on the wrong frame)
            for (int k : {0, 3, 12, 25, 11, 29, 15, 9, 10, 20, 19, 1}) {
                for (double into : {0.004, k >= 10 && k < 20 ? 0.09 : 0.015}) {
                    box.controlPanel.currentTime = frameStart(k) + into;
                    settle(box);
                    if (frameNumber(l) != k)
                        lmbtest::fail(__FILE__, __LINE__,
                                      what + ": at " + std::to_string(frameStart(k) + into) + " s wanted frame " + std::to_string(k) +
                                          ", got " + std::to_string(frameNumber(l)));
                }
            }
        }
    });
}

TEST_CASE("vfr: frame steps go from real frame to real frame") {
    forEachMediaBackend([&](const char* backend) {
        for (const char* f : kClips) {
            const std::string what = std::string(backend) + " " + f;
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            REQUIRE(l.load(kData + f));
            REQUIRE(waitForIndex(l) != nullptr);
            box.controlPanel.currentTime = 0.0;
            settle(box);
            int wrong = 0;
            for (int k = 1; k < 30; ++k) {
                box.controlPanel.nextFrame();
                settle(box);
                const double t = box.controlPanel.currentTime;
                if (frameNumber(l) != k || std::abs(t - frameStart(k)) > 0.0025) {
                    ++wrong;
                    lmbtest::fail(__FILE__, __LINE__,
                                  what + ": step " + std::to_string(k) + " -> frame " + std::to_string(frameNumber(l)) + " at " + std::to_string(t));
                }
            }
            for (int k = 28; k >= 0 && wrong == 0; --k) {
                box.controlPanel.prevFrame();
                settle(box);
                if (frameNumber(l) != k || std::abs(box.controlPanel.currentTime - frameStart(k)) > 0.0025) {
                    ++wrong;
                    lmbtest::fail(__FILE__, __LINE__, what + ": back to " + std::to_string(k) + " -> frame " + std::to_string(frameNumber(l)));
                }
            }
        }
    });
}

TEST_CASE("vfr: playback shows each frame for its own duration") {
    forEachMediaBackend([&](const char* backend) {
        LoupeMediaBox box;
        double now = 10.0;
        detail::BoxAccess::impl(box).clock = [&] { return now; };
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + kClips[0]));
        REQUIRE(waitForIndex(l) != nullptr);
        box.controlPanel.play();
        int wrong = 0;
        for (double t = 0.005; t < 1.55; t += 0.01) {
            now += 0.01;
            box.tick();
            for (int i = 0; i < 200 && detail::BoxAccess::impl(box).mediaPending(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                const double keep = now;
                box.tick();
                now = keep;
            }
            if (!box.controlPanel.isPlaying())
                break;
            const double ct = box.controlPanel.currentTime;
            int want = 0;
            while (want < 29 && frameStart(want + 1) <= ct + 1e-6)
                ++want;
            if (frameNumber(l) != want && std::abs(ct - frameStart(want)) > 0.0025) // (at a boundary either frame)
                ++wrong;
        }
        if (wrong)
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": " + std::to_string(wrong) + " wrong frames while playing");
    });
}

#include <filesystem>
#include "codecs/codecs.h"
#include "io/file_io.h"

TEST_CASE("vfr: box.saveAnimation writes every video frame with its real duration") {
    forEachMediaBackend([&](const char* backend) {
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + kClips[0]));
        REQUIRE(waitForIndex(l) != nullptr);
        settle(box);
        const std::string out = (std::filesystem::temp_directory_path() / "lmb_vfr_anim.gif").string();
        GifSaveOptions o;
        o.dither = false;
        std::string error;
        REQUIRE(box.saveAnimation(out, o, {}, &error));
        std::vector<std::uint8_t> bytes;
        REQUIRE(detail::readFile(out, bytes, error));
        const auto frames = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
        std::filesystem::remove(out);
        if (frames.size() != 30) {
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": " + std::to_string(frames.size()) + " frames");
            return;
        }
        for (int n = 0; n < 30; ++n) {
            const Image& img = frames[static_cast<std::size_t>(n)].image;
            int got = 0;
            for (int k = 0; k < 6; ++k)
                if (img.scanLine(img.height() / 2)[(k * 10 + 5) * 4 + 1] > 127)
                    got |= 1 << k;
            const double next = n == 29 ? box.controlPanel.duration() : frameStart(n + 1); // (the last one: to the timeline's end)
            const int ms = static_cast<int>(std::lround((next - frameStart(n)) * 1000));
            if (got != n || std::abs(frames[static_cast<std::size_t>(n)].delayMs - ms) > 10)
                lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": frame " + std::to_string(n) + " shows " + std::to_string(got) +
                                                      ", " + std::to_string(frames[static_cast<std::size_t>(n)].delayMs) + " ms");
        }
    });
}
