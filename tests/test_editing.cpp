// Editing hooks: pixel access, dirty rectangles, locks.

#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "box_impl.h"
#include "lmb/loupe_media_box.h"
#include "lmb/painter.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;

namespace {
bool same(const Image& a, const Image& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), static_cast<std::size_t>(a.stride()) * static_cast<std::size_t>(a.height())) == 0;
}
void paint(Image& img, Rect r, Color c) {
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            img.setPixelColor(x, y, c);
}
} // namespace

TEST_CASE("editing: lockPixels writes into the layer; the dirty part of the mipmaps is redone exactly") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({200, 150});
    Layer& l = box.layers.add();
    l.setImage(testutil::patternImage(203, 157)); // odd sizes: the last row/column is reused when halving
    box.zoom.zoomTo(0.2);                         // builds the mipmaps
    (void)box.renderToImage();
    std::vector<Rect> changes;
    box.onLayerPixelsChange.connect([&](Layer&, Rect r) { changes.push_back(r); });
    const std::uint64_t before = detail::LayerAccess::renderVersion(l);
    Image* px = l.lockPixels();
    REQUIRE(px != nullptr);
    CHECK(l.pixelsLocked());
    CHECK(l.lockPixels() == nullptr); // (once)
    paint(*px, {37, 21, 50, 60}, Color::fromRgb(255, 0, 0));
    paint(*px, {200, 150, 3, 7}, Color::fromRgb(0, 0, 255)); // at the odd edge
    l.unlockPixels({37, 21, 166, 136});
    CHECK(!l.pixelsLocked());
    CHECK(l.pixelsModified());
    CHECK(detail::LayerAccess::renderVersion(l) > before);
    REQUIRE(changes.size() == 1u);
    CHECK(changes[0] == (Rect{37, 21, 166, 136}));
    // every level equals a fresh reduction
    Image fresh = l.image();
    for (int level = 1; level <= 4; ++level) {
        fresh = detail::halveImage(fresh);
        CHECK(same(detail::LayerAccess::mipmap(l, level), fresh));
    }
    // outside the image: clamped; empty: nothing happens
    REQUIRE(l.lockPixels());
    l.unlockPixels({});
    CHECK_EQ(changes.size(), 1u);
    REQUIRE(l.lockPixels());
    l.unlockPixels({-50, -50, 10, 10});
    CHECK_EQ(changes.size(), 1u);
    // the view shows it
    box.zoom.zoomTo(1.0);
    box.zoom.offsetX = 0.0;
    box.zoom.offsetY = 0.0;
    CHECK(box.renderToImage().pixelColor(40, 25) == Color::fromRgb(255, 0, 0));
}

TEST_CASE("editing: only image layers, not when editLocked; masks the same way") {
    LoupeMediaBox box;
    Layer& g = box.layers.addGroup("g");
    CHECK(g.lockPixels() == nullptr);
    Layer& empty = box.layers.add();
    CHECK(empty.lockPixels() == nullptr);
    Layer& l = box.layers.add();
    l.setImage(testutil::solidImage(8, 8, Color::fromRgb(10, 200, 10)));
    l.editLocked = true;
    CHECK(l.lockPixels() == nullptr);
    l.editLocked = false;
    CHECK(l.lockMaskPixels() == nullptr); // no mask yet
    Image mask(8, 8);
    paint(mask, {0, 0, 8, 8}, Color::fromRgb(255, 255, 255));
    l.setMask(mask);
    Image* m = l.lockMaskPixels();
    REQUIRE(m != nullptr);
    paint(*m, {0, 0, 4, 8}, Color::fromRgb(0, 0, 0)); // the left half hidden
    l.unlockMaskPixels({0, 0, 4, 8});
    const Image c = box.composite();
    CHECK(c.pixelColor(1, 1).a == 0);
    CHECK(c.pixelColor(6, 1) == Color::fromRgb(10, 200, 10));
    // with a rotation / adjustments the mipmaps are simply rebuilt
    l.rotation = Rotation::Rotate90;
    Image* turned = l.lockPixels();
    REQUIRE(turned);
    paint(*turned, {0, 0, 1, 1}, Color::fromRgb(1, 2, 3));
    l.unlockPixels({0, 0, 1, 1});
    CHECK(detail::LayerAccess::mipmap(l, 1).size() == (Size{4, 4}));
    CHECK(!l.pixelsLocked());
}

