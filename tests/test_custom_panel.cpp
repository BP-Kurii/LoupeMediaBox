// IControlPanel: a control panel of the host's own, drawn and driven by the core
// (lmb/control_panel_view.h), and lmb::Painter.

#include <string>
#include <vector>

#include "box_impl.h"
#include "lmb/control_panel_view.h"
#include "lmb/loupe_media_box.h"
#include "lmb/painter.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

// a 40 px bar at the bottom: a click toggles play, Tab focuses its one button
struct BarPanel : IControlPanel {
    LoupeMediaBox* box = nullptr;
    std::vector<std::string> log;
    bool focus = false;
    int renders = 0;
    double lastNow = 0;
    void attach(LoupeMediaBox& b) override {
        box = &b;
        log.push_back("attach");
    }
    void detach() override {
        log.push_back("detach");
        box = nullptr;
    }
    bool available() const override { return box && box->controlPanel.duration() > 0; }
    bool shown() const override { return available(); }
    RectF area() const override {
        const Size v = box ? box->viewportSize() : Size{};
        return {0, v.height - 40.0, static_cast<double>(v.width), 40.0};
    }
    void render(const RenderTarget& t) override {
        ++renders;
        const RectF a = area();
        Painter p(t);
        p.fill(VectorPath().addRect(a), Color::fromRgb(200, 0, 0));
    }
    bool mousePress(const MouseEvent& e) override {
        if (!area().contains(e.position))
            return false;
        box->controlPanel.togglePlay(); // through the public API
        return true;
    }
    bool key(const KeyEvent& e, bool apply) override {
        if (e.key == Key::Tab && !focus) {
            if (apply)
                focus = true;
            return true;
        }
        if (e.key == Key::Tab) { // out again
            if (apply)
                focus = false;
            return false;
        }
        return false;
    }
    bool hasFocus() const override { return focus; }
    void update(double now) override { lastNow = now; }
    void settingsChanged() override { log.push_back("settings"); }
};
} // namespace

TEST_CASE("custom panel: drawn, gets the mouse and keys first, replaces the built-in one, comes back") {
    LoupeMediaBox box;
    box.setViewportSize({400, 300});
    REQUIRE(box.layers.add().load(kData + "/gif/anim_keep.gif")); // media: a panel is wanted
    auto bar = std::make_shared<BarPanel>();
    box.controlPanel.setImplementation(bar);
    CHECK(box.controlPanel.implementation() == bar);
    CHECK(&box.controlPanel.current() == bar.get());
    CHECK(bar->log.front() == "attach");
    CHECK(box.controlPanel.isShown());
    // drawn on top (the built-in one isn't)
    const Image img = box.renderToImage();
    CHECK(img.pixelColor(200, 280) == Color::fromRgb(200, 0, 0));
    CHECK(bar->renders > 0);
    // a click in it: its action, no panning
    CHECK(!box.controlPanel.isPlaying());
    CHECK(box.processMousePress({{100, 290}, MouseButton::Left, Modifiers::None}));
    box.processMouseRelease({{100, 290}, MouseButton::Left, Modifiers::None});
    CHECK(box.controlPanel.isPlaying());
    box.controlPanel.pause();
    // keys: Tab into it, Tab out of it (no dock toggle), hotkeys otherwise
    box.docks.left.enabled = true;
    CHECK(box.processKeyPress({Key::Tab, Modifiers::None}));
    CHECK(bar->focus);
    CHECK(!box.processKeyPress({Key::Tab, Modifiers::None})); // leaves it: the adapter moves the focus
    CHECK(!box.docks.allHidden.get());
    // ticks reach it with the box's clock
    box.tick();
    CHECK(bar->lastNow > 0);
    // settings changes are passed on
    box.controlPanel.allowSeek = false;
    CHECK(bar->log.back() == "settings");
    // the minimap goes above it
    box.minimap.visible = true;
    box.zoom.zoomTo(4.0);
    const auto m = detail::BoxAccess::impl(box).minimapLayout();
    CHECK(m.frame.y + m.frame.height <= 260.0);
    // back to the built-in one
    box.controlPanel.setImplementation(nullptr);
    CHECK(bar->log.back() == "detach");
    CHECK(box.controlPanel.implementation() == nullptr);
    CHECK(box.renderToImage().pixelColor(200, 280) != Color::fromRgb(200, 0, 0));
}

TEST_CASE("custom panel: detached when the box goes away") {
    auto bar = std::make_shared<BarPanel>();
    {
        LoupeMediaBox box;
        box.controlPanel.setImplementation(bar);
    }
    CHECK(bar->log.back() == "detach");
    CHECK(bar->box == nullptr);
}

TEST_CASE("painter: fills, gradients, strokes and text on a render target") {
    Image img(40, 20);
    RenderTarget t{img.data(), 40, 20, img.stride()};
    {
        Painter p(t);
        p.fill(VectorPath().addRect({0, 0, 10, 10}), Color::fromRgb(0, 0, 255));
        p.fillGradient(VectorPath().addRect({10, 0, 10, 20}), Color::fromRgb(255, 255, 255), Color::fromRgb(0, 0, 0), 0, 20);
        p.stroke(VectorPath().moveTo(22, 10).lineTo(38, 10), 2.0, Color::fromRgb(0, 255, 0));
        CHECK(Painter::textWidth("12:34", 12) > 0);
        p.text("12", 0, 19, 9, Color::fromRgb(255, 255, 0));
    }
    CHECK(img.pixelColor(5, 5) == Color::fromRgb(0, 0, 255));
    CHECK(img.pixelColor(15, 1).r > img.pixelColor(15, 18).r); // top bright, bottom dark
    CHECK(img.pixelColor(30, 10).g > 100);
    // half alpha, origin shifted
    Image half(10, 10);
    RenderTarget h{half.data(), 10, 10, half.stride()};
    Painter(h, 0.5, 100, 100).fill(VectorPath().addRect({100, 100, 10, 10}), Color::fromRgb(255, 0, 0));
    CHECK(std::abs(half.pixelColor(5, 5).a - 128) <= 1);
}
