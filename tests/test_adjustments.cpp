// Layer adjustments (lmb/adjustments.h).

#include <cmath>
#include <algorithm>
#include <atomic>
#include <thread>
#include <cstdlib>
#include <random>

#include "adjust.h"
#include "render_pool.h"
#include "media/deblur.h"
#include "box_impl.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::patternImage;
using testutil::solidImage;

namespace {
Color adjusted(Color c, const AdjustmentSettings& s) {
    Image img = solidImage(1, 1, c);
    detail::applyAdjustments(img, s);
    return img.pixelColor(0, 0);
}
bool near(Color a, Color b, int tol = 1) {
    return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol && std::abs(a.b - b.b) <= tol && std::abs(a.a - b.a) <= tol;
}
AdjustmentSettings with(void (*f)(AdjustmentSettings&)) {
    AdjustmentSettings s;
    f(s);
    return s;
}
} // namespace

TEST_CASE("adjustments: brightness, contrast, gamma per channel") {
    CHECK(adjusted(Color::fromRgb(100, 0, 255), with([](AdjustmentSettings& s) { s.brightness = 0.2; })) == Color::fromRgb(151, 51, 255));
    CHECK(adjusted(Color::fromRgb(255, 0, 128), with([](AdjustmentSettings& s) { s.contrast = 0.5; })) == Color::fromRgb(191, 64, 128));
    CHECK(adjusted(Color::fromRgb(64, 0, 255), with([](AdjustmentSettings& s) { s.gamma = 2.0; })) == Color::fromRgb(128, 0, 255));
    CHECK(adjusted(Color::fromRgb(10, 128, 250), with([](AdjustmentSettings& s) { s.contrast = 0.0; })) == Color::fromRgb(128, 128, 128));
    // the identity changes nothing, also with alpha
    CHECK(adjusted(Color::fromRgba(200, 100, 50, 128), {}) == solidImage(1, 1, Color::fromRgba(200, 100, 50, 128)).pixelColor(0, 0));
}

TEST_CASE("adjustments: saturation and hue in YCbCr, threshold by luma") {
    // saturation 0: the BT.601 luma on all channels (200, 100, 50 -> 124.2)
    CHECK(near(adjusted(Color::fromRgb(200, 100, 50), with([](AdjustmentSettings& s) { s.saturation = 0.0; })), Color::fromRgb(124, 124, 124)));
    // gray stays gray under any hue and saturation
    AdjustmentSettings hs;
    hs.hue = 77;
    hs.saturation = 3;
    CHECK(near(adjusted(Color::fromRgb(90, 90, 90), hs), Color::fromRgb(90, 90, 90)));
    // hue 180 mirrors the chroma around the luma (Y = 111.96): R 140 -> 84, G/B 100 -> 124
    CHECK(near(adjusted(Color::fromRgb(140, 100, 100), with([](AdjustmentSettings& s) { s.hue = 180; })), Color::fromRgb(84, 124, 124)));
    // saturation 2 doubles the distance from the luma
    const Color s2 = adjusted(Color::fromRgb(140, 100, 100), with([](AdjustmentSettings& s) { s.saturation = 2; }));
    CHECK(near(s2, Color::fromRgb(168, 88, 88), 2));
    // threshold: luma >= level is white, the rest black (alpha kept)
    AdjustmentSettings t;
    t.threshold = true;
    CHECK(adjusted(Color::fromRgb(140, 140, 140), t) == Color::fromRgb(255, 255, 255));
    CHECK(adjusted(Color::fromRgb(100, 100, 100), t) == Color::fromRgb(0, 0, 0));
    t.thresholdLevel = 0.3; // 76.5
    CHECK(adjusted(Color::fromRgb(100, 100, 100), t) == Color::fromRgb(255, 255, 255));
    CHECK(adjusted(Color::fromRgba(100, 100, 100, 100), t) == Color::fromRgba(255, 255, 255, 100));
    CHECK(adjusted(Color::fromRgba(1, 2, 3, 0), t).a == 0);
}

TEST_CASE("adjustments: semi-transparent pixels are adjusted in straight color") {
    const Color c = adjusted(Color::fromRgba(100, 0, 200, 128), with([](AdjustmentSettings& s) { s.brightness = 0.2; }));
    CHECK(near(c, Color::fromRgba(151, 51, 251, 128), 2));
}

TEST_CASE("adjustments: properties clamp, wrap the hue and fire one event per change") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    int events = 0;
    box.onLayerAdjustmentChange.connect([&](Layer& x) {
        CHECK(&x == &l);
        ++events;
    });
    Adjustments& a = l.adjustments;
    CHECK(a.enabled);
    CHECK(!a.isActive());
    a.brightness = 5;
    CHECK_EQ(a.brightness.get(), 1.0);
    a.brightness = 1; // unchanged
    CHECK_EQ(events, 1);
    a.hue = 270;
    CHECK_EQ(a.hue.get(), -90.0);
    a.hue = -540;
    CHECK_EQ(a.hue.get(), 180.0);
    a.gamma = 0;
    CHECK_EQ(a.gamma.get(), 0.1);
    a.contrast = std::nan("");
    CHECK_EQ(a.contrast.get(), 1.0); // NaN: the default
    CHECK(a.isActive());
    a.enabled = false;
    CHECK(!a.isActive());
    CHECK_EQ(a.brightness.get(), 1.0); // the values stay
    const int before = events;
    AdjustmentSettings s;
    s.saturation = 2;
    s.threshold = true;
    a.setSettings(s);
    CHECK_EQ(events, before + 1);
    CHECK(a.settings() == s);
    a.reset();
    CHECK(a.settings() == AdjustmentSettings{});
    CHECK_EQ(events, before + 2);
}

TEST_CASE("adjustments: the view shows the adjusted layer, image() and other layers stay") {
    testutil::BoxFixture f(solidImage(40, 30, Color::fromRgb(100, 100, 100)));
    Layer& l = f.box.layers[0];
    l.adjustments.brightness = 0.2;
    Image out = f.box.renderToImage();
    CHECK(out.pixelColor(5, 5) == Color::fromRgb(151, 151, 151));
    CHECK(l.image().pixelColor(5, 5) == Color::fromRgb(100, 100, 100)); // non-destructive
    l.adjustments.enabled = false;
    CHECK(f.box.renderToImage().pixelColor(5, 5) == Color::fromRgb(100, 100, 100));
    l.adjustments.enabled = true;
    // a new image is adjusted too
    l.setImage(solidImage(40, 30, Color::fromRgb(0, 0, 0)));
    CHECK(f.box.renderToImage().pixelColor(5, 5) == Color::fromRgb(51, 51, 51));
    // zoomed out: the mipmaps come from the adjusted image
    f.box.zoom.zoomTo(0.25);
    CHECK(near(f.box.renderToImage().pixelColor(int(f.box.zoom.offsetX.get()) + 2, int(f.box.zoom.offsetY.get()) + 2),
               Color::fromRgb(51, 51, 51)));
    // composite() and saving see the adjustments
    CHECK(f.box.composite().pixelColor(1, 1) == Color::fromRgb(51, 51, 51));
    CHECK(l.composite().pixelColor(1, 1) == Color::fromRgb(51, 51, 51));
}

