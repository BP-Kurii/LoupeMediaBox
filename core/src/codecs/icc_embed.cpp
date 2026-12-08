// ICC profiles written into encoded files: PNG iCCP, JPEG APP2, WebP ICCP.
#include <algorithm>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "codecs/checksum.h"
#include "codecs/deflate.h"

namespace lmb::detail {

namespace {
void be32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int s = 24; s >= 0; s -= 8)
        v.push_back(static_cast<std::uint8_t>(x >> s));
}
void append(std::vector<std::uint8_t>& v, const char* s, std::size_t n) {
    v.insert(v.end(), reinterpret_cast<const std::uint8_t*>(s), reinterpret_cast<const std::uint8_t*>(s) + n);
}
void le32(std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t x) {
    for (int i = 0; i < 4; ++i)
        v[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(x >> (8 * i));
}
} // namespace

bool exifSetOrientation(std::vector<std::uint8_t>& t, int value) {
    if (t.size() < 8)
        return false;
    const bool le = t[0] == 'I' && t[1] == 'I';
    if (!le && !(t[0] == 'M' && t[1] == 'M'))
        return false;
    auto b = [&](std::size_t o) -> std::uint32_t { return t[o]; };
    auto u16 = [&](std::size_t o) -> std::uint32_t { return le ? b(o) | (b(o + 1) << 8) : (b(o) << 8) | b(o + 1); };
    const std::size_t ifd = le ? (b(4) | (b(5) << 8) | (b(6) << 16) | (b(7) << 24)) : ((b(4) << 24) | (b(5) << 16) | (b(6) << 8) | b(7));
    if (ifd + 2 > t.size())
        return false;
    const std::size_t count = u16(ifd);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t e = ifd + 2 + i * 12;
        if (e + 12 > t.size())
            return false;
        if (u16(e) == 0x0112 && u16(e + 2) == 3) { // SHORT, inline value
            t[e + 8] = static_cast<std::uint8_t>(le ? value : 0);
            t[e + 9] = static_cast<std::uint8_t>(le ? 0 : value);
            return true;
        }
    }
    return false;
}

std::vector<std::uint8_t> embedExifPng(std::vector<std::uint8_t> png, const std::vector<std::uint8_t>& exif) {
    if (exif.empty() || png.size() < 33 || exif.size() > 0x7FFFFFF0u)
        return png;
    std::vector<std::uint8_t> body;
    append(body, "eXIf", 4);
    body.insert(body.end(), exif.begin(), exif.end());
    std::vector<std::uint8_t> chunk;
    be32(chunk, static_cast<std::uint32_t>(exif.size()));
    chunk.insert(chunk.end(), body.begin(), body.end());
    be32(chunk, crc32(0, body.data(), body.size()));
    png.insert(png.begin() + 33, chunk.begin(), chunk.end());
    return png;
}

std::vector<std::uint8_t> embedIccPng(std::vector<std::uint8_t> png, const std::vector<std::uint8_t>& icc) {
    if (icc.empty() || png.size() < 33)
        return png;
    std::vector<std::uint8_t> body;
    append(body, "iCCPICC profile\0\0", 17); // type, name, its 0, compression method 0 (zlib)
    const std::vector<std::uint8_t> z = zlibCompress(icc.data(), icc.size(), 9);
    body.insert(body.end(), z.begin(), z.end());
    std::vector<std::uint8_t> chunk;
    be32(chunk, static_cast<std::uint32_t>(body.size() - 4));
    chunk.insert(chunk.end(), body.begin(), body.end());
    be32(chunk, crc32(0, body.data(), body.size()));
    png.insert(png.begin() + 33, chunk.begin(), chunk.end()); // after the signature (8) and IHDR (25)
    return png;
}

