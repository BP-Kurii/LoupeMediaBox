#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::BoxFixture;
using testutil::patternImage;

TEST_CASE("zoom: zoomAt keeps the point under the cursor fixed") {
    BoxFixture f(patternImage(50, 40));
    const PointF cursor{37.0, 21.0};
    const PointF before = f.box.zoom.widgetToImage(cursor);
    f.box.zoom.zoomAt(cursor, 3.0);
    const PointF after = f.box.zoom.widgetToImage(cursor);
    CHECK_NEAR(after.x, before.x, 1e-9);
    CHECK_NEAR(after.y, before.y, 1e-9);
    CHECK_EQ(f.box.zoom.factor.get(), 3.0);
}

TEST_CASE("zoom: mouse wheel zooms toward the cursor, one step per notch") {
    BoxFixture f(patternImage(50, 40));
    const PointF cursor{10.0, 10.0};
    const PointF before = f.box.zoom.widgetToImage(cursor);
    CHECK(f.box.processWheel({cursor, 2.0, Modifiers::None}));
    CHECK_NEAR(f.box.zoom.factor.get(), 1.25 * 1.25, 1e-12);
    const PointF after = f.box.zoom.widgetToImage(cursor);
    CHECK_NEAR(after.x, before.x, 1e-9);
    CHECK_NEAR(after.y, before.y, 1e-9);
    CHECK(f.box.processWheel({cursor, -2.0, Modifiers::None}));
    CHECK_NEAR(f.box.zoom.factor.get(), 1.0, 1e-12);
}

TEST_CASE("zoom: wheel needs exactly the configured modifiers") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.wheelModifiers = Modifiers::Ctrl | Modifiers::Alt;
    CHECK(!f.box.processWheel({{5, 5}, 1.0, Modifiers::None}));
    CHECK(!f.box.processWheel({{5, 5}, 1.0, Modifiers::Ctrl}));
    CHECK(!f.box.processWheel({{5, 5}, 1.0, Modifiers::Ctrl | Modifiers::Alt | Modifiers::Shift}));
    CHECK_EQ(f.box.zoom.factor.get(), 1.0);
    CHECK(f.box.processWheel({{5, 5}, 1.0, Modifiers::Ctrl | Modifiers::Alt}));
    CHECK_EQ(f.box.zoom.factor.get(), 1.25);
    // AltGr is its own key, not Ctrl+Alt
    f.box.zoom.wheelModifiers = Modifiers::AltGr;
    CHECK(!f.box.processWheel({{5, 5}, 1.0, Modifiers::Ctrl | Modifiers::Alt}));
    CHECK(f.box.processWheel({{5, 5}, 1.0, Modifiers::AltGr}));
}

TEST_CASE("zoom: zoom mode zooms without the modifiers") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.wheelModifiers = Modifiers::Ctrl;
    f.box.zoom.enterZoomMode();
    CHECK(f.box.zoom.zoomModeActive());
    CHECK(f.box.cursor() == CursorShape::ZoomIn);
    CHECK(f.box.processWheel({{5, 5}, 1.0, Modifiers::None}));
    f.box.zoom.exitZoomMode();
    CHECK(!f.box.processWheel({{5, 5}, 1.0, Modifiers::None}));
    CHECK(f.box.cursor() == CursorShape::Arrow);
}

TEST_CASE("zoom: zoomLocked blocks the wheel but not the API") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.zoomLocked = true;
    CHECK(!f.box.processWheel({{5, 5}, 1.0, Modifiers::None}));
    CHECK_EQ(f.box.zoom.factor.get(), 1.0);
    f.box.zoom.zoomIn();
    CHECK_EQ(f.box.zoom.factor.get(), 1.25);
}

TEST_CASE("zoom: fit, fill and original center the image") {
    BoxFixture f(patternImage(50, 40), {200, 100});
    f.box.zoom.zoomFit();          // limited by height: 100/40
    CHECK_NEAR(f.box.zoom.factor.get(), 2.5, 1e-12);
    CHECK_NEAR(f.box.zoom.offsetX.get(), (200 - 50 * 2.5) / 2, 1e-9);
    CHECK_NEAR(f.box.zoom.offsetY.get(), 0.0, 1e-9);
    f.box.zoom.zoomFill();         // limited by width: 200/50
    CHECK_NEAR(f.box.zoom.factor.get(), 4.0, 1e-12);
    CHECK_NEAR(f.box.zoom.offsetX.get(), 0.0, 1e-9);
    CHECK_NEAR(f.box.zoom.offsetY.get(), (100 - 40 * 4.0) / 2, 1e-9);
    f.box.zoom.zoomOriginal();
    CHECK_EQ(f.box.zoom.factor.get(), 1.0);
    CHECK_NEAR(f.box.zoom.offsetX.get(), 75.0, 1e-9);
    CHECK_NEAR(f.box.zoom.offsetY.get(), 30.0, 1e-9);
}

