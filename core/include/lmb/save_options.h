#pragma once

// Saving: the options object decides the format and does the
// encoding itself. A new format = a new class implementing ISaveOptions.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/export.h"
#include "lmb/image.h"
#include "lmb/image_loader.h"

namespace lmb {

// Writes an animation frame by frame (from ISaveOptions::animationWriter).
class LMB_API IAnimationWriter {
public:
    virtual ~IAnimationWriter() = default;
    // One frame: the whole picture (always the size given to animationWriter) and how long it shows.
    virtual bool addFrame(const Image& frame, int durationMs, std::string* error = nullptr) = 0;
    // Writes the file. Nothing is written without it.
    virtual bool finish(std::string* error = nullptr) = 0;
};

class LMB_API ISaveOptions {
public:
    virtual ~ISaveOptions() = default;

    // false: box.save() / layer.save() leave out layer.adjustments
    // (the rotation and an enhanced still stay, they are what the layer shows).
    bool withAdjustments = true;

    virtual std::string formatName() const = 0;     // e.g. "PNG"
    virtual std::string fileExtension() const = 0;  // e.g. ".png"

    // Encodes `image` and writes it to `path` (UTF-8).
    virtual bool save(const Image& image, const std::string& path, std::string* error = nullptr) const = 0;

    // Animations (GIF, WebP, APNG via PngSaveOptions): a writer for frames of `size`;
    // nullptr (with a message) when the format has none. box.saveAnimation() uses it.
    virtual std::unique_ptr<IAnimationWriter> animationWriter(const std::string& path, Size size, std::string* error = nullptr) const;
    // All frames at once (the same size each) through animationWriter().
    bool saveFrames(const std::vector<ImageFrame>& frames, const std::string& path, std::string* error = nullptr) const;

    // Default options for a file name (by extension, case-insensitive):
    // .png, .bmp, .jpg/.jpeg, .gif, .tif/.tiff, .webp, .tga, .ico, .ppm/.pgm/.pbm/.pnm/.pam, .qoi
    // -> the matching options class. nullptr if unknown.
    static std::unique_ptr<ISaveOptions> forPath(const std::string& path);
    Reserved<16> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// PNG with the own deflate encoder. Writes 8-bit RGB when the image is fully
// opaque, otherwise 8-bit RGBA. Each row uses the PNG filter that is likely
// to compress best (minimum sum of absolute differences).
class LMB_API PngSaveOptions : public ISaveOptions {
public:
    int compressionLevel = 6;   // 0 (none, fastest) .. 9 (smallest)
    bool keepAlpha = true;      // false: always RGB (alpha is dropped)
    bool writeExif = true;      // the image's exif() as an eXIf chunk
    int loops = 0;              // animations (APNG): repeats after the first play (0: forever, -1: plays once)

