// Own TIFF decoder and encoder (baseline TIFF 6.0 plus common extensions).
// Decoder: little/big endian, strips and tiles, chunky and planar, no /
// LZW / Deflate / PackBits / JPEG (new style) compression, horizontal
// predictor, gray (both polarities), palette, RGB(A), CMYK, 1..16 bit,
// associated and unassociated alpha. Reads the first page.
// Encoder: 8-bit RGB or RGBA (unassociated alpha), none/LZW/Deflate/PackBits.

#include <algorithm>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "codecs/packbits.h"
#include "codecs/deflate.h"
#include "codecs/exif.h"
#include "codecs/inflate.h"
#include "deep_image.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

enum : int { kNone = 1, kLzw = 5, kOldJpeg = 6, kJpeg = 7, kDeflate = 8, kDeflateAdobe = 32946, kPackBits = 32773 };

// ---- TIFF LZW (MSB first, "early change") ----
bool tiffLzwDecode(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::size_t expected) {
    constexpr int kClear = 256, kEoi = 257;
    std::vector<std::vector<std::uint8_t>> table;
    auto reset = [&] {
        table.assign(258, {});
        for (int i = 0; i < 256; ++i)
            table[static_cast<std::size_t>(i)] = {static_cast<std::uint8_t>(i)};
    };
    reset();
    int width = 9;
    std::uint32_t buf = 0;
    int bits = 0;
    std::size_t pos = 0;
    int prev = -1;
    out.clear();
    out.reserve(expected);
    while (out.size() < expected) {
        while (bits < width && pos < size) {
            buf = (buf << 8) | data[pos++];
            bits += 8;
        }
        if (bits < width)
            break;
        const int code = static_cast<int>((buf >> (bits - width)) & ((1u << width) - 1u));
        bits -= width;
        if (code == kEoi)
            break;
        if (code == kClear) {
            reset();
            width = 9;
            prev = -1;
            continue;
        }
        std::vector<std::uint8_t> entry;
        if (code < static_cast<int>(table.size())) {
            entry = table[static_cast<std::size_t>(code)];
            if (entry.empty())
                return false;
        } else if (code == static_cast<int>(table.size()) && prev >= 0) {
            entry = table[static_cast<std::size_t>(prev)];
            entry.push_back(entry.front());
        } else {
            return false;
        }
        out.insert(out.end(), entry.begin(), entry.end());
        if (prev >= 0 && table.size() < 4096) {
            std::vector<std::uint8_t> add = table[static_cast<std::size_t>(prev)];
            add.push_back(entry.front());
            table.push_back(std::move(add));
        }
        if (static_cast<int>(table.size()) + 1 >= (1 << width) && width < 12)
            ++width; // early change: one code before the table is full
        prev = code;
    }
    if (out.size() > expected)
        out.resize(expected);
    return true;
}

std::vector<std::uint8_t> tiffLzwEncode(const std::uint8_t* data, std::size_t size) {
    std::vector<std::uint8_t> out;
    std::uint32_t buf = 0;
    int bits = 0;
    auto put = [&](int code, int width) {
        buf = (buf << width) | static_cast<std::uint32_t>(code);
        bits += width;
        while (bits >= 8) {
            out.push_back(static_cast<std::uint8_t>(buf >> (bits - 8)));
            bits -= 8;
        }
    };
    constexpr int kClear = 256, kEoi = 257;
    constexpr std::size_t kTable = 1u << 14;
    std::vector<std::int32_t> keys(kTable, -1);
    std::vector<std::int16_t> vals(kTable, 0);
    int width = 9, next = 258;
    put(kClear, width);
    if (size == 0) {
        put(kEoi, width);
    } else {
        int cur = data[0];
        for (std::size_t i = 1; i < size; ++i) {
            const int k = data[i];
            const std::int32_t key = (cur << 8) | k;
            std::size_t h = (static_cast<std::uint32_t>(key) * 2654435761u) >> (32 - 14);
            while (keys[h] != -1 && keys[h] != key)
                h = (h + 1) & (kTable - 1);
            if (keys[h] == key) {
                cur = vals[h];
                continue;
            }
            put(cur, width);
            if (next < 4094) {
                keys[h] = key;
                vals[h] = static_cast<std::int16_t>(next++);
                if (next + 1 >= (1 << width) + 1 && width < 12) // mirrors the decoder's early change
                    ++width;
            } else {
                put(kClear, width);
                std::fill(keys.begin(), keys.end(), -1);
                width = 9;
                next = 258;
            }
            cur = k;
        }
        put(cur, width);
        put(kEoi, width);
    }
    if (bits > 0)
        out.push_back(static_cast<std::uint8_t>(buf << (8 - bits)));
    return out;
}

struct Ifd {
    bool le = true;
    const std::uint8_t* d = nullptr;
    std::size_t size = 0;

