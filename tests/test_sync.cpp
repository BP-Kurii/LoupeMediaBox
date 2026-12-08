#include <memory>
#include <string>
#include <vector>

#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::solidImage;

namespace {
const Color kGray = Color::fromRgb(128, 128, 128);

struct Box {
    LoupeMediaBox box;
    explicit Box(int w, int h, Size viewport = {200, 100}) {
        box.setViewportSize(viewport);
        if (w > 0)
            box.layers.add().setImage(solidImage(w, h, kGray));
    }
    PointF center() const { return box.zoom.widgetToImage({box.viewportSize().width / 2.0, box.viewportSize().height / 2.0}); }
};

void checkNear(PointF a, PointF b, double eps, int line) {
    if (std::abs(a.x - b.x) > eps || std::abs(a.y - b.y) > eps)
        lmbtest::fail(__FILE__, line, "(" + std::to_string(a.x) + ", " + std::to_string(a.y) + ") != (" + std::to_string(b.x) + ", " +
                                          std::to_string(b.y) + ")");
}
#define CHECK_POINT(a, b) checkNear((a), (b), 1e-9, __LINE__)
} // namespace

TEST_CASE("sync: zoom and pan follow in both directions, without echo") {
    Box a(100, 80), b(100, 80);
    b.box.syncWith(a.box);
    CHECK(a.box.isSynced() && b.box.isSynced());
    CHECK(a.box.syncedBoxes().size() == 1 && a.box.syncedBoxes()[0] == &b.box);
    int aZooms = 0, bZooms = 0;
    a.box.onZoomChange.connect([&](double) { ++aZooms; });
    b.box.onZoomChange.connect([&](double) { ++bZooms; });
    a.box.zoom.zoomAt({30, 40}, 3.0);
    CHECK_EQ(b.box.zoom.factor.get(), 3.0);
    CHECK_POINT(b.center(), a.center());
    CHECK_EQ(aZooms, 1);
    CHECK_EQ(bZooms, 1);
    b.box.zoom.panBy(-25, 10);
    CHECK_POINT(a.center(), b.center());
    CHECK_EQ(aZooms, 1);
    // mouse panning in b
    CHECK(b.box.processMousePress({{50, 50}, MouseButton::Left, Modifiers::None}));
    b.box.processMouseMove({{70, 45}, MouseButton::None, Modifiers::None});
    b.box.processMouseRelease({{70, 45}, MouseButton::Left, Modifiers::None});
    CHECK_POINT(a.center(), b.center());
}

TEST_CASE("sync: relative mode maps different image sizes, absolute passes pixels") {
    Box a(100, 80), b(400, 320); // b is 4x larger
    b.box.syncWith(a.box);
    a.box.zoom.zoomFit();
    a.box.zoom.zoomAt({100, 50}, a.box.zoom.factor * 2.0); // 2x "fit"
    a.box.zoom.centerOn({25, 60});
    // b: also 2x its own fit, centered on the same relative spot
    CHECK_NEAR(b.box.zoom.factor.get(), a.box.zoom.factor.get() / 4.0, 1e-12);
    CHECK_POINT(b.center(), (PointF{100, 240}));
    // absolute: b follows in its own pixels
    b.box.sync.mode = SyncMode::Absolute;
    a.box.zoom.centerOn({30, 20});
    CHECK_NEAR(b.box.zoom.factor.get(), a.box.zoom.factor.get(), 1e-12);
    CHECK_POINT(b.center(), (PointF{30, 20}));
    // a still follows b relatively (a's mode)
    b.box.zoom.centerOn({200, 160});
    CHECK_POINT(a.center(), (PointF{50, 40}));
}

TEST_CASE("sync: zoom only / pan only, both boxes must take part") {
    Box a(100, 80), b(100, 80);
    b.box.syncWith(a.box);
    b.box.zoom.centerOn({10, 10});
    b.box.sync.pan = false; // b follows the zoom, keeps its own spot
    a.box.zoom.centerOn({70, 50});
    CHECK_POINT(b.center(), (PointF{10, 10}));
    a.box.zoom.zoomTo(2.5);
    CHECK_EQ(b.box.zoom.factor.get(), 2.5);
    CHECK_POINT(b.center(), (PointF{10, 10}));
    b.box.sync.pan = true;
    b.box.sync.zoom = false; // b follows the spot, keeps its zoom
    b.box.zoom.zoomTo(1.0);
    CHECK_EQ(a.box.zoom.factor.get(), 2.5); // and a doesn't take b's zoom either
    a.box.zoom.centerOn({40, 30});
    CHECK_POINT(b.center(), (PointF{40, 30}));
    CHECK_EQ(b.box.zoom.factor.get(), 1.0);
}

TEST_CASE("sync: three boxes, unsync and destruction") {
    Box a(100, 80), b(100, 80);
    auto c = std::make_unique<Box>(100, 80);
    b.box.syncWith(a.box);
    c->box.syncWith(b.box);
    CHECK_EQ(a.box.syncedBoxes().size(), std::size_t{2});
    c->box.zoom.zoomTo(4.0);
    CHECK_EQ(a.box.zoom.factor.get(), 4.0);
    CHECK_EQ(b.box.zoom.factor.get(), 4.0);
    b.box.unsync();
    CHECK(!b.box.isSynced());
    a.box.zoom.zoomTo(2.0);
    CHECK_EQ(c->box.zoom.factor.get(), 2.0);
    CHECK_EQ(b.box.zoom.factor.get(), 4.0);
    c.reset(); // leaves its group
    CHECK(!a.box.isSynced());
    a.box.zoom.zoomTo(3.0); // no partner left to touch
    // joining merges groups
    Box d(100, 80), e(100, 80);
    e.box.syncWith(d.box);
    a.box.syncWith(b.box);
    d.box.syncWith(a.box); // d and e join a's group
    CHECK_EQ(e.box.syncedBoxes().size(), std::size_t{3});
    e.box.zoom.zoomTo(5.0);
    CHECK_EQ(a.box.zoom.factor.get(), 5.0);
    CHECK_EQ(b.box.zoom.factor.get(), 5.0);
    CHECK_EQ(d.box.zoom.factor.get(), 5.0);
    a.box.syncWith(a.box); // no-op
    a.box.syncWith(e.box); // already in the group
    CHECK_EQ(a.box.syncedBoxes().size(), std::size_t{3});
}

