// Own PNG decoder: all color types and bit depths, tRNS, Adam7 interlacing,
// CRC checks. 16-bit samples are reduced to 8 bit (rounded). Gamma, ICC
// profiles and APNG animation are ignored for now.

#include <array>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/checksum.h"
#include "codecs/codecs.h"
#include "color/icc.h"
#include "codecs/inflate.h"
#include "deep_image.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

constexpr std::array<std::uint8_t, 8> kSignature = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

struct Pass {
    int xStart, yStart, xStep, yStep;
};
constexpr std::array<Pass, 7> kAdam7 = {{{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                         {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}}};

int channelsOf(int colorType) {
    switch (colorType) {
    case 0: return 1;
    case 2: return 3;
    case 3: return 1;
    case 4: return 2;
    case 6: return 4;
    default: return 0;
    }
}

bool validDepth(int colorType, int depth) {
    switch (colorType) {
    case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
    case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
    case 2:
    case 4:
    case 6: return depth == 8 || depth == 16;
    default: return false;
    }
}

std::uint8_t paeth(std::uint8_t a, std::uint8_t b, std::uint8_t c) {
    const int p = int{a} + int{b} - int{c};
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc)
        return a;
    return pb <= pc ? b : c;
}

bool unfilterRow(std::uint8_t* cur, const std::uint8_t* prev, std::size_t len, std::size_t bpp, std::uint8_t type) {
    switch (type) {
    case 0: return true;
    case 1:
        for (std::size_t i = bpp; i < len; ++i)
            cur[i] = static_cast<std::uint8_t>(cur[i] + cur[i - bpp]);
        return true;
    case 2:
        for (std::size_t i = 0; i < len; ++i)
            cur[i] = static_cast<std::uint8_t>(cur[i] + prev[i]);
        return true;
    case 3:
        for (std::size_t i = 0; i < len; ++i) {
            const unsigned left = i >= bpp ? cur[i - bpp] : 0u;
            cur[i] = static_cast<std::uint8_t>(cur[i] + ((left + prev[i]) >> 1));
        }
        return true;
    case 4:
        for (std::size_t i = 0; i < len; ++i) {
            const std::uint8_t left = i >= bpp ? cur[i - bpp] : 0;
            const std::uint8_t upLeft = i >= bpp ? prev[i - bpp] : 0;
            cur[i] = static_cast<std::uint8_t>(cur[i] + paeth(left, prev[i], upLeft));
        }
        return true;
    default: return false;
    }
}

struct PngInfo {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    int depth = 0;
    int colorType = 0;
    bool interlaced = false;
    std::vector<Color> palette;
    std::vector<std::uint8_t> paletteAlpha;
    bool hasKey = false;
    std::array<std::uint16_t, 3> key{};  // gray in key[0], or RGB
};

class SampleReader {
public:
    SampleReader(const std::uint8_t* row, int depth) : row_(row), depth_(depth) {}
    std::uint32_t operator()(std::size_t index) const {
        switch (depth_) {
        case 8: return row_[index];
        case 16: return (std::uint32_t{row_[2 * index]} << 8) | row_[2 * index + 1];
        default: {
            const std::size_t bit = index * static_cast<std::size_t>(depth_);
            const unsigned shift = 8u - static_cast<unsigned>(depth_) - static_cast<unsigned>(bit & 7u);
            return (std::uint32_t{row_[bit >> 3]} >> shift) & ((1u << depth_) - 1u);
        }
        }
    }

private:
    const std::uint8_t* row_;
    int depth_;
};

std::uint8_t to8(std::uint32_t v, int depth) {
    switch (depth) {
    case 1: return static_cast<std::uint8_t>(v * 255u);
    case 2: return static_cast<std::uint8_t>(v * 85u);
    case 4: return static_cast<std::uint8_t>(v * 17u);
    case 8: return static_cast<std::uint8_t>(v);
    default: return static_cast<std::uint8_t>((v * 255u + 32767u) / 65535u);
    }
}

