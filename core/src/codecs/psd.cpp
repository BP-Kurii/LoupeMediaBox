// Own PSD/PSB (Photoshop) decoder for the merged composite image: bitmap,
// gray, indexed, RGB, CMYK, multichannel, duotone and Lab; 1/8/16/32 bit;
// raw, RLE (PackBits), ZIP and ZIP with prediction.
//
// Transparency: when the layer count is negative, the first extra channel is
// the composite's alpha, and Photoshop (and GIMP) store the color channels
// matted against white. In premultiplied space that is undone with
// p = m + a - 255.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "codecs/inflate.h"
#include "codecs/packbits.h"
#include "deep_image.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

enum Mode { Bitmap = 0, Gray = 1, Indexed = 2, Rgb = 3, Cmyk = 4, Multichannel = 7, Duotone = 8, Lab = 9 };

std::uint64_t readBe64(const std::uint8_t* p) { return (std::uint64_t{readBe32(p)} << 32) | readBe32(p + 4); }

// CIE L*a*b* (D50, as Photoshop) -> sRGB (Bradford-adapted matrix, Lindbloom)
void labToRgb(double L, double a, double b, std::uint8_t& r, std::uint8_t& g, std::uint8_t& bl) {
    const double fy = (L + 16.0) / 116.0, fx = fy + a / 500.0, fz = fy - b / 200.0;
    auto f = [](double t) { return t > 6.0 / 29.0 ? t * t * t : 3.0 * (6.0 / 29.0) * (6.0 / 29.0) * (t - 4.0 / 29.0); };
    const double X = 0.96422 * f(fx), Y = f(fy), Z = 0.82521 * f(fz);
    r = linearToSrgb8(3.1338561 * X - 1.6168667 * Y - 0.4906146 * Z);
    g = linearToSrgb8(-0.9787684 * X + 1.9161415 * Y + 0.0334540 * Z);
    bl = linearToSrgb8(0.0719453 * X - 0.2289914 * Y + 1.4052427 * Z);
}

class Reader {
public:
    Reader(const std::uint8_t* d, std::size_t n) : d_(d), n_(n) {}
    bool skip(std::uint64_t k) {
        if (k > n_ - pos_)
            return false;
        pos_ += static_cast<std::size_t>(k);
        return true;
    }
    bool u16(std::uint32_t& v) { return take(2) && (v = readBe16(d_ + pos_ - 2), true); }
    bool u32(std::uint32_t& v) { return take(4) && (v = readBe32(d_ + pos_ - 4), true); }
    bool u64(std::uint64_t& v) { return take(8) && (v = readBe64(d_ + pos_ - 8), true); }
    const std::uint8_t* here() const { return d_ + pos_; }
    std::size_t left() const { return n_ - pos_; }

private:
    bool take(std::size_t k) {
        if (k > n_ - pos_)
            return false;
        pos_ += k;
        return true;
    }
    const std::uint8_t* d_;
    std::size_t n_;
    std::size_t pos_ = 0;
};

// Undoes ZIP prediction in place (rows of `w` samples of `depth` bits).
void unpredict(std::vector<std::uint8_t>& plane, std::size_t w, std::size_t rows, int depth) {
    if (depth == 8) {
        for (std::size_t y = 0; y < rows; ++y) {
            std::uint8_t* r = plane.data() + y * w;
            for (std::size_t x = 1; x < w; ++x)
                r[x] = static_cast<std::uint8_t>(r[x] + r[x - 1]);
        }
    } else if (depth == 16) {
        for (std::size_t y = 0; y < rows; ++y) {
            std::uint8_t* r = plane.data() + y * w * 2;
            for (std::size_t x = 1; x < w; ++x) {
                const auto v = static_cast<std::uint16_t>(readBe16(r + 2 * x) + readBe16(r + 2 * x - 2));
                r[2 * x] = static_cast<std::uint8_t>(v >> 8);
                r[2 * x + 1] = static_cast<std::uint8_t>(v);
            }
        }
    } else if (depth == 32) { // byte deltas over the row, whose bytes are split into 4 planes
        std::vector<std::uint8_t> tmp(w * 4);
        for (std::size_t y = 0; y < rows; ++y) {
            std::uint8_t* r = plane.data() + y * w * 4;
            for (std::size_t i = 1; i < w * 4; ++i)
                r[i] = static_cast<std::uint8_t>(r[i] + r[i - 1]);
            for (std::size_t x = 0; x < w; ++x)
                for (std::size_t k = 0; k < 4; ++k)
                    tmp[x * 4 + k] = r[k * w + x];
            std::memcpy(r, tmp.data(), tmp.size());
        }
    }
}