    std::uint16_t u16(std::size_t o) const { return le ? readLe16(d + o) : readBe16(d + o); }
    std::uint32_t u32(std::size_t o) const { return le ? readLe32(d + o) : readBe32(d + o); }
};

struct Tag {
    std::uint16_t type = 0;
    std::uint32_t count = 0;
    std::size_t offset = 0; // where the values are
};

std::size_t typeSize(std::uint16_t type) {
    switch (type) {
    case 1: case 2: case 6: case 7: return 1;
    case 3: case 8: return 2;
    case 4: case 9: case 11: return 4;
    case 5: case 10: case 12: return 8;
    default: return 0;
    }
}

} // namespace

bool isTiff(const std::uint8_t* data, std::size_t size) {
    return size >= 8 && ((data[0] == 'I' && data[1] == 'I' && data[2] == 42 && data[3] == 0) ||
                         (data[0] == 'M' && data[1] == 'M' && data[2] == 0 && data[3] == 42));
}

// The image directories that are pages (reduced-resolution previews left out), in file order.
static std::vector<std::size_t> tiffPageIfds(const std::uint8_t* data, std::size_t size) {
    std::vector<std::size_t> pages, all;
    if (!isTiff(data, size))
        return pages;
    Ifd f{data[0] == 'I', data, size};
    std::size_t ifd = f.u32(4);
    while (ifd >= 8 && ifd + 2 <= size && all.size() < 10000) {
        if (std::find(all.begin(), all.end(), ifd) != all.end())
            break; // (a loop)
        all.push_back(ifd);
        const std::size_t count = f.u16(ifd);
        if (ifd + 2 + count * 12 + 4 > size)
            break;
        std::uint32_t subfile = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t e = ifd + 2 + i * 12;
            if (f.u16(e) == 254)
                subfile = f.u32(e + 8);
        }
        if ((subfile & 1u) == 0)
            pages.push_back(ifd);
        ifd = f.u32(ifd + 2 + count * 12);
    }
    if (pages.empty() && !all.empty())
        pages.push_back(all.front());
    return pages;
}