TEST_CASE("zoom: fitOnLoad fits when the first image arrives, even before the viewport is known") {
    LoupeMediaBox box;                        // fitOnLoad is on by default
    box.layers.add().setImage(patternImage(50, 40));
    CHECK_EQ(box.zoom.factor.get(), 1.0);     // viewport still 0x0: deferred
    box.setViewportSize({100, 100});
    CHECK_NEAR(box.zoom.factor.get(), 2.0, 1e-12);
    CHECK_NEAR(box.zoom.offsetY.get(), 10.0, 1e-9);
}

TEST_CASE("zoom: setting factor zooms around the viewport center") {
    BoxFixture f(patternImage(50, 40), {200, 100});
    const PointF center{100.0, 50.0};
    const PointF before = f.box.zoom.widgetToImage(center);
    f.box.zoom.factor = 2.0;
    const PointF after = f.box.zoom.widgetToImage(center);
    CHECK_NEAR(after.x, before.x, 1e-9);
    CHECK_NEAR(after.y, before.y, 1e-9);
}

TEST_CASE("zoom: events fire on changes only") {
    BoxFixture f(patternImage(50, 40));
    int zooms = 0, pans = 0, updates = 0;
    double lastFactor = 0;
    f.box.onZoomChange.connect([&](double v) { ++zooms; lastFactor = v; });
    f.box.onPan.connect([&](double, double) { ++pans; });
    f.box.onUpdateRequest.connect([&] { ++updates; });
    f.box.zoom.zoomTo(2.0);
    CHECK_EQ(zooms, 1);
    CHECK_EQ(lastFactor, 2.0);
    f.box.zoom.zoomTo(2.0); // no change
    CHECK_EQ(zooms, 1);
    f.box.zoom.panBy(5, 0);
    CHECK_EQ(zooms, 1);
    CHECK(pans >= 1);
    CHECK(updates >= 2);
}

TEST_CASE("pan: dragging with the pan button moves the image") {
    BoxFixture f(patternImage(50, 40));
    CHECK(f.box.processMousePress({{10, 10}, MouseButton::Left, Modifiers::None}));
    CHECK(f.box.cursor() == CursorShape::ClosedHand);
    CHECK(f.box.processMouseMove({{25, 4}, MouseButton::None, Modifiers::None}));
    CHECK_EQ(f.box.zoom.offsetX.get(), 15.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), -6.0);
    CHECK(f.box.processMouseRelease({{25, 4}, MouseButton::Left, Modifiers::None}));
    CHECK(f.box.cursor() == CursorShape::Arrow);
    CHECK(!f.box.processMouseMove({{40, 40}, MouseButton::None, Modifiers::None}));
    CHECK_EQ(f.box.zoom.offsetX.get(), 15.0);
}

TEST_CASE("pan: modifiers, other buttons and the lock") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.panModifiers = Modifiers::Shift;
    CHECK(!f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None}));
    CHECK(!f.box.processMousePress({{0, 0}, MouseButton::Right, Modifiers::Shift}));
    CHECK(f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::Shift}));
    f.box.processMouseRelease({{0, 0}, MouseButton::Left, Modifiers::Shift});

    f.box.zoom.panLocked = true;
    CHECK(!f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::Shift}));
}

TEST_CASE("pan: locking pan while dragging ends the drag") {
    BoxFixture f(patternImage(50, 40));
    f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None});
    f.box.zoom.panLocked = true;
    CHECK(!f.box.processMouseMove({{30, 30}, MouseButton::None, Modifiers::None}));
    CHECK_EQ(f.box.zoom.offsetX.get(), 0.0);
    CHECK(f.box.cursor() == CursorShape::Arrow);
}

TEST_CASE("pan: axis lock") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.panAxis = PanAxis::HorizontalOnly;
    f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{12, 30}, MouseButton::None, Modifiers::None});
    CHECK_EQ(f.box.zoom.offsetX.get(), 12.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), 0.0);
    f.box.processMouseRelease({{12, 30}, MouseButton::Left, Modifiers::None});

    f.box.zoom.panAxis = PanAxis::VerticalOnly;
    f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{12, 30}, MouseButton::None, Modifiers::None});
    CHECK_EQ(f.box.zoom.offsetX.get(), 12.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), 30.0);
}

