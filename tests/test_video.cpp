#include <chrono>
#include <filesystem>
#include <set>
#include <cmath>
#include <cstdio>
#include <thread>

#include "adjust.h"
#include "box_impl.h"
#include "hover_preview.h"
#include "io/file_io.h"
#include "panel/panel_view.h"
#include "lmbtest.h"
#include "media_backends.h"
#include "lmb/lmb.h"
#include "image_access.h"
#include "media/ffmpeg_api.h"
#include "media/ffmpeg_source.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;
const char* const kVideos[] = {"/video/frames_h264.mp4", "/video/frames_vp9.webm", "/video/frames_mpeg4.avi"};


// The frame number coded in the picture: stripe k (10 px wide) white = bit k.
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

// Ticks until no media layer is still decoding (paused box).
void settle(LoupeMediaBox& box) {
    const auto start = std::chrono::steady_clock::now();
    while (box.needsTick() && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
} // namespace

TEST_CASE("video: FFmpeg files load as media layers (h264, vp9, mpeg4)") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        for (const char* f : kVideos) {
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            if (!l.load(kData + f)) {
                lmbtest::fail(__FILE__, __LINE__, std::string(f) + ": " + l.errorMessage());
                continue;
            }
            CHECK(l.isMedia());
            CHECK(l.size() == Size(64, 48));
            CHECK(std::abs(l.mediaDuration() - 2.0) < 0.05);
            CHECK_EQ(frameNumber(l), 0);
        }
    });
}

TEST_CASE("video: the type comes from the content, not the extension (GoPro .LRV previews)") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        // a GoPro low-resolution preview is an MP4 named .LRV: a copy of an MP4 fixture with that name
        const std::filesystem::path lrv = std::filesystem::temp_directory_path() / "lmb_test_GL010001.LRV";
        std::error_code ec;
        std::filesystem::copy_file(kData + "/video/frames_h264.mp4", lrv, std::filesystem::copy_options::overwrite_existing, ec);
        REQUIRE(!ec);
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        CHECK(l.load(lrv.string()));
        CHECK(l.isMedia());
        CHECK(l.size() == Size(64, 48));
        CHECK_EQ(frameNumber(l), 0);
        std::filesystem::remove(lrv, ec);
    });
}

TEST_CASE("video: seeking is frame-exact, forwards and backwards") {
    forEachMediaBackend([&](const char* backend) {
        for (const char* f : kVideos) {
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            REQUIRE(l.load(kData + f));
            for (int k : {13, 37, 49, 5, 30, 0, 24, 25}) {
                box.controlPanel.currentTime = (k + 0.5) / 25.0;
                settle(box);
                if (frameNumber(l) != k)
                    lmbtest::fail(__FILE__, __LINE__, std::string(backend) + " " + f + ": wanted frame " + std::to_string(k) + ", got " + std::to_string(frameNumber(l)));
            }
            // stepping
            box.controlPanel.currentTime = 0.0;
            settle(box);
            for (int k = 1; k <= 3; ++k) {
                box.controlPanel.nextFrame();
                settle(box);
                CHECK_EQ(frameNumber(l), k);
            }
            box.controlPanel.prevFrame();
            settle(box);
            CHECK_EQ(frameNumber(l), 2);
        }
    });
}

