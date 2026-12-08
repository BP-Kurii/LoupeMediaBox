// Animated saving (ISaveOptions::animationWriter): GIF, APNG and animated WebP. Each writer
// takes whole pictures and stores only the rectangle that changed since the previous one;
// identical frames are merged into the one before.

#include <algorithm>
#include <cstring>

#include "codecs/checksum.h"
#include "codecs/codecs.h"
#include "codecs/exif.h"
#include "io/file_io.h"
#include "lmb/save_options.h"

namespace lmb {

namespace {

bool setError(std::string* error, const std::string& message) {
    if (error)
        *error = message;
    return false;
}

// The rectangle where a and b differ (x1 <= x0: nowhere).
void changedRect(const Image& a, const Image& b, int& x0, int& y0, int& x1, int& y1) {
    const int w = a.width(), h = a.height();
    x0 = w, y0 = h, x1 = 0, y1 = 0;
    const std::size_t rowBytes = static_cast<std::size_t>(w) * 4u;
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* pa = a.scanLine(y);
        const std::uint8_t* pb = b.scanLine(y);
        if (std::memcmp(pa, pb, rowBytes) == 0)
            continue;
        y0 = std::min(y0, y);
        y1 = y + 1;
        for (int x = 0; x < w; ++x)
            if (std::memcmp(pa + x * 4, pb + x * 4, 4) != 0) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x + 1);
            }
    }
}

Image crop(const Image& img, int x0, int y0, int x1, int y1) {
    if (x0 == 0 && y0 == 0 && x1 == img.width() && y1 == img.height())
        return img;
    Image part(x1 - x0, y1 - y0);
    for (int y = y0; y < y1; ++y)
        std::memcpy(part.scanLine(y - y0), img.scanLine(y) + static_cast<std::size_t>(x0) * 4u, static_cast<std::size_t>(x1 - x0) * 4u);
    return part;
}

void be32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int i = 3; i >= 0; --i)
        v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
}
void be16(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 8));
    v.push_back(static_cast<std::uint8_t>(x));
}
void le24(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int i = 0; i < 3; ++i)
        v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
}
void le32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int i = 0; i < 4; ++i)
        v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
}

// how often the whole animation plays (APNG num_plays, WebP loop count): 0 forever
std::uint32_t plays(int loops) { return loops < 0 ? 1u : loops == 0 ? 0u : static_cast<std::uint32_t>(std::min(loops, 65534)) + 1u; }

// ---- GIF ----
class GifWriter : public IAnimationWriter {
public:
    GifWriter(std::string path, Size size, const GifSaveOptions& o)
        : path_(std::move(path)), writer_(size.width, size.height, o.colors, o.dither, o.loops) {}
    bool addFrame(const Image& frame, int durationMs, std::string* error) override {
        return writer_.add(frame, durationMs) || setError(error, "gif: the frame has another size");
    }
    bool finish(std::string* error) override {
        if (writer_.frames() == 0)
            return setError(error, "no frames");
        std::string err;
        return detail::writeFile(path_, writer_.finish(), err) || setError(error, err);
    }

private:
    std::string path_;
    detail::GifAnimationWriter writer_;
};

// ---- APNG ----
class ApngWriter : public IAnimationWriter {
public:
    ApngWriter(std::string path, Size size, const PngSaveOptions& o) : path_(std::move(path)), size_(size), o_(o) {}

    bool addFrame(const Image& frame, int durationMs, std::string* error) override {
        if (frame.size() != size_)
            return setError(error, "png: the frame has another size");
        const int ms = std::max(0, durationMs);
        int x0 = 0, y0 = 0, x1 = size_.width, y1 = size_.height;
        if (!frames_.empty()) {
            changedRect(frame, prev_, x0, y0, x1, y1);
            if (x1 <= x0) { // the previous frame shows longer
                frames_.back().ms += ms;
                return true;
            }
        } else {
            icc_ = frame.iccProfile();
            exif_ = detail::exifForSave(frame.exif(), size_);
        }
        // the frame's zlib stream: the IDAT data of a PNG of the rectangle (always RGBA: one color type)
        const std::vector<std::uint8_t> png = detail::encodePng(crop(frame, x0, y0, x1, y1), o_.compressionLevel, true, true);
        Frame f{x0, y0, x1 - x0, y1 - y0, ms, {}};
        for (std::size_t p = 8; p + 12 <= png.size();) {
            const std::uint32_t len = (std::uint32_t{png[p]} << 24) | (std::uint32_t{png[p + 1]} << 16) | (std::uint32_t{png[p + 2]} << 8) | png[p + 3];
            if (std::memcmp(png.data() + p + 4, "IDAT", 4) == 0)
                f.data.insert(f.data.end(), png.begin() + static_cast<std::ptrdiff_t>(p + 8), png.begin() + static_cast<std::ptrdiff_t>(p + 8 + len));
            p += 12 + len;
        }
        frames_.push_back(std::move(f));
        prev_ = frame;
        return true;
    }

