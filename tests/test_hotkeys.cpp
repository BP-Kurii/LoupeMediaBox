#include <string>
#include <vector>

#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::BoxFixture;
using testutil::solidImage;

namespace {
KeyEvent key(Key k, Modifiers m = Modifiers::None, bool repeat = false) { return {k, m, repeat}; }

struct Media {
    LoupeMediaBox box;
    Media() {
        box.setViewportSize({640, 400});
        box.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif");
    }
};
} // namespace

TEST_CASE("hotkeys: defaults without conflicts, the spec's assignment syntax") {
    LoupeMediaBox box;
    Hotkeys& h = box.hotkeys;
    CHECK(h.enabled);
    CHECK(h.playPause.get().contains(Key::Space));
    CHECK(h.actionFor(Key::Space) == HotkeyAction::PlayPause);
    CHECK(h.actionFor(Key::Up | Modifiers::Ctrl) == HotkeyAction::PanUp);
    CHECK(h.actionFor(Key::Up) == HotkeyAction::VolumeUp);
    CHECK(h.actionFor(Key::Q) == HotkeyAction::Count);
    CHECK(h.conflicts().empty());
    h.zoomIn = Key::Plus | Modifiers::Ctrl;
    CHECK(h.zoomIn.get().combos().size() == 1 && h.zoomIn.get().combos()[0] == (Key::Plus | Modifiers::Ctrl));
    h.toggleFullscreen = {Key::F, Key::F11, Key::F}; // duplicates are dropped
    CHECK_EQ(h.toggleFullscreen.get().combos().size(), std::size_t{2});
    h.panUp = Shortcut();
    CHECK(h.panUp.get().isEmpty());
    CHECK(h.shortcut(HotkeyAction::ZoomIn) == h.zoomIn.get());
    h.setShortcut(HotkeyAction::ZoomFill, Key::Digit9);
    CHECK(h.actionFor(Key::Digit9) == HotkeyAction::ZoomFill);
    h.clear();
    CHECK(h.actionFor(Key::Space) == HotkeyAction::Count);
    h.resetToDefaults();
    CHECK(h.actionFor(Key::Space) == HotkeyAction::PlayPause);
    CHECK(std::string(hotkeyActionName(HotkeyAction::GoToEnd)) == "goToEnd");
    CHECK(std::string(hotkeyActionName(HotkeyAction::Count)).empty());
}

TEST_CASE("hotkeys: zoom and pan keys, exact modifiers, unusable keys are passed on") {
    BoxFixture f(solidImage(100, 80, Color::fromRgb(1, 2, 3)));
    LoupeMediaBox& b = f.box;
    CHECK(b.processKeyPress(key(Key::Plus)));
    CHECK_NEAR(b.zoom.factor.get(), 1.25, 1e-12);
    CHECK(!b.processKeyPress(key(Key::Plus, Modifiers::Shift))); // other modifiers: no match
    CHECK(b.processKeyPress(key(Key::Minus, Modifiers::None, true))); // zoom repeats
    CHECK_NEAR(b.zoom.factor.get(), 1.0, 1e-12);
    const double y = b.zoom.offsetY;
    CHECK(b.processKeyPress(key(Key::Up, Modifiers::Ctrl)));
    CHECK_NEAR(b.zoom.offsetY.get(), y + 50, 1e-12); // the part above comes into view
    b.hotkeys.panStep = 20;
    CHECK(b.processKeyPress(key(Key::Right, Modifiers::Ctrl)));
    CHECK(b.processKeyPress(key(Key::Digit0)));
    CHECK_NEAR(b.zoom.factor.get(), 1.25, 1e-12); // fit: 100x80 into 200x100
    // no media: playback keys are not used (the adapter passes them on)
    CHECK(!b.wantsKey(key(Key::Space)));
    CHECK(!b.processKeyPress(key(Key::Space)));
    CHECK(!b.processKeyPress(key(Key::Right)));
    CHECK(b.wantsKey(key(Key::Plus)));
    // minimap
    CHECK(b.processKeyPress(key(Key::N)));
    CHECK(b.minimap.visible);
    // disabled
    b.hotkeys.enabled = false;
    CHECK(!b.processKeyPress(key(Key::Plus)));
    CHECK(!b.wantsKey(key(Key::Plus)));
}

TEST_CASE("hotkeys: playback, seeking, volume; held keys") {
    Media m;
    LoupeMediaBox& b = m.box;
    ControlPanel& cp = b.controlPanel;
    REQUIRE(cp.duration() > 0.5);
    CHECK(b.processKeyPress(key(Key::Space)));
    CHECK(cp.isPlaying());
    CHECK(b.processKeyPress(key(Key::Space, Modifiers::None, true))); // held: used, but no second toggle
    CHECK(cp.isPlaying());
    CHECK(b.processKeyPress(key(Key::Space)));
    CHECK(!cp.isPlaying());
    b.hotkeys.seekStep = 0.25;
    CHECK(b.processKeyPress(key(Key::Right)));
    CHECK(b.processKeyPress(key(Key::Right, Modifiers::None, true))); // seeking repeats
    CHECK_NEAR(cp.currentTime.get(), 0.5, 1e-9);
    CHECK(b.processKeyPress(key(Key::Left)));
    CHECK_NEAR(cp.currentTime.get(), 0.25, 1e-9);
    CHECK(b.processKeyPress(key(Key::End)));
    CHECK_NEAR(cp.currentTime.get(), cp.duration(), 1e-9);
    CHECK(b.processKeyPress(key(Key::Right))); // clamped
    CHECK_NEAR(cp.currentTime.get(), cp.duration(), 1e-9);
    CHECK(b.processKeyPress(key(Key::Home)));
    CHECK_EQ(cp.currentTime.get(), 0.0);
    CHECK(b.processKeyPress(key(Key::Period)));
    CHECK(cp.currentTime.get() > 0.0);
    CHECK(b.processKeyPress(key(Key::Down)));
    CHECK_NEAR(cp.volume.get(), 95.0, 1e-9);
    CHECK(b.processKeyPress(key(Key::Up)));
    CHECK(b.processKeyPress(key(Key::Up)));
    CHECK_NEAR(cp.volume.get(), 100.0, 1e-9); // clamped
    CHECK(b.processKeyPress(key(Key::M)));
    CHECK(cp.muted);
    CHECK(b.processKeyPress(key(Key::MediaPlayPause)));
    CHECK(cp.isPlaying());
    cp.pause();
}