TEST_CASE("video: playback follows the clock to the end") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        LoupeMediaBox box;
        double now = 10.0;
        detail::BoxAccess::impl(box).clock = [&] { return now; };
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + kVideos[0]));
        int ends = 0;
        box.onMediaEnd.connect([&] { ++ends; });
        box.controlPanel.play();
        int wrong = 0, steps = 0;
        for (double t = 0.02; t < 2.2; t += 0.04) { // 25 fps: one frame per step
            now += 0.04;
            box.tick();
            // give the decoder time to catch up, as a real timer would
            for (int i = 0; i < 200 && detail::BoxAccess::impl(box).mediaPending(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                const double keep = now;
                box.tick();
                now = keep;
            }
            const double ct = box.controlPanel.currentTime;
            if (box.controlPanel.isPlaying()) {
                ++steps;
                const int want = std::min(49, static_cast<int>(std::floor(ct * 25.0 + 1e-6))); // at the end: the last frame
                if (frameNumber(l) != want) {
                    ++wrong;
                    std::printf("    at %.17g s: frame %d, wanted %d (pending %d)\n", ct, frameNumber(l), want,
                                static_cast<int>(detail::BoxAccess::impl(box).mediaPending()));
                }
            }
        }
        CHECK(steps > 40);
        CHECK_EQ(wrong, 0);
        CHECK_EQ(ends, 1);
    });
}

TEST_CASE("video: audio-only files, and \"ffmpeg not found\" without FFmpeg") {
    forEachMediaBackend([&](const char*) {
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/tone.ogg"));
        CHECK(l.isMedia());
        CHECK(l.image().isNull());
        CHECK(std::abs(l.mediaDuration() - 1.5) < 0.05);
        CHECK(std::abs(box.controlPanel.duration() - 1.5) < 0.05);
    });
    detail::setMediaBackendForTests(detail::MediaBackend::None);
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    CHECK(!l.load(kData + kVideos[0]));
    CHECK_EQ(l.errorMessage(), std::string("ffmpeg not found"));
    CHECK(box.messages().size() == 1);
    CHECK(ffmpegVersion().empty());
    detail::setMediaBackendForTests(std::nullopt);
}

TEST_CASE("video: ffmpegVersion reports the FFmpeg in use") {
    forEachMediaBackend([&](const char* backend) {
        const std::string v = ffmpegVersion();
        CHECK(!v.empty());
        CHECK(v.find(std::string(backend) == "libraries" ? "libavformat" : "ffmpeg program") != std::string::npos);
    });
}

TEST_CASE("video: widths that swscale's SIMD path rounds up get padded frame buffers") {
    // 72 px: the fast BGRA conversion writes 32 bytes past the last row. That
    // corrupted the heap (crash when a 600 px wide video was dropped into the
    // viewer); ASan can't see it because FFmpeg isn't instrumented.
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/frames_w72.mp4"));
        CHECK(l.size() == Size(72, 48));
        CHECK(detail::ImageAccess::padding(l.image()) >= 64);
        for (int frame : {7, 30, 3, 49}) { // forwards, backwards: buffers are recycled
            box.controlPanel.currentTime = frame / 25.0 + 0.01;
            settle(box);
            CHECK_EQ(frameNumber(l), frame);
            CHECK(detail::ImageAccess::padding(l.image()) >= 64);
        }
    });
}

TEST_CASE("video: hasAudio follows the media's audio tracks") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        LoupeMediaBox box;
        box.layers.add().load(kData + "/video/frames_h264.mp4");
        CHECK(!box.controlPanel.hasAudio());
        box.layers.add().load(kData + "/video/av_h264_aac.mp4");
        CHECK(box.controlPanel.hasAudio());
        box.layers.remove(1);
        CHECK(!box.controlPanel.hasAudio());
    });
}

