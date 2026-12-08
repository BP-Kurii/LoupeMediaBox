// DeepImage helpers: 16-bit BGRA frames (10/12/16-bit video and images) converted to and
// from 8 bits, halved for mipmaps, turned, premultiplied.

#include "deep_image.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "render_pool.h"

namespace lmb::detail {

int bitsOfPixelFormat(const std::string& name) {
    // the last group of digits: 9..16 are the bits; 48 / 64 are packed 16-bit RGB(A)
    std::size_t end = name.size();
    while (end > 0 && !std::isdigit(static_cast<unsigned char>(name[end - 1])))
        --end;
    std::size_t begin = end;
    while (begin > 0 && std::isdigit(static_cast<unsigned char>(name[begin - 1])))
        --begin;
    if (begin == end)
        return 8;
    const int v = std::atoi(name.substr(begin, end - begin).c_str());
    if (v >= 9 && v <= 16)
        return v;
    if (v == 48 || v == 64)
        return 16;
    return 8; // e.g. "yuv420p" (420 is the subsampling), "bgra"
}

void deepTo8(const DeepImage& src, Image& dst) {
    if (dst.width() != src.width || dst.height() != src.height)
        dst = Image(src.width, src.height);
    if (dst.isNull())
        return;
    parallelRows(src.height, static_cast<std::size_t>(src.width) * static_cast<std::size_t>(src.height), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint16_t* s = src.row(y);
            std::uint8_t* d = dst.scanLine(y);
            for (int i = 0; i < src.width * 4; ++i)
                d[i] = static_cast<std::uint8_t>((s[i] * 255u + 32767u) / 65535u);
        }
    });
}

void deepFrom8(const Image& src, DeepImage& dst) {
    dst.resize(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        const std::uint8_t* s = src.scanLine(y);
        std::uint16_t* d = dst.row(y);
        for (int i = 0; i < src.width() * 4; ++i)
            d[i] = static_cast<std::uint16_t>(s[i] * 257u);
    }
}

DeepImage halveDeep(const DeepImage& src) {
    DeepImage out;
    if (src.isNull())
        return out;
    out.resize(std::max(1, (src.width + 1) / 2), std::max(1, (src.height + 1) / 2));
    parallelRows(out.height, out.px.size(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint16_t* r0 = src.row(std::min(2 * y, src.height - 1));
            const std::uint16_t* r1 = src.row(std::min(2 * y + 1, src.height - 1));
            std::uint16_t* d = out.row(y);
            for (int x = 0; x < out.width; ++x) {
                const int x0 = std::min(2 * x, src.width - 1) * 4, x1 = std::min(2 * x + 1, src.width - 1) * 4;
                for (int c = 0; c < 4; ++c)
                    d[x * 4 + c] = static_cast<std::uint16_t>((r0[x0 + c] + r0[x1 + c] + r1[x0 + c] + r1[x1 + c] + 2) / 4);
            }
        }
    });
    return out;
}

void rotateDeep(const DeepImage& src, DeepImage& dst, int quarterTurns) {
    const int q = ((quarterTurns % 4) + 4) % 4;
    if (src.isNull()) {
        dst = DeepImage{};
        return;
    }
    const int sw = src.width, sh = src.height;
    dst.resize(q % 2 ? sh : sw, q % 2 ? sw : sh);
    parallelRows(dst.height, dst.px.size(), [&](int y0, int y1) {
        for (int v = y0; v < y1; ++v) {
            std::uint16_t* d = dst.row(v);
            for (int u = 0; u < dst.width; ++u) {
                int x = u, y = v; // the source pixel of (u, v), as in rotateImage
                switch (q) {
                case 1: x = v; y = sh - 1 - u; break;
                case 2: x = sw - 1 - u; y = sh - 1 - v; break;
                case 3: x = sw - 1 - v; y = u; break;
                default: break;
                }
                const std::uint16_t* s = src.row(y) + x * 4;
                std::copy_n(s, 4, d + u * 4);
            }
        }
    });
}

void premultiplyDeep(std::uint16_t* px, std::size_t pixels) {
    for (std::size_t i = 0; i < pixels; ++i, px += 4) {
        const std::uint32_t a = px[3];
        if (a == 65535u)
            continue;
        for (int c = 0; c < 3; ++c)
            px[c] = static_cast<std::uint16_t>((px[c] * a + 32767u) / 65535u);
    }
}

} // namespace lmb::detail
