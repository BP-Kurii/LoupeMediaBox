// Own WebP lossless (VP8L) decoder, following RFC 9649: transforms
// (predictor, color, subtract green, color indexing), color cache, meta
// prefix codes, LZ77 backward references with the 2D distance map.

#include <algorithm>
#include <array>
#include <cstring>

#include "codecs/webp.h"

namespace lmb::detail {

namespace {

class BitReader {
public:
    BitReader(const std::uint8_t* d, std::size_t n) : d_(d), n_(n) {}
    std::uint32_t bits(int count) {
        if (count == 0)
            return 0;
        while (have_ < count) {
            std::uint64_t byte = 0;
            if (pos_ < n_)
                byte = d_[pos_];
            else
                ++over_;
            ++pos_;
            buf_ |= byte << have_;
            have_ += 8;
        }
        const auto v = static_cast<std::uint32_t>(buf_ & ((std::uint64_t{1} << count) - 1u));
        buf_ >>= count;
        have_ -= count;
        return v;
    }
    std::uint32_t peek(int count) {
        while (have_ < count) {
            std::uint64_t byte = 0;
            if (pos_ < n_)
                byte = d_[pos_];
            else
                ++over_;
            ++pos_;
            buf_ |= byte << have_;
            have_ += 8;
        }
        return static_cast<std::uint32_t>(buf_ & ((std::uint64_t{1} << count) - 1u));
    }
    void skip(int count) {
        buf_ >>= count;
        have_ -= count;
    }
    bool broken() const { return over_ > 8; }

private:
    const std::uint8_t* d_;
    std::size_t n_;
    std::size_t pos_ = 0;
    std::uint64_t buf_ = 0;
    int have_ = 0;
    int over_ = 0;
};

// Canonical prefix code, decoded bit by bit (first bit = MSB of the code).
class Prefix {
public:
    bool build(const std::vector<std::uint8_t>& lengths) {
        count_.fill(0);
        symbols_.clear();
        int nonZero = 0;
        int last = 0;
        for (std::size_t s = 0; s < lengths.size(); ++s)
            if (lengths[s]) {
                ++count_[lengths[s]];
                ++nonZero;
                last = static_cast<int>(s);
            }
        if (nonZero == 0)
            return false;
        if (nonZero == 1) { // a single symbol needs no bits
            single_ = last;
            return true;
        }
        single_ = -1;
        int left = 1;
        for (int len = 1; len <= 15; ++len) {
            left = (left << 1) - count_[static_cast<std::size_t>(len)];
            if (left < 0)
                return false;
        }
        if (left != 0)
            return false; // incomplete codes are invalid in VP8L
        std::array<int, 16> offs{};
        for (int len = 1; len < 15; ++len)
            offs[static_cast<std::size_t>(len + 1)] = offs[static_cast<std::size_t>(len)] + count_[static_cast<std::size_t>(len)];
        symbols_.assign(lengths.size(), 0);
        for (std::size_t s = 0; s < lengths.size(); ++s)
            if (lengths[s])
                symbols_[static_cast<std::size_t>(offs[lengths[s]]++)] = static_cast<std::uint16_t>(s);
        return true;
    }
    int read(BitReader& br) const {
        if (single_ >= 0)
            return single_;
        const std::uint32_t v = br.peek(15);
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= 15; ++len) {
            code |= static_cast<int>((v >> (len - 1)) & 1u);
            const int c = count_[static_cast<std::size_t>(len)];
            if (code < first + c) {
                br.skip(len);
                return symbols_[static_cast<std::size_t>(index + code - first)];
            }
            index += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        return -1;
    }

private:
    std::array<int, 16> count_{};
    std::vector<std::uint16_t> symbols_;
    int single_ = -1;
};

constexpr std::array<std::array<int, 2>, 120> kDistanceMap = {{
#include "codecs/webp_distance_map.inc"
}};

constexpr int kCodeLengthOrder[19] = {17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

struct Group {
    Prefix green, red, blue, alpha, dist;
};

class Decoder {
public:
    Decoder(const std::uint8_t* d, std::size_t n, std::string& error) : br_(d, n), error_(error) {}

    bool decode(std::vector<std::uint32_t>& argb, int& w, int& h, bool& hasAlpha) {
        if (br_.bits(8) != 0x2F)
            return fail("not a VP8L stream");
        w = static_cast<int>(br_.bits(14)) + 1;
        h = static_cast<int>(br_.bits(14)) + 1;
        hasAlpha = br_.bits(1) != 0;
        if (br_.bits(3) != 0)
            return fail("unknown VP8L version");
        return decodeBody(w, h, argb);
    }

    // Raw image data without the 5-byte header (used by the ALPH chunk).
    bool decodeBody(int w, int h, std::vector<std::uint32_t>& argb) {
        if (std::int64_t{w} * h > 1 << 28)
            return fail("image too large");
        // transforms (each type at most once), applied in reverse order afterwards
        std::vector<Transform> transforms;
        int xsize = w;
        unsigned seen = 0;
        while (br_.bits(1)) {
            const int type = static_cast<int>(br_.bits(2));
            if (seen & (1u << type))
                return fail("repeated transform");
            seen |= 1u << type;
            Transform t{type, 0, xsize, {}};
            if (type == 0 || type == 1) { // predictor / color
                t.bits = static_cast<int>(br_.bits(3)) + 2;
                const int bw = (xsize + (1 << t.bits) - 1) >> t.bits, bh = (h + (1 << t.bits) - 1) >> t.bits;
                if (!decodeImage(bw, bh, false, t.data))
                    return false;
            } else if (type == 3) { // color indexing
                const int size = static_cast<int>(br_.bits(8)) + 1;
                if (!decodeImage(size, 1, false, t.data))
                    return false;
                for (std::size_t i = 1; i < t.data.size(); ++i) // the table is delta coded
                    t.data[i] = addPixels(t.data[i], t.data[i - 1]);
                t.bits = size > 16 ? 0 : size > 4 ? 1 : size > 2 ? 2 : 3;
                xsize = (xsize + (1 << t.bits) - 1) >> t.bits;
            }
            transforms.push_back(std::move(t));
        }
        std::vector<std::uint32_t> pixels;
        if (!decodeImage(xsize, h, true, pixels))
            return false;
        for (auto it = transforms.rbegin(); it != transforms.rend(); ++it)
            applyInverse(*it, w, h, pixels);
        argb = std::move(pixels);
        return true;
    }

private:
    struct Transform {
        int type;
        int bits;
        int xsize;
        std::vector<std::uint32_t> data;
    };

    bool fail(const char* msg) {
        error_ = std::string("webp: ") + msg;
        return false;
    }

    static std::uint32_t addPixels(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t ag = (a & 0xFF00FF00u) + (b & 0xFF00FF00u);
        const std::uint32_t rb = (a & 0x00FF00FFu) + (b & 0x00FF00FFu);
        return (ag & 0xFF00FF00u) | (rb & 0x00FF00FFu);
    }

    bool readCode(int alphabet, Prefix& out) {
        std::vector<std::uint8_t> lengths(static_cast<std::size_t>(alphabet), 0);
        if (br_.bits(1)) { // simple code
            const int n = static_cast<int>(br_.bits(1)) + 1;
            const int first8 = static_cast<int>(br_.bits(1));
            const int s0 = static_cast<int>(br_.bits(1 + 7 * first8));
            if (s0 >= alphabet)
                return fail("invalid simple code");
            lengths[static_cast<std::size_t>(s0)] = 1;
            if (n == 2) {
                const int s1 = static_cast<int>(br_.bits(8));
                if (s1 >= alphabet)
                    return fail("invalid simple code");
                lengths[static_cast<std::size_t>(s1)] = 1;
            }
            return out.build(lengths) || fail("invalid simple code");
        }
        std::vector<std::uint8_t> clLengths(19, 0);
        const int numCl = static_cast<int>(br_.bits(4)) + 4;
        for (int i = 0; i < numCl; ++i)
            clLengths[static_cast<std::size_t>(kCodeLengthOrder[i])] = static_cast<std::uint8_t>(br_.bits(3));
        Prefix cl;
        if (!cl.build(clLengths))
            return fail("invalid code length code");
        int maxSymbol = alphabet;
        if (br_.bits(1)) {
            const int nbits = 2 + 2 * static_cast<int>(br_.bits(3));
            maxSymbol = 2 + static_cast<int>(br_.bits(nbits));
            if (maxSymbol > alphabet)
                return fail("invalid max symbol");
        }
        int s = 0;
        std::uint8_t prev = 8;
        while (s < alphabet && maxSymbol-- > 0) {
            if (br_.broken())
                return fail("truncated data");
            const int c = cl.read(br_);
            if (c < 0)
                return fail("invalid code length");
            if (c < 16) {
                lengths[static_cast<std::size_t>(s++)] = static_cast<std::uint8_t>(c);
                if (c)
                    prev = static_cast<std::uint8_t>(c);
                continue;
            }
            int repeat = 0;
            std::uint8_t value = 0;
            if (c == 16) {
                repeat = 3 + static_cast<int>(br_.bits(2));
                value = prev;
            } else if (c == 17) {
                repeat = 3 + static_cast<int>(br_.bits(3));
            } else {
                repeat = 11 + static_cast<int>(br_.bits(7));
            }
            if (s + repeat > alphabet)
                return fail("too many code lengths");
            while (repeat-- > 0)
                lengths[static_cast<std::size_t>(s++)] = value;
        }
        return out.build(lengths) || fail("invalid prefix code");
    }

    int lz77Value(int prefix) {
        if (prefix < 4)
            return prefix + 1;
        const int extra = (prefix - 2) >> 1;
        const int offset = (2 + (prefix & 1)) << extra;
        return offset + static_cast<int>(br_.bits(extra)) + 1;
    }

    bool decodeImage(int xsize, int ysize, bool main, std::vector<std::uint32_t>& out) {
        int cacheBits = 0;
        if (br_.bits(1)) {
            cacheBits = static_cast<int>(br_.bits(4));
            if (cacheBits < 1 || cacheBits > 11)
                return fail("invalid color cache size");
        }
        int prefixBits = 0;
        std::vector<std::uint32_t> entropy;
        int numGroups = 1;
        if (main && br_.bits(1)) {
            prefixBits = static_cast<int>(br_.bits(3)) + 2;
            const int ew = (xsize + (1 << prefixBits) - 1) >> prefixBits, eh = (ysize + (1 << prefixBits) - 1) >> prefixBits;
            if (!decodeImage(ew, eh, false, entropy))
                return false;
            for (std::uint32_t e : entropy)
                numGroups = std::max(numGroups, static_cast<int>((e >> 8) & 0xFFFFu) + 1);
            if (numGroups > (1 << 16))
                return fail("too many prefix groups");
        }
        const int cacheSize = cacheBits ? 1 << cacheBits : 0;
        std::vector<Group> groups(static_cast<std::size_t>(numGroups));
        for (Group& g : groups) {
            if (!readCode(256 + 24 + cacheSize, g.green) || !readCode(256, g.red) || !readCode(256, g.blue) ||
                !readCode(256, g.alpha) || !readCode(40, g.dist))
                return false;
        }
        std::vector<std::uint32_t> cache(static_cast<std::size_t>(cacheSize), 0);
        auto toCache = [&](std::uint32_t argb) {
            if (cacheSize)
                cache[(0x1E35A7BDu * argb) >> (32 - cacheBits)] = argb;
        };

        const std::size_t total = static_cast<std::size_t>(xsize) * static_cast<std::size_t>(ysize);
        out.assign(total, 0);
        std::size_t pos = 0;
        const int ew = prefixBits ? (xsize + (1 << prefixBits) - 1) >> prefixBits : 0;
        while (pos < total) {
            if (br_.broken())
                return fail("truncated data");
            const int x = static_cast<int>(pos % static_cast<std::size_t>(xsize));
            const int y = static_cast<int>(pos / static_cast<std::size_t>(xsize));
            const Group& g = prefixBits ? groups[(entropy[static_cast<std::size_t>((y >> prefixBits) * ew + (x >> prefixBits))] >> 8) & 0xFFFFu]
                                        : groups[0];
            const int s = g.green.read(br_);
            if (s < 0)
                return fail("invalid green code");
            if (s < 256) {
                const int r = g.red.read(br_), b = g.blue.read(br_), a = g.alpha.read(br_);
                if (r < 0 || b < 0 || a < 0)
                    return fail("invalid literal");
                const std::uint32_t argb = (static_cast<std::uint32_t>(a) << 24) | (static_cast<std::uint32_t>(r) << 16) |
                                           (static_cast<std::uint32_t>(s) << 8) | static_cast<std::uint32_t>(b);
                out[pos++] = argb;
                toCache(argb);
            } else if (s < 256 + 24) {
                const int length = lz77Value(s - 256);
                const int dcode = g.dist.read(br_);
                if (dcode < 0)
                    return fail("invalid distance code");
                const int dvalue = lz77Value(dcode);
                std::int64_t dist;
                if (dvalue > 120) {
                    dist = dvalue - 120;
                } else {
                    const auto& m = kDistanceMap[static_cast<std::size_t>(dvalue - 1)];
                    dist = m[0] + std::int64_t{m[1]} * xsize;
                    if (dist < 1)
                        dist = 1;
                }
                if (dist > static_cast<std::int64_t>(pos) || pos + static_cast<std::size_t>(length) > total)
                    return fail("invalid backward reference");
                for (int i = 0; i < length; ++i, ++pos) {
                    out[pos] = out[pos - static_cast<std::size_t>(dist)];
                    toCache(out[pos]);
                }
            } else {
                const int idx = s - 280;
                if (idx >= cacheSize)
                    return fail("invalid color cache index");
                out[pos++] = cache[static_cast<std::size_t>(idx)];
            }
        }
        return true;
    }

    static std::uint8_t ch(std::uint32_t p, int shift) { return static_cast<std::uint8_t>(p >> shift); }

    static std::uint32_t average2(std::uint32_t a, std::uint32_t b) {
        return (((a ^ b) & 0xFEFEFEFEu) >> 1) + (a & b);
    }

    static std::uint32_t select(std::uint32_t L, std::uint32_t T, std::uint32_t TL) {
        int pl = 0, pt = 0;
        for (int sh = 0; sh < 32; sh += 8) {
            const int p = ch(L, sh) + ch(T, sh) - ch(TL, sh);
            pl += std::abs(p - ch(L, sh));
            pt += std::abs(p - ch(T, sh));
        }
        return pl < pt ? L : T;
    }

    static std::uint32_t clampFull(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        std::uint32_t r = 0;
        for (int sh = 0; sh < 32; sh += 8)
            r |= static_cast<std::uint32_t>(std::clamp(ch(a, sh) + ch(b, sh) - ch(c, sh), 0, 255)) << sh;
        return r;
    }

    static std::uint32_t clampHalf(std::uint32_t a, std::uint32_t b) {
        std::uint32_t r = 0;
        for (int sh = 0; sh < 32; sh += 8)
            r |= static_cast<std::uint32_t>(std::clamp(ch(a, sh) + (ch(a, sh) - ch(b, sh)) / 2, 0, 255)) << sh;
        return r;
    }

    static std::uint32_t predict(int mode, std::uint32_t L, std::uint32_t T, std::uint32_t TR, std::uint32_t TL) {
        switch (mode) {
        case 0: return 0xFF000000u;
        case 1: return L;
        case 2: return T;
        case 3: return TR;
        case 4: return TL;
        case 5: return average2(average2(L, TR), T);
        case 6: return average2(L, TL);
        case 7: return average2(L, T);
        case 8: return average2(TL, T);
        case 9: return average2(T, TR);
        case 10: return average2(average2(L, TL), average2(T, TR));
        case 11: return select(L, T, TL);
        case 12: return clampFull(L, T, TL);
        case 13: return clampHalf(average2(L, T), TL);
        default: return 0xFF000000u; // invalid modes 14, 15: like 0
        }
    }

    static int delta(std::uint8_t t, std::uint8_t c) {
        return (static_cast<int>(static_cast<std::int8_t>(t)) * static_cast<int>(static_cast<std::int8_t>(c))) >> 5;
    }

    void applyInverse(const Transform& t, int w, int h, std::vector<std::uint32_t>& px) {
        switch (t.type) {
        case 0: { // predictor
            const int bw = (w + (1 << t.bits) - 1) >> t.bits;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
                    std::uint32_t pred;
                    if (y == 0)
                        pred = x == 0 ? 0xFF000000u : px[i - 1];
                    else if (x == 0)
                        pred = px[i - static_cast<std::size_t>(w)];
                    else {
                        const int mode = static_cast<int>((t.data[static_cast<std::size_t>((y >> t.bits) * bw + (x >> t.bits))] >> 8) & 0x0F);
                        const std::uint32_t L = px[i - 1], T = px[i - static_cast<std::size_t>(w)];
                        const std::uint32_t TL = px[i - static_cast<std::size_t>(w) - 1];
                        // rightmost column: the leftmost pixel of the current row is used as TR
                        const std::uint32_t TR = x == w - 1 ? px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w)]
                                                            : px[i - static_cast<std::size_t>(w) + 1];
                        pred = predict(mode, L, T, TR, TL);
                    }
                    px[i] = addPixels(px[i], pred);
                }
            break;
        }
        case 1: { // color transform
            const int bw = (w + (1 << t.bits) - 1) >> t.bits;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    std::uint32_t& p = px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
                    const std::uint32_t e = t.data[static_cast<std::size_t>((y >> t.bits) * bw + (x >> t.bits))];
                    const std::uint8_t g2r = ch(e, 0), g2b = ch(e, 8), r2b = ch(e, 16);
                    const std::uint8_t green = ch(p, 8);
                    int red = ch(p, 16) + delta(g2r, green);
                    int blue = ch(p, 0) + delta(g2b, green);
                    blue += delta(r2b, static_cast<std::uint8_t>(red));
                    p = (p & 0xFF00FF00u) | (static_cast<std::uint32_t>(red & 0xFF) << 16) | static_cast<std::uint32_t>(blue & 0xFF);
                }
            break;
        }
        case 2: // subtract green
            for (std::uint32_t& p : px) {
                const std::uint32_t g = (p >> 8) & 0xFFu;
                const std::uint32_t r = (((p >> 16) & 0xFFu) + g) & 0xFFu;
                const std::uint32_t b = ((p & 0xFFu) + g) & 0xFFu;
                p = (p & 0xFF00FF00u) | (r << 16) | b;
            }
            break;
        case 3: { // color indexing
            const int bits = t.bits;
            const int packedW = (w + (1 << bits) - 1) >> bits;
            const int bpp = 8 >> bits;
            const std::uint32_t mask = (1u << bpp) - 1u;
            std::vector<std::uint32_t> outPx(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::uint32_t packed = px[static_cast<std::size_t>(y) * static_cast<std::size_t>(packedW) + static_cast<std::size_t>(x >> bits)];
                    const std::uint32_t idx = (((packed >> 8) & 0xFFu) >> ((x & ((1 << bits) - 1)) * bpp)) & mask;
                    outPx[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] =
                        idx < t.data.size() ? t.data[idx] : 0u;
                }
            px = std::move(outPx);
            break;
        }
        default: break;
        }
    }

    BitReader br_;
    std::string& error_;
};

} // namespace

bool decodeVp8l(const std::uint8_t* data, std::size_t size, std::vector<std::uint32_t>& argb, int& width, int& height,
                std::string& error) {
    bool alpha = false;
    Decoder d(data, size, error);
    return d.decode(argb, width, height, alpha);
}

bool decodeVp8lBody(const std::uint8_t* data, std::size_t size, int width, int height, std::vector<std::uint32_t>& argb,
                    std::string& error) {
    Decoder d(data, size, error);
    return d.decodeBody(width, height, argb);
}

} // namespace lmb::detail