TEST_CASE("adjustments: animation frames are adjusted as they come") {
    LoupeMediaBox box;
    double now = 10.0;
    detail::BoxAccess::impl(box).clock = [&] { return now; };
    box.zoom.fitOnLoad = false;
    box.setViewportSize({64, 64});
    Layer& l = box.layers.add();
    REQUIRE(l.load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    l.adjustments.saturation = 0.0;
    auto gray = [&] {
        const Image img = box.renderToImage();
        for (int y = 0; y < l.size().height; y += 3)
            for (int x = 0; x < l.size().width; x += 3) {
                const Color c = img.pixelColor(x, y);
                if (std::abs(c.r - c.g) > 2 || std::abs(c.g - c.b) > 2)
                    return false;
            }
        return true;
    };
    CHECK(gray());
    const auto version = detail::LayerAccess::renderVersion(l);
    box.controlPanel.currentTime = box.controlPanel.duration() * 0.7;
    box.tick();
    CHECK(detail::LayerAccess::renderVersion(l) != version); // another frame
    CHECK(gray());
}

TEST_CASE("adjustments: vector layers are adjusted at every zoom") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({300, 300});
    Layer& l = box.layers.add();
    REQUIRE(l.load(LMB_TEST_DATA_DIR "/svg/shapes.svg"));
    REQUIRE(l.isVector());
    l.adjustments.threshold = true;
    // 100 %: the drawing itself; the red rect (luma ~97) turns black
    CHECK(box.renderToImage().pixelColor(30, 30) == Color::fromRgb(0, 0, 0));
    CHECK(l.composite().pixelColor(30, 30) == Color::fromRgb(0, 0, 0));
    // 200 %: the vector raster is rendered again and adjusted
    box.zoom.zoomTo(2.0);
    box.zoom.offsetX = 0.0;
    box.zoom.offsetY = 0.0;
    CHECK(box.renderToImage().pixelColor(60, 60) == Color::fromRgb(0, 0, 0));
    double ox = 0, oy = 0;
    const Image* v = detail::LayerAccess::vectorRaster(l, 2.0, 0.0, 0.0, box.viewportSize(), ox, oy);
    REQUIRE(v != nullptr);
    int opaque = 0;
    for (int y = 0; y < v->height(); y += 3)
        for (int x = 0; x < v->width(); x += 3) {
            const Color c = v->pixelColor(x, y);
            if (c.a == 255) {
                ++opaque;
                CHECK((c.r == 0 || c.r == 255) && c.r == c.g && c.g == c.b);
            }
        }
    CHECK(opaque > 100);
    // switched off: the colors are back
    l.adjustments.enabled = false;
    CHECK(box.renderToImage().pixelColor(60, 60) == Color::fromRgb(0xcc, 0x33, 0x33));
}

// ---- rotation, sharpening, film grain ------------------------------------------

namespace {
Image pattern3x2() { // distinct colors: (x, y) -> r = 10 + x * 40, g = 10 + y * 100
    Image img(3, 2);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 3; ++x)
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(10 + x * 40), static_cast<std::uint8_t>(10 + y * 100), 0));
    return img;
}
Color at(const Image& img, int x, int y) { return img.pixelColor(x, y); }
} // namespace

TEST_CASE("rotation: the layer turns clockwise, size() follows, image() stays") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({10, 10});
    box.document.setSize({3, 3}); // room for the turned layer (a layer's turn never changes the document)
    Layer& l = box.layers.add();
    l.setImage(pattern3x2());
    int events = 0;
    box.onLayerRotationChange.connect([&](Layer&) { ++events; });
    l.rotation = Rotation::Rotate90;
    CHECK_EQ(events, 1);
    CHECK(l.size() == (Size{2, 3}));
    CHECK(box.contentSize() == (Size{3, 3})); // the document stays
    CHECK(l.image().size() == (Size{3, 2}));
    // 90 clockwise: display (u, v) shows source (v, H - 1 - u)
    Image c = box.composite();
    CHECK(at(c, 0, 0) == at(l.image(), 0, 1));
    CHECK(at(c, 1, 0) == at(l.image(), 0, 0));
    CHECK(at(c, 0, 2) == at(l.image(), 2, 1));
    l.rotation = Rotation::Rotate180;
    c = box.composite();
    CHECK(c.size() == (Size{3, 3}));
    CHECK(at(c, 0, 0) == at(l.image(), 2, 1));
    l.rotation = Rotation::Rotate270;
    c = box.composite();
    CHECK(at(c, 0, 0) == at(l.image(), 2, 0));
    CHECK(at(c, 1, 2) == at(l.image(), 0, 1));
    l.rotation = static_cast<Rotation>(7); // invalid: ignored
    CHECK(l.rotation == Rotation::Rotate270);
    // with adjustments on top
    l.adjustments.brightness = 0.2;
    c = box.composite();
    CHECK(at(c, 0, 0) == Color::fromRgb(10 + 80 + 51, 10 + 51, 51));
    l.rotation = Rotation::None;
    CHECK(at(box.composite(), 0, 0) == Color::fromRgb(10 + 51, 10 + 51, 51));
    CHECK_EQ(events, 4);
}

TEST_CASE("rotation: document.turn turns the picture, markers and the view's center; a layer's turn doesn't") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({100, 100});
    Layer& l = box.layers.add();
    l.setImage(solidImage(200, 100, Color::fromRgb(1, 2, 3)));
    Marker& m = *box.markers.add(150, 20);
    box.zoom.zoomTo(2.0);
    box.zoom.offsetX = 50 - 150 * 2.0; // image point (150, 20) in the middle
    box.zoom.offsetY = 50 - 20 * 2.0;
    l.rotation = Rotation::Rotate90; // the layer alone: markers, view and document stay
    CHECK_NEAR(m.x.get(), 150.0, 1e-9);
    CHECK(box.document.size() == (Size{200, 100}));
    l.rotation = Rotation::None;
    box.document.turn(1); // (x, y) -> (H - y, x) = (80, 150)
    CHECK(box.document.size() == (Size{100, 200}));
    CHECK(l.rotation == Rotation::Rotate90);
    CHECK_NEAR(m.x.get(), 80.0, 1e-9);
    CHECK_NEAR(m.y.get(), 150.0, 1e-9);
    CHECK_NEAR(box.zoom.offsetX.get(), 50 - 80 * 2.0, 1e-6);
    CHECK_NEAR(box.zoom.offsetY.get(), 50 - 150 * 2.0, 1e-6);
    box.document.turn(-1); // back
    CHECK(l.rotation == Rotation::None);
    CHECK_NEAR(m.x.get(), 150.0, 1e-9);
    CHECK_NEAR(m.y.get(), 20.0, 1e-9);
    // a smaller layer on top doesn't move them
    Layer& small = box.layers.add();
    small.setImage(solidImage(10, 10, Color::fromRgb(9, 9, 9)));
    small.rotation = Rotation::Rotate90;
    CHECK_NEAR(m.x.get(), 150.0, 1e-9);
}

TEST_CASE("rotation: pixel and vector masks turn with the layer") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    Layer& l = box.layers.add();
    l.setImage(solidImage(4, 2, Color::fromRgb(200, 0, 0)));
    Image mask(4, 2); // the left half visible
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 4; ++x)
            mask.setPixelColor(x, y, x < 2 ? Color::fromRgb(255, 255, 255) : Color::fromRgb(0, 0, 0));
    l.setMask(mask);
    box.document.turn(1); // the left half is now on top
    Image c = box.composite();
    REQUIRE(c.size() == (Size{2, 4}));
    CHECK(at(c, 0, 0).a == 255 && at(c, 1, 1).a == 255);
    CHECK(at(c, 0, 2).a == 0 && at(c, 1, 3).a == 0);
    l.clearMask();
    VectorPath p;
    p.addRect({0, 0, 2, 2});
    l.setVectorMask(p);
    c = box.composite();
    CHECK(at(c, 0, 0).a == 255 && at(c, 1, 1).a == 255);
    CHECK(at(c, 0, 2).a == 0 && at(c, 1, 3).a == 0);
}

