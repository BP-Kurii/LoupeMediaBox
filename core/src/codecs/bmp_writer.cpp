// The BMP encoder: 24-bit, or 32-bit with alpha (BITMAPV4HEADER).

#include "codecs/codecs.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {
void le16(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
}
void le32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    le16(v, x & 0xFFFFu);
    le16(v, x >> 16);
}
} // namespace

std::vector<std::uint8_t> encodeBmp(const Image& image, bool keepAlpha) {
    const bool alpha = keepAlpha && !isOpaque(image);
    const auto w = static_cast<std::uint32_t>(image.width());
    const auto h = static_cast<std::uint32_t>(image.height());
    const std::uint32_t bpp = alpha ? 32 : 24;
    const std::uint32_t stride = ((w * bpp + 31) / 32) * 4;
    const std::uint32_t headerSize = alpha ? 108 : 40;
    const std::uint32_t offset = 14 + headerSize;
    const std::uint32_t imageSize = stride * h;

    std::vector<std::uint8_t> out;
    out.reserve(offset + imageSize);
    out.push_back('B');
    out.push_back('M');
    le32(out, offset + imageSize);
    le32(out, 0);
    le32(out, offset);
    le32(out, headerSize);
    le32(out, w);
    le32(out, static_cast<std::uint32_t>(-static_cast<std::int32_t>(h))); // top-down
    le16(out, 1);
    le16(out, bpp);
    le32(out, alpha ? 3u : 0u); // BI_BITFIELDS / BI_RGB
    le32(out, imageSize);
    le32(out, 2835); // 72 dpi
    le32(out, 2835);
    le32(out, 0);
    le32(out, 0);
    if (alpha) {
        le32(out, 0x00FF0000); // masks R, G, B, A
        le32(out, 0x0000FF00);
        le32(out, 0x000000FF);
        le32(out, 0xFF000000);
        le32(out, 0x73524742); // 'sRGB'
        out.insert(out.end(), 36 + 12, 0); // endpoints + gamma
    }
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint8_t* src = image.scanLine(static_cast<int>(y));
        const std::size_t rowStart = out.size();
        for (std::uint32_t x = 0; x < w; ++x, src += 4) {
            const std::uint8_t a = src[3];
            out.push_back(alpha ? unpremultiply(src[0], a) : src[0]);
            out.push_back(alpha ? unpremultiply(src[1], a) : src[1]);
            out.push_back(alpha ? unpremultiply(src[2], a) : src[2]);
            if (alpha)
                out.push_back(a);
        }
        out.resize(rowStart + stride, 0);
    }
    return out;
}

} // namespace lmb::detail
