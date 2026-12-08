#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::BoxFixture;
using testutil::solidImage;

namespace {
const Color kGray = Color::fromRgb(128, 128, 128);

MouseEvent click(double x, double y, MouseButton b, Modifiers m = Modifiers::None) { return {{x, y}, b, m}; }

// Color distance of a pixel from a color.
int distance(const Image& img, int x, int y, Color c) {
    const Color p = img.pixelColor(x, y);
    return std::abs(p.r - c.r) + std::abs(p.g - c.g) + std::abs(p.b - c.b);
}

// Pixels that differ between two renders, and their bounding box.
struct Diff {
    int count = 0, x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
};
Diff diff(const Image& a, const Image& b) {
    Diff d;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (!(a.pixelColor(x, y) == b.pixelColor(x, y))) {
                ++d.count;
                d.x0 = std::min(d.x0, x);
                d.y0 = std::min(d.y0, y);
                d.x1 = std::max(d.x1, x);
                d.y1 = std::max(d.y1, y);
            }
    return d;
}
} // namespace

TEST_CASE("markers: disabled by default, the API works anyway") {
    BoxFixture f(solidImage(100, 80, kGray));
    Markers& m = f.box.markers;
    CHECK(!m.enabled);
    CHECK(m.style == MarkerStyle::Crosshair);
    CHECK(m.numbered);
    CHECK(m.modifiers == Modifiers::Ctrl);
    CHECK(m.isEmpty());
    Marker* a = m.add(10, 20);
    REQUIRE(a != nullptr);
    m.add(50.5, 40.25);
    m.add(90, 70);
    CHECK_EQ(m.count(), std::size_t{3});
    CHECK_EQ(m[1].x.get(), 50.5);
    CHECK_EQ(m[1].y.get(), 40.25);
    CHECK_EQ(m[2].index(), std::size_t{2});
    CHECK_THROWS(m[3], std::out_of_range);
    CHECK_THROWS(m.remove(3), std::out_of_range);
    m[0].x = 100;  // the spec's syntax
    CHECK_EQ(a->x.get(), 100.0);
    CHECK(m.remove(1));
    CHECK_EQ(m.count(), std::size_t{2});
    CHECK_EQ(m[1].x.get(), 90.0); // the later ones move up
    m.removeAll();
    CHECK(m.isEmpty());
    CHECK(m.add(std::nan(""), 1) == nullptr); // not a position
}

TEST_CASE("markers: removeNear removes the nearest one, within a distance") {
    BoxFixture f(solidImage(100, 80, kGray));
    Markers& m = f.box.markers;
    m.add(10, 10);
    m.add(50, 50);
    m.add(52, 47);
    CHECK_EQ(m.nearest(49, 49), 1);
    CHECK_EQ(m.nearest(53, 46), 2);
    CHECK_EQ(m.nearest(90, 90, 5.0), -1);
    CHECK_EQ(m.removeNear(90, 90, 5.0), -1);
    CHECK_EQ(m.count(), std::size_t{3});
    CHECK_EQ(m.removeNear(53, 46), 2);
    CHECK_EQ(m.removeNear(0, 0), 0);
    CHECK_EQ(m.count(), std::size_t{1});
    CHECK_EQ(m[0].x.get(), 50.0);
    m.removeAll();
    CHECK_EQ(m.removeNear(1, 1), -1);
}

