// Own JPEG decoder (no third-party code):
// - baseline, extended sequential (SOF1) and progressive (SOF2), Huffman
// - arithmetic coding (SOF9 sequential, SOF10 progressive; ITU-T T.81 Annex D/F/G)
// - 8 and 12 bit samples (12 bit is scaled to the 8-bit Image)
// - lossless JPEG (SOF3 Huffman, SOF11 arithmetic: predictors 1-7, point transform, 2-16 bit)
// - hierarchical JPEG (DHP, EXP, differential frames SOF5-7 and SOF13-15; ITU-T T.81 Annex J)
// - gray, YCbCr, RGB, CMYK and YCCK (Adobe APP14)
// - any sampling factors; 2x1 and 2x2 chroma use libjpeg's "fancy"
//   (triangle) upsampling, so results match libjpeg/PIL closely
// - restart intervals, EXIF orientation (applied to the result), the ICC
//   profile (APP2 chunks) is attached to the image
// Damaged or truncated entropy data stops decoding of that scan; what was
// decoded so far is kept (like libjpeg, which shows partial images).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "deep_image.h"

namespace lmb::detail {

namespace {

#include "codecs/jpeg_arith_table.inc"

constexpr std::size_t sz(int v) { return static_cast<std::size_t>(v); }

// Zigzag position -> natural (row-major) index.
constexpr std::array<std::uint8_t, 64> kNatural = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct Huffman {
    std::array<std::uint8_t, 512> fastLen{};
    std::array<std::uint8_t, 512> fastSym{};
    std::array<std::int32_t, 17> maxCode{};
    std::array<std::int32_t, 17> minCode{};
    std::array<std::int32_t, 17> valPtr{};
    std::array<std::uint8_t, 256> values{};
    int count = 0;
    bool present = false;

    bool build(const std::uint8_t* counts, const std::uint8_t* symbols, int total) {
        if (total > 256)
            return false;
        std::memcpy(values.data(), symbols, sz(total));
        count = total;
        fastLen.fill(0);
        int code = 0;
        int k = 0;
        for (int len = 1; len <= 16; ++len) {
            const int n = counts[len - 1];
            valPtr[sz(len)] = k;
            minCode[sz(len)] = code;
            for (int i = 0; i < n; ++i, ++code, ++k) {
                if (code >= (1 << len))
                    return false; // over-subscribed (checked before the fast table is written)
                if (len <= 9) {
                    const int shift = 9 - len;
                    for (int j = 0; j < (1 << shift); ++j) {
                        const auto idx = sz((code << shift) | j);
                        fastLen[idx] = static_cast<std::uint8_t>(len);
                        fastSym[idx] = values[sz(k)];
                    }
                }
            }
            maxCode[sz(len)] = n ? code - 1 : -1;
            if (code > (1 << len))
                return false; // over-subscribed
            code <<= 1;
        }
        present = true;
        return true;
    }
};

// Skips from p to just after the next RSTn marker (stops in front of any other marker).
const std::uint8_t* skipRestartMarker(const std::uint8_t* p, const std::uint8_t* end) {
    while (p + 1 < end) {
        if (p[0] == 0xFF) {
            if (p[1] >= 0xD0 && p[1] <= 0xD7)
                return p + 2;
            if (p[1] != 0x00 && p[1] != 0xFF)
                return p; // some other marker: let the caller see it
        }
        ++p;
    }
    return p;
}

// MSB-first bit reader over entropy-coded data: removes stuffed 0x00 after
// 0xFF and stops (feeding zero bits) at the next marker.
class BitReader {
public:
    BitReader(const std::uint8_t* p, const std::uint8_t* end) : p_(p), end_(end) {}

    std::uint32_t peek(int n) {
        if (count_ < n)
            fill();
        return buf_ >> (32 - n);
    }
    void consume(int n) {
        buf_ <<= n;
        count_ -= n;
    }
    std::uint32_t bits(int n) {
        if (n == 0)
            return 0;
        const std::uint32_t v = peek(n);
        consume(n);
        return v;
    }
    int receiveExtend(int s) {
        if (s == 0)
            return 0;
        const int v = static_cast<int>(bits(s));
        return v < (1 << (s - 1)) ? v - (1 << s) + 1 : v;
    }
    // Far past the end of the data: the stream is broken.
    bool exhausted() const { return padded_ > 32; }

    // At a restart interval boundary: drop leftover bits, skip the RSTn marker.
    void restart() {
        buf_ = 0;
        count_ = 0;
        marker_ = false;
        padded_ = 0;
        p_ = skipRestartMarker(p_, end_);
    }
    const std::uint8_t* position() const { return p_; }

private:
    void fill() {
        while (count_ <= 24) {
            std::uint32_t b = 0;
            if (!marker_ && p_ < end_) {
                b = *p_;
                if (b == 0xFF) {
                    const std::uint8_t* q = p_ + 1;
                    while (q < end_ && *q == 0xFF)
                        ++q;
                    if (q < end_ && *q == 0x00) {
                        p_ = q + 1;
                    } else {
                        marker_ = true; // leave p_ on the marker
                        b = 0;
                        ++padded_;
                    }
                } else {
                    ++p_;
                }
            } else {
                ++padded_;
            }
            buf_ |= b << (24 - count_);
            count_ += 8;
        }
    }

    const std::uint8_t* p_;
    const std::uint8_t* end_;
    std::uint32_t buf_ = 0;
    int count_ = 0;
    bool marker_ = false;
    int padded_ = 0;
};

int decodeHuffman(BitReader& br, const Huffman& h) {
    const std::uint32_t look = br.peek(9);
    if (const int len = h.fastLen[look]) {
        br.consume(len);
        return h.fastSym[look];
    }
    for (int len = 10; len <= 16; ++len) {
        const auto code = static_cast<std::int32_t>(br.peek(len));
        if (code <= h.maxCode[sz(len)]) {
            const int idx = h.valPtr[sz(len)] + code - h.minCode[sz(len)];
            if (idx < 0 || idx >= h.count)
                return -1;
            br.consume(len);
            return h.values[sz(idx)];
        }
    }
    return -1;
}

// The QM arithmetic decoder (T.81 D.2) over entropy-coded data. A marker ends
// the data: from then on zero bytes are fed (that is legal in arithmetic coding).
class ArithReader {
public:
    ArithReader(const std::uint8_t* p, const std::uint8_t* end) : p_(p), end_(end) {}

    int decode(std::uint8_t& st) {
        while (a_ < 0x8000) { // renormalization and byte input (D.2.6)
            if (--ct_ < 0) {
                c_ = (c_ << 8) | nextByte();
                if ((ct_ += 8) < 0 && ++ct_ == 0)
                    a_ = 0x8000; // got the 2 initial bytes: A becomes 0x10000 below
            }
            a_ <<= 1;
        }
        const int sv = st;
        std::uint32_t qe = kArithStates[sv & 0x7F];
        const auto nl = static_cast<std::uint8_t>(qe & 0xFF); // next index after an LPS (+ switch bit)
        qe >>= 8;
        const auto nm = static_cast<std::uint8_t>(qe & 0xFF); // next index after an MPS
        qe >>= 8;
        const std::int64_t q = qe;
        a_ -= q;
        const std::int64_t temp = a_ << ct_;
        int bit = sv >> 7;
        if (c_ >= temp) {
            c_ -= temp;
            if (a_ < q) { // conditional exchange: the MPS after all
                a_ = q;
                st = static_cast<std::uint8_t>((sv & 0x80) ^ nm);
            } else {
                a_ = q;
                st = static_cast<std::uint8_t>((sv & 0x80) ^ nl);
                bit ^= 1;
            }
        } else if (a_ < 0x8000) {
            if (a_ < q) {
                st = static_cast<std::uint8_t>((sv & 0x80) ^ nl);
                bit ^= 1;
            } else {
                st = static_cast<std::uint8_t>((sv & 0x80) ^ nm);
            }
        }
        return bit;
    }

