// Enhanced still frames while paused (controlPanel.stillEnhancement) with a
// real video: a still scene with fresh noise per frame.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>
#include <thread>

#include "box_impl.h"
#include "lmbtest.h"
#include "media_backends.h"
#include "lmb/lmb.h"

using namespace lmb;

namespace {
const std::string kNoisy = std::string(LMB_TEST_DATA_DIR) + "/video/noisy_static.mp4";

// generate_video_fixtures.py: the clean picture
double clean(int x, int y) { return 60 + 2 * x + y + (((x / 8 + y / 8) % 2) ? 40 : 0); }

double noise(const Image& img) {
    double s = 0;
    int n = 0;
    for (int y = 4; y < img.height() - 4; ++y)
        for (int x = 4; x < img.width() - 4; ++x) {
            const double e = img.pixelColor(x, y).g - clean(x, y);
            s += e * e;
            ++n;
        }
    return s / n;
}

// No FFmpeg (Wine): the video tests skip themselves.
bool haveFfmpeg() {
    if (detail::mediaBackend() != detail::MediaBackend::None)
        return true;
    std::printf("    (FFmpeg not found: skipped)\n");
    return false;
}

// Ticks like the adapter's timer (real time) until nothing is pending, at most 10 s.
void settle(LoupeMediaBox& box) {
    const auto start = std::chrono::steady_clock::now();
    while (box.needsTick() && std::chrono::steady_clock::now() - start < std::chrono::seconds(10)) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
} // namespace

TEST_CASE("still frame: a paused video frame is replaced by its enhanced still") {
    forEachMediaBackend([&](const char* backend) {
        LoupeMediaBox box;
        CHECK(box.controlPanel.stillEnhancement);
        CHECK_EQ(box.controlPanel.stillEnhancementRadius.get(), 0); // automatic
        int events = 0;
        box.onStillEnhanced.connect([&](Layer&) { ++events; });
        Layer& l = box.layers.add();
        REQUIRE(l.load(kNoisy));
        box.controlPanel.currentTime = 0.3;
        settle(box);
        if (!l.isStillEnhanced()) {
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": not enhanced");
            return;
        }
        CHECK_EQ(events, 1);
        CHECK(!box.needsTick()); // done: no more ticks
        const double after = noise(l.image());
        // the original frame for comparison
        box.controlPanel.stillEnhancement = false;
        CHECK(!l.isStillEnhanced());
        const double before = noise(l.image());
        std::printf("    %s: noise (MSE) %.1f -> %.1f\n", backend, before, after);
        CHECK(after < before * 0.6);
        // on again: the paused frame gets enhanced again
        box.controlPanel.stillEnhancement = true;
        settle(box);
        CHECK(l.isStillEnhanced());
        CHECK_EQ(events, 2);
    });
}

TEST_CASE("still frame: frame steps are enhanced too, playing shows the decoded frames") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    box.controlPanel.currentTime = 0.2;
    settle(box);
    CHECK(l.isStillEnhanced());
    box.controlPanel.nextFrame(); // a new frame: first the decoded one, then its still
    CHECK(!l.isStillEnhanced());
    settle(box);
    CHECK(l.isStillEnhanced());
    // quick steps: only the frame that stays gets a job
    int events = 0;
    box.onStillEnhanced.connect([&](Layer&) { ++events; });
    for (int i = 0; i < 3; ++i) {
        box.controlPanel.nextFrame();
        box.tick();
    }
    settle(box);
    CHECK_EQ(events, 1);
    // playing: no enhancement, the frames run as decoded
    box.controlPanel.play();
    for (int i = 0; i < 20 && l.isStillEnhanced(); ++i) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(!l.isStillEnhanced());
    CHECK(detail::BoxAccess::impl(box).still.jobs.empty());
    box.controlPanel.pause();
    settle(box);
    CHECK(l.isStillEnhanced());
    // switched off: the box doesn't keep ticking for it
    box.controlPanel.stillEnhancement = false;
    box.controlPanel.nextFrame();
    settle(box);
    CHECK(!l.isStillEnhanced());
    CHECK(!box.needsTick());
}