std::vector<std::uint8_t> embedIccJpeg(std::vector<std::uint8_t> jpeg, const std::vector<std::uint8_t>& icc) {
    if (icc.empty() || jpeg.size() < 4)
        return jpeg;
    std::size_t at = 2; // after SOI, and after a JFIF APP0
    if (jpeg[2] == 0xFF && jpeg[3] == 0xE0 && jpeg.size() >= 6)
        at = 4 + readBe16(jpeg.data() + 4);
    constexpr std::size_t kChunk = 65519; // 65535 - 2 (length) - 14 (identifier, numbers)
    const std::size_t count = (icc.size() + kChunk - 1) / kChunk;
    if (count > 255)
        return jpeg; // (16 MB of profile: not possible in JPEG)
    std::vector<std::uint8_t> segs;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t n = std::min(kChunk, icc.size() - i * kChunk);
        segs.push_back(0xFF);
        segs.push_back(0xE2);
        const std::size_t len = n + 16;
        segs.push_back(static_cast<std::uint8_t>(len >> 8));
        segs.push_back(static_cast<std::uint8_t>(len));
        append(segs, "ICC_PROFILE\0", 12);
        segs.push_back(static_cast<std::uint8_t>(i + 1));
        segs.push_back(static_cast<std::uint8_t>(count));
        segs.insert(segs.end(), icc.begin() + static_cast<std::ptrdiff_t>(i * kChunk), icc.begin() + static_cast<std::ptrdiff_t>(i * kChunk + n));
    }
    jpeg.insert(jpeg.begin() + static_cast<std::ptrdiff_t>(at), segs.begin(), segs.end());
    return jpeg;
}

std::vector<std::uint8_t> embedWebpMetadata(std::vector<std::uint8_t> webp, const std::vector<std::uint8_t>& icc, const std::vector<std::uint8_t>& exif,
                                            const Image& image) {
    if ((icc.empty() && exif.empty()) || webp.size() < 20)
        return webp;
    auto chunk = [](const char* type, const std::vector<std::uint8_t>& body) {
        std::vector<std::uint8_t> c;
        append(c, type, 4);
        append(c, "\0\0\0\0", 4);
        le32(c, 4, static_cast<std::uint32_t>(body.size()));
        c.insert(c.end(), body.begin(), body.end());
        if (c.size() & 1)
            c.push_back(0);
        return c;
    };
    const std::uint8_t flags = static_cast<std::uint8_t>((icc.empty() ? 0 : 0x20) | (exif.empty() ? 0 : 0x08));
    std::vector<std::uint8_t> out(webp.begin(), webp.begin() + 12);
    std::size_t body = 12; // where the image chunks start
    if (std::memcmp(webp.data() + 12, "VP8X", 4) == 0) { // extended already (lossy with alpha)
        body = 12 + 18;
        out.insert(out.end(), webp.begin() + 12, webp.begin() + static_cast<std::ptrdiff_t>(body));
        out[20] |= flags;
    } else { // simple file: a VP8X header in front
        std::vector<std::uint8_t> vp8x;
        append(vp8x, "VP8X\x0a\0\0\0\0\0\0\0", 12);
        vp8x[8] = flags;
        if (!isOpaque(image))
            vp8x[8] |= 0x10;
        const auto w = static_cast<std::uint32_t>(image.width() - 1), h = static_cast<std::uint32_t>(image.height() - 1);
        for (int i = 0; i < 3; ++i)
            vp8x.push_back(static_cast<std::uint8_t>(w >> (8 * i)));
        for (int i = 0; i < 3; ++i)
            vp8x.push_back(static_cast<std::uint8_t>(h >> (8 * i)));
        out.insert(out.end(), vp8x.begin(), vp8x.end());
    }
    if (!icc.empty()) {
        const auto c = chunk("ICCP", icc);
        out.insert(out.end(), c.begin(), c.end());
    }
    out.insert(out.end(), webp.begin() + static_cast<std::ptrdiff_t>(body), webp.end());
    if (!exif.empty()) {
        const auto c = chunk("EXIF", exif);
        out.insert(out.end(), c.begin(), c.end());
    }
    le32(out, 4, static_cast<std::uint32_t>(out.size() - 8));
    return out;
}

} // namespace lmb::detail
