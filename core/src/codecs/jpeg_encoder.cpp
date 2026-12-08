// Own baseline JPEG encoder: JFIF, YCbCr 4:4:4 / 4:2:2 / 4:2:0 or grayscale,
// IJG quality scaling of the Annex K tables, standard or optimized Huffman
// tables. Alpha is flattened onto a background color.

#include <algorithm>
#include <array>
#include <cmath>

#include "codecs/codecs.h"
#include "codecs/deflate.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

constexpr std::array<std::uint8_t, 64> kNatural = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

// Annex K.1 tables, natural order.
constexpr std::array<std::uint8_t, 64> kLumaQ = {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
                                                14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
                                                18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
                                                49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
constexpr std::array<std::uint8_t, 64> kChromaQ = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
                                                  24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
                                                  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
                                                  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};

// Annex K.3 standard Huffman tables: counts per length (1..16) and symbols.
struct HuffSpec {
    std::array<std::uint8_t, 16> counts;
    std::vector<std::uint8_t> symbols;
};
const HuffSpec& stdDcLuma() {
    static const HuffSpec s{{0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}};
    return s;
}
const HuffSpec& stdDcChroma() {
    static const HuffSpec s{{0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}};
    return s;
}
const HuffSpec& stdAcLuma() {
    static const HuffSpec s{{0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d},
                            {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
                             0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
                             0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
                             0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
                             0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
                             0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
                             0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
                             0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
                             0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
                             0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
                             0xf9, 0xfa}};
    return s;
}
const HuffSpec& stdAcChroma() {
    static const HuffSpec s{{0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77},
                            {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
                             0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
                             0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
                             0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
                             0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
                             0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
                             0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
                             0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
                             0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
                             0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
                             0xf9, 0xfa}};
    return s;
}

struct HuffCode {
    std::array<std::uint16_t, 256> code{};
    std::array<std::uint8_t, 256> len{};
};

HuffCode codesFor(const HuffSpec& spec) {
    HuffCode h;
    int code = 0;
    std::size_t k = 0;
    for (int l = 1; l <= 16; ++l) {
        for (int i = 0; i < spec.counts[static_cast<std::size_t>(l - 1)]; ++i, ++k, ++code) {
            h.code[spec.symbols[k]] = static_cast<std::uint16_t>(code);
            h.len[spec.symbols[k]] = static_cast<std::uint8_t>(l);
        }
        code <<= 1;
    }
    return h;
}

// Optimal table (max 16 bits, the all-ones code stays unused) from frequencies.
HuffSpec optimizedSpec(const std::array<std::uint32_t, 256>& freq) {
    std::vector<std::uint32_t> f(freq.begin(), freq.end());
    f.push_back(1); // reserved symbol 256 takes the all-ones code, then is dropped
    const std::vector<std::uint8_t> lengths = limitedHuffmanLengths(f, 16);
    HuffSpec spec{};
    for (int l = 1; l <= 16; ++l)
        for (std::size_t s = 0; s < 256; ++s)
            if (lengths[s] == l) {
                ++spec.counts[static_cast<std::size_t>(l - 1)];
                spec.symbols.push_back(static_cast<std::uint8_t>(s));
            }
    return spec;
}

class BitWriter {
public:
    explicit BitWriter(std::vector<std::uint8_t>& out) : out_(out) {}
    void put(std::uint32_t code, int len) {
        buf_ = (buf_ << len) | (code & ((1u << len) - 1u));
        count_ += len;
        while (count_ >= 8) {
            const auto byte = static_cast<std::uint8_t>(buf_ >> (count_ - 8));
            out_.push_back(byte);
            if (byte == 0xFF)
                out_.push_back(0x00); // byte stuffing
            count_ -= 8;
        }
    }
    void flush() {
        if (count_ > 0)
            put(0x7F, 8 - count_); // pad with 1 bits
    }

private:
    std::vector<std::uint8_t>& out_;
    std::uint64_t buf_ = 0;
    int count_ = 0;
};