TEST_CASE("rotation: vector layers turn at every zoom") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({300, 400});
    Layer& l = box.layers.add();
    REQUIRE(l.load(LMB_TEST_DATA_DIR "/svg/shapes.svg")); // 160 x 120, red rect at 5..65 x 5..45
    box.document.turn(1); // source (30, 30) -> (120 - 30, 30) = (90, 30)
    CHECK(l.size() == (Size{120, 160}));
    // the small image turned around its center on screen: (80, 60) stays
    CHECK_NEAR(box.zoom.offsetX.get(), 20.0, 1e-9);
    CHECK_NEAR(box.zoom.offsetY.get(), -20.0, 1e-9);
    CHECK(box.renderToImage().pixelColor(90 + 20, 30 - 20) == Color::fromRgb(0xcc, 0x33, 0x33));
    box.zoom.zoomTo(2.0);
    box.zoom.offsetX = 0.0;
    box.zoom.offsetY = 0.0;
    const Image img = box.renderToImage();
    CHECK(img.pixelColor(180, 60) == Color::fromRgb(0xcc, 0x33, 0x33));
    CHECK(img.pixelColor(10, 10) != Color::fromRgb(0xcc, 0x33, 0x33)); // (source (5, 115): the line area, not red)
}

TEST_CASE("sharpen: an unsharp mask on the luma overshoots at edges, flat areas stay") {
    Image img(40, 9);
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 40; ++x)
            img.setPixelColor(x, y, x < 20 ? Color::fromRgb(100, 100, 100) : Color::fromRgb(150, 150, 150));
    AdjustmentSettings s;
    s.sharpen = 1.0;
    s.sharpenRadius = 1.5;
    Image out;
    detail::applyAdjustments(img, out, s);
    CHECK(at(out, 2, 4) == Color::fromRgb(100, 100, 100));
    CHECK(at(out, 37, 4) == Color::fromRgb(150, 150, 150));
    CHECK(at(out, 19, 4).r < 95);
    CHECK(at(out, 20, 4).r > 155);
    const Color e = at(out, 19, 4);
    CHECK(e.r == e.g && e.g == e.b); // gray stays gray
    // stronger = more overshoot
    s.sharpen = 2.0;
    Image out2;
    detail::applyAdjustments(img, out2, s);
    CHECK(at(out2, 19, 4).r < at(out, 19, 4).r);
    // semi-transparent pixels stay valid premultiplied colors
    Image t(20, 3);
    for (int x = 0; x < 20; ++x)
        for (int y = 0; y < 3; ++y)
            t.setPixelColor(x, y, Color::fromRgba(x < 10 ? 20 : 250, 30, 30, 120));
    s.sharpen = 5.0;
    detail::applyAdjustments(t, s);
    for (int x = 0; x < 20; ++x) {
        const std::uint8_t* p = t.scanLine(1) + x * 4;
        CHECK(p[0] <= p[3] && p[1] <= p[3] && p[2] <= p[3]);
    }
}

TEST_CASE("grain: Gaussian luma noise with the set variance, the same per seed") {
    const Image flat = solidImage(128, 128, Color::fromRgb(128, 128, 128));
    AdjustmentSettings s;
    s.grainVariance = 25.0; // sd 5
    Image a, b, c;
    detail::applyAdjustments(flat, a, s, 1);
    detail::applyAdjustments(flat, b, s, 1);
    detail::applyAdjustments(flat, c, s, 2);
    double sum = 0, sq = 0;
    bool sameAB = true, sameAC = true, gray = true;
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            const Color p = at(a, x, y);
            sum += p.r;
            sq += (p.r - 128.0) * (p.r - 128.0);
            sameAB = sameAB && p == at(b, x, y);
            sameAC = sameAC && p == at(c, x, y);
            gray = gray && p.r == p.g && p.g == p.b;
        }
    const double n = 128.0 * 128.0;
    CHECK_NEAR(sum / n, 128.0, 0.3);
    CHECK_NEAR(std::sqrt(sq / n), 5.0, 0.3);
    CHECK(sameAB);
    CHECK(!sameAC);
    CHECK(gray);
}

TEST_CASE("grain: a layer's still image keeps its grain, video frames get new grain") {
    LoupeMediaBox box;
    double now = 10.0;
    detail::BoxAccess::impl(box).clock = [&] { return now; };
    box.zoom.fitOnLoad = false;
    box.setViewportSize({64, 64});
    Layer& l = box.layers.add();
    REQUIRE(l.load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    l.adjustments.grainVariance = 100;
    const Image first = box.composite();
    CHECK(box.composite().pixelColor(3, 3) == first.pixelColor(3, 3)); // the same frame: the same grain
    // layer.image() stays clean
    const Image raw = l.image();
    l.adjustments.enabled = false;
    CHECK(box.composite().pixelColor(3, 3) == raw.pixelColor(3, 3));
}

// ---- denoising and anti-flicker -------------------------------------------------

namespace {
std::uint8_t clamp8i(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }
// gray `level` plus pseudo-random noise of about +-amp (luma only, or per channel)
Image noisy(int w, int h, int level, int amp, unsigned seed, bool colorNoise = false) {
    Image img(w, h);
    unsigned s = seed * 2654435761u + 1u;
    auto rnd = [&] {
        s = s * 1664525u + 1013904223u;
        return static_cast<int>((s >> 16) % static_cast<unsigned>(2 * amp + 1)) - amp;
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int n = rnd();
            const int r = colorNoise ? rnd() : n, b = colorNoise ? rnd() : n;
            img.setPixelColor(x, y, Color::fromRgb(clamp8i(level + r), clamp8i(level + n), clamp8i(level + b)));
        }
    return img;
}
double deviation(const Image& img, int level) {
    double sq = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const Color c = img.pixelColor(x, y);
            sq += (c.g - level) * (c.g - level);
        }
    return std::sqrt(sq / (img.width() * img.height()));
}
} // namespace

TEST_CASE("denoise: the spatial luma filter smooths noise and keeps edges") {
    Image img = noisy(64, 64, 120, 12, 1);
    for (int y = 0; y < 64; ++y) // a strong edge in the right quarter
        for (int x = 48; x < 64; ++x)
            img.setPixelColor(x, y, Color::fromRgb(240, 240, 240));
    AdjustmentSettings s;
    s.denoiseLumaSpatial = 20; // (a difference of 20 levels gets a quarter of the weight)
    Image out;
    detail::applyAdjustments(img, out, s);
    Image left(40, 64), leftOut(40, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 40; ++x) {
            left.setPixelColor(x, y, img.pixelColor(x, y));
            leftOut.setPixelColor(x, y, out.pixelColor(x, y));
        }
    CHECK(deviation(leftOut, 120) < deviation(left, 120) * 0.6);
    CHECK(out.pixelColor(56, 30).g >= 236); // the bright side stays bright
    CHECK(out.pixelColor(47, 30).g <= 140); // and the edge stays an edge
    const Color c = out.pixelColor(20, 20);
    CHECK(std::abs(c.r - c.g) <= 1 && std::abs(c.g - c.b) <= 1); // gray stays gray
}

