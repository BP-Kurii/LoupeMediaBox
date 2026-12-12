#pragma once

// The built-in decoders and encoders (one function pair per format) and the registry that
// picks a decoder by file signature.

#include <functional>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/image.h"
#include "lmb/image_loader.h"
#include "lmb/layer_style.h"

namespace lmb {
class IImageLoader;
}

namespace lmb::detail {

struct DeepImage;

// Picks the loader by the file signature (not by the file extension): the
// first registered IImageLoader whose canLoad() accepts the data.
Image decodeImage(const std::uint8_t* data, std::size_t size, std::string& error);

// The loader registry (codec_registry.cpp, lmb/image_loader.h).
std::shared_ptr<IImageLoader> findImageLoader(const std::uint8_t* data, std::size_t size); // nullptr: none
// Built-in loaders with extra handling in Layer::loadBytes (animations, the SVG document).
enum class BuiltinFormat { None, Png, Gif, Webp, Svg, Jpeg, Tiff, Pdf, Psd, Eps, Other };
BuiltinFormat builtinFormat(const IImageLoader& loader); // None: a host's loader
bool isImageExtension(const std::string& ext);              // ".tga": some loader claims it
// loader.load() with exceptions turned into an error message.
Image loadWith(const IImageLoader& loader, const std::uint8_t* data, std::size_t size, std::string& error);

bool isPng(const std::uint8_t* data, std::size_t size);

bool isJpeg(const std::uint8_t* data, std::size_t size);
// `deep`: files with more than 8 bits (12-bit DCT, lossless up to 16 bits) also give their
// samples at 16 bits there; it stays empty for 8-bit files.
Image decodeJpeg(const std::uint8_t* data, std::size_t size, std::string& error, DeepImage* deep = nullptr);

// One frame of an animation: the full canvas after this frame, and how long it shows.
struct AnimationFrame {
    Image image;
    int delayMs = 0;
};
// Takes the frames one by one while an animation is decoded (instead of collecting them all);
// the first one carries the file's color profile and EXIF. false: stop.
using FrameSink = std::function<bool(AnimationFrame&&)>;
// A decoder's next frame: into `frames`, or to `sink` (then `frames` keeps a placeholder with the delay).
// false also once the file's frames reach decodeLimits().maxTotalPixels (all have the canvas's size).
inline bool addFrame(std::vector<AnimationFrame>& frames, AnimationFrame frame, const FrameSink* sink) {
    const std::int64_t pixels = std::int64_t{frame.image.width()} * frame.image.height();
    const bool more = static_cast<std::int64_t>(frames.size() + 2) * pixels <= decodeLimits().maxTotalPixels;
    if (!sink) {
        frames.push_back(std::move(frame));
        return more;
    }
    frames.push_back({Image(), frame.delayMs});
    return (*sink)(std::move(frame)) && more;
}

// the IDAT image; `deep` (optional): 16-bit files also as 16 bits (else left empty)
Image decodePng(const std::uint8_t* data, std::size_t size, std::string& error, DeepImage* deep = nullptr);
// APNG: composed frames; a plain PNG gives one frame.
std::vector<AnimationFrame> decodePngFrames(const std::uint8_t* data, std::size_t size, std::string& error,
                                            bool firstOnly = false, const FrameSink* sink = nullptr);

bool isGif(const std::uint8_t* data, std::size_t size);
Image decodeGif(const std::uint8_t* data, std::size_t size, std::string& error); // first frame
std::vector<AnimationFrame> decodeGifFrames(const std::uint8_t* data, std::size_t size, std::string& error,
                                            bool firstOnly = false, const FrameSink* sink = nullptr);
std::vector<std::uint8_t> encodeGif(const Image& image, int maxColors, bool dither);
// An animated GIF written frame by frame (all the same size; false: another size).
// Frames are whole pictures; opaque ones store only the changed rectangle.
class GifAnimationWriter {
public:
    GifAnimationWriter(int width, int height, int maxColors, bool dither, int loops);
    bool add(const Image& frame, int durationMs);
    std::vector<std::uint8_t> finish();
    int frames() const { return frames_; }

private:
    void setDelay(long cs); // of the last written frame
    void writeFrame(const Image& img, int x0, int y0, int x1, int y1, int disposal, long cs);
    int w_, h_, colors_;
    bool dither_;
    std::vector<std::uint8_t> out_;
    Image prev_;
    bool prevCleared_ = false; // the last frame is disposed to the background
    std::size_t lastGce_ = 0;
    long lastCs_ = 0, elapsedMs_ = 0, elapsedCs_ = 0;
    int frames_ = 0;
};
// An animation (all frames the same size); loops: NETSCAPE2.0 repeat count, 0 forever, -1 none. Empty on bad input.
std::vector<std::uint8_t> encodeGifAnimation(const std::vector<ImageFrame>& frames, int maxColors, bool dither, int loops);

bool isWebp(const std::uint8_t* data, std::size_t size);
Image decodeWebp(const std::uint8_t* data, std::size_t size, std::string& error); // first frame
std::vector<AnimationFrame> decodeWebpFrames(const std::uint8_t* data, std::size_t size, std::string& error,
                                             bool firstOnly = false, const FrameSink* sink = nullptr);

// WebP lossy (VP8 + ALPH for transparency); quality 0..100 on libwebp's scale.
std::vector<std::uint8_t> encodeWebpLossy(const Image& image, int quality);
// WebP lossless (VP8L); effort 0 (fast, no LZ77) .. 9 (smallest).
std::vector<std::uint8_t> encodeWebpLossless(const Image& image, int effort);

bool isTiff(const std::uint8_t* data, std::size_t size);
Image decodeTiff(const std::uint8_t* data, std::size_t size, std::string& error); // first page
// HEIC / AVIF: the container read here, the coded images decoded by FFmpeg (an error when it is missing)
bool isHeif(const std::uint8_t* data, std::size_t size);
Image decodeHeif(const std::uint8_t* data, std::size_t size, std::string& error);
bool isPdf(const std::uint8_t* data, std::size_t size);
Image decodePdf(const std::uint8_t* data, std::size_t size, int page, std::string& error); // Ghostscript; 0-based page
Image decodePdfFirstPage(const std::uint8_t* data, std::size_t size, std::string& error);
int pdfPageCount(const std::uint8_t* data, std::size_t size); // 0: unknown (no Ghostscript, not a PDF)
Image decodeTiffPage(const std::uint8_t* data, std::size_t size, int page, std::string& error); // 0-based
// the same; `deep`: 16-bit and float gray/RGB pages also as 16 bits (else left empty)
Image decodeTiffPage(const std::uint8_t* data, std::size_t size, int page, std::string& error, DeepImage* deep);
int tiffPageCount(const std::uint8_t* data, std::size_t size);                                 // 0: not a TIFF
// compression: TIFF codes 1 (none), 5 (LZW), 8 (Deflate), 32773 (PackBits); `icc`: tag 34675 when not empty
std::vector<std::uint8_t> encodeTiff(const Image& image, int compression, const std::vector<std::uint8_t>& icc = {},
                                     const std::vector<std::uint8_t>& exif = {}); // exif: an EXIF block (its metadata into IFD0 + sub-IFDs)

// An ICC profile put into an encoded file (nothing when `icc` is empty), icc_embed.cpp.
// EXIF (a TIFF structure): the orientation tag set to `value` in place (false: no such tag / not EXIF)
bool exifSetOrientation(std::vector<std::uint8_t>& tiff, int value);
std::vector<std::uint8_t> embedExifPng(std::vector<std::uint8_t> png, const std::vector<std::uint8_t>& exif); // eXIf after IHDR
std::vector<std::uint8_t> embedIccPng(std::vector<std::uint8_t> png, const std::vector<std::uint8_t>& icc);   // iCCP after IHDR
std::vector<std::uint8_t> embedIccJpeg(std::vector<std::uint8_t> jpeg, const std::vector<std::uint8_t>& icc); // APP2 chunks
// VP8X (+ flags) with ICCP after it and EXIF at the end
std::vector<std::uint8_t> embedWebpMetadata(std::vector<std::uint8_t> webp, const std::vector<std::uint8_t>& icc, const std::vector<std::uint8_t>& exif,
                                            const Image& image);

bool isBmp(const std::uint8_t* data, std::size_t size);
Image decodeBmp(const std::uint8_t* data, std::size_t size, std::string& error);

// PNG: 8-bit RGB (opaque, or keepAlpha false) or RGBA, adaptive row filters.
std::vector<std::uint8_t> encodePng(const Image& image, int compressionLevel = 6, bool keepAlpha = true, bool forceAlpha = false); // forceAlpha: RGBA even when opaque
// BMP: 24-bit (opaque, or keepAlpha false) or 32-bit with alpha (V4 header).
std::vector<std::uint8_t> encodeBmp(const Image& image, bool keepAlpha = true);
bool isOpaque(const Image& image);
// Baseline JPEG; subsampling 0 = 4:4:4, 1 = 4:2:2, 2 = 4:2:0. Gray images become 1-channel.
// progressive: libjpeg's simple progression (per-scan optimized tables); exif: the TIFF structure for APP1 (may be empty)
std::vector<std::uint8_t> encodeJpeg(const Image& image, int quality, int subsampling, bool optimizeHuffman, Color background,
                                     bool progressive = false, const std::vector<std::uint8_t>& exif = {});

// True when one of the image decoders recognizes the data (only the start of a file is needed).
bool isImageFormat(const std::uint8_t* data, std::size_t size);

bool isTga(const std::uint8_t* data, std::size_t size); // heuristic: TGA has no signature
Image decodeTga(const std::uint8_t* data, std::size_t size, std::string& error);
std::vector<std::uint8_t> encodeTga(const Image& image, bool rle, bool keepAlpha);

bool isIco(const std::uint8_t* data, std::size_t size); // ICO and CUR
Image decodeIco(const std::uint8_t* data, std::size_t size, std::string& error); // the largest entry
std::vector<std::uint8_t> encodeIco(const Image& image); // one PNG entry, at most 256x256
// The entries as pages: largest (then deepest) first, so page 0 is what decodeIco gives.
int icoPageCount(const std::uint8_t* data, std::size_t size);
Image decodeIcoPage(const std::uint8_t* data, std::size_t size, int page, std::string& error);
// One entry per size (the image fitted into size x size): BMP below 256, PNG at 256.
std::vector<std::uint8_t> encodeIcoSizes(const Image& image, const std::vector<int>& sizes);

bool isPnm(const std::uint8_t* data, std::size_t size);
Image decodePnm(const std::uint8_t* data, std::size_t size, std::string& error);
std::vector<std::uint8_t> encodePnm(const Image& image, bool keepAlpha);

// One record of a PSD's layer section (bottom to top, as in the file).
struct PsdLayer {
    enum class Kind { Image, GroupStart, GroupEnd }; // GroupStart: the divider below a group's children; GroupEnd: the group itself
    Kind kind = Kind::Image;
    std::string name;
    int left = 0, top = 0;         // the image's place on the canvas
    Image image;                   // empty: no pixels (groups, adjustment / fill layers)
    bool visible = true, clipping = false, effects = false;
    double opacity = 1.0;
    std::string blendKey = "norm"; // Photoshop's 4-character key ("pass": a pass-through group)
    std::string special;           // an adjustment / fill layer's key ("levl", "SoCo", ...)
    bool hasMask = false, maskDisabled = false;
    Image mask;                    // gray, at maskLeft/maskTop; outside: maskDefault
    int maskLeft = 0, maskTop = 0;
    std::uint8_t maskDefault = 0;
    // layer effects (lfx2 / lmfx, psd_effects.cpp); fill opacity (iOpa), "layer mask hides effects" (lmgm)
    bool hasStyle = false;
    LayerStyle style;
    std::vector<std::uint8_t> effectsData; // (the descriptor until the file's patterns are known)
    std::vector<std::uint8_t> legacyEffects; // lrFX
};
// a pattern of the file ("Patt" / "Pat2" / "Pat3"): its id and name, as pattern fills name it
struct PsdPattern {
    std::string id, name;
    Pattern image;
};
using PsdPatterns = std::vector<PsdPattern>;
void readPsdPatterns(const std::uint8_t* data, std::size_t size, PsdPatterns& out);
// an lfx2 / lmfx block into `style` (false: not readable); notes name `layer`
bool readPsdEffects(const std::uint8_t* data, std::size_t size, const PsdPatterns& patterns, LayerStyle& style, std::vector<std::string>& notes,
                    const std::string& layer);
// the old effects block (lrFX, Photoshop 5 - 6) into `style` (false: not readable); only
// used when a layer has no lfx2 / lmfx
bool readPsdLegacyEffects(const std::uint8_t* data, std::size_t size, LayerStyle& style);
// Photoshop's 4-character blend keys -> ours (false: no equivalent, Normal)
bool psdBlendMode(const std::string& key, BlendMode& mode);
// the global light (image resources 1037 / 1049)
struct PsdLight {
    double angle = 120.0, altitude = 30.0;
};
// The layers (empty: none, or an error in `error`); `canvas`: the document size.
std::vector<PsdLayer> decodePsdLayers(const std::uint8_t* data, std::size_t size, std::string& error, std::vector<std::string>* warnings = nullptr,
                                      Size* canvas = nullptr, PsdLight* light = nullptr);
bool isPsd(const std::uint8_t* data, std::size_t size); // PSD and PSB
Image decodePsd(const std::uint8_t* data, std::size_t size, std::string& error, DeepImage* deep = nullptr); // deep: 16/32-bit gray/RGB // the merged composite

// EPS/PostScript: Ghostscript if installed, else the embedded preview.
bool isEps(const std::uint8_t* data, std::size_t size);
Image decodeEps(const std::uint8_t* data, std::size_t size, std::string& error);

bool isQoi(const std::uint8_t* data, std::size_t size);
Image decodeQoi(const std::uint8_t* data, std::size_t size, std::string& error);
std::vector<std::uint8_t> encodeQoi(const Image& image);

} // namespace lmb::detail
