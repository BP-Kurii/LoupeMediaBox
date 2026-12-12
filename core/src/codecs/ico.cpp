// Own ICO/CUR decoder and ICO encoder. An icon holds several images (BMP
// "DIB" without file header, plus a 1-bit AND mask, or embedded PNG); the
// decoder returns the largest one with the most colors. The encoder writes
// PNG entries (supported since Windows Vista).

#include <algorithm>
#include <cmath>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "adjust.h"
#include "downscale.h"

namespace lmb::detail {

bool isIco(const std::uint8_t* data, std::size_t size) {
    return size >= 22 && data[0] == 0 && data[1] == 0 && (data[2] == 1 || data[2] == 2) && data[3] == 0 &&
           readLe16(data + 4) > 0 && size >= 6u + 16u * readLe16(data + 4);
}

namespace {

Image decodeDib(const std::uint8_t* d, std::size_t n, std::string& error) {
    if (n < 40 || readLe32(d) < 40) {
        error = "ico: invalid image header";
        return {};
    }
    const std::uint32_t headerSize = readLe32(d);
    const std::int32_t width = readLe32s(d + 4);
    const std::int32_t height = readLe32s(d + 8) / 2; // XOR image + AND mask
    const int bpp = readLe16(d + 14);
    const std::uint32_t compression = readLe32(d + 16);
    std::uint32_t colors = readLe32(d + 32);
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
        error = "ico: invalid image size";
        return {};
    }
    if (bpp <= 8 && colors == 0)
        colors = 1u << bpp;
    if (bpp > 8)
        colors = 0;
    std::size_t masks = compression == 3 && headerSize == 40 ? 12 : 0;
    const std::size_t pixelOffset = 14u + headerSize + masks + colors * 4u;

    // as a BMP file: file header + DIB with the real height
    std::vector<std::uint8_t> bmp(14 + n);
    bmp[0] = 'B';
    bmp[1] = 'M';
    auto le32 = [&](std::size_t at, std::uint32_t v) {
        for (int k = 0; k < 4; ++k)
            bmp[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
    };
    le32(2, static_cast<std::uint32_t>(bmp.size()));
    le32(10, static_cast<std::uint32_t>(pixelOffset));
    std::memcpy(bmp.data() + 14, d, n);
    le32(14 + 8, static_cast<std::uint32_t>(height));
    Image img = decodeBmp(bmp.data(), bmp.size(), error);
    if (img.isNull())
        return img;

    // a 32-bit image with real alpha ignores the AND mask (decodeBmp already made
    // all-zero alpha opaque); everything else is masked
    if (bpp == 32)
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                if (img.scanLine(y)[x * 4 + 3] != 255)
                    return img;
    const std::size_t xorRow = ((static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp) + 31) / 32) * 4;
    const std::size_t andRow = ((static_cast<std::size_t>(width) + 31) / 32) * 4;
    const std::size_t andOffset = (pixelOffset - 14) + xorRow * static_cast<std::size_t>(height);
    if (andOffset + andRow * static_cast<std::size_t>(height) > n)
        return img; // no mask stored: opaque
    for (int y = 0; y < height; ++y) {
        const std::uint8_t* m = d + andOffset + static_cast<std::size_t>(height - 1 - y) * andRow;
        std::uint8_t* p = img.scanLine(y);
        for (int x = 0; x < width; ++x)
            if (m[x >> 3] & (0x80 >> (x & 7)))
                std::memset(p + x * 4, 0, 4);
    }
    return img;
}

} // namespace