static Image decodeTiffPixels(const std::uint8_t* data, std::size_t size, std::string& error, std::size_t ifd, DeepImage* deep) {
    auto fail = [&](const char* msg) {
        error = std::string("tiff: ") + msg;
        return Image();
    };
    if (!isTiff(data, size))
        return fail("not a TIFF file");
    Ifd f{data[0] == 'I', data, size};
    if (ifd + 2 > size)
        return fail("truncated directory");
    const std::size_t count = f.u16(ifd);
    if (ifd + 2 + count * 12 > size)
        return fail("truncated directory");

    std::vector<std::pair<std::uint16_t, Tag>> tags;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t e = ifd + 2 + i * 12;
        Tag t{f.u16(e + 2), f.u32(e + 4), e + 8};
        const std::size_t bytes = typeSize(t.type) * t.count;
        if (bytes > 4)
            t.offset = f.u32(e + 8);
        if (typeSize(t.type) == 0 || t.offset + bytes > size)
            continue; // unknown type or out of range: ignore the tag
        tags.push_back({f.u16(e), t});
    }
    auto find = [&](std::uint16_t id) -> const Tag* {
        for (const auto& p : tags)
            if (p.first == id)
                return &p.second;
        return nullptr;
    };
    auto value = [&](const Tag& t, std::size_t i) -> std::uint32_t {
        const std::size_t o = t.offset + i * typeSize(t.type);
        switch (t.type) {
        case 1: case 6: case 7: return f.d[o];
        case 3: case 8: return f.u16(o);
        default: return f.u32(o);
        }
    };
    auto get = [&](std::uint16_t id, std::uint32_t fallback) -> std::uint32_t {
        const Tag* t = find(id);
        return t && t->count > 0 ? value(*t, 0) : fallback;
    };
    auto array = [&](std::uint16_t id) {
        std::vector<std::uint32_t> v;
        if (const Tag* t = find(id))
            for (std::uint32_t i = 0; i < t->count; ++i)
                v.push_back(value(*t, i));
        return v;
    };

    const std::uint32_t W = get(256, 0), H = get(257, 0);
    if (W == 0 || H == 0 || std::uint64_t{W} * H > static_cast<std::uint64_t>(decodeLimits().maxPixels))
        return fail("invalid image size");
    const std::uint32_t spp = get(277, 1);
    const std::uint32_t bps = get(258, 1);
    const std::uint32_t compression = get(259, kNone);
    const std::uint32_t photometric = get(262, spp >= 3 ? 2 : 1);
    const std::uint32_t planar = get(284, 1);
    const std::uint32_t predictor = get(317, 1);
    const std::uint32_t sampleFormat = get(339, 1);
    const std::vector<std::uint32_t> extra = array(338);
    const bool floats = sampleFormat == 3;
    if (spp < 1 || spp > 8 || (!floats && bps != 1 && bps != 2 && bps != 4 && bps != 8 && bps != 16) ||
        (floats && bps != 16 && bps != 24 && bps != 32 && bps != 64))
        return fail("unsupported bits per sample");
    if (sampleFormat != 1 && sampleFormat != 2 && !floats)
        return fail("unsupported sample format");
    if (compression == kOldJpeg)
        return fail("old-style JPEG compression is not supported");

    // JPEG compression: every strip/tile is a JPEG stream; the result is RGB.
    const bool jpeg = compression == kJpeg;
    // uncompressed (not JPEG) YCbCr: chroma subsampled in units of hs x vs pixels (8 bit)
    std::uint32_t ycHs = 1, ycVs = 1;
    if (photometric == 6 && !jpeg) {
        const std::vector<std::uint32_t> sub = array(530);
        ycHs = sub.size() >= 1 ? sub[0] : 2;
        ycVs = sub.size() >= 2 ? sub[1] : 2;
        if ((ycHs != 1 && ycHs != 2 && ycHs != 4) || (ycVs != 1 && ycVs != 2 && ycVs != 4) || bps != 8 || spp != 3 || planar != 1)
            return fail("unsupported YCbCr layout");
    }
    const bool ycUnits = photometric == 6 && !jpeg && (ycHs != 1 || ycVs != 1);
    std::vector<std::uint8_t> ycY, ycCb, ycCr; // full-size planes of the subsampled layout
    if (ycUnits) { // (allocated here: a file without any readable unit still gets gray planes)
        ycY.assign(std::size_t{W} * H, 0);
        ycCb.assign(std::size_t{W} * H, 128);
        ycCr.assign(std::size_t{W} * H, 128);
    }

    const bool tiled = find(322) != nullptr;
    const std::uint32_t tileW = tiled ? get(322, 0) : W;
    const std::uint32_t tileH = tiled ? get(323, 0) : std::min(get(278, H), H);
    if (tileW == 0 || tileH == 0)
        return fail("invalid strip/tile size");
    const std::vector<std::uint32_t> offsets = array(tiled ? 324 : 273);
    const std::vector<std::uint32_t> counts = array(tiled ? 325 : 279);
    const std::uint32_t across = (W + tileW - 1) / tileW;
    const std::uint32_t down = (H + tileH - 1) / tileH;
    const std::uint32_t planes = planar == 2 ? spp : 1;
    const std::uint32_t chunkSpp = planar == 2 ? 1 : spp;
    if (offsets.size() < std::size_t{across} * down * planes)
        return fail("missing strip/tile offsets");

    // full-size sample planes (chunky: one plane with all samples)
    const std::size_t rowBytes = (std::size_t{W} * chunkSpp * bps + 7) / 8;
    std::vector<std::vector<std::uint8_t>> plane(planes, std::vector<std::uint8_t>(rowBytes * H, 0));
    Image jpegImage;
    if (jpeg)
        jpegImage = Image(static_cast<int>(W), static_cast<int>(H));

    const Tag* jpegTables = find(347);
    for (std::uint32_t p = 0; p < planes; ++p)
        for (std::uint32_t ty = 0; ty < down; ++ty)
            for (std::uint32_t tx = 0; tx < across; ++tx) {
                const std::size_t idx = (std::size_t{p} * down + ty) * across + tx;
                const std::size_t off = offsets[idx];
                const std::size_t len = idx < counts.size() ? counts[idx] : size - std::min<std::size_t>(off, size);
                if (off >= size || len > size - off)
                    continue; // missing chunk: stays empty
                const std::uint32_t rowsHere = tiled ? tileH : std::min(tileH, H - ty * tileH);
                const std::size_t chunkRow = (std::size_t{tileW} * chunkSpp * bps + 7) / 8;
                const std::uint32_t unitsX = (tileW + ycHs - 1) / ycHs, unitsY = (rowsHere + ycVs - 1) / ycVs;
                const std::size_t unitBytes = std::size_t{ycHs} * ycVs + 2;
                const std::size_t expected = ycUnits ? std::size_t{unitsX} * unitsY * unitBytes : chunkRow * rowsHere;

                if (jpeg) {
                    std::vector<std::uint8_t> stream;
                    if (jpegTables && jpegTables->count > 4) { // tables without EOI + chunk without SOI
                        stream.assign(data + jpegTables->offset, data + jpegTables->offset + jpegTables->count - 2);
                        stream.insert(stream.end(), data + off + 2, data + off + len);
                    } else {
                        stream.assign(data + off, data + off + len);
                    }
                    std::string jerr;
                    const Image part = decodeJpeg(stream.data(), stream.size(), jerr);
                    if (part.isNull())
                        return fail("cannot decode a JPEG strip/tile");
                    for (int y = 0; y < part.height(); ++y) {
                        const std::uint32_t dy = ty * tileH + static_cast<std::uint32_t>(y);
                        if (dy >= H)
                            break;
                        const std::uint32_t wcopy = std::min<std::uint32_t>(static_cast<std::uint32_t>(part.width()), W - tx * tileW);
                        std::memcpy(jpegImage.scanLine(static_cast<int>(dy)) + std::size_t{tx} * tileW * 4u, part.scanLine(y),
                                    std::size_t{wcopy} * 4u);
                    }
                    continue;
                }

                std::vector<std::uint8_t> raw;
                const std::uint8_t* src = data + off;
                switch (compression) {
                case kNone:
                    raw.assign(src, src + std::min(len, expected));
                    break;
                case kLzw:
                    if (!tiffLzwDecode(src, len, raw, expected))
                        return fail("invalid LZW data");
                    break;
                case kDeflate:
                case kDeflateAdobe: {
                    std::string zerr;
                    if (!zlibDecompress(src, len, raw, expected, zerr))
                        return fail("invalid Deflate data");
                    break;
                }
                case kPackBits:
                    if (!packBitsDecode(src, len, raw, expected))
                        return fail("invalid PackBits data");
                    break;
                default:
                    return fail("unsupported compression");
                }
                raw.resize(expected, 0);

                if (ycUnits) { // each unit: hs*vs luma samples, then Cb, Cr
                    for (std::uint32_t uy = 0; uy < unitsY; ++uy)
                        for (std::uint32_t ux = 0; ux < unitsX; ++ux) {
                            const std::uint8_t* u = raw.data() + (std::size_t{uy} * unitsX + ux) * unitBytes;
                            for (std::uint32_t j = 0; j < ycVs; ++j)
                                for (std::uint32_t i = 0; i < ycHs; ++i) {
                                    const std::uint32_t x = tx * tileW + ux * ycHs + i, y = ty * tileH + uy * ycVs + j;
                                    if (x >= W || y >= H || ux * ycHs + i >= tileW || uy * ycVs + j >= rowsHere)
                                        continue;
                                    const std::size_t at = std::size_t{y} * W + x;
                                    ycY[at] = u[j * ycHs + i];
                                    ycCb[at] = u[ycHs * ycVs];
                                    ycCr[at] = u[ycHs * ycVs + 1];
                                }
                        }
                    continue;
                }
                if (predictor == 3 && floats) { // floating point: byte deltas over the row, then the bytes of each sample regrouped
                    const std::size_t bytesPer = bps / 8, n = std::size_t{tileW} * chunkSpp;
                    std::vector<std::uint8_t> tmp(chunkRow);
                    for (std::uint32_t r = 0; r < rowsHere; ++r) {
                        std::uint8_t* row = raw.data() + r * chunkRow;
                        for (std::size_t i = chunkSpp; i < chunkRow; ++i)
                            row[i] = static_cast<std::uint8_t>(row[i] + row[i - chunkSpp]);
                        for (std::size_t i = 0; i < n; ++i)
                            for (std::size_t k = 0; k < bytesPer; ++k) // plane k holds the k-th most significant bytes
                                tmp[i * bytesPer + k] = row[k * n + i];
                        std::memcpy(row, tmp.data(), chunkRow);
                    }
                }
                if (predictor == 2) { // horizontal differencing per row
                    const std::size_t stride = chunkSpp;
                    for (std::uint32_t r = 0; r < rowsHere; ++r) {
                        std::uint8_t* row = raw.data() + r * chunkRow;
                        if (bps == 8) {
                            for (std::size_t i = stride; i < std::size_t{tileW} * stride; ++i)
                                row[i] = static_cast<std::uint8_t>(row[i] + row[i - stride]);
                        } else if (bps == 16) {
                            for (std::size_t i = stride; i < std::size_t{tileW} * stride; ++i) {
                                const std::uint16_t a = f.le ? readLe16(row + 2 * (i - stride)) : readBe16(row + 2 * (i - stride));
                                const std::uint16_t b = f.le ? readLe16(row + 2 * i) : readBe16(row + 2 * i);
                                const auto v = static_cast<std::uint16_t>(a + b);
                                row[2 * i] = static_cast<std::uint8_t>(f.le ? v : v >> 8);
                                row[2 * i + 1] = static_cast<std::uint8_t>(f.le ? v >> 8 : v);
                            }
                        }
                    }
                }
                // copy the chunk into the plane
                const std::size_t x0 = (std::size_t{tx} * tileW * chunkSpp * bps) / 8;
                for (std::uint32_t r = 0; r < rowsHere; ++r) {
                    const std::uint32_t y = ty * tileH + r;
                    if (y >= H)
                        break;
                    const std::size_t n = std::min(chunkRow, rowBytes - std::min(x0, rowBytes));
                    std::memcpy(&plane[p][std::size_t{y} * rowBytes + x0], raw.data() + r * chunkRow, n);
                }
            }

    if (jpeg)
        return jpegImage;

    // ---- samples -> premultiplied BGRA ----
    auto sample = [&](std::uint32_t s, std::uint32_t x, std::uint32_t y) -> std::uint32_t {
        const std::uint32_t p = planar == 2 ? s : 0;
        const std::uint32_t si = planar == 2 ? 0 : s;
        const std::uint8_t* row = &plane[p][std::size_t{y} * rowBytes];
        const std::size_t index = std::size_t{x} * chunkSpp + si;
        switch (bps) {
        case 8: return row[index];
        case 16: return f.le ? readLe16(row + 2 * index) : readBe16(row + 2 * index);
        default: {
            const std::size_t bit = index * bps;
            return (std::uint32_t{row[bit >> 3]} >> (8u - bps - (bit & 7u))) & ((1u << bps) - 1u);
        }
        }
    };
    const std::uint32_t maxv = floats ? 255u : (1u << bps) - 1u;
    auto to8 = [&](std::uint32_t v) { return static_cast<std::uint8_t>((v * 255u + maxv / 2u) / maxv); };
    // float samples (after the float predictor: big-endian byte order; else the file's)
    const bool floatBigEndian = predictor == 3 || !f.le;
    auto fsample = [&](std::uint32_t s, std::uint32_t x, std::uint32_t y) -> double {
        const std::uint32_t p = planar == 2 ? s : 0;
        const std::uint32_t si = planar == 2 ? 0 : s;
        const std::uint8_t* q = &plane[p][std::size_t{y} * rowBytes + (std::size_t{x} * chunkSpp + si) * (bps / 8)];
        std::uint8_t b[8];
        const std::size_t n = bps / 8;
        for (std::size_t k = 0; k < n; ++k)
            b[k] = floatBigEndian ? q[n - 1 - k] : q[k]; // -> little-endian
        if (bps == 16)
            return halfToFloat(static_cast<std::uint16_t>(b[0] | (b[1] << 8)));
        if (bps == 24) { // 24-bit float: sign, 7-bit exponent (bias 63), 16-bit mantissa
            const std::uint32_t v = std::uint32_t{b[0]} | (std::uint32_t{b[1]} << 8) | (std::uint32_t{b[2]} << 16);
            const int e = static_cast<int>((v >> 16) & 0x7F), m = static_cast<int>(v & 0xFFFF);
            const double mag = e == 0 ? std::ldexp(m / 65536.0, -62) : std::ldexp(1.0 + m / 65536.0, e - 63);
            return (v & 0x800000u) ? -mag : mag;
        }
        if (bps == 32) {
            float fv;
            std::memcpy(&fv, b, 4);
            return fv;
        }
        double dv;
        std::memcpy(&dv, b, 8);
        return dv;
    };
    // a sample in 8 bits: float color samples without an ICC profile are linear light (like
    // Photoshop's 32 bit; GIMP reads them as already encoded), with one they are encoded in it;
    // alpha stays linear
    const bool floatLinear = find(34675) == nullptr;
    auto chan8 = [&](std::uint32_t s, std::uint32_t x, std::uint32_t y, bool color, bool invert = false) -> std::uint8_t {
        if (floats) {
            double v = fsample(s, x, y);
            if (invert)
                v = 1.0 - v;
            return color && floatLinear ? linearToSrgb8(v)
                                        : static_cast<std::uint8_t>(std::lround(std::clamp(std::isfinite(v) ? v : 0.0, 0.0, 1.0) * 255.0));
        }
        const std::uint8_t v = to8(sample(s, x, y));
        return invert ? static_cast<std::uint8_t>(255 - v) : v;
    };

    const std::vector<std::uint32_t> colormap = array(320);
    const std::uint32_t colorSamples = photometric == 5 ? 4 : (photometric == 2 || photometric == 6 ? 3 : 1);
    const bool hasAlpha = spp > colorSamples;
    const bool associated = hasAlpha && !extra.empty() && extra[0] == 1;
    if (photometric == 3 && (floats || colormap.size() < 3u * (1u << bps)))
        return fail("palette image without a color map");
    if (photometric > 6 || photometric == 4)
        return fail("unsupported photometric interpretation");
    if (photometric == 6 && floats)
        return fail("float YCbCr is not supported");
    // YCbCr -> RGB (TIFF 6.0 section 21: coefficients 529, reference black/white 532)
    double kr = 0.299, kg = 0.587, kb = 0.114;
    double ref[6] = {0, 255, 128, 255, 128, 255};
    if (photometric == 6) {
        if (const Tag* t = find(529); t && t->type == 5 && t->count >= 3) {
            auto rational = [&](std::size_t i) {
                const std::uint32_t num = f.u32(t->offset + i * 8), den = f.u32(t->offset + i * 8 + 4);
                return den ? static_cast<double>(num) / den : 0.0;
            };
            kr = rational(0);
            kg = rational(1);
            kb = rational(2);
        }
        if (const Tag* t = find(532); t && t->type == 5 && t->count >= 6)
            for (std::size_t i = 0; i < 6; ++i) {
                const std::uint32_t num = f.u32(t->offset + i * 8), den = f.u32(t->offset + i * 8 + 4);
                ref[i] = den ? static_cast<double>(num) / den : ref[i];
            }
        if (kg == 0.0)
            kg = 1.0 - kr - kb;
    }
    auto ycc = [&](double yv, double cb, double cr, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
        const double Y = (yv - ref[0]) * 255.0 / (ref[1] - ref[0] != 0 ? ref[1] - ref[0] : 255.0);
        const double Cb = (cb - ref[4]) * 127.0 / (ref[5] - ref[4] != 0 ? ref[5] - ref[4] : 127.0);
        const double Cr = (cr - ref[2]) * 127.0 / (ref[3] - ref[2] != 0 ? ref[3] - ref[2] : 127.0);
        const double R = Cr * (2 - 2 * kr) + Y, B = Cb * (2 - 2 * kb) + Y, G = (Y - kb * B - kr * R) / kg;
        r = static_cast<std::uint8_t>(std::clamp(std::lround(R), 0L, 255L));
        g = static_cast<std::uint8_t>(std::clamp(std::lround(G), 0L, 255L));
        b = static_cast<std::uint8_t>(std::clamp(std::lround(B), 0L, 255L));
    };
    if (spp < colorSamples)
        return fail("not enough samples per pixel");

    Image img(static_cast<int>(W), static_cast<int>(H));
    // more than 8 bits (16-bit or float gray/RGB): also as 16 bits
    const bool wantDeep = deep && (bps == 16 || floats) && (photometric <= 2) && !ycUnits;
    if (wantDeep)
        deep->resize(static_cast<int>(W), static_cast<int>(H));
    auto chan16 = [&](std::uint32_t s, std::uint32_t x, std::uint32_t y, bool color, bool invert = false) -> std::uint32_t {
        if (floats) {
            double v = fsample(s, x, y);
            v = std::isfinite(v) ? std::clamp(invert ? 1.0 - v : v, 0.0, 1.0) : 0.0;
            if (color && floatLinear)
                v = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
            return static_cast<std::uint32_t>(std::lround(v * 65535.0));
        }
        const std::uint32_t v = sample(s, x, y);
        return invert ? 65535u - v : v;
    };
    for (std::uint32_t y = 0; y < H; ++y) {
        std::uint8_t* dst = img.scanLine(static_cast<int>(y));
        if (wantDeep) {
            std::uint16_t* q = deep->row(static_cast<int>(y));
            for (std::uint32_t x = 0; x < W; ++x, q += 4) {
                const std::uint32_t a = hasAlpha ? chan16(colorSamples, x, y, false) : 65535u;
                std::uint32_t r, g, b;
                if (photometric == 2) {
                    r = chan16(0, x, y, true);
                    g = chan16(1, x, y, true);
                    b = chan16(2, x, y, true);
                } else {
                    r = g = b = chan16(0, x, y, true, photometric == 0);
                }
                if (!associated) {
                    r = (r * a + 32767u) / 65535u;
                    g = (g * a + 32767u) / 65535u;
                    b = (b * a + 32767u) / 65535u;
                }
                q[0] = static_cast<std::uint16_t>(std::min(b, a));
                q[1] = static_cast<std::uint16_t>(std::min(g, a));
                q[2] = static_cast<std::uint16_t>(std::min(r, a));
                q[3] = static_cast<std::uint16_t>(a);
            }
        }
        for (std::uint32_t x = 0; x < W; ++x, dst += 4) {
            std::uint8_t r = 0, g = 0, b = 0;
            const std::uint8_t a = hasAlpha && !ycUnits ? chan8(colorSamples, x, y, false) : 255;
            switch (photometric) {
            case 0: r = g = b = chan8(0, x, y, true, true); break;
            case 1: r = g = b = chan8(0, x, y, true); break;
            case 2:
                r = chan8(0, x, y, true);
                g = chan8(1, x, y, true);
                b = chan8(2, x, y, true);
                break;
            case 6:
                if (ycUnits) {
                    const std::size_t at = std::size_t{y} * W + x;
                    ycc(ycY[at], ycCb[at], ycCr[at], r, g, b);
                } else {
                    ycc(sample(0, x, y), sample(1, x, y), sample(2, x, y), r, g, b);
                }
                break;
            case 3: {
                const std::uint32_t i = sample(0, x, y), n = 1u << bps;
                r = static_cast<std::uint8_t>(colormap[i] >> 8);
                g = static_cast<std::uint8_t>(colormap[n + i] >> 8);
                b = static_cast<std::uint8_t>(colormap[2 * n + i] >> 8);
                break;
            }
            case 5: { // CMYK (ink amounts)
                const std::uint32_t k = 255u - chan8(3, x, y, false);
                r = div255((255u - chan8(0, x, y, false)) * k);
                g = div255((255u - chan8(1, x, y, false)) * k);
                b = div255((255u - chan8(2, x, y, false)) * k);
                break;
            }
            default: break;
            }
            if (associated) { // already premultiplied
                dst[0] = std::min(b, a);
                dst[1] = std::min(g, a);
                dst[2] = std::min(r, a);
                dst[3] = a;
            } else {
                storePremultiplied(dst, r, g, b, a);
            }
        }
    }
    return img;
}

