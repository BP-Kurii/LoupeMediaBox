#include <cstdlib>
#include <string>
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;

namespace {

// Renders `top` with `mode` over an opaque `bottom` (1x1 each) and returns the pixel.
Color blend(Color bottom, Color top, BlendMode mode, double opacity = 1.0) {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({1, 1});
    box.transparencyBackground = TransparencyBackground::SolidColor;
    box.transparencyColor = Color::fromRgba(0, 0, 0, 0); // transparent backdrop below the layers
    box.layers.add().setImage(testutil::solidImage(1, 1, bottom));
    Layer& l = box.layers.add();
    l.setImage(testutil::solidImage(1, 1, top));
    l.blendMode = mode;
    l.opacity = opacity;
    return box.renderToImage().pixelColor(0, 0);
}

bool near(Color a, Color b, int tol = 1) {
    return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol && std::abs(a.b - b.b) <= tol &&
           std::abs(a.a - b.a) <= tol;
}

#define CHECK_COLOR(actual, expected)                                                                      \
    do {                                                                                                   \
        const Color lmbA = (actual), lmbE = (expected);                                                    \
        if (!near(lmbA, lmbE))                                                                             \
            ::lmbtest::fail(__FILE__, __LINE__,                                                            \
                            #actual ": got " + std::to_string(lmbA.r) + "," + std::to_string(lmbA.g) + "," + \
                                std::to_string(lmbA.b) + "," + std::to_string(lmbA.a) + " expected " +     \
                                std::to_string(lmbE.r) + "," + std::to_string(lmbE.g) + "," +              \
                                std::to_string(lmbE.b) + "," + std::to_string(lmbE.a));                    \
    } while (0)

const Color kA = Color::fromRgb(100, 200, 250); // backdrop
const Color kB = Color::fromRgb(200, 100, 50);  // source

} // namespace

TEST_CASE("blend: separable modes match the W3C formulas") {
    auto m = [](int b, int s) { return static_cast<std::uint8_t>((b * s + 127) / 255); };
    CHECK_COLOR(blend(kA, kB, BlendMode::Normal), kB);
    CHECK_COLOR(blend(kA, kB, BlendMode::Multiply), Color::fromRgb(m(100, 200), m(200, 100), m(250, 50)));
    auto scr = [&](int b, int s) { return static_cast<std::uint8_t>(b + s - m(b, s)); };
    CHECK_COLOR(blend(kA, kB, BlendMode::Screen), Color::fromRgb(scr(100, 200), scr(200, 100), scr(250, 50)));
    CHECK_COLOR(blend(kA, kB, BlendMode::Darken), Color::fromRgb(100, 100, 50));
    CHECK_COLOR(blend(kA, kB, BlendMode::Lighten), Color::fromRgb(200, 200, 250));
    CHECK_COLOR(blend(kA, kB, BlendMode::Difference), Color::fromRgb(100, 100, 200));
    CHECK_COLOR(blend(kA, kB, BlendMode::Exclusion),
                Color::fromRgb(static_cast<std::uint8_t>(100 + 200 - 2 * m(100, 200)),
                               static_cast<std::uint8_t>(200 + 100 - 2 * m(200, 100)),
                               static_cast<std::uint8_t>(250 + 50 - 2 * m(250, 50))));
    CHECK_COLOR(blend(kA, kB, BlendMode::LinearDodge), Color::fromRgb(255, 255, 255));
    CHECK_COLOR(blend(kA, kB, BlendMode::LinearBurn), Color::fromRgb(45, 45, 45));
    CHECK_COLOR(blend(kA, kB, BlendMode::Subtract), Color::fromRgb(0, 100, 200));
    // Overlay = HardLight with swapped layers; HardLight: s <= 0.5 ? multiply(b, 2s) : screen(b, 2s - 1)
    CHECK_COLOR(blend(Color::fromRgb(64, 192, 128), Color::fromRgb(128, 128, 128), BlendMode::Overlay),
                Color::fromRgb(64, 192, 128)); // 50 % gray is neutral for Overlay
    CHECK_COLOR(blend(Color::fromRgb(128, 128, 128), Color::fromRgb(64, 192, 128), BlendMode::HardLight),
                Color::fromRgb(64, 192, 128));
    // Dodge/Burn edge cases
    CHECK_COLOR(blend(Color::fromRgb(0, 128, 255), Color::fromRgb(255, 255, 255), BlendMode::ColorDodge),
                Color::fromRgb(0, 255, 255));
    CHECK_COLOR(blend(Color::fromRgb(255, 128, 0), Color::fromRgb(0, 0, 0), BlendMode::ColorBurn),
                Color::fromRgb(255, 0, 0));
    CHECK_COLOR(blend(Color::fromRgb(100, 100, 100), Color::fromRgb(200, 0, 50), BlendMode::Divide),
                Color::fromRgb(128, 255, 255));
}