namespace {
// the valid entries, largest (then deepest) first; equal ones keep the file order
std::vector<int> icoOrder(const std::uint8_t* data, std::size_t size) {
    std::vector<std::pair<std::int64_t, int>> scored;
    if (!isIco(data, size))
        return {};
    const int count = readLe16(data + 4);
    for (int i = 0; i < count; ++i) {
        if (6u + 16u * static_cast<std::size_t>(i) + 16u > size)
            break;
        const std::uint8_t* e = data + 6 + 16 * i;
        const std::uint32_t len = readLe32(e + 8), off = readLe32(e + 12);
        if (off >= size || len > size - off || len < 8)
            continue;
        int w = e[0] ? e[0] : 256, h = e[1] ? e[1] : 256;
        int bits = data[2] == 1 ? readLe16(e + 6) : 0;
        const std::uint8_t* d = data + off;
        if (isPng(d, len) && len >= 24) {
            w = static_cast<int>(readBe32(d + 16));
            h = static_cast<int>(readBe32(d + 20));
            bits = 32;
        } else if (len >= 16) {
            w = readLe32s(d + 4);
            h = readLe32s(d + 8) / 2;
            bits = readLe16(d + 14);
        }
        // (sizes clamped: a damaged entry's 32-bit size would overflow the score)
        const auto side = [](int v) { return std::int64_t{std::clamp(v, 0, 1 << 20)}; };
        scored.push_back({side(w) * side(h) * 64 + std::clamp(bits, 0, 64), i});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<int> order;
    for (const auto& [score, i] : scored)
        order.push_back(i);
    return order;
}
} // namespace

int icoPageCount(const std::uint8_t* data, std::size_t size) { return static_cast<int>(icoOrder(data, size).size()); }

Image decodeIcoPage(const std::uint8_t* data, std::size_t size, int page, std::string& error) {
    if (!isIco(data, size)) {
        error = "ico: not an ICO/CUR file";
        return {};
    }
    const std::vector<int> order = icoOrder(data, size);
    if (order.empty()) {
        error = "ico: no valid image entry";
        return {};
    }
    if (page < 0 || static_cast<std::size_t>(page) >= order.size()) {
        error = "ico: there is no page " + std::to_string(page + 1) + " (" + std::to_string(order.size()) + " entries)";
        return {};
    }
    const std::uint8_t* e = data + 6 + 16 * order[static_cast<std::size_t>(page)];
    const std::uint8_t* d = data + readLe32(e + 12);
    const std::size_t len = readLe32(e + 8);
    if (isPng(d, len))
        return decodePng(d, len, error);
    return decodeDib(d, len, error);
}

Image decodeIco(const std::uint8_t* data, std::size_t size, std::string& error) { return decodeIcoPage(data, size, 0, error); }

std::vector<std::uint8_t> encodeIco(const Image& image) {
    const std::vector<std::uint8_t> png = encodePng(image, 9, true);
    std::vector<std::uint8_t> out = {0, 0, 1, 0, 1, 0};
    out.push_back(static_cast<std::uint8_t>(image.width() >= 256 ? 0 : image.width()));
    out.push_back(static_cast<std::uint8_t>(image.height() >= 256 ? 0 : image.height()));
    out.insert(out.end(), {0, 0, 1, 0, 32, 0}); // colors, reserved, planes, bit count
    auto le32 = [&](std::uint32_t v) {
        for (int k = 0; k < 4; ++k)
            out.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
    };
    le32(static_cast<std::uint32_t>(png.size()));
    le32(22);
    out.insert(out.end(), png.begin(), png.end());
    return out;
}

namespace {
// a 32-bit DIB (BITMAPINFOHEADER, straight BGRA bottom-up) plus the 1-bit AND mask (1 = transparent)
std::vector<std::uint8_t> dibEntry(const Image& img) {
    const int w = img.width(), h = img.height();
    std::vector<std::uint8_t> out;
    auto le32 = [&](std::uint32_t v) {
        for (int k = 0; k < 4; ++k)
            out.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
    };
    auto le16 = [&](std::uint32_t v) {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    le32(40);
    le32(static_cast<std::uint32_t>(w));
    le32(static_cast<std::uint32_t>(h * 2)); // the image and the mask
    le16(1);
    le16(32);
    le32(0); // BI_RGB
    const std::size_t maskRow = ((static_cast<std::size_t>(w) + 31) / 32) * 4;
    le32(static_cast<std::uint32_t>(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u + maskRow * static_cast<std::size_t>(h)));
    le32(0);
    le32(0);
    le32(0);
    le32(0);
    for (int y = h - 1; y >= 0; --y)
        for (int x = 0; x < w; ++x) {
            const Color c = img.pixelColor(x, y);
            out.insert(out.end(), {c.b, c.g, c.r, c.a});
        }
    for (int y = h - 1; y >= 0; --y) {
        std::vector<std::uint8_t> row(maskRow, 0);
        for (int x = 0; x < w; ++x)
            if (img.scanLine(y)[x * 4 + 3] == 0)
                row[static_cast<std::size_t>(x) / 8] |= static_cast<std::uint8_t>(0x80 >> (x & 7));
        out.insert(out.end(), row.begin(), row.end());
    }
    return out;
}

// the image fitted into size x size (aspect kept, centered on transparency)
Image fitted(const Image& src, int size) {
    const double f = static_cast<double>(size) / std::max(src.width(), src.height());
    const int w = std::max(1, static_cast<int>(std::lround(src.width() * f))), h = std::max(1, static_cast<int>(std::lround(src.height() * f)));
    Image scaled;
    if (w == src.width() && h == src.height())
        scaled = src;
    else if (f < 1.0)
        downscaleLanczos(src, 1.0, f, 0.0, 0.0, w, h, scaled);
    else
        upscaleBicubic(src, f, 0.0, 0.0, w, h, scaled);
    if (w == size && h == size)
        return scaled;
    Image out(size, size);
    out.fill(Color::fromRgba(0, 0, 0, 0));
    const int ox = (size - w) / 2, oy = (size - h) / 2;
    for (int y = 0; y < h; ++y)
        std::memcpy(out.scanLine(oy + y) + static_cast<std::size_t>(ox) * 4u, scaled.scanLine(y), static_cast<std::size_t>(w) * 4u);
    return out;
}
} // namespace

std::vector<std::uint8_t> encodeIcoSizes(const Image& image, const std::vector<int>& sizes) {
    std::vector<int> list = sizes;
    std::sort(list.begin(), list.end());
    list.erase(std::unique(list.begin(), list.end()), list.end());
    std::vector<std::vector<std::uint8_t>> entries;
    for (int s : list) {
        const Image img = fitted(image, s);
        entries.push_back(s >= 256 ? encodePng(img, 9, true, true) : dibEntry(img));
    }
    std::vector<std::uint8_t> out = {0, 0, 1, 0, static_cast<std::uint8_t>(list.size()), static_cast<std::uint8_t>(list.size() >> 8)};
    auto le32 = [&](std::uint32_t v) {
        for (int k = 0; k < 4; ++k)
            out.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
    };
    std::uint32_t at = static_cast<std::uint32_t>(6 + 16 * list.size());
    for (std::size_t i = 0; i < list.size(); ++i) {
        out.push_back(static_cast<std::uint8_t>(list[i] >= 256 ? 0 : list[i]));
        out.push_back(static_cast<std::uint8_t>(list[i] >= 256 ? 0 : list[i]));
        out.insert(out.end(), {0, 0, 1, 0, 32, 0});
        le32(static_cast<std::uint32_t>(entries[i].size()));
        le32(at);
        at += static_cast<std::uint32_t>(entries[i].size());
    }
    for (const auto& e : entries)
        out.insert(out.end(), e.begin(), e.end());
    return out;
}

} // namespace lmb::detail
