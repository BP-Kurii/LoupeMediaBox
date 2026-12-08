#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::BoxFixture;
using testutil::patternImage;

TEST_CASE("before events: canceling a zoom keeps the whole view") {
    BoxFixture f(patternImage(50, 40));
    int zoomEvents = 0, panEvents = 0;
    f.box.onZoomChange.connect([&](double) { ++zoomEvents; });
    f.box.onPan.connect([&](double, double) { ++panEvents; });
    double proposed = 0;
    f.box.onBeforeZoomChange.connect([&](double factor, Cancelable& c) {
        proposed = factor;
        if (factor > 2.0)
            c.cancel();
    });

    f.box.zoom.zoomAt({10, 10}, 1.5);
    CHECK_EQ(f.box.zoom.factor.get(), 1.5);
    CHECK_EQ(proposed, 1.5);
    const double ox = f.box.zoom.offsetX;

    f.box.zoom.zoomAt({10, 10}, 3.0);   // canceled: neither factor nor offset change
    CHECK_EQ(proposed, 3.0);
    CHECK_EQ(f.box.zoom.factor.get(), 1.5);
    CHECK_EQ(f.box.zoom.offsetX.get(), ox);
    CHECK(f.box.processWheel({{10, 10}, 5.0, Modifiers::None})); // the wheel is handled, the change canceled
    CHECK_EQ(f.box.zoom.factor.get(), 1.5);
    CHECK_EQ(zoomEvents, 1);
    CHECK_EQ(panEvents, 1);
}

TEST_CASE("before events: canceling pan, e.g. to keep the image in a region") {
    BoxFixture f(patternImage(50, 40));
    f.box.onBeforePan.connect([](double x, double, Cancelable& c) {
        if (x > 20.0)
            c.cancel();
    });
    f.box.processMousePress({{0, 0}, MouseButton::Left, Modifiers::None});
    f.box.processMouseMove({{15, 0}, MouseButton::None, Modifiers::None});
    CHECK_EQ(f.box.zoom.offsetX.get(), 15.0);
    f.box.processMouseMove({{30, 0}, MouseButton::None, Modifiers::None}); // would be 30: canceled
    CHECK_EQ(f.box.zoom.offsetX.get(), 15.0);
    f.box.zoom.offsetX = 25.0;                                            // API changes are cancelable too
    CHECK_EQ(f.box.zoom.offsetX.get(), 15.0);
}

TEST_CASE("before events: all slots run, later slots see canceled()") {
    BoxFixture f(patternImage(10, 10));
    bool secondSawCancel = false;
    f.box.onBeforeZoomChange.connect([](double, Cancelable& c) { c.cancel(); });
    f.box.onBeforeZoomChange.connect([&](double, Cancelable& c) { secondSawCancel = c.canceled(); });
    f.box.zoom.zoomIn();
    CHECK(secondSawCancel);
    CHECK_EQ(f.box.zoom.factor.get(), 1.0);
}

TEST_CASE("before events: layer remove, reorder and visibility can be canceled") {
    LoupeMediaBox box;
    Layer& a = box.layers.add();
    a.name = "a";
    Layer& b = box.layers.add();
    b.name = "b";
    int removeEvents = 0;
    box.onLayerRemove.connect([&](Layer&) { ++removeEvents; });

    box.onBeforeLayerRemove.connect([](Layer& l, Cancelable& c) {
        if (l.name.get() == "a")
            c.cancel();
    });
    std::size_t proposedTarget = 99;
    box.onBeforeLayerReorder.connect([&](Layer&, std::size_t to, Cancelable& c) {
        proposedTarget = to;
        c.cancel();
    });
    box.onBeforeLayerVisibilityChange.connect([](Layer&, bool visible, Cancelable& c) {
        if (!visible)
            c.cancel(); // layers may not be hidden
    });

    CHECK(!box.layers.move(0, 1));
    CHECK_EQ(proposedTarget, std::size_t{1});
    CHECK(box.layers.indexOf(a) == std::optional<std::size_t>(0));

    a.visible = false;
    CHECK(a.visible.get());

    CHECK(!box.layers.remove(0));   // "a" is protected
    CHECK_EQ(box.layers.count(), std::size_t{2});
    box.layers.clear();             // removes "b" only, and terminates
    CHECK_EQ(box.layers.count(), std::size_t{1});
    CHECK_EQ(box.layers[0].name.get(), std::string("a"));
    CHECK_EQ(removeEvents, 1);
}

TEST_CASE("before events: media load can be canceled and sees the path") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    std::vector<std::string> paths;
    box.onBeforeMediaLoad.connect([&](Layer&, const std::string& path, Cancelable& c) {
        paths.push_back(path);
        if (path.find("forbidden") != std::string::npos)
            c.cancel();
    });
    int errors = 0;
    box.onMediaError.connect([&](Layer&, const std::string&) { ++errors; });

    CHECK(!l.load("/some/forbidden.png"));
    CHECK(!l.hasError());   // canceled is not an error
    CHECK_EQ(errors, 0);
    CHECK(!l.load("/missing.png"));
    CHECK(l.hasError());
    const char junk[] = "x";
    l.loadFromMemory(junk, 1);
    const std::vector<std::string> expected = {"/some/forbidden.png", "/missing.png", ""};
    CHECK(paths == expected);
}

TEST_CASE("before events: a slot removing the layer itself does not crash remove/move") {
    LoupeMediaBox box;
    box.layers.add();
    box.layers.add();
    bool reentered = false;
    box.onBeforeLayerReorder.connect([&](Layer&, std::size_t, Cancelable&) {
        if (!reentered) {
            reentered = true;
            box.layers.remove(0); // the layer being moved disappears
        }
    });
    CHECK(!box.layers.move(0, 1));
    CHECK_EQ(box.layers.count(), std::size_t{1});
}
