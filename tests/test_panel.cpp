// The built-in control panel: visibility, layout, mouse input,
// drawing. The clock is moved by hand; an animated GIF is the media (no
// FFmpeg needed, so these run under Wine too).

#include <cmath>
#include <cstring>
#include <string>

#include "box_impl.h"
#include "lmbtest.h"
#include "lmb/lmb.h"
#include "panel/panel_view.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;
const std::string kGif = "/gif/anim_keep.gif"; // 3 frames, 0.6 s

struct Fixture {
    LoupeMediaBox box;
    double now = 100.0;
    explicit Fixture(bool media = true, Size viewport = {800, 600}) {
        detail::BoxAccess::impl(box).clock = [this] { return now; };
        box.setViewportSize(viewport);
        if (media) {
            box.layers.add().load(kData + kGif);
            detail::BoxAccess::impl(box).playback.hasAudio = true; // the GIF has no sound; tests want the volume controls
        }
        settle();
    }
    void run(double seconds) {
        now += seconds;
        box.tick();
    }
    void settle() { // let a fade finish
        for (int i = 0; i < 100; ++i)
            run(0.01);
    }
    detail::panel::PanelView& panel() { return *detail::BoxAccess::impl(box).panel; }
    detail::panel::Layout layout() { return panel().layout(); }
    static PointF center(const detail::panel::Rect& r) { return {r.cx(), r.cy()}; }
    bool click(PointF p, MouseButton b = MouseButton::Left) {
        box.processMouseMove({p, MouseButton::None, Modifiers::None});
        const bool used = box.processMousePress({p, b, Modifiers::None});
        box.processMouseRelease({p, b, Modifiers::None});
        return used;
    }
    const std::uint8_t* pixel(const Image& img, PointF p) {
        return img.scanLine(static_cast<int>(p.y)) + static_cast<std::size_t>(p.x) * 4u;
    }
};
} // namespace

TEST_CASE("panel: shown with media, hidden without, enabled switches it off") {
    Fixture none(false);
    CHECK(!none.box.controlPanel.isShown());
    Fixture f;
    CHECK(f.box.controlPanel.isShown());
    CHECK(f.panel().visibility() == 1.0);
    int changes = 0;
    bool last = true;
    f.box.onControlPanelVisibilityChange.connect([&](bool v) {
        ++changes;
        last = v;
    });
    f.box.controlPanel.enabled = false;
    CHECK(!f.box.controlPanel.isShown());
    CHECK(changes == 1 && !last);
    f.box.controlPanel.enabled = true;
    f.settle();
    CHECK(f.box.controlPanel.isShown());
    CHECK(changes == 2 && last);
    // removing the media hides it
    f.box.layers.remove(0);
    f.settle();
    CHECK(!f.box.controlPanel.isShown());
}

TEST_CASE("panel: fades in over ticks and needs ticks meanwhile") {
    Fixture f(false);
    f.box.layers.add().load(kData + kGif);
    CHECK(f.box.controlPanel.isShown());   // fading in
    CHECK(f.panel().visibility() == 0.0);
    CHECK(f.box.needsTick());
    f.run(0.0);
    f.run(0.05);
    CHECK(f.panel().visibility() > 0.0 && f.panel().visibility() < 1.0);
    f.settle();
    CHECK(f.panel().visibility() == 1.0);
    CHECK(!f.box.needsTick());
}

TEST_CASE("panel: auto hide while playing, mouse movement shows it again") {
    Fixture f;
    f.box.controlPanel.autoHideDelay = 0.2;
    f.box.controlPanel.repeat = true; // keeps playing
    f.box.controlPanel.play();
    f.run(0.1);
    CHECK(f.box.controlPanel.isShown());
    f.settle(); // 1 s without movement
    CHECK(!f.box.controlPanel.isShown());
    CHECK(f.panel().visibility() == 0.0);
    f.box.processMouseMove({{100, 100}, MouseButton::None, Modifiers::None});
    CHECK(f.box.controlPanel.isShown());
    f.run(0.05);
    f.run(0.1);
    CHECK(f.panel().visibility() > 0.99);
    // the pointer resting on the panel keeps it
    f.box.processMouseMove({Fixture::center(f.layout().panel), MouseButton::None, Modifiers::None});
    f.settle();
    CHECK(f.panel().visibility() == 1.0);
    // leaving the widget hides it, pausing shows it
    f.box.processMouseLeave();
    f.settle();
    CHECK(f.panel().visibility() == 0.0);
    f.box.controlPanel.pause();
    CHECK(f.box.needsTick());
    f.settle();
    CHECK(f.panel().visibility() == 1.0);
    // autoHide = false: stays while playing
    f.box.controlPanel.autoHide = false;
    f.box.controlPanel.play();
    f.settle();
    CHECK(f.panel().visibility() == 1.0);
}