// The planes (one per channel, rows of `rowBytes`) as an image. `alphaPlane` (-1: none):
// the plane with alpha; `matted`: the colors are matted against white (the composite).
Image planesToImage(const std::vector<std::vector<std::uint8_t>>& planes, std::uint32_t width, std::uint32_t height, std::size_t rowBytes,
                    int depth, int mode, std::uint32_t base, const std::uint8_t* palette, int transparentIndex, int alphaPlane, bool matted) {
    (void)base;
    for (const auto& plane : planes) // a missing or short channel (damaged file): no picture
        if (plane.size() < rowBytes * height)
            return {};
    // sample (0..1 as double for 16/32 bit) -> 8 bit
    auto sample8 = [&](std::uint32_t c, std::size_t x, std::size_t y, bool colorChannel) -> std::uint8_t {
        const std::uint8_t* row = planes[c].data() + y * rowBytes;
        switch (depth) {
        case 1: return (row[x >> 3] & (0x80 >> (x & 7))) ? 0 : 255; // 1 = black
        case 8: return row[x];
        case 16: return static_cast<std::uint8_t>((readBe16(row + 2 * x) + 128u) / 257u);
        default: {
            const float f = std::bit_cast<float>(readBe32(row + 4 * x));
            const double v = std::isfinite(f) ? static_cast<double>(f) : 0.0;
            // 32-bit documents are linear; alpha stays linear
            return colorChannel ? linearToSrgb8(v) : static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
        }
        }
    };
    auto sampleLab = [&](std::uint32_t c, std::size_t x, std::size_t y) -> double { // 0..1
        const std::uint8_t* row = planes[c].data() + y * rowBytes;
        return depth == 8 ? row[x] / 255.0 : readBe16(row + 2 * x) / 65535.0;
    };

    Image img(static_cast<int>(width), static_cast<int>(height));
    if (img.isNull())
        return img;
    for (std::size_t y = 0; y < height; ++y) {
        std::uint8_t* out = img.scanLine(static_cast<int>(y));
        for (std::size_t x = 0; x < width; ++x, out += 4) {
            std::uint8_t cr = 0, cg = 0, cb = 0, a = 255;
            switch (mode) {
            case Indexed: {
                const std::uint8_t i = planes[0][y * rowBytes + x];
                cr = palette[i];
                cg = palette[256 + i];
                cb = palette[512 + i];
                if (i == transparentIndex)
                    a = 0;
                break;
            }
            case Rgb:
                cr = sample8(0, x, y, true);
                cg = sample8(1, x, y, true);
                cb = sample8(2, x, y, true);
                break;
            case Cmyk: { // stored inverted: 255 = no ink
                const std::uint32_t k = sample8(3, x, y, true);
                cr = div255(sample8(0, x, y, true) * k);
                cg = div255(sample8(1, x, y, true) * k);
                cb = div255(sample8(2, x, y, true) * k);
                break;
            }
            case Lab: // L 0..100, a/b -128..127 (scaled the same way at 16 bit)
                labToRgb(sampleLab(0, x, y) * 100.0, sampleLab(1, x, y) * 255.0 - 128.0, sampleLab(2, x, y) * 255.0 - 128.0, cr, cg,
                         cb);
                break;
            default: // bitmap, gray, duotone (gray preview), multichannel (first channel)
                cr = cg = cb = sample8(0, x, y, true);
                break;
            }
            if (alphaPlane >= 0 && matted) { // un-matte from white, in premultiplied space
                a = sample8(static_cast<std::uint32_t>(alphaPlane), x, y, false);
                auto unmatte = [a](std::uint8_t m) { return static_cast<std::uint8_t>(std::clamp(int{m} + a - 255, 0, int{a})); };
                out[0] = unmatte(cb);
                out[1] = unmatte(cg);
                out[2] = unmatte(cr);
                out[3] = a;
            } else {
                if (alphaPlane >= 0)
                    a = sample8(static_cast<std::uint32_t>(alphaPlane), x, y, false);
                storePremultiplied(out, cr, cg, cb, a);
            }
        }
    }
    return img;
}

} // namespace

bool isPsd(const std::uint8_t* data, std::size_t size) {
    return size >= 26 && std::memcmp(data, "8BPS", 4) == 0 && (readBe16(data + 4) == 1 || readBe16(data + 4) == 2);
}

