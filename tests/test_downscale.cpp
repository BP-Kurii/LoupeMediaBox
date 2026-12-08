// zoom.downscaleFilter: trilinear and Lanczos below 100 %.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "lmb/lmb.h"
#include "lmbtest.h"

using namespace lmb;

namespace {

Image stripes(int w, int h, double period) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto v = static_cast<std::uint8_t>(127.5 + 127.5 * std::sin(2 * 3.14159265358979 * x / period));
            img.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    return img;
}

Image renderAt(LoupeMediaBox& box, double factor) {
    box.zoom.factor = factor;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    return box.renderToImage();
}

double contrast(const Image& img, int w, int h) { // the standard deviation of the gray values
    double s = 0, s2 = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double v = img.scanLine(y)[x * 4];
            s += v;
            s2 += v * v;
        }
    const double n = w * h;
    return std::sqrt(std::max(0.0, s2 / n - (s / n) * (s / n)));
}

} // namespace

TEST_CASE("downscale: trilinear and Lanczos suppress the moire the mipmap shows just above a level") {
    // stripes of 2.2 px at 55 %: 1.2 px on screen, beyond what the screen can show (Nyquist):
    // ideally an even gray. The mipmap still samples the full image there and shows a beat.
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({100, 100});
    box.layers.add().setImage(stripes(256, 256, 2.2));
    double moire[3];
    for (int i = 0; i < 3; ++i) {
        box.zoom.downscaleFilter = static_cast<DownscaleFilter>(i);
        moire[i] = contrast(renderAt(box, 0.55), 100, 100);
    }
    CHECK(moire[0] > 40.0);
    CHECK(moire[1] < moire[0] * 0.5);
    CHECK(moire[2] < moire[0] * 0.5);
}

TEST_CASE("downscale: Lanczos keeps more detail, flat areas stay exact, Nearest is untouched") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({120, 60});
    box.layers.add().setImage(stripes(200, 100, 7.0));
    box.zoom.downscaleFilter = DownscaleFilter::Mipmap;
    const double mip = contrast(renderAt(box, 0.6), 110, 50);
    box.zoom.downscaleFilter = DownscaleFilter::Lanczos;
    const double lanczos = contrast(renderAt(box, 0.6), 110, 50);
    // a sine of amplitude 127.5 has a standard deviation of 90.2: Lanczos keeps (nearly) all of it
    CHECK(lanczos > 88.0);
    CHECK(lanczos > mip * 1.04);
    // a flat color: the normalized taps give it back exactly
    Image flat(97, 61);
    flat.fill(Color::fromRgba(100, 150, 200, 255));
    box.layers[0].setImage(flat);
    for (DownscaleFilter f : {DownscaleFilter::Lanczos, DownscaleFilter::Trilinear}) {
        box.zoom.downscaleFilter = f;
        const Image out = renderAt(box, 0.37);
        bool exact = true;
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 34; ++x)
                exact = exact && out.pixelColor(x, y) == Color::fromRgb(100, 150, 200);
        CHECK(exact);
    }
    // Interpolation::Nearest stays pixel-exact whatever the filter (Mask Paint)
    box.layers[0].setImage(stripes(200, 100, 3.0));
    box.zoom.interpolation = Interpolation::Nearest;
    box.zoom.downscaleFilter = DownscaleFilter::Mipmap;
    const Image a = renderAt(box, 0.45);
    box.zoom.downscaleFilter = DownscaleFilter::Lanczos;
    const Image b = renderAt(box, 0.45);
    CHECK(std::memcmp(a.data(), b.data(), static_cast<std::size_t>(a.stride()) * a.height()) == 0);
}
