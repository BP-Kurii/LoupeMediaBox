#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

#include "box_impl.h"
#include "codecs/codecs.h"
#include "media.h"
#include "lmbtest.h"
#include "lmb/lmb.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// A box whose clock the test moves by hand.
struct Fixture {
    LoupeMediaBox box;
    double now = 100.0;
    Fixture() { detail::BoxAccess::impl(box).clock = [this] { return now; }; }
    void run(double seconds) {
        now += seconds;
        box.tick();
    }
};

bool sameImage(const Image& a, const Image& b) {
    return a.size() == b.size() &&
           std::memcmp(a.data(), b.data(), static_cast<std::size_t>(a.stride()) * static_cast<std::size_t>(a.height())) == 0;
}

std::vector<detail::AnimationFrame> gifFrames() {
    const auto bytes = readAll(kData + "/gif/anim_keep.gif");
    std::string error;
    return detail::decodeGifFrames(bytes.data(), bytes.size(), error);
}
const std::string kGif = "/gif/anim_keep.gif";    // 3 frames: 100, 200, 300 ms -> 0.6 s
const std::string kApng = "/apng/anim_d1_b1.png"; // 4 frames: 50, 100, 150, 200 ms -> 0.5 s
} // namespace

TEST_CASE("playback: animated images are media layers on the timeline") {
    Fixture f;
    double reported = -1;
    f.box.onDurationChange.connect([&](double d) { reported = d; });
    Layer& l = f.box.layers.add();
    REQUIRE(l.load(kData + kGif));
    CHECK(l.isMedia());
    CHECK(std::abs(l.mediaDuration() - 0.6) < 1e-9);
    CHECK(std::abs(f.box.controlPanel.duration() - 0.6) < 1e-9);
    CHECK(std::abs(reported - 0.6) < 1e-9);
    CHECK(!f.box.controlPanel.isPlaying());
    // a still image is no media
    Layer& still = f.box.layers.add();
    REQUIRE(still.load(kData + "/png/rgba8_128x96.png"));
    CHECK(!still.isMedia());
    CHECK_EQ(still.mediaDuration(), 0.0);
}

TEST_CASE("playback: play, frames follow the clock, end, repeat, speed") {
    Fixture f;
    Layer& l = f.box.layers.add();
    REQUIRE(l.load(kData + kGif));
    const auto frames = gifFrames();
    REQUIRE(frames.size() == 3);
    int plays = 0, ends = 0, repeats = 0, ticks = 0, updates = 0;
    f.box.onPlay.connect([&] { ++plays; });
    f.box.onMediaEnd.connect([&] { ++ends; });
    f.box.onRepeat.connect([&] { ++repeats; });
    f.box.onTickRequest.connect([&] { ++ticks; });
    f.box.onUpdateRequest.connect([&] { ++updates; });
    f.box.controlPanel.play();
    CHECK_EQ(plays, 1);
    CHECK_EQ(ticks, 1);
    CHECK(f.box.needsTick());
    f.run(0.15);
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.15) < 1e-9);
    CHECK(sameImage(l.image(), frames[1].image));
    CHECK(updates > 0);
    f.run(0.2);
    CHECK(sameImage(l.image(), frames[2].image));
    f.run(1.0); // past the end
    CHECK(!f.box.controlPanel.isPlaying());
    CHECK(!f.box.needsTick());
    CHECK_EQ(ends, 1);
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.6) < 1e-9);
    // play at the end restarts at 0; with repeat it loops
    f.box.controlPanel.repeat = true;
    f.box.controlPanel.play();
    CHECK_EQ(f.box.controlPanel.currentTime.get(), 0.0);
    f.run(0.7);
    CHECK_EQ(repeats, 1);
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.1) < 1e-9);
    CHECK(f.box.controlPanel.isPlaying());
    // speed scales the clock (clamped to 0.1 .. 5)
    f.box.controlPanel.speed = 2.0;
    f.run(0.1);
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.3) < 1e-9);
    f.box.controlPanel.speed = 50.0;
    CHECK_EQ(f.box.controlPanel.speed.get(), 5.0);
    f.box.controlPanel.pause();
    const double t = f.box.controlPanel.currentTime;
    f.run(1.0);
    CHECK_EQ(f.box.controlPanel.currentTime.get(), t); // paused: no movement
}