TEST_CASE("hotkeys: onBeforeHotkey can cancel, onHotkey reports, trigger() runs an action") {
    BoxFixture f(solidImage(100, 80, Color::fromRgb(1, 2, 3)));
    std::vector<HotkeyAction> done;
    bool veto = false;
    f.box.onBeforeHotkey.connect([&](HotkeyAction, Cancelable& c) {
        if (veto)
            c.cancel();
    });
    f.box.onHotkey.connect([&](HotkeyAction a) { done.push_back(a); });
    CHECK(f.box.processKeyPress(key(Key::Plus)));
    veto = true;
    CHECK(f.box.processKeyPress(key(Key::Plus))); // the key is still used
    CHECK_NEAR(f.box.zoom.factor.get(), 1.25, 1e-12);
    CHECK(!f.box.hotkeys.trigger(HotkeyAction::ZoomOut));
    veto = false;
    CHECK(f.box.hotkeys.trigger(HotkeyAction::ZoomOut));
    CHECK(!f.box.hotkeys.trigger(HotkeyAction::PlayPause)); // no media
    CHECK(done == (std::vector<HotkeyAction>{HotkeyAction::ZoomIn, HotkeyAction::ZoomOut}));
}

TEST_CASE("hotkeys: conflicts are reported, the first action wins") {
    LoupeMediaBox box;
    box.hotkeys.zoomIn = {Key::Plus, Key::Space};
    const auto c = box.hotkeys.conflicts();
    REQUIRE(c.size() == 1);
    CHECK(c[0].first == KeyCombo(Key::Space));
    CHECK(c[0].second == (std::vector<HotkeyAction>{HotkeyAction::ZoomIn, HotkeyAction::PlayPause}));
    CHECK(box.hotkeys.actionFor(Key::Space) == HotkeyAction::ZoomIn);
}

TEST_CASE("hotkeys: fullscreen keys, Escape always leaves unless taken") {
    BoxFixture f(solidImage(100, 80, Color::fromRgb(1, 2, 3)));
    LoupeMediaBox& b = f.box;
    CHECK(!b.processKeyPress(key(Key::Escape))); // not fullscreen: not used
    CHECK(b.processKeyPress(key(Key::F)));
    CHECK(b.fullscreen);
    CHECK(b.processKeyPress(key(Key::Escape)));
    CHECK(!b.fullscreen);
    CHECK(b.processKeyPress(key(Key::F11)));
    b.hotkeys.exitFullscreen = Shortcut(); // unbound: Escape still leaves
    CHECK(b.processKeyPress(key(Key::Escape)));
    CHECK(!b.fullscreen);
    b.hotkeys.enabled = false; // disabled: Escape still leaves, F doesn't enter
    CHECK(!b.processKeyPress(key(Key::F)));
    b.fullscreen = true;
    CHECK(b.processKeyPress(key(Key::Escape)));
    CHECK(!b.fullscreen);
    b.hotkeys.enabled = true;
    b.hotkeys.zoomFit = Key::Escape; // taken by another action
    b.fullscreen = true;
    b.zoom.zoomTo(3.0);
    CHECK(b.processKeyPress(key(Key::Escape)));
    CHECK(b.fullscreen);
    CHECK_NEAR(b.zoom.factor.get(), 1.25, 1e-12);
    b.allowFullscreen = false; // the hotkey respects allowFullscreen (leaving still works)
    CHECK(b.processKeyPress(key(Key::F)));
    CHECK(!b.fullscreen);
    CHECK(!b.processKeyPress(key(Key::F)));
    CHECK(!b.fullscreen);
}

TEST_CASE("hotkeys: time ranges with I / O, Page Up / Down, Delete") {
    Media m;
    ControlPanel& cp = m.box.controlPanel;
    CHECK(!m.box.processKeyPress(key(Key::PageDown))); // no ranges yet: not taken
    cp.currentTime = 0.1;
    CHECK(m.box.processKeyPress(key(Key::I)));
    cp.currentTime = 0.2;
    CHECK(m.box.processKeyPress(key(Key::O)));
    REQUIRE(cp.timeRangeCount() == 1u);
    CHECK(cp.timeRange(0).start == 0.1 && cp.timeRange(0).end == 0.2);
    cp.selectedTimeRange = -1;
    cp.currentTime = 0.0;
    CHECK(m.box.processKeyPress(key(Key::PageDown)));
    CHECK_EQ(cp.selectedTimeRange.get(), 0);
    CHECK(std::abs(cp.currentTime - 0.1) < 1e-9);
    CHECK(m.box.processKeyPress(key(Key::Delete)));
    CHECK_EQ(cp.timeRangeCount(), 0u);
    CHECK(m.box.hotkeys.conflicts().empty());
}
