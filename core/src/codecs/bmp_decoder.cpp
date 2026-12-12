// Own BMP decoder: OS/2 core header and BITMAPINFOHEADER up to V5, 1/4/8 bit
// palette, 16/24/32 bit, BI_BITFIELDS / BI_ALPHABITFIELDS, RLE8, RLE4,
// bottom-up and top-down, embedded PNG.

#include <bit>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

enum Compression : std::uint32_t { BiRgb = 0, BiRle8 = 1, BiRle4 = 2, BiBitfields = 3, BiJpeg = 4, BiPng = 5, BiAlphaBitfields = 6 };

struct Channel {
    std::uint32_t mask = 0;
    int shift = 0;
    std::uint32_t max = 0;

    explicit Channel(std::uint32_t m = 0) : mask(m) {
        if (m != 0) {
            shift = std::countr_zero(m);
            max = m >> shift;
        }
    }
    bool present() const { return mask != 0; }
    std::uint8_t extract(std::uint32_t px) const {
        if (max == 0)
            return 0;
        const std::uint64_t v = (px & mask) >> shift;
        return static_cast<std::uint8_t>((v * 255u + max / 2u) / max);
    }
};

} // namespace

bool isBmp(const std::uint8_t* data, std::size_t size) {
    return size >= 18 && data[0] == 'B' && data[1] == 'M';
}