    // Restart interval boundary: skip the RSTn marker, start over.
    void restart() {
        p_ = skipRestartMarker(p_, end_);
        marker_ = false;
        c_ = 0;
        a_ = 0;
        ct_ = -16;
    }
    const std::uint8_t* position() const { return p_; }

private:
    std::int64_t nextByte() {
        if (marker_ || p_ >= end_)
            return 0;
        const std::uint8_t b = *p_;
        if (b != 0xFF) {
            ++p_;
            return b;
        }
        const std::uint8_t* q = p_ + 1;
        while (q < end_ && *q == 0xFF)
            ++q;
        if (q < end_ && *q == 0x00) {
            p_ = q + 1;
            return 0xFF;
        }
        marker_ = true; // leave p_ on the marker
        p_ = q - 1;
        return 0;
    }

    const std::uint8_t* p_;
    const std::uint8_t* end_;
    std::int64_t c_ = 0;
    std::int64_t a_ = 0;
    int ct_ = -16; // forces reading 2 bytes first
    bool marker_ = false;
};

struct Component {
    int id = 0;
    int h = 1, v = 1;     // sampling factors
    int tq = 0;           // quantization table
    int dcTable = 0, acTable = 0;
    int blocksW = 0, blocksH = 0; // allocated (whole MCUs); lossless: samples
    int width = 0, height = 0;    // real size in samples
    std::vector<std::int16_t> coefs;
    int pred = 0;
    int dcContext = 0;            // arithmetic DC conditioning
    int restartRow = 0;           // lossless: the first row of the current restart interval
    std::vector<int> diffs;       // lossless arithmetic: the differences coded so far (the Da/Db conditioning)
    std::vector<std::uint16_t> plane; // samples, planeStride per row
    std::size_t planeStride = 0;
};

struct Decoder {
    const std::uint8_t* data;
    std::size_t size;
    std::string& error;

    std::array<std::array<std::uint16_t, 64>, 4> quant{};
    std::array<bool, 4> quantPresent{};
    std::array<Huffman, 4> dc{};
    std::array<Huffman, 4> ac{};
    std::vector<Component> comps;
    int width = 0, height = 0;
    int hmax = 1, vmax = 1;
    int mcusX = 0, mcusY = 0;
    int precision = 8;
    int maxval = 255;
    bool frame = false;
    bool progressive = false;
    bool arithmetic = false;
    bool lossless = false;
    int restartInterval = 0;
    bool jfif = false;
    int adobeTransform = -1; // -1: no Adobe marker
    int orientation = 1;
    std::vector<std::uint8_t> exif; // APP1's TIFF structure
    int eobrun = 0;
    bool anyScan = false;
    // arithmetic coding: statistics bins per table and the conditioning (DAC)
    std::array<std::array<std::uint8_t, 64>, 4> dcStats{};
    std::array<std::array<std::uint8_t, 256>, 4> acStats{};
    std::array<int, 4> dcL{0, 0, 0, 0}, dcU{1, 1, 1, 1}, acK{5, 5, 5, 5};
    std::uint8_t fixedBin = 113; // the fixed 0.5 state (never changes)
    std::array<std::array<std::uint8_t, 160>, 4> llStats{}; // lossless arithmetic: 158 bins per table (Table H.3)
    // hierarchical mode (Annex J): the final components (DHP) and the reconstructed reference
    // components the frames build up, by component id
    bool hierarchical = false;
    bool differential = false;     // the current frame
    bool hierLossless = false;     // the first frame was lossless
    int expH = 0, expV = 0;        // EXP before the next differential frame
    struct Dhp {
        int width = 0, height = 0, hmax = 1, vmax = 1;
        std::vector<Component> comps;
    } dhp;
    struct Ref {
        int id = 0, w = 0, h = 0;
        std::vector<int> s;
    };
    std::vector<Ref> refs;
    // ICC profile chunks (APP2 "ICC_PROFILE")
    std::vector<std::vector<std::uint8_t>> iccChunks;

    Decoder(const std::uint8_t* d, std::size_t s, std::string& e) : data(d), size(s), error(e) {}

    bool fail(const char* msg) {
        error = std::string("jpeg: ") + msg;
        return false;
    }

    // ---- marker segments ----
    bool readDqt(const std::uint8_t* p, std::size_t len) {
        while (len > 0) {
            const int pq = p[0] >> 4, tq = p[0] & 15;
            const std::size_t need = 1 + (pq ? 128u : 64u);
            if (tq > 3 || pq > 1 || len < need)
                return fail("invalid quantization table");
            for (std::size_t i = 0; i < 64; ++i)
                quant[sz(tq)][kNatural[i]] = pq ? readBe16(p + 1 + 2 * i) : p[1 + i];
            quantPresent[sz(tq)] = true;
            p += need;
            len -= need;
        }
        return true;
    }

    bool readDht(const std::uint8_t* p, std::size_t len) {
        while (len > 0) {
            if (len < 17)
                return fail("invalid Huffman table");
            const int tc = p[0] >> 4, th = p[0] & 15;
            int total = 0;
            for (int i = 0; i < 16; ++i)
                total += p[1 + i];
            if (tc > 1 || th > 3 || len < 17u + sz(total))
                return fail("invalid Huffman table");
            Huffman& h = tc == 0 ? dc[sz(th)] : ac[sz(th)];
            if (!h.build(p + 1, p + 17, total))
                return fail("invalid Huffman table");
            p += 17 + total;
            len -= 17u + sz(total);
        }
        return true;
    }

    // DAC: arithmetic conditioning (DC: L and U, AC: Kx)
    bool readDac(const std::uint8_t* p, std::size_t len) {
        for (; len >= 2; p += 2, len -= 2) {
            const int tc = p[0] >> 4, tb = p[0] & 15, cs = p[1];
            if (tb > 3 || tc > 1)
                return fail("invalid arithmetic conditioning");
            if (tc == 0) {
                dcL[sz(tb)] = cs & 15;
                dcU[sz(tb)] = cs >> 4;
                if (dcL[sz(tb)] > dcU[sz(tb)])
                    return fail("invalid arithmetic conditioning");
            } else {
                if (cs < 1 || cs > 63)
                    return fail("invalid arithmetic conditioning");
                acK[sz(tb)] = cs;
            }
        }
        return true;
    }

    bool readDhp(const std::uint8_t* p, std::size_t len) {
        if (hierarchical || frame || len < 6)
            return fail("invalid DHP marker");
        precision = p[0];
        if (precision < 2 || precision > 16)
            return fail("unsupported sample precision");
        maxval = (1 << precision) - 1;
        dhp.height = readBe16(p + 1);
        dhp.width = readBe16(p + 3);
        const int n = p[5];
        if (dhp.width == 0 || dhp.height == 0 || std::int64_t{dhp.width} * dhp.height > decodeLimits().maxPixels)
            return fail("invalid image size");
        if ((n != 1 && n != 3 && n != 4) || len < 6u + 3u * sz(n))
            return fail("unsupported number of components");
        for (int i = 0; i < n; ++i) {
            Component c;
            c.id = p[6 + 3 * i];
            c.h = p[7 + 3 * i] >> 4;
            c.v = p[7 + 3 * i] & 15;
            if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4)
                return fail("invalid component");
            dhp.hmax = std::max(dhp.hmax, c.h);
            dhp.vmax = std::max(dhp.vmax, c.v);
            dhp.comps.push_back(c);
        }
        hierarchical = true;
        return true;
    }