int tiffPageCount(const std::uint8_t* data, std::size_t size) { return static_cast<int>(tiffPageIfds(data, size).size()); }

Image decodeTiff(const std::uint8_t* data, std::size_t size, std::string& error) { return decodeTiffPage(data, size, 0, error); }

Image decodeTiffPage(const std::uint8_t* data, std::size_t size, int page, std::string& error) { return decodeTiffPage(data, size, page, error, nullptr); }

// A page, with its ICC profile (tag 34675); the EXIF comes from the file's first directory.
Image decodeTiffPage(const std::uint8_t* data, std::size_t size, int page, std::string& error, DeepImage* deep) {
    const std::vector<std::size_t> pages = tiffPageIfds(data, size);
    if (pages.empty()) {
        error = isTiff(data, size) ? "tiff: no image directory" : "tiff: not a TIFF file";
        return {};
    }
    if (page < 0 || static_cast<std::size_t>(page) >= pages.size()) {
        error = "tiff: there is no page " + std::to_string(page + 1) + " (" + std::to_string(pages.size()) + " pages)";
        return {};
    }
    const std::size_t ifd = pages[static_cast<std::size_t>(page)];
    Image img = decodeTiffPixels(data, size, error, ifd, deep);
    if (img.isNull() && deep)
        *deep = DeepImage();
    if (img.isNull())
        return img;
    Ifd f{data[0] == 'I', data, size};
    const std::size_t count = f.u16(ifd);
    for (std::size_t i = 0; i < count && ifd + 2 + (i + 1) * 12 <= size; ++i) {
        const std::size_t e = ifd + 2 + i * 12;
        if (f.u16(e) != 34675)
            continue;
        const std::size_t n = f.u32(e + 4);
        const std::size_t at = n > 4 ? f.u32(e + 8) : e + 8;
        if (at <= size && n <= size - at)
            img.setIccProfile(std::vector<std::uint8_t>(data + at, data + at + n));
        break;
    }
    img.setExif(exifFromTiffFile(data, size));
    return img;
}

