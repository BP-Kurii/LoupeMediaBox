// EPS / PostScript: rendered by Ghostscript when it is installed
// (a separate process with -dSAFER, found in PATH; LMB_GHOSTSCRIPT overrides
// the path, "none" disables it). Without Ghostscript the embedded preview is
// shown: the TIFF of a DOS EPS binary header, or an EPSI hex preview.

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string_view>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "io/file_io.h"
#include "codecs/ghostscript.h"
#include "io/process.h"

namespace lmb::detail {

namespace {

bool isDosEps(const std::uint8_t* d, std::size_t n) {
    return n >= 30 && d[0] == 0xC5 && d[1] == 0xD0 && d[2] == 0xD3 && d[3] == 0xC6;
}

// "%%BeginPreview: width height depth lines" followed by "%hexhex..." lines (0 = white).
Image epsiPreview(std::string_view ps, std::string& error) {
    const std::size_t begin = ps.find("%%BeginPreview:");
    if (begin == std::string_view::npos)
        return {};
    std::size_t pos = begin + 15;
    long v[4] = {};
    for (long& x : v) {
        while (pos < ps.size() && (ps[pos] == ' ' || ps[pos] == '\t'))
            ++pos;
        const std::size_t start = pos;
        while (pos < ps.size() && ps[pos] >= '0' && ps[pos] <= '9')
            ++pos;
        if (pos == start || pos - start > 6) {
            error = "eps: invalid EPSI preview header";
            return {};
        }
        x = std::strtol(std::string(ps.substr(start, pos - start)).c_str(), nullptr, 10);
    }
    const long w = v[0], h = v[1], depth = v[2];
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || (depth != 1 && depth != 2 && depth != 4 && depth != 8)) {
        error = "eps: unsupported EPSI preview";
        return {};
    }
    const std::size_t end = ps.find("%%EndPreview", pos);
    const std::string_view body = ps.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos);
    std::vector<std::uint8_t> bytes;
    int nibble = -1;
    bool comment = false; // only the data after the '%' of each line
    for (std::size_t i = 0; i < body.size(); ++i) {
        const char c = body[i];
        if (c == '\n' || c == '\r') {
            comment = false;
            continue;
        }
        if (c == '%') {
            comment = true;
            continue;
        }
        if (!comment)
            continue;
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else continue;
        if (nibble < 0) {
            nibble = d;
        } else {
            bytes.push_back(static_cast<std::uint8_t>(nibble << 4 | d));
            nibble = -1;
        }
    }
    const std::size_t rowBytes = (static_cast<std::size_t>(w) * static_cast<std::size_t>(depth) + 7) / 8;
    if (bytes.size() < rowBytes * static_cast<std::size_t>(h)) {
        error = "eps: truncated EPSI preview";
        return {};
    }
    Image img(static_cast<int>(w), static_cast<int>(h));
    const int maxv = (1 << depth) - 1;
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* row = bytes.data() + static_cast<std::size_t>(y) * rowBytes;
        std::uint8_t* out = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const std::size_t bit = static_cast<std::size_t>(x) * static_cast<std::size_t>(depth);
            const int value = (row[bit / 8] >> (8 - depth - static_cast<int>(bit % 8))) & maxv;
            const auto gray = static_cast<std::uint8_t>(255 - value * 255 / maxv);
            out[x * 4] = out[x * 4 + 1] = out[x * 4 + 2] = gray;
            out[x * 4 + 3] = 255;
        }
    }
    return img;
}

} // namespace

bool isEps(const std::uint8_t* data, std::size_t size) {
    if (isDosEps(data, size))
        return true;
    return size >= 4 && std::memcmp(data, "%!PS", 4) == 0;
}

Image decodeEps(const std::uint8_t* data, std::size_t size, std::string& error) {
    const std::uint8_t* ps = data;
    std::size_t psSize = size;
    const std::uint8_t* tiff = nullptr;
    std::size_t tiffSize = 0;
    if (isDosEps(data, size)) {
        const std::uint32_t psStart = readLe32(data + 4), psLen = readLe32(data + 8);
        const std::uint32_t tiffStart = readLe32(data + 20), tiffLen = readLe32(data + 24);
        if (psStart >= size || psLen > size - psStart) {
            error = "eps: invalid DOS EPS header";
            return {};
        }
        ps = data + psStart;
        psSize = psLen;
        if (tiffStart && tiffLen && tiffStart < size && tiffLen <= size - tiffStart) {
            tiff = data + tiffStart;
            tiffSize = tiffLen;
        }
    }
    std::string gsError;
    if (const std::string gs = ghostscript(); !gs.empty()) {
        Image img = renderWithGhostscript(gs, ps, psSize, ".eps", {"-dEPSCrop", "-dFirstPage=1", "-dLastPage=1"}, gsError);
        if (img.isNull())
            gsError = "eps: " + gsError;
        if (!img.isNull())
            return img;
    } else {
        gsError = "eps: ghostscript not found";
    }
    // the embedded preview
    std::string previewError;
    if (tiff) {
        Image img = decodeTiff(tiff, tiffSize, previewError);
        if (!img.isNull())
            return img;
    }
    Image img = epsiPreview(std::string_view(reinterpret_cast<const char*>(ps), psSize), previewError);
    if (!img.isNull())
        return img;
    error = gsError + (previewError.empty() ? " and the file has no preview" : " (" + previewError + ")");
    return {};
}

} // namespace lmb::detail