namespace {

// The file's header and where its sections are.
struct Header {
    bool psb = false;
    std::uint32_t channels = 0, width = 0, height = 0, base = 0;
    int depth = 0, mode = 0;
    const std::uint8_t* palette = nullptr; // indexed: 768 bytes
    int transparentIndex = -1;             // resource 1047
    std::vector<std::uint8_t> icc;         // resource 1039
    PsdLight light;                        // resources 1037 / 1049
    const std::uint8_t* layers = nullptr;  // the layer and mask information section
    std::uint64_t layersLen = 0;
    const std::uint8_t* image = nullptr;   // the composite's image data
    std::size_t imageLen = 0;
};

const char* readHeader(const std::uint8_t* data, std::size_t size, Header& h) {
    if (!isPsd(data, size))
        return "not a PSD file";
    h.psb = readBe16(data + 4) == 2;
    h.channels = readBe16(data + 12);
    h.height = readBe32(data + 14);
    h.width = readBe32(data + 18);
    h.depth = readBe16(data + 22);
    h.mode = readBe16(data + 24);
    const std::uint32_t maxSide = h.psb ? 300000u : 30000u;
    if (h.channels < 1 || h.channels > 56 || h.width == 0 || h.height == 0 || h.width > maxSide || h.height > maxSide ||
        std::uint64_t{h.width} * h.height > static_cast<std::uint64_t>(decodeLimits().maxPixels))
        return "invalid header";
    if (h.depth != 1 && h.depth != 8 && h.depth != 16 && h.depth != 32)
        return "unsupported bit depth";
    // bitmap is 1 bit only, indexed 8 bit only; Photoshop has no 32-bit Lab/CMYK/indexed
    if ((h.mode == Bitmap) != (h.depth == 1) || (h.mode == Indexed && h.depth != 8) || ((h.mode == Lab || h.mode == Cmyk) && h.depth == 32))
        return "unsupported mode / depth combination";
    switch (h.mode) {
    case Bitmap: case Gray: case Indexed: case Duotone: case Multichannel: h.base = 1; break;
    case Rgb: case Lab: h.base = 3; break;
    case Cmyk: h.base = 4; break;
    default: return "unsupported color mode";
    }
    if (h.channels < h.base)
        return "too few channels";
    Reader r(data + 26, size - 26);
    // color mode data (the palette of indexed images)
    std::uint32_t len = 0;
    if (!r.u32(len) || len > r.left())
        return "truncated color mode data";
    h.palette = len >= 768 ? r.here() : nullptr;
    if (h.mode == Indexed && !h.palette)
        return "indexed image without palette";
    r.skip(len);
    // image resources: 1047 = transparency index of indexed images, 1039 = ICC profile
    if (!r.u32(len) || len > r.left())
        return "truncated image resources";
    {
        Reader res(r.here(), len);
        std::uint32_t sig = 0, id = 0, sz = 0;
        while (res.u32(sig) && res.u16(id) && res.left() > 0) {
            const std::uint32_t nameLen = *res.here();
            if (!res.skip((nameLen + 2) & ~1u) || !res.u32(sz) || sz > res.left())
                break;
            if (id == 1047 && sz >= 2)
                h.transparentIndex = static_cast<int>(readBe16(res.here()));
            if (id == 1039 && sz >= 128)
                h.icc.assign(res.here(), res.here() + sz);
            if (id == 1037 && sz >= 4)
                h.light.angle = static_cast<double>(static_cast<std::int32_t>(readBe32(res.here())));
            if (id == 1049 && sz >= 4)
                h.light.altitude = static_cast<double>(static_cast<std::int32_t>(readBe32(res.here())));
            res.skip((sz + 1) & ~1u);
        }
    }
    r.skip(len);
    std::uint64_t lm = 0;
    if (h.psb ? !r.u64(lm) : !r.u32(len))
        return "truncated layer section";
    if (!h.psb)
        lm = len;
    if (lm > r.left())
        return "truncated layer section";
    h.layers = r.here();
    h.layersLen = lm;
    r.skip(lm);
    h.image = r.here();
    h.imageLen = r.left();
    return nullptr;
}

} // namespace