std::vector<std::uint8_t> encodeTiff(const Image& image, int compression, const std::vector<std::uint8_t>& icc,
                                     const std::vector<std::uint8_t>& exif) {
    const auto W = static_cast<std::uint32_t>(image.width());
    const auto H = static_cast<std::uint32_t>(image.height());
    const bool alpha = !isOpaque(image);
    const std::uint32_t spp = alpha ? 4 : 3;
    const std::size_t rowBytes = std::size_t{W} * spp;
    const std::uint32_t rowsPerStrip = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(65536 / std::max<std::size_t>(rowBytes, 1)));
    const std::uint32_t strips = (H + rowsPerStrip - 1) / rowsPerStrip;
    const bool predict = compression == kLzw || compression == kDeflate;

    std::vector<std::uint8_t> out = {'I', 'I', 42, 0, 0, 0, 0, 0}; // IFD offset patched later
    auto le16 = [&](std::vector<std::uint8_t>& v, std::uint32_t x) {
        v.push_back(static_cast<std::uint8_t>(x));
        v.push_back(static_cast<std::uint8_t>(x >> 8));
    };
    auto le32 = [&](std::vector<std::uint8_t>& v, std::uint32_t x) {
        le16(v, x & 0xFFFFu);
        le16(v, x >> 16);
    };

    std::vector<std::uint32_t> offsets, counts;
    std::vector<std::uint8_t> raw;
    for (std::uint32_t s = 0; s < strips; ++s) {
        raw.clear();
        const std::uint32_t y0 = s * rowsPerStrip, y1 = std::min(H, y0 + rowsPerStrip);
        for (std::uint32_t y = y0; y < y1; ++y) {
            const std::uint8_t* p = image.scanLine(static_cast<int>(y));
            const std::size_t start = raw.size();
            for (std::uint32_t x = 0; x < W; ++x, p += 4) {
                const std::uint8_t a = p[3];
                raw.push_back(alpha ? unpremultiply(p[2], a) : p[2]);
                raw.push_back(alpha ? unpremultiply(p[1], a) : p[1]);
                raw.push_back(alpha ? unpremultiply(p[0], a) : p[0]);
                if (alpha)
                    raw.push_back(a);
            }
            if (predict)
                for (std::size_t i = start + rowBytes; i-- > start + spp;)
                    raw[i] = static_cast<std::uint8_t>(raw[i] - raw[i - spp]);
        }
        std::vector<std::uint8_t> packed;
        switch (compression) {
        case kLzw: packed = tiffLzwEncode(raw.data(), raw.size()); break;
        case kDeflate: packed = zlibCompress(raw.data(), raw.size(), 6); break;
        case kPackBits: packed = packBitsEncode(raw.data(), raw.size()); break;
        default: packed = raw; break;
        }
        offsets.push_back(static_cast<std::uint32_t>(out.size()));
        counts.push_back(static_cast<std::uint32_t>(packed.size()));
        out.insert(out.end(), packed.begin(), packed.end());
        if (out.size() & 1)
            out.push_back(0); // word alignment
    }

    // out-of-line data: bits per sample, strip offsets/counts
    auto appendArray = [&](const std::vector<std::uint32_t>& v, bool shorts) {
        const auto at = static_cast<std::uint32_t>(out.size());
        for (std::uint32_t x : v)
            shorts ? le16(out, x) : le32(out, x);
        if (out.size() & 1)
            out.push_back(0);
        return at;
    };
    const std::vector<std::uint32_t> bpsValues(spp, 8);
    const std::uint32_t bpsAt = appendArray(bpsValues, true);
    const std::uint32_t offAt = strips > 1 ? appendArray(offsets, false) : offsets[0];
    const std::uint32_t cntAt = strips > 1 ? appendArray(counts, false) : counts[0];
    std::uint32_t iccAt = 0;
    if (!icc.empty()) {
        iccAt = static_cast<std::uint32_t>(out.size());
        out.insert(out.end(), icc.begin(), icc.end());
        if (out.size() & 1)
            out.push_back(0);
    }

    // EXIF: the sub-IFDs into the file, IFD0's metadata tags next to the image's
    ExifData meta;
    std::vector<TiffEntry> metaEntries;
    if (!exif.empty() && parseExif(exif.data(), exif.size(), meta))
        metaEntries = writeExifSubIfds(out, meta);
    struct Entry { std::uint16_t tag, type; std::uint32_t count, value; };
    std::vector<Entry> e = {
        {256, 4, 1, W}, {257, 4, 1, H}, {258, 3, spp, bpsAt}, {259, 3, 1, static_cast<std::uint32_t>(compression)},
        {262, 3, 1, 2}, {273, 4, strips, offAt}, {277, 3, 1, spp}, {278, 4, 1, rowsPerStrip}, {279, 4, strips, cntAt},
        {284, 3, 1, 1},
    };
    if (predict)
        e.push_back({317, 3, 1, 2});
    if (alpha)
        e.push_back({338, 3, 1, 2}); // unassociated alpha
    if (!icc.empty())
        e.push_back({34675, 7, static_cast<std::uint32_t>(icc.size()), iccAt}); // (UNDEFINED, always more than 4 bytes)
    for (const TiffEntry& m : metaEntries) {
        std::uint32_t value = 0;
        if (m.data.size() > 4) {
            if (out.size() & 1)
                out.push_back(0);
            value = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), m.data.begin(), m.data.end());
        } else {
            for (std::size_t k = 0; k < m.data.size(); ++k)
                value |= std::uint32_t{m.data[k]} << (8 * k);
        }
        e.push_back({m.tag, m.type, m.count, value});
    }
    if (out.size() & 1)
        out.push_back(0);
    std::sort(e.begin(), e.end(), [](const Entry& a, const Entry& b) { return a.tag < b.tag; });

    const auto ifdAt = static_cast<std::uint32_t>(out.size());
    out[4] = static_cast<std::uint8_t>(ifdAt);
    out[5] = static_cast<std::uint8_t>(ifdAt >> 8);
    out[6] = static_cast<std::uint8_t>(ifdAt >> 16);
    out[7] = static_cast<std::uint8_t>(ifdAt >> 24);
    le16(out, static_cast<std::uint32_t>(e.size()));
    for (const Entry& x : e) {
        le16(out, x.tag);
        le16(out, x.type);
        le32(out, x.count);
        if (x.type == 3 && x.count == 1 && x.value < 65536) { // inline SHORT: value in the first two bytes
            le16(out, x.value);
            le16(out, 0);
        } else {
            le32(out, x.value);
        }
    }
    le32(out, 0); // no next IFD
    return out;
}

} // namespace lmb::detail
