// Own WebP lossy (VP8 key frame) decoder, following RFC 6386: boolean
// decoder, frame header (segments, quantizers, loop filter), coefficient
// tokens, inverse WHT/DCT, 16x16 / 4x4 / chroma intra prediction, simple and
// normal loop filter. Output conversion matches libwebp (fixed-point
// YUV->RGB with "fancy" chroma upsampling), so results equal libwebp's.
// The large probability/quantizer tables in vp8_tables.inc were extracted
// from the RFC text.

#include <algorithm>
#include <array>
#include <cstring>

#include "codecs/vp8_common.h"
#include "codecs/webp.h"

namespace lmb::detail {

namespace {

using namespace vp8;

class BoolDecoder {
public:
    void init(const std::uint8_t* d, std::size_t n) {
        p_ = d;
        end_ = d + n;
        value_ = (next() << 8) | next();
        range_ = 255;
        count_ = 0;
    }
    int read(int prob) {
        const std::uint32_t split = 1 + (((range_ - 1) * static_cast<std::uint32_t>(prob)) >> 8);
        const std::uint32_t big = split << 8;
        int bit;
        if (value_ >= big) {
            range_ -= split;
            value_ -= big;
            bit = 1;
        } else {
            range_ = split;
            bit = 0;
        }
        while (range_ < 128) {
            value_ <<= 1;
            range_ <<= 1;
            if (++count_ == 8) {
                count_ = 0;
                value_ |= next();
            }
        }
        return bit;
    }
    std::uint32_t literal(int bits) {
        std::uint32_t v = 0;
        while (bits-- > 0)
            v = (v << 1) | static_cast<std::uint32_t>(read(128));
        return v;
    }
    int signedValue(int bits) {
        const int v = static_cast<int>(literal(bits));
        return read(128) ? -v : v;
    }
    bool exhausted() const { return over_ > 32; }

private:
    std::uint32_t next() {
        if (p_ < end_)
            return *p_++;
        ++over_;
        return 0;
    }
    const std::uint8_t* p_ = nullptr;
    const std::uint8_t* end_ = nullptr;
    std::uint32_t value_ = 0, range_ = 0;
    int count_ = 0;
    int over_ = 0;
};

struct Segment {
    int y1dc, y1ac, y2dc, y2ac, uvdc, uvac;
};

struct Frame {
    int width = 0, height = 0, mbw = 0, mbh = 0;
    // planes padded to whole macroblocks
    std::vector<std::uint8_t> y, u, v;
    int ys = 0, uvs = 0; // strides
};

class Decoder {
public:
    explicit Decoder(std::string& error) : error_(error) {}

    bool decode(const std::uint8_t* d, std::size_t n, std::vector<std::uint32_t>& argb, int& w, int& h) {
        if (n < 10)
            return fail("truncated VP8 header");
        const std::uint32_t tag = d[0] | (d[1] << 8) | (d[2] << 16);
        const bool keyFrame = !(tag & 1);
        const std::size_t firstSize = tag >> 5;
        if (!keyFrame)
            return fail("not a VP8 key frame");
        if (d[3] != 0x9D || d[4] != 0x01 || d[5] != 0x2A)
            return fail("missing VP8 start code");
        f_.width = (d[6] | (d[7] << 8)) & 0x3FFF;
        f_.height = (d[8] | (d[9] << 8)) & 0x3FFF;
        if (f_.width == 0 || f_.height == 0)
            return fail("invalid VP8 size");
        f_.mbw = (f_.width + 15) / 16;
        f_.mbh = (f_.height + 15) / 16;
        if (10 + firstSize > n)
            return fail("truncated VP8 partition");
        br_.init(d + 10, firstSize);
        if (!readHeader())
            return false;
        if (!setupPartitions(d + 10 + firstSize, n - 10 - firstSize))
            return false;
        if (!decodeMacroblocks())
            return false;
        loopFilter();
        toArgb(argb);
        w = f_.width;
        h = f_.height;
        return true;
    }

private:
    bool fail(const char* msg) {
        error_ = std::string("webp: ") + msg;
        return false;
    }