Image decodeBmp(const std::uint8_t* data, std::size_t size, std::string& error) {
    if (!isBmp(data, size)) {
        error = "bmp: not a BMP file";
        return {};
    }
    const std::uint32_t dataOffset = readLe32(data + 10);
    const std::uint32_t headerSize = readLe32(data + 14);
    if (headerSize < 12 || 14u + std::size_t{headerSize} > size) {
        error = "bmp: invalid or truncated header";
        return {};
    }

    const std::uint8_t* h = data + 14;
    std::int64_t width = 0;
    std::int64_t height = 0;
    int bpp = 0;
    std::uint32_t compression = BiRgb;
    std::uint32_t colorsUsed = 0;
    std::size_t paletteEntrySize = 4;
    std::uint32_t masks[4] = {0, 0, 0, 0};
    std::size_t afterHeader = 14u + headerSize;

    if (headerSize == 12) { // OS/2 BITMAPCOREHEADER
        width = readLe16(h + 4);
        height = static_cast<std::int16_t>(readLe16(h + 6));
        bpp = readLe16(h + 10);
        paletteEntrySize = 3;
    } else if (headerSize >= 40) {
        width = readLe32s(h + 4);
        height = readLe32s(h + 8);
        bpp = readLe16(h + 14);
        compression = readLe32(h + 16);
        colorsUsed = readLe32(h + 32);
        if (headerSize >= 52) {
            masks[0] = readLe32(h + 40);
            masks[1] = readLe32(h + 44);
            masks[2] = readLe32(h + 48);
        }
        if (headerSize >= 56)
            masks[3] = readLe32(h + 52);
        if (headerSize == 40 && (compression == BiBitfields || compression == BiAlphaBitfields)) {
            const std::size_t n = compression == BiAlphaBitfields ? 4 : 3;
            if (afterHeader + n * 4 > size) {
                error = "bmp: truncated color masks";
                return {};
            }
            for (std::size_t i = 0; i < n; ++i)
                masks[i] = readLe32(data + afterHeader + i * 4);
            afterHeader += n * 4;
        }
    } else {
        error = "bmp: unsupported header size";
        return {};
    }

    if (compression == BiPng) {
        if (dataOffset >= size) {
            error = "bmp: truncated PNG data";
            return {};
        }
        return decodePng(data + dataOffset, size - dataOffset, error);
    }
    if (compression == BiJpeg) {
        if (dataOffset >= size) {
            error = "bmp: truncated JPEG data";
            return {};
        }
        return decodeJpeg(data + dataOffset, size - dataOffset, error);
    }

    const bool topDown = height < 0;
    if (topDown)
        height = -height;
    if (width <= 0 || height <= 0 || width > 0x7FFFFFFF || height > 0x7FFFFFFF || width * height > decodeLimits().maxPixels) {
        error = "bmp: invalid image size";
        return {};
    }
    const int w = static_cast<int>(width);
    const int hgt = static_cast<int>(height);

    const bool rle = compression == BiRle8 || compression == BiRle4;
    if ((compression == BiRle8 && bpp != 8) || (compression == BiRle4 && bpp != 4) ||
        ((compression == BiBitfields || compression == BiAlphaBitfields) && bpp != 16 && bpp != 32) ||
        (compression > BiAlphaBitfields) || (rle && topDown)) {
        error = "bmp: unsupported compression";
        return {};
    }
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) {
        error = "bmp: unsupported bit depth";
        return {};
    }

    std::vector<Color> palette;
    if (bpp <= 8) {
        std::size_t count = colorsUsed != 0 ? colorsUsed : (std::size_t{1} << bpp);
        if (count > 256)
            count = 256;
        if (afterHeader + count * paletteEntrySize > size) {
            error = "bmp: truncated palette";
            return {};
        }
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint8_t* e = data + afterHeader + i * paletteEntrySize;
            palette.push_back(Color::fromRgb(e[2], e[1], e[0]));
        }
    }

    Image img(w, hgt);
    if (img.isNull()) {
        error = "bmp: out of memory";
        return {};
    }
    if (dataOffset >= size) {
        error = "bmp: truncated pixel data";
        return {};
    }

    auto putIndex = [&](int x, int y, std::uint32_t index) {
        const Color c = index < palette.size() ? palette[index] : Color::fromRgb(0, 0, 0);
        storePremultiplied(img.scanLine(y) + static_cast<std::size_t>(x) * 4u, c);
    };

    if (rle) {
        // Unset pixels stay transparent. Rows are stored bottom-up.
        const std::uint8_t* p = data + dataOffset;
        const std::uint8_t* end = data + size;
        int x = 0;
        int row = 0;
        auto set = [&](std::uint32_t index) {
            if (x < w && row < hgt)
                putIndex(x, hgt - 1 - row, index);
            ++x;
        };
        while (p + 2 <= end && row < hgt) {
            const std::uint8_t count = p[0];
            const std::uint8_t value = p[1];
            p += 2;
            if (count > 0) {
                for (int i = 0; i < count; ++i) {
                    if (compression == BiRle8)
                        set(value);
                    else
                        set((i & 1) ? (value & 0x0Fu) : (value >> 4u));
                }
                continue;
            }
            if (value == 0) { // end of line
                x = 0;
                ++row;
            } else if (value == 1) { // end of bitmap
                break;
            } else if (value == 2) { // delta
                if (p + 2 > end)
                    break;
                x += p[0];
                row += p[1];
                p += 2;
            } else { // absolute run of `value` pixels
                const std::size_t bytes = compression == BiRle8 ? value : (value + 1u) / 2u;
                if (p + bytes > end)
                    break;
                for (int i = 0; i < value; ++i) {
                    if (compression == BiRle8)
                        set(p[i]);
                    else
                        set((i & 1) ? (p[i / 2] & 0x0Fu) : (p[i / 2] >> 4u));
                }
                p += bytes + (bytes & 1u); // padded to 16 bit
            }
        }
        return img;
    }

    const std::size_t stride = ((static_cast<std::size_t>(w) * static_cast<std::size_t>(bpp) + 31u) / 32u) * 4u;
    if (size - dataOffset < stride * static_cast<std::size_t>(hgt)) {
        error = "bmp: truncated pixel data";
        return {};
    }

    if (bpp <= 8) {
        for (int r = 0; r < hgt; ++r) {
            const std::uint8_t* src = data + dataOffset + static_cast<std::size_t>(r) * stride;
            const int y = topDown ? r : hgt - 1 - r;
            for (int x = 0; x < w; ++x) {
                const std::size_t bit = static_cast<std::size_t>(x) * static_cast<std::size_t>(bpp);
                const unsigned shift = 8u - static_cast<unsigned>(bpp) - static_cast<unsigned>(bit & 7u);
                putIndex(x, y, (std::uint32_t{src[bit >> 3]} >> shift) & ((1u << bpp) - 1u));
            }
        }
        return img;
    }

    if (bpp == 24) {
        for (int r = 0; r < hgt; ++r) {
            const std::uint8_t* src = data + dataOffset + static_cast<std::size_t>(r) * stride;
            std::uint8_t* dst = img.scanLine(topDown ? r : hgt - 1 - r);
            for (int x = 0; x < w; ++x, src += 3, dst += 4)
                storePremultiplied(dst, src[2], src[1], src[0], 255);
        }
        return img;
    }

    // 16 and 32 bit: masks.
    const bool bitfields = compression == BiBitfields || compression == BiAlphaBitfields;
    if (!bitfields) {
        if (bpp == 16) {
            masks[0] = 0x7C00; masks[1] = 0x03E0; masks[2] = 0x001F; masks[3] = 0;
        } else {
            masks[0] = 0x00FF0000; masks[1] = 0x0000FF00; masks[2] = 0x000000FF; masks[3] = 0xFF000000;
        }
    }
    const Channel cr(masks[0]), cg(masks[1]), cb(masks[2]);
    Channel ca(masks[3]);

    auto pixelAt = [&](int r, int x) -> std::uint32_t {
        const std::uint8_t* src = data + dataOffset + static_cast<std::size_t>(r) * stride +
                                  static_cast<std::size_t>(x) * static_cast<std::size_t>(bpp / 8);
        return bpp == 16 ? readLe16(src) : readLe32(src);
    };

    // 32-bit BI_RGB officially has no alpha, but many programs write one.
    // Use it unless every alpha byte is zero.
    if (!bitfields && bpp == 32) {
        bool anyAlpha = false;
        for (int r = 0; r < hgt && !anyAlpha; ++r)
            for (int x = 0; x < w && !anyAlpha; ++x)
                anyAlpha = (pixelAt(r, x) >> 24) != 0;
        if (!anyAlpha)
            ca = Channel(0);
    }

    for (int r = 0; r < hgt; ++r) {
        std::uint8_t* dst = img.scanLine(topDown ? r : hgt - 1 - r);
        for (int x = 0; x < w; ++x, dst += 4) {
            const std::uint32_t px = pixelAt(r, x);
            storePremultiplied(dst, cr.extract(px), cg.extract(px), cb.extract(px), ca.present() ? ca.extract(px) : 255);
        }
    }
    return img;
}

} // namespace lmb::detail