TEST_CASE("panel: buttons drive the controlPanel API and its events") {
    Fixture f;
    const auto l = f.layout();
    int plays = 0, pauses = 0, frames = 0;
    f.box.onPlay.connect([&] { ++plays; });
    f.box.onPause.connect([&] { ++pauses; });
    f.box.onFrameSkip.connect([&](int) { ++frames; });
    CHECK(f.click(Fixture::center(l.play)));
    CHECK(f.box.controlPanel.isPlaying());
    CHECK(f.click(Fixture::center(l.play)));
    CHECK(!f.box.controlPanel.isPlaying());
    CHECK(plays == 1 && pauses == 1);
    f.click(Fixture::center(l.next));
    CHECK(frames == 1);
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.1) < 1e-6);
    f.click(Fixture::center(l.prev));
    CHECK(frames == 2);
    CHECK(f.box.controlPanel.currentTime < 1e-6);
    f.box.controlPanel.currentTime = 0.4;
    f.click(Fixture::center(l.stop));
    CHECK(f.box.controlPanel.currentTime < 1e-6);
    f.click(Fixture::center(l.repeat));
    CHECK(f.box.controlPanel.repeat);
    f.click(Fixture::center(l.mute));
    CHECK(f.box.controlPanel.muted);
    // speed: click = next preset, right click = 1x
    f.click(Fixture::center(l.speed));
    CHECK(std::abs(f.box.controlPanel.speed - 1.25) < 1e-9);
    f.click(Fixture::center(l.speed));
    CHECK(std::abs(f.box.controlPanel.speed - 1.5) < 1e-9);
    f.click(Fixture::center(l.speed), MouseButton::Right);
    CHECK(f.box.controlPanel.speed == 1.0);
    // fullscreen: the state and its events (the adapter does the window part)
    bool fs = false;
    f.box.onFullscreenChange.connect([&](bool v) { fs = v; });
    f.click(Fixture::center(l.fullscreen));
    CHECK(f.box.fullscreen && fs);
    f.click(Fixture::center(f.layout().fullscreen));
    CHECK(!f.box.fullscreen && !fs);
    // a cancelable event stops it
    auto c = f.box.onBeforePlay.connect([](Cancelable& x) { x.cancel(); });
    f.click(Fixture::center(l.play));
    CHECK(!f.box.controlPanel.isPlaying());
    c.disconnect();
    // releasing outside the pressed button does nothing
    const PointF p = Fixture::center(l.play);
    f.box.processMousePress({p, MouseButton::Left, Modifiers::None});
    f.box.processMouseRelease({{p.x + 200, p.y}, MouseButton::Left, Modifiers::None});
    CHECK(!f.box.controlPanel.isPlaying());
}