    // ---- frame header (RFC 6386 sections 9.2 - 9.11) ----
    bool readHeader() {
        br_.literal(1); // color space
        br_.literal(1); // clamping type (always clamped here)
        segmentation_ = br_.read(128) != 0;
        if (segmentation_) {
            updateMap_ = br_.read(128) != 0;
            const bool updateData = br_.read(128) != 0;
            if (updateData) {
                absolute_ = br_.read(128) != 0;
                for (int& q : segQuant_)
                    q = br_.read(128) ? br_.signedValue(7) : 0;
                for (int& lf : segFilter_)
                    lf = br_.read(128) ? br_.signedValue(6) : 0;
            }
            if (updateMap_)
                for (int& p : segProbs_)
                    p = br_.read(128) ? static_cast<int>(br_.literal(8)) : 255;
        }
        simpleFilter_ = br_.read(128) != 0;
        filterLevel_ = static_cast<int>(br_.literal(6));
        sharpness_ = static_cast<int>(br_.literal(3));
        useLfDelta_ = br_.read(128) != 0;
        if (useLfDelta_ && br_.read(128)) { // update
            for (int& r : refDelta_)
                if (br_.read(128))
                    r = br_.signedValue(6);
            for (int& m : modeDelta_)
                if (br_.read(128))
                    m = br_.signedValue(6);
        }
        numPartitions_ = 1 << br_.literal(2);
        const int baseQ = static_cast<int>(br_.literal(7));
        auto delta = [&] { return br_.read(128) ? br_.signedValue(4) : 0; };
        const int dy1dc = delta(), dy2dc = delta(), dy2ac = delta(), duvdc = delta(), duvac = delta();
        for (int s = 0; s < 4; ++s) {
            int q = baseQ;
            if (segmentation_)
                q = absolute_ ? segQuant_[static_cast<std::size_t>(s)] : baseQ + segQuant_[static_cast<std::size_t>(s)];
            auto dc = [](int i) { return static_cast<int>(kDcQLookup[std::clamp(i, 0, 127)]); };
            auto ac = [](int i) { return static_cast<int>(kAcQLookup[std::clamp(i, 0, 127)]); };
            Segment& seg = seg_[static_cast<std::size_t>(s)];
            seg.y1dc = dc(q + dy1dc);
            seg.y1ac = ac(q);
            seg.y2dc = dc(q + dy2dc) * 2;
            seg.y2ac = std::max(8, ac(q + dy2ac) * 155 / 100);
            seg.uvdc = std::min(132, dc(q + duvdc));
            seg.uvac = ac(q + duvac);
        }
        br_.literal(1); // refresh entropy probs (no effect for a single frame)
        std::memcpy(coeffProbs_, kDefaultCoeffProbs, sizeof coeffProbs_);
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 8; ++j)
                for (int k = 0; k < 3; ++k)
                    for (int l = 0; l < 11; ++l)
                        if (br_.read(kCoeffUpdateProbs[i][j][k][l]))
                            coeffProbs_[i][j][k][l] = static_cast<std::uint8_t>(br_.literal(8));
        useSkip_ = br_.read(128) != 0;
        skipProb_ = useSkip_ ? static_cast<int>(br_.literal(8)) : 0;
        return !br_.exhausted() || fail("truncated VP8 header");
    }

    bool setupPartitions(const std::uint8_t* d, std::size_t n) {
        const std::size_t sizesBytes = 3u * static_cast<std::size_t>(numPartitions_ - 1);
        if (n < sizesBytes)
            return fail("truncated VP8 partitions");
        std::size_t pos = sizesBytes;
        for (int p = 0; p < numPartitions_; ++p) {
            std::size_t size = n - std::min(pos, n);
            if (p < numPartitions_ - 1) {
                const std::uint8_t* s = d + 3 * p;
                size = std::min<std::size_t>(s[0] | (s[1] << 8) | (s[2] << 16), n - std::min(pos, n));
            }
            parts_[static_cast<std::size_t>(p)].init(d + std::min(pos, n), size);
            pos += size;
        }
        return true;
    }

    int treeRead(const int* tree, const std::uint8_t* probs) {
        int i = 0;
        while ((i = tree[i + br_.read(probs[i >> 1])]) > 0) {
        }
        return -i;
    }

