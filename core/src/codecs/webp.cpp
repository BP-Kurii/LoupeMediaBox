// WebP container (RIFF): simple lossy/lossless files, extended files (VP8X)
// with a separate alpha chunk (ALPH), and animations (ANMF) composed with
// blending and disposal. The bitstreams are decoded by webp_lossless.cpp
// (VP8L) and webp_lossy.cpp (VP8).

#include <algorithm>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "codecs/webp.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

struct Chunk {
    char id[5] = {};
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
};

std::vector<Chunk> chunks(const std::uint8_t* d, std::size_t n) {
    std::vector<Chunk> out;
    std::size_t pos = 0;
    while (pos + 8 <= n) {
        Chunk c;
        std::memcpy(c.id, d + pos, 4);
        const std::size_t size = readLe32(d + pos + 4);
        c.data = d + pos + 8;
        c.size = std::min(size, n - pos - 8);
        out.push_back(c);
        if (size > n - pos - 8)
            break; // truncated: keep the partial chunk
        pos += 8 + size + (size & 1);
    }
    return out;
}

bool is(const Chunk& c, const char* id) { return std::memcmp(c.id, id, 4) == 0; }

// Applies the ALPH chunk to argb (width x height).
bool applyAlpha(const Chunk& alph, int w, int h, std::vector<std::uint32_t>& argb, std::string& error) {
    if (alph.size < 1)
        return false;
    const std::uint8_t header = alph.data[0];
    const int compression = header & 3;
    const int filter = (header >> 2) & 3;
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<std::uint8_t> a(n, 255);
    if (compression == 0) {
        if (alph.size - 1 < n)
            return false;
        std::memcpy(a.data(), alph.data + 1, n);
    } else if (compression == 1) {
        std::vector<std::uint32_t> green;
        if (!decodeVp8lBody(alph.data + 1, alph.size - 1, w, h, green, error))
            return false;
        for (std::size_t i = 0; i < n; ++i)
            a[i] = static_cast<std::uint8_t>(green[i] >> 8);
    } else {
        error = "webp: unknown alpha compression";
        return false;
    }
    // unfilter (RFC 9649: predictor from left / top / gradient)
    if (filter != 0) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
                int pred;
                if (x == 0 && y == 0)
                    pred = 0;
                else if (y == 0)
                    pred = a[i - 1];
                else if (x == 0)
                    pred = a[i - static_cast<std::size_t>(w)];
                else if (filter == 1)
                    pred = a[i - 1];
                else if (filter == 2)
                    pred = a[i - static_cast<std::size_t>(w)];
                else
                    pred = std::clamp(a[i - 1] + a[i - static_cast<std::size_t>(w)] - a[i - static_cast<std::size_t>(w) - 1], 0, 255);
                a[i] = static_cast<std::uint8_t>(a[i] + pred);
            }
    }
    for (std::size_t i = 0; i < n; ++i)
        argb[i] = (argb[i] & 0x00FFFFFFu) | (std::uint32_t{a[i]} << 24);
    return true;
}

// Decodes one image from its chunks (optional ALPH + VP8, or VP8L).
bool decodeImageChunks(const std::vector<Chunk>& cs, std::vector<std::uint32_t>& argb, int& w, int& h, std::string& error) {
    const Chunk* alph = nullptr;
    for (const Chunk& c : cs) {
        if (is(c, "ALPH")) {
            alph = &c;
        } else if (is(c, "VP8L")) {
            return decodeVp8l(c.data, c.size, argb, w, h, error);
        } else if (is(c, "VP8 ")) {
            if (!decodeVp8(c.data, c.size, argb, w, h, error))
                return false;
            if (alph && !applyAlpha(*alph, w, h, argb, error)) {
                if (error.empty())
                    error = "webp: invalid alpha chunk";
                return false;
            }
            return true;
        }
    }
    error = "webp: no image data";
    return false;
}

Image toImage(const std::vector<std::uint32_t>& argb, int w, int h) {
    Image img(w, h);
    for (int y = 0; y < h; ++y) {
        std::uint8_t* d = img.scanLine(y);
        for (int x = 0; x < w; ++x, d += 4) {
            const std::uint32_t p = argb[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
            storePremultiplied(d, static_cast<std::uint8_t>(p >> 16), static_cast<std::uint8_t>(p >> 8), static_cast<std::uint8_t>(p),
                               static_cast<std::uint8_t>(p >> 24));
        }
    }
    return img;
}

} // namespace

bool isWebp(const std::uint8_t* data, std::size_t size) {
    return size >= 12 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0;
}

