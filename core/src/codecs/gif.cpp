// Own GIF decoder (GIF87a/89a: LZW, global/local palettes, interlacing,
// transparency, animation with all disposal methods) and encoder (exact
// palette or median-cut quantization with optional Floyd-Steinberg dithering).

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

// ---- LZW decoding ----
bool lzwDecode(const std::vector<std::uint8_t>& data, int minCodeSize, std::size_t pixelCount, std::vector<std::uint8_t>& out) {
    if (minCodeSize < 2 || minCodeSize > 11)
        return false;
    const int clear = 1 << minCodeSize;
    const int end = clear + 1;
    std::array<std::uint16_t, 4096> prefix{};
    std::array<std::uint8_t, 4096> suffix{};
    std::array<std::uint8_t, 4096> first{};
    std::array<std::uint16_t, 4096> length{};
    for (int i = 0; i < clear; ++i) {
        suffix[static_cast<std::size_t>(i)] = first[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(i);
        length[static_cast<std::size_t>(i)] = 1;
    }
    int codeSize = minCodeSize + 1;
    int next = end + 1;
    int prev = -1;
    std::uint32_t buf = 0;
    int bits = 0;
    std::size_t pos = 0;
    out.clear();
    // (not more than the data can give: a few bytes may announce a 65535 x 65535 frame)
    out.reserve(std::min(pixelCount, data.size() * 16));
    std::vector<std::uint8_t> stack;
    while (out.size() < pixelCount) {
        while (bits < codeSize && pos < data.size()) {
            buf |= std::uint32_t{data[pos++]} << bits;
            bits += 8;
        }
        if (bits < codeSize)
            break; // data ended: keep what we have
        const int code = static_cast<int>(buf & ((1u << codeSize) - 1u));
        buf >>= codeSize;
        bits -= codeSize;
        if (code == clear) {
            codeSize = minCodeSize + 1;
            next = end + 1;
            prev = -1;
            continue;
        }
        if (code == end)
            break;
        int cur = code;
        if (prev < 0) {
            if (code >= clear)
                return false;
            out.push_back(static_cast<std::uint8_t>(code));
            prev = code;
            continue;
        }
        std::uint8_t firstByte;
        if (code < next) {
            firstByte = first[static_cast<std::size_t>(code)];
        } else if (code == next) { // KwKwK case
            firstByte = first[static_cast<std::size_t>(prev)];
            cur = prev;
        } else {
            return false;
        }
        // emit the string of `cur` (+ firstByte when code == next)
        stack.clear();
        for (int c = cur; ; c = prefix[static_cast<std::size_t>(c)]) {
            stack.push_back(suffix[static_cast<std::size_t>(c)]);
            if (length[static_cast<std::size_t>(c)] == 1)
                break;
        }
        for (auto it = stack.rbegin(); it != stack.rend(); ++it)
            out.push_back(*it);
        if (code == next)
            out.push_back(firstByte);
        if (next < 4096) {
            prefix[static_cast<std::size_t>(next)] = static_cast<std::uint16_t>(prev);
            suffix[static_cast<std::size_t>(next)] = firstByte;
            first[static_cast<std::size_t>(next)] = first[static_cast<std::size_t>(prev)];
            length[static_cast<std::size_t>(next)] = static_cast<std::uint16_t>(length[static_cast<std::size_t>(prev)] + 1);
            ++next;
            if (next == (1 << codeSize) && codeSize < 12)
                ++codeSize;
        }
        prev = code;
    }
    if (out.size() > pixelCount)
        out.resize(pixelCount);
    return true;
}

std::vector<Color> readPalette(const std::uint8_t* p, int count) {
    std::vector<Color> pal(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
        pal[static_cast<std::size_t>(i)] = Color::fromRgb(p[3 * i], p[3 * i + 1], p[3 * i + 2]);
    return pal;
}

} // namespace

bool isGif(const std::uint8_t* data, std::size_t size) {
    return size >= 6 && (std::memcmp(data, "GIF87a", 6) == 0 || std::memcmp(data, "GIF89a", 6) == 0);
}

std::vector<AnimationFrame> decodeGifFrames(const std::uint8_t* data, std::size_t size, std::string& error, bool firstOnly,
                                            const FrameSink* sink) {
    std::vector<AnimationFrame> frames;
    if (!isGif(data, size) || size < 13) {
        error = "gif: not a GIF file";
        return frames;
    }
    const int W = readLe16(data + 6), H = readLe16(data + 8);
    const std::uint8_t flags = data[10];
    if (W == 0 || H == 0 || std::int64_t{W} * H > decodeLimits().maxPixels) {
        error = "gif: invalid image size";
        return frames;
    }
    std::size_t pos = 13;
    std::vector<Color> globalPal;
    if (flags & 0x80) {
        const int n = 2 << (flags & 7);
        if (pos + static_cast<std::size_t>(n) * 3 > size) {
            error = "gif: truncated palette";
            return frames;
        }
        globalPal = readPalette(data + pos, n);
        pos += static_cast<std::size_t>(n) * 3;
    }

    Image canvas(W, H); // starts transparent (like browsers)
    int disposal = 0, delay = 0, transparent = -1;
    while (pos < size) {
        const std::uint8_t block = data[pos++];
        if (block == 0x3B) // trailer
            break;
        if (block == 0x21) { // extension
            if (pos >= size)
                break;
            const std::uint8_t label = data[pos++];
            if (label == 0xF9 && pos + 5 < size && data[pos] >= 4) { // graphic control
                const std::uint8_t pk = data[pos + 1];
                disposal = (pk >> 2) & 7;
                delay = readLe16(data + pos + 2) * 10;
                transparent = (pk & 1) ? data[pos + 4] : -1;
            }
            while (pos < size && data[pos] != 0) // skip sub-blocks
                pos += 1u + data[pos];
            ++pos;
            continue;
        }
        if (block != 0x2C) {
            if (frames.empty()) {
                error = "gif: unexpected block";
                return frames;
            }
            break; // garbage after frames: keep them
        }
        if (pos + 9 > size)
            break;
        const int fx = readLe16(data + pos), fy = readLe16(data + pos + 2);
        const int fw = readLe16(data + pos + 4), fh = readLe16(data + pos + 6);
        const std::uint8_t fflags = data[pos + 8];
        pos += 9;
        std::vector<Color> pal = globalPal;
        if (fflags & 0x80) {
            const int n = 2 << (fflags & 7);
            if (pos + static_cast<std::size_t>(n) * 3 > size)
                break;
            pal = readPalette(data + pos, n);
            pos += static_cast<std::size_t>(n) * 3;
        }
        if (pos >= size)
            break;
        const int minCode = data[pos++];
        std::vector<std::uint8_t> lzw;
        while (pos < size && data[pos] != 0) {
            const std::size_t n = data[pos];
            if (pos + 1 + n > size)
                break;
            lzw.insert(lzw.end(), data + pos + 1, data + pos + 1 + n);
            pos += 1 + n;
        }
        ++pos;
        std::vector<std::uint8_t> indexes;
        if (std::int64_t{fw} * fh > decodeLimits().maxPixels) { // (like the canvas: a frame is never larger)
            if (frames.empty())
                error = "gif: frame too large";
            break;
        }
        if (!lzwDecode(lzw, minCode, static_cast<std::size_t>(fw) * static_cast<std::size_t>(fh), indexes)) {
            if (frames.empty()) {
                error = "gif: invalid LZW data";
                return frames;
            }
            break;
        }

        const Image before = disposal == 3 ? canvas : Image();
        // interlaced row order
        std::vector<int> rows;
        if (fflags & 0x40) {
            for (int start : {0, 4, 2, 1})
                for (int r = start; r < fh; r += (start == 0 ? 8 : start == 4 ? 8 : start == 2 ? 4 : 2))
                    rows.push_back(r);
        } else {
            for (int r = 0; r < fh; ++r)
                rows.push_back(r);
        }
        for (std::size_t i = 0; i < indexes.size(); ++i) {
            const int r = rows[i / static_cast<std::size_t>(fw)];
            const int x = fx + static_cast<int>(i % static_cast<std::size_t>(fw));
            const int y = fy + r;
            const int idx = indexes[i];
            if (idx == transparent || x >= W || y >= H)
                continue;
            const Color c = static_cast<std::size_t>(idx) < pal.size() ? pal[static_cast<std::size_t>(idx)] : Color::fromRgb(0, 0, 0);
            storePremultiplied(canvas.scanLine(y) + static_cast<std::size_t>(x) * 4u, c);
        }
        if (!addFrame(frames, {canvas, delay}, sink) || firstOnly)
            return frames;
        // dispose for the next frame
        if (disposal == 2) {
            for (int y = std::max(0, fy); y < std::min(H, fy + fh); ++y)
                std::memset(canvas.scanLine(y) + static_cast<std::size_t>(std::max(0, fx)) * 4u, 0,
                            static_cast<std::size_t>(std::max(0, std::min(W, fx + fw) - std::max(0, fx))) * 4u);
        } else if (disposal == 3 && !before.isNull()) {
            canvas = before;
        }
        disposal = 0;
        delay = 0;
        transparent = -1;
    }
    if (frames.empty())
        error = "gif: no image";
    return frames;
}

Image decodeGif(const std::uint8_t* data, std::size_t size, std::string& error) {
    std::vector<AnimationFrame> f = decodeGifFrames(data, size, error, true);
    return f.empty() ? Image() : std::move(f.front().image);
}

// ---------------------------------------------------------------- encoder

namespace {

struct Box {
    std::size_t begin, end; // range in the color list
    int rmin, rmax, gmin, gmax, bmin, bmax;
};

// Median cut on unique colors weighted by count.
std::vector<Color> medianCut(std::vector<std::pair<std::uint32_t, std::uint32_t>>& colors, int maxColors) {
    auto r = [](std::uint32_t c) { return static_cast<int>((c >> 16) & 0xFF); };
    auto g = [](std::uint32_t c) { return static_cast<int>((c >> 8) & 0xFF); };
    auto b = [](std::uint32_t c) { return static_cast<int>(c & 0xFF); };
    auto shrink = [&](Box& bx) {
        bx.rmin = bx.gmin = bx.bmin = 255;
        bx.rmax = bx.gmax = bx.bmax = 0;
        for (std::size_t i = bx.begin; i < bx.end; ++i) {
            const std::uint32_t c = colors[i].first;
            bx.rmin = std::min(bx.rmin, r(c)); bx.rmax = std::max(bx.rmax, r(c));
            bx.gmin = std::min(bx.gmin, g(c)); bx.gmax = std::max(bx.gmax, g(c));
            bx.bmin = std::min(bx.bmin, b(c)); bx.bmax = std::max(bx.bmax, b(c));
        }
    };
    std::vector<Box> boxes{{0, colors.size(), 0, 0, 0, 0, 0, 0}};
    shrink(boxes[0]);
    while (static_cast<int>(boxes.size()) < maxColors) {
        // split the box with the largest range (that has more than one color)
        int best = -1, bestRange = 0;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const Box& bx = boxes[i];
            const int range = std::max({bx.rmax - bx.rmin, bx.gmax - bx.gmin, bx.bmax - bx.bmin});
            if (bx.end - bx.begin > 1 && range > bestRange) {
                bestRange = range;
                best = static_cast<int>(i);
            }
        }
        if (best < 0)
            break;
        Box bx = boxes[static_cast<std::size_t>(best)];
        const int rr = bx.rmax - bx.rmin, gr = bx.gmax - bx.gmin, br = bx.bmax - bx.bmin;
        auto key = rr >= gr && rr >= br ? r : (gr >= br ? g : b);
        std::sort(colors.begin() + static_cast<std::ptrdiff_t>(bx.begin), colors.begin() + static_cast<std::ptrdiff_t>(bx.end),
                  [&](const auto& x, const auto& y) { return key(x.first) < key(y.first); });
        // split at the weighted median
        std::uint64_t total = 0, acc = 0;
        for (std::size_t i = bx.begin; i < bx.end; ++i)
            total += colors[i].second;
        std::size_t mid = bx.begin + 1;
        for (std::size_t i = bx.begin; i < bx.end - 1; ++i) {
            acc += colors[i].second;
            mid = i + 1;
            if (acc * 2 >= total)
                break;
        }
        Box a{bx.begin, mid, 0, 0, 0, 0, 0, 0}, c{mid, bx.end, 0, 0, 0, 0, 0, 0};
        shrink(a);
        shrink(c);
        boxes[static_cast<std::size_t>(best)] = a;
        boxes.push_back(c);
    }
    std::vector<Color> pal;
    for (const Box& bx : boxes) {
        std::uint64_t sr = 0, sg = 0, sb = 0, n = 0;
        for (std::size_t i = bx.begin; i < bx.end; ++i) {
            const std::uint32_t c = colors[i].first, w = colors[i].second;
            sr += std::uint64_t{static_cast<std::uint32_t>(r(c))} * w;
            sg += std::uint64_t{static_cast<std::uint32_t>(g(c))} * w;
            sb += std::uint64_t{static_cast<std::uint32_t>(b(c))} * w;
            n += w;
        }
        pal.push_back(Color::fromRgb(static_cast<std::uint8_t>((sr + n / 2) / n), static_cast<std::uint8_t>((sg + n / 2) / n),
                                     static_cast<std::uint8_t>((sb + n / 2) / n)));
    }
    return pal;
}

class LzwWriter {
public:
    explicit LzwWriter(std::vector<std::uint8_t>& out) : out_(out) {}
    void put(int code, int size) {
        buf_ |= static_cast<std::uint32_t>(code) << bits_;
        bits_ += size;
        while (bits_ >= 8) {
            block_.push_back(static_cast<std::uint8_t>(buf_));
            buf_ >>= 8;
            bits_ -= 8;
            if (block_.size() == 255)
                flushBlock();
        }
    }
    void finish() {
        if (bits_ > 0)
            block_.push_back(static_cast<std::uint8_t>(buf_));
        flushBlock();
        out_.push_back(0); // block terminator
    }

private:
    void flushBlock() {
        if (block_.empty())
            return;
        out_.push_back(static_cast<std::uint8_t>(block_.size()));
        out_.insert(out_.end(), block_.begin(), block_.end());
        block_.clear();
    }
    std::vector<std::uint8_t>& out_;
    std::vector<std::uint8_t> block_;
    std::uint32_t buf_ = 0;
    int bits_ = 0;
};

void lzwEncode(const std::vector<std::uint8_t>& indexes, int minCodeSize, std::vector<std::uint8_t>& out) {
    out.push_back(static_cast<std::uint8_t>(minCodeSize));
    LzwWriter w(out);
    const int clear = 1 << minCodeSize, end = clear + 1;
    int codeSize = minCodeSize + 1;
    int next = end + 1;
    // dictionary: (prefix code, byte) -> code, open addressing
    constexpr std::size_t kTable = 1u << 14;
    std::vector<std::int32_t> keys(kTable, -1);
    std::vector<std::int16_t> vals(kTable, 0);
    auto reset = [&] {
        std::fill(keys.begin(), keys.end(), -1);
        codeSize = minCodeSize + 1;
        next = end + 1;
    };
    w.put(clear, codeSize);
    if (indexes.empty()) {
        w.put(end, codeSize);
        w.finish();
        return;
    }
    int cur = indexes[0];
    for (std::size_t i = 1; i < indexes.size(); ++i) {
        const int k = indexes[i];
        const std::int32_t key = (cur << 8) | k;
        std::size_t h = (static_cast<std::uint32_t>(key) * 2654435761u) >> (32 - 14);
        while (keys[h] != -1 && keys[h] != key)
            h = (h + 1) & (kTable - 1);
        if (keys[h] == key) {
            cur = vals[h];
            continue;
        }
        w.put(cur, codeSize);
        if (next < 4096) {
            keys[h] = key;
            vals[h] = static_cast<std::int16_t>(next);
            if (next == (1 << codeSize) && codeSize < 12)
                ++codeSize;
            ++next;
        } else {
            w.put(clear, codeSize);
            reset();
        }
        cur = k;
    }
    w.put(cur, codeSize);
    w.put(end, codeSize);
    w.finish();
}

} // namespace