    // ---- tokens (RFC 6386 section 13; structure as in libwebp GetCoeffs) ----
    int readCoeffs(BoolDecoder& b, int type, int ctx, int dcq, int acq, int first, std::int16_t* out) {
        const std::uint8_t* p = coeffProbs_[type][kBands[static_cast<std::size_t>(first)]][ctx];
        int n = first;
        if (!b.read(p[0]))
            return n; // EOB right away
        for (;;) {
            while (!b.read(p[1])) { // DCT_0
                if (++n == 16)
                    return 16;
                p = coeffProbs_[type][kBands[static_cast<std::size_t>(n)]][0];
            }
            int v;
            int nextCtx;
            if (!b.read(p[2])) {
                v = 1;
                nextCtx = 1;
            } else {
                if (!b.read(p[3])) {
                    v = !b.read(p[4]) ? 2 : 3 + b.read(p[5]);
                } else if (!b.read(p[6])) {
                    v = !b.read(p[7]) ? 5 + b.read(159) : 7 + 2 * b.read(165) + b.read(145);
                } else {
                    const int b1 = b.read(p[8]);
                    const int b0 = b.read(p[9 + b1]);
                    const int cat = 2 * b1 + b0;
                    int extra = 0;
                    for (const std::uint8_t* t = kCatProbs[cat]; *t; ++t)
                        extra = 2 * extra + b.read(*t);
                    v = kCatBase[cat] + extra;
                }
                nextCtx = 2;
            }
            if (b.read(128))
                v = -v;
            out[kZigzag[static_cast<std::size_t>(n)]] = static_cast<std::int16_t>(v * (n > 0 ? acq : dcq));
            if (++n == 16 || b.exhausted())
                return 16;
            p = coeffProbs_[type][kBands[static_cast<std::size_t>(n)]][nextCtx];
            if (!b.read(p[0]))
                return n; // EOB
        }
    }