TEST_CASE("sync: markers are mirrored (relative positions), with events but without onBefore* in the others") {
    Box a(100, 80), b(200, 160), c(100, 80);
    b.box.syncWith(a.box);
    c.box.syncWith(a.box);
    c.box.sync.markers = false;
    std::vector<std::string> bLog;
    b.box.onBeforeMarkerAdd.connect([&](double, double, Cancelable& cancel) {
        bLog.push_back("beforeAdd");
        cancel.cancel(); // only for b's own adds
    });
    b.box.onMarkerAdd.connect([&](Marker& m) { bLog.push_back("add " + std::to_string(static_cast<int>(m.x.get()))); });
    b.box.onMarkerRemove.connect([&](Marker& m) { bLog.push_back("remove " + std::to_string(m.index())); });
    b.box.onMarkerMove.connect([&](Marker& m) { bLog.push_back("move " + std::to_string(static_cast<int>(m.x.get()))); });
    a.box.markers.add(10, 20);
    a.box.markers.add(50, 40);
    REQUIRE(b.box.markers.count() == 2);
    CHECK_EQ(b.box.markers[0].x.get(), 20.0); // 2x larger image
    CHECK_EQ(b.box.markers[1].y.get(), 80.0);
    CHECK(c.box.markers.isEmpty());
    CHECK(b.box.markers.add(1, 1) == nullptr); // b's own onBefore cancels
    CHECK_EQ(a.box.markers.count(), std::size_t{2});
    a.box.markers[1].x = 60;
    CHECK_EQ(b.box.markers[1].x.get(), 120.0);
    b.box.markers[0].moveTo(100, 100); // back to a
    CHECK_EQ(a.box.markers[0].x.get(), 50.0);
    CHECK_EQ(a.box.markers[0].y.get(), 50.0);
    b.box.markers.remove(1);
    CHECK_EQ(a.box.markers.count(), std::size_t{1});
    CHECK_EQ(a.box.markers.removeNear(0, 0), 0);
    CHECK(b.box.markers.isEmpty());
    const std::vector<std::string> want = {"add 20", "add 100", "beforeAdd", "move 120", "move 100", "remove 1", "remove 0"};
    CHECK(bLog == want);
    if (bLog != want)
        for (const auto& s : bLog)
            std::printf("      %s\n", s.c_str());
    // removeAll through the mirror
    a.box.markers.add(1, 1);
    a.box.markers.add(2, 2);
    b.box.markers.removeAll();
    CHECK(a.box.markers.isEmpty());
}

TEST_CASE("sync: joining takes over the group's view and markers") {
    Box a(100, 80), b(100, 80);
    a.box.zoom.zoomAt({20, 20}, 3.0);
    a.box.markers.add(5, 5);
    a.box.markers.add(6, 6);
    b.box.markers.add(70, 70);
    b.box.syncWith(a.box);
    CHECK_EQ(b.box.zoom.factor.get(), 3.0);
    CHECK_POINT(b.center(), a.center());
    REQUIRE(b.box.markers.count() == 2); // a's markers replace b's
    CHECK_EQ(b.box.markers[1].x.get(), 6.0);
    // the other way round: the joining box has markers, the group none
    Box c(100, 80), d(100, 80);
    c.box.markers.add(42, 43);
    c.box.syncWith(d.box);
    REQUIRE(d.box.markers.count() == 1);
    CHECK_EQ(d.box.markers[0].x.get(), 42.0);
    CHECK_EQ(c.box.markers.count(), std::size_t{1});
}

TEST_CASE("sync: new content in a synced box takes the group's view instead of fitting") {
    Box a(100, 80);
    a.box.zoom.zoomAt({50, 50}, 2.5);
    Box b(0, 0); // empty
    b.box.syncWith(a.box);
    b.box.layers.add().setImage(solidImage(100, 80, kGray));
    CHECK_EQ(b.box.zoom.factor.get(), 2.5);
    CHECK_POINT(b.center(), a.center());
    CHECK_EQ(a.box.zoom.factor.get(), 2.5); // a wasn't refitted
    // content first, viewport later (a widget shown after loading)
    LoupeMediaBox c;
    c.syncWith(a.box);
    c.layers.add().setImage(solidImage(100, 80, kGray));
    c.setViewportSize({200, 100});
    CHECK_EQ(c.zoom.factor.get(), 2.5);
    CHECK_EQ(a.box.zoom.factor.get(), 2.5);
    // an explicit fit before the viewport is known is still done (and passed on)
    LoupeMediaBox d;
    d.syncWith(a.box);
    d.layers.add().setImage(solidImage(100, 80, kGray));
    d.zoom.zoomFit();
    d.setViewportSize({200, 100});
    CHECK_NEAR(d.zoom.factor.get(), 1.25, 1e-12);
    CHECK_NEAR(a.box.zoom.factor.get(), 1.25, 1e-12);
}
