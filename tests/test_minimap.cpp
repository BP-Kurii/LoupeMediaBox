#include <cmath>
#include <string>

#include "box_impl.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::solidImage;

namespace {
// 400x200 image in a 200x100 view: fit = 0.5 (whole image visible)
struct Fixture {
    LoupeMediaBox box;
    Fixture() {
        box.setViewportSize({200, 100});
        box.layers.add().setImage(solidImage(400, 200, Color::fromRgb(30, 90, 200)));
        box.minimap.size = 80; // picture 80x40
    }
    detail::BoxImpl::MinimapLayout layout() { return detail::BoxAccess::impl(box).minimapLayout(); }
    PointF center() const { return box.zoom.widgetToImage({100, 50}); }
};
MouseEvent mouse(double x, double y, MouseButton b = MouseButton::Left) { return {{x, y}, b, Modifiers::None}; }
} // namespace

TEST_CASE("minimap: hidden by default, shown when asked and something is out of view") {
    Fixture f;
    CHECK(!f.box.minimap.visible);
    CHECK(!f.box.minimap.isShown());
    int events = 0;
    bool last = false;
    f.box.onMinimapVisibilityChange.connect([&](bool v) { ++events, last = v; });
    f.box.showMinimap();
    CHECK(f.box.minimap.visible);
    CHECK(events == 1 && last);
    CHECK(!f.box.minimap.isShown()); // fit: the whole image is in view (auto hide)
    f.box.zoom.zoomTo(1.0);
    CHECK(f.box.minimap.isShown());
    f.box.zoom.zoomFit();
    f.box.minimap.autoHide = false;
    CHECK(f.box.minimap.isShown());
    f.box.toggleMinimap();
    CHECK(!f.box.minimap.visible && events == 2 && !last);
    f.box.hideMinimap(); // unchanged: no event
    CHECK_EQ(events, 2);
    // nothing to show without content
    LoupeMediaBox empty;
    empty.setViewportSize({200, 100});
    empty.showMinimap();
    empty.minimap.autoHide = false;
    CHECK(!empty.minimap.isShown());
}