TEST_CASE("panel: timeline seeks, drags, wheel; volume slider") {
    Fixture f;
    auto l = f.layout();
    const double y = l.track.cy();
    f.click({l.track.x + l.track.w * 0.5, y});
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.3) < 0.01);
    // drag along the timeline
    f.box.processMousePress({{l.track.x + 2, y}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{l.track.x + l.track.w * 0.25, y + 40}, MouseButton::None, Modifiers::None}); // y may leave the bar
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.15) < 0.01);
    f.box.processMouseMove({{l.track.x + l.track.w + 50, y}, MouseButton::None, Modifiers::None});
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.6) < 1e-9);
    f.box.processMouseRelease({{l.track.x + l.track.w + 50, y}, MouseButton::Left, Modifiers::None});
    // volume
    const double pad = 6;
    f.click({l.volume.x + pad + (l.volume.w - 2 * pad) * 0.25, l.volume.cy()});
    CHECK(std::abs(f.box.controlPanel.volume - 25.0) < 1.0);
    CHECK(f.box.processWheel({Fixture::center(l.volume), 2.0, Modifiers::None}));
    CHECK(std::abs(f.box.controlPanel.volume - 35.0) < 1.0);
    // wheel over the panel never zooms the image
    const double factor = f.box.zoom.factor;
    CHECK(f.box.processWheel({Fixture::center(l.panel), 1.0, Modifiers::None}));
    CHECK(f.box.zoom.factor == factor);
    f.box.processWheel({Fixture::center(l.speed), 3.0, Modifiers::None});
    CHECK(std::abs(f.box.controlPanel.speed - 1.3) < 1e-9);
}

TEST_CASE("panel: time range edges can be dragged on the timeline") {
    Fixture f;
    f.box.controlPanel.addTimeRange(0.1, 0.4);
    const auto l = f.layout();
    CHECK(l.ranges.valid());
    const double y = l.track.cy();
    const double xs = l.track.x + l.track.w * (0.1 / 0.6);
    CHECK(f.panel().hit({xs + 2, y}) == detail::panel::Item::RangeStart);
    f.box.processMousePress({{xs + 2, y}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{l.track.x + l.track.w * 0.5, y}, MouseButton::None, Modifiers::None});
    f.box.processMouseRelease({{l.track.x + l.track.w * 0.5, y}, MouseButton::Left, Modifiers::None});
    CHECK(std::abs(*f.box.controlPanel.timeRange(0).start - 0.3) < 0.01);
    // past the end: clamped to it
    const double xe = l.track.x + l.track.w * (0.4 / 0.6);
    CHECK(f.panel().hit({xe - 2, y}) == detail::panel::Item::RangeEnd);
    f.box.processMousePress({{xe - 2, y}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{l.track.x, y}, MouseButton::None, Modifiers::None});
    f.box.processMouseRelease({{l.track.x, y}, MouseButton::Left, Modifiers::None});
    CHECK(std::abs(*f.box.controlPanel.timeRange(0).end - 0.3) < 0.01);
    // the toggle button
    f.click(Fixture::center(l.ranges));
    CHECK(!f.box.controlPanel.timeRangesEnabled);
}

TEST_CASE("panel: input outside the panel or while hidden goes to the view") {
    Fixture f;
    f.box.zoom.zoomOriginal();
    const auto l = f.layout();
    // above the panel: pans
    CHECK(f.box.processMousePress({{400, 100}, MouseButton::Left, Modifiers::None}));
    f.box.processMouseRelease({{400, 100}, MouseButton::Left, Modifiers::None});
    // hidden panel: a press where it would be pans too
    f.box.controlPanel.enabled = false;
    const double x0 = f.box.zoom.offsetX;
    CHECK(f.box.processMousePress({Fixture::center(l.panel), MouseButton::Left, Modifiers::None}));
    f.box.processMouseMove({{Fixture::center(l.panel).x + 10, Fixture::center(l.panel).y}, MouseButton::None, Modifiers::None});
    f.box.processMouseRelease({{Fixture::center(l.panel).x + 10, Fixture::center(l.panel).y}, MouseButton::Left, Modifiers::None});
    CHECK(std::abs(f.box.zoom.offsetX - x0 - 10) < 1e-9);
}

TEST_CASE("panel: layout scales with the device pixel ratio and drops items when narrow") {
    Fixture f;
    const auto a = f.layout();
    CHECK(std::abs(a.panel.h - 68) < 1e-9);
    CHECK(std::abs(a.panel.y + a.panel.h - 592) < 1e-9);
    f.box.setDevicePixelRatio(2.0);
    f.box.setViewportSize({1600, 1200});
    const auto b = f.layout();
    CHECK(std::abs(b.panel.h - 136) < 1e-9);
    CHECK(std::abs(b.play.w - 2 * a.play.w) < 1e-9);
    // narrow: the slider and the speed go first, play stays
    f.box.setDevicePixelRatio(1.0);
    f.box.setViewportSize({360, 300});
    const auto c = f.layout();
    CHECK(c.play.valid() && c.fullscreen.valid());
    CHECK(!c.volume.valid() && !c.speed.valid());
    // too small: no panel
    f.box.setViewportSize({150, 300});
    f.settle();
    CHECK(!f.box.controlPanel.isShown());
}