    bool readSof(const std::uint8_t* p, std::size_t len, bool isProgressive, bool isArithmetic, bool isLossless,
                 bool isDifferential = false) {
        if (frame && !hierarchical)
            return fail("more than one frame");
        if (!finishFrame()) // (hierarchical: the previous frame into the references)
            return false;
        if (isDifferential && (!hierarchical || refs.empty()))
            return fail("a differential frame without a hierarchical reference");
        if (len < 6)
            return fail("invalid frame header");
        if (hierarchical && p[0] != precision)
            return fail("the frames of a hierarchical image differ in precision");
        comps.clear();
        hmax = vmax = 1;
        lossPt = 0;
        precision = p[0];
        if (isLossless ? (precision < 2 || precision > 16) : (precision != 8 && precision != 12))
            return fail("unsupported sample precision");
        maxval = (1 << precision) - 1;
        height = readBe16(p + 1);
        width = readBe16(p + 3);
        const int n = p[5];
        if (width == 0 || height == 0)
            return fail("invalid image size (DNL marker not supported)");
        if (std::int64_t{width} * height > decodeLimits().maxPixels)
            return fail("image too large");
        if ((n != 1 && n != 3 && n != 4) || len < 6u + 3u * sz(n))
            return fail("unsupported number of components");
        comps.resize(sz(n));
        for (int i = 0; i < n; ++i) {
            Component& c = comps[sz(i)];
            c.id = p[6 + 3 * i];
            c.h = p[7 + 3 * i] >> 4;
            c.v = p[7 + 3 * i] & 15;
            c.tq = p[8 + 3 * i];
            if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4 || c.tq > 3)
                return fail("invalid component");
            hmax = std::max(hmax, c.h);
            vmax = std::max(vmax, c.v);
        }
        const int unit = isLossless ? 1 : 8; // a lossless "block" is one sample
        mcusX = (width + unit * hmax - 1) / (unit * hmax);
        mcusY = (height + unit * vmax - 1) / (unit * vmax);
        for (Component& c : comps) {
            c.blocksW = mcusX * c.h;
            c.blocksH = mcusY * c.v;
            c.width = (width * c.h + hmax - 1) / hmax;
            c.height = (height * c.v + vmax - 1) / vmax;
            if (isLossless) {
                c.planeStride = sz(c.blocksW);
                c.plane.assign(c.planeStride * sz(c.blocksH), 0);
            } else {
                c.coefs.assign(sz(c.blocksW) * sz(c.blocksH) * 64u, 0);
            }
        }
        progressive = isProgressive;
        arithmetic = isArithmetic;
        lossless = isLossless;
        differential = isDifferential;
        if (hierarchical && refs.empty())
            hierLossless = isLossless;
        if (hierarchical && (width > dhp.width || height > dhp.height))
            return fail("a frame larger than the hierarchical image");
        frame = true;
        return true;
    }