void convertRow(const PngInfo& info, const std::uint8_t* row, std::size_t count, std::uint8_t* dst, std::size_t dstStep) {
    const SampleReader s(row, info.depth);
    const int d = info.depth;
    for (std::size_t x = 0; x < count; ++x, dst += dstStep) {
        switch (info.colorType) {
        case 0: {
            const std::uint32_t g = s(x);
            const std::uint8_t a = (info.hasKey && g == info.key[0]) ? 0 : 255;
            const std::uint8_t v = to8(g, d);
            storePremultiplied(dst, v, v, v, a);
            break;
        }
        case 2: {
            const std::uint32_t r = s(3 * x), g = s(3 * x + 1), b = s(3 * x + 2);
            const bool transparent = info.hasKey && r == info.key[0] && g == info.key[1] && b == info.key[2];
            storePremultiplied(dst, to8(r, d), to8(g, d), to8(b, d), transparent ? 0 : 255);
            break;
        }
        case 3: {
            const std::uint32_t i = s(x);
            if (i < info.palette.size()) {
                const Color c = info.palette[i];
                const std::uint8_t a = i < info.paletteAlpha.size() ? info.paletteAlpha[i] : 255;
                storePremultiplied(dst, c.r, c.g, c.b, a);
            } else {
                storePremultiplied(dst, 0, 0, 0, 255); // index outside the palette: black, like most viewers
            }
            break;
        }
        case 4: {
            const std::uint8_t v = to8(s(2 * x), d);
            storePremultiplied(dst, v, v, v, to8(s(2 * x + 1), d));
            break;
        }
        default: // 6
            storePremultiplied(dst, to8(s(4 * x), d), to8(s(4 * x + 1), d), to8(s(4 * x + 2), d), to8(s(4 * x + 3), d));
            break;
        }
    }
}

// 16-bit samples (gray, gray+alpha, RGB, RGBA; tRNS keys) into premultiplied 16-bit BGRA
void convertRowDeep(const PngInfo& info, const std::uint8_t* row, std::size_t count, std::uint16_t* dst, std::size_t dstStep) {
    const SampleReader s(row, 16);
    auto put = [](std::uint16_t* q, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
        q[0] = static_cast<std::uint16_t>((b * a + 32767u) / 65535u);
        q[1] = static_cast<std::uint16_t>((g * a + 32767u) / 65535u);
        q[2] = static_cast<std::uint16_t>((r * a + 32767u) / 65535u);
        q[3] = static_cast<std::uint16_t>(a);
    };
    for (std::size_t x = 0; x < count; ++x, dst += dstStep) {
        switch (info.colorType) {
        case 0: {
            const std::uint32_t g = s(x);
            put(dst, g, g, g, info.hasKey && g == info.key[0] ? 0u : 65535u);
            break;
        }
        case 2: {
            const std::uint32_t r = s(3 * x), g = s(3 * x + 1), b = s(3 * x + 2);
            put(dst, r, g, b, info.hasKey && r == info.key[0] && g == info.key[1] && b == info.key[2] ? 0u : 65535u);
            break;
        }
        case 4: put(dst, s(2 * x), s(2 * x), s(2 * x), s(2 * x + 1)); break;
        default: put(dst, s(4 * x), s(4 * x + 1), s(4 * x + 2), s(4 * x + 3)); break; // 6
        }
    }
}

std::size_t rowBytes(std::uint32_t width, int channels, int depth) {
    return (static_cast<std::size_t>(width) * static_cast<std::size_t>(channels) * static_cast<std::size_t>(depth) + 7u) / 8u;
}

std::uint32_t passExtent(std::uint32_t full, int start, int step) {
    const auto s = static_cast<std::uint32_t>(start);
    const auto st = static_cast<std::uint32_t>(step);
    return full > s ? (full - s + st - 1u) / st : 0u;
}

} // namespace

bool isPng(const std::uint8_t* data, std::size_t size) {
    return size >= kSignature.size() && std::memcmp(data, kSignature.data(), kSignature.size()) == 0;
}