TEST_CASE("video: a seek finishes while playback moves on (no restart every tick)") {
    // Reaching the target takes longer than a tick in 4K (decoding from the
    // keyframe). The target moving with playback must not restart the seek,
    // else the picture froze.
    forEachMediaBackend([&](const char* backend) {
        LoupeMediaBox box;
        double now = 10.0;
        detail::BoxAccess::impl(box).clock = [&] { return now; };
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + kVideos[0]));
        auto* src = dynamic_cast<detail::FfmpegSource*>(detail::LayerAccess::media(l));
        REQUIRE(src != nullptr);
        box.controlPanel.play();
        box.controlPanel.currentTime = 1.3; // a jump while playing ...
        const long before = src->seeksStarted();
        for (int i = 0; i < 20; ++i) { // ... and ticks right after each other, 15 ms of playback each
            now += 0.015;
            box.tick();
        }
        CHECK(src->seeksStarted() - before <= 1);
        // a real new target still restarts it
        box.controlPanel.currentTime = 0.4;
        box.tick();
        CHECK(src->seeksStarted() - before <= 2);
        box.controlPanel.stillEnhancement = false; // (not what this test is about)
        box.controlPanel.pause();
        // (more time than settle() gives: under ASan with the whole suite running the decode
        // can take longer than 5 s)
        const int want = static_cast<int>(std::floor(box.controlPanel.currentTime * 25.0 + 1e-6));
        const auto start = std::chrono::steady_clock::now();
        while ((box.needsTick() || frameNumber(l) != want) && std::chrono::steady_clock::now() - start < std::chrono::seconds(20)) {
            box.tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (frameNumber(l) != want) {
            std::printf("    shown %d, wanted %d at %.6f s, pending %d, needsTick %d, seeks %ld, shownPts %.6f\n", frameNumber(l), want,
                        box.controlPanel.currentTime.get(), static_cast<int>(detail::BoxAccess::impl(box).mediaPending()), static_cast<int>(box.needsTick()),
                        src->seeksStarted() - before, src->shownPts());
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": wrong frame after the seek");
        }
    });
}

TEST_CASE("video: 10-bit sources send 16-bit frames while the adjustments need them") {
    forEachMediaBackend([&](const char* backend) {
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        if (!l.load(kData + "/video/deep_10bit.mp4")) {
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": " + l.errorMessage());
            return;
        }
        detail::MediaSource* m = detail::LayerAccess::media(l);
        REQUIRE(m != nullptr);
        CHECK_EQ(m->sourceBits(), 10);
        settle(box);
        CHECK(m->deepFrame() == nullptr); // nothing asked for it
        const Image eight = l.image();
        l.adjustments.gamma = 2.0;        // a tone change: 16 bits wanted
        settle(box);
        auto deep = m->deepFrame();
        if (!deep) {
            lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": no 16-bit frame");
            return;
        }
        CHECK(deep->size() == l.image().size());
        // the 16-bit frame keeps the 10-bit steps the 8-bit one merges
        std::set<int> d16, d8;
        for (int x = 0; x < deep->width; ++x) {
            d16.insert(deep->row(16)[x * 4 + 1]);
            d8.insert(eight.pixelColor(x, 16).g);
        }
        std::printf("    %s: row values 16 bits %zu, 8 bits %zu\n", backend, d16.size(), d8.size());
        CHECK(d16.size() > d8.size() * 2);
        // the composite with gamma: smoother than the same gamma on the 8-bit frame
        AdjustmentSettings s = l.adjustments.settings();
        Image from8;
        detail::applyAdjustments(eight, from8, s);
        const Image shown = l.composite();
        auto worst = [](const Image& img) {
            double w = 0, last = -1;
            for (int x = 0; x < img.width(); ++x) {
                double mean = 0;
                for (int y = 4; y < img.height() - 4; ++y)
                    mean += img.pixelColor(x, y).g;
                mean /= img.height() - 8;
                if (last >= 0)
                    w = std::max(w, std::abs(mean - last));
                last = mean;
            }
            return w;
        };
        std::printf("    %s: worst step after gamma: 8 bits %.2f, 16 bits %.2f\n", backend, worst(from8), worst(shown));
        CHECK(worst(shown) < worst(from8) * 0.6);
        // playing: 8 bits (16 bits cost too much per frame); paused again: the frame in 16 bits
        box.controlPanel.repeat = true;
        box.controlPanel.play();
        for (int i = 0; i < 40; ++i) {
            box.tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(m->deepFrame() == nullptr);
        box.controlPanel.pause();
        settle(box);
        CHECK(m->deepFrame() != nullptr);
        // switched off again: no more 16-bit frames needed
        l.adjustments.gamma = 1.0;
        CHECK(m->deepFrame() == nullptr);
    });
}

