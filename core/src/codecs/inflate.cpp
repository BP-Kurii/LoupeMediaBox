// Inflate (RFC 1951) and zlib (RFC 1950) decompression.

#include "codecs/inflate.h"

#include <array>

#include "codecs/checksum.h"
#include "codecs/deflate_tables.h"

namespace lmb::detail {

namespace {

constexpr int kMaxBits = 15;

// Reads bits LSB first. Reads past the end yield zero bits; that is detected
// with overrun() (more bits consumed than the input holds).
class BitReader {
public:
    BitReader(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}

    std::uint32_t peek(int n) {
        if (count_ < n)
            refill();
        return static_cast<std::uint32_t>(buf_ & ((std::uint64_t{1} << n) - 1u));
    }
    void consume(int n) {
        buf_ >>= n;
        count_ -= n;
    }
    std::uint32_t bits(int n) {
        if (n == 0)
            return 0;
        const std::uint32_t v = peek(n);
        consume(n);
        return v;
    }
    void alignToByte() { consume(count_ & 7); }

    bool overrun() const { return static_cast<std::int64_t>(padded_) * 8 > count_; }
    // Far beyond the end: stop decoding garbage early.
    bool farPastEnd() const { return padded_ > 16; }
    std::size_t bytesConsumed() const {
        const std::size_t used = pos_ - static_cast<std::size_t>(count_ / 8);
        return used > size_ ? size_ : used;
    }

private:
    void refill() {
        while (count_ <= 56) {
            std::uint64_t byte = 0;
            if (pos_ < size_)
                byte = data_[pos_];
            else
                ++padded_;
            ++pos_;
            buf_ |= byte << count_;
            count_ += 8;
        }
    }

    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_ = 0;
    std::uint64_t buf_ = 0;
    int count_ = 0;
    std::size_t padded_ = 0;
};

// Canonical Huffman decoder with a 10-bit lookup table; longer codes are
// decoded bit by bit (the "puff" method).
class Huffman {
public:
    static constexpr int kFastBits = 10;

    bool build(const std::uint8_t* lengths, int n) {
        count_.fill(0);
        for (int s = 0; s < n; ++s)
            ++count_[lengths[s]];
        count_[0] = 0;

        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= count_[static_cast<std::size_t>(len)];
            if (left < 0)
                return false; // over-subscribed
        }

        std::array<std::uint16_t, kMaxBits + 1> offs{};
        for (int len = 1; len < kMaxBits; ++len)
            offs[static_cast<std::size_t>(len + 1)] =
                static_cast<std::uint16_t>(offs[static_cast<std::size_t>(len)] + count_[static_cast<std::size_t>(len)]);
        for (int s = 0; s < n; ++s)
            if (lengths[s] != 0)
                symbol_[offs[lengths[s]]++] = static_cast<std::uint16_t>(s);

        fast_.fill(0);
        std::uint32_t code = 0;
        int idx = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            for (int k = 0; k < count_[static_cast<std::size_t>(len)]; ++k, ++code) {
                const std::uint16_t sym = symbol_[static_cast<std::size_t>(idx++)];
                if (len <= kFastBits) {
                    std::uint32_t rev = 0;
                    for (int b = 0; b < len; ++b)
                        rev |= ((code >> b) & 1u) << (len - 1 - b);
                    const auto entry = static_cast<std::uint16_t>((len << 9) | sym);
                    for (std::uint32_t j = rev; j < (1u << kFastBits); j += (1u << len))
                        fast_[j] = entry;
                }
            }
            code <<= 1;
        }
        return true;
    }