TEST_CASE("denoise: the chroma filter leaves the luma, gray pixels exact") {
    const Image img = noisy(32, 32, 100, 15, 2); // gray noise: no chroma at all
    AdjustmentSettings s;
    s.denoiseChromaSpatial = 20;
    s.denoiseChromaTemporal = 20;
    Image out;
    detail::applyAdjustments(img, out, s);
    bool same = true;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            same = same && out.pixelColor(x, y) == img.pixelColor(x, y);
    CHECK(same);
    // color noise: smoother after
    const Image col = noisy(32, 32, 128, 20, 3, true);
    Image colOut;
    detail::applyAdjustments(col, colOut, s);
    double before = 0, after = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            const Color a = col.pixelColor(x, y), b = colOut.pixelColor(x, y);
            before += std::abs(a.r - a.g) + std::abs(a.b - a.g);
            after += std::abs(b.r - b.g) + std::abs(b.b - b.g);
        }
    CHECK(after < before * 0.7);
}

TEST_CASE("denoise: the temporal filter averages a still scene over frames, a change passes") {
    AdjustmentSettings s;
    s.denoiseLumaTemporal = 30;
    detail::TemporalState prev, cur;
    double first = 0, last = 0;
    for (unsigned f = 0; f < 8; ++f) {
        const Image frame = noisy(48, 48, 110, 12, 10 + f);
        Image out;
        detail::applyAdjustments(frame, out, s, f, &prev, &cur);
        std::swap(prev, cur);
        if (f == 0) {
            first = deviation(out, 110);
            CHECK_NEAR(first, deviation(frame, 110), 0.01); // no previous frame: unchanged
        }
        last = deviation(out, 110);
    }
    CHECK(last < first * 0.6);
    // a big change (motion, a cut) is hardly held back
    Image out;
    detail::applyAdjustments(solidImage(48, 48, Color::fromRgb(230, 230, 230)), out, s, 9, &prev, &cur);
    CHECK(out.pixelColor(10, 10).g >= 220);
    // another size: starts again
    Image small;
    detail::applyAdjustments(noisy(10, 10, 110, 12, 99), small, s, 10, &prev, &cur);
    CHECK(cur.size == (Size{10, 10}));
}

TEST_CASE("anti-flicker: the mean brightness follows a smoothed mean, a cut starts again") {
    AdjustmentSettings s;
    s.antiFlicker = 10;
    detail::TemporalState prev, cur;
    auto mean = [](const Image& img) {
        double sum = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                sum += img.pixelColor(x, y).g;
        return sum / (img.width() * img.height());
    };
    double minOut = 255, maxOut = 0;
    for (int f = 0; f < 12; ++f) { // flickering between 100 and 120
        const std::uint8_t level = f % 2 ? 120 : 100;
        Image out;
        detail::applyAdjustments(solidImage(32, 32, Color::fromRgb(level, level, level)), out, s, 0, &prev, &cur);
        std::swap(prev, cur);
        if (f >= 4) {
            minOut = std::min(minOut, mean(out));
            maxOut = std::max(maxOut, mean(out));
        }
    }
    CHECK(maxOut - minOut < 6.0); // instead of 20
    Image cut;
    detail::applyAdjustments(solidImage(32, 32, Color::fromRgb(220, 220, 220)), cut, s, 0, &prev, &cur);
    CHECK_NEAR(mean(cut), 220.0, 1.0);
}

TEST_CASE("denoise: layers keep the temporal state per frame; stills only get the spatial part") {
    LoupeMediaBox box;
    double now = 10.0;
    detail::BoxAccess::impl(box).clock = [&] { return now; };
    box.zoom.fitOnLoad = false;
    box.setViewportSize({64, 64});
    // a still image: the temporal filters do nothing
    Layer& still = box.layers.add();
    still.setImage(noisy(20, 20, 100, 10, 5));
    still.adjustments.denoiseLumaTemporal = 30;
    still.adjustments.antiFlicker = 10;
    CHECK(still.composite().pixelColor(3, 3) == still.image().pixelColor(3, 3));
    box.layers.remove(0);
    // an animation: the same frame done again (a setting changed and back) gives the same pixels
    Layer& l = box.layers.add();
    REQUIRE(l.load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    l.adjustments.denoiseLumaTemporal = 30;
    const double step = box.controlPanel.duration() / 3.0;
    box.controlPanel.currentTime = step * 0.5;
    box.tick();
    (void)box.composite();
    box.controlPanel.currentTime = step * 1.5; // the next frame: continuous
    box.tick();
    const Image a = box.composite();
    l.adjustments.brightness = 0.1;
    (void)box.composite();
    l.adjustments.brightness = 0.0;
    const Image b = box.composite();
    bool same = true;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            same = same && a.pixelColor(x, y) == b.pixelColor(x, y);
    CHECK(same);
}

// ---- deblurring (the enhanced still's part) and saving without adjustments ------

namespace {
Image stripes(int w, int h) { // vertical stripes 4 px wide, 60 / 200
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = (x / 4) % 2 ? 200 : 60;
            img.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    return img;
}
// horizontal box blur of `len` pixels (a motion blur along x)
Image boxBlurX(const Image& src, int len) {
    Image out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y)
        for (int x = 0; x < src.width(); ++x) {
            int s = 0;
            for (int k = 0; k < len; ++k)
                s += src.pixelColor(std::clamp(x - len / 2 + k, 0, src.width() - 1), y).g;
            const auto v = static_cast<std::uint8_t>((s + len / 2) / len);
            out.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    return out;
}
double mse(const Image& a, const Image& b) {
    double s = 0;
    int n = 0;
    for (int y = 8; y < a.height() - 8; ++y)
        for (int x = 8; x < a.width() - 8; ++x) {
            const double d = a.pixelColor(x, y).g - b.pixelColor(x, y).g;
            s += d * d;
            ++n;
        }
    return s / n;
}
} // namespace

TEST_CASE("deblur: motion blur along the measured motion gets undone, mostly") {
    const Image sharp = stripes(96, 48);
    const Image blurred = boxBlurX(sharp, 6);
    detail::MotionField field; // 12 px per frame to the right, shutter 0.5 -> a 6 px line
    field.tilesX = 6;
    field.tilesY = 3;
    field.vx.assign(18, 12.0f);
    field.vy.assign(18, 0.0f);
    field.confidence.assign(18, 1.0f);
    detail::DeblurSettings s;
    s.motion = 1.0;
    s.shutter = 0.5;
    Image img = blurred;
    std::atomic<bool> stop{false};
    REQUIRE(detail::deblurStill(img, &field, s, stop));
    std::printf("    motion deblur MSE %.0f -> %.0f\n", mse(blurred, sharp), mse(img, sharp));
    CHECK(mse(img, sharp) < mse(blurred, sharp) * 0.6);
    // without a motion field nothing happens
    Image same = blurred;
    REQUIRE(detail::deblurStill(same, nullptr, s, stop));
    CHECK(mse(same, blurred) == 0.0);
    // stopped: false
    stop = true;
    Image stopped = blurred;
    CHECK(!detail::deblurStill(stopped, &field, s, stop));
}

TEST_CASE("deblur: a Gaussian blur of the given sigma gets undone, mostly") {
    const Image sharp = stripes(64, 32);
    Image blurred(64, 32); // blurred horizontally by hand
    const double sigma = 1.5;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            double s = 0, w = 0;
            for (int k = -5; k <= 5; ++k) {
                const double wk = std::exp(-0.5 * k * k / (sigma * sigma));
                s += wk * sharp.pixelColor(std::clamp(x + k, 0, 63), y).g;
                w += wk;
            }
            const auto v = static_cast<std::uint8_t>(std::lround(s / w));
            blurred.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    detail::DeblurSettings s;
    s.spatial = 1.0;
    s.radius = 1.5;
    Image img = blurred;
    std::atomic<bool> stop{false};
    REQUIRE(detail::deblurStill(img, nullptr, s, stop));
    std::printf("    spatial deblur MSE %.0f -> %.0f\n", mse(blurred, sharp), mse(img, sharp));
    CHECK(mse(img, sharp) < mse(blurred, sharp) * 0.7);
}

TEST_CASE("adjustments: deblurring settings don't touch the shown image directly; saving can leave adjustments out") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    Layer& l = box.layers.add();
    l.setImage(pattern3x2());
    l.adjustments.deblur = 1.0;
    l.adjustments.motionDeblur = 1.0;
    CHECK(!l.adjustments.isActive()); // (only the enhanced still of a paused video gets it)
    CHECK(at(box.composite(), 1, 1) == at(l.image(), 1, 1));
    l.adjustments.brightness = 0.2;
    l.rotation = Rotation::Rotate90;
    box.document.setSize(l.size()); // (the document fits the turned layer)
    const Image with = box.composite();
    const Image without = box.composite(false);
    CHECK(without.size() == (Size{2, 3})); // still turned
    CHECK(at(without, 0, 0) == at(l.image(), 0, 1));
    CHECK(at(with, 0, 0) != at(without, 0, 0));
    CHECK(at(l.composite(false), 1, 0) == at(l.image(), 0, 0));
    PngSaveOptions png;
    png.withAdjustments = false;
    CHECK(png.withAdjustments == false);
    CHECK(PngSaveOptions().withAdjustments); // the default: with
}

