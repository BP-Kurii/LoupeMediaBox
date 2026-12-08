#include <cmath>
#include <cstdlib>

#include "lmbtest.h"
#include "raster.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::solidImage;

namespace {

const Color kBlack = Color::fromRgb(0, 0, 0);
const Color kWhite = Color::fromRgb(255, 255, 255);

// A white layer of w x h over a black solid backdrop; result = mask value in R.
struct MaskBox {
    LoupeMediaBox box;
    Layer* layer;
    MaskBox(int w, int h) {
        box.zoom.fitOnLoad = false;
        box.setViewportSize({w, h});
        box.transparencyBackground = TransparencyBackground::SolidColor;
        box.transparencyColor = kBlack;
        layer = &box.layers.add();
        layer->setImage(solidImage(w, h, kWhite));
    }
    int at(int x, int y) { return box.renderToImage().pixelColor(x, y).r; }
};

Image grayImage(int w, int h, std::uint8_t v) { return solidImage(w, h, Color::fromRgb(v, v, v)); }

} // namespace

TEST_CASE("masks: pixel mask brightness controls visibility") {
    MaskBox m(4, 1);
    Image mask(4, 1);
    mask.setPixelColor(0, 0, kWhite);
    mask.setPixelColor(1, 0, Color::fromRgb(128, 128, 128));
    mask.setPixelColor(2, 0, kBlack);
    mask.setPixelColor(3, 0, Color::fromRgba(255, 255, 255, 0)); // transparent = hidden
    m.layer->setMask(mask);
    CHECK(m.layer->hasMask());
    CHECK_EQ(m.at(0, 0), 255);
    CHECK(std::abs(m.at(1, 0) - 128) <= 1);
    CHECK_EQ(m.at(2, 0), 0);
    CHECK_EQ(m.at(3, 0), 0);
}

TEST_CASE("masks: outside the mask image nothing is visible") {
    MaskBox m(4, 2);
    m.layer->setMask(grayImage(2, 1, 255));
    CHECK_EQ(m.at(1, 0), 255);
    CHECK_EQ(m.at(3, 0), 0);
    CHECK_EQ(m.at(0, 1), 0);
}

TEST_CASE("masks: inverted, disabled and cleared") {
    MaskBox m(2, 1);
    Image mask(2, 1);
    mask.setPixelColor(0, 0, kWhite);
    mask.setPixelColor(1, 0, kBlack);
    m.layer->setMask(mask);
    int styleEvents = 0;
    m.box.onLayerStyleChange.connect([&](Layer&) { ++styleEvents; });
    m.layer->maskInverted = true;
    CHECK_EQ(m.at(0, 0), 0);
    CHECK_EQ(m.at(1, 0), 255);
    m.layer->maskEnabled = false;
    CHECK_EQ(m.at(0, 0), 255);
    CHECK_EQ(m.at(1, 0), 255);
    m.layer->maskEnabled = true;
    m.layer->clearMask();
    CHECK(!m.layer->hasMask());
    CHECK_EQ(m.at(1, 0), 255);
    CHECK_EQ(styleEvents, 4);
}

TEST_CASE("masks: a group mask applies to the composed group") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({2, 1});
    box.transparencyBackground = TransparencyBackground::SolidColor;
    box.transparencyColor = kBlack;
    Layer& g = box.layers.addGroup("G");
    g.children().add().setImage(solidImage(2, 1, Color::fromRgb(255, 0, 0)));
    g.children().add().setImage(solidImage(1, 1, Color::fromRgb(0, 255, 0)));
    Image mask(2, 1);
    mask.setPixelColor(0, 0, Color::fromRgb(128, 128, 128));
    mask.setPixelColor(1, 0, kWhite);
    g.setMask(mask);
    const Image out = box.renderToImage();
    // pixel 0: the group result (green on top) at 50 %, red does not show through
    CHECK(std::abs(out.pixelColor(0, 0).g - 128) <= 1);
    CHECK(out.pixelColor(0, 0).r <= 1);
    CHECK(out.pixelColor(1, 0) == Color::fromRgb(255, 0, 0));
}

TEST_CASE("masks: vector mask rectangle with anti-aliased edges") {
    MaskBox m(10, 4);
    m.layer->setVectorMask(VectorPath().addRect({2.0, 0.0, 4.5, 4.0}));
    CHECK(m.layer->hasVectorMask());
    CHECK_EQ(m.at(1, 1), 0);
    CHECK_EQ(m.at(3, 1), 255);
    CHECK(std::abs(m.at(6, 1) - 128) <= 16); // half-covered pixel
    CHECK_EQ(m.at(8, 1), 0);
    m.layer->clearVectorMask();
    CHECK_EQ(m.at(8, 1), 255);
}

TEST_CASE("masks: rasterized ellipse has the right area") {
    const auto cov = detail::rasterizePath(VectorPath().addEllipse({10, 20, 80, 40}), FillRule::NonZero, 100, 80);
    double area = 0;
    for (std::uint8_t c : cov)
        area += c / 255.0;
    const double expected = 3.14159265358979 * 40 * 20;
    CHECK(std::fabs(area - expected) / expected < 0.01);
    CHECK_EQ(static_cast<int>(cov[static_cast<std::size_t>(40 * 100 + 50)]), 255); // center
    CHECK_EQ(static_cast<int>(cov[static_cast<std::size_t>(21 * 100 + 11)]), 0);   // corner of the bounds
}