TEST_CASE("pan: pan mode pans without modifiers and shows an open hand") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.panModifiers = Modifiers::Ctrl;
    f.box.zoom.enterPanMode();
    CHECK(f.box.cursor() == CursorShape::OpenHand);
    CHECK(f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None}));
    f.box.processMouseRelease({{0, 0}, MouseButton::Left, Modifiers::None});
    CHECK(f.box.cursor() == CursorShape::OpenHand);
    f.box.zoom.exitPanMode();
    CHECK(!f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None}));
}

TEST_CASE("zoom: coordinate conversion and visible rect") {
    BoxFixture f(patternImage(50, 40), {200, 100});
    f.box.zoom.zoomTo(2.0);
    f.box.zoom.offsetX = 10.0;
    f.box.zoom.offsetY = -20.0;
    const PointF w = f.box.zoom.imageToWidget({5.0, 5.0});
    CHECK_NEAR(w.x, 20.0, 1e-12);
    CHECK_NEAR(w.y, -10.0, 1e-12);
    const PointF i = f.box.zoom.widgetToImage(w);
    CHECK_NEAR(i.x, 5.0, 1e-12);
    const RectF r = f.box.zoom.visibleImageRect();
    CHECK_NEAR(r.x, -5.0, 1e-12);
    CHECK_NEAR(r.y, 10.0, 1e-12);
    CHECK_NEAR(r.width, 100.0, 1e-12);
    CHECK_NEAR(r.height, 50.0, 1e-12);
}

TEST_CASE("zoom: onMouseMove reports image coordinates") {
    BoxFixture f(patternImage(50, 40));
    f.box.zoom.zoomTo(2.0);
    f.box.zoom.offsetX = 0.0;
    f.box.zoom.offsetY = 0.0;
    PointerInfo last;
    f.box.onMouseMove.connect([&](const PointerInfo& p) { last = p; });
    f.box.processMouseMove({{30, 12}, MouseButton::None, Modifiers::Shift});
    CHECK_NEAR(last.imagePosition.x, 15.0, 1e-12);
    CHECK_NEAR(last.imagePosition.y, 6.0, 1e-12);
    CHECK(last.insideImage);
    CHECK(last.modifiers == Modifiers::Shift);
    f.box.processMouseMove({{150, 12}, MouseButton::None, Modifiers::None});
    CHECK(!last.insideImage);
}

TEST_CASE("zoom: autoFit keeps a fitted view on resizes until zoomed or panned otherwise") {
    BoxFixture f(patternImage(100, 50), {200, 100});
    f.box.zoom.zoomFit();
    CHECK_EQ(f.box.zoom.factor.get(), 2.0);
    // off (default): a resize keeps factor and offset
    f.box.setViewportSize({400, 400});
    CHECK_EQ(f.box.zoom.factor.get(), 2.0);
    CHECK_EQ(f.box.zoom.offsetX.get(), 0.0);
    // on: the fitted view adapts at once and on every resize
    f.box.zoom.autoFit = true;
    CHECK_EQ(f.box.zoom.factor.get(), 4.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), 100.0);
    f.box.setViewportSize({100, 100});
    CHECK_EQ(f.box.zoom.factor.get(), 1.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), 25.0);
    // fill is kept the same way
    f.box.zoom.zoomFill();
    f.box.setViewportSize({300, 100});
    CHECK_EQ(f.box.zoom.factor.get(), 3.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), -25.0);
    // the content size (the document) changing refits too
    f.box.zoom.zoomFit();
    f.box.document.width = 300;
    CHECK_EQ(f.box.zoom.factor.get(), 1.0);
    f.box.document.width = 100;
    // zooming ends it
    f.box.zoom.zoomIn();
    const double z = f.box.zoom.factor.get();
    f.box.setViewportSize({600, 200});
    CHECK_EQ(f.box.zoom.factor.get(), z);
    // panning ends it as well
    f.box.zoom.zoomFit();
    f.box.zoom.offsetX = f.box.zoom.offsetX.get() + 10;
    f.box.setViewportSize({300, 100});
    CHECK_EQ(f.box.zoom.factor.get(), 4.0); // (the fit of 600 x 200)
    // a pinned dock area shrinks the free area: refitted into it
    f.box.zoom.zoomFit();
    f.box.docks.left.enabled = true;
    f.box.docks.left.size = 150;
    f.box.docks.left.mode = DockMode::Pinned;
    f.box.tick();
    CHECK_EQ(f.box.docks.freeArea().x, 150.0);
    CHECK_EQ(f.box.zoom.factor.get(), 1.5);
    CHECK_EQ(f.box.zoom.offsetX.get(), 150.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), 12.5);
}