// ---- compression artifacts ------------------------------------------------------

namespace {
// 8x8 blocks of a smooth gradient, each block flat (like a coarse JPEG), plus a
// real edge (+80) in the right part. `ox/oy`: where the block grid starts.
Image blocky(int w, int h, int ox = 0, int oy = 0) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int bx = (x - ox + 64) / 8, by = (y - oy + 64) / 8;
            int v = 60 + 3 * bx + 2 * by;
            if (x >= 40 + ox)
                v += 80;
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v)));
        }
    return img;
}
int maxStep(const Image& img, int x0, int x1, int y) { // the largest step between neighbors in [x0, x1)
    int m = 0;
    for (int x = x0 + 1; x < x1; ++x)
        m = std::max(m, std::abs(img.pixelColor(x, y).g - img.pixelColor(x - 1, y).g));
    return m;
}
} // namespace

TEST_CASE("deblock: block steps become ramps in flat areas, real edges stay") {
    const Image img = blocky(64, 32);
    AdjustmentSettings s;
    s.deblock = 0.5;
    Image out;
    detail::applyAdjustments(img, out, s);
    CHECK_EQ(maxStep(img, 4, 36, 12), 3);
    CHECK(maxStep(out, 4, 36, 12) <= 1);                   // the 3-level block steps are spread
    CHECK(out.pixelColor(8, 12).g != img.pixelColor(8, 12).g); // q0 right at the block edge
    CHECK(std::abs(out.pixelColor(40, 12).g - out.pixelColor(39, 12).g) >= 70); // the real edge
    // vertical block steps too
    int vmax = 0;
    for (int y = 4; y < 28; ++y)
        vmax = std::max(vmax, std::abs(out.pixelColor(12, y).g - out.pixelColor(12, y - 1).g));
    CHECK(vmax <= 1);
    // without flat sides (texture) nothing happens
    Image tex = patternImage(64, 32);
    Image texOut;
    detail::applyAdjustments(tex, texOut, s);
    bool same = true;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            same = same && tex.pixelColor(x, y) == texOut.pixelColor(x, y);
    CHECK(same);
}

TEST_CASE("deblock: the grid turns with the layer") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    Layer& l = box.layers.add();
    l.setImage(blocky(61, 37)); // sizes not multiples of 8: the turned grid is shifted
    l.adjustments.deblock = 0.5;
    const Image straight = box.composite();
    for (Rotation r : {Rotation::Rotate90, Rotation::Rotate180, Rotation::Rotate270}) {
        l.rotation = r;
        box.document.setSize(l.size()); // (the document fits the turned layer)
        const Image turned = box.composite();
        // the same pixels, just turned: compare through the turn (unturned (x, y) -> turned)
        int worst = 0;
        for (int y = 0; y < 37; ++y)
            for (int x = 0; x < 61; ++x) {
                int u = x, v = y;
                if (r == Rotation::Rotate90) { u = 36 - y; v = x; }
                if (r == Rotation::Rotate180) { u = 60 - x; v = 36 - y; }
                if (r == Rotation::Rotate270) { u = y; v = 60 - x; }
                worst = std::max(worst, std::abs(turned.pixelColor(u, v).g - straight.pixelColor(x, y).g));
            }
        CHECK(worst <= 1);
    }
}

TEST_CASE("dering: ripples next to a hard edge are smoothed, the edge and far texture stay") {
    Image img(64, 24);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 64; ++x) {
            int v = x < 32 ? 60 : 200;
            if (x >= 27 && x < 32)
                v += (x % 2 ? 6 : -6); // ringing left of the edge
            if (x < 12)
                v += ((x * 7 + y * 13) % 17) - 8; // texture far from any hard edge
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v)));
        }
    AdjustmentSettings s;
    s.dering = 0.6;
    Image out;
    detail::applyAdjustments(img, out, s);
    auto ripple = [](const Image& im) {
        int m = 0;
        for (int x = 28; x < 31; ++x)
            m = std::max(m, std::abs(im.pixelColor(x + 1, 12).g - im.pixelColor(x, 12).g));
        return m;
    };
    CHECK_EQ(ripple(img), 12);
    CHECK(ripple(out) <= 4);
    CHECK(out.pixelColor(32, 12).g - out.pixelColor(31, 12).g >= 130); // the edge stays hard
    bool same = true;
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 12; ++x)
            same = same && out.pixelColor(x, y) == img.pixelColor(x, y);
    CHECK(same);
}

TEST_CASE("deband: the steps of a banded gradient are smoothed, real edges stay") {
    Image img(256, 48); // 100 .. 107 in steps of 32 px, then a real edge at the bottom part
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 256; ++x) {
            int v = 100 + x / 32;
            if (y >= 40 && x >= 128)
                v += 40;
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v)));
        }
    AdjustmentSettings s;
    s.deband = 0.5;
    Image out, again;
    detail::applyAdjustments(img, out, s, 3);
    detail::applyAdjustments(img, again, s, 3);
    // column means over the gradient rows follow the ideal ramp better than the steps
    auto worst = [](const Image& im) {
        double w = 0;
        for (int x = 40; x < 216; ++x) {
            double m = 0;
            for (int y = 2; y < 20; ++y) // (rows within the ring of the real edge at y 40 stay as they are)
                m += im.pixelColor(x, y).g;
            m /= 18.0;
            w = std::max(w, std::abs(m - (100.0 + (x - 15.5) / 32.0)));
        }
        return w;
    };
    std::printf("    deband: worst deviation from the ramp %.2f -> %.2f levels\n", worst(img), worst(out));
    CHECK(worst(out) < worst(img) * 0.7);
    CHECK(out.pixelColor(200, 44).g >= 140); // the bright part of the real edge stays
    CHECK(std::abs(out.pixelColor(127, 44).g - out.pixelColor(129, 44).g) >= 35);
    bool same = true; // the same frame, the same dither
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 256; ++x)
            same = same && out.pixelColor(x, y) == again.pixelColor(x, y);
    CHECK(same);
}