TEST_CASE("still frame: animated images and still images are left alone; the radius can change") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    Layer& gif = box.layers.add();
    REQUIRE(gif.load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    CHECK(!box.needsTick());
    Layer& v = box.layers.add();
    REQUIRE(v.load(kNoisy));
    settle(box);
    CHECK(v.isStillEnhanced());
    CHECK(!gif.isStillEnhanced());
    box.controlPanel.stillEnhancementRadius = 99; // clamped
    CHECK_EQ(box.controlPanel.stillEnhancementRadius.get(), 8);
    CHECK(!v.isStillEnhanced()); // computed again with the new radius
    settle(box);
    CHECK(v.isStillEnhanced());
    box.layers.remove(1); // a running or finished job of a removed layer is harmless
    settle(box);
}

TEST_CASE("still frame: deblurring runs on the enhanced still and again when its settings change") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    box.controlPanel.currentTime = 0.3;
    settle(box);
    REQUIRE(l.isStillEnhanced());
    const Image plain = l.image();
    int events = 0;
    box.onStillEnhanced.connect([&](Layer&) { ++events; });
    l.adjustments.deblur = 0.6;
    l.adjustments.deblurRadius = 1.0;
    CHECK(box.needsTick()); // the still is done again
    settle(box);
    REQUIRE(l.isStillEnhanced());
    CHECK_EQ(events, 1);
    double diff = 0;
    for (int y = 0; y < plain.height(); y += 2)
        for (int x = 0; x < plain.width(); x += 2)
            diff += std::abs(l.image().pixelColor(x, y).g - plain.pixelColor(x, y).g);
    CHECK(diff > 0); // deblurred: other pixels
    // the adjustments switched off: back to the plain still
    l.adjustments.enabled = false;
    settle(box);
    CHECK_EQ(events, 2);
    bool same = true;
    for (int y = 0; y < plain.height() && same; ++y)
        for (int x = 0; x < plain.width(); ++x)
            same = same && l.image().pixelColor(x, y) == plain.pixelColor(x, y);
    CHECK(same);
}

TEST_CASE("still frame: automatic radius takes more neighbors for noisy footage") {
    if (!haveFfmpeg())
        return;
    auto noiseWith = [&](int radius, int& used) {
        LoupeMediaBox box;
        box.controlPanel.stillEnhancementRadius = radius;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kNoisy));
        box.controlPanel.currentTime = 0.3;
        settle(box);
        used = detail::BoxAccess::impl(box).still.lastRadius;
        return l.isStillEnhanced() ? noise(l.image()) : 1e9;
    };
    int fixedUsed = 0, autoUsed = 0;
    const double fixed3 = noiseWith(3, fixedUsed);
    const double automatic = noiseWith(0, autoUsed);
    std::printf("    noisy clip: radius 3 -> MSE %.1f, automatic (radius %d) -> MSE %.1f\n", fixed3, autoUsed, automatic);
    CHECK_EQ(fixedUsed, 3);
    CHECK(autoUsed >= 5);
    // (less than 1/sqrt(n) would give: the encoder carries part of the noise from frame
    // to frame, so the neighbors' noise isn't independent)
    CHECK(automatic < fixed3 * 0.95);
}