TEST_CASE("panel: drawn over the scene with its opacity") {
    Fixture f;
    const auto l = f.layout();
    const Image shown = f.box.renderToImage();
    const std::uint8_t* play = f.pixel(shown, {l.play.cx(), l.play.y + 6}); // the blue button, above the icon
    CHECK(play[0] > play[2] + 60);                                           // blue > red
    f.box.controlPanel.opacity = 0.0;
    const Image hidden = f.box.renderToImage();
    const std::uint8_t* bg = f.pixel(hidden, {l.play.cx(), l.play.y + 6});
    CHECK(std::abs(int{bg[0]} - int{bg[2]}) < 8);
    CHECK(!f.box.controlPanel.isShown());
    f.box.controlPanel.opacity = 0.5;
    f.settle();
    const Image half = f.box.renderToImage();
    const std::uint8_t* h = f.pixel(half, {l.play.cx(), l.play.y + 6});
    auto blueness = [](const std::uint8_t* p) { return int{p[0]} - int{p[2]}; }; // blue - red
    CHECK(blueness(h) > blueness(bg) + 20 && blueness(h) < blueness(play) - 20);
    // the time text is drawn (font or built-in digits): light pixels in its box
    int light = 0;
    for (int y = static_cast<int>(l.time.y); y < static_cast<int>(l.time.y + l.time.h); ++y)
        for (int x = static_cast<int>(l.time.x); x < static_cast<int>(l.time.x + l.time.w); ++x)
            light += shown.scanLine(y)[x * 4 + 1] > 180 ? 1 : 0;
    CHECK(light > 20);
}

TEST_CASE("panel: time formatting") {
    using detail::panel::formatTime;
    using detail::panel::formatSpeed;
    CHECK(formatTime(0, false, false) == "0:00");
    CHECK(formatTime(65.4, false, false) == "1:05");
    CHECK(formatTime(65.46, false, true) == "1:05.4");
    CHECK(formatTime(3725, false, false) == "1:02:05");
    CHECK(formatTime(5, true, false) == "0:00:05");
    CHECK(formatTime(-3, false, false) == "0:00");
    CHECK(formatSpeed(1.0) == "1×");
    CHECK(formatSpeed(1.25) == "1.25×");
    CHECK(formatSpeed(0.5) == "0.5×");
}

TEST_CASE("fullscreen: the view keeps its zoom relative to fit and its center") {
    Fixture f(false);
    Layer& l = f.box.layers.add();
    l.setImage(Image(400, 300));
    CHECK(std::abs(f.box.zoom.factor - 2.0) < 1e-9); // fit in 800x600
    f.box.enterFullscreen();
    f.box.setViewportSize({1920, 1080});                 // the adapter's resize (may come in steps)
    f.box.setViewportSize({1600, 1200});
    CHECK(std::abs(f.box.zoom.factor - 4.0) < 1e-9);     // fit again
    CHECK(std::abs(f.box.zoom.offsetX) < 1e-9 && std::abs(f.box.zoom.offsetY) < 1e-9);
    // zoomed in 2x around a point, then back: 2x fit, the same image point in the middle
    f.box.zoom.factor = 8.0;
    f.box.zoom.offsetX = 800 - 100 * 8.0; // image point (100, 75) at the center
    f.box.zoom.offsetY = 600 - 75 * 8.0;
    f.box.exitFullscreen();
    f.box.setViewportSize({800, 600});
    CHECK(std::abs(f.box.zoom.factor - 4.0) < 1e-9);
    CHECK(std::abs(f.box.zoom.offsetX - (400 - 100 * 4.0)) < 1e-9);
    CHECK(std::abs(f.box.zoom.offsetY - (300 - 75 * 4.0)) < 1e-9);
    // after a pan, a plain resize doesn't rescale anymore
    f.box.zoom.offsetX = 10;
    f.box.setViewportSize({700, 500});
    CHECK(std::abs(f.box.zoom.factor - 4.0) < 1e-9);
    CHECK(f.box.zoom.offsetX == 10);
}