// ---- adjustments at the view's resolution ---------------------------------------

TEST_CASE("view resolution: zoomed out, the layer is reduced first and adjusted at that level") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({100, 100});
    Layer& l = box.layers.add();
    Image smooth(64, 48); // a gradient: reducing and adjusting commute (no clipping)
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            smooth.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(40 + 2 * x), static_cast<std::uint8_t>(60 + 2 * y), 90));
    l.setImage(smooth);
    l.adjustments.brightness = 0.1;
    l.adjustments.saturation = 1.5;
    box.zoom.zoomTo(0.25);
    box.zoom.offsetX = 0.0;
    box.zoom.offsetY = 0.0;
    const Image view = box.renderToImage();
    // the level the view used: a quarter of the size, adjusted
    const Image& lvl = detail::LayerAccess::mipmap(l, 2, true);
    CHECK(lvl.size() == (Size{16, 12}));
    // the same as adjusting the full image and reducing it (up to rounding)
    Image full = l.composite();
    for (int i = 0; i < 2; ++i)
        full = detail::halveImage(full);
    int worst = 0;
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 16; ++x) {
            const Color a = lvl.pixelColor(x, y), b = full.pixelColor(x, y);
            worst = std::max({worst, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
        }
    CHECK(worst <= 3);
    CHECK(view.pixelColor(3, 3).a == 255);
    // saving stays full size
    CHECK(l.composite().size() == (Size{64, 48}));
    // turned: reduced, then turned
    l.rotation = Rotation::Rotate90;
    box.document.setSize(l.size()); // (the document fits the turned layer)
    box.zoom.zoomTo(0.25);
    const Image& turned = detail::LayerAccess::mipmap(l, 2, true);
    CHECK(turned.size() == (Size{12, 16}));
    Image fullTurned = l.composite();
    for (int i = 0; i < 2; ++i)
        fullTurned = detail::halveImage(fullTurned);
    worst = 0;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 12; ++x)
            worst = std::max(worst, std::abs(turned.pixelColor(x, y).g - fullTurned.pixelColor(x, y).g));
    CHECK(worst <= 3);
    // the settings change: the level is done again
    l.adjustments.brightness = 0.0;
    l.adjustments.saturation = 1.0;
    l.adjustments.contrast = 0.0; // all gray
    CHECK(detail::LayerAccess::mipmap(l, 2, true).pixelColor(5, 5) == Color::fromRgb(128, 128, 128));
}

TEST_CASE("view resolution: sharpening's radius and the block grid scale with the level") {
    // blocks of 8 at full size = blocks of 4 on level 1: deblocked there too
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({64, 32});
    Layer& l = box.layers.add();
    Image img(128, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 128; ++x) {
            const std::uint8_t v = static_cast<std::uint8_t>(60 + 4 * (x / 8) + 2 * (y / 8));
            img.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    l.setImage(img);
    box.zoom.zoomTo(0.5);
    const Image plain = detail::LayerAccess::mipmap(l, 1, true);
    l.adjustments.deblock = 0.6;
    const Image& smooth = detail::LayerAccess::mipmap(l, 1, true);
    int stepsBefore = 0, stepsAfter = 0;
    for (int x = 1; x < 60; ++x) {
        stepsBefore = std::max(stepsBefore, std::abs(plain.pixelColor(x, 10).g - plain.pixelColor(x - 1, 10).g));
        stepsAfter = std::max(stepsAfter, std::abs(smooth.pixelColor(x, 10).g - smooth.pixelColor(x - 1, 10).g));
    }
    CHECK(stepsBefore >= 4);
    CHECK(stepsAfter < stepsBefore);
}

// ---- shadows / highlights ----------------------------------------------------------

namespace {
// dark left half (luma ~25 with a +-6 texture), bright right half (210)
Image darkAndBright(int w, int h) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int v = x < w / 2 ? 25 + ((x / 2 + y / 2) % 2 ? 6 : -6) : 210;
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v * 0.8), static_cast<std::uint8_t>(v * 0.6)));
        }
    return img;
}
double meanG(const Image& img, int x0, int x1, int y0, int y1) {
    double s = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            s += img.pixelColor(x, y).g;
    return s / ((x1 - x0) * (y1 - y0));
}
} // namespace

TEST_CASE("shadows: dark areas are lifted, bright ones stay; detail, color and the edge stay") {
    const Image img = darkAndBright(160, 80);
    AdjustmentSettings s;
    s.shadows = 1.0;
    s.shadowRadius = 10;
    Image out;
    detail::applyAdjustments(img, out, s);
    const double darkBefore = meanG(img, 10, 60, 10, 70), darkAfter = meanG(out, 10, 60, 10, 70);
    std::printf("    shadows: dark area %.1f -> %.1f, bright %.1f -> %.1f\n", darkBefore, darkAfter, meanG(img, 100, 150, 10, 70),
                meanG(out, 100, 150, 10, 70));
    CHECK(darkAfter > darkBefore * 2.0);
    CHECK(std::abs(meanG(out, 100, 150, 10, 70) - meanG(img, 100, 150, 10, 70)) < 2.0);
    // the texture stays (scaled with the gain); the hue stays (red > green > blue), the
    // saturation grows less than the brightness
    const Color a = out.pixelColor(20, 20), b = out.pixelColor(22, 20);
    CHECK(std::abs(a.g - b.g) >= 12);
    CHECK(a.r > a.g && a.g > a.b);
    const Color a0 = img.pixelColor(20, 20);
    CHECK(static_cast<double>(a.r - a.b) / a.g < static_cast<double>(a0.r - a0.b) / a0.g);
    // no halo: the bright side right at the edge isn't darkened or lifted
    CHECK(std::abs(out.pixelColor(81, 40).g - img.pixelColor(81, 40).g) <= 4);
    std::printf("    next to the edge %.1f, inside %.1f\n", meanG(out, 74, 78, 36, 44), meanG(out, 26, 30, 36, 44));
    CHECK(std::abs(meanG(out, 74, 78, 36, 44) - meanG(out, 26, 30, 36, 44)) <= 6); // and the dark side is lifted up to the edge
}

TEST_CASE("highlights: bright areas are held back, dark ones stay") {
    const Image img = darkAndBright(160, 80);
    AdjustmentSettings s;
    s.highlights = 1.0;
    Image out;
    detail::applyAdjustments(img, out, s);
    CHECK(meanG(out, 100, 150, 10, 70) < meanG(img, 100, 150, 10, 70) - 20);
    CHECK(std::abs(meanG(out, 10, 60, 10, 70) - meanG(img, 10, 60, 10, 70)) < 1.0);
}

// ---- 16 bits --------------------------------------------------------------

#include "deep_image.h"