TEST_CASE("blend: neutral colors") {
    const Color c = Color::fromRgb(37, 150, 222);
    CHECK_COLOR(blend(c, Color::fromRgb(255, 255, 255), BlendMode::Multiply), c);
    CHECK_COLOR(blend(c, Color::fromRgb(0, 0, 0), BlendMode::Screen), c);
    CHECK_COLOR(blend(c, Color::fromRgb(128, 128, 128), BlendMode::SoftLight), c);
    CHECK_COLOR(blend(c, c, BlendMode::Difference), Color::fromRgb(0, 0, 0));
}

TEST_CASE("blend: non-separable modes (Hue, Saturation, Color, Luminosity)") {
    const Color red = Color::fromRgb(255, 0, 0);
    // Color: gray source keeps only the backdrop luminance -> gray with Lum(red) = 0.3
    CHECK_COLOR(blend(red, Color::fromRgb(128, 128, 128), BlendMode::Color), Color::fromRgb(77, 77, 77));
    // Luminosity: red with the luminance 0.5 of the gray source (clipped): (1.0, 0.286, 0.286)
    CHECK_COLOR(blend(red, Color::fromRgb(128, 128, 128), BlendMode::Luminosity), Color::fromRgb(255, 73, 73));
    // Hue: blue hue on red, keeping red's saturation and luminance: (0.2135, 0.2135, 1.0)
    CHECK_COLOR(blend(red, Color::fromRgb(0, 0, 255), BlendMode::Hue), Color::fromRgb(54, 54, 255));
    // Saturation: a gray source removes all saturation -> gray with the backdrop luminance
    CHECK_COLOR(blend(red, Color::fromRgb(90, 90, 90), BlendMode::Saturation), Color::fromRgb(77, 77, 77));
}

TEST_CASE("blend: opacity and transparency") {
    // 50 % multiply = halfway between backdrop and full multiply
    const Color full = blend(kA, kB, BlendMode::Multiply);
    const Color half = blend(kA, kB, BlendMode::Multiply, 0.5);
    CHECK(std::abs(half.r - (kA.r + full.r) / 2) <= 1);
    CHECK(std::abs(half.b - (kA.b + full.b) / 2) <= 1);

    // over a transparent backdrop every mode shows the source unchanged
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({1, 1});
    box.transparencyBackground = TransparencyBackground::SolidColor;
    box.transparencyColor = Color::fromRgba(0, 0, 0, 0);
    Layer& l = box.layers.add();
    l.setImage(testutil::solidImage(1, 1, kB));
    for (int i = 0; i < kBlendModeCount; ++i) {
        l.blendMode = static_cast<BlendMode>(i);
        CHECK_COLOR(box.renderToImage().pixelColor(0, 0), kB);
    }
}

TEST_CASE("blend: style changes fire onLayerStyleChange and names exist") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    int events = 0;
    box.onLayerStyleChange.connect([&](Layer&) { ++events; });
    l.blendMode = BlendMode::Screen;
    l.blendMode = BlendMode::Screen; // no change
    l.opacity = 0.5;
    l.blendMode = static_cast<BlendMode>(200); // invalid: ignored
    CHECK_EQ(events, 2);
    CHECK(l.blendMode == BlendMode::Screen);
    CHECK_EQ(std::string(blendModeName(BlendMode::SoftLight)), std::string("SoftLight"));
    CHECK_EQ(std::string(blendModeName(static_cast<BlendMode>(99))), std::string("Unknown"));
}