TEST_CASE("panel: disabled options and missing audio hide their buttons") {
    Fixture f;
    auto l = f.layout();
    CHECK(l.prev.valid() && l.next.valid() && l.speed.valid() && l.repeat.valid() && l.mute.valid() && l.volume.valid() &&
          l.fullscreen.valid());
    f.box.allowFullscreen = false;
    f.box.controlPanel.allowSpeedChange = false;
    f.box.controlPanel.allowRepeatChange = false;
    f.box.controlPanel.allowFrameStep = false;
    l = f.layout();
    CHECK(!l.fullscreen.valid() && !l.speed.valid() && !l.repeat.valid() && !l.prev.valid() && !l.next.valid());
    CHECK(l.mute.valid() && l.volume.valid() && l.stop.valid() && l.play.valid());
    f.box.controlPanel.allowVolumeChange = false;
    l = f.layout();
    CHECK(!l.mute.valid() && !l.volume.valid());
    // the API still works
    f.box.enterFullscreen();
    CHECK(f.box.fullscreen);
    f.box.exitFullscreen();
    f.box.controlPanel.speed = 2.0;
    CHECK(f.box.controlPanel.speed == 2.0);
    // time ranges: no toggle, no edge dragging
    f.box.controlPanel.addTimeRange(0.1, 0.4);
    CHECK(f.layout().ranges.valid() == false || f.box.controlPanel.allowTimeRangeEdit);
    f.box.controlPanel.allowTimeRangeEdit = false;
    l = f.layout();
    CHECK(!l.ranges.valid());
    const double xs = l.track.x + l.track.w * (0.1 / 0.6);
    CHECK(f.panel().hit({xs, l.track.cy()}) == detail::panel::Item::Track);
    // no seeking: the timeline doesn't react
    f.box.controlPanel.allowSeek = false;
    f.box.controlPanel.currentTime = 0.0;
    CHECK(f.panel().hit({l.track.cx(), l.track.cy()}) == detail::panel::Item::Panel);
    f.click({l.track.cx(), l.track.cy()});
    CHECK(f.box.controlPanel.currentTime == 0.0);
}

TEST_CASE("panel: a media file without sound has no volume controls") {
    LoupeMediaBox box;
    box.setViewportSize({800, 600});
    box.layers.add().load(kData + kGif);
    CHECK(!box.controlPanel.hasAudio());
    const auto l = detail::BoxAccess::impl(box).panel->layout();
    CHECK(!l.mute.valid() && !l.volume.valid());
    CHECK(l.speed.valid() && l.fullscreen.valid());
}

namespace {
bool press(LoupeMediaBox& box, Key k, Modifiers m = Modifiers::None) { return box.processKeyPress({k, m, false}); }
} // namespace

TEST_CASE("panel keyboard: Tab enters the panel, walks its controls and leaves it") {
    Fixture f;
    using detail::panel::Item;
    CHECK(f.panel().focus() == Item::None);
    CHECK(!press(f.box, Key::Tab)); // no panel focus yet: the adapter moves the focus on
    f.box.processFocusIn(FocusReason::Tab);
    CHECK(f.panel().focus() == Item::Track);
    const auto order = f.panel().focusOrder(f.layout());
    CHECK(order.size() == 12); // track, [, ], stop, prev, play, next, repeat, speed, mute, volume, fullscreen
    for (std::size_t i = 1; i < order.size(); ++i) {
        CHECK(f.box.wantsKey({Key::Tab, Modifiers::None, false}));
        CHECK(press(f.box, Key::Tab));
        CHECK(f.panel().focus() == order[i]);
    }
    CHECK(!f.box.wantsKey({Key::Tab, Modifiers::None, false}));
    CHECK(!press(f.box, Key::Tab)); // past the last: out of the panel
    CHECK(f.panel().focus() == Item::None);
    // Shift+Tab into the box: the last control; backwards
    f.box.processFocusIn(FocusReason::Backtab);
    CHECK(f.panel().focus() == Item::Fullscreen);
    CHECK(press(f.box, Key::Tab, Modifiers::Shift));
    CHECK(f.panel().focus() == Item::Volume);
    // Escape leaves the panel, focus out clears it, a mouse focus doesn't enter it
    CHECK(press(f.box, Key::Escape));
    CHECK(f.panel().focus() == Item::None);
    f.box.processFocusIn(FocusReason::Mouse);
    CHECK(f.panel().focus() == Item::None);
    f.box.processFocusIn(FocusReason::Tab);
    f.box.processFocusOut();
    CHECK(f.panel().focus() == Item::None);
}

