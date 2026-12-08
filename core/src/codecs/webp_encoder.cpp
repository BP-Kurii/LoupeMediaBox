// Own WebP lossless (VP8L) encoder: color indexing (palettes with pixel bundling)
// or subtract-green + predictor (best of the 14 modes per block) + cross-color
// transforms, LZ77 backward references (hash chains), a color cache,
// length-limited prefix codes. Output is a simple RIFF/WEBP/VP8L file.

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdlib>
#include <cstring>

#include "codecs/codecs.h"
#include "codecs/deflate.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

class BitWriter {
public:
    void put(std::uint32_t v, int n) {
        buf_ |= static_cast<std::uint64_t>(v) << count_;
        count_ += n;
        while (count_ >= 8) {
            out.push_back(static_cast<std::uint8_t>(buf_));
            buf_ >>= 8;
            count_ -= 8;
        }
    }
    void flush() {
        if (count_ > 0)
            out.push_back(static_cast<std::uint8_t>(buf_));
        buf_ = 0;
        count_ = 0;
    }
    std::size_t bits() const { return out.size() * 8 + static_cast<std::size_t>(count_); }
    std::vector<std::uint8_t> out;

private:
    std::uint64_t buf_ = 0;
    int count_ = 0;
};

std::uint32_t reverseBits(std::uint32_t code, int len) {
    std::uint32_t r = 0;
    for (int i = 0; i < len; ++i)
        r |= ((code >> i) & 1u) << (len - 1 - i);
    return r;
}

struct Code {
    std::vector<std::uint8_t> lengths;
    std::vector<std::uint32_t> codes; // bit-reversed for the LSB-first writer
};

Code makeCode(const std::vector<std::uint32_t>& freq, int maxBits) {
    Code c;
    c.lengths = limitedHuffmanLengths(freq, maxBits);
    int used = 0;
    for (std::uint8_t l : c.lengths)
        used += l > 0;
    if (used == 1) // a single symbol is coded with zero bits
        for (std::uint8_t& l : c.lengths)
            l = l ? 1 : 0;
    std::array<int, 16> count{};
    for (std::uint8_t l : c.lengths)
        ++count[l];
    count[0] = 0;
    std::array<std::uint32_t, 16> next{};
    std::uint32_t code = 0;
    for (int b = 1; b < 16; ++b) {
        code = (code + static_cast<std::uint32_t>(count[static_cast<std::size_t>(b - 1)])) << 1;
        next[static_cast<std::size_t>(b)] = code;
    }
    c.codes.assign(c.lengths.size(), 0);
    for (std::size_t s = 0; s < c.lengths.size(); ++s)
        if (c.lengths[s])
            c.codes[s] = reverseBits(next[c.lengths[s]]++, c.lengths[s]);
    if (used == 1) // zero-bit code
        for (std::uint8_t& l : c.lengths)
            l = 0;
    return c;
}

