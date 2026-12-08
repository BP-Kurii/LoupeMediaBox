// box.partialRendering: after pixel edits only their part of the view is composed again; the
// result must equal a complete render bit for bit, in every situation.
#include <cstring>
#include <filesystem>
#include <random>

#include "box_impl.h"
#include "lmb/lmb.h"
#include "lmbtest.h"

using namespace lmb;

namespace {

Image pattern(int w, int h, int seed, std::uint8_t alpha) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(x * 7 + seed * 40), static_cast<std::uint8_t>(y * 5 + seed),
                                                    static_cast<std::uint8_t>((x ^ y) * 3), alpha));
    return img;
}

detail::BoxImpl::Frame& frame(LoupeMediaBox& box) { return detail::BoxAccess::impl(box).lastFrame; }

// a complete render of the same state (partial rendering off for one frame, then on again)
Image reference(LoupeMediaBox& box) {
    box.partialRendering = false;
    Image img = box.renderToImage();
    box.partialRendering = true;
    return img;
}

bool same(const Image& a, const Image& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), static_cast<std::size_t>(a.stride()) * a.height()) == 0;
}

void paint(Layer& l, std::mt19937& rng, bool mask = false) {
    Image* px = mask ? l.lockMaskPixels() : l.lockPixels();
    REQUIRE(px != nullptr);
    const int w = static_cast<int>(rng() % 9 + 1), h = static_cast<int>(rng() % 9 + 1);
    const int x = static_cast<int>(rng() % static_cast<unsigned>(px->width())), y = static_cast<int>(rng() % static_cast<unsigned>(px->height()));
    const auto v = static_cast<std::uint8_t>(rng());
    for (int j = y; j < std::min(px->height(), y + h); ++j)
        for (int i = x; i < std::min(px->width(), x + w); ++i)
            px->setPixelColor(i, j, mask ? Color::fromRgb(v, v, v) : Color::fromRgba(v, static_cast<std::uint8_t>(255 - v), 90, static_cast<std::uint8_t>(v | 1)));
    const Rect r{x, y, w, h};
    mask ? l.unlockMaskPixels(r) : l.unlockPixels(r);
}

// edits, a render after each 1-3 of them, compared with complete renders
void editAndCompare(LoupeMediaBox& box, Layer& target, int seed, bool mask = false) {
    std::mt19937 rng(static_cast<unsigned>(seed));
    (void)box.renderToImage(); // the kept frame
    const int before = frame(box).partial;
    for (int round = 0; round < 12; ++round) {
        for (unsigned k = 0; k < rng() % 3 + 1; ++k)
            paint(target, rng, mask);
        const Image partial = box.renderToImage();
        const Image full = reference(box);
        if (!same(partial, full)) {
            lmbtest::fail(__FILE__, __LINE__, "partial render differs, round " + std::to_string(round) + ", seed " + std::to_string(seed));
            return;
        }
        (void)box.renderToImage(); // (the frame again after the reference)
    }
    CHECK(frame(box).partial >= before + 12); // they really were partial
}

struct Box {
    LoupeMediaBox box;
    Box(double factor, Interpolation ip) {
        box.zoom.fitOnLoad = false;
        box.setViewportSize({150, 110});
        box.layers.add().setImage(pattern(60, 40, 1, 255));
        box.layers.add().setImage(pattern(60, 40, 2, 170));
        box.layers.add().setImage(pattern(60, 40, 3, 90));
        box.zoom.interpolation = ip;
        box.zoom.factor = factor;
        box.zoom.offsetX = 3.3;
        box.zoom.offsetY = 2.1;
    }
};

} // namespace

TEST_CASE("partial render: with local adjustments (sharpen, deblock, dering, deband, shadows), also on reduced levels") {
    for (auto [factor, ip] : {std::pair{2.0, Interpolation::Nearest}, std::pair{1.0, Interpolation::Bilinear}, std::pair{0.45, Interpolation::Bilinear},
                              std::pair{0.3, Interpolation::Bilinear}}) {
        Box b(factor, ip);
        b.box.zoom.enhancedUpscaling = false;
        AdjustmentSettings s;
        s.sharpen = 1.5;
        s.sharpenRadius = 1.2;
        s.deblock = 0.6;
        s.dering = 0.5;
        s.deband = 0.4;
        s.shadows = 0.5;
        s.shadowRadius = 5;
        s.brightness = 0.1;
        s.grainVariance = 9;
        b.box.layers[1].adjustments.setSettings(s);
        editAndCompare(b.box, b.box.layers[1], static_cast<int>(factor * 100) + 1);
    }
}