TEST_CASE("still frame: stepping on while jobs run never leaves more than one still thread") {
    if (!haveFfmpeg())
        return;
    // pause, wait until the job started, step on, wait, step on, ...: the cancelled
    // jobs run out before a new one starts
    detail::setStillJobLagForTests(300); // each job is busy 300 ms before it notices a stop
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    box.controlPanel.currentTime = 0.1;
    settle(box);
    detail::BoxImpl& d = detail::BoxAccess::impl(box);
    int most = 0, started = 0;
    for (int step = 0; step < 6; ++step) {
        box.controlPanel.nextFrame();
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(180); // just past the settle delay
        while (std::chrono::steady_clock::now() < until) {
            box.tick();
            const int n = d.stillThreadsRunning();
            most = std::max(most, n);
            started += n > 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
    }
    settle(box);
    detail::setStillJobLagForTests(0);
    std::printf("    most still threads at once: %d\n", most);
    CHECK(started > 0);
    CHECK(most <= 1);
    CHECK(l.isStillEnhanced()); // the last frame still gets its still
}

TEST_CASE("still frame: onStillEnhancingChange reports busy while the still is made, then done") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    std::vector<bool> events;
    box.onStillEnhancingChange.connect([&](bool busy) { events.push_back(busy); });
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    box.controlPanel.currentTime = 0.3;
    settle(box);
    CHECK(l.isStillEnhanced());
    CHECK(!box.controlPanel.isStillEnhancing());
    REQUIRE(events.size() >= 2);
    CHECK(events.front());
    CHECK(!events.back());
    // switched off while nothing runs: nothing more to report
    const std::size_t n = events.size();
    box.controlPanel.stillEnhancement = false;
    CHECK(events.size() == n);
}

TEST_CASE("still hook: the host sees the frame before and both pictures after; it can change the result") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    box.setViewportSize({64, 48});
    box.zoom.factor = 2.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    std::uint64_t beforeId = 0, afterId = 0;
    std::uint32_t offered = 0;
    Size beforeSize, afterSize;
    Rect region;
    bool sawSource = false, sawResult = false;
    box.onBeforeStillEnhance.connect([&](StillEnhanceEvent& e, Cancelable&) {
        beforeId = e.id;
        offered = e.steps;
        beforeSize = e.source->size();
        region = e.visibleRegion;
        CHECK(e.result == nullptr);
        CHECK(e.layer == &l);
    });
    box.onStillEnhance.connect([&](StillEnhanceEvent& e) {
        afterId = e.id;
        sawSource = e.source && e.source->size() == Size(64, 48);
        sawResult = e.result && e.result->size() == Size(64, 48);
        // the host's model "after": a mark in the corner
        e.result->setPixelColor(0, 0, Color::fromRgb(255, 0, 0));
    });
    box.controlPanel.currentTime = 0.2;
    settle(box);
    CHECK(beforeId != 0 && beforeId == afterId);
    CHECK(beforeSize == Size(64, 48));
    CHECK((offered & enhanceStepBit(EnhanceStep::Merge)) != 0);
    CHECK(region == Rect(0, 0, 32, 24)); // (2x: the top left quarter is in view)
    CHECK(sawSource && sawResult);
    CHECK(l.isStillEnhanced());
    CHECK(l.image().pixelColor(0, 0).r == 255 && l.image().pixelColor(0, 0).g == 0);
}

TEST_CASE("still hook: cancelAll -> the host makes the still in a thread (provideStill); stale ids are dropped") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    std::uint64_t id = 0;
    Image frame;
    bool after = false;
    box.onBeforeStillEnhance.connect([&](StillEnhanceEvent& e, Cancelable&) {
        id = e.id;
        frame = *e.source; // (copied: the image is valid during the event only)
        e.cancelAll();
    });
    box.onStillEnhance.connect([&](StillEnhanceEvent&) { after = true; });
    box.controlPanel.currentTime = 0.2;
    for (int i = 0; i < 200 && id == 0; ++i) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(id != 0);
    CHECK(box.controlPanel.isStillEnhancing()); // (waiting for the host)
    CHECK(!box.controlPanel.provideStill(id + 100, frame)); // unknown id
    CHECK(!box.controlPanel.provideStill(id, Image())); // nothing
    std::thread model([&] { // the host's "model": inverts the frame
        Image out = frame;
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x) {
                const Color c = out.pixelColor(x, y);
                out.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(255 - c.r), static_cast<std::uint8_t>(255 - c.g),
                                                       static_cast<std::uint8_t>(255 - c.b)));
            }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(box.controlPanel.provideStill(id, std::move(out)));
    });
    model.join();
    settle(box);
    CHECK(!after); // (no built-in still)
    CHECK(l.isStillEnhanced());
    CHECK(l.image().pixelColor(10, 10).g == 255 - frame.pixelColor(10, 10).g);
    CHECK(!box.controlPanel.isStillEnhancing());
    // another frame: the old id is dropped
    const std::uint64_t old = id;
    box.controlPanel.currentTime = 0.4;
    for (int i = 0; i < 200 && id == old; ++i) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(box.controlPanel.provideStill(old, frame)); // (accepted, then dropped at the next tick)
    for (int i = 0; i < 20; ++i)
        box.tick();
    CHECK(!l.isStillEnhanced() || l.image().pixelColor(10, 10).g != frame.pixelColor(10, 10).g);
}