Image decodePsd(const std::uint8_t* data, std::size_t size, std::string& error, DeepImage* deep) {
    auto fail = [&](const char* msg) {
        error = std::string("psd: ") + msg;
        return Image();
    };
    Header h;
    if (const char* bad = readHeader(data, size, h))
        return fail(bad);
    const bool psb = h.psb;
    const std::uint32_t channels = h.channels, width = h.width, height = h.height, base = h.base;
    const int depth = h.depth, mode = h.mode;
    const std::uint8_t* palette = h.palette;
    const int transparentIndex = h.transparentIndex;
    // only the layer count's sign matters for the composite
    int layerCount = 0;
    if (h.layersLen >= (psb ? 10u : 6u)) {
        const std::uint8_t* p = h.layers + (psb ? 8 : 4);
        const std::uint64_t infoLen = psb ? readBe64(h.layers) : readBe32(h.layers);
        if (infoLen >= 2)
            layerCount = static_cast<std::int16_t>(readBe16(p));
    }
    Reader r(h.image, h.imageLen);

    const bool alpha = layerCount < 0 && channels > base;
    const std::uint32_t used = base + (alpha ? 1u : 0u);
    std::uint32_t compression = 0;
    if (!r.u16(compression))
        return fail("missing image data");
    const std::size_t rowBytes = (static_cast<std::size_t>(width) * static_cast<std::size_t>(depth) + 7) / 8;
    const std::size_t planeBytes = rowBytes * height;
    std::vector<std::vector<std::uint8_t>> planes(used);

    if (compression == 0) {
        if (r.left() / planeBytes < used)
            return fail("truncated image data");
        for (std::uint32_t c = 0; c < used; ++c) {
            planes[c].assign(r.here(), r.here() + planeBytes);
            r.skip(planeBytes);
        }
    } else if (compression == 1) {
        const std::size_t countBytes = psb ? 4 : 2;
        const std::size_t rows = static_cast<std::size_t>(channels) * height;
        if (r.left() / countBytes < rows)
            return fail("truncated RLE counts");
        const std::uint8_t* counts = r.here();
        r.skip(rows * countBytes);
        std::vector<std::uint8_t> row;
        for (std::uint32_t c = 0; c < channels; ++c)
            for (std::uint32_t y = 0; y < height; ++y) {
                const std::size_t i = static_cast<std::size_t>(c) * height + y;
                const std::size_t n = countBytes == 4 ? readBe32(counts + i * 4) : readBe16(counts + i * 2);
                if (n > r.left())
                    return fail("truncated RLE data");
                if (c < used) {
                    if (!packBitsDecode(r.here(), n, row, rowBytes))
                        return fail("invalid RLE data");
                    row.resize(rowBytes, 0);
                    planes[c].insert(planes[c].end(), row.begin(), row.end());
                }
                r.skip(n);
            }
    } else if (compression == 2 || compression == 3) {
        // one zlib stream for all channels
        std::vector<std::uint8_t> all;
        if (!zlibDecompress(r.here(), r.left(), all, planeBytes * used, error))
            return fail("invalid ZIP data");
        if (all.size() < planeBytes * used)
            return fail("truncated ZIP data");
        for (std::uint32_t c = 0; c < used; ++c) {
            planes[c].assign(all.begin() + static_cast<std::ptrdiff_t>(planeBytes * c),
                             all.begin() + static_cast<std::ptrdiff_t>(planeBytes * (c + 1)));
            if (compression == 3)
                unpredict(planes[c], width, height, depth);
        }
    } else {
        return fail("unsupported compression");
    }

    Image img = planesToImage(planes, width, height, rowBytes, depth, mode, base, palette, transparentIndex, alpha ? static_cast<int>(base) : -1, true);
    if (img.isNull())
        return fail("out of memory");
    img.setIccProfile(h.icc);
    // 16/32-bit gray and RGB: also as 16 bits; the composite's colors are matted against white
    if (deep && (depth == 16 || depth == 32) && (mode == Rgb || mode == Gray)) {
        deep->resize(static_cast<int>(width), static_cast<int>(height));
        auto v16 = [&](std::uint32_t c, std::size_t x, std::size_t y, bool color) -> std::uint32_t {
            const std::uint8_t* row = planes[c].data() + y * rowBytes;
            if (depth == 16)
                return readBe16(row + 2 * x);
            const float fv = std::bit_cast<float>(readBe32(row + 4 * x));
            double v = std::isfinite(fv) ? std::clamp(static_cast<double>(fv), 0.0, 1.0) : 0.0;
            if (color) // (32-bit documents are linear)
                v = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
            return static_cast<std::uint32_t>(std::lround(v * 65535.0));
        };
        for (std::size_t y = 0; y < height; ++y) {
            std::uint16_t* q = deep->row(static_cast<int>(y));
            for (std::size_t x = 0; x < width; ++x, q += 4) {
                const std::uint32_t cr = v16(0, x, y, true), cg = mode == Rgb ? v16(1, x, y, true) : cr, cb = mode == Rgb ? v16(2, x, y, true) : cr;
                const std::uint32_t a = alpha ? v16(base, x, y, false) : 65535u;
                auto unmatte = [a](std::uint32_t m) {
                    return static_cast<std::uint16_t>(std::clamp<std::int64_t>(std::int64_t{m} + a - 65535, 0, a));
                };
                q[0] = alpha ? unmatte(cb) : static_cast<std::uint16_t>(cb);
                q[1] = alpha ? unmatte(cg) : static_cast<std::uint16_t>(cg);
                q[2] = alpha ? unmatte(cr) : static_cast<std::uint16_t>(cr);
                q[3] = static_cast<std::uint16_t>(a);
            }
        }
    }
    return img;
}

