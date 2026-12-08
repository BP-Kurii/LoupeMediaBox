#include "lmb/lmb.h"

#include "lmbtest.h"

TEST_CASE("property: assignment, conversion and compound operators") {
    double value = 1.0;
    int writes = 0;
    lmb::Property<double> p([&]() -> const double& { return value; },
                            [&](const double& v) {
                                value = v;
                                ++writes;
                            });
    p = 2.5;
    CHECK_EQ(value, 2.5);
    const double read = p;
    CHECK_EQ(read, 2.5);
    p += 1.0;
    p *= 2.0;
    CHECK_EQ(p.get(), 7.0);
    CHECK_EQ(writes, 3);
    CHECK(p > 6.0);
}

TEST_CASE("property: assigning one property to another copies the value") {
    lmb::LoupeMediaBox a, b;
    a.zoom.offsetX = 42.0;
    b.zoom.offsetX = a.zoom.offsetX;
    CHECK_EQ(b.zoom.offsetX.get(), 42.0);
}

TEST_CASE("property: setters validate (zoom limits)") {
    lmb::LoupeMediaBox box;
    box.zoom.minFactor = -1.0; // ignored
    CHECK_EQ(box.zoom.minFactor.get(), 0.01);
    box.zoom.step = 0.5;       // must be > 1, ignored
    CHECK_EQ(box.zoom.step.get(), 1.25);
    box.zoom.maxFactor = 4.0;
    box.zoom.factor = 10.0;    // clamped
    CHECK_EQ(box.zoom.factor.get(), 4.0);
    box.zoom.minFactor = 8.0;  // pushes max up and the factor along
    CHECK_EQ(box.zoom.maxFactor.get(), 8.0);
    CHECK_EQ(box.zoom.factor.get(), 8.0);
}

TEST_CASE("property: enum and color properties") {
    lmb::LoupeMediaBox box;
    box.zoom.panAxis = lmb::PanAxis::HorizontalOnly;
    CHECK(box.zoom.panAxis == lmb::PanAxis::HorizontalOnly);
    box.zoom.wheelModifiers = lmb::Modifiers::Ctrl | lmb::Modifiers::Alt;
    CHECK(box.zoom.wheelModifiers == (lmb::Modifiers::Ctrl | lmb::Modifiers::Alt));
    box.backgroundColor = lmb::Color::fromHex(0x102030);
    CHECK(box.backgroundColor.get() == lmb::Color::fromRgb(0x10, 0x20, 0x30));
    box.checkerSize = 0; // at least 1
    CHECK_EQ(box.checkerSize.get(), 1);
}
