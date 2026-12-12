// Own TGA (Truevision Targa) decoder and encoder: color-mapped, true color
// (15/16/24/32 bit) and grayscale (8 bit, 16 bit gray+alpha), raw and RLE,
// all four origins.

#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

struct TgaHeader {
    int idLength, colorMapType, imageType;
    int mapFirst, mapLength, mapBits;
    int width, height, bpp, descriptor;
};

TgaHeader readHeader(const std::uint8_t* d) {
    return {d[0], d[1], d[2], readLe16(d + 3), readLe16(d + 5), d[7], readLe16(d + 12), readLe16(d + 14), d[16], d[17]};
}

bool plausible(const TgaHeader& h) {
    const int type = h.imageType & ~8;
    if (h.colorMapType > 1 || h.width <= 0 || h.height <= 0 || (h.imageType & ~11) != 0)
        return false;
    if (type == 1)
        return h.colorMapType == 1 && (h.bpp == 8 || h.bpp == 16) && h.mapLength > 0 &&
               (h.mapBits == 15 || h.mapBits == 16 || h.mapBits == 24 || h.mapBits == 32);
    if (type == 2)
        return h.bpp == 15 || h.bpp == 16 || h.bpp == 24 || h.bpp == 32;
    if (type == 3)
        return h.bpp == 8 || h.bpp == 16;
    return false;
}

// One pixel in file layout -> straight RGBA
Color colorOf(const std::uint8_t* p, int bits, int alphaBits, bool gray) {
    if (gray)
        return bits == 16 ? Color::fromRgba(p[0], p[0], p[0], p[1]) : Color::fromRgb(p[0], p[0], p[0]);
    switch (bits) {
    case 15:
    case 16: {
        const int v = p[0] | (p[1] << 8);
        auto x5 = [](int c) { return static_cast<std::uint8_t>((c << 3) | (c >> 2)); };
        const std::uint8_t a = (bits == 16 && alphaBits == 1) ? ((v & 0x8000) ? 255 : 0) : 255;
        return Color::fromRgba(x5((v >> 10) & 31), x5((v >> 5) & 31), x5(v & 31), a);
    }
    case 24:
        return Color::fromRgb(p[2], p[1], p[0]);
    default:
        return Color::fromRgba(p[2], p[1], p[0], p[3]);
    }
}

} // namespace

bool isTga(const std::uint8_t* data, std::size_t size) {
    if (size < 18)
        return false;
    const TgaHeader h = readHeader(data);
    if (!plausible(h))
        return false;
    // TGA has no signature: a v2 footer is proof, otherwise the header must fit the file
    if (size >= 26 && std::memcmp(data + size - 18, "TRUEVISION-XFILE.", 17) == 0)
        return true;
    const std::size_t mapBytes = static_cast<std::size_t>(h.colorMapType * h.mapLength * ((h.mapBits + 7) / 8));
    return 18u + static_cast<std::size_t>(h.idLength) + mapBytes < size;
}

