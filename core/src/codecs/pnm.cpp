// Own Netpbm decoder and encoder: PBM/PGM/PPM in ASCII (P1-P3) and binary
// (P4-P6), any maxval up to 65535, and PAM (P7) with depth 1-4
// (BLACKANDWHITE/GRAYSCALE, RGB and the _ALPHA variants).

#include <cctype>
#include <cstring>
#include <string_view>

#include "codecs/codecs.h"
#include "pixel_ops.h"

namespace lmb::detail {

bool isPnm(const std::uint8_t* data, std::size_t size) {
    return size >= 3 && data[0] == 'P' && data[1] >= '1' && data[1] <= '7' && std::isspace(data[2]);
}

namespace {

class Tokens {
public:
    Tokens(const std::uint8_t* d, std::size_t n, std::size_t pos) : d_(d), n_(n), pos_(pos) {}
    // next whitespace-separated token, skipping '#' comments
    std::string_view next() {
        for (;;) {
            while (pos_ < n_ && std::isspace(d_[pos_]))
                ++pos_;
            if (pos_ < n_ && d_[pos_] == '#') {
                while (pos_ < n_ && d_[pos_] != '\n' && d_[pos_] != '\r')
                    ++pos_;
                continue;
            }
            break;
        }
        const std::size_t start = pos_;
        while (pos_ < n_ && !std::isspace(d_[pos_]) && d_[pos_] != '#')
            ++pos_;
        return {reinterpret_cast<const char*>(d_ + start), pos_ - start};
    }
    bool number(std::uint32_t& v) {
        const std::string_view t = next();
        if (t.empty() || t.size() > 9)
            return false;
        v = 0;
        for (char c : t) {
            if (c < '0' || c > '9')
                return false;
            v = v * 10 + static_cast<std::uint32_t>(c - '0');
        }
        return true;
    }
    // P1 allows digits without separators
    bool bit(std::uint32_t& v) {
        while (pos_ < n_ && (std::isspace(d_[pos_]) || d_[pos_] == '#')) {
            if (d_[pos_] == '#')
                while (pos_ < n_ && d_[pos_] != '\n')
                    ++pos_;
            else
                ++pos_;
        }
        if (pos_ >= n_ || (d_[pos_] != '0' && d_[pos_] != '1'))
            return false;
        v = static_cast<std::uint32_t>(d_[pos_++] - '0');
        return true;
    }
    std::size_t pos() const { return pos_; }
    void skipOneWhitespace() {
        if (pos_ < n_ && std::isspace(d_[pos_]))
            ++pos_;
    }

private:
    const std::uint8_t* d_;
    std::size_t n_;
    std::size_t pos_;
};

} // namespace

Image decodePnm(const std::uint8_t* data, std::size_t size, std::string& error) {
    if (!isPnm(data, size)) {
        error = "pnm: not a Netpbm file";
        return {};
    }
    const int kind = data[1] - '0';
    Tokens t(data, size, 2);
    std::uint32_t w = 0, h = 0, maxval = 1, depth = 0;
    bool alpha = false;
    if (kind == 7) {
        std::string tupltype;
        for (;;) {
            const std::string_view key = t.next();
            if (key.empty()) {
                error = "pnm: truncated PAM header";
                return {};
            }
            if (key == "ENDHDR")
                break;
            if (key == "WIDTH" && !t.number(w)) w = 0;
            else if (key == "HEIGHT" && !t.number(h)) h = 0;
            else if (key == "DEPTH" && !t.number(depth)) depth = 0;
            else if (key == "MAXVAL" && !t.number(maxval)) maxval = 0;
            else if (key == "TUPLTYPE") tupltype = std::string(t.next());
        }
        alpha = tupltype.find("_ALPHA") != std::string::npos || depth == 2 || depth == 4;
        if (depth < 1 || depth > 4) {
            error = "pnm: unsupported PAM depth";
            return {};
        }
    } else {
        if (!t.number(w) || !t.number(h) || ((kind != 1 && kind != 4) && !t.number(maxval))) {
            error = "pnm: invalid header";
            return {};
        }
        depth = (kind == 3 || kind == 6) ? 3 : 1;
    }
    if (w == 0 || h == 0 || maxval == 0 || maxval > 65535 || std::uint64_t{w} * h > static_cast<std::uint64_t>(decodeLimits().maxPixels)) {
        error = "pnm: invalid size or maxval";
        return {};
    }
    Image img(static_cast<int>(w), static_cast<int>(h));
    if (img.isNull()) {
        error = "pnm: out of memory";
        return {};
    }
    auto scale = [maxval](std::uint32_t v) -> std::uint8_t {
        if (v > maxval)
            v = maxval;
        return static_cast<std::uint8_t>((v * 255u + maxval / 2u) / maxval);
    };
    auto store = [&](std::uint8_t* p, const std::uint32_t* s) {
        std::uint8_t c[4];
        for (std::uint32_t k = 0; k < depth; ++k)
            c[k] = scale(s[k]);
        const bool rgb = depth >= 3;
        const std::uint8_t r = c[0], g = rgb ? c[1] : c[0], b = rgb ? c[2] : c[0];
        const std::uint8_t a = alpha ? c[depth - 1] : 255;
        storePremultiplied(p, r, g, b, a);
    };

    std::uint32_t sample[4] = {};
    if (kind <= 3) { // ASCII
        for (std::uint32_t y = 0; y < h; ++y) {
            std::uint8_t* row = img.scanLine(static_cast<int>(y));
            for (std::uint32_t x = 0; x < w; ++x) {
                bool ok = true;
                if (kind == 1) {
                    ok = t.bit(sample[0]);
                    sample[0] = sample[0] ? 0 : 1; // PBM: 1 = black
                } else {
                    for (std::uint32_t k = 0; k < depth && ok; ++k)
                        ok = t.number(sample[k]);
                }
                if (!ok) {
                    error = "pnm: truncated or invalid ASCII data";
                    return {};
                }
                store(row + x * 4u, sample);
            }
        }
        return img;
    }
    t.skipOneWhitespace();
    std::size_t pos = t.pos();
    if (kind == 4) {
        const std::size_t rowBytes = (w + 7) / 8;
        if (pos + rowBytes * h > size) {
            error = "pnm: truncated image data";
            return {};
        }
        for (std::uint32_t y = 0; y < h; ++y) {
            std::uint8_t* row = img.scanLine(static_cast<int>(y));
            const std::uint8_t* s = data + pos + y * rowBytes;
            for (std::uint32_t x = 0; x < w; ++x) {
                sample[0] = (s[x >> 3] & (0x80 >> (x & 7))) ? 0 : 1;
                store(row + x * 4u, sample);
            }
        }
        return img;
    }
    const std::size_t bytesPerSample = maxval > 255 ? 2 : 1;
    const std::size_t need = std::size_t{w} * h * depth * bytesPerSample;
    if (pos > size || size - pos < need) {
        error = "pnm: truncated image data";
        return {};
    }
    const std::uint8_t* s = data + pos;
    for (std::uint32_t y = 0; y < h; ++y) {
        std::uint8_t* row = img.scanLine(static_cast<int>(y));
        for (std::uint32_t x = 0; x < w; ++x) {
            for (std::uint32_t k = 0; k < depth; ++k, s += bytesPerSample)
                sample[k] = bytesPerSample == 2 ? (std::uint32_t{s[0]} << 8 | s[1]) : s[0];
            store(row + x * 4u, sample);
        }
    }
    return img;
}

std::vector<std::uint8_t> encodePnm(const Image& image, bool keepAlpha) {
    const int w = image.width(), h = image.height();
    bool alpha = false, gray = true;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* p = image.scanLine(y) + x * 4;
            alpha = alpha || (keepAlpha && p[3] != 255);
            gray = gray && p[0] == p[1] && p[1] == p[2];
        }
    std::string header;
    int depth;
    if (alpha) {
        depth = gray ? 2 : 4;
        header = "P7\nWIDTH " + std::to_string(w) + "\nHEIGHT " + std::to_string(h) + "\nDEPTH " + std::to_string(depth) +
                 "\nMAXVAL 255\nTUPLTYPE " + (gray ? "GRAYSCALE_ALPHA" : "RGB_ALPHA") + "\nENDHDR\n";
    } else {
        depth = gray ? 1 : 3;
        header = std::string(gray ? "P5\n" : "P6\n") + std::to_string(w) + " " + std::to_string(h) + "\n255\n";
    }
    std::vector<std::uint8_t> out(header.begin(), header.end());
    out.reserve(out.size() + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * static_cast<std::size_t>(depth));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* p = image.scanLine(y) + x * 4;
            const std::uint8_t a = p[3];
            auto c = [&](int k) { return alpha ? unpremultiply(p[k], a) : (a == 255 ? p[k] : unpremultiply(p[k], a)); };
            if (gray) {
                out.push_back(c(0));
            } else {
                out.push_back(c(2));
                out.push_back(c(1));
                out.push_back(c(0));
            }
            if (alpha)
                out.push_back(a);
        }
    return out;
}

} // namespace lmb::detail