    bool finish(std::string* error) override {
        if (frames_.empty())
            return setError(error, "no frames");
        std::vector<std::uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        auto chunk = [&](const char* type, const std::vector<std::uint8_t>& body) {
            be32(out, static_cast<std::uint32_t>(body.size()));
            const std::size_t start = out.size();
            out.insert(out.end(), type, type + 4);
            out.insert(out.end(), body.begin(), body.end());
            be32(out, detail::crc32(0, out.data() + start, out.size() - start));
        };
        std::vector<std::uint8_t> ihdr;
        be32(ihdr, static_cast<std::uint32_t>(size_.width));
        be32(ihdr, static_cast<std::uint32_t>(size_.height));
        ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0}); // 8-bit RGBA
        chunk("IHDR", ihdr);
        // iCCP / eXIf go right after IHDR
        out = detail::embedExifPng(detail::embedIccPng(std::move(out), icc_), o_.writeExif ? exif_ : std::vector<std::uint8_t>{});
        std::vector<std::uint8_t> actl;
        be32(actl, static_cast<std::uint32_t>(frames_.size()));
        be32(actl, plays(o_.loops));
        chunk("acTL", actl);
        std::uint32_t seq = 0;
        for (std::size_t i = 0; i < frames_.size(); ++i) {
            const Frame& f = frames_[i];
            std::vector<std::uint8_t> fctl;
            be32(fctl, seq++);
            be32(fctl, static_cast<std::uint32_t>(f.w));
            be32(fctl, static_cast<std::uint32_t>(f.h));
            be32(fctl, static_cast<std::uint32_t>(f.x));
            be32(fctl, static_cast<std::uint32_t>(f.y));
            // delay as a fraction: milliseconds while they fit, else centiseconds or seconds
            std::uint32_t num = static_cast<std::uint32_t>(f.ms), den = 1000;
            if (num > 65535) {
                num = (num + 5) / 10;
                den = 100;
            }
            if (num > 65535) {
                num = std::min<std::uint32_t>((num + 50) / 100, 65535);
                den = 1;
            }
            be16(fctl, num);
            be16(fctl, den);
            fctl.push_back(0); // dispose: none (the next frame draws over this one)
            fctl.push_back(0); // blend: source (the rectangle replaces, alpha too)
            chunk("fcTL", fctl);
            if (i == 0) {
                chunk("IDAT", f.data);
            } else {
                std::vector<std::uint8_t> fdat;
                be32(fdat, seq++);
                fdat.insert(fdat.end(), f.data.begin(), f.data.end());
                chunk("fdAT", fdat);
            }
        }
        chunk("IEND", {});
        std::string err;
        return detail::writeFile(path_, out, err) || setError(error, err);
    }

private:
    struct Frame {
        int x, y, w, h, ms;
        std::vector<std::uint8_t> data; // zlib stream
    };
    std::string path_;
    Size size_;
    PngSaveOptions o_;
    std::vector<Frame> frames_;
    Image prev_;
    std::vector<std::uint8_t> icc_, exif_;
};

// ---- WebP ----
class WebpWriter : public IAnimationWriter {
public:
    WebpWriter(std::string path, Size size, const WebpSaveOptions& o) : path_(std::move(path)), size_(size), o_(o) {}

    bool addFrame(const Image& frame, int durationMs, std::string* error) override {
        if (frame.size() != size_)
            return setError(error, "webp: the frame has another size");
        const int ms = std::max(0, durationMs);
        int x0 = 0, y0 = 0, x1 = size_.width, y1 = size_.height;
        if (!frames_.empty()) {
            changedRect(frame, prev_, x0, y0, x1, y1);
            if (x1 <= x0) {
                frames_.back().ms += ms;
                return true;
            }
            x0 &= ~1; // (ANMF offsets are stored halved)
            y0 &= ~1;
        } else {
            icc_ = frame.iccProfile();
            exif_ = detail::exifForSave(frame.exif(), size_);
        }
        const Image part = crop(frame, x0, y0, x1, y1);
        alpha_ = alpha_ || !detail::isOpaque(part);
        const std::vector<std::uint8_t> file = o_.lossless ? detail::encodeWebpLossless(part, o_.effort) : detail::encodeWebpLossy(part, o_.quality);
        // the image chunks of the still file (ALPH + VP8, or VP8L)
        Frame f{x0, y0, x1 - x0, y1 - y0, ms, {}};
        for (std::size_t p = 12; p + 8 <= file.size();) {
            const std::uint32_t len = file[p + 4] | (std::uint32_t{file[p + 5]} << 8) | (std::uint32_t{file[p + 6]} << 16) | (std::uint32_t{file[p + 7]} << 24);
            const std::size_t total = 8 + len + (len & 1);
            if (p + total > file.size())
                break;
            if (std::memcmp(file.data() + p, "ALPH", 4) == 0 || std::memcmp(file.data() + p, "VP8 ", 4) == 0 ||
                std::memcmp(file.data() + p, "VP8L", 4) == 0)
                f.data.insert(f.data.end(), file.begin() + static_cast<std::ptrdiff_t>(p), file.begin() + static_cast<std::ptrdiff_t>(p + total));
            p += total;
        }
        if (f.data.empty())
            return setError(error, "webp: a frame could not be encoded");
        frames_.push_back(std::move(f));
        prev_ = frame;
        return true;
    }