Image decodeTga(const std::uint8_t* data, std::size_t size, std::string& error) {
    if (!isTga(data, size)) {
        error = "tga: not a TGA file";
        return {};
    }
    const TgaHeader h = readHeader(data);
    const int type = h.imageType & ~8;
    const bool rle = (h.imageType & 8) != 0;
    const int alphaBits = h.descriptor & 15;
    if (std::int64_t{h.width} * h.height > decodeLimits().maxPixels) {
        error = "tga: image too large";
        return {};
    }
    std::size_t pos = 18u + static_cast<std::size_t>(h.idLength);

    std::vector<Color> palette;
    if (h.colorMapType == 1) {
        const int entryBytes = (h.mapBits + 7) / 8;
        const std::size_t bytes = static_cast<std::size_t>(h.mapLength) * static_cast<std::size_t>(entryBytes);
        if (pos + bytes > size) {
            error = "tga: truncated color map";
            return {};
        }
        palette.assign(static_cast<std::size_t>(h.mapFirst), Color::fromRgba(0, 0, 0, 255));
        for (int i = 0; i < h.mapLength; ++i)
            palette.push_back(colorOf(data + pos + static_cast<std::size_t>(i * entryBytes), h.mapBits == 15 ? 15 : h.mapBits,
                                      h.mapBits == 16 ? 1 : 0, false));
        pos += bytes;
    }

    const int bytesPerPixel = (h.bpp + 7) / 8;
    const std::size_t count = static_cast<std::size_t>(h.width) * static_cast<std::size_t>(h.height);
    std::vector<std::uint8_t> raw(count * static_cast<std::size_t>(bytesPerPixel));
    if (!rle) {
        if (pos + raw.size() > size) {
            error = "tga: truncated image data";
            return {};
        }
        std::memcpy(raw.data(), data + pos, raw.size());
    } else {
        std::size_t out = 0;
        const std::size_t bpp = static_cast<std::size_t>(bytesPerPixel);
        while (out < raw.size()) {
            if (pos >= size) {
                error = "tga: truncated RLE data";
                return {};
            }
            const int packet = data[pos++];
            const std::size_t n = static_cast<std::size_t>((packet & 0x7F) + 1);
            const std::size_t room = (raw.size() - out) / bpp;
            const std::size_t take = n < room ? n : room;
            if (packet & 0x80) {
                if (pos + bpp > size) {
                    error = "tga: truncated RLE data";
                    return {};
                }
                for (std::size_t k = 0; k < take; ++k)
                    std::memcpy(raw.data() + out + k * bpp, data + pos, bpp);
                pos += bpp;
            } else {
                if (pos + n * bpp > size) {
                    error = "tga: truncated RLE data";
                    return {};
                }
                std::memcpy(raw.data() + out, data + pos, take * bpp);
                pos += n * bpp;
            }
            out += take * bpp;
        }
    }

    Image img(h.width, h.height);
    if (img.isNull()) {
        error = "tga: out of memory";
        return {};
    }
    const bool topDown = (h.descriptor & 0x20) != 0;
    const bool rightToLeft = (h.descriptor & 0x10) != 0;
    bool anyAlpha = false;
    for (int y = 0; y < h.height; ++y) {
        const int dy = topDown ? y : h.height - 1 - y;
        std::uint8_t* row = img.scanLine(dy);
        for (int x = 0; x < h.width; ++x) {
            const std::uint8_t* p = raw.data() + static_cast<std::size_t>(y * h.width + x) * static_cast<std::size_t>(bytesPerPixel);
            Color c;
            if (type == 1) {
                const std::size_t idx = h.bpp == 16 ? readLe16(p) : p[0];
                c = idx < palette.size() ? palette[idx] : Color::fromRgba(0, 0, 0, 255);
            } else {
                c = colorOf(p, h.bpp, alphaBits, type == 3);
            }
            anyAlpha = anyAlpha || c.a != 0;
            const int dx = rightToLeft ? h.width - 1 - x : x;
            storePremultiplied(row + static_cast<std::size_t>(dx) * 4u, c);
        }
    }
    // 32-bit files whose alpha is all zero were written without alpha (common): show them opaque
    if (type == 2 && h.bpp == 32 && !anyAlpha) {
        for (int y = 0; y < h.height; ++y) {
            std::uint8_t* row = img.scanLine(y);
            const std::uint8_t* p = raw.data() + static_cast<std::size_t>((topDown ? y : h.height - 1 - y) * h.width) * 4u;
            for (int x = 0; x < h.width; ++x) {
                const int dx = rightToLeft ? h.width - 1 - x : x;
                std::uint8_t* d = row + static_cast<std::size_t>(dx) * 4u;
                d[0] = p[x * 4 + 0];
                d[1] = p[x * 4 + 1];
                d[2] = p[x * 4 + 2];
                d[3] = 255;
            }
        }
    }
    return img;
}

std::vector<std::uint8_t> encodeTga(const Image& image, bool rle, bool keepAlpha) {
    const int w = image.width(), h = image.height();
    bool alpha = false;
    if (keepAlpha)
        for (int y = 0; y < h && !alpha; ++y)
            for (int x = 0; x < w && !alpha; ++x)
                alpha = image.scanLine(y)[x * 4 + 3] != 255;
    const int bpp = alpha ? 4 : 3;
    std::vector<std::uint8_t> out(18, 0);
    out[2] = static_cast<std::uint8_t>(rle ? 10 : 2);
    out[12] = static_cast<std::uint8_t>(w);
    out[13] = static_cast<std::uint8_t>(w >> 8);
    out[14] = static_cast<std::uint8_t>(h);
    out[15] = static_cast<std::uint8_t>(h >> 8);
    out[16] = static_cast<std::uint8_t>(bpp * 8);
    out[17] = static_cast<std::uint8_t>(0x20 | (alpha ? 8 : 0)); // top-down
    std::vector<std::uint8_t> row(static_cast<std::size_t>(w) * static_cast<std::size_t>(bpp));
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* s = image.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const std::uint8_t a = s[x * 4 + 3];
            std::uint8_t* d = row.data() + static_cast<std::size_t>(x) * static_cast<std::size_t>(bpp);
            for (int k = 0; k < 3; ++k)
                d[k] = alpha ? unpremultiply(s[x * 4 + k], a) : s[x * 4 + k];
            if (alpha)
                d[3] = a;
        }
        if (!rle) {
            out.insert(out.end(), row.begin(), row.end());
            continue;
        }
        // RLE packets never cross rows (TGA 2.0 recommendation)
        auto px = [&](int x) { return row.data() + static_cast<std::size_t>(x) * static_cast<std::size_t>(bpp); };
        auto same = [&](int a, int b) { return std::memcmp(px(a), px(b), static_cast<std::size_t>(bpp)) == 0; };
        int x = 0;
        while (x < w) {
            int run = 1;
            while (x + run < w && run < 128 && same(x, x + run))
                ++run;
            if (run >= 2) {
                out.push_back(static_cast<std::uint8_t>(0x80 | (run - 1)));
                out.insert(out.end(), px(x), px(x) + bpp);
                x += run;
                continue;
            }
            int lit = 1;
            while (x + lit < w && lit < 128 && !(x + lit + 1 < w && same(x + lit, x + lit + 1)))
                ++lit;
            out.push_back(static_cast<std::uint8_t>(lit - 1));
            out.insert(out.end(), px(x), px(x) + lit * bpp);
            x += lit;
        }
    }
    // TGA 2.0 footer (no extension/developer areas)
    const char footer[] = "\0\0\0\0\0\0\0\0TRUEVISION-XFILE.";
    out.insert(out.end(), footer, footer + sizeof footer); // includes the final '\0'
    return out;
}

} // namespace lmb::detail