TEST_CASE("markers: events, and onBefore* can cancel") {
    BoxFixture f(solidImage(100, 80, kGray));
    Markers& m = f.box.markers;
    std::vector<std::string> log;
    bool cancelAdd = false, cancelRemove = false, cancelMove = false;
    f.box.onBeforeMarkerAdd.connect([&](double x, double y, Cancelable& c) {
        log.push_back("beforeAdd " + std::to_string(static_cast<int>(x)) + "," + std::to_string(static_cast<int>(y)));
        if (cancelAdd)
            c.cancel();
    });
    f.box.onMarkerAdd.connect([&](Marker& mk) { log.push_back("add " + std::to_string(mk.index())); });
    f.box.onBeforeMarkerRemove.connect([&](Marker& mk, Cancelable& c) {
        log.push_back("beforeRemove " + std::to_string(mk.index()));
        if (cancelRemove)
            c.cancel();
    });
    f.box.onMarkerRemove.connect([&](Marker& mk) { log.push_back("remove " + std::to_string(mk.index())); });
    f.box.onBeforeMarkerMove.connect([&](Marker&, double x, double, Cancelable& c) {
        log.push_back("beforeMove " + std::to_string(static_cast<int>(x)));
        if (cancelMove)
            c.cancel();
    });
    f.box.onMarkerMove.connect([&](Marker& mk) { log.push_back("move " + std::to_string(static_cast<int>(mk.x.get()))); });

    m.add(1, 2);
    cancelAdd = true;
    CHECK(m.add(3, 4) == nullptr);
    CHECK_EQ(m.count(), std::size_t{1});
    m[0].x = 7;
    cancelMove = true;
    m[0].x = 9;
    CHECK_EQ(m[0].x.get(), 7.0);
    CHECK(!m[0].moveTo(5, 5));
    cancelMove = false;
    CHECK(m[0].moveTo(8, 8));
    m[0].x = 8; // unchanged: no event
    cancelRemove = true;
    CHECK(!m.remove(0));
    CHECK_EQ(m.removeNear(8, 8), -1);
    cancelRemove = false;
    CHECK(m.remove(0));
    const std::vector<std::string> want = {"beforeAdd 1,2", "add 0",       "beforeAdd 3,4",  "beforeMove 7",   "move 7",
                                           "beforeMove 9",  "beforeMove 5", "beforeMove 8",  "move 8",         "beforeRemove 0",
                                           "beforeRemove 0", "beforeRemove 0", "remove 0"};
    CHECK(log == want);
    if (log != want)
        for (const auto& s : log)
            std::printf("      %s\n", s.c_str());
}

TEST_CASE("markers: mouse places with the modifiers, in image coordinates under zoom and pan") {
    BoxFixture f(solidImage(100, 80, kGray));
    Markers& m = f.box.markers;
    f.box.zoom.factor = 2.0;
    f.box.zoom.offsetX = 10;
    f.box.zoom.offsetY = -20;
    // disabled: nothing happens (and the click is not used)
    CHECK(!f.box.processMousePress(click(50, 50, MouseButton::Left, Modifiers::Ctrl)));
    CHECK(m.isEmpty());
    m.enabled = true;
    CHECK(!f.box.processMousePress(click(50, 50, MouseButton::Left, Modifiers::Shift))); // other modifiers
    CHECK(f.box.processMousePress(click(50, 50, MouseButton::Left, Modifiers::Ctrl)));
    REQUIRE(m.count() == 1);
    CHECK_NEAR(m[0].x.get(), (50 - 10) / 2.0, 1e-12);
    CHECK_NEAR(m[0].y.get(), (50 + 20) / 2.0, 1e-12);
    // beside the image: used (no pan starts), but no marker
    CHECK(f.box.processMousePress(click(5, 5, MouseButton::Left, Modifiers::Ctrl)));
    CHECK_EQ(m.count(), std::size_t{1});
    f.box.processMouseRelease(click(5, 5, MouseButton::Left, Modifiers::Ctrl));
    f.box.processMousePress(click(150, 100, MouseButton::Left, Modifiers::Ctrl));
    CHECK_EQ(m.count(), std::size_t{2});
    // right click removes the nearest one, wherever it is
    CHECK(f.box.processMousePress(click(140, 95, MouseButton::Right, Modifiers::Ctrl)));
    REQUIRE(m.count() == 1);
    CHECK_NEAR(m[0].x.get(), 20.0, 1e-12);
    // other modifiers
    m.modifiers = Modifiers::Shift | Modifiers::Alt;
    CHECK(!f.box.processMousePress(click(60, 60, MouseButton::Left, Modifiers::Ctrl)));
    CHECK(f.box.processMousePress(click(60, 60, MouseButton::Left, Modifiers::Shift | Modifiers::Alt)));
    CHECK_EQ(m.count(), std::size_t{2});
}