TEST_CASE("editing: a .lmb keeps edited pixels instead of reloading the source file") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "lmb_test_editing";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    std::filesystem::copy_file(LMB_TEST_DATA_DIR "/png/rgba8.png", dir / "photo.png");
    LoupeMediaBox a;
    Layer& l = a.layers.add();
    REQUIRE(l.load((dir / "photo.png").string()));
    Image* px = l.lockPixels();
    REQUIRE(px);
    paint(*px, {0, 0, 2, 2}, Color::fromRgb(1, 2, 3));
    l.unlockPixels({0, 0, 2, 2});
    std::string error;
    REQUIRE(a.document.save((dir / "work.lmb").string(), {}, &error));
    LoupeMediaBox b;
    std::vector<std::string> warnings;
    REQUIRE(b.document.load((dir / "work.lmb").string(), &error, &warnings));
    CHECK(warnings.empty());
    CHECK(b.layers[0].image().pixelColor(1, 1) == Color::fromRgb(1, 2, 3));
    CHECK(!b.layers[0].source().empty());
}

TEST_CASE("editing: the edit button goes to the host in image coordinates; other buttons still pan") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({200, 100});
    box.layers.add().setImage(testutil::patternImage(50, 40));
    box.zoom.zoomTo(4.0);
    box.zoom.offsetX = 10.0;
    box.zoom.offsetY = 0.0;
    std::vector<std::string> log;
    std::vector<EditEvent> events;
    box.onEditPress.connect([&](const EditEvent& e) { log.push_back("press"); events.push_back(e); });
    box.onEditMove.connect([&](const EditEvent& e) { log.push_back("move"); events.push_back(e); });
    box.onEditRelease.connect([&](const EditEvent& e) { log.push_back("release"); events.push_back(e); });
    box.onEditHover.connect([&](const EditEvent&) { log.push_back("hover"); });
    box.onEditLeave.connect([&] { log.push_back("leave"); });
    // off: a left drag pans
    CHECK(box.processMousePress({{50, 50}, MouseButton::Left, Modifiers::None}));
    box.processMouseMove({{60, 50}, MouseButton::None, Modifiers::None});
    box.processMouseRelease({{60, 50}, MouseButton::Left, Modifiers::None});
    CHECK_EQ(box.zoom.offsetX.get(), 20.0);
    CHECK(log.empty());
    // on: the tool gets it; the view stays
    box.editing.enabled = true;
    box.zoom.panButton = MouseButton::Middle;
    box.processMouseMove({{30, 10}, MouseButton::None, Modifiers::None});
    CHECK(box.processMousePress({{30, 10}, MouseButton::Left, Modifiers::Shift}));
    CHECK(box.editing.isPressed());
    box.processMouseMove({{34.5, 10}, MouseButton::None, Modifiers::None});
    box.processMouseRelease({{34.5, 10}, MouseButton::Left, Modifiers::None});
    box.processMouseLeave();
    CHECK_EQ(box.zoom.offsetX.get(), 20.0);
    CHECK(log == (std::vector<std::string>{"hover", "press", "move", "release", "leave"}));
    REQUIRE(events.size() == 3u);
    CHECK(events[0].image == (PointF{2.5, 2.5})); // (30 - 20) / 4
    CHECK(events[0].x == 2 && events[0].y == 2);
    CHECK(events[0].button == MouseButton::Left && events[0].modifiers == Modifiers::Shift);
    CHECK(events[0].insideImage);
    CHECK(events[1].image.x == 3.625);
    // the middle button pans
    box.processMousePress({{50, 50}, MouseButton::Middle, Modifiers::None});
    box.processMouseMove({{40, 50}, MouseButton::None, Modifiers::None});
    box.processMouseRelease({{40, 50}, MouseButton::Middle, Modifiers::None});
    CHECK_EQ(box.zoom.offsetX.get(), 10.0);
    CHECK(!box.editing.isPressed());
}

