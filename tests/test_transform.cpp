// Layer transforms: position, scale, free rotation, mirroring (lmb/transform.h).

#include <cmath>

#include "lmb/loupe_media_box.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;

namespace {
Color at(const Image& img, int x, int y) { return img.pixelColor(x, y); }
// every pixel different (r = x, g = y)
Image gradient(int w, int h) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(10 + x * 20), static_cast<std::uint8_t>(10 + y * 20), 99));
    return img;
}
constexpr Color kClear = Color::fromRgba(0, 0, 0, 0);
} // namespace

TEST_CASE("transform: matrix, mapping, bounds, inverse; clamping and events") {
    LoupeMediaBox box;
    box.document.setSize({100, 100});
    Layer& l = box.layers.add();
    l.setImage(gradient(10, 4));
    CHECK(l.transform.isIdentity());
    CHECK(l.transform.matrix().isIdentity());
    int events = 0;
    box.onLayerTransformChange.connect([&](Layer&) { ++events; });
    l.transform.x = 20;
    l.transform.y = 5;
    CHECK_EQ(events, 2);
    CHECK(l.transform.mapToDocument({0, 0}) == (PointF{20, 5}));
    l.transform.scaleX = 2;
    CHECK(l.transform.mapToDocument({10, 4}) == (PointF{40, 9}));
    CHECK(l.transform.bounds() == (RectF{20, 5, 20, 4}));
    l.transform.angle = 90; // around the center (30, 7): the 20 x 4 box stands up
    const RectF b = l.transform.bounds();
    CHECK_NEAR(b.x, 28, 1e-9);
    CHECK_NEAR(b.y, -3, 1e-9);
    CHECK_NEAR(b.width, 4, 1e-9);
    CHECK_NEAR(b.height, 20, 1e-9);
    CHECK(l.transform.mapToDocument({0, 0}) == (PointF{32, -3})); // top-left -> top-right of the standing box
    const PointF p = l.transform.mapFromDocument(l.transform.mapToDocument({3.25, 1.5}));
    CHECK_NEAR(p.x, 3.25, 1e-9);
    CHECK_NEAR(p.y, 1.5, 1e-9);
    l.transform.angle = 270;
    CHECK_EQ(l.transform.angle.get(), -90.0); // (-180, 180]
    l.transform.scaleX = -3; // clamped (mirroring is flipHorizontal)
    CHECK(l.transform.scaleX.get() > 0);
    const int before = events;
    l.transform.x = l.transform.x.get(); // no change: no event
    CHECK_EQ(events, before);
    l.transform.reset();
    CHECK(l.transform.isIdentity());
    l.transform.moveBy(3, 4);
    l.transform.resizeTo(30, 8);
    CHECK(l.transform.settings() == (TransformSettings{3, 4, 3, 2, 0, false, false}));
}

TEST_CASE("transform: a moved layer is drawn there; outside the document it is cut, its pixels stay") {
    LoupeMediaBox box;
    box.document.setSize({12, 8});
    Layer& l = box.layers.add();
    l.setImage(gradient(6, 4));
    l.transform.x = 8; // 4 columns inside, 2 outside
    l.transform.y = 3;
    const Image c = box.composite();
    REQUIRE(c.size() == (Size{12, 8}));
    CHECK(at(c, 8, 3) == at(l.image(), 0, 0));
    CHECK(at(c, 11, 6) == at(l.image(), 3, 3));
    CHECK(at(c, 7, 3) == kClear);
    CHECK(at(c, 8, 2) == kClear);
    CHECK(l.image().size() == (Size{6, 4})); // all pixels kept
    l.transform.x = -2; // moved back in from the left: the cut columns come back
    CHECK(at(box.composite(), 0, 3) == at(l.image(), 2, 0));
}