constexpr int kCodeLengthOrder[19] = {17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

// Writes a prefix code for `freq` and returns it for encoding the symbols.
Code writeCode(BitWriter& bw, const std::vector<std::uint32_t>& freq) {
    std::vector<int> used;
    for (std::size_t s = 0; s < freq.size(); ++s)
        if (freq[s])
            used.push_back(static_cast<int>(s));
    if (used.size() <= 2 && std::all_of(used.begin(), used.end(), [](int s) { return s < 256; })) {
        // simple code: one or two symbols below 256
        bw.put(1, 1);
        if (used.empty())
            used.push_back(0);
        bw.put(static_cast<std::uint32_t>(used.size() - 1), 1);
        const bool eight = used[0] > 1;
        bw.put(eight ? 1u : 0u, 1);
        bw.put(static_cast<std::uint32_t>(used[0]), eight ? 8 : 1);
        if (used.size() == 2)
            bw.put(static_cast<std::uint32_t>(used[1]), 8);
        Code c;
        c.lengths.assign(freq.size(), 0);
        c.codes.assign(freq.size(), 0);
        if (used.size() == 2) { // symbol order: the lower symbol gets code 0
            const int a = std::min(used[0], used[1]), b = std::max(used[0], used[1]);
            c.lengths[static_cast<std::size_t>(a)] = c.lengths[static_cast<std::size_t>(b)] = 1;
            c.codes[static_cast<std::size_t>(b)] = 1;
        }
        return c;
    }
    std::vector<std::uint32_t> f = freq;
    if (used.size() == 1) // normal code with one symbol: give it a partner so lengths are valid
        f[used[0] == 0 ? 1 : 0] = 1;
    Code code = makeCode(f, 15);
    // run-length encode the code lengths (16 repeats the previous non-zero length)
    std::vector<std::pair<int, int>> ops; // (symbol, extra)
    const std::vector<std::uint8_t>& L = code.lengths;
    int prev = 8;
    for (std::size_t i = 0; i < L.size();) {
        const int v = L[i];
        std::size_t run = 1;
        while (i + run < L.size() && L[i + run] == v)
            ++run;
        std::size_t left = run;
        if (v == 0) {
            while (left >= 11) {
                const std::size_t n = std::min<std::size_t>(left, 138);
                ops.push_back({18, static_cast<int>(n - 11)});
                left -= n;
            }
            if (left >= 3) {
                ops.push_back({17, static_cast<int>(left - 3)});
                left = 0;
            }
            while (left--)
                ops.push_back({0, 0});
        } else {
            if (v != prev) {
                ops.push_back({v, 0});
                --left;
                prev = v;
            }
            while (left >= 3) {
                const std::size_t n = std::min<std::size_t>(left, 6);
                ops.push_back({16, static_cast<int>(n - 3)});
                left -= n;
            }
            while (left--)
                ops.push_back({v, 0});
        }
        i += run;
    }
    std::vector<std::uint32_t> clFreq(19, 0);
    for (const auto& op : ops)
        ++clFreq[static_cast<std::size_t>(op.first)];
    std::vector<int> clUsed;
    for (int s = 0; s < 19; ++s)
        if (clFreq[static_cast<std::size_t>(s)])
            clUsed.push_back(s);
    if (clUsed.size() == 1) // the code length code needs two symbols too
        clFreq[clUsed[0] == 0 ? 1 : 0] = 1;
    const Code cl = makeCode(clFreq, 7);
    int numCl = 19;
    while (numCl > 4 && cl.lengths[static_cast<std::size_t>(kCodeLengthOrder[numCl - 1])] == 0)
        --numCl;
    bw.put(0, 1); // normal code
    bw.put(static_cast<std::uint32_t>(numCl - 4), 4);
    for (int i = 0; i < numCl; ++i)
        bw.put(cl.lengths[static_cast<std::size_t>(kCodeLengthOrder[i])], 3);
    bw.put(0, 1); // max_symbol = alphabet size
    for (const auto& op : ops) {
        bw.put(cl.codes[static_cast<std::size_t>(op.first)], cl.lengths[static_cast<std::size_t>(op.first)]);
        if (op.first == 16) bw.put(static_cast<std::uint32_t>(op.second), 2);
        else if (op.first == 17) bw.put(static_cast<std::uint32_t>(op.second), 3);
        else if (op.first == 18) bw.put(static_cast<std::uint32_t>(op.second), 7);
    }
    return code;
}

// LZ77 prefix coding of lengths and distances (RFC 9649 section 5.2.2).
void prefixEncode(int value, int& code, int& extraBits, int& extraValue) {
    if (value <= 4) { // values 1..4: codes 0..3
        code = value - 1;
        extraBits = extraValue = 0;
        return;
    }
    const int v = value - 1;
    int highest = 31;
    while (!((v >> highest) & 1))
        --highest;
    const int second = (v >> (highest - 1)) & 1;
    extraBits = highest - 1;
    extraValue = v & ((1 << extraBits) - 1);
    code = 2 * highest + second;
}

struct Symbol {
    std::uint32_t argb; // literal
    int length;         // 0 = literal
    int distCode;       // plane code for backward references
};

// Entropy-codes one image (one prefix group); `cacheBits` > 0: with a color cache of 2^cacheBits.
void encodeImage(BitWriter& bw, const std::vector<std::uint32_t>& px, int w, int h, bool main, int effort, int cacheBits = 0) {
    if (cacheBits > 0) {
        bw.put(1, 1);
        bw.put(static_cast<std::uint32_t>(cacheBits), 4);
    } else {
        bw.put(0, 1); // no color cache
    }
    // the color cache as the decoder keeps it: every pixel produced goes in
    std::vector<std::uint32_t> cache(cacheBits > 0 ? std::size_t{1} << cacheBits : 0, 0);
    auto cacheKey = [&](std::uint32_t argb) { return static_cast<std::size_t>((0x1e35a7bdu * argb) >> (32 - cacheBits)); };
    // LZ77 with hash chains on pixel pairs
    const std::size_t n = px.size();
    std::vector<Symbol> syms;
    syms.reserve(n);
    std::vector<std::uint32_t> symPos; // the pixel where each symbol starts (for the meta prefix codes)
    symPos.reserve(n);
    constexpr int kHashBits = 16;
    std::vector<std::int32_t> head(std::size_t{1} << kHashBits, -1), prev(n, -1);
    auto hash = [&](std::size_t i) {
        return static_cast<std::size_t>(((px[i] * 0x9E3779B1u) ^ (px[i + 1] * 0x85EBCA77u)) >> (32 - kHashBits));
    };
    const int maxChain = effort <= 0 ? 0 : 8 << std::min(effort, 6);
    const std::size_t maxDist = (std::size_t{1} << 20) - 120;
    std::size_t i = 0;
    while (i < n) {
        int bestLen = 0;
        std::size_t bestDist = 0;
        if (maxChain > 0 && i + 1 < n) {
            const std::size_t hv = hash(i);
            int chain = maxChain;
            for (std::int32_t c = head[hv]; c >= 0 && chain-- > 0; c = prev[static_cast<std::size_t>(c)]) {
                const std::size_t d = i - static_cast<std::size_t>(c);
                if (d > maxDist)
                    break;
                std::size_t len = 0;
                const std::size_t maxLen = std::min<std::size_t>(4096, n - i);
                while (len < maxLen && px[static_cast<std::size_t>(c) + len] == px[i + len])
                    ++len;
                if (static_cast<int>(len) > bestLen) {
                    bestLen = static_cast<int>(len);
                    bestDist = d;
                    if (len == maxLen)
                        break;
                }
            }
        }
        // also try "same as the pixel above" (distance code 1)
        if (i >= static_cast<std::size_t>(w)) {
            std::size_t len = 0;
            const std::size_t maxLen = std::min<std::size_t>(4096, n - i);
            while (len < maxLen && px[i - static_cast<std::size_t>(w) + len] == px[i + len])
                ++len;
            if (static_cast<int>(len) >= bestLen && len >= 3) {
                bestLen = static_cast<int>(len);
                bestDist = static_cast<std::size_t>(w);
            }
        }
        const int step = bestLen >= 3 ? bestLen : 1;
        if (bestLen >= 3) {
            // the plane codes 1 (above) and 2 (left) are cheap; everything else: distance + 120
            int distCode = static_cast<int>(bestDist) + 120;
            if (bestDist == static_cast<std::size_t>(w))
                distCode = 1;
            else if (bestDist == 1)
                distCode = 2;
            syms.push_back({0, bestLen, distCode});
            symPos.push_back(static_cast<std::uint32_t>(i));
        } else if (cacheBits > 0 && cache[cacheKey(px[i])] == px[i]) {
            syms.push_back({static_cast<std::uint32_t>(cacheKey(px[i])), -1, 0}); // a cache hit
            symPos.push_back(static_cast<std::uint32_t>(i));
        } else {
            syms.push_back({px[i], 0, 0});
            symPos.push_back(static_cast<std::uint32_t>(i));
        }
        if (cacheBits > 0)
            for (int k = 0; k < step; ++k)
                cache[cacheKey(px[i + static_cast<std::size_t>(k)])] = px[i + static_cast<std::size_t>(k)];
        for (int k = 0; k < step; ++k, ++i)
            if (i + 1 < n) {
                const std::size_t hv = hash(i);
                prev[i] = head[hv];
                head[hv] = static_cast<std::int32_t>(i);
            }
    }

    // statistics per symbol group: one group, or (meta prefix codes) tiles clustered into groups
    const std::size_t cacheSize = cache.size();
    struct Histo {
        std::vector<std::uint32_t> f[5];
        explicit Histo(std::size_t cacheSize) : f{std::vector<std::uint32_t>(256 + 24 + cacheSize, 0), std::vector<std::uint32_t>(256, 0),
                                                   std::vector<std::uint32_t>(256, 0), std::vector<std::uint32_t>(256, 0), std::vector<std::uint32_t>(40, 0)} {}
        void add(const Symbol& s) {
            if (s.length < 0) {
                ++f[0][256 + 24 + s.argb];
            } else if (!s.length) {
                ++f[0][(s.argb >> 8) & 0xFF];
                ++f[1][(s.argb >> 16) & 0xFF];
                ++f[2][s.argb & 0xFF];
                ++f[3][s.argb >> 24];
            } else {
                int c, eb, ev;
                prefixEncode(s.length, c, eb, ev);
                ++f[0][static_cast<std::size_t>(256 + c)];
                prefixEncode(s.distCode, c, eb, ev);
                ++f[4][static_cast<std::size_t>(c)];
            }
        }
        void merge(const Histo& o) {
            for (int k = 0; k < 5; ++k)
                for (std::size_t i = 0; i < f[k].size(); ++i)
                    f[k][i] += o.f[k][i];
        }
        // the bits of coding `t` with this histogram's code (entropy estimate, unseen symbols cost a lot)
        double crossBits(const Histo& t) const {
            double bits = 0;
            for (int k = 0; k < 5; ++k) {
                double total = 0;
                for (std::uint32_t v : f[k])
                    total += v;
                for (std::size_t i = 0; i < f[k].size(); ++i)
                    if (t.f[k][i])
                        bits += t.f[k][i] * std::log2((total + 1.0) / (f[k][i] + 0.05));
            }
            return bits;
        }
        double ownBits() const { // its entropy plus a rough code header (5 bits per used symbol)
            double bits = 0;
            for (int k = 0; k < 5; ++k) {
                double total = 0;
                for (std::uint32_t v : f[k])
                    total += v;
                for (std::uint32_t v : f[k])
                    if (v)
                        bits += v * std::log2(total / v) + 5;
            }
            return bits;
        }
    };
    int groupBits = 0;
    std::vector<int> tileGroup; // per tile
    int tilesX = 1, groups = 1;
    if (main && effort >= 4 && n >= 128 * 128) {
        groupBits = n >= 1024 * 1024 ? 6 : 5;
        const int tile = 1 << groupBits;
        tilesX = (w + tile - 1) >> groupBits;
        const int tilesY = (h + tile - 1) >> groupBits;
        const std::size_t tiles = static_cast<std::size_t>(tilesX) * static_cast<std::size_t>(tilesY);
        std::vector<Histo> th(tiles, Histo(cacheSize));
        for (std::size_t k = 0; k < syms.size(); ++k) {
            const std::uint32_t pos = symPos[k];
            const int x = static_cast<int>(pos % static_cast<std::uint32_t>(w)), y = static_cast<int>(pos / static_cast<std::uint32_t>(w));
            th[static_cast<std::size_t>(y >> groupBits) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(x >> groupBits)].add(syms[k]);
        }
        // k-means on the tile histograms (k centers spread over the image), a few rounds
        const int k = static_cast<int>(std::min<std::size_t>(effort >= 7 ? 24 : 12, tiles));
        std::vector<Histo> centers;
        for (int c = 0; c < k; ++c)
            centers.push_back(th[static_cast<std::size_t>(c) * tiles / static_cast<std::size_t>(k)]);
        tileGroup.assign(tiles, 0);
        for (int round = 0; round < 4; ++round) {
            for (std::size_t t = 0; t < tiles; ++t) {
                double best = 1e300;
                for (int c = 0; c < k; ++c)
                    if (const double b = centers[static_cast<std::size_t>(c)].crossBits(th[t]); b < best) {
                        best = b;
                        tileGroup[t] = c;
                    }
            }
            std::vector<Histo> next(static_cast<std::size_t>(k), Histo(cacheSize));
            for (std::size_t t = 0; t < tiles; ++t)
                next[static_cast<std::size_t>(tileGroup[t])].merge(th[t]);
            centers = std::move(next);
        }
        // compact the used groups
        std::vector<int> remap(static_cast<std::size_t>(k), -1);
        groups = 0;
        for (int& g : tileGroup) {
            if (remap[static_cast<std::size_t>(g)] < 0)
                remap[static_cast<std::size_t>(g)] = groups++;
            g = remap[static_cast<std::size_t>(g)];
        }
        // worth it only when it is really smaller: both measured exactly (code headers and the
        // entropy image written to a scratch writer, plus the symbols' code lengths)
        auto measure = [&](int nGroups, const std::vector<int>* tg) {
            std::vector<Histo> hs(static_cast<std::size_t>(nGroups), Histo(cacheSize));
            for (std::size_t s2 = 0; s2 < syms.size(); ++s2) {
                std::size_t g = 0;
                if (tg) {
                    const std::uint32_t pos = symPos[s2];
                    const int x = static_cast<int>(pos % static_cast<std::uint32_t>(w)), y = static_cast<int>(pos / static_cast<std::uint32_t>(w));
                    g = static_cast<std::size_t>((*tg)[static_cast<std::size_t>(y >> groupBits) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(x >> groupBits)]);
                }
                hs[g].add(syms[s2]);
            }
            BitWriter scratch;
            if (tg) {
                std::vector<std::uint32_t> entropy(tg->size());
                for (std::size_t t = 0; t < tg->size(); ++t)
                    entropy[t] = 0xFF000000u | (static_cast<std::uint32_t>((*tg)[t] >> 8) << 16) | (static_cast<std::uint32_t>((*tg)[t] & 0xFF) << 8);
                encodeImage(scratch, entropy, tilesX, static_cast<int>(tg->size()) / tilesX, false, effort);
            }
            std::size_t total = 0;
            for (const Histo& hg : hs)
                for (int a2 = 0; a2 < 5; ++a2) {
                    const Code c = writeCode(scratch, hg.f[a2]);
                    for (std::size_t i2 = 0; i2 < hg.f[a2].size(); ++i2)
                        total += static_cast<std::size_t>(hg.f[a2][i2]) * c.lengths[i2];
                }
            return total + scratch.bits(); // (the extra bits of lengths/distances are the same both ways)
        };
        if (groups <= 1 || measure(groups, &tileGroup) >= measure(1, nullptr)) {
            groupBits = 0;
            groups = 1;
            tileGroup.clear();
        }
    }
    if (main) {
        if (groupBits > 0) {
            bw.put(1, 1);
            bw.put(static_cast<std::uint32_t>(groupBits - 2), 3);
            const int tilesY = (h + (1 << groupBits) - 1) >> groupBits;
            std::vector<std::uint32_t> entropy(tileGroup.size());
            for (std::size_t t = 0; t < tileGroup.size(); ++t) // (the group in red and green)
                entropy[t] = 0xFF000000u | (static_cast<std::uint32_t>(tileGroup[t] >> 8) << 16) | (static_cast<std::uint32_t>(tileGroup[t] & 0xFF) << 8);
            encodeImage(bw, entropy, tilesX, tilesY, false, effort);
        } else {
            bw.put(0, 1); // no meta prefix codes
        }
    }
    std::vector<Histo> hist(static_cast<std::size_t>(groups), Histo(cacheSize));
    auto groupOf = [&](std::size_t k) -> std::size_t {
        if (groupBits == 0)
            return 0;
        const std::uint32_t pos = symPos[k];
        const int x = static_cast<int>(pos % static_cast<std::uint32_t>(w)), y = static_cast<int>(pos / static_cast<std::uint32_t>(w));
        return static_cast<std::size_t>(tileGroup[static_cast<std::size_t>(y >> groupBits) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(x >> groupBits)]);
    };
    for (std::size_t k = 0; k < syms.size(); ++k)
        hist[groupOf(k)].add(syms[k]);
    struct Codes {
        Code g, r, b, a, d;
    };
    std::vector<Codes> codes;
    for (const Histo& hg : hist)
        codes.push_back({writeCode(bw, hg.f[0]), writeCode(bw, hg.f[1]), writeCode(bw, hg.f[2]), writeCode(bw, hg.f[3]), writeCode(bw, hg.f[4])});
    for (std::size_t k = 0; k < syms.size(); ++k) {
        const Symbol& s = syms[k];
        const Codes& cs = codes[groupOf(k)];
        const Code &cg = cs.g, &cr = cs.r, &cb = cs.b, &ca = cs.a, &cd = cs.d;
        if (s.length < 0) {
            const std::size_t c = 256 + 24 + s.argb;
            bw.put(cg.codes[c], cg.lengths[c]);
        } else if (!s.length) {
            const std::size_t g = (s.argb >> 8) & 0xFF, r = (s.argb >> 16) & 0xFF, b = s.argb & 0xFF, a = s.argb >> 24;
            bw.put(cg.codes[g], cg.lengths[g]);
            bw.put(cr.codes[r], cr.lengths[r]);
            bw.put(cb.codes[b], cb.lengths[b]);
            bw.put(ca.codes[a], ca.lengths[a]);
        } else {
            int c, eb, ev;
            prefixEncode(s.length, c, eb, ev);
            bw.put(cg.codes[static_cast<std::size_t>(256 + c)], cg.lengths[static_cast<std::size_t>(256 + c)]);
            bw.put(static_cast<std::uint32_t>(ev), eb);
            prefixEncode(s.distCode, c, eb, ev);
            bw.put(cd.codes[static_cast<std::size_t>(c)], cd.lengths[static_cast<std::size_t>(c)]);
            bw.put(static_cast<std::uint32_t>(ev), eb);
        }
    }
    (void)h;
}

std::uint32_t subPixels(std::uint32_t a, std::uint32_t b) {
    const std::uint32_t ag = 0x00FF00FFu + (a & 0xFF00FF00u) - (b & 0xFF00FF00u);
    const std::uint32_t rb = 0xFF00FF00u + (a & 0x00FF00FFu) - (b & 0x00FF00FFu);
    return (ag & 0xFF00FF00u) | (rb & 0x00FF00FFu);
}

std::uint8_t ch(std::uint32_t p, int s) { return static_cast<std::uint8_t>(p >> s); }
std::uint32_t average2(std::uint32_t a, std::uint32_t b) { return (((a ^ b) & 0xFEFEFEFEu) >> 1) + (a & b); }

std::uint32_t predict(int mode, std::uint32_t L, std::uint32_t T, std::uint32_t TR, std::uint32_t TL) {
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
    case 11: {
        int pl = 0, pt = 0;
        for (int s = 0; s < 32; s += 8) {
            const int p = ch(L, s) + ch(T, s) - ch(TL, s);
            pl += std::abs(p - ch(L, s));
            pt += std::abs(p - ch(T, s));
        }
        return pl < pt ? L : T;
    }
    case 12: {
        std::uint32_t r = 0;
        for (int s = 0; s < 32; s += 8)
            r |= static_cast<std::uint32_t>(std::clamp(ch(L, s) + ch(T, s) - ch(TL, s), 0, 255)) << s;
        return r;
    }
    default: {
        const std::uint32_t a = average2(L, T);
        std::uint32_t r = 0;
        for (int s = 0; s < 32; s += 8)
            r |= static_cast<std::uint32_t>(std::clamp(ch(a, s) + (ch(a, s) - ch(TL, s)) / 2, 0, 255)) << s;
        return r;
    }
    }
}

} // namespace