TEST_CASE("partial render: enhanced upscaling, Lanczos downscaling, a zoomed vector mask, animation frames") {
    {
        Box b(3.0, Interpolation::Auto); // (bicubic raster of the view region)
        editAndCompare(b.box, b.box.layers[1], 21);
    }
    {
        Box b(0.6, Interpolation::Bilinear);
        b.box.zoom.downscaleFilter = DownscaleFilter::Lanczos;
        editAndCompare(b.box, b.box.layers[2], 22);
    }
    {
        Box b(2.5, Interpolation::Bilinear);
        b.box.zoom.enhancedUpscaling = false;
        VectorPath tri;
        tri.moveTo(3, 2);
        tri.lineTo(55, 8);
        tri.lineTo(20, 37);
        tri.close();
        b.box.layers[1].setVectorMask(tri);
        editAndCompare(b.box, b.box.layers[1], 23);
    }
    { // an animation smaller than the view: its frames change only its part
        std::vector<ImageFrame> frames;
        for (int i = 0; i < 4; ++i)
            frames.push_back({pattern(20, 12, i + 5, 255), 100});
        const std::string path = (std::filesystem::temp_directory_path() / "lmb_partial_anim.gif").string();
        REQUIRE(GifSaveOptions{}.saveFrames(frames, path));
        Box b(2.0, Interpolation::Nearest);
        Layer& a = b.box.layers.add();
        REQUIRE(a.load(path));
        a.transform.x = 30;
        (void)b.box.renderToImage();
        const int before = frame(b.box).partial;
        for (int i = 1; i < 4; ++i) {
            b.box.controlPanel.currentTime = i * 0.1 + 0.05;
            const Image partial = b.box.renderToImage();
            CHECK(same(partial, reference(b.box)));
            (void)b.box.renderToImage();
        }
        CHECK(frame(b.box).partial >= before + 3);
        std::filesystem::remove(path);
    }
}

TEST_CASE("partial render: equals a complete render (nearest, bilinear, mipmaps)") {
    for (auto [factor, ip] : {std::pair{3.0, Interpolation::Nearest}, std::pair{2.3, Interpolation::Bilinear}, std::pair{0.4, Interpolation::Bilinear},
                              std::pair{0.7, Interpolation::Nearest}, std::pair{1.0, Interpolation::Auto}}) {
        Box b(factor, ip);
        b.box.zoom.enhancedUpscaling = false; // (that raster is made again on every edit: complete renders)
        editAndCompare(b.box, b.box.layers[1], static_cast<int>(factor * 10));
    }
}

TEST_CASE("partial render: turned, moved and scaled layers, masks, groups with a blend mode, color profiles") {
    {
        Box b(2.0, Interpolation::Nearest);
        b.box.layers[1].rotation = Rotation::Rotate90;
        editAndCompare(b.box, b.box.layers[1], 1);
    }
    {
        Box b(1.5, Interpolation::Bilinear);
        b.box.zoom.enhancedUpscaling = false;
        b.box.layers[2].transform.x = 7.5;
        b.box.layers[2].transform.scaleX = 1.7;
        b.box.layers[2].transform.flipVertical = true;
        editAndCompare(b.box, b.box.layers[2], 2);
    }
    {
        Box b(2.0, Interpolation::Nearest);
        Image mask(60, 40);
        mask.fill(Color::fromRgb(200, 200, 200));
        b.box.layers[2].setMask(mask);
        editAndCompare(b.box, b.box.layers[2], 3, true);
    }
    {
        Box b(2.0, Interpolation::Nearest);
        Layer& g = b.box.layers.addGroup("g");
        g.blendMode = BlendMode::Multiply;
        g.children().add().setImage(pattern(60, 40, 4, 200));
        editAndCompare(b.box, g.children()[0], 4);
    }
    {
        Box b(2.0, Interpolation::Nearest);
        REQUIRE(b.box.document.setColorProfile(ColorProfile::displayP3()));
        REQUIRE(b.box.setDisplayProfile(ColorProfile::adobeRgb()));
        b.box.layers[1].setColorProfile(ColorProfile::proPhotoRgb());
        editAndCompare(b.box, b.box.layers[1], 5);
    }
}

TEST_CASE("partial render: an unchanged frame is a copy; any other change renders completely") {
    Box b(2.0, Interpolation::Nearest);
    const Image first = b.box.renderToImage();
    const int full = frame(b.box).full, partial = frame(b.box).partial;
    CHECK(same(b.box.renderToImage(), first)); // nothing changed (an overlay repaint)
    CHECK_EQ(frame(b.box).partial, partial + 1);
    b.box.zoom.offsetX = 9.0; // the view
    (void)b.box.renderToImage();
    CHECK_EQ(frame(b.box).full, full + 1);
    b.box.layers[0].opacity = 0.5; // a layer setting
    (void)b.box.renderToImage();
    CHECK_EQ(frame(b.box).full, full + 2);
    b.box.backgroundColor = Color::fromRgb(1, 2, 3); // a display setting
    (void)b.box.renderToImage();
    CHECK_EQ(frame(b.box).full, full + 3);
    // denoising runs along whole rows: an edit there renders completely
    b.box.layers[1].adjustments.denoiseLumaSpatial = 4.0;
    (void)b.box.renderToImage();
    std::mt19937 rng(9);
    paint(b.box.layers[1], rng);
    const Image adjusted = b.box.renderToImage();
    CHECK_EQ(frame(b.box).full, full + 5);
    CHECK(same(adjusted, reference(b.box)));
    // switched off: no kept frame
    b.box.partialRendering = false;
    CHECK(frame(b.box).image.isNull());
}
