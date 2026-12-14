// Image: allocation, loading from a file or memory, the ICC/EXIF data, pixel access.

#include "lmb/image.h"

#include <algorithm>
#include <atomic>

#include "codecs/codecs.h"
#include "io/file_io.h"
#include "pixel_ops.h"

namespace lmb {

Image::Image(int width, int height) {
    if (width <= 0 || height <= 0 || std::int64_t{width} * std::int64_t{height} > maxPixels)
        return;
    width_ = width;
    height_ = height;
    pixels_.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0);
}

Image Image::load(const std::string& path, std::string* error) {
    std::vector<std::uint8_t> bytes;
    std::string err;
    if (!detail::readFile(path, bytes, err)) {
        if (error)
            *error = err;
        return {};
    }
    return fromMemory(bytes.data(), bytes.size(), error);
}

Image Image::fromMemory(const void* data, std::size_t size, std::string* error) {
    std::string err;
    Image img = detail::decodeImage(static_cast<const std::uint8_t*>(data), size, err);
    if (img.isNull() && error)
        *error = err.empty() ? "cannot decode image" : err;
    return img;
}

namespace detail {
struct ImageMeta {
    std::vector<std::uint8_t> icc;
    std::vector<std::uint8_t> exif;
};
} // namespace detail

namespace {
const std::vector<std::uint8_t> noBytes;

// A copy of the metadata with one field changed (copies of the image keep theirs); none when empty.
template <typename Change>
std::shared_ptr<const detail::ImageMeta> changedMeta(const std::shared_ptr<const detail::ImageMeta>& meta, Change change) {
    auto m = meta ? std::make_shared<detail::ImageMeta>(*meta) : std::make_shared<detail::ImageMeta>();
    change(*m);
    if (m->icc.empty() && m->exif.empty())
        return nullptr;
    return m;
}
} // namespace

const std::vector<std::uint8_t>& Image::iccProfile() const { return meta_ ? meta_->icc : noBytes; }

const std::vector<std::uint8_t>& Image::exif() const { return meta_ ? meta_->exif : noBytes; }

void Image::setExif(std::vector<std::uint8_t> exif) {
    meta_ = changedMeta(meta_, [&](detail::ImageMeta& m) { m.exif = std::move(exif); });
}

void Image::setIccProfile(std::vector<std::uint8_t> profile) {
    meta_ = changedMeta(meta_, [&](detail::ImageMeta& m) { m.icc = std::move(profile); });
}

Color Image::pixelColor(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_)
        return Color::fromRgba(0, 0, 0, 0);
    const std::uint8_t* p = scanLine(y) + static_cast<std::size_t>(x) * 4u;
    const std::uint8_t a = p[3];
    return Color::fromRgba(detail::unpremultiply(p[2], a), detail::unpremultiply(p[1], a), detail::unpremultiply(p[0], a), a);
}

void Image::setPixelColor(int x, int y, Color c) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_)
        return;
    detail::storePremultiplied(scanLine(y) + static_cast<std::size_t>(x) * 4u, c);
}

void Image::fill(Color c) {
    if (isNull())
        return;
    std::uint8_t px[4];
    detail::storePremultiplied(px, c);
    for (std::size_t i = 0; i < pixels_.size(); i += 4)
        std::copy(px, px + 4, pixels_.begin() + static_cast<std::ptrdiff_t>(i));
}

namespace {
std::atomic<std::int64_t> limitPixels{Image::maxPixels};
std::atomic<std::int64_t> limitTotalPixels{std::int64_t{1} << 32};
} // namespace

void setDecodeLimits(const DecodeLimits& limits) {
    const std::int64_t px = std::clamp<std::int64_t>(limits.maxPixels, 1, Image::maxPixels);
    limitPixels = px;
    limitTotalPixels = std::max(limits.maxTotalPixels, px);
}

DecodeLimits decodeLimits() { return {.maxPixels = limitPixels.load(), .maxTotalPixels = limitTotalPixels.load()}; }

} // namespace lmb