TEST_CASE("editing: a double click: onDoubleClick, then the action (fit, fullscreen) or a normal press") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({200, 100});
    box.layers.add().setImage(testutil::patternImage(50, 40));
    box.zoom.zoomTo(4.0);
    int clicks = 0, presses = 0;
    box.onDoubleClick.connect([&](const EditEvent& e) { clicks += e.button == MouseButton::Left ? 1 : 0; });
    box.editing.enabled = true;
    box.onEditPress.connect([&](const EditEvent&) { ++presses; });
    // None: it is a second press too (fast clicks paint)
    box.processMousePress({{20, 20}, MouseButton::Left, Modifiers::None});
    box.processMouseRelease({{20, 20}, MouseButton::Left, Modifiers::None});
    box.processMouseDoubleClick({{20, 20}, MouseButton::Left, Modifiers::None});
    box.processMouseRelease({{20, 20}, MouseButton::Left, Modifiers::None});
    CHECK_EQ(clicks, 1);
    CHECK_EQ(presses, 2);
    // Fit takes the click
    box.doubleClickAction = DoubleClickAction::Fit;
    box.processMouseDoubleClick({{20, 20}, MouseButton::Left, Modifiers::None});
    box.processMouseRelease({{20, 20}, MouseButton::Left, Modifiers::None});
    CHECK_EQ(presses, 2);
    CHECK_NEAR(box.zoom.factor.get(), 2.5, 1e-9); // 100 / 40
    // Fullscreen toggles
    box.doubleClickAction = DoubleClickAction::Fullscreen;
    box.processMouseDoubleClick({{20, 20}, MouseButton::Left, Modifiers::None});
    CHECK(box.fullscreen.get());
    box.processMouseDoubleClick({{20, 20}, MouseButton::Left, Modifiers::None});
    CHECK(!box.fullscreen.get());
    CHECK_EQ(clicks, 4);
}

namespace {
struct GridBox {
    LoupeMediaBox box;
    GridBox() {
        box.zoom.fitOnLoad = false;
        box.setViewportSize({120, 80});
        box.transparencyBackground = TransparencyBackground::SolidColor;
        box.transparencyColor = Color::fromRgb(0, 0, 0);
        box.layers.add().setImage(testutil::solidImage(20, 10, Color::fromRgb(100, 100, 100)));
        box.zoom.zoomTo(10.0);
        box.zoom.offsetX = 0.0;
        box.zoom.offsetY = 0.0;
    }
};
Color px(const Image& img, int x, int y) { return img.pixelColor(x, y); }
} // namespace

TEST_CASE("editing: the pixel grid lies on the pixel edges from its zoom on, one blend at crossings") {
    GridBox g;
    g.box.editing.pixelGrid = true;
    g.box.editing.pixelGridColor = Color::fromRgba(255, 255, 255, 128);
    const Image img = g.box.renderToImage();
    const Color plain = Color::fromRgb(100, 100, 100);
    CHECK(px(img, 5, 5) == plain);         // inside a pixel
    CHECK(px(img, 10, 5).r > plain.r);     // the edge between pixel 0 and 1
    CHECK(px(img, 5, 10).r > plain.r);
    CHECK(px(img, 10, 10) == px(img, 10, 5)); // a crossing: blended once
    CHECK(px(img, 11, 5) == plain);
    g.box.zoom.zoomTo(4.0);                 // below 8: no grid
    g.box.zoom.offsetX = 0.0;
    g.box.zoom.offsetY = 0.0;
    const Image low = g.box.renderToImage();
    CHECK(px(low, 4, 2) == plain);
}