TEST_CASE("playback: seeking with events and cancel, stop") {
    Fixture f;
    Layer& l = f.box.layers.add();
    REQUIRE(l.load(kData + kGif));
    const auto frames = gifFrames();
    double from = -1, to = -1;
    f.box.onTimeSkip.connect([&](double a, double b) { from = a; to = b; });
    f.box.controlPanel.currentTime = 0.35;
    CHECK_EQ(from, 0.0);
    CHECK_EQ(to, 0.35);
    CHECK(sameImage(l.image(), frames[2].image));
    f.box.controlPanel.currentTime = 99.0; // clamped
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.6) < 1e-9);
    auto c = f.box.onBeforeTimeSkip.connect([](double, double, Cancelable& cancel) { cancel.cancel(); });
    f.box.controlPanel.currentTime = 0.0;
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.6) < 1e-9);
    c.disconnect();
    f.box.controlPanel.play();
    f.box.controlPanel.stop();
    CHECK(!f.box.controlPanel.isPlaying());
    CHECK_EQ(f.box.controlPanel.currentTime.get(), 0.0);
    CHECK(sameImage(l.image(), frames[0].image));
    // canceling play
    auto p = f.box.onBeforePlay.connect([](Cancelable& cancel) { cancel.cancel(); });
    f.box.controlPanel.play();
    CHECK(!f.box.controlPanel.isPlaying());
}

TEST_CASE("playback: frame stepping over several layers with delays pauses playback") {
    Fixture f;
    Layer& gif = f.box.layers.add();
    REQUIRE(gif.load(kData + kGif));      // frames start at 0, 0.1, 0.3
    Layer& apng = f.box.layers.add();
    REQUIRE(apng.load(kData + kApng));    // frames start at 0, 0.05, 0.15, 0.3
    apng.delay = 0.2;                     // -> 0.2, 0.25, 0.35, 0.5; ends at 0.7
    CHECK(std::abs(f.box.controlPanel.duration() - 0.7) < 1e-9);
    std::vector<double> stops;
    int skips = 0;
    f.box.onFrameSkip.connect([&](int d) { skips += d; });
    for (int i = 0; i < 7; ++i) {
        f.box.controlPanel.nextFrame();
        stops.push_back(f.box.controlPanel.currentTime);
    }
    const double expected[] = {0.1, 0.2, 0.25, 0.3, 0.35, 0.5, 0.5};
    for (std::size_t i = 0; i < 7; ++i)
        if (std::abs(stops[i] - expected[i]) > 1e-9)
            lmbtest::fail(__FILE__, __LINE__, "step " + std::to_string(i) + " at " + std::to_string(stops[i]));
    CHECK_EQ(skips, 6); // the last step had no next frame
    f.box.controlPanel.prevFrame();
    if (std::abs(f.box.controlPanel.currentTime - 0.35) > 1e-9)
        lmbtest::fail(__FILE__, __LINE__, "prevFrame at " + std::to_string(f.box.controlPanel.currentTime.get()));
    // stepping while playing pauses
    f.box.controlPanel.play();
    f.box.controlPanel.prevFrame();
    CHECK(!f.box.controlPanel.isPlaying());
    // before its delay a layer shows its first frame
    f.box.controlPanel.currentTime = 0.1;
    const auto bytes = readAll(kData + kApng);
    std::string error;
    const auto apngFrames = detail::decodePngFrames(bytes.data(), bytes.size(), error);
    CHECK(sameImage(apng.image(), apngFrames[0].image));
}

TEST_CASE("playback: time ranges play in order, overlap, repeat to the first") {
    Fixture f;
    Layer& l = f.box.layers.add();
    REQUIRE(l.load(kData + kGif)); // 0.6 s
    std::vector<std::string> log;
    f.box.onTimeRangeEnter.connect([&](std::size_t i) { log.push_back("enter" + std::to_string(i)); });
    f.box.onTimeRangeLeave.connect([&](std::size_t i) { log.push_back("leave" + std::to_string(i)); });
    f.box.onMediaEnd.connect([&] { log.push_back("end"); });
    f.box.controlPanel.addTimeRange(0.4, std::nullopt);  // to the end
    f.box.controlPanel.addTimeRange(0.1, 0.3);           // plays second, overlaps nothing
    f.box.controlPanel.addTimeRange(std::nullopt, 0.15); // from the start, overlaps the second
    CHECK_EQ(f.box.controlPanel.timeRangeCount(), std::size_t{3});
    f.box.controlPanel.play(); // time 0 is in range 2, the first containing range in list order
    CHECK_EQ(f.box.controlPanel.currentTime.get(), 0.0);
    f.box.controlPanel.stop(); // back to the start of the first range
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.4) < 1e-9);
    log.clear();
    f.box.controlPanel.play();
    f.run(0.25); // 0.4 -> end of range 0 at 0.6, then 0.05 into range 1 (0.1 .. 0.3)
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.15) < 1e-9);
    f.run(0.2);  // range 1 ends at 0.3 -> range 2 starts at 0, +0.05
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.05) < 1e-9);
    f.run(0.2);  // range 2 ends at 0.15: the last one, no repeat -> end
    CHECK(!f.box.controlPanel.isPlaying());
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.15) < 1e-9);
    const std::vector<std::string> want = {"enter0", "leave0", "enter1", "leave1", "enter2", "leave2", "end"};
    CHECK(log == want);
    // with repeat the first range follows the last one
    f.box.controlPanel.repeat = true;
    f.box.controlPanel.currentTime = 0.1; // in range 1
    f.box.controlPanel.play();
    f.run(0.2 + 0.15 + 0.05); // rest of range 1, all of range 2, 0.05 into range 0
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.45) < 1e-9);
    // disabled ranges: the whole timeline plays
    f.box.controlPanel.timeRangesEnabled = false;
    f.run(0.1);
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.55) < 1e-9);
    f.box.controlPanel.clearTimeRanges();
    CHECK_EQ(f.box.controlPanel.timeRangeCount(), std::size_t{0});
    // only empty ranges: nothing to play
    f.box.controlPanel.timeRangesEnabled = true;
    f.box.controlPanel.addTimeRange(0.2, 0.2);
    f.box.controlPanel.play();
    f.run(0.01);
    CHECK(!f.box.controlPanel.isPlaying());
}