    // ---- macroblocks ----
    bool decodeMacroblocks() {
        f_.ys = f_.mbw * 16;
        f_.uvs = f_.mbw * 8;
        f_.y.assign(static_cast<std::size_t>(f_.ys) * static_cast<std::size_t>(f_.mbh) * 16u, 0);
        f_.u.assign(static_cast<std::size_t>(f_.uvs) * static_cast<std::size_t>(f_.mbh) * 8u, 0);
        f_.v.assign(f_.u.size(), 0);
        mbInfo_.assign(static_cast<std::size_t>(f_.mbw) * static_cast<std::size_t>(f_.mbh), {});

        // non-zero contexts: per column above (4 Y + 2 U + 2 V + 1 Y2), and left (per row)
        std::vector<std::array<std::uint8_t, 9>> topNz(static_cast<std::size_t>(f_.mbw));
        std::vector<std::array<std::uint8_t, 4>> topModes(static_cast<std::size_t>(f_.mbw)); // bottom sub-block modes

        for (int mby = 0; mby < f_.mbh; ++mby) {
            BoolDecoder& tokens = parts_[static_cast<std::size_t>(mby & (numPartitions_ - 1))];
            std::array<std::uint8_t, 9> leftNz{};
            std::array<std::uint8_t, 4> leftModes{B_DC, B_DC, B_DC, B_DC};
            for (int mbx = 0; mbx < f_.mbw; ++mbx) {
                if (br_.exhausted() || tokens.exhausted())
                    return fail("truncated VP8 data");
                MbInfo& mi = mbInfo_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(f_.mbw) + static_cast<std::size_t>(mbx)];
                // ---- modes (first partition) ----
                int segment = 0;
                if (segmentation_ && updateMap_)
                    segment = br_.read(segProbs_[0]) ? 2 + br_.read(segProbs_[2]) : br_.read(segProbs_[1]);
                mi.segment = segment;
                const bool skip = useSkip_ ? br_.read(skipProb_) != 0 : false;
                const int ymode = treeRead(kYmodeTree, kYmodeProbs);
                int bmodes[16];
                std::array<std::uint8_t, 4>& above = topModes[static_cast<std::size_t>(mbx)];
                if (mby == 0)
                    above = {B_DC, B_DC, B_DC, B_DC};
                if (ymode == B_PRED) {
                    for (int i = 0; i < 16; ++i) {
                        const int a = i < 4 ? above[static_cast<std::size_t>(i)] : bmodes[i - 4];
                        const int l = (i & 3) == 0 ? leftModes[static_cast<std::size_t>(i >> 2)] : bmodes[i - 1];
                        bmodes[i] = treeRead(kBmodeTree, kKfBmodeProbs[a][l]);
                    }
                } else {
                    const int implied = ymode == DC_PRED ? B_DC : ymode == V_PRED ? B_VE : ymode == H_PRED ? B_HE : B_TM;
                    std::fill(bmodes, bmodes + 16, implied);
                }
                for (int i = 0; i < 4; ++i) {
                    above[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(bmodes[12 + i]);
                    leftModes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(bmodes[4 * i + 3]);
                }
                const int uvmode = treeRead(kUvTree, kUvProbs);
                mi.bpred = ymode == B_PRED;

                // ---- coefficients (token partition) ----
                std::int16_t coeffs[25][16] = {};
                std::array<std::uint8_t, 9>& tnz = topNz[static_cast<std::size_t>(mbx)];
                if (mby == 0)
                    tnz = {};
                const Segment& q = seg_[static_cast<std::size_t>(segment)];
                bool anyNz = false;
                if (!skip) {
                    int firstY = 0;
                    int ytype = 3;
                    if (ymode != B_PRED) { // Y2 block with the DCs
                        std::int16_t y2[16] = {};
                        const int ctx = tnz[8] + leftNz[8];
                        const int nz = readCoeffs(tokens, 1, ctx, q.y2dc, q.y2ac, 0, y2);
                        tnz[8] = leftNz[8] = nz > 0;
                        std::int16_t dcs[16];
                        inverseWht(y2, dcs);
                        for (int i = 0; i < 16; ++i)
                            coeffs[i][0] = dcs[i];
                        firstY = 1;
                        ytype = 0;
                    }
                    for (int by = 0; by < 4; ++by)
                        for (int bx = 0; bx < 4; ++bx) {
                            const int ctx = tnz[static_cast<std::size_t>(bx)] + leftNz[static_cast<std::size_t>(by)];
                            std::int16_t* blk = coeffs[by * 4 + bx];
                            const int nz = readCoeffs(tokens, ytype, ctx, q.y1dc, q.y1ac, firstY, blk);
                            tnz[static_cast<std::size_t>(bx)] = leftNz[static_cast<std::size_t>(by)] = nz > firstY;
                            anyNz = anyNz || nz > 1 || blk[0] != 0; // like libwebp's NzCodeBits (DC may come from Y2)
                        }
                    for (int c = 0; c < 2; ++c) // U then V
                        for (int by = 0; by < 2; ++by)
                            for (int bx = 0; bx < 2; ++bx) {
                                const std::size_t ti = static_cast<std::size_t>(4 + c * 2 + bx), li = static_cast<std::size_t>(4 + c * 2 + by);
                                const int ctx = tnz[ti] + leftNz[li];
                                std::int16_t* blk = coeffs[16 + c * 4 + by * 2 + bx];
                                const int nz = readCoeffs(tokens, 2, ctx, q.uvdc, q.uvac, 0, blk);
                                tnz[ti] = leftNz[li] = nz > 0;
                                anyNz = anyNz || nz > 1 || blk[0] != 0;
                            }
                } else {
                    // skipped: contexts are reset (except Y2 for B_PRED macroblocks)
                    for (int i = 0; i < 8; ++i)
                        tnz[static_cast<std::size_t>(i)] = leftNz[static_cast<std::size_t>(i)] = 0;
                    if (ymode != B_PRED)
                        tnz[8] = leftNz[8] = 0;
                }
                mi.innerFilter = mi.bpred || anyNz;

                // ---- reconstruction ----
                const int x0 = mbx * 16, y0 = mby * 16;
                std::uint8_t* ydst = &f_.y[static_cast<std::size_t>(y0) * static_cast<std::size_t>(f_.ys) + static_cast<std::size_t>(x0)];
                if (ymode == B_PRED) {
                    Edges e;
                    makeEdges(f_.y.data(), f_.ys, x0, y0, 16, mbx, mby, f_.mbw, e, true);
                    for (int i = 0; i < 16; ++i) {
                        std::uint8_t top[9];
                        std::uint8_t left[4];
                        subblockNeighbours(e, ydst, f_.ys, i & 3, i >> 2, top, left);
                        std::uint8_t* d = ydst + (i >> 2) * 4 * f_.ys + (i & 3) * 4;
                        predict4(bmodes[i], top + 1, left, d, f_.ys);
                        inverseDctAdd(coeffs[i], d, f_.ys);
                    }
                } else {
                    Edges e;
                    makeEdges(f_.y.data(), f_.ys, x0, y0, 16, mbx, mby, f_.mbw, e, false);
                    predictBlock(ymode, e, 16, ydst, f_.ys);
                    for (int i = 0; i < 16; ++i)
                        inverseDctAdd(coeffs[i], ydst + (i >> 2) * 4 * f_.ys + (i & 3) * 4, f_.ys);
                }
                for (int c = 0; c < 2; ++c) {
                    std::vector<std::uint8_t>& plane = c == 0 ? f_.u : f_.v;
                    Edges e;
                    makeEdges(plane.data(), f_.uvs, mbx * 8, mby * 8, 8, mbx, mby, f_.mbw, e, false);
                    std::uint8_t* d = &plane[static_cast<std::size_t>(mby * 8) * static_cast<std::size_t>(f_.uvs) + static_cast<std::size_t>(mbx * 8)];
                    predictBlock(uvmode, e, 8, d, f_.uvs);
                    for (int i = 0; i < 4; ++i)
                        inverseDctAdd(coeffs[16 + c * 4 + i], d + (i >> 1) * 4 * f_.uvs + (i & 1) * 4, f_.uvs);
                }
            }
        }
        return true;
    }

