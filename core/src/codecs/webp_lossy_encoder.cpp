// Own WebP lossy encoder (VP8 key frame, RFC 6386): RGB -> YUV 4:2:0 like
// libwebp, per macroblock a rate-distortion choice between the 16x16 modes
// and B_PRED (10 modes per 4x4 block), chroma modes, forward DCT/WHT,
// dead-zone quantization, token probability updates from the real
// statistics, loop filter level by trial; four segments by the macroblocks'
// activity (busy areas a coarser quantizer, flat ones a finer, like libwebp's
// spatial noise shaping) and several token partitions on larger images. Reconstruction uses the decoder's
// own functions (vp8_common.h), so encoder and decoder predict identically.
// Alpha goes into an ALPH chunk compressed with the VP8L encoder.

#include <algorithm>
#include <cmath>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "codecs/vp8_common.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

using namespace vp8;

// ---- boolean entropy encoder (RFC 6386 section 7.3) ----
class BoolEncoder {
public:
    void put(int bit, int prob) {
        const std::uint32_t split = 1 + (((range_ - 1) * static_cast<std::uint32_t>(prob)) >> 8);
        if (bit) {
            bottom_ += split;
            range_ -= split;
        } else {
            range_ = split;
        }
        while (range_ < 128) {
            range_ <<= 1;
            if (bottom_ & (1u << 31))
                addOne();
            bottom_ <<= 1;
            if (!--bitCount_) {
                out.push_back(static_cast<std::uint8_t>(bottom_ >> 24));
                bottom_ &= (1u << 24) - 1;
                bitCount_ = 8;
            }
        }
    }
    void literal(std::uint32_t v, int bits) {
        while (bits-- > 0)
            put(static_cast<int>((v >> bits) & 1u), 128);
    }
    void flush() {
        int c = bitCount_;
        std::uint32_t v = bottom_;
        if (v & (1u << (32 - c)))
            addOne();
        v <<= c & 7;
        c >>= 3;
        while (--c >= 0)
            v <<= 8;
        for (int k = 0; k < 4; ++k) {
            out.push_back(static_cast<std::uint8_t>(v >> 24));
            v <<= 8;
        }
    }
    std::vector<std::uint8_t> out;

private:
    void addOne() {
        std::size_t i = out.size();
        while (i > 0 && out[i - 1] == 255)
            out[--i] = 0;
        if (i > 0)
            ++out[i - 1];
    }
    std::uint32_t range_ = 255, bottom_ = 0;
    int bitCount_ = 24;
};

// Bit cost of coding `bit` with probability `prob` (of a 0), in 1/256 bits.
int bitCost(int bit, int prob) {
    static const auto table = [] {
        std::array<int, 256> t{};
        for (int p = 1; p < 256; ++p)
            t[static_cast<std::size_t>(p)] = static_cast<int>(std::lround(-std::log2(p / 256.0) * 256));
        t[0] = t[1];
        return t;
    }();
    return table[static_cast<std::size_t>(bit ? 256 - prob : prob) & 255];
}

// ---- forward transforms (libvpx's vp8_short_fdct4x4_c, inverse of the decoder's IDCT) ----
void forwardDct(const int in[16], std::int16_t out[16]) {
    int tmp[16];
    for (int i = 0; i < 4; ++i) {
        const int* ip = in + 4 * i;
        const int a1 = (ip[0] + ip[3]) * 8, b1 = (ip[1] + ip[2]) * 8;
        const int c1 = (ip[1] - ip[2]) * 8, d1 = (ip[0] - ip[3]) * 8;
        tmp[4 * i + 0] = a1 + b1;
        tmp[4 * i + 2] = a1 - b1;
        tmp[4 * i + 1] = (c1 * 2217 + d1 * 5352 + 14500) >> 12;
        tmp[4 * i + 3] = (d1 * 2217 - c1 * 5352 + 7500) >> 12;
    }
    for (int i = 0; i < 4; ++i) {
        const int a1 = tmp[i] + tmp[12 + i], b1 = tmp[4 + i] + tmp[8 + i];
        const int c1 = tmp[4 + i] - tmp[8 + i], d1 = tmp[i] - tmp[12 + i];
        out[i] = static_cast<std::int16_t>((a1 + b1 + 7) >> 4);
        out[8 + i] = static_cast<std::int16_t>((a1 - b1 + 7) >> 4);
        out[4 + i] = static_cast<std::int16_t>(((c1 * 2217 + d1 * 5352 + 12000) >> 16) + (d1 != 0));
        out[12 + i] = static_cast<std::int16_t>((d1 * 2217 - c1 * 5352 + 51000) >> 16);
    }
}

// The decoder's inverse WHT is out = M X M / 8 with the symmetric matrix M
// below (M M = 4 I); so the forward transform is X = M Y M / 2.
void forwardWht(const std::int16_t in[16], std::int16_t out[16]) {
    static constexpr int M[4][4] = {{1, 1, 1, 1}, {1, 1, -1, -1}, {1, -1, -1, 1}, {1, -1, 1, -1}};
    int t[4][4];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            int v = 0;
            for (int k = 0; k < 4; ++k)
                v += M[r][k] * in[4 * k + c];
            t[r][c] = v;
        }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            int v = 0;
            for (int k = 0; k < 4; ++k)
                v += t[r][k] * M[k][c];
            out[4 * r + c] = static_cast<std::int16_t>(v >= 0 ? (v + 1) / 2 : -((-v + 1) / 2));
        }
}

struct Quant {
    int y1dc, y1ac, y2dc, y2ac, uvdc, uvac;
};

Quant quantFor(int q) {
    auto dc = [](int i) { return static_cast<int>(kDcQLookup[std::clamp(i, 0, 127)]); };
    auto ac = [](int i) { return static_cast<int>(kAcQLookup[std::clamp(i, 0, 127)]); };
    return {dc(q), ac(q), dc(q) * 2, std::max(8, ac(q) * 155 / 100), std::min(132, dc(q)), ac(q)};
}