TEST_CASE("transform: scaled and mirrored, pixel-exact with Nearest (each pixel a block)") {
    LoupeMediaBox box;
    box.document.setSize({8, 8});
    box.zoom.fitOnLoad = false;
    box.zoom.interpolation = Interpolation::Nearest;
    box.setViewportSize({8, 8});
    Layer& l = box.layers.add();
    l.setImage(gradient(4, 4));
    l.transform.scaleX = 2;
    l.transform.scaleY = 2;
    const Image v = box.renderToImage();
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            CHECK(at(v, x, y) == at(l.image(), x / 2, y / 2));
    l.transform.flipHorizontal = true; // mirrored in place (the box stays at 0..8)
    const Image m = box.renderToImage();
    for (int x = 0; x < 8; ++x)
        CHECK(at(m, x, 1) == at(l.image(), 3 - x / 2, 0));
    l.transform.flipVertical = true;
    CHECK(at(box.renderToImage(), 0, 0) == at(l.image(), 3, 3));
}

TEST_CASE("transform: 90 degrees equals a quarter turn; a free angle turns around the center") {
    LoupeMediaBox a, b;
    for (LoupeMediaBox* box : {&a, &b}) {
        box->document.setSize({4, 4});
        box->layers.add().setImage(gradient(4, 4));
    }
    a.layers[0].transform.angle = 90;
    b.layers[0].rotation = Rotation::Rotate90;
    const Image ca = a.composite(), cb = b.composite();
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            CHECK(at(ca, x, y) == at(cb, x, y));

    LoupeMediaBox box;
    box.document.setSize({21, 21});
    Layer& l = box.layers.add();
    l.setImage(testutil::solidImage(11, 11, Color::fromRgb(200, 20, 20)));
    l.transform.x = 5;
    l.transform.y = 5;
    l.transform.angle = 45; // a diamond around (10.5, 10.5): its corners reach ~2.7 and ~18.3
    const Image c = box.composite();
    CHECK(at(c, 10, 10) == Color::fromRgb(200, 20, 20));
    CHECK(at(c, 10, 3) == Color::fromRgb(200, 20, 20)); // the top corner, beyond the unturned square
    CHECK(at(c, 5, 5) == kClear);                       // the unturned corner is empty now
    CHECK(at(c, 15, 15) == kClear);
}

TEST_CASE("transform: the mask moves and turns with the layer") {
    LoupeMediaBox box;
    box.document.setSize({10, 10});
    Layer& l = box.layers.add();
    l.setImage(testutil::solidImage(4, 2, Color::fromRgb(0, 200, 0)));
    Image mask(4, 2); // the left half
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 4; ++x)
            mask.setPixelColor(x, y, x < 2 ? Color::fromRgb(255, 255, 255) : Color::fromRgb(0, 0, 0));
    l.setMask(mask);
    l.transform.x = 5;
    l.transform.y = 6;
    Image c = box.composite();
    CHECK(at(c, 5, 6).a == 255 && at(c, 6, 7).a == 255);
    CHECK(at(c, 7, 6).a == 0 && at(c, 8, 7).a == 0);
    CHECK(at(c, 0, 0).a == 0);
    l.transform.flipHorizontal = true; // the visible half is on the right now
    c = box.composite();
    CHECK(at(c, 5, 6).a == 0 && at(c, 8, 6).a == 255);
}

TEST_CASE("transform: document.turn carries moved layers along (position, scale, mirroring)") {
    LoupeMediaBox box;
    box.document.setSize({20, 10});
    Layer& l = box.layers.add();
    l.setImage(gradient(4, 2));
    l.transform.x = 12;
    l.transform.y = 1;
    l.transform.scaleX = 2; // 8 x 2 at (12, 1)
    l.transform.flipHorizontal = true;
    const Image before = box.composite();
    box.document.turn(1);
    REQUIRE(box.document.size() == (Size{10, 20}));
    const Image after = box.composite();
    // 90 clockwise: document (x, y) -> (H - 1 - y, x) for pixels
    for (int y = 0; y < 10; ++y)
        for (int x = 0; x < 20; ++x)
            CHECK(at(after, 9 - y, x) == at(before, x, y));
    CHECK(l.transform.flipVertical.get() && !l.transform.flipHorizontal.get());
    CHECK_EQ(l.transform.scaleY.get(), 2.0);
}

TEST_CASE("transform: a document set from the layers includes where they were moved") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    l.setImage(gradient(4, 4));
    l.transform.x = 10;
    l.transform.y = 2;
    CHECK(box.document.size() == (Size{4, 4})); // (moving a layer never changes the document)
    box.document.reset();                       // set again from the layers: where they are now
    CHECK(box.document.size() == (Size{14, 6}));
}