namespace {
// One picture in palette form: the palette (transparent entry last), indexes, the table bits.
struct Quantized {
    std::vector<Color> pal;
    std::vector<std::uint8_t> indexes;
    int transparentIndex = -1;
    int bitsNeeded = 1;
};

// `reserveTransparent`: a transparent entry even without transparent pixels (frames disposed to
// the background: decoders that fill with the background index then fill transparent).
Quantized quantize(const Image& image, int maxColors, bool dither, bool reserveTransparent = false) {
    const int W = image.width(), H = image.height();
    maxColors = std::clamp(maxColors, 2, 256);
    const std::size_t n = static_cast<std::size_t>(W) * static_cast<std::size_t>(H);

    // straight colors; alpha < 128 = transparent
    std::vector<std::uint32_t> rgb(n);
    std::vector<bool> clear(n);
    bool anyClear = false;
    for (int y = 0; y < H; ++y) {
        const std::uint8_t* p = image.scanLine(y);
        for (int x = 0; x < W; ++x, p += 4) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x);
            const std::uint8_t a = p[3];
            clear[i] = a < 128;
            anyClear = anyClear || clear[i];
            rgb[i] = (std::uint32_t{unpremultiply(p[2], a)} << 16) | (std::uint32_t{unpremultiply(p[1], a)} << 8) | unpremultiply(p[0], a);
        }
    }
    anyClear = anyClear || reserveTransparent;
    const int colorSlots = anyClear ? maxColors - 1 : maxColors;

    // unique colors with counts
    std::vector<std::uint32_t> sorted;
    sorted.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
        if (!clear[i])
            sorted.push_back(rgb[i]);
    std::sort(sorted.begin(), sorted.end());
    std::vector<std::pair<std::uint32_t, std::uint32_t>> unique;
    for (std::uint32_t c : sorted) {
        if (!unique.empty() && unique.back().first == c)
            ++unique.back().second;
        else
            unique.push_back({c, 1});
    }
    const bool exact = static_cast<int>(unique.size()) <= colorSlots;
    std::vector<Color> pal;
    if (exact) {
        for (const auto& u : unique)
            pal.push_back(Color::fromRgb(static_cast<std::uint8_t>(u.first >> 16), static_cast<std::uint8_t>(u.first >> 8),
                                         static_cast<std::uint8_t>(u.first)));
    } else {
        pal = medianCut(unique, colorSlots);
    }
    if (pal.empty())
        pal.push_back(Color::fromRgb(0, 0, 0));
    int transparentIndex = anyClear ? static_cast<int>(pal.size()) : -1;
    if (anyClear)
        pal.push_back(Color::fromRgb(0, 0, 0));
    int bitsNeeded = 1;
    while ((1 << bitsNeeded) < static_cast<int>(pal.size()))
        ++bitsNeeded;
    const int tableSize = 1 << bitsNeeded;
    const int usable = static_cast<int>(pal.size()) - (anyClear ? 1 : 0);

    auto nearest = [&](int r, int g, int b) {
        int best = 0, bestD = 1 << 30;
        for (int i = 0; i < usable; ++i) {
            const Color& c = pal[static_cast<std::size_t>(i)];
            const int d = (c.r - r) * (c.r - r) * 2 + (c.g - g) * (c.g - g) * 4 + (c.b - b) * (c.b - b) * 3;
            if (d < bestD) {
                bestD = d;
                best = i;
            }
        }
        return best;
    };

    std::vector<std::uint8_t> indexes(n);
    if (exact) {
        for (std::size_t i = 0; i < n; ++i) {
            if (clear[i]) {
                indexes[i] = static_cast<std::uint8_t>(transparentIndex);
                continue;
            }
            const auto it = std::lower_bound(unique.begin(), unique.end(), rgb[i],
                                             [](const auto& u, std::uint32_t c) { return u.first < c; });
            indexes[i] = static_cast<std::uint8_t>(it - unique.begin());
        }
    } else {
        // Floyd-Steinberg error diffusion (or plain nearest color)
        std::vector<int> err(static_cast<std::size_t>(W + 2) * 3 * 2, 0);
        for (int y = 0; y < H; ++y) {
            int* curErr = &err[static_cast<std::size_t>(y & 1) * static_cast<std::size_t>(W + 2) * 3];
            int* nextErr = &err[static_cast<std::size_t>((y + 1) & 1) * static_cast<std::size_t>(W + 2) * 3];
            std::fill(nextErr, nextErr + (W + 2) * 3, 0);
            for (int x = 0; x < W; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x);
                if (clear[i]) {
                    indexes[i] = static_cast<std::uint8_t>(transparentIndex);
                    continue;
                }
                int c[3] = {static_cast<int>((rgb[i] >> 16) & 0xFF), static_cast<int>((rgb[i] >> 8) & 0xFF), static_cast<int>(rgb[i] & 0xFF)};
                if (dither)
                    for (int k = 0; k < 3; ++k)
                        c[k] = std::clamp(c[k] + curErr[(x + 1) * 3 + k] / 16, 0, 255);
                const int idx = nearest(c[0], c[1], c[2]);
                indexes[i] = static_cast<std::uint8_t>(idx);
                if (dither) {
                    const Color& p = pal[static_cast<std::size_t>(idx)];
                    const int e[3] = {c[0] - p.r, c[1] - p.g, c[2] - p.b};
                    for (int k = 0; k < 3; ++k) {
                        curErr[(x + 2) * 3 + k] += e[k] * 7;
                        nextErr[x * 3 + k] += e[k] * 3;
                        nextErr[(x + 1) * 3 + k] += e[k] * 5;
                        nextErr[(x + 2) * 3 + k] += e[k];
                    }
                }
            }
        }
    }
    Quantized out;
    if (transparentIndex > 0) { // the transparent entry first: index 0 = the (logical screen's) background
        pal.pop_back();
        pal.insert(pal.begin(), Color::fromRgb(0, 0, 0));
        for (std::uint8_t& v : indexes)
            v = static_cast<std::uint8_t>(static_cast<int>(v) == transparentIndex ? 0 : v + 1);
        transparentIndex = 0;
    }
    out.pal = std::move(pal);
    out.indexes = std::move(indexes);
    out.transparentIndex = transparentIndex;
    out.bitsNeeded = bitsNeeded;
    (void)tableSize;
    return out;
}