// Quantizes in place (natural order) and returns the levels; `bias` = rounding (dead zone below 0.5).
void quantize(std::int16_t c[16], int dcq, int acq, int first, std::int16_t levels[16], double dcBias, double acBias) {
    for (int i = 0; i < 16; ++i) {
        if (i < first) {
            levels[i] = 0;
            continue;
        }
        const int step = i == 0 ? dcq : acq;
        const double bias = i == 0 ? dcBias : acBias;
        const int a = std::abs(static_cast<int>(c[i]));
        int l = static_cast<int>((a + bias * step) / step);
        l = std::min(l, 2047);
        levels[i] = static_cast<std::int16_t>(c[i] < 0 ? -l : l);
        c[i] = static_cast<std::int16_t>(levels[i] * step); // dequantized, for the reconstruction
    }
}

// Approximate token cost of a block (zigzag levels), in 1/256 bits, with the default probabilities.
int levelsCost(const std::int16_t levels[16], int first, int type, int ctx) {
    int last = -1;
    for (int n = 15; n >= first; --n)
        if (levels[kZigzag[static_cast<std::size_t>(n)]] != 0) {
            last = n;
            break;
        }
    const std::uint8_t* p = kDefaultCoeffProbs[type][kBands[static_cast<std::size_t>(first)]][ctx];
    if (last < 0)
        return bitCost(0, p[0]);
    int cost = 0;
    bool afterZero = false;
    for (int n = first; n <= last; ++n) {
        const int v = std::abs(static_cast<int>(levels[kZigzag[static_cast<std::size_t>(n)]]));
        if (!afterZero)
            cost += bitCost(1, p[0]);
        if (v == 0) {
            cost += bitCost(0, p[1]);
            p = kDefaultCoeffProbs[type][kBands[static_cast<std::size_t>(n + 1)]][0];
            afterZero = true;
            continue;
        }
        cost += bitCost(1, p[1]) + 256; // sign
        if (v == 1) {
            cost += bitCost(0, p[2]);
            p = kDefaultCoeffProbs[type][kBands[static_cast<std::size_t>(n + 1)]][1];
        } else {
            cost += bitCost(1, p[2]) + (v <= 4 ? 512 : 256 * (2 + static_cast<int>(std::log2(v))));
            p = kDefaultCoeffProbs[type][kBands[static_cast<std::size_t>(n + 1)]][2];
        }
        afterZero = false;
    }
    if (last < 15)
        cost += bitCost(0, p[0]);
    return cost;
}

struct Planes {
    int w = 0, h = 0, mbw = 0, mbh = 0, ys = 0, uvs = 0;
    std::vector<std::uint8_t> y, u, v;
};

// libwebp's RGB -> YUV (BT.601, limited range), chroma from 2x2 averages
Planes toYuv(const Image& img) {
    Planes p;
    p.w = img.width();
    p.h = img.height();
    p.mbw = (p.w + 15) / 16;
    p.mbh = (p.h + 15) / 16;
    p.ys = p.mbw * 16;
    p.uvs = p.mbw * 8;
    p.y.resize(static_cast<std::size_t>(p.ys) * static_cast<std::size_t>(p.mbh) * 16u);
    p.u.resize(static_cast<std::size_t>(p.uvs) * static_cast<std::size_t>(p.mbh) * 8u);
    p.v.resize(p.u.size());
    // Straight colors; fully transparent pixels take the average color of the visible pixels
    // of their 4x4 block (or of their macroblock), so no hidden color bleeds into visible ones.
    std::vector<std::array<std::uint8_t, 4>> rgbaPix(static_cast<std::size_t>(p.w) * static_cast<std::size_t>(p.h));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            const std::uint8_t* s = img.scanLine(y) + static_cast<std::size_t>(x) * 4u;
            const std::uint8_t a = s[3];
            rgbaPix[static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x)] = {
                a == 255 ? s[2] : unpremultiply(s[2], a), a == 255 ? s[1] : unpremultiply(s[1], a), a == 255 ? s[0] : unpremultiply(s[0], a), a};
        }
    std::vector<char> filled(rgbaPix.size(), 0);
    for (int size : {4, 16})
        for (int by = 0; by < p.h; by += size)
            for (int bx = 0; bx < p.w; bx += size) {
                long sum[3] = {}, wsum = 0;
                bool hole = false;
                for (int y = by; y < std::min(p.h, by + size); ++y)
                    for (int x = bx; x < std::min(p.w, bx + size); ++x) {
                        const auto& q = rgbaPix[static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x)];
                        if (q[3] == 0) {
                            hole = hole || !filled[static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x)];
                            continue;
                        }
                        for (int k = 0; k < 3; ++k)
                            sum[k] += q[static_cast<std::size_t>(k)] * q[3];
                        wsum += q[3];
                    }
                if (!hole || wsum == 0)
                    continue;
                for (int y = by; y < std::min(p.h, by + size); ++y)
                    for (int x = bx; x < std::min(p.w, bx + size); ++x) {
                        const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x);
                        auto& q = rgbaPix[i];
                        if (q[3] != 0 || filled[i])
                            continue;
                        for (int k = 0; k < 3; ++k)
                            q[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((sum[k] + wsum / 2) / wsum);
                        filled[i] = 1;
                    }
            }
    auto rgb = [&](int x, int y, int& r, int& g, int& b) { // edges replicated into the padding
        const auto& q = rgbaPix[static_cast<std::size_t>(std::min(y, p.h - 1)) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(std::min(x, p.w - 1))];
        r = q[0];
        g = q[1];
        b = q[2];
    };
    auto alphaAt = [&](int x, int y) {
        return rgbaPix[static_cast<std::size_t>(std::min(y, p.h - 1)) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(std::min(x, p.w - 1))][3];
    };
    for (int y = 0; y < p.mbh * 16; ++y)
        for (int x = 0; x < p.ys; ++x) {
            int r, g, b;
            rgb(x, y, r, g, b);
            p.y[static_cast<std::size_t>(y) * static_cast<std::size_t>(p.ys) + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>((16839 * r + 33059 * g + 6420 * b + (1 << 15) + (16 << 16)) >> 16);
        }
    for (int y = 0; y < p.mbh * 8; ++y)
        for (int x = 0; x < p.uvs; ++x) {
            // chroma from the 2x2 average, weighted by alpha when the block is partly transparent (like libwebp)
            int sr = 0, sg = 0, sb = 0, wsum = 0;
            int pr[4], pg[4], pb[4], pa[4];
            for (int k = 0; k < 4; ++k) {
                rgb(2 * x + (k & 1), 2 * y + (k >> 1), pr[k], pg[k], pb[k]);
                pa[k] = alphaAt(2 * x + (k & 1), 2 * y + (k >> 1));
                wsum += pa[k];
            }
            for (int k = 0; k < 4; ++k) {
                const int wgt = wsum == 0 || wsum == 4 * 255 ? 1 : pa[k];
                sr += pr[k] * wgt;
                sg += pg[k] * wgt;
                sb += pb[k] * wgt;
            }
            if (wsum != 0 && wsum != 4 * 255) { // back to "sum of 4 pixels"
                sr = (sr * 4 + wsum / 2) / wsum;
                sg = (sg * 4 + wsum / 2) / wsum;
                sb = (sb * 4 + wsum / 2) / wsum;
            }
            auto clipUv = [](int v) { return static_cast<std::uint8_t>(std::clamp((v + (1 << 17) + (128 << 18)) >> 18, 0, 255)); };
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(p.uvs) + static_cast<std::size_t>(x);
            p.u[i] = clipUv(-9719 * sr - 19081 * sg + 28800 * sb);
            p.v[i] = clipUv(28800 * sr - 24116 * sg - 4684 * sb);
        }
    return p;
}