int bitLength(int v) {
    int a = v < 0 ? -v : v;
    int n = 0;
    while (a) {
        ++n;
        a >>= 1;
    }
    return n;
}

void fdct(const float in[64], float out[64]) {
    static const std::array<float, 64> c = [] {
        std::array<float, 64> t{};
        for (int u = 0; u < 8; ++u)
            for (int x = 0; x < 8; ++x)
                t[static_cast<std::size_t>(u * 8 + x)] =
                    static_cast<float>((u == 0 ? 1.0 / std::sqrt(2.0) : 1.0) * 0.5 * std::cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0));
        return t;
    }();
    float tmp[64];
    for (int y = 0; y < 8; ++y)
        for (int u = 0; u < 8; ++u) {
            float s = 0;
            for (int x = 0; x < 8; ++x)
                s += c[static_cast<std::size_t>(u * 8 + x)] * in[y * 8 + x];
            tmp[y * 8 + u] = s;
        }
    for (int u = 0; u < 8; ++u)
        for (int v = 0; v < 8; ++v) {
            float s = 0;
            for (int y = 0; y < 8; ++y)
                s += c[static_cast<std::size_t>(v * 8 + y)] * tmp[y * 8 + u];
            out[v * 8 + u] = s;
        }
}

struct Plane {
    int w = 0, h = 0;
    std::vector<float> v; // sample - 128
    float at(int x, int y) const {
        return v[static_cast<std::size_t>(std::clamp(y, 0, h - 1)) * static_cast<std::size_t>(w) +
                 static_cast<std::size_t>(std::clamp(x, 0, w - 1))];
    }
};

struct Component {
    const Plane* plane;
    int h, v;        // sampling factors
    int tq;          // quantization table 0/1
    int table;       // Huffman tables 0/1
    std::array<float, 64> divisor; // quant value per natural index
};

} // namespace

namespace {

// Symbols and bits of an entropy-coded segment: counted (for optimized tables) or written.
struct Sink {
    std::array<std::uint32_t, 256>* freq = nullptr; // counting
    const HuffCode* code = nullptr;                 // writing
    BitWriter* bw = nullptr;
    void symbol(int s) {
        if (freq)
            ++(*freq)[static_cast<std::size_t>(s)];
        else
            bw->put(code->code[static_cast<std::size_t>(s)], code->len[static_cast<std::size_t>(s)]);
    }
    void bits(std::uint32_t v, int n) {
        if (!freq && n > 0)
            bw->put(v, n);
    }
};

// Progressive AC scans (T.81 G.1.2.2 / G.1.2.3, like libjpeg's jcphuff): the EOB run and,
// for refinement scans, the correction bits waiting for the next symbol.
struct AcState {
    int eobrun = 0;
    std::vector<std::uint8_t> pending; // correction bits of the blocks in the EOB run
    void flush(Sink& sk) {
        if (eobrun > 0) {
            int nbits = 0;
            for (int t = eobrun; t >>= 1;)
                ++nbits;
            sk.symbol(nbits << 4);
            sk.bits(static_cast<std::uint32_t>(eobrun), nbits);
            eobrun = 0;
        }
        for (std::uint8_t b : pending)
            sk.bits(b, 1);
        pending.clear();
    }
};

void acFirst(const std::int16_t* zz, int ss, int se, int al, AcState& st, Sink& sk) {
    int r = 0;
    for (int k = ss; k <= se; ++k) {
        int temp = zz[k];
        if (temp == 0) {
            ++r;
            continue;
        }
        int temp2;
        if (temp < 0) {
            temp = (-temp) >> al;
            temp2 = ~temp;
        } else {
            temp >>= al;
            temp2 = temp;
        }
        if (temp == 0) {
            ++r;
            continue;
        }
        if (st.eobrun > 0)
            st.flush(sk);
        while (r > 15) {
            sk.symbol(0xF0);
            r -= 16;
        }
        const int nbits = bitLength(temp);
        sk.symbol((r << 4) + nbits);
        sk.bits(static_cast<std::uint32_t>(temp2), nbits);
        r = 0;
    }
    if (r > 0 && ++st.eobrun == 0x7FFF)
        st.flush(sk);
}

void acRefine(const std::int16_t* zz, int ss, int se, int al, AcState& st, Sink& sk) {
    int absv[64];
    int eob = 0; // the last newly nonzero coefficient
    for (int k = ss; k <= se; ++k) {
        absv[k] = (zz[k] < 0 ? -zz[k] : zz[k]) >> al;
        if (absv[k] == 1)
            eob = k;
    }
    int r = 0;
    std::vector<std::uint8_t> br; // this block's correction bits since its last symbol
    for (int k = ss; k <= se; ++k) {
        const int temp = absv[k];
        if (temp == 0) {
            ++r;
            continue;
        }
        while (r > 15 && k <= eob) {
            st.flush(sk);
            sk.symbol(0xF0);
            r -= 16;
            for (std::uint8_t b : br)
                sk.bits(b, 1);
            br.clear();
        }
        if (temp > 1) { // previously nonzero: only a correction bit
            br.push_back(static_cast<std::uint8_t>(temp & 1));
            continue;
        }
        st.flush(sk);
        sk.symbol((r << 4) + 1);
        sk.bits(zz[k] < 0 ? 0u : 1u, 1);
        for (std::uint8_t b : br)
            sk.bits(b, 1);
        br.clear();
        r = 0;
    }
    if (r > 0 || !br.empty()) {
        ++st.eobrun;
        st.pending.insert(st.pending.end(), br.begin(), br.end());
        if (st.eobrun == 0x7FFF || st.pending.size() > 1000 - 64 + 1) // (libjpeg's MAX_CORR_BITS)
            st.flush(sk);
    }
}

} // namespace

