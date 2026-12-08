#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::BoxFixture;
using testutil::patternImage;
using testutil::solidImage;

namespace {
Color at(const Image& img, int x, int y) { return img.pixelColor(x, y); }
} // namespace

TEST_CASE("render: factor 1 copies pixels, outside is the background color") {
    BoxFixture f(patternImage(4, 3), {6, 5});
    f.box.backgroundColor = Color::fromHex(0x112233);
    const Image out = f.box.renderToImage();
    REQUIRE(out.size() == (Size{6, 5}));
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 4; ++x)
            CHECK(at(out, x, y) == f.box.layers[0].image().pixelColor(x, y));
    CHECK(at(out, 4, 0) == Color::fromHex(0x112233));
    CHECK(at(out, 0, 3) == Color::fromHex(0x112233));
}

TEST_CASE("render: zoom 2 with nearest gives 2x2 blocks") {
    // Nearest: pixel-exact (painting masks per pixel), also Auto with the enhanced upscaling off
    for (bool autoMode : {false, true}) {
        BoxFixture f(patternImage(3, 2), {6, 4});
        if (autoMode)
            f.box.zoom.enhancedUpscaling = false;
        else
            f.box.zoom.interpolation = Interpolation::Nearest; // (enhancedUpscaling stays on: no effect)
        f.box.zoom.zoomAt({0, 0}, 2.0);
        const Image out = f.box.renderToImage();
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 6; ++x)
                CHECK(at(out, x, y) == f.box.layers[0].image().pixelColor(x / 2, y / 2));
    }
}

TEST_CASE("render: enhanced upscaling (Auto above 100 %) is smooth, without halos, and follows the image") {
    // a hard edge (40 | 220) and a soft gradient
    Image img(16, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) {
            const std::uint8_t v = x < 8 ? static_cast<std::uint8_t>(40 + x * 4) : 220;
            img.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    BoxFixture f(img, {128, 64});
    CHECK(f.box.zoom.enhancedUpscaling);
    f.box.zoom.zoomAt({0, 0}, 8.0);
    const Image out = f.box.renderToImage();
    // the gradient: no 8-pixel blocks any more, values between the neighbors
    int distinct = 0;
    for (int x = 1; x < 56; ++x)
        distinct += at(out, x, 20).g != at(out, x - 1, 20).g;
    CHECK(distinct > 20);
    // no halos: nothing below 40 or above 220 anywhere
    int lo = 255, hi = 0;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 128; ++x) {
            lo = std::min(lo, static_cast<int>(at(out, x, y).g));
            hi = std::max(hi, static_cast<int>(at(out, x, y).g));
        }
    CHECK(lo >= 40);
    CHECK(hi <= 220);
    // the edge stays steep: from the dark side to full brightness within 2 source pixels
    CHECK(at(out, 8 * 7, 20).g < 80);
    CHECK(at(out, 8 * 9, 20).g == 220);
    // the image changes: the raster follows
    f.box.layers[0].setImage(solidImage(16, 8, Color::fromRgb(9, 99, 199)));
    CHECK(at(f.box.renderToImage(), 30, 30) == Color::fromRgb(9, 99, 199));
    // Nearest wins: pixels
    f.box.zoom.interpolation = Interpolation::Nearest;
    f.box.layers[0].setImage(img);
    const Image px = f.box.renderToImage();
    CHECK(at(px, 8, 20) == at(px, 15, 20));
    CHECK(at(px, 8, 20) == img.pixelColor(1, 2));
}

TEST_CASE("render: pan offset shifts the image") {
    BoxFixture f(patternImage(3, 3), {6, 6});
    f.box.zoom.offsetX = 2.0;
    f.box.zoom.offsetY = 1.0;
    const Image out = f.box.renderToImage();
    CHECK(at(out, 2, 1) == f.box.layers[0].image().pixelColor(0, 0));
    CHECK(at(out, 4, 3) == f.box.layers[0].image().pixelColor(2, 2));
    CHECK(at(out, 1, 1) == f.box.backgroundColor.get());
}

TEST_CASE("render: checkerboard and solid color behind transparent pixels") {
    BoxFixture f(solidImage(16, 16, Color::fromRgba(0, 0, 0, 0)), {16, 16});
    f.box.checkerSize = 4;
    Image out = f.box.renderToImage();
    CHECK(at(out, 0, 0) == f.box.checkerColor1.get());
    CHECK(at(out, 4, 0) == f.box.checkerColor2.get());
    CHECK(at(out, 4, 4) == f.box.checkerColor1.get());
    CHECK(at(out, 3, 7) == f.box.checkerColor2.get());

    f.box.transparencyBackground = TransparencyBackground::SolidColor;
    f.box.transparencyColor = Color::fromHex(0x00FF00);
    out = f.box.renderToImage();
    CHECK(at(out, 5, 9) == Color::fromHex(0x00FF00));
}

TEST_CASE("render: layers are stacked bottom to top with opacity") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({2, 1});
    box.transparencyBackground = TransparencyBackground::SolidColor;
    box.transparencyColor = Color::fromRgb(0, 0, 0);
    box.layers.add().setImage(solidImage(2, 1, Color::fromRgb(255, 0, 0)));
    Layer& top = box.layers.add();
    top.setImage(solidImage(1, 1, Color::fromRgb(0, 0, 255)));
    top.opacity = 0.5;

    const Image out = box.renderToImage();
    const Color mixed = at(out, 0, 0);
    CHECK_NEAR(mixed.r, 127, 1);
    CHECK_EQ(mixed.g, 0);
    CHECK_NEAR(mixed.b, 128, 1);
    CHECK(at(out, 1, 0) == Color::fromRgb(255, 0, 0)); // top layer is only 1 px wide

    top.visible = false;
    CHECK(at(box.renderToImage(), 0, 0) == Color::fromRgb(255, 0, 0));
}