TEST_CASE("video: the timeline preview decodes in the background: the keyframe before (default) or the exact frame") {
    forEachMediaBackend([&](const char* backend) {
        const bool programs = std::string(backend) == "programs"; // (ffmpeg programs only seek exactly)
        LoupeMediaBox box;
        box.setViewportSize({400, 300});
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/frames_h264.mp4")); // 64 x 48, 25 fps, keyframes every 8 frames, the number in stripes
        settle(box);
        detail::BoxImpl& d = detail::BoxAccess::impl(box);
        auto pictureAt = [&](double t) -> Image {
            const auto start = std::chrono::steady_clock::now();
            for (;;) { // the first call asks the worker; then it is there
                const Image* p = d.hoverPreviewPicture(t, 64);
                if (p && d.hoverPictureFresh && d.hoverPictureTime == t)
                    return *p;
                if (std::chrono::steady_clock::now() - start > std::chrono::seconds(10))
                    return Image();
                box.tick();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        };
        auto number = [](const Image& img) { // stripe k (10 px wide) white = bit k
            int n = 0;
            for (int k = 0; k < 6; ++k)
                if (img.scanLine(img.height() / 2)[(k * 10 + 5) * 4 + 1] > 127)
                    n |= 1 << k;
            return n;
        };
        for (int frame : {17, 3, 40, 16, 18}) { // keyframes: 0, 8, 16, ...
            const Image pic = pictureAt(frame / 25.0 + 0.01);
            REQUIRE(!pic.isNull());
            CHECK_EQ(number(pic), programs ? frame : frame / 8 * 8);
        }
        box.controlPanel.hoverPreviewExact = true;
        for (int frame : {17, 3, 40, 18}) { // backwards and forwards (seek / decode on)
            const Image pic = pictureAt(frame / 25.0 + 0.015);
            REQUIRE(!pic.isNull());
            CHECK_EQ(number(pic), frame);
        }
        CHECK_EQ(frameNumber(l), 0); // the shown frame is untouched
    });
}

TEST_CASE("video: the timeline preview shows a loading indicator when it is slow") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        LoupeMediaBox box;
        double now = 100.0;
        detail::BoxAccess::impl(box).clock = [&] { return now; };
        box.setViewportSize({400, 300});
        REQUIRE(box.layers.add().load(kData + "/video/frames_h264.mp4"));
        settle(box);
        detail::BoxImpl& d = detail::BoxAccess::impl(box);
        detail::HoverPreview::setLagForTests(150);
        const detail::panel::Layout l = d.panel->layout();
        auto hover = [&](double fraction) {
            box.processMouseMove({{l.track.x + l.track.w * fraction, l.track.cy()}, MouseButton::None, Modifiers::None});
            (void)box.renderToImage();
        };
        auto waitFresh = [&] {
            for (int i = 0; i < 5000 && !d.hoverPictureFresh; ++i) {
                box.tick();
                (void)box.renderToImage();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };
        // the panel fades in first (the pointer on it, beside the timeline)
        box.processMouseMove({{l.panel.cx(), l.panel.y + l.panel.h - 4}, MouseButton::None, Modifiers::None});
        for (int i = 0; i < 40; ++i) {
            now += 0.01;
            box.tick();
        }
        hover(0.3);
        CHECK(!d.hoverPictureFresh);
        CHECK(!d.panel->previewWaiting()); // not at once (a quick one never shows it)
        CHECK(box.needsTick());
        now += 0.4;                        // waiting longer than 0.3 s: the indicator
        (void)box.renderToImage();
        CHECK(d.panel->previewWaiting());
        now += 1.0;                        // this one took 1.4 s
        waitFresh();
        REQUIRE(d.hoverPictureFresh);
        CHECK(!d.panel->previewWaiting());
        hover(0.7);                        // after a slow one: at once
        if (!d.hoverPictureFresh)
            CHECK(d.panel->previewWaiting());
        waitFresh();                       // a quick one (no clock time passes) ...
        hover(0.1);
        if (!d.hoverPictureFresh)
            CHECK(!d.panel->previewWaiting()); // ... and the indicator waits its 0.3 s again
        waitFresh();
        detail::HoverPreview::setLagForTests(0);
    });
}