TEST_CASE("panel keyboard: keys operate the focused control") {
    Fixture f;
    using detail::panel::Item;
    f.box.processFocusIn(FocusReason::Tab); // the timeline
    f.box.controlPanel.currentTime = 0.15;             // frames start at 0, 0.1, 0.3
    CHECK(press(f.box, Key::Right, Modifiers::Shift)); // one frame
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.3) < 1e-9);
    CHECK(press(f.box, Key::Left, Modifiers::Shift));
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.1) < 1e-9);
    CHECK(press(f.box, Key::End));
    CHECK(std::abs(f.box.controlPanel.currentTime - 0.6) < 1e-9);
    CHECK(press(f.box, Key::Home));
    CHECK(f.box.controlPanel.currentTime == 0.0);
    CHECK(press(f.box, Key::Space)); // play / pause
    CHECK(f.box.controlPanel.isPlaying());
    CHECK(press(f.box, Key::Enter));
    CHECK(!f.box.controlPanel.isPlaying());
    // to the play button and press it (past the time range buttons [ and ])
    press(f.box, Key::Tab);
    CHECK(f.panel().focus() == Item::MarkStart);
    press(f.box, Key::Tab);
    press(f.box, Key::Tab);
    CHECK(f.panel().focus() == Item::Stop);
    CHECK(press(f.box, Key::Right)); // buttons: arrows move like in a toolbar
    CHECK(press(f.box, Key::Right));
    CHECK(f.panel().focus() == Item::Play);
    press(f.box, Key::Space);
    CHECK(f.box.controlPanel.isPlaying());
    f.box.controlPanel.pause();
    // volume: arrows, Home/End, Enter = mute
    while (f.panel().focus() != Item::Volume)
        REQUIRE(press(f.box, Key::Tab));
    f.box.controlPanel.volume = 50;
    press(f.box, Key::Up);
    CHECK(f.box.controlPanel.volume == 55.0);
    press(f.box, Key::Left);
    press(f.box, Key::Left);
    CHECK(f.box.controlPanel.volume == 45.0);
    press(f.box, Key::End);
    CHECK(f.box.controlPanel.volume == 100.0);
    press(f.box, Key::Enter);
    CHECK(f.box.controlPanel.muted);
    // speed
    press(f.box, Key::Tab, Modifiers::Shift);
    press(f.box, Key::Tab, Modifiers::Shift);
    CHECK(f.panel().focus() == Item::Speed);
    press(f.box, Key::Up);
    CHECK(std::abs(f.box.controlPanel.speed - 1.1) < 1e-9);
    // unknown keys and Ctrl combinations are not used
    CHECK(!press(f.box, Key::A));
    CHECK(!press(f.box, Key::Tab, Modifiers::Ctrl));
}