void putLe16(std::vector<std::uint8_t>& out, int v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void putTable(std::vector<std::uint8_t>& out, const Quantized& q) {
    for (int i = 0; i < (1 << q.bitsNeeded); ++i) {
        const Color c = i < static_cast<int>(q.pal.size()) ? q.pal[static_cast<std::size_t>(i)] : Color::fromRgb(0, 0, 0);
        out.push_back(c.r);
        out.push_back(c.g);
        out.push_back(c.b);
    }
}
} // namespace

std::vector<std::uint8_t> encodeGif(const Image& image, int maxColors, bool dither) {
    const int W = image.width(), H = image.height();
    const Quantized q = quantize(image, maxColors, dither);
    std::vector<std::uint8_t> out = {'G', 'I', 'F', '8', '9', 'a'};
    putLe16(out, W);
    putLe16(out, H);
    out.push_back(static_cast<std::uint8_t>(0x80 | ((q.bitsNeeded - 1) << 4) | (q.bitsNeeded - 1))); // global table
    out.push_back(0); // background index
    out.push_back(0); // aspect
    putTable(out, q);
    if (q.transparentIndex >= 0) // graphic control extension with the transparent index
        out.insert(out.end(), {0x21, 0xF9, 4, 0x01, 0, 0, static_cast<std::uint8_t>(q.transparentIndex), 0});
    out.push_back(0x2C);
    putLe16(out, 0);
    putLe16(out, 0);
    putLe16(out, W);
    putLe16(out, H);
    out.push_back(0); // no local table, not interlaced
    lzwEncode(q.indexes, std::max(2, q.bitsNeeded), out);
    out.push_back(0x3B);
    return out;
}