namespace {
// a dark ramp in 16 bits: x -> 1024 + 24 x (8 bits keep about 16 of its 128 steps)
detail::DeepImage deepRamp(int w, int h) {
    detail::DeepImage d;
    d.resize(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            std::uint16_t* p = d.row(y) + x * 4;
            p[0] = p[1] = p[2] = static_cast<std::uint16_t>(1024 + 24 * x);
            p[3] = 65535;
        }
    return d;
}
// the largest step between neighboring column means (the rows average the dither out)
double worstColumnStep(const Image& img) {
    double worst = 0, last = -1;
    for (int x = 0; x < img.width(); ++x) {
        double m = 0;
        for (int y = 0; y < img.height(); ++y)
            m += img.pixelColor(x, y).g;
        m /= img.height();
        if (last >= 0)
            worst = std::max(worst, std::abs(m - last));
        last = m;
    }
    return worst;
}
} // namespace

TEST_CASE("deep: bits of FFmpeg pixel formats") {
    CHECK_EQ(detail::bitsOfPixelFormat("yuv420p"), 8);
    CHECK_EQ(detail::bitsOfPixelFormat("bgra"), 8);
    CHECK_EQ(detail::bitsOfPixelFormat("yuv420p10le"), 10);
    CHECK_EQ(detail::bitsOfPixelFormat("p010le"), 10);
    CHECK_EQ(detail::bitsOfPixelFormat("yuv444p12le"), 12);
    CHECK_EQ(detail::bitsOfPixelFormat("rgb48le"), 16);
    CHECK_EQ(detail::bitsOfPixelFormat("gray16be"), 16);
    CHECK_EQ(detail::bitsOfPixelFormat(""), 8);
}

TEST_CASE("deep: lifting a dark 16-bit ramp gives a smooth ramp, 8 bits give steps") {
    const detail::DeepImage deep = deepRamp(128, 48);
    Image eight;
    detail::deepTo8(deep, eight);
    AdjustmentSettings s;
    s.gamma = 2.2;
    s.brightness = 0.02;
    Image from8, from16;
    detail::applyAdjustments(eight, from8, s);
    detail::applyAdjustments(eight, from16, s, 0, nullptr, nullptr, 0, 0, 8, &deep);
    std::printf("    gamma on a dark ramp: worst step 8 bits %.2f, 16 bits %.2f levels\n", worstColumnStep(from8), worstColumnStep(from16));
    CHECK(worstColumnStep(from16) < worstColumnStep(from8) * 0.5);
    // the same tone on average
    double m8 = 0, m16 = 0;
    for (int x = 0; x < 128; ++x) {
        m8 += from8.pixelColor(x, 20).g;
        m16 += from16.pixelColor(x, 20).g;
    }
    CHECK(std::abs(m8 - m16) / 128 < 1.5);
    // shadows too
    AdjustmentSettings sh;
    sh.shadows = 1.0;
    Image s8, s16;
    detail::applyAdjustments(eight, s8, sh);
    detail::applyAdjustments(eight, s16, sh, 0, nullptr, nullptr, 0, 0, 8, &deep);
    CHECK(worstColumnStep(s16) < worstColumnStep(s8) * 0.6);
    // settings without a tone change ignore the 16-bit copy
    AdjustmentSettings plain;
    plain.saturation = 1.2;
    CHECK(!detail::usesDeep(plain));
}

TEST_CASE("deep: an 8-bit picture through the 16-bit path stays the same picture") {
    const Image img = noisy(48, 32, 90, 10, 7);
    detail::DeepImage deep;
    detail::deepFrom8(img, deep);
    AdjustmentSettings s;
    s.brightness = 0.1;
    s.denoiseLumaSpatial = 8;
    Image a, b;
    detail::applyAdjustments(img, a, s);
    detail::applyAdjustments(img, b, s, 0, nullptr, nullptr, 0, 0, 8, &deep);
    int worst = 0;
    double sum = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 48; ++x) {
            const int d = std::abs(a.pixelColor(x, y).g - b.pixelColor(x, y).g);
            worst = std::max(worst, d);
            sum += d;
        }
    CHECK(worst <= 3);
    CHECK(sum / (48 * 32) < 1.0);
    // halving and turning the 16-bit copy match the 8-bit ones
    const detail::DeepImage half = detail::halveDeep(deep);
    const Image half8 = detail::halveImage(img);
    CHECK(half.size() == half8.size());
    CHECK(std::abs(half.row(3)[5 * 4 + 1] / 257 - half8.pixelColor(5, 3).g) <= 1);
    detail::DeepImage turned;
    detail::rotateDeep(deep, turned, 1);
    Image turned8;
    detail::rotateImage(img, turned8, 1);
    CHECK(turned.size() == turned8.size());
    CHECK(turned.row(7)[4 * 4 + 1] / 257 == turned8.pixelColor(4, 7).g);
}

// ---- the render pool, called from several threads ---------------------------------

TEST_CASE("render pool: callers from several threads at once (decoder, still jobs, nested)") {
    // every caller must get exactly its own bands done, whatever the others do
    std::atomic<int> bad{0};
    auto caller = [&](int seed) {
        for (int round = 0; round < 200; ++round) {
            const int rows = 64 + (seed * 7 + round) % 300;
            std::vector<int> hits(static_cast<std::size_t>(rows), 0);
            detail::parallelRows(rows, std::size_t{4000000}, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y)
                    ++hits[static_cast<std::size_t>(y)];
                if (round % 17 == 0) // nested: from inside a band
                    detail::parallelRows(8, std::size_t{4000000}, [](int, int) {});
            });
            for (int h : hits)
                if (h != 1)
                    ++bad;
        }
    };
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back(caller, t);
    for (std::thread& t : threads)
        t.join();
    CHECK_EQ(bad.load(), 0);
}

TEST_CASE("adjustments on a region: exactly the whole frame's pixels there (grain, deband, block grid, local tone, sharpening, 16 bits)") {
    Image img(300, 200);
    unsigned seed = 11;
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 300; ++x) {
            seed = seed * 1103515245u + 12345u;
            const int n = static_cast<int>((seed >> 16) % 21) - 10;
            img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(std::clamp((x / 8) * 9 + n, 0, 255)),
                                                    static_cast<std::uint8_t>(std::clamp(y + n, 0, 255)), static_cast<std::uint8_t>((x * y / 37) & 255),
                                                    static_cast<std::uint8_t>(x < 20 ? 128 : 255)));
        }
    detail::DeepImage deep;
    detail::deepFrom8(img, deep);
    std::mt19937 rng(4);
    for (int round = 0; round < 24; ++round) {
        AdjustmentSettings s;
        auto pick = [&](double v) { return rng() % 2 ? v : 0.0; };
        s.brightness = pick(0.1);
        s.contrast = rng() % 2 ? 1.3 : 1.0;
        s.gamma = rng() % 2 ? 1.4 : 1.0;
        s.saturation = rng() % 2 ? 1.5 : 1.0;
        s.sharpen = pick(1.2);
        s.sharpenRadius = 0.8 + (rng() % 20) / 10.0;
        s.grainVariance = pick(30.0);
        s.deblock = pick(0.7);
        s.dering = pick(0.6);
        s.deband = pick(0.5);
        s.shadows = pick(0.6);
        s.highlights = pick(0.4);
        s.shadowRadius = rng() % 2 ? 0.0 : 9.0; // (0: automatic, from the whole frame)
        s.threshold = rng() % 9 == 0;
        const bool useDeep = rng() % 3 == 0;
        const int gx = static_cast<int>(rng() % 8), gy = static_cast<int>(rng() % 8);
        Image full;
        detail::applyAdjustments(img, full, s, 7, nullptr, nullptr, gx, gy, 8, useDeep ? &deep : nullptr);
        const int w = 20 + static_cast<int>(rng() % 120), h = 20 + static_cast<int>(rng() % 100);
        const int x0 = static_cast<int>(rng() % static_cast<unsigned>(300 - w + 30)) - 15, y0 = static_cast<int>(rng() % static_cast<unsigned>(200 - h + 30)) - 15;
        const Rect r = Rect{x0, y0, w, h}.intersected({0, 0, 300, 200});
        Image part;
        detail::applyAdjustmentsRegion(img, r, part, s, 7, gx, gy, useDeep ? &deep : nullptr);
        REQUIRE(part.width() == r.width && part.height() == r.height);
        int worst = 0;
        for (int y = 0; y < r.height; ++y)
            for (int x = 0; x < r.width * 4; ++x)
                worst = std::max(worst, std::abs(part.scanLine(y)[x] - full.scanLine(r.y + y)[static_cast<std::size_t>(r.x) * 4u + static_cast<std::size_t>(x)]));
        if (worst != 0)
            lmbtest::fail(__FILE__, __LINE__, "round " + std::to_string(round) + ": off by " + std::to_string(worst));
    }
    // unbounded steps (denoising along rows, temporal ones): no region result
    AdjustmentSettings d;
    d.denoiseLumaSpatial = 3.0;
    Image part;
    detail::applyAdjustmentsRegion(img, {10, 10, 50, 50}, part, d, 0);
    CHECK(part.isNull());
}

