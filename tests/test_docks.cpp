#include <string>
#include <vector>

#include "box_impl.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::solidImage;

namespace {
struct Fixture {
    LoupeMediaBox box;
    double now = 100.0;
    Fixture() {
        detail::BoxAccess::impl(box).clock = [this] { return now; };
        box.zoom.fitOnLoad = false;
        box.setViewportSize({800, 600});
        box.layers.add().setImage(solidImage(400, 300, Color::fromRgb(9, 9, 9)));
    }
    void move(double x, double y) { box.processMouseMove({{x, y}, MouseButton::None, Modifiers::None}); }
    // time passes in ticks of 20 ms
    void wait(double seconds) {
        for (double t = 0; t < seconds - 1e-9; t += 0.02) {
            now += 0.02;
            box.tick();
        }
    }
};
bool same(RectF a, RectF b) { return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9 && a.width == b.width && a.height == b.height; }
} // namespace

TEST_CASE("docks: defaults, nothing shown without content") {
    Fixture f;
    Dock& l = f.box.docks.left;
    CHECK(!l.enabled);
    CHECK(l.mode == DockMode::AutoReveal);
    CHECK(l.role == DockRole::Tools);
    CHECK_EQ(l.size.get(), 240.0);
    CHECK(l.side() == DockSide::Left);
    CHECK(&f.box.docks[DockSide::Right] == &f.box.docks.right);
    f.move(2, 300); // at the edge, but no content
    f.wait(0.3);
    CHECK(!l.isShown());
    CHECK(l.geometry().isEmpty());
    CHECK(same(f.box.docks.freeArea(), {0, 0, 800, 600}));
}

TEST_CASE("docks: AutoReveal slides in at the edge and out after the cursor left") {
    Fixture f;
    Dock& l = f.box.docks.left;
    std::vector<std::string> log;
    f.box.onBeforeDockShow.connect([&](DockSide s, Cancelable&) { log.push_back("before " + std::to_string(static_cast<int>(s))); });
    f.box.onDockVisibilityChange.connect([&](DockSide, bool v) { log.push_back(v ? "shown" : "hidden"); });
    int geometryEvents = 0;
    f.box.onDockGeometryChange.connect([&](DockSide) { ++geometryEvents; });
    l.enabled = true;
    f.move(400, 300); // in the middle: nothing
    f.wait(0.1);
    CHECK(!l.isShown());
    f.move(3, 300); // the edge (8 px zone)
    CHECK(l.isShown());
    CHECK(f.box.needsTick());
    f.wait(0.2); // slid in (0.15 s)
    CHECK_EQ(l.progress(), 1.0);
    CHECK(same(l.geometry(), {0, 0, 240, 600}));
    CHECK(geometryEvents > 2); // it moved while sliding
    f.move(100, 300); // on the area itself: stays
    f.wait(1.0);
    CHECK_EQ(l.progress(), 1.0);
    f.move(500, 300); // left it: hidden after the delay (0.6 s)
    f.wait(0.4);
    CHECK_EQ(l.progress(), 1.0);
    f.wait(0.5);
    CHECK(!l.isShown());
    CHECK(!f.box.needsTick());
    CHECK(log == (std::vector<std::string>{"before 0", "shown", "hidden"}));
    // the other edges
    f.box.docks.right.enabled = true;
    f.move(797, 10);
    f.wait(0.2);
    CHECK(same(f.box.docks.right.geometry(), {560, 0, 240, 600}));
    f.box.docks.top.enabled = true;
    f.box.docks.top.size = 50;
    f.move(400, 1);
    f.wait(0.2);
    CHECK(same(f.box.docks.top.geometry(), {0, 0, 800, 50}));
}