TEST_CASE("render: semi-transparent pixel over the backdrop") {
    BoxFixture f(solidImage(1, 1, Color::fromRgba(255, 255, 255, 128)), {1, 1});
    f.box.transparencyBackground = TransparencyBackground::SolidColor;
    f.box.transparencyColor = Color::fromRgb(0, 0, 0);
    const Color c = at(f.box.renderToImage(), 0, 0);
    CHECK_NEAR(c.r, 128, 1);
    CHECK_EQ(c.a, 255);
}

TEST_CASE("render: bilinear below 100 % blends neighbors") {
    Image img(2, 2); // at 50 % one target pixel covers 2x2 source pixels
    for (int y = 0; y < 2; ++y) {
        img.setPixelColor(0, y, Color::fromRgb(0, 0, 0));
        img.setPixelColor(1, y, Color::fromRgb(200, 200, 200));
    }
    BoxFixture f(std::move(img), {1, 1});
    f.box.zoom.zoomAt({0, 0}, 0.5); // one target pixel covers both source pixels
    CHECK(f.box.zoom.interpolation == Interpolation::Auto);
    const Color c = at(f.box.renderToImage(), 0, 0);
    CHECK_NEAR(c.r, 100, 1);
    f.box.zoom.interpolation = Interpolation::Nearest;
    const Color n = at(f.box.renderToImage(), 0, 0);
    CHECK(n.r == 0 || n.r == 200);
}

TEST_CASE("render: render() ignores invalid targets") {
    BoxFixture f(patternImage(2, 2));
    f.box.render({nullptr, 10, 10, 40});
    std::uint8_t buf[16] = {};
    f.box.render({buf, 2, 2, 4}); // stride too small
    CHECK(buf[0] == 0);
}

TEST_CASE("render: composite and save as PNG round trip") {
    LoupeMediaBox box;
    box.layers.add().setImage(patternImage(5, 4));
    Layer& top = box.layers.add();
    top.setImage(solidImage(2, 2, Color::fromRgba(10, 20, 30, 128)));

    const Image comp = box.composite();
    REQUIRE(comp.size() == (Size{5, 4}));
    CHECK(at(comp, 4, 3) == box.layers[0].image().pixelColor(4, 3));

    const std::string path = (std::filesystem::temp_directory_path() / "lmb_test_composite.png").string();
    std::string error;
    REQUIRE(box.save(path, PngSaveOptions(), &error));
    const Image back = Image::load(path, &error);
    REQUIRE(!back.isNull());
    REQUIRE(back.size() == comp.size());
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 5; ++x) {
            const Color a = at(comp, x, y), b = at(back, x, y);
            CHECK_EQ(a.a, b.a);
            CHECK_NEAR(a.r, b.r, 1);
            CHECK_NEAR(a.g, b.g, 1);
            CHECK_NEAR(a.b, b.b, 1);
        }
    std::remove(path.c_str());

    LoupeMediaBox empty;
    CHECK(!empty.save(path, PngSaveOptions(), &error));
}

TEST_CASE("render: large targets (rendered on several threads) are pixel exact") {
    // 1500x900 with 3 layers is above the threshold for threaded rendering.
    Image base(1500, 900);
    for (int y = 0; y < 900; ++y)
        for (int x = 0; x < 1500; ++x)
            base.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y),
                                                    static_cast<std::uint8_t>(x ^ y)));
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({1500, 900});
    box.layers.add().setImage(base);
    box.layers.add().setImage(solidImage(1500, 900, Color::fromRgba(0, 0, 0, 0)));
    box.layers.add().setImage(solidImage(1500, 900, Color::fromRgba(0, 0, 0, 0)));
    const Image out = box.renderToImage();
    REQUIRE(out.size() == base.size());
    bool same = true;
    for (int y = 0; y < 900 && same; ++y)
        same = std::memcmp(out.scanLine(y), base.scanLine(y), static_cast<std::size_t>(base.stride())) == 0;
    CHECK(same);
}

TEST_CASE("render: zoomed out, fine patterns average out instead of aliasing (mipmaps)") {
    // 1-pixel black/white stripes; at 25 % every target pixel covers 4 stripes.
    Image stripes(400, 200);
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 400; ++x)
            stripes.setPixelColor(x, y, (x % 2) ? Color::fromRgb(255, 255, 255) : Color::fromRgb(0, 0, 0));
    BoxFixture f(std::move(stripes), {100, 50});
    f.box.zoom.zoomAt({0, 0}, 0.25);
    const Image out = f.box.renderToImage();
    int minV = 255, maxV = 0;
    for (int y = 5; y < 45; ++y)
        for (int x = 5; x < 95; ++x) {
            const int v = at(out, x, y).r;
            minV = std::min(minV, v);
            maxV = std::max(maxV, v);
        }
    CHECK(minV >= 120);
    CHECK(maxV <= 136);

    // Nearest keeps hard pixels (no mipmaps): only black or white
    f.box.zoom.interpolation = Interpolation::Nearest;
    const Color n = at(f.box.renderToImage(), 10, 10);
    CHECK(n.r == 0 || n.r == 255);
}

TEST_CASE("render: mipmaps follow image changes") {
    BoxFixture f(solidImage(64, 64, Color::fromRgb(255, 0, 0)), {16, 16});
    f.box.zoom.zoomAt({0, 0}, 0.25);
    CHECK(at(f.box.renderToImage(), 8, 8) == Color::fromRgb(255, 0, 0));
    f.box.layers[0].setImage(solidImage(64, 64, Color::fromRgb(0, 0, 255)));
    CHECK(at(f.box.renderToImage(), 8, 8) == Color::fromRgb(0, 0, 255));
}