TEST_CASE("video: reduced decoding gives the frame halved (bands of a large frame line up), as halveImage would") {
    forEachMediaBackend([&](const char* backend) {
        detail::VideoInfo info;
        std::string err;
        auto full = detail::openVideoDecoder(kData + "/video/big_smooth.mp4", info, err);
        REQUIRE(full != nullptr);
        Image ref;
        double pts = 0;
        REQUIRE(full->decodeNext(ref, pts, -1e300, [](int w, int h) { return Image(w, h); }) == 1);
        REQUIRE(ref.width() == 2002 && ref.height() == 1126);
        // 2002 % 16 = 2: swscale's unscaled path once left the last 2 columns empty
        for (int y = 0; y < ref.height(); y += 97)
            CHECK_EQ(static_cast<int>(ref.scanLine(y)[2001 * 4 + 3]), 255);
        for (int level = 1; level <= 3; ++level) {
            auto dec = detail::openVideoDecoder(kData + "/video/big_smooth.mp4", info, err);
            REQUIRE(dec != nullptr);
            const bool supported = dec->setOutputLevel(level);
            Image got;
            REQUIRE(dec->decodeNext(got, pts, -1e300, [](int w, int h) { return Image(w, h); }) == 1);
            REQUIRE(supported); // (the programs: ffmpeg with -vf scale)
            Image want = ref;
            for (int k = 0; k < level; ++k)
                want = detail::halveImage(want);
            REQUIRE(got.size() == want.size());
            double sum = 0;
            int worst = 0;
            for (int y = 0; y < got.height(); ++y)
                for (int x = 0; x < got.width() * 4; ++x) {
                    const int d = std::abs(got.scanLine(y)[x] - want.scanLine(y)[x]);
                    sum += d;
                    worst = std::max(worst, d);
                }
            const double mean = sum / (got.width() * got.height() * 4.0);
            std::printf("    %s level %d: mean %.2f, worst %d\n", backend, level, mean, worst);
            // (ffmpeg's filter scales before converting to RGB; libswscale of FFmpeg 8 does the same: 1.6 at level 3)
            CHECK(mean < 2.0);
            CHECK(worst < 24); // (no seam between the bands, no shifted rows)
        }
    });
}