std::vector<std::uint8_t> encodeJpeg(const Image& image, int quality, int subsampling, bool optimize, Color background, bool progressive,
                                     const std::vector<std::uint8_t>& exif) {
    const int W = image.width(), H = image.height();
    quality = std::clamp(quality, 1, 100);
    const int scale = quality < 50 ? 5000 / quality : 200 - 2 * quality;
    auto scaled = [&](const std::array<std::uint8_t, 64>& base) {
        std::array<std::uint8_t, 64> q{};
        for (std::size_t i = 0; i < 64; ++i)
            q[i] = static_cast<std::uint8_t>(std::clamp((base[i] * scale + 50) / 100, 1, 255));
        return q;
    };
    const std::array<std::uint8_t, 64> qY = scaled(kLumaQ), qC = scaled(kChromaQ);

    // Flatten alpha, convert to YCbCr (JFIF), detect grayscale.
    Plane Y{W, H, {}}, Cb{W, H, {}}, Cr{W, H, {}};
    const std::size_t n = static_cast<std::size_t>(W) * static_cast<std::size_t>(H);
    Y.v.resize(n);
    Cb.v.resize(n);
    Cr.v.resize(n);
    bool gray = true;
    for (int y = 0; y < H; ++y) {
        const std::uint8_t* p = image.scanLine(y);
        for (int x = 0; x < W; ++x, p += 4) {
            const std::uint32_t a = p[3], ia = 255u - a;
            const float r = static_cast<float>(p[2] + div255(std::uint32_t{background.r} * ia));
            const float g = static_cast<float>(p[1] + div255(std::uint32_t{background.g} * ia));
            const float b = static_cast<float>(p[0] + div255(std::uint32_t{background.b} * ia));
            gray = gray && r == g && g == b;
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x);
            Y.v[i] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
            Cb.v[i] = -0.168736f * r - 0.331264f * g + 0.5f * b;
            Cr.v[i] = 0.5f * r - 0.418688f * g - 0.081312f * b;
        }
    }

    const int hs = gray ? 1 : (subsampling >= 1 ? 2 : 1);   // 0: 4:4:4, 1: 4:2:2, 2: 4:2:0
    const int vs = gray ? 1 : (subsampling >= 2 ? 2 : 1);
    auto downsample = [&](const Plane& full) {
        if (hs == 1 && vs == 1)
            return full;
        Plane d{(W + hs - 1) / hs, (H + vs - 1) / vs, {}};
        d.v.resize(static_cast<std::size_t>(d.w) * static_cast<std::size_t>(d.h));
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x) {
                float s = 0;
                for (int j = 0; j < vs; ++j)
                    for (int i = 0; i < hs; ++i)
                        s += full.at(x * hs + i, y * vs + j);
                d.v[static_cast<std::size_t>(y) * static_cast<std::size_t>(d.w) + static_cast<std::size_t>(x)] = s / static_cast<float>(hs * vs);
            }
        return d;
    };
    const Plane cbS = gray ? Plane{} : downsample(Cb), crS = gray ? Plane{} : downsample(Cr);

    std::vector<Component> comps;
    auto divisors = [](const std::array<std::uint8_t, 64>& q) {
        std::array<float, 64> d{};
        for (std::size_t i = 0; i < 64; ++i)
            d[i] = static_cast<float>(q[i]);
        return d;
    };
    comps.push_back({&Y, hs, vs, 0, 0, divisors(qY)});
    if (!gray) {
        comps.push_back({&cbS, 1, 1, 1, 1, divisors(qC)});
        comps.push_back({&crS, 1, 1, 1, 1, divisors(qC)});
    }

    // Quantized coefficients of all blocks in MCU order (zigzag).
    const int mcuW = 8 * hs, mcuH = 8 * vs;
    const int mcusX = (W + mcuW - 1) / mcuW, mcusY = (H + mcuH - 1) / mcuH;
    std::vector<std::array<std::int16_t, 64>> blocks;
    std::vector<int> blockComp;
    // per component: its blocks in raster order (progressive AC scans go through those)
    std::vector<std::vector<std::size_t>> grid(comps.size());
    std::vector<int> gridW(comps.size());
    for (std::size_t ci = 0; ci < comps.size(); ++ci) {
        gridW[ci] = mcusX * comps[ci].h;
        grid[ci].assign(static_cast<std::size_t>(gridW[ci]) * static_cast<std::size_t>(mcusY * comps[ci].v), 0);
    }
    for (int my = 0; my < mcusY; ++my)
        for (int mx = 0; mx < mcusX; ++mx)
            for (std::size_t ci = 0; ci < comps.size(); ++ci) {
                const Component& c = comps[ci];
                for (int by = 0; by < c.v; ++by)
                    for (int bx = 0; bx < c.h; ++bx) {
                        float in[64], out[64];
                        const int x0 = (mx * c.h + bx) * 8, y0 = (my * c.v + by) * 8;
                        for (int y = 0; y < 8; ++y)
                            for (int x = 0; x < 8; ++x)
                                in[y * 8 + x] = c.plane->at(x0 + x, y0 + y);
                        fdct(in, out);
                        std::array<std::int16_t, 64> zz{};
                        for (std::size_t k = 0; k < 64; ++k)
                            zz[k] = static_cast<std::int16_t>(std::lround(out[kNatural[k]] / c.divisor[kNatural[k]]));
                        grid[ci][static_cast<std::size_t>(my * c.v + by) * static_cast<std::size_t>(gridW[ci]) +
                                 static_cast<std::size_t>(mx * c.h + bx)] = blocks.size();
                        blocks.push_back(zz);
                        blockComp.push_back(static_cast<int>(ci));
                    }
            }

    // Huffman tables: standard, or optimized from symbol statistics.
    HuffSpec specs[4] = {stdDcLuma(), stdAcLuma(), stdDcChroma(), stdAcChroma()};
    if (optimize) {
        std::array<std::uint32_t, 256> freq[4] = {};
        std::vector<int> pred(comps.size(), 0);
        for (std::size_t b = 0; b < blocks.size(); ++b) {
            const auto ci = static_cast<std::size_t>(blockComp[b]);
            const int t = comps[ci].table * 2;
            const auto& zz = blocks[b];
            ++freq[t][static_cast<std::size_t>(bitLength(zz[0] - pred[ci]))];
            pred[ci] = zz[0];
            int run = 0;
            for (std::size_t k = 1; k < 64; ++k) {
                if (zz[k] == 0) {
                    ++run;
                    continue;
                }
                while (run > 15) {
                    ++freq[t + 1][0xF0];
                    run -= 16;
                }
                ++freq[t + 1][static_cast<std::size_t>((run << 4) | bitLength(zz[k]))];
                run = 0;
            }
            if (run > 0)
                ++freq[t + 1][0x00];
        }
        for (int t = 0; t < (gray ? 2 : 4); ++t)
            specs[t] = optimizedSpec(freq[t]);
    }
    const HuffCode codes[4] = {codesFor(specs[0]), codesFor(specs[1]), codesFor(specs[2]), codesFor(specs[3])};

    // ---- file ----
    std::vector<std::uint8_t> out = {0xFF, 0xD8};
    auto marker = [&](std::uint8_t m, const std::vector<std::uint8_t>& body) {
        out.push_back(0xFF);
        out.push_back(m);
        const std::size_t len = body.size() + 2;
        out.push_back(static_cast<std::uint8_t>(len >> 8));
        out.push_back(static_cast<std::uint8_t>(len));
        out.insert(out.end(), body.begin(), body.end());
    };
    marker(0xE0, {'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0}); // JFIF 1.01, aspect 1:1
    if (!exif.empty() && exif.size() <= 65533 - 6) { // APP1 "Exif\0\0" + the TIFF structure
        std::vector<std::uint8_t> app1 = {'E', 'x', 'i', 'f', 0, 0};
        app1.insert(app1.end(), exif.begin(), exif.end());
        marker(0xE1, app1);
    }
    for (int t = 0; t < (gray ? 1 : 2); ++t) {
        std::vector<std::uint8_t> dqt = {static_cast<std::uint8_t>(t)};
        const auto& q = t == 0 ? qY : qC;
        for (std::size_t k = 0; k < 64; ++k)
            dqt.push_back(q[kNatural[k]]);
        marker(0xDB, dqt);
    }
    if (progressive) {
        std::vector<std::uint8_t> sof = {8, static_cast<std::uint8_t>(H >> 8), static_cast<std::uint8_t>(H), static_cast<std::uint8_t>(W >> 8),
                                         static_cast<std::uint8_t>(W), static_cast<std::uint8_t>(comps.size())};
        for (std::size_t ci = 0; ci < comps.size(); ++ci) {
            sof.push_back(static_cast<std::uint8_t>(ci + 1));
            sof.push_back(static_cast<std::uint8_t>((comps[ci].h << 4) | comps[ci].v));
            sof.push_back(static_cast<std::uint8_t>(comps[ci].tq));
        }
        marker(0xC2, sof);
        // libjpeg's jpeg_simple_progression script
        struct Scan {
            std::vector<int> comps;
            int ss, se, ah, al;
        };
        std::vector<Scan> script;
        if (gray) {
            script = {{{0}, 0, 0, 0, 1}, {{0}, 1, 5, 0, 2}, {{0}, 6, 63, 0, 2}, {{0}, 1, 63, 2, 1}, {{0}, 0, 0, 1, 0}, {{0}, 1, 63, 1, 0}};
        } else {
            script = {{{0, 1, 2}, 0, 0, 0, 1}, {{0}, 1, 5, 0, 2},  {{2}, 1, 63, 0, 1}, {{1}, 1, 63, 0, 1}, {{0}, 6, 63, 0, 2},
                      {{0}, 1, 63, 2, 1},      {{0, 1, 2}, 0, 0, 1, 0}, {{2}, 1, 63, 1, 0}, {{1}, 1, 63, 1, 0}, {{0}, 1, 63, 1, 0}};
        }
        for (const Scan& sc : script) {
            const bool dc = sc.ss == 0;
            // one pass to count (the tables of this scan), one to write
            auto run = [&](Sink& sk, std::array<std::uint32_t, 256>* freq, const HuffCode* codesOf) {
                if (dc) {
                    if (sc.ah != 0) { // DC refinement: one raw bit per block
                        for (std::size_t b = 0; b < blocks.size(); ++b)
                            sk.bits(static_cast<std::uint32_t>((blocks[b][0] >> sc.al) & 1), 1);
                        return;
                    }
                    std::vector<int> pred(comps.size(), 0);
                    for (std::size_t b = 0; b < blocks.size(); ++b) {
                        const auto ci = static_cast<std::size_t>(blockComp[b]);
                        const int t = comps[ci].table;
                        sk.freq = freq ? &freq[t] : nullptr;
                        sk.code = codesOf ? &codesOf[t] : nullptr;
                        const int value = blocks[b][0] >> sc.al; // (arithmetic shift, like libjpeg)
                        const int diff = value - pred[ci];
                        pred[ci] = value;
                        const int nb = bitLength(diff);
                        sk.symbol(nb);
                        sk.bits(static_cast<std::uint32_t>(diff < 0 ? diff + (1 << nb) - 1 : diff), nb);
                    }
                    return;
                }
                const auto ci = static_cast<std::size_t>(sc.comps[0]);
                sk.freq = freq ? &freq[0] : nullptr;
                sk.code = codesOf ? &codesOf[0] : nullptr;
                // the blocks that cover the component (no MCU padding in a non-interleaved scan)
                const int cw = (W * comps[ci].h + hs - 1) / hs, ch = (H * comps[ci].v + vs - 1) / vs;
                const int bw = (cw + 7) / 8, bh = (ch + 7) / 8;
                AcState st;
                for (int by = 0; by < bh; ++by)
                    for (int bx = 0; bx < bw; ++bx) {
                        const auto& zz = blocks[grid[ci][static_cast<std::size_t>(by) * static_cast<std::size_t>(gridW[ci]) + static_cast<std::size_t>(bx)]];
                        if (sc.ah == 0)
                            acFirst(zz.data(), sc.ss, sc.se, sc.al, st, sk);
                        else
                            acRefine(zz.data(), sc.ss, sc.se, sc.al, st, sk);
                    }
                st.flush(sk);
            };
            const bool refineDc = dc && sc.ah != 0;
            HuffCode scanCodes[2];
            std::vector<std::uint8_t> dht;
            if (!refineDc) {
                std::array<std::uint32_t, 256> freq[2] = {};
                Sink counter;
                run(counter, freq, nullptr);
                const int tables = dc ? (gray ? 1 : 2) : 1;
                for (int t = 0; t < tables; ++t) {
                    const HuffSpec spec = optimizedSpec(freq[t]);
                    scanCodes[t] = codesFor(spec);
                    std::vector<std::uint8_t> one;
                    one.push_back(static_cast<std::uint8_t>(((dc ? 0 : 1) << 4) | t));
                    for (std::uint8_t c : spec.counts)
                        one.push_back(c);
                    for (std::uint8_t sym : spec.symbols)
                        one.push_back(sym);
                    marker(0xC4, one);
                }
            }
            std::vector<std::uint8_t> sos = {static_cast<std::uint8_t>(sc.comps.size())};
            for (int ci : sc.comps) {
                sos.push_back(static_cast<std::uint8_t>(ci + 1));
                const int t = dc ? comps[static_cast<std::size_t>(ci)].table : 0;
                sos.push_back(static_cast<std::uint8_t>(dc ? (t << 4) : t));
            }
            sos.insert(sos.end(), {static_cast<std::uint8_t>(sc.ss), static_cast<std::uint8_t>(sc.se),
                                   static_cast<std::uint8_t>((sc.ah << 4) | sc.al)});
            marker(0xDA, sos);
            BitWriter bw(out);
            Sink writer;
            writer.bw = &bw;
            run(writer, nullptr, scanCodes);
            bw.flush();
        }
        out.push_back(0xFF);
        out.push_back(0xD9);
        return out;
    }
    std::vector<std::uint8_t> sof = {8, static_cast<std::uint8_t>(H >> 8), static_cast<std::uint8_t>(H),
                                     static_cast<std::uint8_t>(W >> 8), static_cast<std::uint8_t>(W),
                                     static_cast<std::uint8_t>(comps.size())};
    for (std::size_t ci = 0; ci < comps.size(); ++ci) {
        sof.push_back(static_cast<std::uint8_t>(ci + 1));
        sof.push_back(static_cast<std::uint8_t>((comps[ci].h << 4) | comps[ci].v));
        sof.push_back(static_cast<std::uint8_t>(comps[ci].tq));
    }
    marker(0xC0, sof);
    for (int t = 0; t < (gray ? 2 : 4); ++t) {
        // element-wise: vector::insert from the array trips a GCC 13 -Warray-bounds false positive at -O3
        std::vector<std::uint8_t> dht;
        dht.reserve(17 + specs[t].symbols.size());
        dht.push_back(static_cast<std::uint8_t>(((t & 1) << 4) | (t >> 1)));
        for (std::uint8_t c : specs[t].counts)
            dht.push_back(c);
        for (std::uint8_t sym : specs[t].symbols)
            dht.push_back(sym);
        marker(0xC4, dht);
    }
    std::vector<std::uint8_t> sos = {static_cast<std::uint8_t>(comps.size())};
    for (std::size_t ci = 0; ci < comps.size(); ++ci) {
        sos.push_back(static_cast<std::uint8_t>(ci + 1));
        sos.push_back(static_cast<std::uint8_t>((comps[ci].table << 4) | comps[ci].table));
    }
    sos.insert(sos.end(), {0, 63, 0});
    marker(0xDA, sos);

    BitWriter bw(out);
    std::vector<int> pred(comps.size(), 0);
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        const auto ci = static_cast<std::size_t>(blockComp[b]);
        const HuffCode& dc = codes[comps[ci].table * 2];
        const HuffCode& ac = codes[comps[ci].table * 2 + 1];
        const auto& zz = blocks[b];
        const int diff = zz[0] - pred[ci];
        pred[ci] = zz[0];
        const int s = bitLength(diff);
        bw.put(dc.code[static_cast<std::size_t>(s)], dc.len[static_cast<std::size_t>(s)]);
        if (s)
            bw.put(static_cast<std::uint32_t>(diff < 0 ? diff + (1 << s) - 1 : diff), s);
        int run = 0;
        for (std::size_t k = 1; k < 64; ++k) {
            const int v = zz[k];
            if (v == 0) {
                ++run;
                continue;
            }
            while (run > 15) {
                bw.put(ac.code[0xF0], ac.len[0xF0]);
                run -= 16;
            }
            const int sz = bitLength(v);
            const auto sym = static_cast<std::size_t>((run << 4) | sz);
            bw.put(ac.code[sym], ac.len[sym]);
            bw.put(static_cast<std::uint32_t>(v < 0 ? v + (1 << sz) - 1 : v), sz);
            run = 0;
        }
        if (run > 0)
            bw.put(ac.code[0x00], ac.len[0x00]);
    }
    bw.flush();
    out.push_back(0xFF);
    out.push_back(0xD9);
    return out;
}

} // namespace lmb::detail