TEST_CASE("editing: the brush cursor outlines the covered pixels exactly, a circle zoomed out, its own stamp") {
    GridBox g;
    g.box.editing.enabled = true;
    g.box.editing.brushCursor = true;
    g.box.editing.brushRadius = 1; // the plus of 5 pixels around (5, 3)
    std::vector<CursorShape> shapes;
    g.box.onCursorChange.connect([&](CursorShape s) { shapes.push_back(s); });
    g.box.editing.hidePointer = true;
    CHECK(!shapes.empty() && shapes.back() == CursorShape::Hidden);
    g.box.processMouseMove({{55, 35}, MouseButton::None, Modifiers::None}); // pixel (5, 3)
    const Image img = g.box.renderToImage();
    auto marked = [&](int x, int y) { const Color c = px(img, x, y); return c.r == 0 || c.r == 255; };
    // the plus: pixels (5, 2..4) and (4..6, 3); its outline at widget x = 40 (left of (4, 3)), 70 (right of (6, 3))
    CHECK(marked(40, 35));
    CHECK(marked(70, 35)); // (the right edge of pixel 6 lies at x = 70)
    CHECK(marked(55, 20)); // the top of (5, 2)
    CHECK(!marked(45, 25)); // (4, 2) is not covered: no edge inside it
    CHECK(!marked(55, 35)); // the center pixel's inside
    CHECK(px(img, 45, 45) == Color::fromRgb(100, 100, 100));
    // its own stamp: one row of three
    Image stamp(3, 1);
    for (int x = 0; x < 3; ++x)
        stamp.setPixelColor(x, 0, Color::fromRgb(255, 255, 255));
    g.box.editing.setBrushStamp(stamp);
    const Image row = g.box.renderToImage();
    CHECK(px(row, 55, 20) == Color::fromRgb(100, 100, 100)); // no plus any more
    CHECK(px(row, 55, 30).r == 0 || px(row, 55, 30).r == 255); // the top of the row
    // zoomed out: a circle (some dark and light pixels around the center)
    g.box.editing.setBrushStamp(Image());
    g.box.editing.brushRadius = 3;
    g.box.zoom.zoomTo(2.0);
    g.box.zoom.offsetX = 0.0;
    g.box.zoom.offsetY = 0.0;
    g.box.processMouseMove({{21, 11}, MouseButton::None, Modifiers::None}); // pixel (10, 5), center (21, 11)
    const Image circle = g.box.renderToImage();
    int dark = 0;
    for (int x = 0; x < 120; ++x)
        dark += px(circle, x, 11).r < 60 ? 1 : 0;
    CHECK(dark >= 2); // the ring left and right of the center
    CHECK(px(circle, 21, 11) == Color::fromRgb(100, 100, 100));
    // leaving the widget hides it
    g.box.processMouseLeave();
    const Image gone = g.box.renderToImage();
    int dark2 = 0;
    for (int x = 0; x < 40; ++x)
        dark2 += px(gone, x, 11).r < 60 ? 1 : 0;
    CHECK_EQ(dark2, 0);
}

TEST_CASE("overlays: crisp paths on the pixel grid in image coordinates, fill, z order, widget space") {
    GridBox g; // zoom 10, offset 0, gray image 20 x 10 on black
    const Color gray = Color::fromRgb(100, 100, 100);
    Overlay& frame = g.box.overlays.add();
    frame.antialiased = false;
    frame.strokeColor = Color::fromRgb(255, 255, 0);
    frame.setPath(VectorPath().addRect({2, 2, 4, 3})); // widget 20 .. 60 x 20 .. 50
    Image img = g.box.renderToImage();
    CHECK(px(img, 20, 30) == Color::fromRgb(255, 255, 0));
    CHECK(px(img, 21, 30) == gray);
    CHECK(px(img, 19, 30) == gray);
    CHECK(px(img, 40, 20) == Color::fromRgb(255, 255, 0));
    CHECK(px(img, 40, 35) == gray); // inside: no fill
    // a fill below it (lower z), and one on top (higher z)
    Overlay& under = g.box.overlays.add();
    under.z = -1;
    under.fillColor = Color::fromRgb(0, 0, 200);
    under.strokeWidth = 0;
    under.setPath(VectorPath().addRect({2, 2, 4, 3}));
    img = g.box.renderToImage();
    CHECK(px(img, 40, 35) == Color::fromRgb(0, 0, 200));
    CHECK(px(img, 20, 30) == Color::fromRgb(255, 255, 0)); // the frame stays on top
    // widget space: not moved by the zoom
    Overlay& hud = g.box.overlays.add();
    hud.space = OverlaySpace::Widget;
    hud.fillColor = Color::fromRgb(0, 200, 0);
    hud.strokeWidth = 0;
    hud.setPath(VectorPath().addRect({100, 60, 10, 10}));
    g.box.zoom.zoomTo(5.0);
    img = g.box.renderToImage();
    CHECK(px(img, 105, 65) == Color::fromRgb(0, 200, 0));
    CHECK_EQ(g.box.overlays.count(), 3u);
    CHECK(g.box.overlays.remove(hud));
    CHECK(!g.box.overlays.remove(hud));
    CHECK_THROWS(g.box.overlays[5], std::out_of_range);
    g.box.overlays.clear();
    CHECK_EQ(g.box.overlays.count(), 0u);
}