TEST_CASE("panel keyboard: focus keeps the panel shown; Escape leaves fullscreen") {
    Fixture f;
    f.box.controlPanel.autoHideDelay = 0.1;
    f.box.controlPanel.repeat = true;
    f.box.controlPanel.play();
    f.box.processFocusIn(FocusReason::Tab);
    f.settle();
    CHECK(f.panel().visibility() == 1.0);
    const Image img = f.box.renderToImage(); // the light focus ring around the timeline
    const auto l = f.layout();
    const std::uint8_t* ring = f.pixel(img, {l.track.cx(), l.track.y - 3});
    CHECK(ring[0] > 180 && ring[1] > 180 && ring[2] > 180);
    f.box.processFocusOut();
    const Image plain = f.box.renderToImage();
    const std::uint8_t* noRing = f.pixel(plain, {l.track.cx(), l.track.y - 3});
    CHECK(noRing[1] < 120);
    f.box.processFocusIn(FocusReason::Tab);
    f.box.processFocusOut();
    f.settle();
    CHECK(f.panel().visibility() == 0.0);
    f.box.controlPanel.pause();
    // Escape without panel focus: fullscreen off
    f.box.enterFullscreen();
    CHECK(f.box.wantsKey({Key::Escape, Modifiers::None, false}));
    CHECK(press(f.box, Key::Escape));
    CHECK(!f.box.fullscreen);
    CHECK(!press(f.box, Key::Escape));
    // a hidden control loses the focus
    f.box.processFocusIn(FocusReason::Backtab);
    f.box.allowFullscreen = false;
    CHECK(!press(f.box, Key::Enter));
    CHECK(f.panel().focus() == detail::panel::Item::None);
}

TEST_CASE("panel: Tab out of the focused panel moves the focus on, it doesn't toggle the dock areas") {
    Fixture f;
    f.box.docks.left.enabled = true; // Tab is the toggleDocks hotkey now
    f.box.processFocusIn(FocusReason::Backtab); // the last control
    CHECK(!f.box.wantsKey({Key::Tab, Modifiers::None, false}));
    CHECK(!press(f.box, Key::Tab)); // out of the panel
    CHECK(!f.box.docks.allHidden.get());
    CHECK(press(f.box, Key::Tab)); // without panel focus: the hotkey
    CHECK(f.box.docks.allHidden.get());
}

TEST_CASE("panel: time ranges are made, chosen and removed in the panel") {
    Fixture f;
    using detail::panel::Item;
    ControlPanel& cp = f.box.controlPanel;
    detail::panel::Layout l = f.layout();
    REQUIRE(l.markStart.valid());
    CHECK(!l.prevRange.valid()); // (only with ranges)
    // [ at 0.1, ] at 0.3
    cp.currentTime = 0.1;
    CHECK(f.click(Fixture::center(l.markStart)));
    cp.currentTime = 0.3;
    CHECK(f.click(Fixture::center(f.layout().markEnd)));
    REQUIRE(cp.timeRangeCount() == 1u);
    CHECK(cp.timeRange(0).start == 0.1 && cp.timeRange(0).end == 0.3);
    CHECK_EQ(cp.selectedTimeRange.get(), 0);
    l = f.layout();
    CHECK(l.prevRange.valid() && l.nextRange.valid() && l.deleteRange.valid() && l.soloRange.valid());
    // Shift+drag on the timeline: a second range (either direction)
    auto xAt = [&](double t) { return l.track.x + l.track.w * t / 0.6; };
    const double y = l.track.cy();
    f.box.processMouseMove({{xAt(0.5), y}, MouseButton::None, Modifiers::Shift});
    CHECK(f.box.processMousePress({{xAt(0.5), y}, MouseButton::Left, Modifiers::Shift}));
    f.box.processMouseMove({{xAt(0.4), y}, MouseButton::None, Modifiers::Shift});
    f.box.processMouseRelease({{xAt(0.4), y}, MouseButton::Left, Modifiers::Shift});
    REQUIRE(cp.timeRangeCount() == 2u);
    CHECK(std::abs(*cp.timeRange(1).start - 0.4) < 0.01 && std::abs(*cp.timeRange(1).end - 0.5) < 0.01);
    CHECK_EQ(cp.selectedTimeRange.get(), 1);
    // a Shift+click without a drag makes none
    f.box.processMousePress({{xAt(0.05), y}, MouseButton::Left, Modifiers::Shift});
    f.box.processMouseRelease({{xAt(0.05), y}, MouseButton::Left, Modifiers::Shift});
    CHECK_EQ(cp.timeRangeCount(), 2u);
    // previous / next: jump and select
    CHECK(f.click(Fixture::center(f.layout().prevRange)));
    CHECK_EQ(cp.selectedTimeRange.get(), 0);
    CHECK(std::abs(cp.currentTime - 0.1) < 1e-9);
    // only the selected one
    CHECK(f.click(Fixture::center(f.layout().soloRange)));
    CHECK(cp.playSelectedTimeRangeOnly.get());
    // right click on a range removes it; the delete button removes the selected one
    CHECK(f.click({xAt(0.45), y}, MouseButton::Right));
    CHECK_EQ(cp.timeRangeCount(), 1u);
    CHECK(f.click(Fixture::center(f.layout().deleteRange)));
    CHECK_EQ(cp.timeRangeCount(), 0u);
    // not allowed: no buttons, Shift+drag just seeks
    cp.allowTimeRangeEdit = false;
    CHECK(!f.layout().markStart.valid());
}