struct MbResult {
    int ymode = DC_PRED;
    int bmodes[16] = {};
    int uvmode = DC_PRED;
    std::int16_t levels[25][16] = {}; // natural order; 0..15 Y, 16..19 U, 20..23 V, 24 Y2
    bool skip = false;
};

class Encoder {
public:
    Encoder(const Image& img, int quality) : src_(toYuv(img)) {
        // libwebp: quality -> compression -> quantizer index
        const double c = std::clamp(quality, 0, 100) / 100.0;
        const double linear = c < 0.75 ? c * (2.0 / 3.0) : 2.0 * c - 1.0;
        qIndex_ = std::clamp(static_cast<int>(127.0 * (1.0 - std::cbrt(linear))), 0, 127);
        q_ = quantFor(qIndex_);
        lambda_ = 0.75 * q_.y1ac * q_.y1ac / 256.0; // distortion units per 1/256 bit
        rec_ = src_;
    }

    std::vector<std::uint8_t> encode() {
        results_.resize(static_cast<std::size_t>(src_.mbw) * static_cast<std::size_t>(src_.mbh));
        analyze();
        std::vector<std::array<std::uint8_t, 4>> topModes(static_cast<std::size_t>(src_.mbw));
        for (int mby = 0; mby < src_.mbh; ++mby) {
            std::array<std::uint8_t, 4> leftModes{B_DC, B_DC, B_DC, B_DC};
            for (int mbx = 0; mbx < src_.mbw; ++mbx) {
                auto& above = topModes[static_cast<std::size_t>(mbx)];
                if (mby == 0)
                    above = {B_DC, B_DC, B_DC, B_DC};
                MbResult& r = results_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(src_.mbw) + static_cast<std::size_t>(mbx)];
                const int seg = mbSeg_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(src_.mbw) + static_cast<std::size_t>(mbx)];
                q_ = segQuant_[seg];
                lambda_ = segLambda_[seg];
                encodeLuma(mbx, mby, r, above, leftModes);
                encodeChroma(mbx, mby, r);
                bool any = false;
                for (int b = 0; b < 25 && !any; ++b)
                    for (int k = 0; k < 16 && !any; ++k)
                        any = r.levels[b][k] != 0;
                r.skip = !any;
                for (int i = 0; i < 4; ++i) {
                    above[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(r.ymode == B_PRED ? r.bmodes[12 + i] : impliedB(r.ymode));
                    leftModes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(r.ymode == B_PRED ? r.bmodes[4 * i + 3] : impliedB(r.ymode));
                }
            }
        }
        chooseFilter();
        return write();
    }

