#pragma once

// Internal access to Image storage.

#include <cstddef>

#include "lmb/image.h"

namespace lmb::detail {

struct ImageAccess {
    // An image whose pixel buffer has `padding` extra bytes after the last
    // row: SIMD converters (swscale's fast BGRA path) round the row width up
    // and write past the end of the last row.
    static Image padded(int width, int height, std::size_t padding) {
        Image img(width, height);
        if (!img.isNull())
            img.pixels_.resize(img.pixels_.size() + padding, 0);
        return img;
    }
    // Bytes after the last row.
    static std::size_t padding(const Image& img) {
        const std::size_t used = static_cast<std::size_t>(img.stride()) * static_cast<std::size_t>(img.height());
        return img.pixels_.size() > used ? img.pixels_.size() - used : 0;
    }
};

} // namespace lmb::detail