    // Returns the symbol, or -1 for an invalid code.
    int decode(BitReader& br) const {
        const std::uint32_t v = br.peek(kMaxBits);
        const std::uint16_t e = fast_[v & ((1u << kFastBits) - 1u)];
        if (e != 0) {
            br.consume(e >> 9);
            return e & 0x1FF;
        }
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            code |= static_cast<int>((v >> (len - 1)) & 1u);
            const int count = count_[static_cast<std::size_t>(len)];
            if (code < first + count) {
                br.consume(len);
                return symbol_[static_cast<std::size_t>(index + (code - first))];
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }

private:
    std::array<std::uint16_t, kMaxBits + 1> count_{};
    std::array<std::uint16_t, 288> symbol_{};
    std::array<std::uint16_t, 1u << kFastBits> fast_{};
};

struct FixedTables {
    Huffman lit;
    Huffman dist;
    FixedTables() {
        std::array<std::uint8_t, 288> l{};
        for (std::size_t i = 0; i < 144; ++i) l[i] = 8;
        for (std::size_t i = 144; i < 256; ++i) l[i] = 9;
        for (std::size_t i = 256; i < 280; ++i) l[i] = 7;
        for (std::size_t i = 280; i < 288; ++i) l[i] = 8;
        lit.build(l.data(), 288);
        std::array<std::uint8_t, 30> d{};
        d.fill(5);
        dist.build(d.data(), 30);
    }
};

bool decodeBlock(BitReader& br, const Huffman& lit, const Huffman& dist, std::vector<std::uint8_t>& out,
                 std::size_t maxOutput, std::string& error) {
    for (;;) {
        if (br.farPastEnd()) {
            error = "deflate: unexpected end of data";
            return false;
        }
        const int sym = lit.decode(br);
        if (sym < 0) {
            error = "deflate: invalid literal/length code";
            return false;
        }
        if (sym < 256) {
            if (out.size() >= maxOutput) {
                error = "deflate: output larger than expected";
                return false;
            }
            out.push_back(static_cast<std::uint8_t>(sym));
            continue;
        }
        if (sym == 256)
            return true;

        const int li = sym - 257;
        if (li >= 29) {
            error = "deflate: invalid length symbol";
            return false;
        }
        const std::size_t len = kLenBase[static_cast<std::size_t>(li)] + br.bits(kLenExtra[static_cast<std::size_t>(li)]);
        const int ds = dist.decode(br);
        if (ds < 0 || ds >= 30) {
            error = "deflate: invalid distance code";
            return false;
        }
        const std::size_t d = kDistBase[static_cast<std::size_t>(ds)] + br.bits(kDistExtra[static_cast<std::size_t>(ds)]);
        if (d > out.size()) {
            error = "deflate: distance too far back";
            return false;
        }
        if (out.size() + len > maxOutput) {
            error = "deflate: output larger than expected";
            return false;
        }
        std::size_t from = out.size() - d;
        for (std::size_t i = 0; i < len; ++i)
            out.push_back(out[from++]); // byte by byte: source and target may overlap
    }
}

bool decodeDynamic(BitReader& br, std::vector<std::uint8_t>& out, std::size_t maxOutput, std::string& error) {
    const int nlen = static_cast<int>(br.bits(5)) + 257;
    const int ndist = static_cast<int>(br.bits(5)) + 1;
    const int ncode = static_cast<int>(br.bits(4)) + 4;
    if (nlen > 286 || ndist > 30) {
        error = "deflate: bad code counts";
        return false;
    }

    std::array<std::uint8_t, 19> codeLens{};
    for (int i = 0; i < ncode; ++i)
        codeLens[kCodeLengthOrder[static_cast<std::size_t>(i)]] = static_cast<std::uint8_t>(br.bits(3));
    Huffman lencode;
    if (!lencode.build(codeLens.data(), 19)) {
        error = "deflate: bad code-length code";
        return false;
    }

    std::array<std::uint8_t, 286 + 30> lengths{};
    int index = 0;
    while (index < nlen + ndist) {
        if (br.farPastEnd()) {
            error = "deflate: unexpected end of data";
            return false;
        }
        const int sym = lencode.decode(br);
        if (sym < 0) {
            error = "deflate: invalid code-length symbol";
            return false;
        }
        if (sym < 16) {
            lengths[static_cast<std::size_t>(index++)] = static_cast<std::uint8_t>(sym);
            continue;
        }
        std::uint8_t value = 0;
        int repeat = 0;
        if (sym == 16) {
            if (index == 0) {
                error = "deflate: repeat without previous length";
                return false;
            }
            value = lengths[static_cast<std::size_t>(index - 1)];
            repeat = 3 + static_cast<int>(br.bits(2));
        } else if (sym == 17) {
            repeat = 3 + static_cast<int>(br.bits(3));
        } else {
            repeat = 11 + static_cast<int>(br.bits(7));
        }
        if (index + repeat > nlen + ndist) {
            error = "deflate: too many code lengths";
            return false;
        }
        while (repeat-- > 0)
            lengths[static_cast<std::size_t>(index++)] = value;
    }
    if (lengths[256] == 0) {
        error = "deflate: no end-of-block code";
        return false;
    }

    Huffman lit;
    Huffman dist;
    if (!lit.build(lengths.data(), nlen) || !dist.build(lengths.data() + nlen, ndist)) {
        error = "deflate: bad literal/length or distance code";
        return false;
    }
    return decodeBlock(br, lit, dist, out, maxOutput, error);
}

} // namespace