TEST_CASE("editing: the text cursor for the input method maps to the widget while typing") {
    GridBox g; // zoom 10, offset 0
    g.box.editing.setTextCursor({2, 3, 0, 1.5});
    CHECK(g.box.editing.textCursorInWidget().isEmpty()); // (not typing)
    g.box.editing.textInput = true;
    RectF w = g.box.editing.textCursorInWidget();
    CHECK_EQ(w.x, 20.0);
    CHECK_EQ(w.y, 30.0);
    CHECK_EQ(w.width, 1.0); // (a caret line: one device pixel)
    CHECK_EQ(w.height, 15.0);
    g.box.zoom.offsetX = 5.0; // the view moves it
    CHECK_EQ(g.box.editing.textCursorInWidget().x, 25.0);
    int updates = 0;
    g.box.onUpdateRequest.connect([&] { ++updates; });
    g.box.editing.setTextCursor({2, 3, 0, 1.5});
    CHECK_EQ(updates, 0); // (unchanged)
    g.box.editing.setTextCursor({4, 3, 0, 1.5});
    CHECK(updates > 0);
    g.box.editing.setTextCursor({});
    CHECK(g.box.editing.textCursorInWidget().isEmpty());
}

TEST_CASE("overlays: a blinking caret is shown, then hidden; ticks redraw only when it changes; new content shows it at once") {
    GridBox g;
    double now = 10.0;
    detail::BoxAccess::impl(g.box).clock = [&] { return now; };
    int updates = 0;
    g.box.onUpdateRequest.connect([&] { ++updates; });
    Overlay& caret = g.box.overlays.add();
    caret.space = OverlaySpace::Widget;
    caret.antialiased = false;
    caret.strokeColor = Color::fromRgb(255, 0, 0);
    caret.setPath(VectorPath().moveTo(30.5, 0).lineTo(30.5, 40));
    auto shown = [&] { return px(g.box.renderToImage(), 30, 20) == Color::fromRgb(255, 0, 0); };
    CHECK(shown());
    CHECK(!g.box.needsTick());
    caret.blinkInterval = 0.5;
    CHECK(g.box.needsTick());
    CHECK(shown());
    now += 0.3;
    g.box.renderToImage();
    updates = 0;
    g.box.tick(); // (still the same phase: nothing to draw)
    CHECK_EQ(updates, 0);
    now += 0.3; // 0.6 s: hidden
    g.box.tick();
    CHECK(updates > 0);
    CHECK(!shown());
    now += 0.5; // 1.1 s: shown again
    CHECK(shown());
    now += 0.5; // 1.6 s: hidden; moving it (typing) shows it at once
    CHECK(!shown());
    caret.setPath(VectorPath().moveTo(40.5, 0).lineTo(40.5, 40));
    CHECK(px(g.box.renderToImage(), 40, 20) == Color::fromRgb(255, 0, 0));
    now += 0.6;
    CHECK(px(g.box.renderToImage(), 40, 20) != Color::fromRgb(255, 0, 0));
    caret.restartBlink();
    CHECK(px(g.box.renderToImage(), 40, 20) == Color::fromRgb(255, 0, 0));
    caret.visible = false; // hidden: no ticking for it
    CHECK(!g.box.needsTick());
    caret.visible = true;
    caret.blinkInterval = 0.0;
    CHECK(!g.box.needsTick());
}