namespace {

int transformDelta(std::uint8_t t, std::uint8_t c) { return (static_cast<int>(static_cast<std::int8_t>(t)) * static_cast<std::int8_t>(c)) >> 5; }

// The cross-color transform (RFC 9649 4.2): per tile the multipliers that make the red and
// blue residuals smallest; applies them to `px` and returns the transform image.
std::vector<std::uint32_t> crossColor(std::vector<std::uint32_t>& px, int w, int h, int bits, int& tw, int& th) {
    const int tile = 1 << bits;
    tw = (w + tile - 1) >> bits;
    th = (h + tile - 1) >> bits;
    std::vector<std::uint32_t> out(static_cast<std::size_t>(tw) * static_cast<std::size_t>(th));
    static constexpr int coarse[] = {-32, -24, -16, -12, -8, -4, -2, 0, 2, 4, 8, 12, 16, 24, 32};
    auto absByte = [](int v) { v &= 0xFF; return v < 128 ? v : 256 - v; };
    for (int ty = 0; ty < th; ++ty)
        for (int tx = 0; tx < tw; ++tx) {
            const int x0 = tx * tile, y0 = ty * tile, x1 = std::min(w, x0 + tile), y1 = std::min(h, y0 + tile);
            auto cost = [&](int g2r, int g2b, int r2b, bool red) {
                std::uint64_t c = 0;
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x) {
                        const std::uint32_t p = px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
                        const auto r = static_cast<std::uint8_t>(p >> 16), g = static_cast<std::uint8_t>(p >> 8), b = static_cast<std::uint8_t>(p);
                        if (red)
                            c += static_cast<std::uint64_t>(absByte(r - transformDelta(static_cast<std::uint8_t>(g2r), g)));
                        else
                            c += static_cast<std::uint64_t>(
                                absByte(b - transformDelta(static_cast<std::uint8_t>(g2b), g) - transformDelta(static_cast<std::uint8_t>(r2b), r)));
                    }
                return c;
            };
            // coarse values, then the neighbors of the best
            auto best1 = [&](auto&& f) {
                int best = 0;
                std::uint64_t bc = f(0);
                for (int v : coarse)
                    if (const std::uint64_t c = f(v); c < bc) {
                        bc = c;
                        best = v;
                    }
                for (int d = -3; d <= 3; ++d)
                    if (const int v = best + d; v >= -128 && v <= 127)
                        if (const std::uint64_t c = f(v); c < bc) {
                            bc = c;
                            best = v;
                        }
                return best;
            };
            const int g2r = best1([&](int v) { return cost(v, 0, 0, true); });
            const int g2b = best1([&](int v) { return cost(0, v, 0, false); });
            const int r2b = best1([&](int v) { return cost(0, g2b, v, false); });
            out[static_cast<std::size_t>(ty) * static_cast<std::size_t>(tw) + static_cast<std::size_t>(tx)] =
                0xFF000000u | (static_cast<std::uint32_t>(r2b & 0xFF) << 16) | (static_cast<std::uint32_t>(g2b & 0xFF) << 8) |
                static_cast<std::uint32_t>(g2r & 0xFF);
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    std::uint32_t& p = px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
                    const auto r = static_cast<std::uint8_t>(p >> 16), g = static_cast<std::uint8_t>(p >> 8), b = static_cast<std::uint8_t>(p);
                    const int nr = r - transformDelta(static_cast<std::uint8_t>(g2r), g);
                    const int nb = b - transformDelta(static_cast<std::uint8_t>(g2b), g) - transformDelta(static_cast<std::uint8_t>(r2b), r);
                    p = (p & 0xFF00FF00u) | (static_cast<std::uint32_t>(nr & 0xFF) << 16) | static_cast<std::uint32_t>(nb & 0xFF);
                }
        }
    return out;
}