// ---- layers ----

namespace {

// keys whose additional-info length is 8 bytes in PSB files
bool longKey(const std::uint8_t* k) {
    static const char* const keys[] = {"LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD"};
    for (const char* x : keys)
        if (std::memcmp(k, x, 4) == 0)
            return true;
    return false;
}

std::string utf16beToUtf8(const std::uint8_t* p, std::size_t units) {
    std::string out;
    for (std::size_t i = 0; i < units; ++i) {
        std::uint32_t c = readBe16(p + 2 * i);
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < units) {
            const std::uint32_t lo = readBe16(p + 2 * i + 2);
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            }
        }
        if (c == 0)
            continue;
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

std::string latin1ToUtf8(const std::uint8_t* p, std::size_t n) {
    std::string out;
    for (std::size_t i = 0; i < n; ++i) {
        if (p[i] < 0x80) {
            out += static_cast<char>(p[i]);
        } else {
            out += static_cast<char>(0xC0 | (p[i] >> 6));
            out += static_cast<char>(0x80 | (p[i] & 0x3F));
        }
    }
    return out;
}

// One channel's pixels (w x h samples of `depth` bits) from its compressed data.
bool decodeChannel(const std::uint8_t* p, std::size_t n, std::uint32_t w, std::uint32_t h, int depth, bool psb, std::vector<std::uint8_t>& plane,
                   std::string& error) {
    const std::size_t rowBytes = (static_cast<std::size_t>(w) * static_cast<std::size_t>(depth) + 7) / 8;
    const std::size_t planeBytes = rowBytes * h;
    plane.clear();
    if (n < 2)
        return false;
    const std::uint32_t compression = readBe16(p);
    p += 2;
    n -= 2;
    if (compression == 0) {
        if (n < planeBytes)
            return false;
        plane.assign(p, p + planeBytes);
        return true;
    }
    if (compression == 1) {
        const std::size_t cb = psb ? 4 : 2;
        if (n / cb < h)
            return false;
        std::size_t at = cb * h;
        std::vector<std::uint8_t> row;
        plane.reserve(planeBytes);
        for (std::uint32_t y = 0; y < h; ++y) {
            const std::size_t len = cb == 4 ? readBe32(p + y * 4) : readBe16(p + y * 2);
            if (len > n - at || !packBitsDecode(p + at, len, row, rowBytes))
                return false;
            row.resize(rowBytes, 0);
            plane.insert(plane.end(), row.begin(), row.end());
            at += len;
        }
        return true;
    }
    if (compression == 2 || compression == 3) {
        if (!zlibDecompress(p, n, plane, planeBytes, error) || plane.size() < planeBytes)
            return false;
        plane.resize(planeBytes);
        if (compression == 3)
            unpredict(plane, w, h, depth);
        return true;
    }
    return false;
}

// The records and channel data of a layer info block (count + records + data).
bool readLayerInfo(const std::uint8_t* d, std::size_t n, const Header& h, int depth, std::vector<PsdLayer>& out,
                   std::vector<std::string>& warnings) {
    Reader r(d, n);
    std::uint32_t c = 0;
    if (!r.u16(c))
        return false;
    const int count = std::abs(static_cast<std::int16_t>(c));
    struct Channel {
        int id;
        std::uint64_t length;
    };
    struct Record {
        PsdLayer layer;
        int top, left, bottom, right;
        int mTop = 0, mLeft = 0, mBottom = 0, mRight = 0;
        std::vector<Channel> channels;
    };
    std::vector<Record> recs;
    for (int i = 0; i < count; ++i) {
        Record rec;
        std::uint32_t v[4], nc = 0;
        for (std::uint32_t& x : v)
            if (!r.u32(x))
                return false;
        rec.top = static_cast<std::int32_t>(v[0]);
        rec.left = static_cast<std::int32_t>(v[1]);
        rec.bottom = static_cast<std::int32_t>(v[2]);
        rec.right = static_cast<std::int32_t>(v[3]);
        if (!r.u16(nc) || nc > 56)
            return false;
        for (std::uint32_t k = 0; k < nc; ++k) {
            std::uint32_t id = 0, l32 = 0;
            std::uint64_t l64 = 0;
            if (!r.u16(id) || (h.psb ? !r.u64(l64) : !r.u32(l32)))
                return false;
            rec.channels.push_back({static_cast<std::int16_t>(id), h.psb ? l64 : l32});
        }
        if (r.left() < 12 || std::memcmp(r.here(), "8BIM", 4) != 0)
            return false;
        PsdLayer& L = rec.layer;
        L.blendKey.assign(reinterpret_cast<const char*>(r.here() + 4), 4);
        L.opacity = r.here()[8] / 255.0;
        L.clipping = r.here()[9] != 0;
        L.visible = (r.here()[10] & 0x02) == 0;
        r.skip(12);
        std::uint32_t extra = 0;
        if (!r.u32(extra) || extra > r.left())
            return false;
        Reader e(r.here(), extra);
        r.skip(extra);
        // layer mask data
        std::uint32_t ml = 0;
        if (!e.u32(ml) || ml > e.left())
            return false;
        if (ml >= 18) {
            const std::uint8_t* m = e.here();
            rec.mTop = static_cast<std::int32_t>(readBe32(m));
            rec.mLeft = static_cast<std::int32_t>(readBe32(m + 4));
            rec.mBottom = static_cast<std::int32_t>(readBe32(m + 8));
            rec.mRight = static_cast<std::int32_t>(readBe32(m + 12));
            L.maskDefault = m[16];
            L.maskDisabled = (m[17] & 0x02) != 0;
        }
        e.skip(ml);
        // blending ranges
        std::uint32_t bl = 0;
        if (!e.u32(bl) || bl > e.left())
            return false;
        e.skip(bl);
        // the name: a Pascal string padded to 4 bytes
        if (e.left() < 1)
            return false;
        const std::size_t nameLen = *e.here();
        if (nameLen + 1 > e.left())
            return false;
        L.name = latin1ToUtf8(e.here() + 1, nameLen);
        e.skip((nameLen + 4) & ~std::size_t{3});
        // additional layer information
        while (e.left() >= 12) {
            const std::uint8_t* b = e.here();
            if (std::memcmp(b, "8BIM", 4) != 0 && std::memcmp(b, "8B64", 4) != 0)
                break;
            const bool wide = h.psb && longKey(b + 4);
            if (e.left() < (wide ? 16u : 12u))
                break;
            const std::uint64_t len = wide ? readBe64(b + 8) : readBe32(b + 8);
            const std::uint8_t* body = b + (wide ? 16 : 12);
            e.skip(wide ? 16 : 12);
            if (len > e.left())
                break;
            if (std::memcmp(b + 4, "luni", 4) == 0 && len >= 4) {
                const std::size_t units = std::min<std::size_t>(readBe32(body), (len - 4) / 2);
                L.name = utf16beToUtf8(body + 4, units);
            } else if ((std::memcmp(b + 4, "lsct", 4) == 0 || std::memcmp(b + 4, "lsdk", 4) == 0) && len >= 4) {
                const std::uint32_t type = readBe32(body);
                if (type == 1 || type == 2)
                    L.kind = PsdLayer::Kind::GroupEnd;
                else if (type == 3)
                    L.kind = PsdLayer::Kind::GroupStart;
                if (len >= 12 && std::memcmp(body + 4, "8BIM", 4) == 0)
                    L.blendKey.assign(reinterpret_cast<const char*>(body + 8), 4);
            } else {
                static const char* const special[] = {"levl", "curv", "brit", "blnc", "hue ", "hue2", "selc", "mixr", "grdm", "thrs",
                                                       "post", "nvrt", "vibA", "phfl", "clrL", "expA", "SoCo", "GdFl", "PtFl", "blwh"};
                for (const char* k : special)
                    if (std::memcmp(b + 4, k, 4) == 0)
                        L.special = std::string(k, 4);
                if (std::memcmp(b + 4, "lrFX", 4) == 0) {
                    L.effects = true;
                    L.legacyEffects.assign(body, body + len);
                }
                // the object-based effects (lmfx, the CC form with several of a kind, wins)
                if ((std::memcmp(b + 4, "lfx2", 4) == 0 && L.effectsData.empty()) || std::memcmp(b + 4, "lmfx", 4) == 0)
                    L.effectsData.assign(body, body + len);
                if (std::memcmp(b + 4, "iOpa", 4) == 0 && len >= 1) {
                    L.hasStyle = true;
                    L.style.fillOpacity = body[0] / 255.0;
                }
                if (std::memcmp(b + 4, "lmgm", 4) == 0 && len >= 1)
                    L.style.layerMaskHidesEffects = body[0] != 0;
            }
            e.skip(len); // (the length includes the padding)
        }
        recs.push_back(std::move(rec));
    }
    // the layers together stay within decodeLimits().maxTotalPixels (pictures and masks)
    std::uint64_t total = 0;
    for (const Record& rec : recs) {
        const auto side = [](std::int32_t from, std::int32_t to) {
            return to > from ? std::min<std::uint64_t>(static_cast<std::uint64_t>(std::int64_t{to} - from), std::uint64_t{1} << 31) : 0;
        };
        total += side(rec.left, rec.right) * side(rec.top, rec.bottom) + side(rec.mLeft, rec.mRight) * side(rec.mTop, rec.mBottom);
    }
    if (total > static_cast<std::uint64_t>(decodeLimits().maxTotalPixels)) {
        warnings.push_back("psd: the layers are larger than the decode limit");
        return false;
    }
    // channel image data, layer after layer
    for (Record& rec : recs) {
        PsdLayer& L = rec.layer;
        // extents in 64 bits: the edges are any 32-bit values in a damaged file
        const auto extent = [](std::int32_t from, std::int32_t to) {
            return to > from ? static_cast<std::uint64_t>(std::int64_t{to} - from) : std::uint64_t{0};
        };
        const std::uint64_t w64 = extent(rec.left, rec.right), h64 = extent(rec.top, rec.bottom);
        const std::uint64_t mw64 = extent(rec.mLeft, rec.mRight), mh64 = extent(rec.mTop, rec.mBottom);
        constexpr std::uint64_t kMaxSide = std::uint64_t{1} << 30; // (Image sizes are int)
        if (w64 > kMaxSide || h64 > kMaxSide || mw64 > kMaxSide || mh64 > kMaxSide ||
            w64 * h64 > static_cast<std::uint64_t>(decodeLimits().maxPixels) || mw64 * mh64 > static_cast<std::uint64_t>(decodeLimits().maxPixels))
            return false;
        const auto w = static_cast<std::uint32_t>(w64), ht = static_cast<std::uint32_t>(h64);
        const auto mw = static_cast<std::uint32_t>(mw64), mh = static_cast<std::uint32_t>(mh64);
        std::vector<std::vector<std::uint8_t>> planes(h.base);
        std::vector<std::uint8_t> alpha, mask, plane;
        bool haveAlpha = false;
        std::uint32_t haveColors = 0;
        for (const Channel& ch : rec.channels) {
            if (ch.length > r.left())
                return false;
            const bool isMask = ch.id == -2;
            const std::uint32_t cw = isMask ? mw : w, chh = isMask ? mh : ht;
            const bool wanted = (ch.id >= 0 && static_cast<std::uint32_t>(ch.id) < h.base) || ch.id == -1 || isMask;
            if (wanted && cw > 0 && chh > 0) {
                std::string err;
                if (!decodeChannel(r.here(), static_cast<std::size_t>(ch.length), cw, chh, depth, h.psb, plane, err)) {
                    warnings.push_back("psd: layer \"" + L.name + "\": a channel could not be read");
                } else if (ch.id >= 0) {
                    planes[static_cast<std::size_t>(ch.id)] = std::move(plane);
                    ++haveColors;
                } else if (ch.id == -1) {
                    alpha = std::move(plane);
                    haveAlpha = true;
                } else {
                    mask = std::move(plane);
                }
            }
            r.skip(ch.length);
        }
        L.left = rec.left;
        L.top = rec.top;
        if (w > 0 && ht > 0 && haveColors == h.base) {
            const std::size_t rowBytes = (static_cast<std::size_t>(w) * static_cast<std::size_t>(depth) + 7) / 8;
            int alphaPlane = -1;
            if (haveAlpha) {
                planes.push_back(std::move(alpha));
                alphaPlane = static_cast<int>(planes.size()) - 1;
            }
            L.image = planesToImage(planes, w, ht, rowBytes, depth, h.mode, h.base, h.palette, -1, alphaPlane, false);
        }
        if (!mask.empty()) { // the mask as gray, 8 bit
            L.mask = Image(static_cast<int>(mw), static_cast<int>(mh));
            const std::size_t rowBytes = (static_cast<std::size_t>(mw) * static_cast<std::size_t>(depth) + 7) / 8;
            for (std::uint32_t y = 0; y < mh; ++y)
                for (std::uint32_t x = 0; x < mw; ++x) {
                    const std::uint8_t* row = mask.data() + y * rowBytes;
                    std::uint8_t v = 0;
                    if (depth == 8)
                        v = row[x];
                    else if (depth == 16)
                        v = static_cast<std::uint8_t>((readBe16(row + 2 * x) + 128u) / 257u);
                    else if (depth == 32)
                        v = static_cast<std::uint8_t>(std::lround(std::clamp(static_cast<double>(std::bit_cast<float>(readBe32(row + 4 * x))), 0.0, 1.0) * 255.0));
                    L.mask.setPixelColor(static_cast<int>(x), static_cast<int>(y), Color::fromRgb(v, v, v));
                }
            L.maskLeft = rec.mLeft;
            L.maskTop = rec.mTop;
            L.hasMask = true;
        }
        out.push_back(std::move(L));
    }
    return true;
}

} // namespace