TEST_CASE("panel: hover preview shows the document at the hovered time (animation), switchable") {
    Fixture f;
    const Size doc = f.box.contentSize();
    detail::BoxImpl& d = detail::BoxAccess::impl(f.box);
    const Image* early = d.hoverPreviewPicture(0.05, doc.width);
    REQUIRE(early != nullptr);
    const Image a = *early;
    const Image* late = d.hoverPreviewPicture(0.5, doc.width);
    REQUIRE(late != nullptr);
    CHECK(!(a.size() == late->size() && std::memcmp(a.data(), late->data(), static_cast<std::size_t>(a.stride()) * a.height()) == 0));
    // the same as the view of a box at that time (1:1)
    LoupeMediaBox other;
    other.zoom.fitOnLoad = false;
    other.setViewportSize(doc);
    REQUIRE(other.layers.add().load(kData + kGif));
    other.controlPanel.currentTime = 0.5;
    const Image view = other.renderToImage();
    CHECK(std::memcmp(view.data(), late->data(), static_cast<std::size_t>(view.stride()) * view.height()) == 0);
    // drawn over the panel while the pointer is on the timeline
    const detail::panel::Layout l = f.layout();
    const PointF on{l.track.x + l.track.w * 0.8, l.track.cy()};
    f.box.processMouseMove({on, MouseButton::None, Modifiers::None});
    f.settle();
    const Image with = f.box.renderToImage();
    const int y = static_cast<int>(l.panel.y - 40);
    const int x = static_cast<int>(on.x);
    f.box.controlPanel.hoverPreview = false;
    const Image without = f.box.renderToImage();
    CHECK(std::memcmp(f.pixel(with, {static_cast<double>(x), static_cast<double>(y)}),
                      f.pixel(without, {static_cast<double>(x), static_cast<double>(y)}), 4) != 0);
    f.box.controlPanel.hoverPreviewWidth = 5000; // clamped
    CHECK_EQ(f.box.controlPanel.hoverPreviewWidth.get(), 480.0);
}

TEST_CASE("panel: hover preview applies the layer's adjustments (like the view), again after a change") {
    Fixture f;
    const Size doc = f.box.contentSize();
    Layer& layer = f.box.layers[0];
    layer.adjustments.brightness = 0.4;
    layer.adjustments.sharpen = 1.0;
    detail::BoxImpl& d = detail::BoxAccess::impl(f.box);
    auto viewAt = [&](double t, double brightness, bool enabled = true) {
        LoupeMediaBox other;
        other.zoom.fitOnLoad = false;
        other.setViewportSize(doc);
        Layer& o = other.layers.add();
        REQUIRE(o.load(kData + kGif));
        o.adjustments.brightness = brightness;
        o.adjustments.sharpen = 1.0;
        o.adjustments.enabled = enabled;
        other.controlPanel.currentTime = t;
        return other.renderToImage();
    };
    auto same = [](const Image& a, const Image* b) {
        return b && a.size() == b->size() && std::memcmp(a.data(), b->data(), static_cast<std::size_t>(a.stride()) * a.height()) == 0;
    };
    CHECK(same(viewAt(0.5, 0.4), d.hoverPreviewPicture(0.5, doc.width)));
    layer.adjustments.brightness = -0.3; // a change: made again
    CHECK(same(viewAt(0.5, -0.3), d.hoverPreviewPicture(0.5, doc.width)));
    layer.adjustments.enabled = false; // switched off: the plain frame
    CHECK(same(viewAt(0.5, -0.3, false), d.hoverPreviewPicture(0.5, doc.width)));
}