namespace {

// Unfilters zlib data of one image (the IDAT image or an APNG frame) of size w x h.
Image decodeImageData(const PngInfo& info, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& zdata,
                      std::string& error, DeepImage* deep = nullptr) {
    if (zdata.empty()) {
        error = "png: no image data";
        return {};
    }
    const int channels = channelsOf(info.colorType);
    const std::size_t bpp = static_cast<std::size_t>(channels * info.depth >= 8 ? channels * info.depth / 8 : 1);

    // Expected size of the filtered scanline data.
    std::size_t expected = 0;
    const int passCount = info.interlaced ? 7 : 1;
    for (int p = 0; p < passCount; ++p) {
        const Pass pass = info.interlaced ? kAdam7[static_cast<std::size_t>(p)] : Pass{0, 0, 1, 1};
        const std::uint32_t pw = passExtent(w, pass.xStart, pass.xStep);
        const std::uint32_t ph = passExtent(h, pass.yStart, pass.yStep);
        if (pw != 0 && ph != 0)
            expected += static_cast<std::size_t>(ph) * (1u + rowBytes(pw, channels, info.depth));
    }

    std::vector<std::uint8_t> raw;
    raw.reserve(expected);
    if (!zlibDecompress(zdata.data(), zdata.size(), raw, expected, error)) {
        error = "png: " + error;
        return {};
    }
    if (raw.size() < expected) {
        error = "png: image data is incomplete";
        return {};
    }

    Image img(static_cast<int>(w), static_cast<int>(h));
    if (img.isNull()) {
        error = "png: out of memory";
        return {};
    }
    const bool wantDeep = deep && info.depth == 16;
    if (wantDeep)
        deep->resize(static_cast<int>(w), static_cast<int>(h));

    std::size_t offset = 0;
    for (int p = 0; p < passCount; ++p) {
        const Pass pass = info.interlaced ? kAdam7[static_cast<std::size_t>(p)] : Pass{0, 0, 1, 1};
        const std::uint32_t pw = passExtent(w, pass.xStart, pass.xStep);
        const std::uint32_t ph = passExtent(h, pass.yStart, pass.yStep);
        if (pw == 0 || ph == 0)
            continue;
        const std::size_t rb = rowBytes(pw, channels, info.depth);
        std::vector<std::uint8_t> prev(rb, 0);
        for (std::uint32_t y = 0; y < ph; ++y) {
            const std::uint8_t filterType = raw[offset];
            std::uint8_t* cur = raw.data() + offset + 1;
            if (!unfilterRow(cur, prev.data(), rb, bpp, filterType)) {
                error = "png: invalid filter type";
                return {};
            }
            const int dy = pass.yStart + static_cast<int>(y) * pass.yStep;
            std::uint8_t* dst = img.scanLine(dy) + static_cast<std::size_t>(pass.xStart) * 4u;
            convertRow(info, cur, pw, dst, static_cast<std::size_t>(pass.xStep) * 4u);
            if (wantDeep)
                convertRowDeep(info, cur, pw, deep->row(dy) + static_cast<std::size_t>(pass.xStart) * 4u, static_cast<std::size_t>(pass.xStep) * 4u);
            std::memcpy(prev.data(), cur, rb);
            offset += 1u + rb;
        }
    }
    return img;
}

// APNG frame control (fcTL) plus the frame's compressed data.
struct ApngFrame {
    std::uint32_t width = 0, height = 0, x = 0, y = 0;
    int delayMs = 0;
    int dispose = 0; // 0 none, 1 background, 2 previous
    int blend = 0;   // 0 source, 1 over
    std::vector<std::uint8_t> data;
};

struct ParsedPng {
    PngInfo info;
    std::vector<std::uint8_t> idat;
    bool animated = false;      // acTL present
    bool idatIsFrame = false;   // an fcTL came before IDAT
    std::vector<ApngFrame> frames;
    std::vector<std::uint8_t> icc; // iCCP, decompressed
    std::vector<std::uint8_t> exif; // eXIf
    // color without iCCP: cICP > sRGB > cHRM/gAMA (PNG 3rd edition)
    bool srgb = false, hasChrm = false, hasCicp = false;
    double gamma = 0.0;  // gAMA: the encoding gamma (0.45455 for 2.2)
    double chrm[8] = {}; // white x/y, red, green, blue
    int cicp[4] = {};    // primaries, transfer, matrix, full range
};

// The color of cICP, or cHRM/gAMA, as an ICC profile (empty: sRGB, or nothing usable).
std::vector<std::uint8_t> profileFromChunks(const ParsedPng& png) {
    constexpr double d65[2] = {0.3127, 0.3290};
    constexpr double srgbPrim[6] = {0.64, 0.33, 0.30, 0.60, 0.15, 0.06};
    const std::array<double, 7> srgbCurve = {2.4, 1.0 / 1.055, 0.055 / 1.055, 1.0 / 12.92, 0.04045, 0, 0};
    const std::array<double, 7> bt709Curve = {1.0 / 0.45, 1.0 / 1.099, 0.099 / 1.099, 1.0 / 4.5, 0.081, 0, 0};
    if (png.hasCicp) {
        const double* prim = nullptr;
        static constexpr double p709[6] = {0.64, 0.33, 0.30, 0.60, 0.15, 0.06};
        static constexpr double p2020[6] = {0.708, 0.292, 0.170, 0.797, 0.131, 0.046};
        static constexpr double pP3[6] = {0.680, 0.320, 0.265, 0.690, 0.150, 0.060};
        switch (png.cicp[0]) {
        case 1: prim = p709; break;
        case 9: prim = p2020; break;
        case 12: prim = pP3; break;
        default: return {}; // (other primaries: shown as sRGB)
        }
        // transfer: 13 sRGB, 1/6/14/15 BT.709, 8 linear; PQ / HLG (HDR) have no SDR equivalent here
        const int t = png.cicp[1];
        if (prim == p709 && t == 13)
            return {};
        if (t == 13)
            return makeMatrixProfile("cICP", prim, d65, 3, srgbCurve);
        if (t == 1 || t == 6 || t == 14 || t == 15)
            return makeMatrixProfile("cICP", prim, d65, 3, bt709Curve);
        if (t == 8)
            return makeMatrixProfile("cICP", prim, d65, 0, {1.0, 0, 0, 0, 0, 0, 0});
        return {};
    }
    if (png.gamma <= 0.0 && !png.hasChrm)
        return {};
    const double g = png.gamma > 0.0 ? 1.0 / png.gamma : 2.2; // the decoding gamma
    double prim[6], white[2];
    if (png.hasChrm) {
        white[0] = png.chrm[0];
        white[1] = png.chrm[1];
        for (int k = 0; k < 6; ++k)
            prim[k] = png.chrm[2 + k];
        if (white[1] <= 0.0 || prim[1] <= 0.0 || prim[3] <= 0.0 || prim[5] <= 0.0)
            return {}; // (nonsense chromaticities: ignored)
    } else {
        std::copy(std::begin(srgbPrim), std::end(srgbPrim), prim);
        white[0] = d65[0];
        white[1] = d65[1];
    }
    // the common "gamma 2.2 (and sRGB primaries)" of older writers: that is sRGB
    bool srgbLike = std::abs(g - 2.2) < 0.05;
    for (int k = 0; k < 6 && srgbLike; ++k)
        srgbLike = std::abs(prim[k] - srgbPrim[k]) < 0.002;
    srgbLike = srgbLike && std::abs(white[0] - d65[0]) < 0.002 && std::abs(white[1] - d65[1]) < 0.002;
    if (srgbLike)
        return {};
    return makeMatrixProfile("PNG gAMA/cHRM", prim, white, 0, {g, 0, 0, 0, 0, 0, 0});
}

bool parsePng(const std::uint8_t* data, std::size_t size, ParsedPng& out, std::string& error) {
    if (!isPng(data, size)) {
        error = "png: not a PNG file";
        return false;
    }
    PngInfo& info = out.info;
    bool haveHeader = false;
    bool haveEnd = false;
    bool seenIdat = false;
    std::size_t pos = kSignature.size();

    while (!haveEnd) {
        if (pos + 12 > size) {
            error = "png: file is truncated";
            return false;
        }
        const std::uint32_t len = readBe32(data + pos);
        const std::uint8_t* type = data + pos + 4;
        if (len > 0x7FFFFFFFu || size - pos - 12 < len) {
            error = "png: file is truncated";
            return false;
        }
        const std::uint8_t* body = data + pos + 8;
        const std::uint32_t storedCrc = readBe32(body + len);
        if (crc32(crc32(0, type, 4), body, len) != storedCrc) {
            error = "png: CRC error in chunk " + std::string(reinterpret_cast<const char*>(type), 4);
            return false;
        }
        pos += 12u + len;

        auto is = [type](const char* name) { return std::memcmp(type, name, 4) == 0; };
        if (!haveHeader && !is("IHDR")) {
            error = "png: first chunk is not IHDR";
            return false;
        }
        if (is("IHDR")) {
            if (haveHeader || len != 13) {
                error = "png: invalid IHDR";
                return false;
            }
            info.width = readBe32(body);
            info.height = readBe32(body + 4);
            info.depth = body[8];
            info.colorType = body[9];
            const int compression = body[10], filter = body[11], interlace = body[12];
            if (info.width == 0 || info.height == 0 || info.width > 0x7FFFFFFFu || info.height > 0x7FFFFFFFu) {
                error = "png: invalid image size";
                return false;
            }
            if (std::int64_t{info.width} * std::int64_t{info.height} > decodeLimits().maxPixels) {
                error = "png: image too large";
                return false;
            }
            if (!validDepth(info.colorType, info.depth) || compression != 0 || filter != 0 || interlace > 1) {
                error = "png: unsupported or invalid IHDR values";
                return false;
            }
            info.interlaced = interlace == 1;
            haveHeader = true;
        } else if (is("PLTE")) {
            if (len % 3 != 0 || len == 0 || len > 768) {
                error = "png: invalid palette";
                return false;
            }
            info.palette.clear();
            for (std::uint32_t i = 0; i < len; i += 3)
                info.palette.push_back(Color::fromRgb(body[i], body[i + 1], body[i + 2]));
        } else if (is("tRNS")) {
            if (info.colorType == 3) {
                info.paletteAlpha.assign(body, body + (len > 256 ? 256 : len));
            } else if (info.colorType == 0 && len >= 2) {
                info.hasKey = true;
                info.key[0] = readBe16(body);
            } else if (info.colorType == 2 && len >= 6) {
                info.hasKey = true;
                info.key = {readBe16(body), readBe16(body + 2), readBe16(body + 4)};
            }
        } else if (is("IDAT")) {
            out.idat.insert(out.idat.end(), body, body + len);
            if (!seenIdat && !out.frames.empty())
                out.idatIsFrame = true;
            seenIdat = true;
            if (out.idatIsFrame)
                out.frames.back().data.insert(out.frames.back().data.end(), body, body + len);
        } else if (is("acTL")) {
            out.animated = len >= 8 && !seenIdat;
        } else if (is("fcTL") && len >= 26) {
            ApngFrame f;
            f.width = readBe32(body + 4);
            f.height = readBe32(body + 8);
            f.x = readBe32(body + 12);
            f.y = readBe32(body + 16);
            const int num = readBe16(body + 20);
            int den = readBe16(body + 22);
            if (den == 0)
                den = 100;
            f.delayMs = static_cast<int>((std::int64_t{num} * 1000 + den / 2) / den);
            f.dispose = body[24] <= 2 ? body[24] : 0;
            f.blend = body[25] <= 1 ? body[25] : 0;
            out.frames.push_back(std::move(f));
        } else if (is("fdAT") && len >= 4) {
            if (!out.frames.empty())
                out.frames.back().data.insert(out.frames.back().data.end(), body + 4, body + len);
        } else if (is("eXIf") && len >= 8 && out.exif.empty()) {
            out.exif.assign(body, body + len);
        } else if (is("sRGB") && len >= 1) {
            out.srgb = true;
        } else if (is("gAMA") && len >= 4) {
            out.gamma = readBe32(body) / 100000.0;
        } else if (is("cHRM") && len >= 32) {
            for (int k = 0; k < 8; ++k)
                out.chrm[k] = readBe32(body + 4 * k) / 100000.0;
            out.hasChrm = true;
        } else if (is("cICP") && len >= 4) {
            for (int k = 0; k < 4; ++k)
                out.cicp[k] = body[k];
            out.hasCicp = true;
        } else if (is("iCCP") && len > 3 && out.icc.empty()) {
            const std::uint8_t* nul = static_cast<const std::uint8_t*>(std::memchr(body, 0, std::min<std::size_t>(len, 80)));
            if (nul && nul + 2 <= body + len && nul[1] == 0) { // name, 0, method 0, zlib data
                std::string ignored;
                const std::size_t at = static_cast<std::size_t>(nul + 2 - body);
                if (!zlibDecompress(body + at, len - at, out.icc, std::size_t{64} << 20, ignored))
                    out.icc.clear(); // a broken profile is ignored
            }
        } else if (is("IEND")) {
            haveEnd = true;
        } else if ((type[0] & 0x20) == 0) {
            error = "png: unsupported critical chunk " + std::string(reinterpret_cast<const char*>(type), 4);
            return false;
        }
        // Unknown ancillary chunks (gAMA, iCCP, tEXt, ...) are skipped.
    }
    if (info.colorType == 3 && info.palette.empty()) {
        error = "png: palette image without PLTE";
        return false;
    }
    if (out.icc.empty() && !out.srgb)
        out.icc = profileFromChunks(out);
    return true;
}

} // namespace