TEST_CASE("masks: fill rules with nested contours") {
    VectorPath p;
    p.addRect({0, 0, 10, 10});
    p.addRect({3, 3, 4, 4}); // same direction, inside
    const auto nonZero = detail::rasterizePath(p, FillRule::NonZero, 10, 10);
    const auto evenOdd = detail::rasterizePath(p, FillRule::EvenOdd, 10, 10);
    CHECK_EQ(static_cast<int>(nonZero[5 * 10 + 5]), 255);
    CHECK_EQ(static_cast<int>(evenOdd[5 * 10 + 5]), 0); // a hole
    CHECK_EQ(static_cast<int>(evenOdd[1 * 10 + 1]), 255);
}

TEST_CASE("masks: pixel and vector mask are multiplied") {
    MaskBox m(4, 1);
    m.layer->setMask(grayImage(4, 1, 128));
    m.layer->setVectorMask(VectorPath().addRect({0, 0, 2, 1}));
    CHECK(std::abs(m.at(0, 0) - 128) <= 1);
    CHECK_EQ(m.at(3, 0), 0);
}

TEST_CASE("masks: zoomed out, the mask comes from its mipmaps") {
    MaskBox m(8, 8);
    Image stripes(32, 32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            stripes.setPixelColor(x, y, (x % 2) ? kWhite : kBlack);
    m.layer->setImage(solidImage(32, 32, kWhite));
    m.box.document.setSize({32, 32}); // (the first image, 8x8, set the document)
    m.layer->setMask(stripes);
    m.box.zoom.zoomAt({0, 0}, 0.25);
    const int v = m.at(3, 3);
    CHECK(v > 110 && v < 145); // averaged, not 0 or 255
}

TEST_CASE("vector path: shapes, bounds and polygons") {
    VectorPath p;
    p.addRoundedRect({0, 0, 20, 10}, 3).addPolygon({{30, 0}, {40, 0}, {35, 8}});
    const RectF b = p.bounds();
    CHECK_NEAR(b.width, 40.0, 1e-9);
    CHECK_NEAR(b.height, 10.0, 1e-9);
    const auto polys = p.toPolygons();
    CHECK_EQ(polys.size(), std::size_t{2});
    CHECK_EQ(polys[1].size(), std::size_t{3});
    CHECK(polys[0].size() > 8); // curves flattened
    CHECK(VectorPath().isEmpty());
}

namespace {
// the number of pixels in a row whose alpha is neither (nearly) transparent nor opaque
int softPixels(const Image& img, int y) {
    int n = 0;
    for (int x = 0; x < img.width(); ++x) {
        const int a = img.pixelColor(x, y).a;
        n += a > 10 && a < 245;
    }
    return n;
}
} // namespace

TEST_CASE("masks: zoomed in, a vector mask is rasterized at the zoom (sharp edges); pixel masks stay exact with Nearest") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.transparencyBackground = TransparencyBackground::SolidColor;
    box.transparencyColor = Color::fromRgba(0, 0, 0, 0); // (the result shows the masked alpha)
    box.backgroundColor = Color::fromRgba(0, 0, 0, 0);
    box.setViewportSize({160, 160});
    Image img(20, 20);
    img.fill(Color::fromRgb(200, 100, 50));
    Layer& l = box.layers.add();
    l.setImage(img);
    VectorPath circle;
    circle.moveTo(10, 2.3);
    for (int i = 1; i <= 64; ++i) {
        const double t = i * 2 * 3.14159265358979 / 64;
        circle.lineTo(10 + 7.7 * std::sin(t), 10 - 7.7 * std::cos(t));
    }
    circle.close();
    l.setVectorMask(circle);
    box.zoom.interpolation = Interpolation::Bilinear;
    box.zoom.factor = 8.0; // (zooms around the center: the image at the origin again)
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    const Image zoomed = box.renderToImage();
    CHECK(softPixels(zoomed, 80) >= 2); // (the two edges are there)
    // two edges in the middle row, each about one screen pixel wide (at 1:1 it would be ~8)
    CHECK(softPixels(zoomed, 80) <= 4);
    CHECK(zoomed.pixelColor(80, 80).a == 255 && zoomed.pixelColor(2, 80).a == 0);
    // inverted: the outside shows
    l.maskInverted = true;
    const Image inverted = box.renderToImage();
    CHECK(inverted.pixelColor(80, 80).a == 0 && inverted.pixelColor(2, 80).a == 255);
    l.maskInverted = false;
    // with a pixel mask and Nearest: inside the circle the pixel mask shows as exact 8x8 blocks
    Image pm(20, 20);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) {
            const auto v = static_cast<std::uint8_t>((x * 37 + y * 11) % 256);
            pm.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    l.setMask(pm);
    box.zoom.interpolation = Interpolation::Nearest;
    const Image blocks = box.renderToImage();
    for (int by = 7; by <= 12; ++by)
        for (int bx = 7; bx <= 12; ++bx) { // well inside the circle
            const int a = blocks.pixelColor(bx * 8, by * 8).a;
            const int expect = (bx * 37 + by * 11) % 256;
            if (std::abs(a - expect) > 1)
                lmbtest::fail(__FILE__, __LINE__, "block " + std::to_string(bx) + "," + std::to_string(by) + ": " + std::to_string(a));
            for (int k = 0; k < 8; ++k)
                if (blocks.pixelColor(bx * 8 + k, by * 8 + (k * 3) % 8).a != a)
                    lmbtest::fail(__FILE__, __LINE__, "block not uniform");
        }
    // at 100 % and below nothing changes: the mask at the image's resolution
    box.zoom.factor = 1.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    const Image one = box.renderToImage();
    CHECK(std::abs(one.pixelColor(10, 10).a - (10 * 37 + 10 * 11) % 256) <= 1);
}
