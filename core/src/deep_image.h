#pragma once

// Frames with more than 8 bits per channel: video sources with 10/12/16
// bits deliver them besides the 8-bit Image while a layer's adjustments need the
// precision (lifting shadows, gamma, denoising); the adjustments then work on them
// and dither down to 8 bits at the end. The renderer itself stays 8-bit.

#include <cstdint>
#include <string>
#include <vector>

#include "lmb/image.h"

namespace lmb::detail {

struct DeepImage {
    int width = 0, height = 0;
    std::vector<std::uint16_t> px; // BGRA, 0 .. 65535, premultiplied like Image; row stride = width * 4
    bool isNull() const { return width <= 0 || height <= 0; }
    Size size() const { return {width, height}; }
    void resize(int w, int h) {
        width = w;
        height = h;
        px.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    }
    std::uint16_t* row(int y) { return px.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u; }
    const std::uint16_t* row(int y) const { return px.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u; }
};

// Bits per channel of an FFmpeg pixel format name ("yuv420p10le" -> 10, "p010le" -> 10,
// "rgb48le" -> 16, "yuv420p" -> 8).
int bitsOfPixelFormat(const std::string& name);

// 16 -> 8 bits, rounded (no dither: an exact conversion for the display image).
void deepTo8(const DeepImage& src, Image& dst);
// 8 -> 16 bits (x257).
void deepFrom8(const Image& src, DeepImage& dst);
// 2x2 box reduction (odd sizes reuse the last row/column), like halveImage.
DeepImage halveDeep(const DeepImage& src);
// Turned clockwise by 90 * quarterTurns degrees.
void rotateDeep(const DeepImage& src, DeepImage& dst, int quarterTurns);
// Premultiplies straight 16-bit BGRA in place (formats with alpha).
void premultiplyDeep(std::uint16_t* px, std::size_t pixels);

} // namespace lmb::detail
