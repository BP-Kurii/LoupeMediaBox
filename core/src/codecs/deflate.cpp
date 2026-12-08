// Deflate (RFC 1951) compression: LZ77 with hash chains, package-merge Huffman codes, and
// per block the smallest of dynamic, fixed or stored. Used by PNG, TIFF, ZIP and WebP.

#include "codecs/deflate.h"

#include <algorithm>
#include <array>
#include <iterator>

#include "codecs/checksum.h"
#include "codecs/deflate_tables.h"
#include "codecs/inflate.h"

namespace lmb::detail {

namespace {

constexpr std::size_t kWindow = 32768;
constexpr std::size_t kWindowMask = kWindow - 1;
constexpr int kMinMatch = 3;
constexpr int kMaxMatch = 258;
constexpr int kHashBits = 15;
constexpr std::size_t kHashSize = std::size_t{1} << kHashBits;
constexpr std::size_t kBlockSymbols = 1u << 15; // symbols per block

struct LevelConfig {
    int maxChain;   // how many earlier positions are tried
    int niceLength; // stop searching at this length
    bool lazy;      // try one position later before taking a match
};

LevelConfig configFor(int level) {
    static constexpr std::array<LevelConfig, 10> table = {{
        {0, 0, false},      {4, 8, false},     {8, 16, false},   {16, 32, false}, {16, 32, true},
        {32, 64, true},     {128, 128, true},  {256, 128, true}, {1024, 258, true}, {4096, 258, true},
    }};
    return table[static_cast<std::size_t>(std::clamp(level, 0, 9))];
}

// LSB-first bit writer.
class BitWriter {
public:
    void put(std::uint32_t value, int bits) {
        buf_ |= static_cast<std::uint64_t>(value) << count_;
        count_ += bits;
        while (count_ >= 8) {
            out.push_back(static_cast<std::uint8_t>(buf_));
            buf_ >>= 8;
            count_ -= 8;
        }
    }
    void alignToByte() {
        if (count_ > 0)
            put(0, 8 - count_);
    }
    std::vector<std::uint8_t> out;

private:
    std::uint64_t buf_ = 0;
    int count_ = 0;
};

struct Symbol {
    std::uint16_t litLen; // literal byte, or match length when dist > 0
    std::uint16_t dist;
};

// length 3..258 -> (code index 0..28, extra bits value)
struct LengthCode {
    std::uint8_t index;
    std::uint8_t extraValue;
};
const std::array<LengthCode, 259>& lengthCodes() {
    static const std::array<LengthCode, 259> t = [] {
        std::array<LengthCode, 259> a{};
        for (std::size_t i = 0; i < 29; ++i) {
            const int span = 1 << kLenExtra[i];
            for (int e = 0; e < span; ++e) {
                const int len = kLenBase[i] + e;
                if (len <= kMaxMatch)
                    a[static_cast<std::size_t>(len)] = {static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(e)};
            }
        }
        a[258] = {28, 0}; // 258 has its own code
        return a;
    }();
    return t;
}

int distanceIndex(int dist) {
    int i = 29;
    while (kDistBase[static_cast<std::size_t>(i)] > dist)
        --i;
    return i;
}

std::uint32_t reverseBits(std::uint32_t code, int len) {
    std::uint32_t r = 0;
    for (int i = 0; i < len; ++i)
        r |= ((code >> i) & 1u) << (len - 1 - i);
    return r;
}

// Canonical codes for the given lengths, already bit-reversed for the LSB-first writer.
std::vector<std::uint32_t> canonicalCodes(const std::vector<std::uint8_t>& lengths) {
    std::array<int, 16> count{};
    for (std::uint8_t l : lengths)
        ++count[l];
    count[0] = 0;
    std::array<std::uint32_t, 16> next{};
    std::uint32_t code = 0;
    for (std::size_t b = 1; b < 16; ++b) {
        code = (code + static_cast<std::uint32_t>(count[b - 1])) << 1;
        next[b] = code;
    }
    std::vector<std::uint32_t> codes(lengths.size(), 0);
    for (std::size_t s = 0; s < lengths.size(); ++s)
        if (lengths[s])
            codes[s] = reverseBits(next[lengths[s]]++, lengths[s]);
    return codes;
}

struct Tree {
    std::vector<std::uint8_t> lengths;
    std::vector<std::uint32_t> codes;
};

Tree makeTree(std::vector<std::uint8_t> lengths) {
    Tree t;
    t.codes = canonicalCodes(lengths);
    t.lengths = std::move(lengths);
    return t;
}

const Tree& fixedLitTree() {
    static const Tree t = [] {
        std::vector<std::uint8_t> l(288);
        for (std::size_t i = 0; i < 288; ++i)
            l[i] = static_cast<std::uint8_t>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
        return makeTree(l);
    }();
    return t;
}

const Tree& fixedDistTree() {
    static const Tree t = makeTree(std::vector<std::uint8_t>(30, 5));
    return t;
}

// ---- dynamic block header (code lengths, run-length coded) ----
struct HeaderPlan {
    std::vector<std::pair<std::uint8_t, std::uint8_t>> ops; // (symbol 0..18, extra value)
    Tree clTree;
    int hlit = 0, hdist = 0, hclen = 0;
    std::size_t bits = 0;
};

HeaderPlan planHeader(const std::vector<std::uint8_t>& litLens, const std::vector<std::uint8_t>& distLens) {
    HeaderPlan p;
    int nlit = 286;
    while (nlit > 257 && litLens[static_cast<std::size_t>(nlit - 1)] == 0)
        --nlit;
    int ndist = 30;
    while (ndist > 1 && distLens[static_cast<std::size_t>(ndist - 1)] == 0)
        --ndist;
    p.hlit = nlit;
    p.hdist = ndist;
    std::vector<std::uint8_t> all(litLens.begin(), litLens.begin() + nlit);
    all.insert(all.end(), distLens.begin(), distLens.begin() + ndist);

    for (std::size_t i = 0; i < all.size();) {
        const std::uint8_t v = all[i];
        std::size_t run = 1;
        while (i + run < all.size() && all[i + run] == v)
            ++run;
        std::size_t left = run;
        if (v == 0) {
            while (left >= 11) {
                const std::size_t n = std::min<std::size_t>(left, 138);
                p.ops.push_back({std::uint8_t{18}, static_cast<std::uint8_t>(n - 11)});
                left -= n;
            }
            if (left >= 3) {
                p.ops.push_back({std::uint8_t{17}, static_cast<std::uint8_t>(left - 3)});
                left = 0;
            }
        } else {
            p.ops.push_back({v, std::uint8_t{0}});
            --left;
            while (left >= 3) {
                const std::size_t n = std::min<std::size_t>(left, 6);
                p.ops.push_back({std::uint8_t{16}, static_cast<std::uint8_t>(n - 3)});
                left -= n;
            }
        }
        while (left-- > 0)
            p.ops.push_back({v, std::uint8_t{0}});
        i += run;
    }

    std::vector<std::uint32_t> clFreq(19, 0);
    for (const auto& op : p.ops)
        ++clFreq[op.first];
    p.clTree = makeTree(limitedHuffmanLengths(clFreq, 7));
    int hclen = 19;
    while (hclen > 4 && p.clTree.lengths[kCodeLengthOrder[static_cast<std::size_t>(hclen - 1)]] == 0)
        --hclen;
    p.hclen = hclen;

    p.bits = 5 + 5 + 4 + 3u * static_cast<std::size_t>(hclen);
    for (const auto& op : p.ops) {
        p.bits += p.clTree.lengths[op.first];
        p.bits += op.first == 16 ? 2u : op.first == 17 ? 3u : op.first == 18 ? 7u : 0u;
    }
    return p;
}

std::size_t dataBits(const std::vector<Symbol>& syms, const Tree& lit, const Tree& dist) {
    const auto& lc = lengthCodes();
    std::size_t bits = lit.lengths[256];
    for (const Symbol& s : syms) {
        if (s.dist == 0) {
            bits += lit.lengths[s.litLen];
        } else {
            const LengthCode c = lc[s.litLen];
            bits += std::size_t{lit.lengths[257u + c.index]} + kLenExtra[c.index];
            const auto di = static_cast<std::size_t>(distanceIndex(s.dist));
            bits += std::size_t{dist.lengths[di]} + kDistExtra[di];
        }
    }
    return bits;
}

void writeData(BitWriter& bw, const std::vector<Symbol>& syms, const Tree& lit, const Tree& dist) {
    const auto& lc = lengthCodes();
    for (const Symbol& s : syms) {
        if (s.dist == 0) {
            bw.put(lit.codes[s.litLen], lit.lengths[s.litLen]);
            continue;
        }
        const LengthCode c = lc[s.litLen];
        bw.put(lit.codes[257u + c.index], lit.lengths[257u + c.index]);
        if (kLenExtra[c.index])
            bw.put(c.extraValue, kLenExtra[c.index]);
        const auto di = static_cast<std::size_t>(distanceIndex(s.dist));
        bw.put(dist.codes[di], dist.lengths[di]);
        if (kDistExtra[di])
            bw.put(static_cast<std::uint32_t>(s.dist - kDistBase[di]), kDistExtra[di]);
    }
    bw.put(lit.codes[256], lit.lengths[256]);
}

// Emits one block, choosing the smallest of dynamic, fixed and stored.
void emitBlock(BitWriter& bw, const std::vector<Symbol>& syms, const std::uint8_t* raw, std::size_t rawLen, bool last) {
    std::vector<std::uint32_t> litFreq(286, 0), distFreq(30, 0);
    const auto& lc = lengthCodes();
    for (const Symbol& s : syms) {
        if (s.dist == 0) {
            ++litFreq[s.litLen];
        } else {
            ++litFreq[257u + lc[s.litLen].index];
            ++distFreq[static_cast<std::size_t>(distanceIndex(s.dist))];
        }
    }
    litFreq[256] = 1;
    std::vector<std::uint8_t> distLens = limitedHuffmanLengths(distFreq, 15);
    if (std::all_of(distLens.begin(), distLens.end(), [](std::uint8_t l) { return l == 0; }))
        distLens[0] = 1; // a dynamic block needs at least one distance code
    const Tree dynLit = makeTree(limitedHuffmanLengths(litFreq, 15));
    const Tree dynDist = makeTree(distLens);
    const HeaderPlan header = planHeader(dynLit.lengths, dynDist.lengths);

    const std::size_t dynBits = 3 + header.bits + dataBits(syms, dynLit, dynDist);
    const std::size_t fixBits = 3 + dataBits(syms, fixedLitTree(), fixedDistTree());
    const std::size_t storedBits = (rawLen / 65535 + 1) * (3 + 7 + 32) + rawLen * 8; // upper bound incl. alignment

    if (storedBits <= dynBits && storedBits <= fixBits) {
        std::size_t pos = 0;
        do {
            const std::size_t n = std::min<std::size_t>(rawLen - pos, 65535);
            const bool final = last && pos + n == rawLen;
            bw.put(final ? 1u : 0u, 1);
            bw.put(0, 2);
            bw.alignToByte();
            bw.put(static_cast<std::uint32_t>(n), 16);
            bw.put(static_cast<std::uint32_t>(~n & 0xFFFFu), 16);
            for (std::size_t i = 0; i < n; ++i)
                bw.put(raw[pos + i], 8);
            pos += n;
        } while (pos < rawLen);
        return;
    }
    bw.put(last ? 1u : 0u, 1);
    if (fixBits <= dynBits) {
        bw.put(1, 2);
        writeData(bw, syms, fixedLitTree(), fixedDistTree());
        return;
    }
    bw.put(2, 2);
    bw.put(static_cast<std::uint32_t>(header.hlit - 257), 5);
    bw.put(static_cast<std::uint32_t>(header.hdist - 1), 5);
    bw.put(static_cast<std::uint32_t>(header.hclen - 4), 4);
    for (int i = 0; i < header.hclen; ++i)
        bw.put(header.clTree.lengths[kCodeLengthOrder[static_cast<std::size_t>(i)]], 3);
    for (const auto& op : header.ops) {
        bw.put(header.clTree.codes[op.first], header.clTree.lengths[op.first]);
        if (op.first == 16) bw.put(op.second, 2);
        else if (op.first == 17) bw.put(op.second, 3);
        else if (op.first == 18) bw.put(op.second, 7);
    }
    writeData(bw, syms, dynLit, dynDist);
}

} // namespace

std::vector<std::uint8_t> limitedHuffmanLengths(const std::vector<std::uint32_t>& freqs, int maxBits) {
    std::vector<std::uint8_t> lengths(freqs.size(), 0);
    std::vector<std::size_t> used;
    for (std::size_t i = 0; i < freqs.size(); ++i)
        if (freqs[i] > 0)
            used.push_back(i);
    if (used.empty())
        return lengths;
    if (used.size() == 1) {
        lengths[used[0]] = 1;
        return lengths;
    }
    std::sort(used.begin(), used.end(), [&](std::size_t a, std::size_t b) {
        return freqs[a] != freqs[b] ? freqs[a] < freqs[b] : a < b;
    });

    // Package-merge: every item knows how often each leaf occurs in it.
    struct Item {
        std::uint64_t weight;
        std::vector<std::uint16_t> leaves; // indexes into `used`
    };
    std::vector<Item> leaves;
    for (std::size_t i = 0; i < used.size(); ++i)
        leaves.push_back({freqs[used[i]], {static_cast<std::uint16_t>(i)}});

    std::vector<Item> current = leaves;
    for (int level = 1; level < maxBits; ++level) {
        std::vector<Item> packages;
        for (std::size_t i = 0; i + 1 < current.size(); i += 2) {
            Item p{current[i].weight + current[i + 1].weight, current[i].leaves};
            p.leaves.insert(p.leaves.end(), current[i + 1].leaves.begin(), current[i + 1].leaves.end());
            packages.push_back(std::move(p));
        }
        std::vector<Item> merged;
        merged.reserve(leaves.size() + packages.size());
        std::merge(leaves.begin(), leaves.end(), packages.begin(), packages.end(), std::back_inserter(merged),
                   [](const Item& a, const Item& b) { return a.weight < b.weight; });
        current = std::move(merged);
    }
    const std::size_t take = 2 * used.size() - 2;
    for (std::size_t i = 0; i < take && i < current.size(); ++i)
        for (std::uint16_t leaf : current[i].leaves)
            ++lengths[used[leaf]];
    return lengths;
}

std::vector<std::uint8_t> deflateRaw(const std::uint8_t* data, std::size_t size, int level) {
    BitWriter bw;
    if (level <= 0) {
        const std::vector<std::uint8_t> z = zlibStore(data, size);
        return std::vector<std::uint8_t>(z.begin() + 2, z.end() - 4); // strip the zlib wrapper
    }
    const LevelConfig cfg = configFor(level);
    std::vector<std::int32_t> head(kHashSize, -1);
    std::vector<std::int32_t> prev(kWindow, -1);
    auto hashAt = [&](std::size_t p) -> std::size_t {
        const std::uint32_t v = (std::uint32_t{data[p]} << 16) | (std::uint32_t{data[p + 1]} << 8) | data[p + 2];
        return (v * 2654435761u) >> (32 - kHashBits);
    };
    auto insert = [&](std::size_t p) {
        if (p + kMinMatch > size)
            return;
        const std::size_t h = hashAt(p);
        prev[p & kWindowMask] = head[h];
        head[h] = static_cast<std::int32_t>(p);
    };
    auto findMatch = [&](std::size_t p, int& bestDist) -> int {
        if (p + kMinMatch > size)
            return 0;
        const int maxLen = static_cast<int>(std::min<std::size_t>(kMaxMatch, size - p));
        int best = 0;
        int chain = cfg.maxChain;
        std::int32_t cand = head[hashAt(p)];
        while (cand >= 0 && chain-- > 0 && best < maxLen) {
            const std::size_t c = static_cast<std::size_t>(cand);
            const std::size_t dist = p - c;
            if (dist == 0 || dist > kWindow - 1)
                break;
            if (data[c + static_cast<std::size_t>(best)] == data[p + static_cast<std::size_t>(best)]) {
                int len = 0;
                while (len < maxLen && data[c + static_cast<std::size_t>(len)] == data[p + static_cast<std::size_t>(len)])
                    ++len;
                if (len > best) {
                    best = len;
                    bestDist = static_cast<int>(dist);
                    if (len >= cfg.niceLength)
                        break;
                }
            }
            const std::int32_t next = prev[c & kWindowMask];
            if (next >= cand)
                break; // stale entry from an older window position
            cand = next;
        }
        return best >= kMinMatch ? best : 0;
    };

    std::vector<Symbol> syms;
    syms.reserve(kBlockSymbols + 2);
    std::size_t blockStart = 0;
    std::size_t p = 0;
    auto flush = [&](bool last) {
        emitBlock(bw, syms, data + blockStart, p - blockStart, last);
        syms.clear();
        blockStart = p;
    };

    while (p < size) {
        int dist = 0;
        int len = findMatch(p, dist);
        if (len > 0 && cfg.lazy && len < cfg.niceLength && p + 1 < size) {
            insert(p);
            int dist2 = 0;
            const int len2 = findMatch(p + 1, dist2);
            if (len2 > len) { // a better match starts one byte later
                syms.push_back({data[p], 0});
                ++p;
                len = len2;
                dist = dist2;
            } else {
                // undo nothing: p is already inserted, insert the rest below
                syms.push_back({static_cast<std::uint16_t>(len), static_cast<std::uint16_t>(dist)});
                for (int i = 1; i < len; ++i)
                    insert(p + static_cast<std::size_t>(i));
                p += static_cast<std::size_t>(len);
                if (syms.size() >= kBlockSymbols)
                    flush(false);
                continue;
            }
        }
        if (len > 0) {
            syms.push_back({static_cast<std::uint16_t>(len), static_cast<std::uint16_t>(dist)});
            for (int i = 0; i < len; ++i)
                insert(p + static_cast<std::size_t>(i));
            p += static_cast<std::size_t>(len);
        } else {
            syms.push_back({data[p], 0});
            insert(p);
            ++p;
        }
        if (syms.size() >= kBlockSymbols)
            flush(false);
    }
    flush(true);
    bw.alignToByte();
    return std::move(bw.out);
}

std::vector<std::uint8_t> zlibCompress(const std::uint8_t* data, std::size_t size, int level) {
    if (level <= 0)
        return zlibStore(data, size);
    std::vector<std::uint8_t> out = {0x78, static_cast<std::uint8_t>(level >= 7 ? 0xDA : level >= 2 ? 0x9C : 0x01)};
    const std::vector<std::uint8_t> body = deflateRaw(data, size, level);
    out.insert(out.end(), body.begin(), body.end());
    const std::uint32_t a = adler32(1, data, size);
    out.push_back(static_cast<std::uint8_t>(a >> 24));
    out.push_back(static_cast<std::uint8_t>(a >> 16));
    out.push_back(static_cast<std::uint8_t>(a >> 8));
    out.push_back(static_cast<std::uint8_t>(a));
    return out;
}

} // namespace lmb::detail