private:
    // ---- segments: the macroblocks' activity (sum of absolute Laplacians of luma), 1-D
    // k-means on its log into 4 groups; the busiest get a coarser quantizer ----
    void analyze() {
        const std::size_t mbs = results_.size();
        mbSeg_.assign(mbs, 0);
        for (int s = 0; s < 4; ++s) {
            segQ_[s] = qIndex_;
            segQuant_[s] = q_;
            segLambda_[s] = lambda_;
        }
        useSeg_ = false;
        if (mbs < 16 || qIndex_ < 4)
            return;
        std::vector<double> act(mbs);
        const int ys = src_.ys;
        for (int mby = 0; mby < src_.mbh; ++mby)
            for (int mbx = 0; mbx < src_.mbw; ++mbx) {
                const std::uint8_t* s = srcY(mbx, mby);
                long sum = 0;
                for (int y = 1; y < 15; ++y)
                    for (int x = 1; x < 15; ++x) {
                        const std::uint8_t* q = s + y * ys + x;
                        sum += std::abs(4 * q[0] - q[-1] - q[1] - q[-ys] - q[ys]);
                    }
                act[static_cast<std::size_t>(mby) * static_cast<std::size_t>(src_.mbw) + static_cast<std::size_t>(mbx)] = std::log1p(static_cast<double>(sum) / 196.0);
            }
        double lo = *std::min_element(act.begin(), act.end()), hi = *std::max_element(act.begin(), act.end());
        if (hi - lo < 0.5)
            return; // (all alike: one segment)
        double center[4];
        for (int s = 0; s < 4; ++s)
            center[s] = lo + (hi - lo) * (s + 0.5) / 4.0;
        for (int round = 0; round < 6; ++round) {
            double sum[4] = {}, cnt[4] = {};
            for (std::size_t i = 0; i < mbs; ++i) {
                int best = 0;
                for (int s = 1; s < 4; ++s)
                    if (std::abs(act[i] - center[s]) < std::abs(act[i] - center[best]))
                        best = s;
                mbSeg_[i] = static_cast<std::uint8_t>(best);
                sum[best] += act[i];
                cnt[best] += 1;
            }
            for (int s = 0; s < 4; ++s)
                if (cnt[s] > 0)
                    center[s] = sum[s] / cnt[s];
        }
        // quantizer deltas around the base, by how far the group's activity is from the mean (in log units)
        double mean = 0;
        for (double a : act)
            mean += a;
        mean /= static_cast<double>(mbs);
        const double strength = 6.0; // quantizer steps per log unit (libwebp's sns_strength 50 is similar)
        for (int s = 0; s < 4; ++s) {
            segQ_[s] = std::clamp(qIndex_ + static_cast<int>(std::lround(strength * (center[s] - mean))), 0, 127);
            segQuant_[s] = quantFor(segQ_[s]);
            segLambda_[s] = 0.75 * segQuant_[s].y1ac * segQuant_[s].y1ac / 256.0;
        }
        useSeg_ = !(segQ_[0] == segQ_[1] && segQ_[1] == segQ_[2] && segQ_[2] == segQ_[3]);
        if (!useSeg_)
            std::fill(mbSeg_.begin(), mbSeg_.end(), std::uint8_t{0});
    }

    static int impliedB(int ymode) { return ymode == DC_PRED ? B_DC : ymode == V_PRED ? B_VE : ymode == H_PRED ? B_HE : B_TM; }

    std::uint8_t* recY(int mbx, int mby) {
        return &rec_.y[static_cast<std::size_t>(mby * 16) * static_cast<std::size_t>(rec_.ys) + static_cast<std::size_t>(mbx * 16)];
    }
    const std::uint8_t* srcY(int mbx, int mby) const {
        return &src_.y[static_cast<std::size_t>(mby * 16) * static_cast<std::size_t>(src_.ys) + static_cast<std::size_t>(mbx * 16)];
    }

    // 4x4 block: residual -> DCT -> quantize -> reconstruct into `dst` (which holds the prediction)
    static void codeBlock(const std::uint8_t* src, int sstride, std::uint8_t* dst, int dstride, int dcq, int acq, int first,
                          std::int16_t levels[16], std::int16_t* dcOut = nullptr) {
        int res[16];
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                res[4 * y + x] = src[y * sstride + x] - dst[y * dstride + x];
        std::int16_t c[16];
        forwardDct(res, c);
        if (dcOut) {
            *dcOut = c[0]; // goes to the Y2 block
            c[0] = 0;
        }
        quantize(c, dcq, acq, first, levels, 0.5, 0.35);
        if (!dcOut)
            inverseDctAdd(c, dst, dstride);
    }

    static long sse(const std::uint8_t* a, int as, const std::uint8_t* b, int bs, int w, int h) {
        long s = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int d = a[y * as + x] - b[y * bs + x];
                s += d * d;
            }
        return s;
    }

    void encodeLuma(int mbx, int mby, MbResult& r, const std::array<std::uint8_t, 4>& above, const std::array<std::uint8_t, 4>& left) {
        const int ys = rec_.ys;
        const std::uint8_t* src = srcY(mbx, mby);
        // ---- 16x16 modes ----
        Edges e16;
        makeEdges(rec_.y.data(), ys, mbx * 16, mby * 16, 16, mbx, mby, rec_.mbw, e16, false);
        double best16 = 1e300;
        std::uint8_t best16Rec[256] = {};
        std::int16_t best16Levels[17][16] = {};
        int best16Mode = DC_PRED;
        for (int mode : {DC_PRED, V_PRED, H_PRED, TM_PRED}) {
            std::uint8_t pred[256];
            predictBlock(mode, e16, 16, pred, 16);
            std::int16_t lv[17][16] = {};
            std::int16_t dcs[16];
            for (int i = 0; i < 16; ++i) {
                const int bx = (i & 3) * 4, by = (i >> 2) * 4;
                codeBlock(src + by * ys + bx, ys, pred + by * 16 + bx, 16, q_.y1dc, q_.y1ac, 1, lv[i], &dcs[i]);
            }
            std::int16_t y2[16];
            forwardWht(dcs, y2);
            quantize(y2, q_.y2dc, q_.y2ac, 0, lv[16], 0.5, 0.35);
            std::int16_t dcRec[16];
            inverseWht(y2, dcRec);
            // reconstruct the 16 blocks with their dequantized AC (from the levels) and the DC from Y2
            int rate = levelsCost(lv[16], 0, 1, 0);
            for (int i = 0; i < 16; ++i) {
                std::int16_t c[16];
                c[0] = dcRec[i];
                for (int k = 1; k < 16; ++k)
                    c[k] = static_cast<std::int16_t>(lv[i][k] * q_.y1ac);
                inverseDctAdd(c, pred + (i >> 2) * 64 + (i & 3) * 4, 16);
                rate += levelsCost(lv[i], 1, 0, 0);
            }
            const double cost = static_cast<double>(sse(src, ys, pred, 16, 16, 16)) + lambda_ * (rate + 2 * 256);
            if (cost < best16) {
                best16 = cost;
                best16Mode = mode;
                std::memcpy(best16Rec, pred, sizeof pred);
                std::memcpy(best16Levels, lv, sizeof lv);
            }
        }
        // ---- B_PRED: each 4x4 block with its best mode, reconstructed in place ----
        std::uint8_t* mb = recY(mbx, mby);
        Edges e4;
        makeEdges(rec_.y.data(), ys, mbx * 16, mby * 16, 16, mbx, mby, rec_.mbw, e4, true);
        double costB = lambda_ * 5 * 256; // the B_PRED mode itself
        int bmodes[16];
        std::int16_t bLevels[16][16];
        for (int i = 0; i < 16 && costB < best16; ++i) {
            const int bx = i & 3, by = i >> 2;
            std::uint8_t top[9], lft[4];
            subblockNeighbours(e4, mb, ys, bx, by, top, lft);
            const int a = by == 0 ? above[static_cast<std::size_t>(bx)] : bmodes[i - 4];
            const int l = bx == 0 ? left[static_cast<std::size_t>(by)] : bmodes[i - 1];
            double bestCost = 1e300;
            int bestMode = B_DC;
            std::uint8_t bestPix[16];
            std::int16_t bestLv[16];
            const std::uint8_t* s = src + by * 4 * ys + bx * 4;
            for (int mode = 0; mode < 10; ++mode) {
                std::uint8_t pix[16];
                predict4(mode, top + 1, lft, pix, 4);
                std::int16_t lv[16];
                codeBlock(s, ys, pix, 4, q_.y1dc, q_.y1ac, 0, lv);
                const double cost = static_cast<double>(sse(s, ys, pix, 4, 4, 4)) +
                                    lambda_ * (levelsCost(lv, 0, 3, 0) + modeCost(a, l, mode));
                if (cost < bestCost) {
                    bestCost = cost;
                    bestMode = mode;
                    std::memcpy(bestPix, pix, 16);
                    std::memcpy(bestLv, lv, sizeof lv);
                }
            }
            bmodes[i] = bestMode;
            std::memcpy(bLevels[i], bestLv, sizeof bestLv);
            for (int y = 0; y < 4; ++y)
                std::memcpy(mb + (by * 4 + y) * ys + bx * 4, bestPix + 4 * y, 4);
            costB += bestCost;
        }
        if (costB < best16) {
            r.ymode = B_PRED;
            std::copy(bmodes, bmodes + 16, r.bmodes);
            for (int i = 0; i < 16; ++i)
                std::memcpy(r.levels[i], bLevels[i], sizeof bLevels[i]);
            std::memset(r.levels[24], 0, sizeof r.levels[24]);
        } else {
            r.ymode = best16Mode;
            for (int y = 0; y < 16; ++y)
                std::memcpy(mb + y * ys, best16Rec + 16 * y, 16);
            for (int i = 0; i < 16; ++i)
                std::memcpy(r.levels[i], best16Levels[i], sizeof best16Levels[i]);
            std::memcpy(r.levels[24], best16Levels[16], sizeof best16Levels[16]);
        }
    }

    static int modeCost(int above, int left, int mode) { // bits of a B_PRED sub-mode, 1/256 units
        const std::uint8_t* probs = kKfBmodeProbs[above][left];
        int cost = 0, i = 0;
        // walk the tree to `mode`
        for (int guard = 0; guard < 10; ++guard) {
            for (int bit = 0; bit < 2; ++bit) {
                const int next = kBmodeTree[i + bit];
                if (next == -mode || (next > 0 && treeContains(next, mode))) {
                    cost += bitCost(bit, probs[i >> 1]);
                    if (next <= 0)
                        return cost;
                    i = next;
                    break;
                }
            }
        }
        return cost;
    }
    static bool treeContains(int node, int mode) {
        for (int bit = 0; bit < 2; ++bit) {
            const int next = kBmodeTree[node + bit];
            if (next == -mode || (next > 0 && treeContains(next, mode)))
                return true;
        }
        return false;
    }

    void encodeChroma(int mbx, int mby, MbResult& r) {
        double best = 1e300;
        std::uint8_t bestRec[2][64] = {};
        std::int16_t bestLv[8][16] = {};
        int bestMode = DC_PRED;
        for (int mode : {DC_PRED, V_PRED, H_PRED, TM_PRED}) {
            double cost = lambda_ * 2 * 256;
            std::uint8_t recs[2][64];
            std::int16_t lv[8][16];
            for (int c = 0; c < 2; ++c) {
                const std::vector<std::uint8_t>& plane = c == 0 ? rec_.u : rec_.v;
                const std::vector<std::uint8_t>& sp = c == 0 ? src_.u : src_.v;
                Edges e;
                makeEdges(plane.data(), rec_.uvs, mbx * 8, mby * 8, 8, mbx, mby, rec_.mbw, e, false);
                predictBlock(mode, e, 8, recs[c], 8);
                const std::uint8_t* s = &sp[static_cast<std::size_t>(mby * 8) * static_cast<std::size_t>(rec_.uvs) + static_cast<std::size_t>(mbx * 8)];
                for (int i = 0; i < 4; ++i) {
                    const int bx = (i & 1) * 4, by = (i >> 1) * 4;
                    codeBlock(s + by * rec_.uvs + bx, rec_.uvs, recs[c] + by * 8 + bx, 8, q_.uvdc, q_.uvac, 0, lv[c * 4 + i]);
                    cost += lambda_ * levelsCost(lv[c * 4 + i], 0, 2, 0);
                }
                cost += static_cast<double>(sse(s, rec_.uvs, recs[c], 8, 8, 8));
            }
            if (cost < best) {
                best = cost;
                bestMode = mode;
                std::memcpy(bestRec, recs, sizeof recs);
                std::memcpy(bestLv, lv, sizeof lv);
            }
        }
        r.uvmode = bestMode;
        for (int c = 0; c < 2; ++c) {
            std::vector<std::uint8_t>& plane = c == 0 ? rec_.u : rec_.v;
            for (int y = 0; y < 8; ++y)
                std::memcpy(&plane[static_cast<std::size_t>(mby * 8 + y) * static_cast<std::size_t>(rec_.uvs) + static_cast<std::size_t>(mbx * 8)],
                            bestRec[c] + 8 * y, 8);
        }
        for (int i = 0; i < 8; ++i)
            std::memcpy(r.levels[16 + i], bestLv[i], sizeof bestLv[i]);
    }

    // inner edges are filtered when the decoder sees B_PRED or non-zero coefficients
    bool innerFilter(const MbResult& r) const {
        if (r.ymode == B_PRED)
            return true;
        for (int b = 0; b < 24; ++b)
            for (int k = 0; k < 16; ++k)
                if (r.levels[b][k] != 0 && !(b < 16 && k == 0))
                    return true;
        for (int k = 0; k < 16; ++k)
            if (r.levels[24][k] != 0)
                return true;
        return false;
    }

    void chooseFilter() {
        long bestErr = -1;
        filterLevel_ = 0;
        for (int level : {0, qIndex_ / 8, qIndex_ / 5, qIndex_ / 4, qIndex_ / 3, qIndex_ / 2}) {
            if (level > 0 && level == filterLevel_)
                continue;
            Planes f = rec_;
            if (level > 0)
                for (int mby = 0; mby < f.mbh; ++mby)
                    for (int mbx = 0; mbx < f.mbw; ++mbx)
                        filterMacroblock(f.y.data(), f.u.data(), f.v.data(), f.ys, f.uvs, mbx, mby, std::min(level, 63), 0, false,
                                         innerFilter(results_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(f.mbw) + static_cast<std::size_t>(mbx)]));
            const long err = sse(f.y.data(), f.ys, src_.y.data(), src_.ys, src_.w, src_.h);
            if (bestErr < 0 || err < bestErr) {
                bestErr = err;
                filterLevel_ = std::min(level, 63);
            }
        }
    }

    // ---- bitstream ----
    // Every token of every block, in decode order, through `emit(type, band, ctx, node, bit)`.
    template <typename Emit>
    void walkTokens(Emit&& emit) const {
        std::vector<std::array<std::uint8_t, 9>> topNz(static_cast<std::size_t>(src_.mbw));
        for (int mby = 0; mby < src_.mbh; ++mby) {
            tokenRow_ = mby;
            std::array<std::uint8_t, 9> leftNz{};
            for (int mbx = 0; mbx < src_.mbw; ++mbx) {
                const MbResult& r = results_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(src_.mbw) + static_cast<std::size_t>(mbx)];
                auto& tnz = topNz[static_cast<std::size_t>(mbx)];
                if (mby == 0)
                    tnz = {};
                if (r.skip) {
                    for (int i = 0; i < 8; ++i)
                        tnz[static_cast<std::size_t>(i)] = leftNz[static_cast<std::size_t>(i)] = 0;
                    if (r.ymode != B_PRED)
                        tnz[8] = leftNz[8] = 0;
                    continue;
                }
                int ytype = 3, first = 0;
                if (r.ymode != B_PRED) {
                    const int nz = block(r.levels[24], 1, tnz[8] + leftNz[8], 0, emit);
                    tnz[8] = leftNz[8] = static_cast<std::uint8_t>(nz);
                    ytype = 0;
                    first = 1;
                }
                for (int by = 0; by < 4; ++by)
                    for (int bx = 0; bx < 4; ++bx) {
                        const int nz = block(r.levels[by * 4 + bx], ytype, tnz[static_cast<std::size_t>(bx)] + leftNz[static_cast<std::size_t>(by)], first, emit);
                        tnz[static_cast<std::size_t>(bx)] = leftNz[static_cast<std::size_t>(by)] = static_cast<std::uint8_t>(nz);
                    }
                for (int c = 0; c < 2; ++c)
                    for (int by = 0; by < 2; ++by)
                        for (int bx = 0; bx < 2; ++bx) {
                            const std::size_t ti = static_cast<std::size_t>(4 + c * 2 + bx), li = static_cast<std::size_t>(4 + c * 2 + by);
                            const int nz = block(r.levels[16 + c * 4 + by * 2 + bx], 2, tnz[ti] + leftNz[li], 0, emit);
                            tnz[ti] = leftNz[li] = static_cast<std::uint8_t>(nz);
                        }
            }
        }
    }

    // One block's tokens (the inverse of the decoder's readCoeffs); returns 1 if it has non-zero levels.
    template <typename Emit>
    static int block(const std::int16_t lv[16], int type, int ctx, int first, Emit& emit) {
        int last = -1;
        for (int n = 15; n >= first; --n)
            if (lv[kZigzag[static_cast<std::size_t>(n)]] != 0) {
                last = n;
                break;
            }
        int band = kBands[static_cast<std::size_t>(first)];
        if (last < 0) {
            emit(type, band, ctx, 0, 0, 0);
            return 0;
        }
        bool afterZero = false;
        for (int n = first; n <= last; ++n) {
            band = kBands[static_cast<std::size_t>(n)];
            const int v = lv[kZigzag[static_cast<std::size_t>(n)]];
            const int a = std::abs(v);
            if (!afterZero)
                emit(type, band, ctx, 0, 1, 0);
            if (a == 0) {
                emit(type, band, ctx, 1, 0, 0);
                ctx = 0;
                afterZero = true;
                continue;
            }
            emit(type, band, ctx, 1, 1, 0);
            if (a == 1) {
                emit(type, band, ctx, 2, 0, 0);
            } else {
                emit(type, band, ctx, 2, 1, 0);
                if (a <= 4) {
                    emit(type, band, ctx, 3, 0, 0);
                    if (a == 2) {
                        emit(type, band, ctx, 4, 0, 0);
                    } else {
                        emit(type, band, ctx, 4, 1, 0);
                        emit(type, band, ctx, 5, a == 4, 0);
                    }
                } else {
                    emit(type, band, ctx, 3, 1, 0);
                    if (a <= 10) {
                        emit(type, band, ctx, 6, 0, 0);
                        if (a <= 6) {
                            emit(type, band, ctx, 7, 0, 0);
                            emit(-1, 0, 0, 0, a - 5, 159);
                        } else {
                            emit(type, band, ctx, 7, 1, 0);
                            emit(-1, 0, 0, 0, ((a - 7) >> 1) & 1, 165);
                            emit(-1, 0, 0, 0, (a - 7) & 1, 145);
                        }
                    } else {
                        emit(type, band, ctx, 6, 1, 0);
                        const int cat = a < 19 ? 0 : a < 35 ? 1 : a < 67 ? 2 : 3;
                        emit(type, band, ctx, 8, cat >= 2, 0);
                        emit(type, band, ctx, 9 + (cat >= 2), cat & 1, 0);
                        const std::uint8_t* probs = kCatProbs[cat];
                        int bits = 0;
                        while (probs[bits])
                            ++bits;
                        const int extra = a - kCatBase[cat];
                        for (int k = 0; k < bits; ++k)
                            emit(-1, 0, 0, 0, (extra >> (bits - 1 - k)) & 1, probs[k]);
                    }
                }
            }
            emit(-1, 0, 0, 0, v < 0, 128); // sign
            ctx = a == 1 ? 1 : 2;
            afterZero = false;
        }
        if (last < 15)
            emit(type, kBands[static_cast<std::size_t>(last + 1)], ctx, 0, 0, 0);
        return 1;
    }

    std::vector<std::uint8_t> write() {
        // token statistics -> probabilities (with updates where they pay off)
        std::uint32_t count[4][8][3][11][2] = {};
        walkTokens([&](int type, int band, int ctx, int node, int bit, int) {
            if (type >= 0)
                ++count[type][band][ctx][node][bit];
        });
        std::uint8_t probs[4][8][3][11];
        bool update[4][8][3][11] = {};
        for (int t = 0; t < 4; ++t)
            for (int b = 0; b < 8; ++b)
                for (int c = 0; c < 3; ++c)
                    for (int n = 0; n < 11; ++n) {
                        const std::uint32_t n0 = count[t][b][c][n][0], n1 = count[t][b][c][n][1];
                        const int old = kDefaultCoeffProbs[t][b][c][n];
                        probs[t][b][c][n] = static_cast<std::uint8_t>(old);
                        if (n0 + n1 == 0)
                            continue;
                        const int p = std::clamp(static_cast<int>((n0 * 255u + (n0 + n1) / 2) / (n0 + n1)), 1, 255);
                        const long oldCost = static_cast<long>(n0) * bitCost(0, old) + static_cast<long>(n1) * bitCost(1, old) +
                                             bitCost(0, kCoeffUpdateProbs[t][b][c][n]);
                        const long newCost = static_cast<long>(n0) * bitCost(0, p) + static_cast<long>(n1) * bitCost(1, p) +
                                             bitCost(1, kCoeffUpdateProbs[t][b][c][n]) + 8 * 256;
                        if (newCost < oldCost) {
                            probs[t][b][c][n] = static_cast<std::uint8_t>(p);
                            update[t][b][c][n] = true;
                        }
                    }
        std::size_t skips = 0;
        for (const MbResult& r : results_)
            skips += r.skip;
        const int skipProb = std::clamp(static_cast<int>(255 - (skips * 255 + results_.size() / 2) / results_.size()), 1, 254);

        // first partition: header + modes
        BoolEncoder h;
        h.literal(0, 1); // color space
        h.literal(0, 1); // clamping
        // segmentation: quantizer deltas per segment and the map's tree probabilities
        int segProbs[3] = {255, 255, 255};
        if (useSeg_) {
            std::size_t n[4] = {};
            for (std::uint8_t s : mbSeg_)
                ++n[s];
            auto prob = [](std::size_t zeros, std::size_t total) {
                return total ? std::clamp(static_cast<int>((zeros * 255 + total / 2) / total), 1, 255) : 255;
            };
            segProbs[0] = prob(n[0] + n[1], n[0] + n[1] + n[2] + n[3]);
            segProbs[1] = prob(n[0], n[0] + n[1]);
            segProbs[2] = prob(n[2], n[2] + n[3]);
            h.put(1, 128); // segmentation on
            h.put(1, 128); // update the map
            h.put(1, 128); // update the data
            h.put(0, 128); // deltas (not absolute values)
            for (int s = 0; s < 4; ++s) {
                const int d = segQ_[s] - qIndex_;
                h.put(d != 0, 128);
                if (d != 0) {
                    h.literal(static_cast<std::uint32_t>(std::abs(d)), 7);
                    h.literal(d < 0 ? 1u : 0u, 1);
                }
            }
            for (int s = 0; s < 4; ++s)
                h.put(0, 128); // no loop filter deltas per segment
            for (int k = 0; k < 3; ++k) {
                h.put(segProbs[k] != 255, 128);
                if (segProbs[k] != 255)
                    h.literal(static_cast<std::uint32_t>(segProbs[k]), 8);
            }
        } else {
            h.put(0, 128); // no segmentation
        }
        h.put(0, 128);   // normal loop filter
        h.literal(static_cast<std::uint32_t>(filterLevel_), 6);
        h.literal(0, 3); // sharpness
        h.put(0, 128);   // no loop filter deltas
        // token partitions: more for larger images (the decoder can work on them in parallel)
        const int partBits = src_.mbh >= 64 ? 2 : src_.mbh >= 16 ? 1 : 0;
        h.literal(static_cast<std::uint32_t>(partBits), 2);
        h.literal(static_cast<std::uint32_t>(qIndex_), 7);
        for (int k = 0; k < 5; ++k)
            h.put(0, 128); // no quantizer deltas
        h.literal(0, 1);   // refresh entropy probs
        for (int t = 0; t < 4; ++t)
            for (int b = 0; b < 8; ++b)
                for (int c = 0; c < 3; ++c)
                    for (int n = 0; n < 11; ++n) {
                        h.put(update[t][b][c][n], kCoeffUpdateProbs[t][b][c][n]);
                        if (update[t][b][c][n])
                            h.literal(probs[t][b][c][n], 8);
                    }
        h.put(1, 128); // mb_no_coeff_skip
        h.literal(static_cast<std::uint32_t>(skipProb), 8);
        std::vector<std::array<std::uint8_t, 4>> topModes(static_cast<std::size_t>(src_.mbw));
        for (int mby = 0; mby < src_.mbh; ++mby) {
            std::array<std::uint8_t, 4> leftModes{B_DC, B_DC, B_DC, B_DC};
            for (int mbx = 0; mbx < src_.mbw; ++mbx) {
                const MbResult& r = results_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(src_.mbw) + static_cast<std::size_t>(mbx)];
                auto& above = topModes[static_cast<std::size_t>(mbx)];
                if (mby == 0)
                    above = {B_DC, B_DC, B_DC, B_DC};
                if (useSeg_) {
                    const int s = mbSeg_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(src_.mbw) + static_cast<std::size_t>(mbx)];
                    h.put(s >= 2, segProbs[0]);
                    h.put(s & 1, segProbs[s >= 2 ? 2 : 1]);
                }
                h.put(r.skip, skipProb);
                writeTree(h, kYmodeTree, kYmodeProbs, r.ymode);
                if (r.ymode == B_PRED)
                    for (int i = 0; i < 16; ++i) {
                        const int a = i < 4 ? above[static_cast<std::size_t>(i)] : r.bmodes[i - 4];
                        const int l = (i & 3) == 0 ? leftModes[static_cast<std::size_t>(i >> 2)] : r.bmodes[i - 1];
                        writeTree(h, kBmodeTree, kKfBmodeProbs[a][l], r.bmodes[i]);
                    }
                for (int i = 0; i < 4; ++i) {
                    above[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(r.ymode == B_PRED ? r.bmodes[12 + i] : impliedB(r.ymode));
                    leftModes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(r.ymode == B_PRED ? r.bmodes[4 * i + 3] : impliedB(r.ymode));
                }
                writeTree(h, kUvTree, kUvProbs, r.uvmode);
            }
        }
        h.flush();
        // token partitions: macroblock row r goes to partition r mod count
        const int parts = 1 << partBits;
        std::vector<BoolEncoder> tok(static_cast<std::size_t>(parts));
        walkTokens([&](int type, int band, int ctx, int node, int bit, int fixedProb) {
            tok[static_cast<std::size_t>(tokenRow_ % parts)].put(bit, type >= 0 ? probs[type][band][ctx][node] : fixedProb);
        });
        for (BoolEncoder& t : tok)
            t.flush();

        // frame: tag, start code, size, partitions
        std::vector<std::uint8_t> f;
        const std::uint32_t first = static_cast<std::uint32_t>(h.out.size());
        const std::uint32_t tag = (first << 5) | (1u << 4) | 0u; // show_frame, version 0, key frame
        f.push_back(static_cast<std::uint8_t>(tag));
        f.push_back(static_cast<std::uint8_t>(tag >> 8));
        f.push_back(static_cast<std::uint8_t>(tag >> 16));
        f.insert(f.end(), {0x9D, 0x01, 0x2A});
        f.push_back(static_cast<std::uint8_t>(src_.w));
        f.push_back(static_cast<std::uint8_t>(src_.w >> 8));
        f.push_back(static_cast<std::uint8_t>(src_.h));
        f.push_back(static_cast<std::uint8_t>(src_.h >> 8));
        f.insert(f.end(), h.out.begin(), h.out.end());
        for (int k = 0; k + 1 < parts; ++k) { // the sizes of all but the last partition
            const auto n = static_cast<std::uint32_t>(tok[static_cast<std::size_t>(k)].out.size());
            f.insert(f.end(), {static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n >> 16)});
        }
        for (const BoolEncoder& t : tok)
            f.insert(f.end(), t.out.begin(), t.out.end());
        return f;
    }

    static void writeTree(BoolEncoder& e, const int* tree, const std::uint8_t* probs, int value) {
        // depth-first search for the path to -value
        int path[16], depth = 0;
        auto find = [&](auto&& self, int node, int d) -> bool {
            for (int bit = 0; bit < 2; ++bit) {
                const int next = tree[node + bit];
                path[d] = node * 2 + bit;
                if (next == -value || (next > 0 && self(self, next, d + 1))) {
                    if (next == -value)
                        depth = d + 1;
                    return true;
                }
            }
            return false;
        };
        find(find, 0, 0);
        for (int k = 0; k < depth; ++k)
            e.put(path[k] & 1, probs[(path[k] >> 1) >> 1]);
    }

    Planes src_, rec_;
    Quant q_{};
    int qIndex_ = 0;
    double lambda_ = 1;
    // segments
    bool useSeg_ = false;
    int segQ_[4] = {};
    Quant segQuant_[4] = {};
    double segLambda_[4] = {};
    std::vector<std::uint8_t> mbSeg_;
    mutable int tokenRow_ = 0; // the macroblock row walkTokens is in (token partitions)
    int filterLevel_ = 0;
    std::vector<MbResult> results_;
};

void appendLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int k = 0; k < 4; ++k)
        out.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
}

void appendChunk(std::vector<std::uint8_t>& out, const char* tag, const std::vector<std::uint8_t>& data) {
    out.insert(out.end(), tag, tag + 4);
    appendLe32(out, static_cast<std::uint32_t>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
    if (data.size() & 1)
        out.push_back(0);
}

} // namespace

std::vector<std::uint8_t> encodeWebpLossy(const Image& image, int quality) {
    const int w = image.width(), h = image.height();
    bool alpha = false;
    for (int y = 0; y < h && !alpha; ++y)
        for (int x = 0; x < w && !alpha; ++x)
            alpha = image.scanLine(y)[x * 4 + 3] != 255;
    const std::vector<std::uint8_t> vp8 = Encoder(image, quality).encode();

    std::vector<std::uint8_t> out = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
    if (alpha) {
        // VP8X with the alpha flag, then ALPH (lossless: a VP8L image stream of the alpha in green, without its header)
        std::vector<std::uint8_t> x(10, 0);
        x[0] = 0x10;
        const std::uint32_t cw = static_cast<std::uint32_t>(w - 1), ch = static_cast<std::uint32_t>(h - 1);
        x[4] = static_cast<std::uint8_t>(cw);
        x[5] = static_cast<std::uint8_t>(cw >> 8);
        x[6] = static_cast<std::uint8_t>(cw >> 16);
        x[7] = static_cast<std::uint8_t>(ch);
        x[8] = static_cast<std::uint8_t>(ch >> 8);
        x[9] = static_cast<std::uint8_t>(ch >> 16);
        appendChunk(out, "VP8X", x);
        Image a(w, h);
        for (int y = 0; y < h; ++y)
            for (int xx = 0; xx < w; ++xx) {
                std::uint8_t* d = a.scanLine(y) + static_cast<std::size_t>(xx) * 4u;
                d[1] = image.scanLine(y)[xx * 4 + 3];
                d[3] = 255;
            }
        const std::vector<std::uint8_t> ll = encodeWebpLossless(a, 4);
        // RIFF(12) + "VP8L"(4) + size(4) + VP8L header (5 bytes: signature, 14+14+1+3 bits)
        std::vector<std::uint8_t> alph = {1}; // compression 1 = lossless, no filtering, no pre-processing
        const std::uint32_t llSize = readLe32(ll.data() + 16);
        alph.insert(alph.end(), ll.begin() + 25, ll.begin() + 20 + static_cast<std::ptrdiff_t>(llSize));
        appendChunk(out, "ALPH", alph);
    }
    appendChunk(out, "VP8 ", vp8);
    const std::uint32_t riff = static_cast<std::uint32_t>(out.size() - 8);
    for (int k = 0; k < 4; ++k)
        out[4 + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(riff >> (8 * k));
    return out;
}

} // namespace lmb::detail