    bool finish(std::string* error) override {
        if (frames_.empty())
            return setError(error, "no frames");
        std::vector<std::uint8_t> out = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
        auto chunk = [&](const char* type, const std::vector<std::uint8_t>& body) {
            out.insert(out.end(), type, type + 4);
            le32(out, static_cast<std::uint32_t>(body.size()));
            out.insert(out.end(), body.begin(), body.end());
            if (body.size() & 1)
                out.push_back(0);
        };
        const bool exif = o_.writeExif && !exif_.empty();
        std::vector<std::uint8_t> vp8x = {static_cast<std::uint8_t>(0x02 | (alpha_ ? 0x10 : 0) | (icc_.empty() ? 0 : 0x20) | (exif ? 0x08 : 0)), 0, 0, 0};
        le24(vp8x, static_cast<std::uint32_t>(size_.width - 1));
        le24(vp8x, static_cast<std::uint32_t>(size_.height - 1));
        chunk("VP8X", vp8x);
        if (!icc_.empty())
            chunk("ICCP", icc_);
        std::vector<std::uint8_t> anim = {0, 0, 0, 0}; // background: transparent
        anim.push_back(static_cast<std::uint8_t>(plays(o_.loops)));
        anim.push_back(static_cast<std::uint8_t>(plays(o_.loops) >> 8));
        chunk("ANIM", anim);
        for (const Frame& f : frames_) {
            std::vector<std::uint8_t> anmf;
            le24(anmf, static_cast<std::uint32_t>(f.x / 2));
            le24(anmf, static_cast<std::uint32_t>(f.y / 2));
            le24(anmf, static_cast<std::uint32_t>(f.w - 1));
            le24(anmf, static_cast<std::uint32_t>(f.h - 1));
            le24(anmf, static_cast<std::uint32_t>(std::min(f.ms, 0xFFFFFF)));
            anmf.push_back(0x02); // no blending (the rectangle replaces, alpha too), no disposal
            anmf.insert(anmf.end(), f.data.begin(), f.data.end());
            chunk("ANMF", anmf);
        }
        if (exif)
            chunk("EXIF", exif_);
        const auto riff = static_cast<std::uint32_t>(out.size() - 8);
        for (int i = 0; i < 4; ++i)
            out[4 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(riff >> (8 * i));
        std::string err;
        return detail::writeFile(path_, out, err) || setError(error, err);
    }

private:
    struct Frame {
        int x, y, w, h, ms;
        std::vector<std::uint8_t> data; // the image chunks
    };
    std::string path_;
    Size size_;
    WebpSaveOptions o_;
    std::vector<Frame> frames_;
    Image prev_;
    bool alpha_ = false;
    std::vector<std::uint8_t> icc_, exif_;
};

bool badSize(Size size, int limit, std::string* error) {
    if (size.width <= 0 || size.height <= 0)
        return !setError(error, "an empty picture");
    if (size.width > limit || size.height > limit)
        return !setError(error, "larger than " + std::to_string(limit) + " pixels");
    return false;
}

} // namespace

std::unique_ptr<IAnimationWriter> ISaveOptions::animationWriter(const std::string&, Size, std::string* error) const {
    setError(error, formatName() + " can't hold animations (GIF, WebP and PNG can)");
    return nullptr;
}

bool ISaveOptions::saveFrames(const std::vector<ImageFrame>& frames, const std::string& path, std::string* error) const {
    if (frames.empty() || frames.front().image.isNull())
        return setError(error, "no frames");
    std::unique_ptr<IAnimationWriter> w = animationWriter(path, frames.front().image.size(), error);
    if (!w)
        return false;
    for (const ImageFrame& f : frames)
        if (!w->addFrame(f.image, f.durationMs, error))
            return false;
    return w->finish(error);
}

std::unique_ptr<IAnimationWriter> GifSaveOptions::animationWriter(const std::string& path, Size size, std::string* error) const {
    if (badSize(size, 65535, error))
        return nullptr;
    return std::make_unique<GifWriter>(path, size, *this);
}

std::unique_ptr<IAnimationWriter> PngSaveOptions::animationWriter(const std::string& path, Size size, std::string* error) const {
    if (badSize(size, 0x7FFFFFFF, error))
        return nullptr;
    return std::make_unique<ApngWriter>(path, size, *this);
}

std::unique_ptr<IAnimationWriter> WebpSaveOptions::animationWriter(const std::string& path, Size size, std::string* error) const {
    if (badSize(size, 16383, error))
        return nullptr;
    return std::make_unique<WebpWriter>(path, size, *this);
}

} // namespace lmb