namespace {
bool isOpaqueEnough(const Image& img) { // no pixel GIF makes transparent (alpha < 128)
    for (int y = 0; y < img.height(); ++y) {
        const std::uint8_t* p = img.scanLine(y);
        for (int x = 0; x < img.width(); ++x)
            if (p[x * 4 + 3] < 128)
                return false;
    }
    return true;
}
} // namespace

GifAnimationWriter::GifAnimationWriter(int width, int height, int maxColors, bool dither, int loops)
    : w_(width), h_(height), colors_(maxColors), dither_(dither) {
    out_ = {'G', 'I', 'F', '8', '9', 'a'};
    putLe16(out_, w_);
    putLe16(out_, h_);
    out_.push_back(0); // no global table: each frame has its own
    out_.push_back(0);
    out_.push_back(0);
    if (loops >= 0) { // NETSCAPE2.0: the repeat count (0: forever)
        const std::uint8_t ext[] = {0x21, 0xFF, 11, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 3, 1};
        out_.insert(out_.end(), std::begin(ext), std::end(ext));
        putLe16(out_, std::min(loops, 65535));
        out_.push_back(0);
    }
}

void GifAnimationWriter::setDelay(long cs) {
    const auto v = static_cast<int>(std::min(cs, 65535L));
    out_[lastGce_ + 4] = static_cast<std::uint8_t>(v);
    out_[lastGce_ + 5] = static_cast<std::uint8_t>(v >> 8);
}