Image decodePng(const std::uint8_t* data, std::size_t size, std::string& error, DeepImage* deep) {
    ParsedPng png;
    if (!parsePng(data, size, png, error))
        return {};
    Image img = decodeImageData(png.info, png.info.width, png.info.height, png.idat, error, deep);
    if (img.isNull() && deep)
        *deep = DeepImage();
    img.setIccProfile(std::move(png.icc));
    img.setExif(std::move(png.exif));
    return img;
}

std::vector<AnimationFrame> decodePngFrames(const std::uint8_t* data, std::size_t size, std::string& error, bool firstOnly,
                                            const FrameSink* sink) {
    std::vector<AnimationFrame> frames;
    ParsedPng png;
    if (!parsePng(data, size, png, error))
        return frames;
    if (!png.animated || png.frames.empty() || firstOnly) {
        // plain PNG (or only the first frame wanted): the IDAT image
        Image img = decodeImageData(png.info, png.info.width, png.info.height, png.idat, error);
        img.setIccProfile(png.icc);
        img.setExif(png.exif);
        if (!img.isNull())
            addFrame(frames, {std::move(img), png.animated && png.idatIsFrame ? png.frames.front().delayMs : 0}, sink);
        return frames;
    }
    // APNG: frames are composed on a canvas that starts transparent
    const int cw = static_cast<int>(png.info.width), ch = static_cast<int>(png.info.height);
    Image canvas(cw, ch);
    if (canvas.isNull()) {
        error = "png: out of memory";
        return frames;
    }
    for (std::size_t i = 0; i < png.frames.size(); ++i) {
        const ApngFrame& f = png.frames[i];
        if (f.width == 0 || f.height == 0 || f.x >= png.info.width || f.y >= png.info.height ||
            f.width > png.info.width - f.x || f.height > png.info.height - f.y) {
            error = "png: APNG frame outside the canvas";
            break;
        }
        Image frame = decodeImageData(png.info, f.width, f.height, f.data, error);
        if (frame.isNull())
            break;
        const int fx = static_cast<int>(f.x), fy = static_cast<int>(f.y);
        const int fw = static_cast<int>(f.width), fh = static_cast<int>(f.height);
        int dispose = f.dispose;
        if (dispose == 2 && i == 0)
            dispose = 1; // the spec treats "previous" on the first frame as "background"
        Image saved;
        if (dispose == 2)
            saved = canvas;
        for (int y = 0; y < fh; ++y) {
            const std::uint8_t* s = frame.scanLine(y);
            std::uint8_t* d = canvas.scanLine(fy + y) + static_cast<std::size_t>(fx) * 4u;
            for (int x = 0; x < fw; ++x, s += 4, d += 4) {
                if (f.blend == 0 || s[3] == 255) {
                    std::memcpy(d, s, 4);
                } else if (s[3] != 0) {
                    const std::uint32_t inv = 255u - s[3];
                    for (int k = 0; k < 4; ++k)
                        d[k] = static_cast<std::uint8_t>(s[k] + (d[k] * inv + 127) / 255);
                }
            }
        }
        AnimationFrame composed{canvas, f.delayMs};
        if (frames.empty()) { // (the layer takes them from the first frame)
            composed.image.setIccProfile(png.icc);
            composed.image.setExif(png.exif);
        }
        if (!addFrame(frames, std::move(composed), sink))
            break;
        if (dispose == 1) {
            for (int y = 0; y < fh; ++y)
                std::memset(canvas.scanLine(fy + y) + static_cast<std::size_t>(fx) * 4u, 0, static_cast<std::size_t>(fw) * 4u);
        } else if (dispose == 2) {
            canvas = std::move(saved);
        }
    }
    if (frames.empty() && error.empty())
        error = "png: no frames";
    error = frames.empty() ? error : std::string();
    return frames;
}

} // namespace lmb::detail
