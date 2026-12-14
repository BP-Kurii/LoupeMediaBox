#pragma once

// IImageLoader: lets a host add its own image formats (or replace a built-in one).
// Registered loaders are asked first, then the built-in decoders by file signature.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/export.h"
#include "lmb/image.h"

namespace lmb {

// One picture of an animation from IImageLoader::loadFrames: the whole picture (all
// frames of an animation have the same size) and how long it shows.
struct ImageFrame {
    Image image;
    int durationMs = 100;
    Reserved<16> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// A decoder for one still image format (strategy, like ISaveOptions for saving).
// The built-in formats are loaders too (names "PNG", "JPEG", "GIF", "WebP", "TIFF",
// "BMP", "EPS", "PSD", "PDF", "HEIF", "QOI", "PNM", "ICO", "SVG", "TGA"). Every image load goes
// through the registry (Image::load/fromMemory, layer.load/loadFromMemory, .lmb
// files, images inside SVG): the first loader whose canLoad() accepts the data
// decodes it. Loaders registered by the host come before the built-in ones (the
// last one registered first), so a host can add formats (AVIF, HEIC, JPEG XL, ...)
// or replace a built-in decoder. A loader that implements loadFrames() delivers
// animations: layers play them on the timeline like GIF/WebP/APNG.
//
// Loaders may be called from any thread (the box decodes on worker threads too)
// and must not keep the data pointer.
class LMB_API IImageLoader {
public:
    virtual ~IImageLoader();

    // A short unique name ("AVIF"); registering a second loader with the same
    // name replaces the first.
    virtual std::string name() const = 0;
    // File extensions with the dot, lower case (".avif"). A file with one of
    // them is treated as an image even when canLoad() can't tell from its
    // first 64 KB (layer.load sends everything else to FFmpeg).
    virtual std::vector<std::string> extensions() const { return {}; }
    // Recognizes the format from the start of the data (at least the first
    // 64 KB of a file, or all of it when it is smaller). Must be quick.
    virtual bool canLoad(const std::uint8_t* data, std::size_t size) const = 0;
    // Decodes the whole file. On failure: a null Image and `error` set.
    virtual Image load(const std::uint8_t* data, std::size_t size, std::string& error) const = 0;
    // Animated formats: every frame, composed and of the same size, with its duration.
    // Layers ask this first; nothing returned (the default) means load() gives the
    // still image. One frame is a still image too.
    virtual std::vector<ImageFrame> loadFrames(const std::uint8_t* data, std::size_t size, std::string& error) const {
        (void)data, (void)size, (void)error;
        return {};
    }
    // Documents with pages (multi-page TIFF, PDF, the entries of an icon): how many, and one
    // of them, 0-based (layer.loadPage, Layer::pageCount). The default: one page, load().
    virtual int pageCount(const std::uint8_t* data, std::size_t size) const {
        (void)data, (void)size;
        return 1;
    }
    virtual Image loadPage(const std::uint8_t* data, std::size_t size, int page, std::string& error) const;
};

// Adds a loader in front of all others (thread-safe). A loader with the same
// name is replaced (also a built-in one).
LMB_API void registerImageLoader(std::shared_ptr<IImageLoader> loader);
// Removes the loader with that name (also a built-in one, e.g. to turn EPS off).
// false if there is none.
LMB_API bool unregisterImageLoader(const std::string& name);
// The registered loaders in the order they are asked.
LMB_API std::vector<std::shared_ptr<IImageLoader>> imageLoaders();
// Puts the built-in loaders back and removes the host's.
LMB_API void resetImageLoaders();

} // namespace lmb