    void readApp1(const std::uint8_t* p, std::size_t len) {
        if (len < 14 || std::memcmp(p, "Exif\0\0", 6) != 0)
            return;
        const std::uint8_t* t = p + 6;
        const std::size_t tl = len - 6;
        if (exif.empty())
            exif.assign(t, t + tl); // (the orientation is set to 1 once it is applied)
        const bool le = t[0] == 'I' && t[1] == 'I';
        if (!le && !(t[0] == 'M' && t[1] == 'M'))
            return;
        auto u16 = [&](std::size_t o) { return le ? readLe16(t + o) : readBe16(t + o); };
        auto u32 = [&](std::size_t o) { return le ? readLe32(t + o) : readBe32(t + o); };
        const std::size_t ifd = u32(4);
        if (ifd + 2 > tl)
            return;
        const std::size_t count = u16(ifd);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t e = ifd + 2 + i * 12;
            if (e + 12 > tl)
                return;
            if (u16(e) == 0x0112 && u16(e + 2) == 3) {
                const int o = u16(e + 8);
                if (o >= 1 && o <= 8)
                    orientation = o;
                return;
            }
        }
    }

    // APP2 "ICC_PROFILE\0", sequence number (1-based), count, data
    void readApp2(const std::uint8_t* p, std::size_t len) {
        if (len < 14 || std::memcmp(p, "ICC_PROFILE\0", 12) != 0)
            return;
        const int seq = p[12], count = p[13];
        if (seq < 1 || seq > count)
            return;
        if (iccChunks.size() != sz(count))
            iccChunks.assign(sz(count), {});
        iccChunks[sz(seq - 1)].assign(p + 14, p + len);
    }

    std::vector<std::uint8_t> iccProfile() const {
        std::vector<std::uint8_t> out;
        for (const auto& c : iccChunks) {
            if (c.empty())
                return {}; // a chunk is missing: ignore the profile
            out.insert(out.end(), c.begin(), c.end());
        }
        return out;
    }

    // ---- Huffman block decoding ----
    bool decodeBaseline(BitReader& br, Component& c, std::int16_t* blk) {
        const int t = decodeHuffman(br, dc[sz(c.dcTable)]);
        if (t < 0 || t > 16)
            return false;
        c.pred = (differential ? 0 : c.pred) + br.receiveExtend(t); // (differential frames: no DC prediction)
        blk[0] = static_cast<std::int16_t>(c.pred);
        const Huffman& a = ac[sz(c.acTable)];
        for (int k = 1; k < 64;) {
            const int rs = decodeHuffman(br, a);
            if (rs < 0)
                return false;
            const int r = rs >> 4, s = rs & 15;
            if (s == 0) {
                if (r != 15)
                    break; // end of block
                k += 16;
                continue;
            }
            k += r;
            if (k > 63)
                return false;
            blk[kNatural[sz(k)]] = static_cast<std::int16_t>(br.receiveExtend(s));
            ++k;
        }
        return true;
    }

    bool decodeDcFirst(BitReader& br, Component& c, std::int16_t* blk, int al) {
        const int t = decodeHuffman(br, dc[sz(c.dcTable)]);
        if (t < 0 || t > 16)
            return false;
        c.pred = (differential ? 0 : c.pred) + br.receiveExtend(t);
        blk[0] = static_cast<std::int16_t>(c.pred * (1 << al));
        return true;
    }

    bool decodeDcRefine(BitReader& br, std::int16_t* blk, int al) {
        if (br.bits(1))
            blk[0] = static_cast<std::int16_t>(blk[0] | (1 << al));
        return true;
    }

    bool decodeAcFirst(BitReader& br, Component& c, std::int16_t* blk, int ss, int se, int al) {
        if (eobrun > 0) {
            --eobrun;
            return true;
        }
        const Huffman& a = ac[sz(c.acTable)];
        for (int k = ss; k <= se;) {
            const int rs = decodeHuffman(br, a);
            if (rs < 0)
                return false;
            const int r = rs >> 4, s = rs & 15;
            if (s == 0) {
                if (r < 15) {
                    eobrun = (1 << r) - 1;
                    if (r)
                        eobrun += static_cast<int>(br.bits(r));
                    break;
                }
                k += 16;
                continue;
            }
            k += r;
            if (k > se)
                return false;
            blk[kNatural[sz(k)]] = static_cast<std::int16_t>(br.receiveExtend(s) * (1 << al));
            ++k;
        }
        return true;
    }

    // Successive approximation refinement of AC coefficients (follows libjpeg's decode_mcu_AC_refine).
    bool decodeAcRefine(BitReader& br, Component& c, std::int16_t* blk, int ss, int se, int al) {
        const int p1 = 1 << al;
        const int m1 = -p1;
        auto refine = [&](std::int16_t& coef) {
            if (br.bits(1) && (coef & p1) == 0)
                coef = static_cast<std::int16_t>(coef >= 0 ? coef + p1 : coef + m1);
        };
        int k = ss;
        if (eobrun == 0) {
            const Huffman& a = ac[sz(c.acTable)];
            for (; k <= se; ++k) {
                const int rs = decodeHuffman(br, a);
                if (rs < 0)
                    return false;
                int r = rs >> 4;
                int s = rs & 15;
                if (s) {
                    s = br.bits(1) ? p1 : m1;
                } else if (r != 15) {
                    eobrun = 1 << r;
                    if (r)
                        eobrun += static_cast<int>(br.bits(r));
                    break;
                }
                while (k <= se) {
                    std::int16_t& coef = blk[kNatural[sz(k)]];
                    if (coef != 0) {
                        refine(coef);
                    } else {
                        if (--r < 0)
                            break;
                    }
                    ++k;
                }
                if (s && k <= se)
                    blk[kNatural[sz(k)]] = static_cast<std::int16_t>(s);
            }
        }
        if (eobrun > 0) {
            for (; k <= se; ++k) {
                std::int16_t& coef = blk[kNatural[sz(k)]];
                if (coef != 0)
                    refine(coef);
            }
            --eobrun;
        }
        return true;
    }

    // ---- arithmetic block decoding (T.81 F.2.4 / G.1.3) ----
    // The DC difference (Figures F.19-F.24); false on a magnitude overflow.
    bool arithDc(ArithReader& ar, Component& c, int& diff) {
        const int tbl = c.dcTable;
        std::uint8_t* stats = dcStats[sz(tbl)].data();
        std::uint8_t* st = stats + c.dcContext;
        if (ar.decode(*st) == 0) {
            c.dcContext = 0;
            diff = 0;
            return true;
        }
        const int sign = ar.decode(st[1]);
        st += 2 + sign;
        int m = ar.decode(*st);
        if (m != 0) {
            st = stats + 20; // X1
            while (ar.decode(*st)) {
                if ((m <<= 1) == 0x8000)
                    return false;
                ++st;
            }
        }
        if (m < ((1 << dcL[sz(tbl)]) >> 1))
            c.dcContext = 0;
        else if (m > ((1 << dcU[sz(tbl)]) >> 1))
            c.dcContext = 12 + sign * 4;
        else
            c.dcContext = 4 + sign * 4;
        int v = m;
        st += 14;
        while (m >>= 1)
            if (ar.decode(*st))
                v |= m;
        v += 1;
        diff = sign ? -v : v;
        return true;
    }

    // One nonzero AC value after its "not zero" decision (Figures F.21-F.24).
    bool arithAcValue(ArithReader& ar, int tbl, int k, std::uint8_t* st, int& value) {
        const int sign = ar.decode(fixedBin);
        st += 2;
        int m = ar.decode(*st);
        if (m != 0 && ar.decode(*st)) {
            m <<= 1;
            st = acStats[sz(tbl)].data() + (k <= acK[sz(tbl)] ? 189 : 217);
            while (ar.decode(*st)) {
                if ((m <<= 1) == 0x8000)
                    return false;
                ++st;
            }
        }
        int v = m;
        st += 14;
        while (m >>= 1)
            if (ar.decode(*st))
                v |= m;
        v += 1;
        value = sign ? -v : v;
        return true;
    }

    // AC coefficients ss..se of a sequential block or a progressive first scan.
    bool arithAc(ArithReader& ar, Component& c, std::int16_t* blk, int ss, int se, int al) {
        const int tbl = c.acTable;
        for (int k = ss; k <= se; ++k) {
            std::uint8_t* st = acStats[sz(tbl)].data() + 3 * (k - 1);
            if (ar.decode(*st))
                break; // end of block
            while (ar.decode(st[1]) == 0) {
                st += 3;
                if (++k > se)
                    return false; // spectral overflow
            }
            int v = 0;
            if (!arithAcValue(ar, tbl, k, st, v))
                return false;
            blk[kNatural[sz(k)]] = static_cast<std::int16_t>(v * (1 << al));
        }
        return true;
    }

    bool arithAcRefine(ArithReader& ar, Component& c, std::int16_t* blk, int ss, int se, int al) {
        const int tbl = c.acTable;
        const int p1 = 1 << al, m1 = -p1;
        int kex = se; // the previous stage's end of block
        for (; kex > 0; --kex)
            if (blk[kNatural[sz(kex)]])
                break;
        for (int k = ss; k <= se; ++k) {
            std::uint8_t* st = acStats[sz(tbl)].data() + 3 * (k - 1);
            if (k > kex && ar.decode(*st))
                break; // end of block
            for (;;) {
                std::int16_t& coef = blk[kNatural[sz(k)]];
                if (coef) { // previously nonzero
                    if (ar.decode(st[2]))
                        coef = static_cast<std::int16_t>(coef < 0 ? coef + m1 : coef + p1);
                    break;
                }
                if (ar.decode(st[1])) { // newly nonzero
                    coef = static_cast<std::int16_t>(ar.decode(fixedBin) ? m1 : p1);
                    break;
                }
                st += 3;
                if (++k > se)
                    return false;
            }
        }
        return true;
    }

    // ---- lossless (T.81 Annex H) ----
    int predict(const Component& c, int x, int y, int psv, int pt) const {
        const std::uint16_t* row = &c.plane[sz(y) * c.planeStride];
        if (y == c.restartRow) // the first line (of the scan or after a restart)
            return x == 0 ? 1 << (precision - pt - 1) : row[x - 1];
        const std::uint16_t* up = row - c.planeStride;
        if (x == 0)
            return up[0];
        const int ra = row[x - 1], rb = up[x], rc = up[x - 1];
        switch (psv) {
        case 1: return ra;
        case 2: return rb;
        case 3: return rc;
        case 4: return ra + rb - rc;
        case 5: return ra + ((rb - rc) >> 1);
        case 6: return rb + ((ra - rc) >> 1);
        default: return (ra + rb) >> 1;
        }
    }

    void storeSample(Component& c, int x, int y, int psv, int pt, int diff) {
        if (x < c.blocksW && y < c.blocksH) {
            const int pred = psv == 0 ? 0 : predict(c, x, y, psv, pt); // (differential frames: no prediction)
            c.plane[sz(y) * c.planeStride + sz(x)] = static_cast<std::uint16_t>((pred + diff) & 0xFFFF);
        }
    }

    bool losslessSample(BitReader& br, Component& c, int x, int y, int psv, int pt) {
        const int s = decodeHuffman(br, dc[sz(c.dcTable)]);
        if (s < 0 || s > 16)
            return false;
        storeSample(c, x, y, psv, pt, s == 16 ? 32768 : br.receiveExtend(s));
        return true;
    }

    // Annex H.1.2.3: the difference classified for the conditioning (0, +S, -S, +L, -L)
    int classify(int d, int tbl) const {
        const int a = d < 0 ? -d : d;
        const int L = dcL[sz(tbl)], U = dcU[sz(tbl)];
        if (a <= (L == 0 ? 0 : 1 << (L - 1)))
            return 0;
        if (a <= (1 << U))
            return d > 0 ? 1 : 2;
        return d > 0 ? 3 : 4;
    }

    // Lossless arithmetic coding: the DC procedure of Annex F with the two-dimensional
    // conditioning on the differences to the left (Da) and above (Db), Table H.3.
    bool losslessSampleArith(ArithReader& ar, Component& c, int x, int y, int psv, int pt) {
        const std::size_t stride = c.planeStride;
        const bool inside = x < c.blocksW && y < c.blocksH;
        const int da = x > 0 && inside ? c.diffs[sz(y) * stride + sz(x - 1)] : 0;
        const int db = y > c.restartRow && inside ? c.diffs[sz(y - 1) * stride + sz(x)] : 0;
        const int tbl = c.dcTable;
        std::uint8_t* stats = llStats[sz(tbl)].data();
        const int cb = classify(db, tbl);
        std::uint8_t* st = stats + (classify(da, tbl) * 5 + cb) * 4; // S0 (Figure H.2)
        int diff = 0;
        if (ar.decode(*st)) {
            const int sign = ar.decode(st[1]);
            st += 2 + sign;
            int m = ar.decode(*st);
            if (m != 0) {
                st = stats + (cb >= 3 ? 129 : 100); // X1_Context(Db)
                while (ar.decode(*st)) {
                    if ((m <<= 1) == 0x10000)
                        return false;
                    ++st;
                }
            }
            int v = m;
            st += 14;
            while (m >>= 1)
                if (ar.decode(*st))
                    v |= m;
            v += 1;
            diff = sign ? -v : v;
        }
        if (inside)
            c.diffs[sz(y) * stride + sz(x)] = diff;
        storeSample(c, x, y, psv, pt, diff);
        return true;
    }

    // Decodes one scan; returns the position after its entropy-coded data.
    const std::uint8_t* decodeScan(const std::uint8_t* hdr, std::size_t len, const std::uint8_t* scanData) {
        const std::uint8_t* end = data + size;
        if (!frame || len < 1) {
            fail("scan before frame header");
            return nullptr;
        }
        const int ns = hdr[0];
        if (ns < 1 || ns > 4 || len < 4u + 2u * sz(ns)) {
            fail("invalid scan header");
            return nullptr;
        }
        std::vector<Component*> sc;
        for (int i = 0; i < ns; ++i) {
            const int id = hdr[1 + 2 * i];
            Component* found = nullptr;
            for (Component& c : comps)
                if (c.id == id)
                    found = &c;
            if (!found) {
                fail("scan references an unknown component");
                return nullptr;
            }
            found->dcTable = hdr[2 + 2 * i] >> 4;
            found->acTable = hdr[2 + 2 * i] & 15;
            if (found->dcTable > 3 || found->acTable > 3) {
                fail("invalid entropy table id");
                return nullptr;
            }
            sc.push_back(found);
        }
        const std::uint8_t* t = hdr + 1 + 2 * ns;
        const int ss = t[0], se = t[1], ah = t[2] >> 4, al = t[2] & 15;

        if (lossless) {
            if ((differential ? ss != 0 : (ss < 1 || ss > 7)) || al >= precision) {
                fail("invalid lossless scan parameters");
                return nullptr;
            }
            lossPt = al;
        } else if (progressive) {
            if (ss > se || se > 63 || (ss == 0 && se != 0) || (ss > 0 && ns != 1) || ah > 13 || al > 13) {
                fail("invalid progressive scan parameters");
                return nullptr;
            }
        }
        for (Component* c : sc) {
            if (!arithmetic) {
                const bool needDc = lossless || !progressive || (ss == 0 && ah == 0);
                const bool needAc = !lossless && (!progressive || ss > 0);
                if ((needDc && !dc[sz(c->dcTable)].present) || (needAc && !ac[sz(c->acTable)].present)) {
                    fail("missing Huffman table");
                    return nullptr;
                }
            }
            c->pred = 0;
            c->dcContext = 0;
            c->restartRow = 0;
            if (lossless && arithmetic)
                c->diffs.assign(c->plane.size(), 0);
        }
        eobrun = 0;
        anyScan = true;
        for (auto& s : dcStats)
            s.fill(0);
        for (auto& s : acStats)
            s.fill(0);
        for (auto& s : llStats)
            s.fill(0);

        BitReader br(scanData, end);
        ArithReader ar(scanData, end);
        auto block = [&](Component& c, int bx, int by) -> bool {
            std::int16_t* blk = &c.coefs[(sz(by) * sz(c.blocksW) + sz(bx)) * 64u];
            if (arithmetic) {
                bool ok = true;
                if (!progressive || ss == 0) {
                    if (!progressive || ah == 0) {
                        int diff = 0;
                        ok = arithDc(ar, c, diff);
                        c.pred = static_cast<std::int16_t>((differential ? 0 : c.pred) + diff); // (modulo 2^16, like libjpeg)
                        blk[0] = static_cast<std::int16_t>(c.pred * (1 << (progressive ? al : 0)));
                        if (ok && !progressive)
                            ok = arithAc(ar, c, blk, 1, 63, 0);
                    } else if (ar.decode(fixedBin)) {
                        blk[0] = static_cast<std::int16_t>(blk[0] | (1 << al));
                    }
                } else {
                    ok = ah == 0 ? arithAc(ar, c, blk, ss, se, al) : arithAcRefine(ar, c, blk, ss, se, al);
                }
                return ok; // (zeros after the data's end are legal)
            }
            bool ok;
            if (!progressive)
                ok = decodeBaseline(br, c, blk);
            else if (ss == 0)
                ok = ah == 0 ? decodeDcFirst(br, c, blk, al) : decodeDcRefine(br, blk, al);
            else
                ok = ah == 0 ? decodeAcFirst(br, c, blk, ss, se, al) : decodeAcRefine(br, c, blk, ss, se, al);
            return ok && !br.exhausted();
        };
        auto sample = [&](Component& c, int x, int y) -> bool {
            if (arithmetic)
                return losslessSampleArith(ar, c, x, y, ss, al);
            return losslessSample(br, c, x, y, ss, al) && !br.exhausted();
        };

        int sinceRestart = 0;
        auto afterMcu = [&](bool last, int nextRow) {
            if (restartInterval > 0 && ++sinceRestart == restartInterval && !last) {
                sinceRestart = 0;
                if (arithmetic) {
                    ar.restart();
                    for (auto& s : dcStats)
                        s.fill(0);
                    for (auto& s : acStats)
                        s.fill(0);
                    for (auto& s : llStats)
                        s.fill(0);
                } else {
                    br.restart();
                }
                eobrun = 0;
                for (Component* c : sc) {
                    c->pred = 0;
                    c->dcContext = 0;
                    c->restartRow = nextRow * (ns == 1 ? 1 : c->v); // lossless: prediction starts over
                }
            }
        };
        auto position = [&] { return arithmetic ? ar.position() : br.position(); };

        if (ns == 1) {
            Component& c = *sc[0];
            const int unit = lossless ? 1 : 8;
            const int bw = (c.width + unit - 1) / unit, bh = (c.height + unit - 1) / unit;
            for (int by = 0; by < bh; ++by)
                for (int bx = 0; bx < bw; ++bx) {
                    if (!(lossless ? sample(c, bx, by) : block(c, bx, by)))
                        return position(); // keep what was decoded
                    const bool rowEnd = bx == bw - 1;
                    afterMcu(by == bh - 1 && rowEnd, rowEnd ? by + 1 : by);
                }
        } else {
            for (int my = 0; my < mcusY; ++my)
                for (int mx = 0; mx < mcusX; ++mx) {
                    for (Component* c : sc)
                        for (int v = 0; v < c->v; ++v)
                            for (int h = 0; h < c->h; ++h) {
                                const int x = mx * c->h + h, y = my * c->v + v;
                                if (!(lossless ? sample(*c, x, y) : block(*c, x, y)))
                                    return position();
                            }
                    const bool rowEnd = mx == mcusX - 1;
                    afterMcu(my == mcusY - 1 && rowEnd, rowEnd ? my + 1 : my);
                }
        }
        return position(); // (data the arithmetic decoder didn't need is skipped by parse())
    }

    bool parse() {
        if (size < 4 || data[0] != 0xFF || data[1] != 0xD8)
            return fail("not a JPEG file");
        std::size_t pos = 2;
        while (pos < size) {
            // Find the next marker (skip fill bytes and stray data).
            while (pos < size && data[pos] != 0xFF)
                ++pos;
            while (pos < size && data[pos] == 0xFF)
                ++pos;
            if (pos >= size)
                break;
            const int m = data[pos++];
            if (m == 0xD9) // EOI
                break;
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7) || m == 0x00)
                continue; // no length
            if (pos + 2 > size)
                break;
            const std::size_t len = readBe16(data + pos);
            if (len < 2 || pos + len > size) {
                if (!anyScan)
                    return fail("file is truncated");
                break; // (what was decoded so far: finished below)
            }
            const std::uint8_t* seg = data + pos + 2;
            const std::size_t segLen = len - 2;
            pos += len;
            switch (m) {
            case 0xC0: case 0xC1: // baseline, extended sequential
                if (!readSof(seg, segLen, false, false, false))
                    return false;
                break;
            case 0xC2:
                if (!readSof(seg, segLen, true, false, false))
                    return false;
                break;
            case 0xC3:
                if (!readSof(seg, segLen, false, false, true))
                    return false;
                break;
            case 0xC9:
                if (!readSof(seg, segLen, false, true, false))
                    return false;
                break;
            case 0xCA:
                if (!readSof(seg, segLen, true, true, false))
                    return false;
                break;
            case 0xCB:
                if (!readSof(seg, segLen, false, true, true))
                    return false;
                break;
            case 0xC5: case 0xC6: case 0xC7: case 0xCD: case 0xCE: case 0xCF: // differential (hierarchical) frames
                if (!readSof(seg, segLen, m == 0xC6 || m == 0xCE, m >= 0xCD, m == 0xC7 || m == 0xCF, true))
                    return false;
                break;
            case 0xDE:
                if (!readDhp(seg, segLen))
                    return false;
                break;
            case 0xDF: // EXP: expand the references before the next (differential) frame
                if (segLen < 1)
                    return fail("invalid EXP marker");
                expH = seg[0] >> 4;
                expV = seg[0] & 15;
                break;
            case 0xC4:
                if (!readDht(seg, segLen))
                    return false;
                break;
            case 0xCC:
                if (!readDac(seg, segLen))
                    return false;
                break;
            case 0xDB:
                if (!readDqt(seg, segLen))
                    return false;
                break;
            case 0xDD:
                if (segLen < 2)
                    return fail("invalid restart interval");
                restartInterval = readBe16(seg);
                break;
            case 0xDA: {
                const std::uint8_t* next = decodeScan(seg, segLen, data + pos);
                if (!next)
                    return false;
                pos = static_cast<std::size_t>(next - data);
                break;
            }
            case 0xE0:
                if (segLen >= 5 && std::memcmp(seg, "JFIF\0", 5) == 0)
                    jfif = true;
                break;
            case 0xE1:
                readApp1(seg, segLen);
                break;
            case 0xE2:
                readApp2(seg, segLen);
                break;
            case 0xEE:
                if (segLen >= 12 && std::memcmp(seg, "Adobe", 5) == 0)
                    adobeTransform = seg[11];
                break;
            default:
                break; // other APPn, COM, DNL, ...
            }
        }
        if (!frame && !hierarchical)
            return fail("no frame header");
        if (!anyScan)
            return fail("no image data");
        if (hierarchical && (!finishFrame() || !assembleHierarchical()))
            return false;
        return true;
    }

    // ---- hierarchical mode (Annex J) ----
    // The current frame's components reconstructed and merged into the references:
    // a non-differential frame replaces them, a differential one is added (modulo 2^16
    // for lossless frames, clamped for DCT frames) to the references expanded by EXP.
    bool finishFrame() {
        if (!frame || !hierarchical)
            return true;
        frame = false;
        if (!lossless && !differential && !idctPlanes())
            return false;
        for (Component& c : comps) {
            std::vector<int> s(sz(c.width) * sz(c.height));
            if (lossless) {
                for (int y = 0; y < c.height; ++y)
                    for (int x = 0; x < c.width; ++x) {
                        const int v = c.plane[sz(y) * c.planeStride + sz(x)] << lossPt;
                        s[sz(y) * sz(c.width) + sz(x)] = differential ? v & 0xFFFF : std::min(maxval, v);
                    }
            } else if (differential) {
                if (!quantPresent[sz(c.tq)])
                    return fail("missing quantization table");
                const std::size_t stride = sz(c.blocksW) * 8u;
                std::vector<int> full(stride * sz(c.blocksH) * 8u);
                for (int by = 0; by < c.blocksH; ++by)
                    for (int bx = 0; bx < c.blocksW; ++bx)
                        idctSigned(&c.coefs[(sz(by) * sz(c.blocksW) + sz(bx)) * 64u], quant[sz(c.tq)].data(),
                                   &full[sz(by) * 8u * stride + sz(bx) * 8u], stride);
                for (int y = 0; y < c.height; ++y)
                    std::copy_n(&full[sz(y) * stride], sz(c.width), &s[sz(y) * sz(c.width)]);
            } else {
                for (int y = 0; y < c.height; ++y)
                    for (int x = 0; x < c.width; ++x)
                        s[sz(y) * sz(c.width) + sz(x)] = c.plane[sz(y) * c.planeStride + sz(x)];
            }
            Ref* r = nullptr;
            for (Ref& x : refs)
                if (x.id == c.id)
                    r = &x;
            if (!differential) {
                if (!r) {
                    refs.push_back({c.id, 0, 0, {}});
                    r = &refs.back();
                }
                *r = {c.id, c.width, c.height, std::move(s)};
                continue;
            }
            if (!r)
                return fail("a differential frame for a component without a reference");
            if (expH)
                expandH(*r);
            if (expV)
                expandV(*r);
            fit(*r, c.width, c.height);
            for (std::size_t i = 0; i < s.size(); ++i)
                r->s[i] = lossless ? (r->s[i] + s[i]) & 0xFFFF : std::clamp(r->s[i] + s[i], 0, maxval);
        }
        if (differential)
            expH = expV = 0;
        comps.clear();
        return true;
    }

    // J.1.1.2: bi-linear, (Ra + Rb) / 2 truncated, the last column / line replicated
    static void expandH(Ref& r) {
        std::vector<int> o(sz(r.w) * 2u * sz(r.h));
        for (int y = 0; y < r.h; ++y) {
            const int* in = &r.s[sz(y) * sz(r.w)];
            int* out = &o[sz(y) * sz(r.w) * 2u];
            for (int x = 0; x < r.w; ++x) {
                out[2 * x] = in[x];
                out[2 * x + 1] = (in[x] + in[std::min(x + 1, r.w - 1)]) / 2;
            }
        }
        r.w *= 2;
        r.s = std::move(o);
    }

    static void expandV(Ref& r) {
        std::vector<int> o(sz(r.w) * sz(r.h) * 2u);
        for (int y = 0; y < r.h; ++y) {
            const int* a = &r.s[sz(y) * sz(r.w)];
            const int* b = &r.s[sz(std::min(y + 1, r.h - 1)) * sz(r.w)];
            int* o0 = &o[sz(2 * y) * sz(r.w)];
            int* o1 = &o[sz(2 * y + 1) * sz(r.w)];
            for (int x = 0; x < r.w; ++x) {
                o0[x] = a[x];
                o1[x] = (a[x] + b[x]) / 2;
            }
        }
        r.h *= 2;
        r.s = std::move(o);
    }

    // to w x h: cut, or the last column / line repeated
    static void fit(Ref& r, int w, int h) {
        if (r.w == w && r.h == h)
            return;
        std::vector<int> o(sz(w) * sz(h));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                o[sz(y) * sz(w) + sz(x)] = r.s[sz(std::min(y, r.h - 1)) * sz(r.w) + sz(std::min(x, r.w - 1))];
        r = {r.id, w, h, std::move(o)};
    }

    // The final components (DHP) from the references.
    bool assembleHierarchical() {
        width = dhp.width;
        height = dhp.height;
        hmax = dhp.hmax;
        vmax = dhp.vmax;
        lossless = hierLossless;
        losslessShiftDone = true;
        comps = dhp.comps;
        for (Component& c : comps) {
            c.width = (width * c.h + hmax - 1) / hmax;
            c.height = (height * c.v + vmax - 1) / vmax;
            Ref* r = nullptr;
            for (Ref& x : refs)
                if (x.id == c.id)
                    r = &x;
            if (!r || r->s.empty())
                return fail("a component of the hierarchical image has no frame");
            fit(*r, c.width, c.height);
            c.planeStride = sz(c.width);
            c.plane.resize(r->s.size());
            for (std::size_t i = 0; i < r->s.size(); ++i)
                c.plane[i] = static_cast<std::uint16_t>(std::clamp(r->s[i], 0, maxval));
        }
        refs.clear();
        return true;
    }
    bool losslessShiftDone = false;

    // every component has its samples (damaged hierarchical files may stop between frames)
    bool planesComplete() {
        if (comps.empty())
            return fail("no image data");
        for (const Component& c : comps)
            if (c.width <= 0 || c.height <= 0 || c.planeStride < sz(c.width) || c.plane.size() < c.planeStride * sz(c.height))
                return fail("incomplete image data");
        return true;
    }

    // ---- reconstruction ----
    static const std::array<float, 64>& idctTable() {
        static const std::array<float, 64> table = [] {
            std::array<float, 64> t{};
            const double pi = 3.14159265358979323846;
            for (int x = 0; x < 8; ++x)
                for (int u = 0; u < 8; ++u) {
                    const double cu = u == 0 ? 1.0 / std::sqrt(2.0) : 1.0;
                    t[sz(x * 8 + u)] = static_cast<float>(0.5 * cu * std::cos((2 * x + 1) * u * pi / 16.0));
                }
            return t;
        }();
        return table;
    }

    std::uint16_t clampSample(float v) const {
        const long r = std::lround(v) + (maxval + 1) / 2;
        return static_cast<std::uint16_t>(r < 0 ? 0 : (r > maxval ? maxval : r));
    }

    void idctBlock(const std::int16_t* coef, const std::uint16_t* q, std::uint16_t* out, std::size_t stride) const {
        float dq[64];
        bool acZero = true;
        for (int i = 0; i < 64; ++i) {
            dq[i] = static_cast<float>(coef[i]) * static_cast<float>(q[i]);
            if (i > 0 && coef[i] != 0)
                acZero = false;
        }
        if (acZero) {
            const std::uint16_t v = clampSample(dq[0] / 8.0f);
            for (int y = 0; y < 8; ++y)
                std::fill_n(out + sz(y) * stride, 8, v);
            return;
        }
        const std::array<float, 64>& t = idctTable();
        float tmp[64];
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                float s = 0.0f;
                for (int u = 0; u < 8; ++u)
                    s += t[sz(x * 8 + u)] * dq[y * 8 + u];
                tmp[y * 8 + x] = s;
            }
        for (int x = 0; x < 8; ++x)
            for (int y = 0; y < 8; ++y) {
                float s = 0.0f;
                for (int v = 0; v < 8; ++v)
                    s += t[sz(y * 8 + v)] * tmp[v * 8 + x];
                out[sz(y) * stride + sz(x)] = clampSample(s);
            }
    }

    // differential DCT frames: the IDCT without the level shift (signed differences)
    void idctSigned(const std::int16_t* coef, const std::uint16_t* q, int* out, std::size_t stride) const {
        float dq[64];
        for (int i = 0; i < 64; ++i)
            dq[i] = static_cast<float>(coef[i]) * static_cast<float>(q[i]);
        const std::array<float, 64>& t = idctTable();
        float tmp[64];
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                float s = 0.0f;
                for (int u = 0; u < 8; ++u)
                    s += t[sz(x * 8 + u)] * dq[y * 8 + u];
                tmp[y * 8 + x] = s;
            }
        for (int x = 0; x < 8; ++x)
            for (int y = 0; y < 8; ++y) {
                float s = 0.0f;
                for (int v = 0; v < 8; ++v)
                    s += t[sz(y * 8 + v)] * tmp[v * 8 + x];
                out[sz(y) * stride + sz(x)] = static_cast<int>(std::lround(s));
            }
    }

    bool reconstructPlanes() {
        // lossless: the samples are there; hierarchical: assembled from the frames already
        return lossless || hierarchical || idctPlanes();
    }

    bool idctPlanes() {
        for (Component& c : comps) {
            if (!quantPresent[sz(c.tq)])
                return fail("missing quantization table");
            c.planeStride = sz(c.blocksW) * 8u;
            c.plane.assign(c.planeStride * sz(c.blocksH) * 8u, 0);
            const std::uint16_t* q = quant[sz(c.tq)].data();
            for (int by = 0; by < c.blocksH; ++by)
                for (int bx = 0; bx < c.blocksW; ++bx)
                    idctBlock(&c.coefs[(sz(by) * sz(c.blocksW) + sz(bx)) * 64u], q,
                              &c.plane[sz(by) * 8u * c.planeStride + sz(bx) * 8u], c.planeStride);
            c.coefs.clear();
            c.coefs.shrink_to_fit();
        }
        return true;
    }

    // Upsamples a component to full image resolution.
    std::vector<std::uint16_t> fullResolution(const Component& c) const {
        const std::size_t W = sz(width);
        const std::size_t H = sz(height);
        const std::size_t stride = c.planeStride;
        std::vector<std::uint16_t> out(W * H);
        const int fx = hmax / c.h, fy = vmax / c.v;
        const bool exact = hmax % c.h == 0 && vmax % c.v == 0;
        auto in = [&](int x, int y) -> int { return c.plane[sz(y) * stride + sz(x)]; };
        const int cw = c.width, ch = c.height;

        if (exact && fx == 1 && fy == 1) {
            for (std::size_t y = 0; y < H; ++y)
                std::memcpy(&out[y * W], &c.plane[y * stride], W * sizeof(std::uint16_t));
        } else if (exact && fx == 2 && fy == 1) { // h2v1 fancy
            for (int y = 0; y < height; ++y) {
                std::uint16_t* o = &out[sz(y) * W];
                for (int i = 0; i < cw; ++i) {
                    const int cur = in(i, y);
                    const int left = i > 0 ? in(i - 1, y) : cur;
                    const int right = i + 1 < cw ? in(i + 1, y) : cur;
                    const int a = i == 0 ? cur : (3 * cur + left + 1) >> 2;
                    const int b = i + 1 == cw ? cur : (3 * cur + right + 2) >> 2;
                    if (2 * i < width) o[2 * i] = static_cast<std::uint16_t>(a);
                    if (2 * i + 1 < width) o[2 * i + 1] = static_cast<std::uint16_t>(b);
                }
            }
        } else if (exact && fx == 2 && fy == 2) { // h2v2 fancy (triangle filter)
            std::vector<int> colsum(sz(cw));
            for (int y = 0; y < height; ++y) {
                const int r = y / 2;
                const int far = (y & 1) ? std::min(r + 1, ch - 1) : std::max(r - 1, 0);
                const int near = std::min(r, ch - 1);
                for (int i = 0; i < cw; ++i)
                    colsum[sz(i)] = 3 * in(i, near) + in(i, far);
                std::uint16_t* o = &out[sz(y) * W];
                for (int i = 0; i < cw; ++i) {
                    const int cur = colsum[sz(i)];
                    const int a = i == 0 ? (cur * 4 + 8) >> 4 : (3 * cur + colsum[sz(i - 1)] + 8) >> 4;
                    const int b = i + 1 == cw ? (cur * 4 + 7) >> 4 : (3 * cur + colsum[sz(i + 1)] + 7) >> 4;
                    if (2 * i < width) o[2 * i] = static_cast<std::uint16_t>(a);
                    if (2 * i + 1 < width) o[2 * i + 1] = static_cast<std::uint16_t>(b);
                }
            }
        } else { // any other factor: replicate
            for (int y = 0; y < height; ++y) {
                const int sy = std::min(y * c.v / vmax, ch - 1);
                for (int x = 0; x < width; ++x)
                    out[sz(y) * W + sz(x)] = static_cast<std::uint16_t>(in(std::min(x * c.h / hmax, cw - 1), sy));
            }
        }
        return out;
    }

    Image toImage(DeepImage* deepOut) {
        Image img(width, height);
        if (img.isNull()) {
            fail("out of memory");
            return {};
        }
        int pointTransform = 0;
        if (lossless && !losslessShiftDone) { // samples were decoded unshifted: the point transform of the last scan applies
            pointTransform = lossPt;
            for (Component& c : comps) // (damaged data can give values above the precision: clamped)
                for (std::uint16_t& s : c.plane)
                    s = static_cast<std::uint16_t>(std::min(maxval, s << pointTransform));
        }
        std::vector<std::vector<std::uint16_t>> full;
        for (const Component& c : comps)
            full.push_back(fullResolution(c));
        for (Component& c : comps) {
            c.plane.clear();
            c.plane.shrink_to_fit();
        }

        // libjpeg's fixed-point YCbCr -> RGB (16 fraction bits), at the sample precision
        constexpr int kOneHalf = 1 << 15;
        auto fix = [](double v) { return static_cast<int>(v * 65536.0 + 0.5); };
        const int center = (maxval + 1) / 2;
        const std::size_t levels = sz(maxval + 1);
        std::vector<int> crR(levels), cbB(levels), crG(levels), cbG(levels);
        for (std::size_t i = 0; i < levels; ++i) {
            const std::int64_t x = static_cast<std::int64_t>(i) - center;
            crR[i] = static_cast<int>((fix(1.40200) * x + kOneHalf) >> 16);
            cbB[i] = static_cast<int>((fix(1.77200) * x + kOneHalf) >> 16);
            crG[i] = static_cast<int>(-fix(0.71414) * x);
            cbG[i] = static_cast<int>(-fix(0.34414) * x + kOneHalf);
        }
        const int mv = maxval;
        auto clamp = [mv](std::int64_t v) { return static_cast<int>(v < 0 ? 0 : (v > mv ? mv : v)); };
        auto ycc = [&](int y, int cb, int cr, int& r, int& g, int& b) {
            r = clamp(y + crR[sz(cr)]);
            g = clamp(y + ((static_cast<std::int64_t>(cbG[sz(cb)]) + crG[sz(cr)]) >> 16));
            b = clamp(y + cbB[sz(cb)]);
        };
        // to the 8-bit image (and the 16-bit one for deeper files)
        std::vector<std::uint8_t> to8(levels);
        for (std::size_t i = 0; i < levels; ++i)
            to8[i] = static_cast<std::uint8_t>((i * 255u + sz(maxval) / 2u) / sz(maxval));
        DeepImage deep;
        std::vector<std::uint16_t> to16;
        if (deepOut && precision > 8) {
            deep.resize(width, height);
            to16.resize(levels);
            for (std::size_t i = 0; i < levels; ++i)
                to16[i] = static_cast<std::uint16_t>((i * 65535u + sz(maxval) / 2u) / sz(maxval));
        }

        const std::size_t n = comps.size();
        // RGB without a transform: by the component ids, the Adobe marker, or a lossless file without JFIF/Adobe
        const bool rgb3 = n == 3 && ((comps[0].id == 'R' && comps[1].id == 'G' && comps[2].id == 'B') ||
                                     (adobeTransform == 0 && !jfif) || (lossless && !jfif && adobeTransform < 0));
        for (int y = 0; y < height; ++y) {
            std::uint8_t* dst = img.scanLine(y);
            const std::size_t row = sz(y) * sz(width);
            for (int x = 0; x < width; ++x, dst += 4) {
                const std::size_t i = row + sz(x);
                int r, g, b;
                if (n == 1) {
                    r = g = b = full[0][i];
                } else if (n == 3) {
                    if (rgb3) {
                        r = full[0][i];
                        g = full[1][i];
                        b = full[2][i];
                    } else {
                        ycc(full[0][i], full[1][i], full[2][i], r, g, b);
                    }
                } else { // 4: Adobe CMYK (stored inverted) or YCCK
                    int c0 = full[0][i], c1 = full[1][i], c2 = full[2][i];
                    if (adobeTransform == 2) {
                        ycc(c0, c1, c2, c0, c1, c2);
                        c0 = maxval - c0;
                        c1 = maxval - c1;
                        c2 = maxval - c2;
                    }
                    const std::int64_t k = full[3][i];
                    r = static_cast<int>((c0 * k + maxval / 2) / maxval);
                    g = static_cast<int>((c1 * k + maxval / 2) / maxval);
                    b = static_cast<int>((c2 * k + maxval / 2) / maxval);
                }
                dst[0] = to8[sz(b)];
                dst[1] = to8[sz(g)];
                dst[2] = to8[sz(r)];
                dst[3] = 255;
                if (!deep.isNull()) {
                    std::uint16_t* d16 = deep.row(y) + sz(x) * 4u;
                    d16[0] = to16[sz(b)];
                    d16[1] = to16[sz(g)];
                    d16[2] = to16[sz(r)];
                    d16[3] = 65535;
                }
            }
        }
        if (!deep.isNull())
            *deepOut = orient(deep);
        Image out = applyOrientation(std::move(img));
        out.setIccProfile(iccProfile());
        if (!exif.empty()) {
            std::vector<std::uint8_t> e = exif;
            exifSetOrientation(e, 1);
            out.setExif(std::move(e));
        }
        return out;
    }

    // the 16-bit image turned like applyOrientation turns the 8-bit one
    DeepImage orient(const DeepImage& src) const {
        if (orientation == 1)
            return src;
        const int W = src.width, H = src.height;
        DeepImage dst;
        dst.resize(orientation >= 5 ? H : W, orientation >= 5 ? W : H);
        for (int y = 0; y < dst.height; ++y)
            for (int x = 0; x < dst.width; ++x) {
                int sx = x, sy = y;
                sourceOf(x, y, W, H, sx, sy);
                std::memcpy(dst.row(y) + sz(x) * 4u, src.row(sy) + sz(sx) * 4u, 8);
            }
        return dst;
    }

    void sourceOf(int x, int y, int W, int H, int& sx, int& sy) const {
        switch (orientation) {
        case 2: sx = W - 1 - x; sy = y; break;
        case 3: sx = W - 1 - x; sy = H - 1 - y; break;
        case 4: sx = x; sy = H - 1 - y; break;
        case 5: sx = y; sy = x; break;
        case 6: sx = y; sy = H - 1 - x; break;
        case 7: sx = W - 1 - y; sy = H - 1 - x; break;
        case 8: sx = W - 1 - y; sy = x; break;
        default: sx = x; sy = y; break;
        }
    }
    int lossPt = 0; // lossless: the point transform (set per scan)

    Image applyOrientation(Image src) const {
        if (orientation == 1)
            return src;
        const int W = src.width(), H = src.height();
        const bool swap = orientation >= 5;
        Image dst(swap ? H : W, swap ? W : H);
        if (dst.isNull())
            return src;
        for (int y = 0; y < dst.height(); ++y) {
            std::uint8_t* d = dst.scanLine(y);
            for (int x = 0; x < dst.width(); ++x, d += 4) {
                int sx = x, sy = y;
                switch (orientation) {
                case 2: sx = W - 1 - x; break;
                case 3: sx = W - 1 - x; sy = H - 1 - y; break;
                case 4: sy = H - 1 - y; break;
                case 5: sx = y; sy = x; break;
                case 6: sx = y; sy = H - 1 - x; break;
                case 7: sx = W - 1 - y; sy = H - 1 - x; break;
                case 8: sx = W - 1 - y; sy = x; break;
                default: break;
                }
                std::memcpy(d, src.scanLine(sy) + sz(sx) * 4u, 4);
            }
        }
        return dst;
    }
};

} // namespace

bool isJpeg(const std::uint8_t* data, std::size_t size) {
    return size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF;
}

Image decodeJpeg(const std::uint8_t* data, std::size_t size, std::string& error, DeepImage* deep) {
    Decoder d(data, size, error);
    if (!d.parse() || !d.reconstructPlanes() || !d.planesComplete())
        return {};
    return d.toImage(deep);
}

} // namespace lmb::detail