TEST_CASE("video: zoomed out while playing, frames are decoded reduced; the layer keeps its size; paused the full frame again") {
    forEachMediaBackend([&](const char* backend) {
        LoupeMediaBox box;
        double now = 10.0;
        detail::BoxAccess::impl(box).clock = [&] { return now; };
        box.zoom.fitOnLoad = false;
        box.setViewportSize({520, 300});
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/big_smooth.mp4"));
        box.zoom.factor = 0.25;
        box.zoom.offsetX = 4;
        box.zoom.offsetY = 4;
        settle(box);
        (void)box.renderToImage(); // (the view's level is known from here on)
        box.controlPanel.play();
        Image shown;
        for (int step = 0; step < 10 && box.controlPanel.isPlaying(); ++step) {
            now += 0.04;
            box.tick();
            for (int i = 0; i < 500 && detail::BoxAccess::impl(box).mediaPending(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                const double keep = now;
                box.tick();
                now = keep;
            }
            shown = box.renderToImage();
            CHECK(l.size() == Size(2002, 1126)); // (the layer's size never follows the decoded one)
            if (detail::LayerAccess::frameLevel(l) > 0)
                break;
        }
        const bool reduced = detail::LayerAccess::frameLevel(l) > 0;
        CHECK(reduced);
        if (reduced)
            CHECK(l.image().width() < 2002);
        // paused: the same frame at full size, and the view shows the same picture
        box.controlPanel.pause();
        settle(box);
        CHECK_EQ(detail::LayerAccess::frameLevel(l), 0);
        CHECK(l.image().width() == 2002);
        const Image full = box.renderToImage();
        double sum = 0;
        for (int y = 8; y < 270; ++y)
            for (int x = 8 * 4; x < 490 * 4; ++x)
                sum += std::abs(shown.scanLine(y)[x] - full.scanLine(y)[x]);
        const double mean = sum / (262.0 * 482 * 4);
        std::printf("    %s: playing (reduced %d) vs paused, same frame: mean %.2f\n", backend, static_cast<int>(reduced), mean);
        CHECK(mean < 2.0);
    });
}

TEST_CASE("video: zoomed in while playing, the next frame is sharp at once (queued reduced frames converted again)") {
    forEachMediaBackend([&](const char* backend) {
        if (std::string(backend) != "libraries")
            return; // (the programs give full frames anyway)
        LoupeMediaBox box;
        double now = 10.0;
        detail::BoxAccess::impl(box).clock = [&] { return now; };
        box.zoom.fitOnLoad = false;
        box.setViewportSize({520, 300});
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + "/video/big_smooth.mp4"));
        box.zoom.factor = 0.25;
        settle(box);
        (void)box.renderToImage();
        box.controlPanel.play();
        auto step = [&] { // one frame on, waiting for it
            now += 0.04;
            box.tick();
            for (int i = 0; i < 2000 && detail::BoxAccess::impl(box).mediaPending(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                const double keep = now;
                box.tick();
                now = keep;
            }
            (void)box.renderToImage();
        };
        for (int i = 0; i < 10 && detail::LayerAccess::frameLevel(l) == 0; ++i)
            step();
        REQUIRE(detail::LayerAccess::frameLevel(l) > 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the queue fills with reduced frames
        box.zoom.factor = 1.0;
        (void)box.renderToImage(); // (the view's level: 0)
        step();
        step();
        CHECK(box.controlPanel.isPlaying());
        CHECK_EQ(detail::LayerAccess::frameLevel(l), 0);
        CHECK_EQ(l.image().width(), 2002);
    });
}

TEST_CASE("video: from memory (loadFromMemory): plays and seeks like the file; the temporary copy goes with the layer") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        std::vector<std::uint8_t> bytes;
        std::string error;
        REQUIRE(detail::readFile(kData + "/video/frames_h264.mp4", bytes, error));
        auto temporaries = [] { // our ".media" copies in the temporary directory
            int n = 0;
            std::error_code ec;
            for (const auto& e : std::filesystem::directory_iterator(std::filesystem::temp_directory_path(), ec)) {
                const std::string name = e.path().filename().string();
                n += name.rfind("lmb-", 0) == 0 && e.path().extension() == ".media";
            }
            return n;
        };
        const int before = temporaries();
        {
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            REQUIRE(l.loadFromMemory(bytes.data(), bytes.size()));
            CHECK(l.isMedia());
            CHECK(l.source().empty());
            CHECK(l.size() == Size(64, 48));
            CHECK(std::abs(l.mediaDuration() - 2.0) < 0.05);
            CHECK_EQ(temporaries(), before + 1);
            for (int frame : {17, 3, 40}) {
                box.controlPanel.currentTime = frame / 25.0 + 0.01;
                settle(box);
                CHECK_EQ(frameNumber(l), frame);
            }
            box.layers.remove(0);
            CHECK_EQ(temporaries(), before);
        }
        // not media at all: an error, nothing left behind
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        const std::uint8_t junk[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
        CHECK(!l.loadFromMemory(junk, sizeof junk));
        CHECK(!l.errorMessage().empty());
        CHECK_EQ(temporaries(), before);
    });
}
