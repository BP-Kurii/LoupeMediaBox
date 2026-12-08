// The PNG encoder: adaptive row filters, deflate, alpha only when needed.

#include <cstdlib>

#include "codecs/checksum.h"
#include "codecs/codecs.h"
#include "codecs/deflate.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {
void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 24));
    v.push_back(static_cast<std::uint8_t>(x >> 16));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
    v.push_back(static_cast<std::uint8_t>(x));
}

void putChunk(std::vector<std::uint8_t>& out, const char* type, const std::vector<std::uint8_t>& body) {
    put32(out, static_cast<std::uint32_t>(body.size()));
    const std::size_t typePos = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    put32(out, crc32(0, out.data() + typePos, 4 + body.size()));
}

std::uint8_t paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return static_cast<std::uint8_t>(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

// Filters one row with filter `type` into out (without the filter byte).
void filterRow(int type, const std::uint8_t* cur, const std::uint8_t* prev, std::size_t len, std::size_t bpp,
               std::uint8_t* out) {
    for (std::size_t i = 0; i < len; ++i) {
        const int a = i >= bpp ? cur[i - bpp] : 0;
        const int b = prev ? prev[i] : 0;
        const int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
        int v = cur[i];
        switch (type) {
        case 1: v -= a; break;
        case 2: v -= b; break;
        case 3: v -= (a + b) >> 1; break;
        case 4: v -= paeth(a, b, c); break;
        default: break;
        }
        out[i] = static_cast<std::uint8_t>(v);
    }
}
} // namespace

bool isOpaque(const Image& image) {
    for (int y = 0; y < image.height(); ++y) {
        const std::uint8_t* p = image.scanLine(y);
        for (int x = 0; x < image.width(); ++x)
            if (p[x * 4 + 3] != 255)
                return false;
    }
    return true;
}

std::vector<std::uint8_t> encodePng(const Image& image, int level, bool keepAlpha, bool forceAlpha) {
    const auto w = static_cast<std::size_t>(image.width());
    const auto h = static_cast<std::size_t>(image.height());
    const bool alpha = forceAlpha || (keepAlpha && !isOpaque(image));
    const std::size_t bpp = alpha ? 4 : 3;
    const std::size_t rowLen = w * bpp;

    // Straight RGB(A) rows.
    std::vector<std::uint8_t> rows(rowLen * h);
    for (std::size_t y = 0; y < h; ++y) {
        const std::uint8_t* src = image.scanLine(static_cast<int>(y));
        std::uint8_t* dst = &rows[y * rowLen];
        for (std::size_t x = 0; x < w; ++x, src += 4) {
            const std::uint8_t a = src[3];
            *dst++ = alpha ? unpremultiply(src[2], a) : src[2];
            *dst++ = alpha ? unpremultiply(src[1], a) : src[1];
            *dst++ = alpha ? unpremultiply(src[0], a) : src[0];
            if (alpha)
                *dst++ = a;
        }
    }

    // Filtered scanlines: level 0 stays unfiltered (fast), otherwise the
    // filter with the smallest sum of absolute (signed) values per row.
    std::vector<std::uint8_t> raw;
    raw.reserve(h * (1 + rowLen));
    std::vector<std::uint8_t> trial(rowLen), best(rowLen);
    for (std::size_t y = 0; y < h; ++y) {
        const std::uint8_t* cur = &rows[y * rowLen];
        const std::uint8_t* prev = y > 0 ? &rows[(y - 1) * rowLen] : nullptr;
        int bestType = 0;
        if (level <= 0) {
            best.assign(cur, cur + rowLen);
        } else {
            std::uint64_t bestScore = ~std::uint64_t{0};
            for (int type = 0; type < 5; ++type) {
                filterRow(type, cur, prev, rowLen, bpp, trial.data());
                std::uint64_t score = 0;
                for (std::uint8_t v : trial)
                    score += static_cast<std::uint64_t>(v < 128 ? v : 256 - v);
                if (score < bestScore) {
                    bestScore = score;
                    bestType = type;
                    best.swap(trial);
                }
            }
        }
        raw.push_back(static_cast<std::uint8_t>(bestType));
        raw.insert(raw.end(), best.begin(), best.end());
    }

    std::vector<std::uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<std::uint8_t> ihdr;
    put32(ihdr, static_cast<std::uint32_t>(w));
    put32(ihdr, static_cast<std::uint32_t>(h));
    ihdr.insert(ihdr.end(), {8, static_cast<std::uint8_t>(alpha ? 6 : 2), 0, 0, 0}); // 8 bit, RGBA/RGB
    putChunk(out, "IHDR", ihdr);
    putChunk(out, "IDAT", zlibCompress(raw.data(), raw.size(), level));
    putChunk(out, "IEND", {});
    return out;
}

} // namespace lmb::detail