TEST_CASE("minimap: placed in the chosen corner, above the control panel") {
    Fixture f;
    f.box.showMinimap();
    f.box.minimap.autoHide = false;
    auto l = f.layout();
    REQUIRE(l.shown);
    CHECK_NEAR(l.map.width, 80.0, 1e-9);
    CHECK_NEAR(l.map.height, 40.0, 1e-9);
    CHECK_NEAR(l.frame.right(), 200.0 - 10.0, 1e-9); // TopRight, 10 px margin
    CHECK_NEAR(l.frame.y, 10.0, 1e-9);
    f.box.minimap.corner = MinimapCorner::BottomLeft;
    l = f.layout();
    CHECK_NEAR(l.frame.x, 10.0, 1e-9);
    CHECK_NEAR(l.frame.bottom(), 100.0 - 10.0, 1e-9);
    f.box.minimap.size = 500; // no room
    CHECK(!f.box.minimap.isShown());

    // with media the panel takes the bottom: the minimap stays above it
    LoupeMediaBox m;
    m.setViewportSize({640, 400});
    REQUIRE(m.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    m.showMinimap();
    m.minimap.autoHide = false;
    m.minimap.corner = MinimapCorner::BottomRight;
    const auto ml = detail::BoxAccess::impl(m).minimapLayout();
    REQUIRE(ml.shown);
    CHECK(ml.frame.bottom() <= 400 - 8 - 68 - 10 + 1e-9); // panel: 68 high, 8 margin
}

TEST_CASE("minimap: a click jumps there, dragging keeps moving, the click doesn't pan") {
    Fixture f;
    f.box.showMinimap();
    f.box.zoom.zoomTo(1.0); // 200x100 of 400x200 visible
    const auto l = f.layout();
    REQUIRE(l.shown);
    // the picture's point (20, 10) = image (100, 50)
    CHECK(f.box.processMousePress(mouse(l.map.x + 20, l.map.y + 10)));
    CHECK_NEAR(f.center().x, 100.0, 1e-9);
    CHECK_NEAR(f.center().y, 50.0, 1e-9);
    const auto l2 = f.layout(); // (the frame doesn't move with the view)
    CHECK(f.box.processMouseMove(mouse(l2.map.x + 60, l2.map.y + 30, MouseButton::None)));
    CHECK_NEAR(f.center().x, 300.0, 1e-9);
    CHECK_NEAR(f.center().y, 150.0, 1e-9);
    CHECK(f.box.processMouseMove(mouse(l2.map.x + 500, l2.map.y - 300, MouseButton::None))); // clamped to the picture
    CHECK_NEAR(f.center().x, 400.0, 1e-9);
    CHECK_NEAR(f.center().y, 0.0, 1e-9);
    CHECK(f.box.processMouseRelease(mouse(0, 0)));
    CHECK(!f.box.processMouseMove(mouse(10, 10, MouseButton::None))); // no drag any more
    // clickToJump off: the click is still used (no pan below the minimap), the view stays
    f.box.minimap.clickToJump = false;
    const PointF before = f.center();
    CHECK(f.box.processMousePress(mouse(l2.map.x + 5, l2.map.y + 5)));
    f.box.processMouseRelease(mouse(l2.map.x + 5, l2.map.y + 5));
    CHECK_NEAR(f.center().x, before.x, 1e-9);
    // beside the minimap: a normal pan
    CHECK(f.box.processMousePress(mouse(20, 80)));
    f.box.processMouseMove(mouse(30, 80, MouseButton::None));
    f.box.processMouseRelease(mouse(30, 80));
    CHECK_NEAR(f.center().x, before.x - 10, 1e-9);
}

TEST_CASE("minimap: the zoom slider zooms between fit and 16x") {
    Fixture f;
    f.box.showMinimap();
    f.box.minimap.autoHide = false;
    f.box.minimap.zoomSlider = true;
    auto l = f.layout();
    REQUIRE(l.slider.width > 0);
    CHECK(f.box.processMousePress(mouse(l.slider.x, l.slider.y + 5)));
    CHECK_NEAR(f.box.zoom.factor.get(), 0.5, 1e-9); // fit
    CHECK(f.box.processMouseMove(mouse(l.slider.right(), l.slider.y + 5, MouseButton::None)));
    CHECK_NEAR(f.box.zoom.factor.get(), 8.0, 1e-9);
    CHECK(f.box.processMouseMove(mouse(l.slider.x + l.slider.width / 2, l.slider.y + 5, MouseButton::None)));
    CHECK_NEAR(f.box.zoom.factor.get(), 2.0, 1e-9); // logarithmic: halfway = 4x fit
    f.box.processMouseRelease(mouse(0, 0));
    CHECK_NEAR(detail::BoxAccess::impl(f.box).sliderPosition(), 0.5, 1e-9);
}

TEST_CASE("minimap: drawn into the view, its picture rendered only when the layers change") {
    Fixture f;
    const Image plain = f.box.renderToImage();
    f.box.showMinimap();
    f.box.minimap.autoHide = false;
    f.box.minimap.opacity = 1.0;
    const Image shown = f.box.renderToImage();
    const auto l = f.layout();
    int changed = 0, outside = 0;
    for (int y = 0; y < 100; ++y)
        for (int x = 0; x < 200; ++x)
            if (!(plain.pixelColor(x, y) == shown.pixelColor(x, y)))
                (l.frame.contains({x + 0.5, y + 0.5}) ? changed : outside)++;
    CHECK(changed > 1000);
    CHECK_EQ(outside, 0);
    // a picture pixel inside the visible part shows the image color
    const Color c = shown.pixelColor(static_cast<int>(l.map.x + 40), static_cast<int>(l.map.y + 20));
    CHECK(std::abs(c.b - 200) < 30 && std::abs(c.g - 90) < 30);

    detail::BoxImpl& d = detail::BoxAccess::impl(f.box);
    const std::uint64_t key = d.minimap.pictureKey;
    const std::uint8_t* data = d.minimap.picture.data();
    f.box.zoom.panBy(-30, 0); // a view change: same picture
    f.box.renderToImage();
    CHECK_EQ(d.minimap.pictureKey, key);
    CHECK(d.minimap.picture.data() == data);
    f.box.layers[0].setImage(solidImage(400, 200, Color::fromRgb(200, 30, 30))); // the layers changed
    const Image red = f.box.renderToImage();
    CHECK(d.minimap.pictureKey != key);
    const auto l2 = f.layout();
    const Color r = red.pixelColor(static_cast<int>(l2.map.x + 40), static_cast<int>(l2.map.y + 20));
    CHECK(r.r > 150 && r.b < 80);
    // opacity 0: nothing drawn
    f.box.minimap.opacity = 0.0;
    f.box.hideMinimap();
    const Image hidden = f.box.renderToImage();
    f.box.showMinimap();
    const Image transparent = f.box.renderToImage();
    bool same = true;
    for (int y = 0; y < 100 && same; ++y)
        for (int x = 0; x < 200; ++x)
            if (!(hidden.pixelColor(x, y) == transparent.pixelColor(x, y))) {
                same = false;
                break;
            }
    CHECK(same);
    f.box.minimap.size = -5; // ignored
    CHECK_EQ(f.box.minimap.size.get(), 80.0);
}

TEST_CASE("minimap: shows the current frame of animations and videos") {
    LoupeMediaBox m;
    m.setViewportSize({640, 400});
    REQUIRE(m.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    m.showMinimap();
    m.minimap.autoHide = false;
    detail::BoxImpl& d = detail::BoxAccess::impl(m);
    m.renderToImage();
    const std::uint64_t first = d.minimap.pictureKey;
    m.controlPanel.nextFrame();
    m.renderToImage();
    CHECK(d.minimap.pictureKey != first);
}