TEST_CASE("docks: the content keeps it open (pointer, keyboard focus); the box leaving starts the delay") {
    Fixture f;
    Dock& r = f.box.docks.right;
    r.enabled = true;
    f.move(799, 300);
    f.wait(0.2);
    // the pointer goes into the native content: the box gets a leave, the adapter reports the hover
    f.box.processMouseLeave();
    f.box.processDockHover(DockSide::Right, true);
    f.wait(2.0);
    CHECK_EQ(r.progress(), 1.0);
    f.box.processDockHover(DockSide::Right, false); // out of the content (and the box)
    f.wait(1.0);
    CHECK(!r.isShown());
    // keyboard focus in the content keeps it shown
    f.box.processDockFocus(DockSide::Right, true);
    f.wait(0.3);
    CHECK_EQ(r.progress(), 1.0);
    f.box.processDockFocus(DockSide::Right, false);
    f.wait(1.0);
    CHECK(!r.isShown());
}

TEST_CASE("docks: Hidden only through show/hide/toggle; onBeforeDockShow can cancel") {
    Fixture f;
    Dock& t = f.box.docks.top;
    t.enabled = true;
    t.mode = DockMode::Hidden;
    f.move(400, 0);
    f.wait(0.3);
    CHECK(!t.isShown());
    t.show();
    f.wait(0.3);
    CHECK_EQ(t.progress(), 1.0);
    f.move(400, 400);
    f.wait(2.0);
    CHECK_EQ(t.progress(), 1.0); // shown until hide()
    t.toggle();
    f.wait(0.3);
    CHECK(!t.isShown());
    bool veto = true;
    f.box.onBeforeDockShow.connect([&](DockSide, Cancelable& c) {
        if (veto)
            c.cancel();
    });
    t.show();
    f.wait(0.3);
    CHECK(!t.isShown());
    veto = false;
    t.show();
    f.wait(0.3);
    CHECK(t.isShown());
    f.box.docks.hideAll();
    f.wait(0.3);
    CHECK(!t.isShown());
    t.slideTime = 0; // at once
    t.show();
    CHECK_EQ(t.progress(), 1.0);
}

TEST_CASE("docks: pinned areas take room from the image (fit, centering, panel, minimap)") {
    Fixture f;
    Dock& l = f.box.docks.left;
    l.enabled = true;
    l.size = 200;
    f.box.zoom.zoomFit(); // 400x300 into 800x600: factor 2, centered
    CHECK_EQ(f.box.zoom.factor.get(), 2.0);
    l.mode = DockMode::Pinned;
    CHECK_EQ(l.progress(), 1.0); // pinned: at once
    CHECK(same(f.box.docks.freeArea(), {200, 0, 600, 600}));
    // the image kept its spot in the middle of the free area: moved right by half the pin
    CHECK_EQ(f.box.zoom.offsetX.get(), 0.0 + 100.0);
    f.box.zoom.zoomFit(); // into the free area: 600x600 -> factor 1.5
    CHECK_EQ(f.box.zoom.factor.get(), 1.5);
    CHECK_EQ(f.box.zoom.offsetX.get(), 200.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), (600 - 300 * 1.5) / 2);
    // top/bottom areas lie between pinned left/right ones
    Dock& b = f.box.docks.bottom;
    b.enabled = true;
    b.size = 60;
    b.show();
    f.wait(0.2);
    CHECK(same(b.geometry(), {200, 540, 600, 60}));
    // the minimap stays in the free area
    f.box.zoom.zoomTo(4.0);
    f.box.showMinimap();
    f.box.minimap.corner = MinimapCorner::TopLeft;
    const auto ml = detail::BoxAccess::impl(f.box).minimapLayout();
    REQUIRE(ml.shown);
    CHECK(ml.frame.x >= 200);
    // unpinned: back
    l.mode = DockMode::AutoReveal;
    CHECK(same(f.box.docks.freeArea(), {0, 0, 800, 600}));
    // a pin that leaves no room is ignored
    l.mode = DockMode::Pinned;
    l.size = 900;
    CHECK(same(f.box.docks.freeArea(), {0, 0, 800, 600}));
}