std::vector<PsdLayer> decodePsdLayers(const std::uint8_t* data, std::size_t size, std::string& error, std::vector<std::string>* warnings,
                                      Size* canvas, PsdLight* light) {
    std::vector<PsdLayer> out;
    std::vector<std::string> notes;
    Header h;
    if (const char* bad = readHeader(data, size, h)) {
        error = std::string("psd: ") + bad;
        return out;
    }
    if (canvas)
        *canvas = {static_cast<int>(h.width), static_cast<int>(h.height)};
    if (light)
        *light = h.light;
    if (h.mode == Bitmap || h.mode == Indexed) // (Photoshop has no layers there)
        return out;
    Reader r(h.layers, static_cast<std::size_t>(h.layersLen));
    std::uint64_t infoLen = 0;
    std::uint32_t l32 = 0;
    if (h.psb ? !r.u64(infoLen) : !r.u32(l32))
        return out;
    if (!h.psb)
        infoLen = l32;
    if (infoLen > r.left()) {
        error = "psd: truncated layer info";
        return out;
    }
    bool ok = true;
    if (infoLen >= 2)
        ok = readLayerInfo(r.here(), static_cast<std::size_t>(infoLen), h, h.depth, out, notes);
    r.skip(infoLen);
    // global layer mask info, then additional blocks: 16/32-bit files keep their layers in Lr16/Lr32;
    // the patterns of pattern fills
    PsdPatterns patterns;
    std::uint32_t gl = 0;
    if (ok && r.u32(gl) && gl <= r.left()) {
        r.skip(gl);
        while (r.left() >= 12) {
            const std::uint8_t* b = r.here();
            if (std::memcmp(b, "8BIM", 4) != 0 && std::memcmp(b, "8B64", 4) != 0)
                break;
            const bool wide = h.psb && longKey(b + 4);
            if (r.left() < (wide ? 16u : 12u))
                break;
            const std::uint64_t len = wide ? readBe64(b + 8) : readBe32(b + 8);
            r.skip(wide ? 16 : 12);
            if (len > r.left())
                break;
            if (out.empty() && (std::memcmp(b + 4, "Lr16", 4) == 0 || std::memcmp(b + 4, "Lr32", 4) == 0 || std::memcmp(b + 4, "Layr", 4) == 0))
                ok = readLayerInfo(r.here(), static_cast<std::size_t>(len), h, h.depth, out, notes);
            if (std::memcmp(b + 4, "Patt", 4) == 0 || std::memcmp(b + 4, "Pat2", 4) == 0 || std::memcmp(b + 4, "Pat3", 4) == 0)
                readPsdPatterns(r.here(), static_cast<std::size_t>(len), patterns);
            const std::uint64_t padded = (len + 3) & ~std::uint64_t{3}; // (blocks here are padded to 4)
            r.skip(padded <= r.left() ? padded : len);
        }
    }
    if (!ok) {
        if (error.empty())
            error = "psd: damaged layer data";
        out.clear();
    }
    for (PsdLayer& l : out) {
        if (!l.image.isNull())
            l.image.setIccProfile(h.icc);
        if (!l.effectsData.empty()) {
            if (readPsdEffects(l.effectsData.data(), l.effectsData.size(), patterns, l.style, notes, l.name))
                l.hasStyle = true;
            else
                notes.push_back("psd: layer \"" + l.name + "\": its layer effects could not be read");
            l.effectsData = {};
        } else if (!l.legacyEffects.empty() && readPsdLegacyEffects(l.legacyEffects.data(), l.legacyEffects.size(), l.style)) {
            l.hasStyle = true; // (else layer.cpp notes the effects as not shown)
        } else if (l.style.layerMaskHidesEffects) {
            l.hasStyle = true;
        }
        l.legacyEffects = {};
    }
    if (warnings)
        warnings->insert(warnings->end(), notes.begin(), notes.end());
    return out;
}

} // namespace lmb::detail