// One variant of the bitstream: with a palette (color indexing) or with subtract green,
// predictor and cross color; `cacheBits` for the main image's color cache.
std::vector<std::uint8_t> encodeVariant(std::vector<std::uint32_t> px, int w, int h, bool alpha, int effort,
                                        const std::vector<std::uint32_t>* palette, int cacheBits) {
    const std::size_t n = px.size();
    BitWriter bw;
    bw.put(0x2F, 8);
    bw.put(static_cast<std::uint32_t>(w - 1), 14);
    bw.put(static_cast<std::uint32_t>(h - 1), 14);
    bw.put(alpha ? 1u : 0u, 1);
    bw.put(0, 3);
    int width = w; // the main image's width after the transforms

    if (palette) {
        // transform 3: color indexing; small palettes bundle several indexes into one pixel
        const std::size_t size = palette->size();
        bw.put(1, 1);
        bw.put(3, 2);
        bw.put(static_cast<std::uint32_t>(size - 1), 8);
        std::vector<std::uint32_t> table(size);
        for (std::size_t i = 0; i < size; ++i) // (subtraction coded: each entry minus the one before)
            table[i] = i == 0 ? (*palette)[0] : subPixels((*palette)[i], (*palette)[i - 1]);
        encodeImage(bw, table, static_cast<int>(size), 1, false, effort);
        const int widthBits = size <= 2 ? 3 : size <= 4 ? 2 : size <= 16 ? 1 : 0;
        width = (w + (1 << widthBits) - 1) >> widthBits;
        std::vector<std::uint32_t> packed(static_cast<std::size_t>(width) * static_cast<std::size_t>(h), 0xFF000000u);
        const int bitsPer = 8 >> widthBits;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::uint32_t c = px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
                const auto idx = static_cast<std::uint32_t>(std::lower_bound(palette->begin(), palette->end(), c) - palette->begin());
                std::uint32_t& q = packed[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x >> widthBits)];
                q |= idx << (8 + (x & ((1 << widthBits) - 1)) * bitsPer);
            }
        px = std::move(packed);
    } else {
        // transform 1: subtract green
        bw.put(1, 1);
        bw.put(2, 2);
        for (std::uint32_t& p : px) {
            const std::uint32_t g = (p >> 8) & 0xFF;
            p = (p & 0xFF00FF00u) | ((((p >> 16) & 0xFF) - g) & 0xFF) << 16 | (((p & 0xFF) - g) & 0xFF);
        }

        // transform 2: predictor, best mode per 16x16 block (smallest sum of absolute residuals)
        constexpr int bits = 4;
        const int bw16 = (w + 15) >> bits, bh16 = (h + 15) >> bits;
        std::vector<std::uint32_t> modes(static_cast<std::size_t>(bw16) * static_cast<std::size_t>(bh16), 0xFF000000u);
        auto neighbors = [&](const std::vector<std::uint32_t>& src, int x, int y, std::uint32_t& L, std::uint32_t& T, std::uint32_t& TR,
                             std::uint32_t& TL) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
            L = src[i - 1];
            T = src[i - static_cast<std::size_t>(w)];
            TL = src[i - static_cast<std::size_t>(w) - 1];
            TR = x == w - 1 ? src[static_cast<std::size_t>(y) * static_cast<std::size_t>(w)] : src[i - static_cast<std::size_t>(w) + 1];
        };
        for (int by = 0; by < bh16; ++by)
            for (int bx = 0; bx < bw16; ++bx) {
                int bestMode = 11;
                std::uint64_t bestCost = ~std::uint64_t{0};
                for (int mode = 0; mode < 14; ++mode) {
                    std::uint64_t cost = 0;
                    for (int y = by * 16; y < std::min(h, by * 16 + 16); ++y)
                        for (int x = bx * 16; x < std::min(w, bx * 16 + 16); ++x) {
                            if (x == 0 || y == 0)
                                continue;
                            std::uint32_t L, T, TR, TL;
                            neighbors(px, x, y, L, T, TR, TL);
                            const std::uint32_t r = subPixels(px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)],
                                                              predict(mode, L, T, TR, TL));
                            for (int sh = 0; sh < 32; sh += 8) {
                                const int v = ch(r, sh);
                                cost += static_cast<std::uint64_t>(v < 128 ? v : 256 - v);
                            }
                        }
                    if (cost < bestCost) {
                        bestCost = cost;
                        bestMode = mode;
                    }
                }
                modes[static_cast<std::size_t>(by) * static_cast<std::size_t>(bw16) + static_cast<std::size_t>(bx)] =
                    0xFF000000u | (static_cast<std::uint32_t>(bestMode) << 8);
            }
        std::vector<std::uint32_t> residual(n);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
                std::uint32_t pred;
                if (y == 0)
                    pred = x == 0 ? 0xFF000000u : px[i - 1];
                else if (x == 0)
                    pred = px[i - static_cast<std::size_t>(w)];
                else {
                    std::uint32_t L, T, TR, TL;
                    neighbors(px, x, y, L, T, TR, TL);
                    const int mode = static_cast<int>(
                        (modes[static_cast<std::size_t>(y >> bits) * static_cast<std::size_t>(bw16) + static_cast<std::size_t>(x >> bits)] >> 8) & 0xF);
                    pred = predict(mode, L, T, TR, TL);
                }
                residual[i] = subPixels(px[i], pred);
            }
        bw.put(1, 1);
        bw.put(0, 2);
        bw.put(bits - 2, 3);
        encodeImage(bw, modes, bw16, bh16, false, effort);
        px = std::move(residual);

        // transform 3: cross color on the residuals (32 x 32 tiles)
        if (effort >= 3) {
            constexpr int ccBits = 5;
            int tw = 0, th = 0;
            const std::vector<std::uint32_t> cc = crossColor(px, w, h, ccBits, tw, th);
            bw.put(1, 1);
            bw.put(1, 2);
            bw.put(ccBits - 2, 3);
            encodeImage(bw, cc, tw, th, false, effort);
        }
    }
    bw.put(0, 1); // no more transforms
    encodeImage(bw, px, width, h, true, effort, cacheBits);
    bw.flush();
    return std::move(bw.out);
}

} // namespace