    void loopFilter() {
        if (filterLevel_ == 0) // libwebp: no filtering at all when the frame level is 0
            return;
        for (int mby = 0; mby < f_.mbh; ++mby)
            for (int mbx = 0; mbx < f_.mbw; ++mbx) {
                const MbInfo& mi = mbInfo_[static_cast<std::size_t>(mby) * static_cast<std::size_t>(f_.mbw) + static_cast<std::size_t>(mbx)];
                int level = filterLevel_;
                if (segmentation_)
                    level = absolute_ ? segFilter_[static_cast<std::size_t>(mi.segment)] : level + segFilter_[static_cast<std::size_t>(mi.segment)];
                if (useLfDelta_) {
                    level += refDelta_[0];
                    if (mi.bpred)
                        level += modeDelta_[0];
                }
                level = std::clamp(level, 0, 63); // clamped once, after the deltas
                if (level == 0)
                    continue;
                filterMacroblock(f_.y.data(), f_.u.data(), f_.v.data(), f_.ys, f_.uvs, mbx, mby, level, sharpness_, simpleFilter_, mi.innerFilter);
            }
    }

    // ---- YUV -> ARGB like libwebp (fixed point, "fancy" upsampling) ----
    static int multHi(int v, int c) { return (v * c) >> 8; }
    static int clip8(int v) { return (v & ~16383) == 0 ? v >> 6 : (v < 0 ? 0 : 255); }
    static std::uint32_t yuvToArgb(int y, int u, int v) {
        const int r = clip8(multHi(y, 19077) + multHi(v, 26149) - 14234);
        const int g = clip8(multHi(y, 19077) - multHi(u, 6419) - multHi(v, 13320) + 8708);
        const int b = clip8(multHi(y, 19077) + multHi(u, 33050) - 17685);
        return 0xFF000000u | (static_cast<std::uint32_t>(r) << 16) | (static_cast<std::uint32_t>(g) << 8) | static_cast<std::uint32_t>(b);
    }

    // One or two luma rows with the chroma rows around them (libwebp UpsampleRgbLinePair).
    void upsamplePair(const std::uint8_t* topY, const std::uint8_t* botY, const std::uint8_t* topU, const std::uint8_t* topV,
                      const std::uint8_t* curU, const std::uint8_t* curV, std::uint32_t* topDst, std::uint32_t* botDst, int len) const {
        auto load = [](std::uint8_t a, std::uint8_t b) { return std::uint32_t{a} | (std::uint32_t{b} << 16); };
        const int lastPair = (len - 1) >> 1;
        std::uint32_t tl = load(topU[0], topV[0]);
        std::uint32_t l = load(curU[0], curV[0]);
        {
            const std::uint32_t uv0 = (3 * tl + l + 0x00020002u) >> 2;
            topDst[0] = yuvToArgb(topY[0], static_cast<int>(uv0 & 0xFF), static_cast<int>((uv0 >> 16) & 0xFF));
        }
        if (botY) {
            const std::uint32_t uv0 = (3 * l + tl + 0x00020002u) >> 2;
            botDst[0] = yuvToArgb(botY[0], static_cast<int>(uv0 & 0xFF), static_cast<int>((uv0 >> 16) & 0xFF));
        }
        for (int x = 1; x <= lastPair; ++x) {
            const std::uint32_t t = load(topU[x], topV[x]);
            const std::uint32_t uv = load(curU[x], curV[x]);
            const std::uint32_t avg = tl + t + l + uv + 0x00080008u;
            const std::uint32_t diag12 = (avg + 2 * (t + l)) >> 3;
            const std::uint32_t diag03 = (avg + 2 * (tl + uv)) >> 3;
            {
                const std::uint32_t uv0 = (diag12 + tl) >> 1, uv1 = (diag03 + t) >> 1;
                topDst[2 * x - 1] = yuvToArgb(topY[2 * x - 1], static_cast<int>(uv0 & 0xFF), static_cast<int>((uv0 >> 16) & 0xFF));
                topDst[2 * x] = yuvToArgb(topY[2 * x], static_cast<int>(uv1 & 0xFF), static_cast<int>((uv1 >> 16) & 0xFF));
            }
            if (botY) {
                const std::uint32_t uv0 = (diag03 + l) >> 1, uv1 = (diag12 + uv) >> 1;
                botDst[2 * x - 1] = yuvToArgb(botY[2 * x - 1], static_cast<int>(uv0 & 0xFF), static_cast<int>((uv0 >> 16) & 0xFF));
                botDst[2 * x] = yuvToArgb(botY[2 * x], static_cast<int>(uv1 & 0xFF), static_cast<int>((uv1 >> 16) & 0xFF));
            }
            tl = t;
            l = uv;
        }
        if (!(len & 1)) {
            {
                const std::uint32_t uv0 = (3 * tl + l + 0x00020002u) >> 2;
                topDst[len - 1] = yuvToArgb(topY[len - 1], static_cast<int>(uv0 & 0xFF), static_cast<int>((uv0 >> 16) & 0xFF));
            }
            if (botY) {
                const std::uint32_t uv0 = (3 * l + tl + 0x00020002u) >> 2;
                botDst[len - 1] = yuvToArgb(botY[len - 1], static_cast<int>(uv0 & 0xFF), static_cast<int>((uv0 >> 16) & 0xFF));
            }
        }
    }