TEST_CASE("still hook: provideStillInput runs the built-in enhancement on the host's picture") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    std::uint64_t id = 0;
    Image frame;
    bool after = false;
    box.onBeforeStillEnhance.connect([&](StillEnhanceEvent& e, Cancelable& c) {
        id = e.id;
        frame = *e.source;
        c.cancel(); // (the same as cancelAll)
    });
    box.onStillEnhance.connect([&](StillEnhanceEvent& e) {
        after = true;
        CHECK(e.id == id);
    });
    box.controlPanel.currentTime = 0.2;
    for (int i = 0; i < 200 && id == 0; ++i) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(id != 0);
    CHECK(box.controlPanel.provideStillInput(id, frame)); // ("denoised" by the host: here the frame itself)
    settle(box);
    CHECK(after);
    CHECK(l.isStillEnhanced());
    CHECK(noise(l.image()) < noise(frame)); // the built-in merge still did its part
}

TEST_CASE("still hook: single steps can be left out (merge, and the layer's filters for this frame only)") {
    if (!haveFfmpeg())
        return;
    LoupeMediaBox box;
    box.setViewportSize({64, 48});
    Layer& l = box.layers.add();
    REQUIRE(l.load(kNoisy));
    l.adjustments.brightness = 0.2;
    l.adjustments.deband = 0.5;
    std::uint32_t offered = 0, ran = ~0u;
    bool skipTone = true;
    box.onBeforeStillEnhance.connect([&](StillEnhanceEvent& e, Cancelable&) {
        offered = e.steps;
        if (skipTone)
            e.cancel(EnhanceStep::Tone);
    });
    box.onStillEnhance.connect([&](StillEnhanceEvent& e) { ran = e.steps; });
    box.controlPanel.currentTime = 0.2;
    settle(box);
    CHECK((offered & enhanceStepBit(EnhanceStep::Tone)) != 0 && (offered & enhanceStepBit(EnhanceStep::Deband)) != 0);
    CHECK((ran & enhanceStepBit(EnhanceStep::Tone)) == 0 && (ran & enhanceStepBit(EnhanceStep::Merge)) != 0);
    // the brightness is left out for this frame: the view shows the still without it
    const Image without = box.renderToImage();
    CHECK(l.adjustments.brightness.get() == 0.2); // (the setting itself stays)
    // the next frame has it again
    skipTone = false;
    box.controlPanel.currentTime = 0.4;
    settle(box);
    const Image with = box.renderToImage();
    CHECK(with.pixelColor(30, 20).g > without.pixelColor(30, 20).g + 20);
    // merge left out: no built-in still at all, the frame stays as decoded
    box.onBeforeStillEnhance.disconnectAll();
    box.onBeforeStillEnhance.connect([&](StillEnhanceEvent& e, Cancelable&) { e.cancel(EnhanceStep::Merge); });
    box.controlPanel.currentTime = 0.1;
    settle(box);
    CHECK(!l.isStillEnhanced());
}