std::vector<std::uint8_t> encodeWebpLossless(const Image& image, int effort) {
    const int w = image.width(), h = image.height();
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<std::uint32_t> px(n);
    bool alpha = false;
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* p = image.scanLine(y);
        for (int x = 0; x < w; ++x, p += 4) {
            const std::uint8_t a = p[3];
            alpha = alpha || a != 255;
            px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] =
                (std::uint32_t{a} << 24) | (std::uint32_t{unpremultiply(p[2], a)} << 16) |
                (std::uint32_t{unpremultiply(p[1], a)} << 8) | unpremultiply(p[0], a);
        }
    }
    // up to 256 colors: a palette
    std::vector<std::uint32_t> palette;
    {
        std::vector<std::uint32_t> sorted(px);
        std::sort(sorted.begin(), sorted.end());
        sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
        if (sorted.size() <= 256)
            palette = std::move(sorted);
    }
    // the variants worth trying at this effort; the smallest wins
    std::vector<std::uint8_t> best;
    auto consider = [&](std::vector<std::uint8_t> v) {
        if (best.empty() || v.size() < best.size())
            best = std::move(v);
    };
    const int cache = effort >= 2 ? 10 : 0;
    if (!palette.empty()) {
        consider(encodeVariant(px, w, h, alpha, effort, &palette, 0));
        if (effort >= 5)
            consider(encodeVariant(px, w, h, alpha, effort, &palette, cache));
    }
    if (palette.empty() || effort >= 7)
        consider(encodeVariant(px, w, h, alpha, effort, nullptr, cache));
    if (effort >= 8 && cache > 0)
        consider(encodeVariant(px, w, h, alpha, effort, nullptr, 0));

    std::vector<std::uint8_t> out = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P', 'V', 'P', '8', 'L'};
    auto le32 = [&](std::uint32_t v, std::size_t at) {
        out[at] = static_cast<std::uint8_t>(v);
        out[at + 1] = static_cast<std::uint8_t>(v >> 8);
        out[at + 2] = static_cast<std::uint8_t>(v >> 16);
        out[at + 3] = static_cast<std::uint8_t>(v >> 24);
    };
    out.resize(20);
    le32(static_cast<std::uint32_t>(best.size()), 16);
    out.insert(out.end(), best.begin(), best.end());
    if (out.size() & 1)
        out.push_back(0);
    le32(static_cast<std::uint32_t>(out.size() - 8), 4);
    return out;
}

} // namespace lmb::detail