    std::string formatName() const override { return "PNG"; }
    std::string fileExtension() const override { return ".png"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    // APNG: RGBA frames that store the changed rectangle (blend "source": exact, transparency too).
    std::unique_ptr<IAnimationWriter> animationWriter(const std::string& path, Size size, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// Windows bitmap: 24-bit when opaque (or keepAlpha is false), otherwise
// 32-bit with an alpha channel (BITMAPV4HEADER with masks).
class LMB_API BmpSaveOptions : public ISaveOptions {
public:
    bool keepAlpha = true;

    std::string formatName() const override { return "BMP"; }
    std::string fileExtension() const override { return ".bmp"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// GIF: up to 256 colors. Images with more colors are reduced by median cut,
// optionally with Floyd-Steinberg dithering. Alpha < 50 % becomes transparent.
class LMB_API GifSaveOptions : public ISaveOptions {
public:
    int colors = 256;   // 2..256 (animations: per frame, each frame has its own palette)
    bool dither = true;
    int loops = 0;      // animations: repeats after the first play (0: forever, -1: plays once, no loop block)

    std::string formatName() const override { return "GIF"; }
    std::string fileExtension() const override { return ".gif"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    // Animated GIF: durations rounded to 1/100 s without drift; opaque frames store only what
    // changed, identical frames are merged; alpha < 128 becomes transparent.
    std::unique_ptr<IAnimationWriter> animationWriter(const std::string& path, Size size, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// WebP: lossy (VP8, like libwebp's quality scale; transparency goes into a
// losslessly compressed alpha channel) or lossless (VP8L).
class LMB_API WebpSaveOptions : public ISaveOptions {
public:
    bool lossless = false;
    int quality = 80; // lossy: 0 (smallest) .. 100 (best)
    int effort = 6;   // lossless: 0 (fast) .. 9 (smallest file)
    bool writeExif = true; // the image's exif() as an EXIF chunk
    int loops = 0;    // animations: repeats after the first play (0: forever, -1: plays once)

    std::string formatName() const override { return "WebP"; }
    std::string fileExtension() const override { return ".webp"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    // Animated WebP: frames store the changed rectangle (even offsets, no blending: exact with lossless).
    std::unique_ptr<IAnimationWriter> animationWriter(const std::string& path, Size size, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

enum class TiffCompression : std::uint8_t { None, Lzw, Deflate, PackBits };

// TIFF: 8-bit RGB, or RGBA (unassociated alpha) when the image has transparency.
class LMB_API TiffSaveOptions : public ISaveOptions {
public:
    TiffCompression compression = TiffCompression::Deflate;
    bool writeExif = true; // the image's exif(): its metadata into IFD0, the Exif/GPS sub-IFDs

    std::string formatName() const override { return "TIFF"; }
    std::string fileExtension() const override { return ".tif"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

enum class ChromaSubsampling : std::uint8_t { Yuv444, Yuv422, Yuv420 };

// Baseline JPEG (JFIF). Fully gray images are written as 1-channel JPEG.
// JPEG has no alpha: transparent parts are flattened onto `background`.
class LMB_API JpegSaveOptions : public ISaveOptions {
public:
    int quality = 90;                                       // 1..100 (IJG scale, like libjpeg)
    ChromaSubsampling subsampling = ChromaSubsampling::Yuv420;
    bool optimizeHuffman = true;                            // smaller files, a second pass
    bool progressive = false;                               // progressive (libjpeg's simple script, per-scan optimized tables)
    bool writeExif = true;                                  // the image's exif() as APP1 (composites: document.exif())
    Color background = Color::fromRgb(255, 255, 255);

    std::string formatName() const override { return "JPEG"; }
    std::string fileExtension() const override { return ".jpg"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// Truevision TGA: 24-bit, or 32-bit with alpha; top-left origin, TGA 2.0 footer.
class LMB_API TgaSaveOptions : public ISaveOptions {
public:
    bool rle = true;        // run-length encoding
    bool keepAlpha = true;

    std::string formatName() const override { return "TGA"; }
    std::string fileExtension() const override { return ".tga"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// Windows icon with one PNG entry. The image must be at most 256x256 pixels.
class LMB_API IcoSaveOptions : public ISaveOptions {
public:
    // The icon sizes to write (square, 1..256), e.g. {16, 24, 32, 48, 64, 128, 256}: the image is
    // fitted into each (aspect kept, centered on transparency; Lanczos-3 smaller, bicubic larger).
    // Sizes below 256 are 32-bit BMP entries with an AND mask (every Windows), 256 is PNG.
    // Empty (default): one PNG entry of the image as it is (at most 256x256).
    std::vector<int> sizes;

    std::string formatName() const override { return "ICO"; }
    std::string fileExtension() const override { return ".ico"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// Netpbm: PGM (P5) or PPM (P6), or PAM (P7) when the image has transparency
// and keepAlpha is set. forPath() keeps alpha only for .pam (many readers
// don't know P7, so .ppm/.pgm/.pnm stay classic).
class LMB_API PnmSaveOptions : public ISaveOptions {
public:
    bool keepAlpha = true;

    std::string formatName() const override { return "PNM"; }
    std::string fileExtension() const override { return ".pnm"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// QOI ("Quite OK Image"): lossless, very fast. RGB or RGBA.
class LMB_API QoiSaveOptions : public ISaveOptions {
public:
    std::string formatName() const override { return "QOI"; }
    std::string fileExtension() const override { return ".qoi"; }
    bool save(const Image& image, const std::string& path, std::string* error = nullptr) const override;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

} // namespace lmb