// Writes `img`'s rectangle as one frame (graphic control block + local table + pixels).
void GifAnimationWriter::writeFrame(const Image& img, int x0, int y0, int x1, int y1, int disposal, long cs) {
    Image part = img;
    if (x0 != 0 || y0 != 0 || x1 != w_ || y1 != h_) {
        part = Image(x1 - x0, y1 - y0);
        for (int y = y0; y < y1; ++y)
            std::memcpy(part.scanLine(y - y0), img.scanLine(y) + static_cast<std::size_t>(x0) * 4u, static_cast<std::size_t>(x1 - x0) * 4u);
    }
    const Quantized q = quantize(part, colors_, dither_, disposal == 2);
    lastGce_ = out_.size();
    lastCs_ = cs;
    out_.insert(out_.end(), {0x21, 0xF9, 4, static_cast<std::uint8_t>((disposal << 2) | (q.transparentIndex >= 0 ? 1 : 0)), 0, 0,
                             static_cast<std::uint8_t>(std::max(0, q.transparentIndex)), 0});
    setDelay(cs);
    out_.push_back(0x2C);
    putLe16(out_, x0);
    putLe16(out_, y0);
    putLe16(out_, x1 - x0);
    putLe16(out_, y1 - y0);
    out_.push_back(static_cast<std::uint8_t>(0x80 | (q.bitsNeeded - 1))); // local table, not interlaced
    putTable(out_, q);
    lzwEncode(q.indexes, std::max(2, q.bitsNeeded), out_);
}