TEST_CASE("overlays: dashes with a gap color, moving dashes tick, texts with a chip, pictures, the draw callback") {
    GridBox g;
    double now = 10.0;
    detail::BoxAccess::impl(g.box).clock = [&] { return now; };
    Overlay& ants = g.box.overlays.add();
    ants.space = OverlaySpace::Widget;
    ants.antialiased = false;
    ants.strokeColor = Color::fromRgb(255, 255, 255);
    ants.gapColor = Color::fromRgb(0, 0, 0);
    ants.dashLength = 4;
    ants.setPath(VectorPath().moveTo(0, 5).lineTo(40, 5));
    Image img = g.box.renderToImage();
    auto isWhite = [&](const Image& i, int x) { return px(i, x, 5) == Color::fromRgb(255, 255, 255); };
    auto isBlack = [&](const Image& i, int x) { return px(i, x, 5) == Color::fromRgb(0, 0, 0); };
    CHECK(isWhite(img, 1));
    CHECK(isBlack(img, 5));
    CHECK(isWhite(img, 9));
    CHECK(!g.box.needsTick());
    ants.dashSpeed = 4; // 4 px per second: half a period in a second
    CHECK(g.box.needsTick());
    now += 1.0;
    img = g.box.renderToImage();
    CHECK(isBlack(img, 1));
    CHECK(isWhite(img, 5));
    ants.dashSpeed = 0;
    // a text with a chip, kept in view
    Overlay& label = g.box.overlays.add();
    label.fillColor = Color::fromRgb(60, 60, 60);
    label.strokeColor = Color::fromRgb(240, 240, 240);
    label.keepInView = true;
    label.setText("Kopf", {100, -50}, 12); // far outside: moved into the widget
    img = g.box.renderToImage();
    int chip = 0;
    for (int y = 0; y < 80; ++y)
        for (int x = 0; x < 120; ++x)
            chip += px(img, x, y) == Color::fromRgb(60, 60, 60) ? 1 : 0;
    CHECK(chip > 50);
    // a picture in image coordinates (nearest)
    Overlay& pic = g.box.overlays.add();
    Image two(2, 1);
    two.setPixelColor(0, 0, Color::fromRgb(255, 0, 0));
    two.setPixelColor(1, 0, Color::fromRgb(0, 0, 255));
    pic.setImage(two, {0, 6, 2, 1}); // widget 0 .. 20 x 60 .. 70
    img = g.box.renderToImage();
    CHECK(px(img, 5, 65) == Color::fromRgb(255, 0, 0));
    CHECK(px(img, 15, 65) == Color::fromRgb(0, 0, 255));
    pic.opacity = 0.0;
    CHECK(g.box.renderToImage().pixelColor(5, 65) == Color::fromRgb(100, 100, 100));
    // the draw callback, every frame
    int calls = 0;
    g.box.onDrawOverlay.connect([&](Painter& p) {
        ++calls;
        p.fill(VectorPath().addRect({110, 70, 5, 5}), Color::fromRgb(1, 2, 3));
    });
    img = g.box.renderToImage();
    CHECK_EQ(calls, 1);
    CHECK(px(img, 112, 72) == Color::fromRgb(1, 2, 3));
}

