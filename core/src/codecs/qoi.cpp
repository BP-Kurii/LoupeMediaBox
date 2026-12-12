// Own QOI ("Quite OK Image") decoder and encoder, per the QOI specification
// 1.0 (qoiformat.org).

#include <array>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {
struct Rgba {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Rgba&) const = default;
};
int hashOf(const Rgba& p) { return (p.r * 3 + p.g * 5 + p.b * 7 + p.a * 11) % 64; }
constexpr std::uint8_t kEnd[8] = {0, 0, 0, 0, 0, 0, 0, 1};
} // namespace

bool isQoi(const std::uint8_t* data, std::size_t size) {
    return size >= 14 && std::memcmp(data, "qoif", 4) == 0;
}

Image decodeQoi(const std::uint8_t* data, std::size_t size, std::string& error) {
    if (!isQoi(data, size)) {
        error = "qoi: not a QOI file";
        return {};
    }
    const std::uint32_t w = readBe32(data + 4), h = readBe32(data + 8);
    const int channels = data[12];
    if (w == 0 || h == 0 || (channels != 3 && channels != 4) ||
        std::uint64_t{w} * h > static_cast<std::uint64_t>(decodeLimits().maxPixels)) {
        error = "qoi: invalid header";
        return {};
    }
    Image img(static_cast<int>(w), static_cast<int>(h));
    if (img.isNull()) {
        error = "qoi: out of memory";
        return {};
    }
    std::array<Rgba, 64> index{};
    for (Rgba& e : index)
        e.a = 0;
    Rgba px;
    int run = 0;
    std::size_t pos = 14;
    const std::size_t end = size >= 8 ? size - 8 : 0; // the end marker isn't pixel data
    for (std::uint32_t y = 0; y < h; ++y) {
        std::uint8_t* row = img.scanLine(static_cast<int>(y));
        for (std::uint32_t x = 0; x < w; ++x) {
            if (run > 0) {
                --run;
            } else {
                if (pos >= end) {
                    error = "qoi: truncated data";
                    return {};
                }
                const std::uint8_t b1 = data[pos++];
                if (b1 == 0xFE || b1 == 0xFF) {
                    const std::size_t n = b1 == 0xFE ? 3 : 4;
                    if (pos + n > end) {
                        error = "qoi: truncated data";
                        return {};
                    }
                    px.r = data[pos];
                    px.g = data[pos + 1];
                    px.b = data[pos + 2];
                    if (n == 4)
                        px.a = data[pos + 3];
                    pos += n;
                } else if ((b1 & 0xC0) == 0x00) {
                    px = index[b1];
                } else if ((b1 & 0xC0) == 0x40) {
                    px.r = static_cast<std::uint8_t>(px.r + ((b1 >> 4) & 3) - 2);
                    px.g = static_cast<std::uint8_t>(px.g + ((b1 >> 2) & 3) - 2);
                    px.b = static_cast<std::uint8_t>(px.b + (b1 & 3) - 2);
                } else if ((b1 & 0xC0) == 0x80) {
                    if (pos >= end) {
                        error = "qoi: truncated data";
                        return {};
                    }
                    const std::uint8_t b2 = data[pos++];
                    const int dg = (b1 & 0x3F) - 32;
                    px.r = static_cast<std::uint8_t>(px.r + dg - 8 + ((b2 >> 4) & 0x0F));
                    px.g = static_cast<std::uint8_t>(px.g + dg);
                    px.b = static_cast<std::uint8_t>(px.b + dg - 8 + (b2 & 0x0F));
                } else {
                    run = b1 & 0x3F; // run of (value + 1); this pixel is the first
                }
                index[static_cast<std::size_t>(hashOf(px))] = px;
            }
            storePremultiplied(row + x * 4u, px.r, px.g, px.b, channels == 4 ? px.a : 255);
        }
    }
    return img;
}

std::vector<std::uint8_t> encodeQoi(const Image& image) {
    const int w = image.width(), h = image.height();
    bool alpha = false;
    for (int y = 0; y < h && !alpha; ++y)
        for (int x = 0; x < w && !alpha; ++x)
            alpha = image.scanLine(y)[x * 4 + 3] != 255;
    std::vector<std::uint8_t> out = {'q', 'o', 'i', 'f'};
    auto be32 = [&](std::uint32_t v) {
        for (int k = 3; k >= 0; --k)
            out.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
    };
    be32(static_cast<std::uint32_t>(w));
    be32(static_cast<std::uint32_t>(h));
    out.push_back(alpha ? 4 : 3);
    out.push_back(0); // sRGB with linear alpha
    std::array<Rgba, 64> index{};
    for (Rgba& e : index)
        e.a = 0;
    Rgba prev;
    int run = 0;
    const std::size_t total = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    for (std::size_t i = 0; i < total; ++i) {
        const std::uint8_t* p = image.scanLine(static_cast<int>(i / static_cast<std::size_t>(w))) + (i % static_cast<std::size_t>(w)) * 4u;
        Rgba px{unpremultiply(p[2], p[3]), unpremultiply(p[1], p[3]), unpremultiply(p[0], p[3]), p[3]};
        if (px.a == 0)
            px = Rgba{0, 0, 0, 0};
        if (px == prev) {
            ++run;
            if (run == 62 || i + 1 == total) {
                out.push_back(static_cast<std::uint8_t>(0xC0 | (run - 1)));
                run = 0;
            }
            continue;
        }
        if (run > 0) {
            out.push_back(static_cast<std::uint8_t>(0xC0 | (run - 1)));
            run = 0;
        }
        const int h6 = hashOf(px);
        if (index[static_cast<std::size_t>(h6)] == px) {
            out.push_back(static_cast<std::uint8_t>(h6));
        } else {
            index[static_cast<std::size_t>(h6)] = px;
            if (px.a == prev.a) {
                const int dr = static_cast<std::int8_t>(px.r - prev.r);
                const int dg = static_cast<std::int8_t>(px.g - prev.g);
                const int db = static_cast<std::int8_t>(px.b - prev.b);
                const int drg = dr - dg, dbg = db - dg;
                if (dr > -3 && dr < 2 && dg > -3 && dg < 2 && db > -3 && db < 2) {
                    out.push_back(static_cast<std::uint8_t>(0x40 | (dr + 2) << 4 | (dg + 2) << 2 | (db + 2)));
                } else if (drg > -9 && drg < 8 && dg > -33 && dg < 32 && dbg > -9 && dbg < 8) {
                    out.push_back(static_cast<std::uint8_t>(0x80 | (dg + 32)));
                    out.push_back(static_cast<std::uint8_t>((drg + 8) << 4 | (dbg + 8)));
                } else {
                    out.insert(out.end(), {0xFE, px.r, px.g, px.b});
                }
            } else {
                out.insert(out.end(), {0xFF, px.r, px.g, px.b, px.a});
            }
        }
        prev = px;
    }
    out.insert(out.end(), kEnd, kEnd + 8);
    return out;
}

} // namespace lmb::detail