TEST_CASE("docks: an area with the ControlPanel role follows the panel's rules, the built-in panel steps back") {
    Fixture f;
    REQUIRE(f.box.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    f.wait(0.5);
    CHECK(f.box.controlPanel.isShown()); // the built-in panel
    f.box.controlPanel.repeat = true; // (the animation is short)
    Dock& b = f.box.docks.bottom;
    b.enabled = true;
    b.role = DockRole::ControlPanel;
    b.size = 80;
    f.wait(0.5);
    CHECK(!f.box.controlPanel.isShown()); // stepped back
    CHECK_EQ(b.progress(), 1.0);          // paused with media: shown
    CHECK(same(b.geometry(), {0, 520, 800, 80}));
    f.box.controlPanel.play();
    f.move(400, 300);
    f.wait(1.0);
    CHECK_EQ(b.progress(), 1.0); // moved lately
    f.wait(2.5);                 // autoHideDelay 2 s
    CHECK(!b.isShown());
    f.move(410, 300);
    f.wait(0.3);
    CHECK_EQ(b.progress(), 1.0);
    f.box.processDockHover(DockSide::Bottom, true); // resting on it keeps it
    f.wait(3.0);
    CHECK_EQ(b.progress(), 1.0);
    f.box.controlPanel.pause();
    b.enabled = false; // the built-in panel comes back
    f.wait(0.5);
    CHECK(f.box.controlPanel.isShown());
    CHECK(!b.isShown());
}

TEST_CASE("docks: sizes are logical pixels") {
    Fixture f;
    f.box.setDevicePixelRatio(2.0);
    Dock& l = f.box.docks.left;
    l.enabled = true;
    l.size = 100;
    l.mode = DockMode::Pinned;
    CHECK(same(l.geometry(), {0, 0, 200, 600}));
    CHECK(same(f.box.docks.freeArea(), {200, 0, 600, 600}));
}

TEST_CASE("docks: allHidden / Tab puts every area away, the pinned ones too, and brings them back") {
    Fixture f;
    Dock& l = f.box.docks.left;
    Dock& b = f.box.docks.bottom;
    l.enabled = true;
    l.mode = DockMode::Pinned;
    b.enabled = true;
    f.wait(0.3);
    REQUIRE(l.isShown());
    CHECK(same(f.box.docks.freeArea(), {240, 0, 560, 600}));
    std::vector<bool> shown;
    f.box.onDockVisibilityChange.connect([&](DockSide s, bool v) {
        if (s == DockSide::Left)
            shown.push_back(v);
    });
    // the hotkey (Tab, like Photoshop)
    CHECK(f.box.processKeyPress({Key::Tab, Modifiers::None}));
    CHECK(f.box.docks.allHidden.get());
    f.wait(0.3);
    CHECK(!l.isShown());
    CHECK(same(f.box.docks.freeArea(), {0, 0, 800, 600})); // the image gets the whole viewport
    f.move(2, 300);    // no auto reveal either
    f.move(400, 598);
    f.wait(0.3);
    CHECK(!b.isShown());
    b.show();          // (nor an explicit show while hidden)
    f.wait(0.3);
    CHECK(!b.isShown());
    f.box.docks.toggleAll(); // back
    f.wait(0.3);
    CHECK(l.isShown());
    CHECK(same(f.box.docks.freeArea(), {240, 0, 560, 600}));
    CHECK(shown == (std::vector<bool>{false, true}));
}

TEST_CASE("docks: Tab only toggles with an area, and never when it leaves the focused panel") {
    Fixture f;
    // no dock content: Tab is not taken (the adapter moves the focus on)
    CHECK(!f.box.wantsKey({Key::Tab, Modifiers::None}));
    CHECK(!f.box.processKeyPress({Key::Tab, Modifiers::None}));
    f.box.docks.right.enabled = true;
    CHECK(f.box.wantsKey({Key::Tab, Modifiers::None}));
    // rebindable (Tab leaving the focused panel: test_panel.cpp)
    f.box.hotkeys.toggleDocks = Shortcut(KeyCombo{Key::F2, Modifiers::None}); // rebindable
    CHECK(!f.box.processKeyPress({Key::Tab, Modifiers::None}));
    CHECK(f.box.processKeyPress({Key::F2, Modifiers::None}));
    CHECK(f.box.docks.allHidden.get());
    CHECK(std::string(hotkeyActionName(HotkeyAction::ToggleDocks)) == "toggleDocks");
}
