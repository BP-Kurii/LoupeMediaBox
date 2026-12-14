#pragma once

// Image: a BGRA8 premultiplied pixel buffer (the layout of QImage::Format_ARGB32_Premultiplied
// and of a 32-bit Win32 DIB), with its ICC profile and EXIF block. Image::load decodes any
// supported file with the library's own decoders.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/export.h"
#include "lmb/types.h"

namespace lmb {

namespace detail { struct ImageAccess; struct ImageMeta; }

// 8-bit image, pixel format Bgra8Premultiplied: bytes B, G, R, A per pixel,
// color premultiplied with alpha. This is the same memory layout as
// QImage::Format_ARGB32_Premultiplied (little endian) and a 32-bit Win32 DIB,
// so adapters can draw it without converting.
class LMB_API Image {
public:
    Image() = default;
    // Transparent image. Invalid or too large sizes give a null image.
    Image(int width, int height);

    // Decodes a file (path in UTF-8). Returns a null image on failure and
    // writes the reason to *error (if given).
    static Image load(const std::string& path, std::string* error = nullptr);
    static Image fromMemory(const void* data, std::size_t size, std::string* error = nullptr);

    bool isNull() const { return width_ <= 0 || height_ <= 0; }
    int width() const { return width_; }
    int height() const { return height_; }
    Size size() const { return {width_, height_}; }
    int stride() const { return width_ * 4; }

    std::uint8_t* data() { return pixels_.data(); }
    const std::uint8_t* data() const { return pixels_.data(); }
    std::uint8_t* scanLine(int y) { return pixels_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride()); }
    const std::uint8_t* scanLine(int y) const { return pixels_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride()); }

    // Straight-alpha access (converts from/to premultiplied). Out-of-range
    // coordinates read as transparent and are ignored when writing.
    Color pixelColor(int x, int y) const;
    void setPixelColor(int x, int y, Color c);
    void fill(Color c);

    // The ICC color profile the file carried (JPEG APP2, PNG iCCP, TIFF, WebP ICCP, PSD);
    // empty: none (sRGB). Copies share it.
    const std::vector<std::uint8_t>& iccProfile() const;
    void setIccProfile(std::vector<std::uint8_t> profile);
    // The EXIF data the file carried, as its TIFF structure ("II*\0"/"MM\0*" ..., without
    // JPEG's "Exif\0\0"); the orientation tag reads 1 (decoders apply it). Empty: none.
    // JPEG and PNG saving write it. Copies share it.
    const std::vector<std::uint8_t>& exif() const;
    void setExif(std::vector<std::uint8_t> exif);

    // Largest supported image, in pixels (guards against absurd headers).
    static constexpr std::int64_t maxPixels = std::int64_t{1} << 28;

private:
    friend struct detail::ImageAccess;
    int width_ = 0;
    int height_ = 0;
    std::vector<std::uint8_t> pixels_; // width * height * 4, plus trailing padding for some internal writers
    // The file's metadata (ICC profile, EXIF), shared by copies; one pointer, so later versions
    // can add metadata without changing the image's size.
    std::shared_ptr<const detail::ImageMeta> meta_;
};

// Limits for decoding files (process-wide). A few bytes can announce a picture of hundreds of
// megapixels or thousands of animation frames; these bound the memory and time one file can
// take. Lower them where files come from anywhere (e-mail, the web) and big ones are not expected.
struct DecodeLimits {
    std::int64_t maxPixels = Image::maxPixels;            // one picture: a frame, a layer, a page
    std::int64_t maxTotalPixels = std::int64_t{1} << 32;  // one file: its layers or animation frames together
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};
// Clamped to 1 <= maxPixels <= Image::maxPixels and maxTotalPixels >= maxPixels.
LMB_API void setDecodeLimits(const DecodeLimits& limits);
LMB_API DecodeLimits decodeLimits();

} // namespace lmb