    void toArgb(std::vector<std::uint32_t>& argb) const {
        const int W = f_.width, H = f_.height;
        argb.assign(static_cast<std::size_t>(W) * static_cast<std::size_t>(H), 0);
        auto yRow = [&](int y) { return &f_.y[static_cast<std::size_t>(y) * static_cast<std::size_t>(f_.ys)]; };
        auto uRow = [&](int y) { return &f_.u[static_cast<std::size_t>(y) * static_cast<std::size_t>(f_.uvs)]; };
        auto vRow = [&](int y) { return &f_.v[static_cast<std::size_t>(y) * static_cast<std::size_t>(f_.uvs)]; };
        auto dst = [&](int y) { return &argb[static_cast<std::size_t>(y) * static_cast<std::size_t>(W)]; };
        // first row alone, then pairs (2k-1, 2k) between chroma rows k-1 and k
        upsamplePair(yRow(0), nullptr, uRow(0), vRow(0), uRow(0), vRow(0), dst(0), nullptr, W);
        int k = 1;
        for (; 2 * k < H; ++k)
            upsamplePair(yRow(2 * k - 1), yRow(2 * k), uRow(k - 1), vRow(k - 1), uRow(k), vRow(k), dst(2 * k - 1), dst(2 * k), W);
        if (!(H & 1) && H > 1) // last row of an even-height image
            upsamplePair(yRow(H - 1), nullptr, uRow(H / 2 - 1), vRow(H / 2 - 1), uRow(H / 2 - 1), vRow(H / 2 - 1), dst(H - 1), nullptr, W);
    }

    struct MbInfo {
        int segment = 0;
        bool bpred = false;
        bool innerFilter = false;
    };

    std::string& error_;
    Frame f_;
    BoolDecoder br_;
    std::array<BoolDecoder, 8> parts_{};
    int numPartitions_ = 1;
    bool segmentation_ = false, updateMap_ = false, absolute_ = false;
    std::array<int, 4> segQuant_{}, segFilter_{};
    std::array<int, 3> segProbs_{255, 255, 255};
    bool simpleFilter_ = false;
    int filterLevel_ = 0, sharpness_ = 0;
    bool useLfDelta_ = false;
    std::array<int, 4> refDelta_{}, modeDelta_{};
    std::array<Segment, 4> seg_{};
    std::uint8_t coeffProbs_[4][8][3][11] = {};
    bool useSkip_ = false;
    int skipProb_ = 0;
    std::vector<MbInfo> mbInfo_;
};

} // namespace

bool decodeVp8(const std::uint8_t* data, std::size_t size, std::vector<std::uint32_t>& argb, int& width, int& height,
               std::string& error) {
    Decoder d(error);
    return d.decode(data, size, argb, width, height);
}

} // namespace lmb::detail