std::vector<AnimationFrame> decodeWebpFrames(const std::uint8_t* data, std::size_t size, std::string& error, bool firstOnly,
                                             const FrameSink* sink) {
    std::vector<AnimationFrame> frames;
    if (!isWebp(data, size)) {
        error = "webp: not a WebP file";
        return frames;
    }
    // (a RIFF size below 4 would make riff - 12 wrap around)
    const std::size_t riff = std::clamp<std::size_t>(std::size_t{readLe32(data + 4)} + 8, 12, size);
    const std::vector<Chunk> cs = chunks(data + 12, riff - 12);
    if (cs.empty()) {
        error = "webp: no chunks";
        return frames;
    }
    std::vector<std::uint32_t> argb;
    int w = 0, h = 0;

    const bool extended = is(cs[0], "VP8X");
    const bool animated = extended && cs[0].size >= 10 && (cs[0].data[0] & 0x02);
    std::vector<std::uint8_t> icc, exif; // the ICCP and EXIF chunks (extended files)
    for (const Chunk& c : cs) {
        if (is(c, "ICCP") && icc.empty())
            icc.assign(c.data, c.data + c.size);
        if (is(c, "EXIF") && exif.empty()) // (some writers keep JPEG's "Exif\0\0" in front)
            exif.assign(c.data + (c.size >= 6 && std::memcmp(c.data, "Exif\0\0", 6) == 0 ? 6 : 0), c.data + c.size);
    }
    if (!animated) {
        if (!decodeImageChunks(cs, argb, w, h, error))
            return frames;
        AnimationFrame still{toImage(argb, w, h), 0};
        still.image.setIccProfile(icc);
        still.image.setExif(exif);
        addFrame(frames, std::move(still), sink);
        return frames;
    }

    // animation: frames on a canvas (starts transparent, like browsers)
    const int cw = static_cast<int>((readLe32(cs[0].data + 4) & 0xFFFFFFu) + 1);
    const int ch = static_cast<int>((cs[0].data[7] | (cs[0].data[8] << 8) | (cs[0].data[9] << 16)) + 1);
    if (std::int64_t{cw} * ch > decodeLimits().maxPixels) {
        error = "webp: canvas too large";
        return frames;
    }
    Image canvas(cw, ch);
    for (const Chunk& c : cs) {
        if (!is(c, "ANMF") || c.size < 16)
            continue;
        const int fx = 2 * static_cast<int>(c.data[0] | (c.data[1] << 8) | (c.data[2] << 16));
        const int fy = 2 * static_cast<int>(c.data[3] | (c.data[4] << 8) | (c.data[5] << 16));
        const int duration = c.data[12] | (c.data[13] << 8) | (c.data[14] << 16);
        const bool noBlend = (c.data[15] & 0x02) != 0;
        const bool dispose = (c.data[15] & 0x01) != 0;
        if (!decodeImageChunks(chunks(c.data + 16, c.size - 16), argb, w, h, error)) {
            if (frames.empty())
                return frames;
            break;
        }
        const Image frame = toImage(argb, w, h);
        // the part of the frame that lies on the canvas (damaged files may place it outside)
        const int visW = std::max(0, std::min(w, cw - fx));
        const int visH = std::max(0, std::min(h, ch - fy));
        for (int y = 0; y < visH; ++y) {
            const std::uint8_t* s = frame.scanLine(y);
            std::uint8_t* d = canvas.scanLine(fy + y) + static_cast<std::size_t>(fx) * 4u;
            for (int x = 0; x < visW; ++x, s += 4, d += 4) {
                if (noBlend || s[3] == 255) {
                    std::memcpy(d, s, 4);
                } else if (s[3] != 0) {
                    const std::uint32_t inv = 255u - s[3];
                    for (int k = 0; k < 4; ++k)
                        d[k] = static_cast<std::uint8_t>(s[k] + div255(d[k] * inv));
                }
            }
        }
        AnimationFrame composed{canvas, duration};
        if (frames.empty()) { // (the layer takes them from the first frame)
            composed.image.setIccProfile(icc);
            composed.image.setExif(exif);
        }
        if (!addFrame(frames, std::move(composed), sink) || firstOnly)
            break;
        if (dispose)
            for (int y = 0; y < visH; ++y)
                std::memset(canvas.scanLine(fy + y) + static_cast<std::size_t>(fx) * 4u, 0, static_cast<std::size_t>(visW) * 4u);
    }
    if (frames.empty() && error.empty())
        error = "webp: no frames";
    return frames;
}

Image decodeWebp(const std::uint8_t* data, std::size_t size, std::string& error) {
    std::vector<AnimationFrame> f = decodeWebpFrames(data, size, error, true);
    return f.empty() ? Image() : std::move(f.front().image);
}

} // namespace lmb::detail