TEST_CASE("markers: marker mode places with plain clicks and shows a crosshair cursor") {
    BoxFixture f(solidImage(100, 80, kGray));
    Markers& m = f.box.markers;
    m.enabled = true;
    // a plain left click pans normally
    CHECK(f.box.processMousePress(click(30, 30, MouseButton::Left)));
    f.box.processMouseRelease(click(30, 30, MouseButton::Left));
    CHECK(m.isEmpty());
    m.enterMarkerMode();
    CHECK(m.markerModeActive());
    CHECK(f.box.cursor() == CursorShape::Crosshair);
    CHECK(f.box.processMousePress(click(30, 30, MouseButton::Left)));
    CHECK(f.box.processMousePress(click(60, 30, MouseButton::Left)));
    CHECK_EQ(m.count(), std::size_t{2});
    CHECK(f.box.processMousePress(click(58, 33, MouseButton::Right)));
    CHECK_EQ(m.count(), std::size_t{1});
    m.enabled = false; // disabled: the mode does nothing
    CHECK(f.box.cursor() == CursorShape::Arrow);
    CHECK(f.box.processMousePress(click(70, 30, MouseButton::Left))); // a pan again
    f.box.processMouseRelease(click(70, 30, MouseButton::Left));
    CHECK_EQ(m.count(), std::size_t{1});
    m.enabled = true;
    m.exitMarkerMode();
    CHECK(f.box.cursor() == CursorShape::Arrow);
}

TEST_CASE("markers: drawn at the marker, in its color, at a size independent of the zoom") {
    BoxFixture f(solidImage(100, 80, kGray), {200, 160});
    Markers& m = f.box.markers;
    m.add(50, 40);
    const Image plain = f.box.renderToImage();
    CHECK(diff(plain, f.box.renderToImage()).count == 0);
    m.enabled = true;
    m.numbered = false;
    const Image marked = f.box.renderToImage();
    Diff d = diff(plain, marked);
    CHECK(d.count > 20);
    // crosshair: ring radius 7, arms to 11.2, plus the dark edge
    CHECK(d.x0 >= 50 - 14 && d.x1 <= 50 + 14 && d.y0 >= 40 - 14 && d.y1 <= 40 + 14);
    CHECK(distance(marked, 50 + 7, 40, Color::fromHex(0xFFD23F)) < 60); // on the ring: the marker color
    CHECK(distance(marked, 50, 40, kGray) == 0);                         // the center stays free

    // zoomed in: same size on screen, at the new place
    f.box.zoom.factor = 2.0;
    f.box.zoom.offsetX = 0;
    f.box.zoom.offsetY = 0;
    m.enabled = false;
    const Image plain2 = f.box.renderToImage();
    m.enabled = true;
    d = diff(plain2, f.box.renderToImage());
    CHECK(d.x0 >= 100 - 14 && d.x1 <= 100 + 14 && d.y0 >= 80 - 14 && d.y1 <= 80 + 14);
    CHECK(d.x1 - d.x0 >= 20);

    // numbered: the number sits up right of the ring
    m.numbered = true;
    const Diff dn = diff(plain2, f.box.renderToImage());
    CHECK(dn.x1 > d.x1 && dn.y0 < d.y0);

    // color sequence
    m.colorMode = MarkerColorMode::Sequence;
    m.add(10, 10);
    m.colorSequence = std::vector<Color>{Color::fromHex(0xFF0000), Color::fromHex(0x00FF00)};
    CHECK(m[0].color() == Color::fromHex(0xFF0000));
    CHECK(m[1].color() == Color::fromHex(0x00FF00));
    m.numbered = false;
    CHECK(distance(f.box.renderToImage(), 100 + 7, 80, Color::fromHex(0xFF0000)) < 60);
    m.colorMode = MarkerColorMode::Single;
    CHECK(m[1].color() == Color::fromHex(0xFFD23F));
}

TEST_CASE("markers: every style draws") {
    BoxFixture f(solidImage(100, 80, kGray), {200, 160});
    Markers& m = f.box.markers;
    m.add(50, 40);
    m.enabled = true;
    m.numbered = false;
    m.enabled = false;
    const Image plain = f.box.renderToImage();
    m.enabled = true;
    for (MarkerStyle s : {MarkerStyle::Crosshair, MarkerStyle::Cross, MarkerStyle::Circle, MarkerStyle::Dot}) {
        m.style = s;
        const Image img = f.box.renderToImage();
        CHECK(diff(plain, img).count > 10);
        // the dot and the cross cover the center, ring and crosshair don't
        const bool center = !(img.pixelColor(50, 40) == plain.pixelColor(50, 40));
        CHECK_EQ(center, s == MarkerStyle::Dot || s == MarkerStyle::Cross);
    }
    m.size = 12;
    m.lineWidth = 3;
    m.style = MarkerStyle::Circle;
    const Diff big = diff(plain, f.box.renderToImage());
    CHECK(big.x1 - big.x0 >= 2 * 12);
    m.size = -1; // ignored
    CHECK_EQ(m.size.get(), 12.0);
}