TEST_CASE("adjustments zoomed in on a large frame: only the visible part is adjusted, the view is the same as with the whole frame") {
    Image big(2000, 1200);
    unsigned seed = 5;
    for (int y = 0; y < 1200; ++y)
        for (int x = 0; x < 2000; ++x) {
            seed = seed * 1103515245u + 12345u;
            big.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>((x / 3 + (seed >> 28)) & 255), static_cast<std::uint8_t>((y / 2) & 255),
                                                   static_cast<std::uint8_t>(((x ^ y) >> 2) & 255)));
        }
    for (auto ip : {Interpolation::Nearest, Interpolation::Bilinear, Interpolation::Auto}) {
        LoupeMediaBox box;
        box.zoom.fitOnLoad = false;
        box.setViewportSize({320, 200});
        Layer& l = box.layers.add();
        l.setImage(big);
        AdjustmentSettings s;
        s.sharpen = 1.0;
        s.shadows = 0.5;
        s.deblock = 0.5;
        s.grainVariance = 16;
        s.saturation = 1.3;
        l.adjustments.setSettings(s);
        l.setColorProfile(ColorProfile::displayP3());
        box.zoom.interpolation = ip;
        box.zoom.factor = 4.0;
        for (auto [ox, oy] : {std::pair{-3000.0, -1700.0}, std::pair{-3020.0, -1690.0}, std::pair{0.0, 0.0}, std::pair{-7680.0, -4600.0}}) {
            box.zoom.offsetX = ox;
            box.zoom.offsetY = oy;
            detail::LayerAccess::setRegionAdjustForTests(true);
            const Image part = box.renderToImage();
            detail::LayerAccess::setRegionAdjustForTests(false);
            const Image whole = box.renderToImage();
            detail::LayerAccess::setRegionAdjustForTests(true);
            int worst = 0;
            for (int y = 0; y < 200; ++y)
                for (int x = 0; x < 320 * 4; ++x)
                    worst = std::max(worst, std::abs(part.scanLine(y)[x] - whole.scanLine(y)[x]));
            if (worst != 0)
                lmbtest::fail(__FILE__, __LINE__, "offset " + std::to_string(ox) + ": off by " + std::to_string(worst));
        }
    }
}

TEST_CASE("adjustments: painting recomputes them only around the change; the same pictures as a whole recompute (view, mipmaps)") {
    auto make = [](Size size) {
        Image img(size.width, size.height);
        unsigned seed = 9;
        for (int y = 0; y < size.height; ++y)
            for (int x = 0; x < size.width; ++x) {
                seed = seed * 1103515245u + 12345u;
                img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>((x * 2 + (seed >> 28)) & 255), static_cast<std::uint8_t>((y * 3) & 255),
                                                       static_cast<std::uint8_t>(((x ^ y) * 5) & 255)));
            }
        return img;
    };
    AdjustmentSettings s;
    s.sharpen = 1.0;
    s.shadows = 0.5;
    s.deblock = 0.5;
    s.grainVariance = 16;
    s.saturation = 1.3;
    // small (whole adjusted picture) and large (zoomed in: the view's part)
    for (const Size size : {Size{300, 200}, Size{2000, 1100}}) {
        for (bool colorsOnly : {false, true}) {
            LoupeMediaBox box;
            box.zoom.fitOnLoad = false;
            box.setViewportSize({320, 200});
            Layer& l = box.layers.add();
            l.setImage(make(size));
            if (!colorsOnly)
                l.adjustments.setSettings(s);
            l.setColorProfile(ColorProfile::displayP3());
            const double factor = size.width > 1000 ? 2.0 : 1.0;
            box.zoom.factor = 0.3; // (the mipmaps exist too)
            (void)box.renderToImage();
            box.zoom.factor = factor; // painting at this zoom
            (void)box.renderToImage();
            for (int stroke = 0; stroke < 3; ++stroke) {
                Image* px = l.lockPixels();
                REQUIRE(px != nullptr);
                const Rect r{20 + stroke * 37, 15 + stroke * 11, 25, 18};
                for (int y = r.y; y < r.bottom(); ++y)
                    for (int x = r.x; x < r.right(); ++x)
                        px->setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(40 * stroke), 200, static_cast<std::uint8_t>(x & 255)));
                l.unlockPixels(r);
                if (!detail::LayerAccess::adjustedCurrent(l)) // (made again around the stroke already)
                    lmbtest::fail(__FILE__, __LINE__, "not current: size " + std::to_string(size.width) + " stroke " + std::to_string(stroke) + (colorsOnly ? " (colors)" : ""));
                for (const double f : {factor, 0.3}) {
                    box.zoom.factor = f;
                    const Image part = box.renderToImage();
                    // the reference: everything made again from the edited pixels
                    LoupeMediaBox ref;
                    ref.zoom.fitOnLoad = false;
                    ref.setViewportSize({320, 200});
                    Layer& rl = ref.layers.add();
                    rl.setImage(l.image());
                    if (!colorsOnly)
                        rl.adjustments.setSettings(s);
                    rl.setColorProfile(ColorProfile::displayP3());
                    ref.zoom.factor = f;
                    const Image whole = ref.renderToImage();
                    int worst = 0;
                    for (int y = 0; y < 200; ++y)
                        for (int x = 0; x < 320 * 4; ++x)
                            worst = std::max(worst, std::abs(part.scanLine(y)[x] - whole.scanLine(y)[x]));
                    if (worst != 0)
                        lmbtest::fail(__FILE__, __LINE__, "size " + std::to_string(size.width) + " stroke " + std::to_string(stroke) + " zoom " +
                                                              std::to_string(f) + (colorsOnly ? " (colors)" : "") + ": off by " + std::to_string(worst));
                }
                box.zoom.factor = factor; // (back to painting)
                (void)box.renderToImage();
            }
        }
    }
}