TEST_CASE("playback: volume, mute, autoPlay, removing media") {
    Fixture f;
    double vol = -1;
    bool mute = false;
    f.box.onVolumeChange.connect([&](double v) { vol = v; });
    f.box.onMuteChange.connect([&](bool m) { mute = m; });
    f.box.controlPanel.volume = 150.0; // clamped to 100, which it already is: no change, no event
    CHECK_EQ(vol, -1.0);
    CHECK_EQ(f.box.controlPanel.volume.get(), 100.0);
    f.box.controlPanel.volume = 40.0;
    CHECK_EQ(vol, 40.0);
    f.box.controlPanel.muted = true;
    CHECK(mute);
    // nothing to play without media
    f.box.controlPanel.play();
    CHECK(!f.box.controlPanel.isPlaying());
    f.box.controlPanel.autoPlay = true;
    Layer& l = f.box.layers.add();
    REQUIRE(l.load(kData + kGif));
    CHECK(f.box.controlPanel.isPlaying());
    double duration = -1;
    f.box.onDurationChange.connect([&](double d) { duration = d; });
    f.box.layers.remove(0);
    CHECK_EQ(duration, 0.0);
    CHECK(!f.box.controlPanel.isPlaying());
}

TEST_CASE("playback: mark start/end at the current time, select, step between ranges, remove the selected one") {
    Fixture f;
    REQUIRE(f.box.layers.add().load(kData + kGif)); // 0.6 s
    ControlPanel& cp = f.box.controlPanel;
    std::vector<int> selected;
    f.box.onTimeRangeSelect.connect([&](int i) { selected.push_back(i); });
    cp.timeRangesEnabled = false;
    cp.currentTime = 0.1;
    CHECK_EQ(cp.markTimeRangeStart(), std::size_t{0}); // [0.1, end), selected, ranges on
    CHECK(cp.timeRangesEnabled.get());
    CHECK_EQ(cp.selectedTimeRange.get(), 0);
    cp.currentTime = 0.25;
    CHECK_EQ(cp.markTimeRangeEnd(), std::size_t{0});    // [0.1, 0.25]
    CHECK(cp.timeRange(0).start == 0.1 && cp.timeRange(0).end == 0.25);
    cp.currentTime = 0.05;
    cp.markTimeRangeEnd();                               // before the start: [0.05, 0.1]
    CHECK(cp.timeRange(0).start == 0.05 && cp.timeRange(0).end == 0.1);
    cp.selectedTimeRange = -1;
    cp.currentTime = 0.5;
    CHECK_EQ(cp.markTimeRangeEnd(), std::size_t{1});    // nothing selected: (start, 0.5], selected
    CHECK(!cp.timeRange(1).start && cp.timeRange(1).end == 0.5);
    cp.currentTime = 0.3;
    cp.markTimeRangeStart();                             // range 2: [0.3, end)
    // by start time: range 1 (0), range 0 (0.05), range 2 (0.3); wrapping
    CHECK(cp.selectNextTimeRange());
    CHECK_EQ(cp.selectedTimeRange.get(), 1);
    CHECK_EQ(cp.currentTime.get(), 0.0);
    CHECK(cp.selectNextTimeRange());
    CHECK_EQ(cp.selectedTimeRange.get(), 0);
    CHECK(std::abs(cp.currentTime - 0.05) < 1e-9);
    CHECK(cp.selectPrevTimeRange());
    CHECK(cp.selectPrevTimeRange());
    CHECK_EQ(cp.selectedTimeRange.get(), 2);
    // nothing selected: the next one after the current time
    cp.selectedTimeRange = -1;
    cp.currentTime = 0.02;
    cp.selectNextTimeRange();
    CHECK_EQ(cp.selectedTimeRange.get(), 0);
    // removing keeps the selection on the same range (indexes move)
    cp.selectedTimeRange = 2;
    cp.removeTimeRange(0);
    CHECK_EQ(cp.selectedTimeRange.get(), 1);
    CHECK(cp.removeSelectedTimeRange());
    CHECK_EQ(cp.selectedTimeRange.get(), -1);
    CHECK_EQ(cp.timeRangeCount(), std::size_t{1});
    CHECK(!cp.removeSelectedTimeRange());
    cp.selectedTimeRange = 7; // invalid: none
    CHECK_EQ(cp.selectedTimeRange.get(), -1);
    CHECK(!selected.empty());
}