bool GifAnimationWriter::add(const Image& frame, int durationMs) {
    if (frame.width() != w_ || frame.height() != h_ || frame.isNull())
        return false;
    // delays in centiseconds from the running time (no drift from rounding)
    elapsedMs_ += std::max(0, durationMs);
    const long cs = (elapsedMs_ + 5) / 10 - elapsedCs_;
    elapsedCs_ += cs;
    const std::size_t rowBytes = static_cast<std::size_t>(w_) * 4u;
    if (frames_ > 0) {
        bool same = true;
        for (int y = 0; y < h_ && same; ++y)
            same = std::memcmp(frame.scanLine(y), prev_.scanLine(y), rowBytes) == 0;
        if (same) { // the previous frame shows longer
            lastCs_ += cs;
            setDelay(lastCs_);
            return true;
        }
    }
    // A frame with transparent pixels must start on a cleared canvas: the previous frame is
    // disposed to the background, which clears only its own rectangle, so a partial previous
    // frame is written again whole (it is the whole picture anyway). Opaque frames after a kept
    // picture store only the rectangle that changed.
    const bool clear = !isOpaqueEnough(frame);
    if (frames_ > 0 && clear && !prevCleared_) { // (again whole, with the transparent entry decoders fill with)
        out_.resize(lastGce_);
        writeFrame(prev_, 0, 0, w_, h_, 2, lastCs_);
        prevCleared_ = true;
    }
    int x0 = 0, y0 = 0, x1 = w_, y1 = h_;
    if (frames_ > 0 && !prevCleared_) {
        x0 = w_, y0 = h_, x1 = 0, y1 = 0;
        for (int y = 0; y < h_; ++y) {
            const auto* na = frame.scanLine(y);
            const auto* nb = prev_.scanLine(y);
            if (std::memcmp(na, nb, rowBytes) == 0)
                continue;
            y0 = std::min(y0, y);
            y1 = y + 1;
            for (int x = 0; x < w_; ++x)
                if (std::memcmp(na + x * 4, nb + x * 4, 4) != 0) {
                    x0 = std::min(x0, x);
                    x1 = std::max(x1, x + 1);
                }
        }
    }
    // a transparent frame is cleared after it right away (the next one may be transparent elsewhere)
    writeFrame(frame, x0, y0, x1, y1, clear ? 2 : 1, cs);
    prevCleared_ = clear;
    prev_ = frame;
    ++frames_;
    return true;
}

std::vector<std::uint8_t> GifAnimationWriter::finish() {
    out_.push_back(0x3B);
    return std::move(out_);
}

std::vector<std::uint8_t> encodeGifAnimation(const std::vector<ImageFrame>& frames, int maxColors, bool dither, int loops) {
    if (frames.empty() || frames[0].image.isNull())
        return {};
    GifAnimationWriter writer(frames[0].image.width(), frames[0].image.height(), maxColors, dither, loops);
    for (const ImageFrame& f : frames)
        if (!writer.add(f.image, f.durationMs))
            return {};
    return writer.finish();
}

} // namespace lmb::detail