TEST_CASE("pan limit: None (default) lets the image go anywhere") {
    BoxFixture f(patternImage(100, 50), {200, 100});
    CHECK(f.box.zoom.panLimit.get() == PanLimit::None);
    f.box.zoom.offsetX = -5000;
    CHECK_EQ(f.box.zoom.offsetX.get(), -5000.0);
}

TEST_CASE("pan limit: Visible keeps the margin of the image in view, on both sides and axes") {
    BoxFixture f(patternImage(100, 50), {200, 100});
    f.box.zoom.panLimit = PanLimit::Visible;
    f.box.zoom.offsetX = -5000; // image 0 .. 100 wide: at least 32 px stay on the left
    CHECK_EQ(f.box.zoom.offsetX.get(), 32.0 - 100.0);
    f.box.zoom.offsetX = 5000;
    CHECK_EQ(f.box.zoom.offsetX.get(), 200.0 - 32.0);
    f.box.zoom.offsetY = -900;
    CHECK_EQ(f.box.zoom.offsetY.get(), 32.0 - 50.0);
    // a margin larger than the image: the whole image stays
    f.box.zoom.panLimitMargin = 500;
    CHECK_EQ(f.box.zoom.offsetX.get(), 200.0 - 100.0);
    CHECK_EQ(f.box.zoom.offsetY.get(), 0.0);
    // dragging is limited too
    f.box.zoom.panLimitMargin = 10;
    f.box.zoom.offsetX = 0;
    f.box.zoom.offsetY = 0;
    f.box.processMousePress({{50, 50}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{-500, 50}, MouseButton::None, Modifiers::None});
    f.box.processMouseRelease({{-500, 50}, MouseButton::Left, Modifiers::None});
    CHECK_EQ(f.box.zoom.offsetX.get(), 10.0 - 100.0);
}

TEST_CASE("pan limit: Contain covers the view with a large image and keeps a small one inside") {
    BoxFixture f(patternImage(100, 50), {200, 100});
    f.box.zoom.panLimit = PanLimit::Contain;
    // small (100 x 50 in 200 x 100): inside
    f.box.zoom.offsetX = -30;
    CHECK_EQ(f.box.zoom.offsetX.get(), 0.0);
    f.box.zoom.offsetX = 150;
    CHECK_EQ(f.box.zoom.offsetX.get(), 100.0);
    // large (400 x 200 at 4x): no empty margin
    f.box.zoom.zoomAt({0, 0}, 4.0);
    f.box.zoom.offsetX = 30;
    CHECK_EQ(f.box.zoom.offsetX.get(), 0.0);
    f.box.zoom.offsetX = -1000;
    CHECK_EQ(f.box.zoom.offsetX.get(), 200.0 - 400.0);
    f.box.zoom.offsetY = -1000;
    CHECK_EQ(f.box.zoom.offsetY.get(), 100.0 - 200.0);
    // zooming out at a corner pulls the image back
    f.box.zoom.zoomAt({0, 0}, 1.0);
    CHECK(f.box.zoom.offsetX.get() >= 0.0 && f.box.zoom.offsetX.get() <= 100.0);
}

TEST_CASE("pan limit: Center centers a small image; the viewport and the free area are followed") {
    BoxFixture f(patternImage(100, 50), {200, 100});
    f.box.zoom.panLimit = PanLimit::Center;
    CHECK_EQ(f.box.zoom.offsetX.get(), 50.0); // applied at once
    CHECK_EQ(f.box.zoom.offsetY.get(), 25.0);
    f.box.zoom.offsetX = 0;
    CHECK_EQ(f.box.zoom.offsetX.get(), 50.0);
    f.box.setViewportSize({300, 100}); // a resize centers again
    CHECK_EQ(f.box.zoom.offsetX.get(), 100.0);
    // a pinned dock area: centered in what is left
    f.box.docks.left.enabled = true;
    f.box.docks.left.size = 100;
    f.box.docks.left.mode = DockMode::Pinned;
    f.box.tick();
    CHECK_EQ(f.box.zoom.offsetX.get(), 100.0 + (200.0 - 100.0) / 2.0);
    // the API value is checked; a negative margin is ignored
    f.box.zoom.panLimitMargin = -5;
    CHECK_EQ(f.box.zoom.panLimitMargin.get(), 32.0);
}