bool inflateRaw(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::size_t maxOutput,
                std::string& error, std::size_t* consumed) {
    static const FixedTables fixed;
    BitReader br(data, size);
    bool last = false;
    while (!last) {
        last = br.bits(1) != 0;
        const std::uint32_t type = br.bits(2);
        bool ok = true;
        if (type == 0) {
            br.alignToByte();
            const std::uint32_t len = br.bits(16);
            const std::uint32_t nlen = br.bits(16);
            if (len != (~nlen & 0xFFFFu)) {
                error = "deflate: stored block length mismatch";
                return false;
            }
            if (out.size() + len > maxOutput) {
                error = "deflate: output larger than expected";
                return false;
            }
            for (std::uint32_t i = 0; i < len; ++i)
                out.push_back(static_cast<std::uint8_t>(br.bits(8)));
        } else if (type == 1) {
            ok = decodeBlock(br, fixed.lit, fixed.dist, out, maxOutput, error);
        } else if (type == 2) {
            ok = decodeDynamic(br, out, maxOutput, error);
        } else {
            error = "deflate: invalid block type";
            return false;
        }
        if (!ok)
            return false;
        if (br.overrun()) {
            error = "deflate: unexpected end of data";
            return false;
        }
    }
    if (consumed) {
        br.alignToByte();
        *consumed = br.bytesConsumed();
    }
    return true;
}

bool zlibDecompress(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::size_t maxOutput,
                    std::string& error) {
    if (size < 2) {
        error = "zlib: data too short";
        return false;
    }
    const std::uint32_t cmf = data[0];
    const std::uint32_t flg = data[1];
    if ((cmf & 0x0Fu) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31u != 0) {
        error = "zlib: invalid header";
        return false;
    }
    if (flg & 0x20u) {
        error = "zlib: preset dictionary not supported";
        return false;
    }
    const std::size_t start = out.size();
    std::size_t used = 0;
    if (!inflateRaw(data + 2, size - 2, out, maxOutput, error, &used))
        return false;
    const std::size_t tail = 2 + used;
    if (tail + 4 <= size) { // a missing checksum is tolerated, a wrong one is not
        const std::uint32_t expected = (std::uint32_t{data[tail]} << 24) | (std::uint32_t{data[tail + 1]} << 16) |
                                       (std::uint32_t{data[tail + 2]} << 8) | std::uint32_t{data[tail + 3]};
        if (adler32(1, out.data() + start, out.size() - start) != expected) {
            error = "zlib: checksum mismatch";
            return false;
        }
    }
    return true;
}

std::vector<std::uint8_t> zlibStore(const std::uint8_t* data, std::size_t size) {
    std::vector<std::uint8_t> z;
    z.reserve(size + size / 65535u * 5u + 16u);
    z.push_back(0x78);
    z.push_back(0x01);
    std::size_t pos = 0;
    do {
        const std::size_t n = (size - pos) < 65535u ? (size - pos) : 65535u;
        const bool last = pos + n == size;
        z.push_back(static_cast<std::uint8_t>(last ? 1 : 0)); // BFINAL + BTYPE=00, rest of the byte is padding
        z.push_back(static_cast<std::uint8_t>(n & 0xFFu));
        z.push_back(static_cast<std::uint8_t>(n >> 8));
        z.push_back(static_cast<std::uint8_t>(~n & 0xFFu));
        z.push_back(static_cast<std::uint8_t>((~n >> 8) & 0xFFu));
        z.insert(z.end(), data + pos, data + pos + n);
        pos += n;
    } while (pos < size);
    const std::uint32_t a = adler32(1, data, size);
    z.push_back(static_cast<std::uint8_t>(a >> 24));
    z.push_back(static_cast<std::uint8_t>(a >> 16));
    z.push_back(static_cast<std::uint8_t>(a >> 8));
    z.push_back(static_cast<std::uint8_t>(a));
    return z;
}

} // namespace lmb::detail