TEST_CASE("editing: copyRegion / pasteRegion for undo snapshots (pixels and mask)") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    l.setImage(testutil::patternImage(16, 12));
    const Image before = l.copyRegion({4, 3, 6, 5});
    REQUIRE(before.size() == (Size{6, 5}));
    CHECK(before.pixelColor(0, 0) == l.image().pixelColor(4, 3));
    Image* px = l.lockPixels();
    REQUIRE(px);
    paint(*px, {4, 3, 6, 5}, Color::fromRgb(255, 0, 0));
    l.unlockPixels({4, 3, 6, 5});
    std::vector<Rect> changes;
    box.onLayerPixelsChange.connect([&](Layer&, Rect r) { changes.push_back(r); });
    REQUIRE(l.pasteRegion(before, 4, 3)); // undo
    CHECK(l.image().pixelColor(5, 4) == before.pixelColor(1, 1));
    REQUIRE(changes.size() == 1u);
    CHECK(changes[0] == (Rect{4, 3, 6, 5}));
    CHECK(l.copyRegion({20, 20, 4, 4}).isNull());   // outside
    CHECK(l.copyRegion({-2, -2, 4, 4}).size() == (Size{2, 2})); // clamped
    CHECK(l.pasteRegion(before, 13, 10));           // partly outside: the part inside
    CHECK(changes.back() == (Rect{13, 10, 3, 2}));
    l.editLocked = true;
    CHECK(!l.pasteRegion(before, 0, 0));
    l.editLocked = false;
    Image mask(16, 12);
    paint(mask, {0, 0, 16, 12}, Color::fromRgb(255, 255, 255));
    l.setMask(mask);
    const Image m = l.copyMaskRegion({0, 0, 2, 2});
    paint(mask, {0, 0, 2, 2}, Color::fromRgb(0, 0, 0));
    Image black(2, 2);
    paint(black, {0, 0, 2, 2}, Color::fromRgb(0, 0, 0));
    REQUIRE(l.pasteMaskRegion(black, 0, 0));
    CHECK(box.composite().pixelColor(0, 0).a == 0);
    REQUIRE(l.pasteMaskRegion(m, 0, 0));
    CHECK(box.composite().pixelColor(0, 0).a == 255);
}

TEST_CASE("fullscreen: the cursor hides while the pointer rests and no panel shows; Alt alone asks for the menu") {
    LoupeMediaBox box;
    double now = 50.0;
    detail::BoxAccess::impl(box).clock = [&] { return now; };
    box.setViewportSize({200, 100});
    box.layers.add().setImage(testutil::patternImage(20, 10)); // (no media: no panel)
    std::vector<CursorShape> shapes;
    box.onCursorChange.connect([&](CursorShape s) { shapes.push_back(s); });
    box.processMouseMove({{50, 50}, MouseButton::None, Modifiers::None});
    now += 5;
    box.tick();
    CHECK(shapes.empty() || shapes.back() != CursorShape::Hidden); // not in fullscreen
    box.enterFullscreen();
    CHECK(box.needsTick()); // (waiting to hide it)
    now += 1.0;
    box.tick();
    CHECK(shapes.empty() || shapes.back() != CursorShape::Hidden); // not rested long enough (2 s)
    now += 1.5;
    box.tick();
    REQUIRE(!shapes.empty());
    CHECK(shapes.back() == CursorShape::Hidden);
    box.processMouseMove({{60, 50}, MouseButton::None, Modifiers::None}); // back
    CHECK(shapes.back() == CursorShape::Arrow);
    box.fullscreenHideCursor = false;
    now += 10;
    box.tick();
    CHECK(shapes.back() == CursorShape::Arrow);
    // Alt tapped: the menu request
    int menus = 0;
    box.onFullscreenMenuRequest.connect([&] { ++menus; });
    CHECK(box.processKeyPress({Key::Alt, Modifiers::Alt}));
    CHECK(box.processKeyRelease({Key::Alt, Modifiers::None}));
    CHECK_EQ(menus, 1);
    // Alt + another key / a click: no tap
    box.processKeyPress({Key::Alt, Modifiers::Alt});
    box.processKeyPress({Key::F, Modifiers::Alt});
    CHECK(!box.processKeyRelease({Key::Alt, Modifiers::None}));
    box.processKeyPress({Key::Alt, Modifiers::Alt});
    box.processMousePress({{10, 10}, MouseButton::Left, Modifiers::Alt});
    box.processMouseRelease({{10, 10}, MouseButton::Left, Modifiers::Alt});
    box.processKeyRelease({Key::Alt, Modifiers::None});
    CHECK_EQ(menus, 1);
    box.fullscreenMenuOnAlt = false;
    box.processKeyPress({Key::Alt, Modifiers::Alt});
    CHECK(!box.processKeyRelease({Key::Alt, Modifiers::None}));
    box.exitFullscreen();
    box.fullscreenMenuOnAlt = true;
    box.processKeyPress({Key::Alt, Modifiers::Alt}); // not in fullscreen: nothing
    CHECK(!box.processKeyRelease({Key::Alt, Modifiers::None}));
    CHECK_EQ(menus, 1);
}
