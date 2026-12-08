#pragma once

#include "lmb/lmb.h"

namespace testutil {

// Opaque image with a distinct color per pixel.
inline lmb::Image patternImage(int w, int h) {
    lmb::Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, lmb::Color::fromRgb(static_cast<std::uint8_t>(x * 20 + 5),
                                                        static_cast<std::uint8_t>(y * 20 + 5), 77));
    return img;
}

inline lmb::Image solidImage(int w, int h, lmb::Color c) {
    lmb::Image img(w, h);
    img.fill(c);
    return img;
}

// Box with a viewport and one layer holding `img`, view at factor 1, offset 0.
struct BoxFixture {
    lmb::LoupeMediaBox box;
    explicit BoxFixture(lmb::Image img, lmb::Size viewport = {200, 100}) {
        box.zoom.fitOnLoad = false;
        box.setViewportSize(viewport);
        box.layers.add().setImage(std::move(img));
    }
};

} // namespace testutil