TEST_CASE("playback: only the selected range plays (and loops with repeat)") {
    Fixture f;
    REQUIRE(f.box.layers.add().load(kData + kGif)); // 0.6 s
    ControlPanel& cp = f.box.controlPanel;
    cp.addTimeRange(0.0, 0.1);
    cp.addTimeRange(0.3, 0.4);
    cp.selectedTimeRange = 1;
    cp.playSelectedTimeRangeOnly = true;
    cp.currentTime = 0.0;
    cp.play(); // outside the selected range: from its start
    CHECK(std::abs(cp.currentTime - 0.3) < 1e-9);
    f.run(0.15); // past its end: stops there (range 0 doesn't follow)
    CHECK(!cp.isPlaying());
    CHECK(std::abs(cp.currentTime - 0.4) < 1e-9);
    cp.repeat = true;
    cp.play(); // at the end: around again
    f.run(0.05);
    CHECK(cp.isPlaying());
    CHECK(cp.currentTime >= 0.3 - 1e-9 && cp.currentTime < 0.4);
    f.run(0.1);
    CHECK(cp.currentTime >= 0.3 - 1e-9 && cp.currentTime < 0.4); // looped within it
    cp.stop();
    CHECK(std::abs(cp.currentTime - 0.3) < 1e-9);
    // off again: all ranges in order
    cp.playSelectedTimeRangeOnly = false;
    cp.stop();
    CHECK_EQ(cp.currentTime.get(), 0.0);
}

TEST_CASE("animation: beyond the memory budget the frames are kept compressed; the same pictures (frameAt: the preview and saving take them from there)") {
    for (const std::string& file : {kGif, kApng, std::string("/webp/anim_lossless.webp")}) {
        std::vector<Image> want; // frame by frame, as decoded (all kept as they are)
        std::vector<double> starts;
        {
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            REQUIRE(l.load(kData + file));
            auto* a = dynamic_cast<detail::AnimationSource*>(detail::LayerAccess::media(l));
            REQUIRE(a != nullptr);
            CHECK(!a->packed());
            starts = a->frameStarts();
            for (std::size_t i = 0; i < a->frameCount(); ++i)
                want.push_back(*a->frame(i));
        }
        detail::AnimationSource::setRawBudgetForTests(1); // every frame over it
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        const bool loaded = l.load(kData + file);
        detail::AnimationSource::setRawBudgetForTests(std::size_t{256} << 20);
        REQUIRE(loaded);
        auto* a = dynamic_cast<detail::AnimationSource*>(detail::LayerAccess::media(l));
        REQUIRE(a != nullptr);
        CHECK(a->packed());
        REQUIRE(a->frameCount() == want.size());
        CHECK(a->frameStarts() == starts);
        auto same = [](const Image& x, const Image& y) {
            return x.size() == y.size() && std::memcmp(x.data(), y.data(), static_cast<std::size_t>(x.stride()) * x.height()) == 0;
        };
        // every frame twice, backwards then forwards (the cache holds a few)
        for (int round = 0; round < 2; ++round)
            for (std::size_t k = 0; k < want.size(); ++k) {
                const std::size_t i = round == 0 ? want.size() - 1 - k : k;
                CHECK(same(*a->frame(i), want[i]));
                CHECK(same(*a->frameAt(starts[i] + 0.001), want[i]));
            }
        // played: the layer shows them
        for (std::size_t i = 0; i < want.size(); ++i) {
            box.controlPanel.currentTime = starts[i] + 0.001;
            CHECK(same(l.image(), want[i]));
        }
        CHECK(l.image().iccProfile() == want.front().iccProfile());
    }
}
