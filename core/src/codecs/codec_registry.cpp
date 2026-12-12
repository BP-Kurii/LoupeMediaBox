// The image loader registry (lmb/image_loader.h): the built-in decoders are
// loaders like the host's, asked in order; the host's come first.
#include <algorithm>
#include <exception>
#include <mutex>

#include "codecs/codecs.h"
#include "lmb/image_loader.h"
#include "svg/svg.h"

namespace lmb {

IImageLoader::~IImageLoader() = default;

Image IImageLoader::loadPage(const std::uint8_t* data, std::size_t size, int page, std::string& error) const {
    if (page == 0)
        return load(data, size, error);
    error = name() + ": there is no page " + std::to_string(page + 1);
    return {};
}

namespace detail {
namespace {

using Probe = bool (*)(const std::uint8_t*, std::size_t);
using Decode = Image (*)(const std::uint8_t*, std::size_t, std::string&);

using CountPages = int (*)(const std::uint8_t*, std::size_t);
using DecodePage = Image (*)(const std::uint8_t*, std::size_t, int, std::string&);

class BuiltinLoader final : public IImageLoader {
public:
    BuiltinLoader(const char* name, std::vector<std::string> exts, Probe probe, Decode decode, BuiltinFormat format,
                  CountPages count = nullptr, DecodePage page = nullptr)
        : name_(name), exts_(std::move(exts)), probe_(probe), decode_(decode), format_(format), count_(count), page_(page) {}
    std::string name() const override { return name_; }
    std::vector<std::string> extensions() const override { return exts_; }
    bool canLoad(const std::uint8_t* data, std::size_t size) const override { return probe_(data, size); }
    Image load(const std::uint8_t* data, std::size_t size, std::string& error) const override { return decode_(data, size, error); }
    int pageCount(const std::uint8_t* data, std::size_t size) const override { return count_ ? count_(data, size) : 1; }
    Image loadPage(const std::uint8_t* data, std::size_t size, int page, std::string& error) const override {
        return page_ ? page_(data, size, page, error) : IImageLoader::loadPage(data, size, page, error);
    }
    BuiltinFormat format() const { return format_; }

private:
    std::string name_;
    std::vector<std::string> exts_;
    Probe probe_;
    Decode decode_;
    BuiltinFormat format_;
    CountPages count_;
    DecodePage page_;
};

Image decodeJpegImage(const std::uint8_t* data, std::size_t size, std::string& error) { return decodeJpeg(data, size, error); }
Image decodePngImage(const std::uint8_t* data, std::size_t size, std::string& error) { return decodePng(data, size, error); }
Image decodePsdImage(const std::uint8_t* data, std::size_t size, std::string& error) { return decodePsd(data, size, error); }

Image decodeSvgImage(const std::uint8_t* data, std::size_t size, std::string& error) {
    // rasterized at its intrinsic size; layers keep the vector document (Layer::loadBytes)
    const auto doc = SvgDocument::parse(data, size, "", error);
    return doc ? doc->render(1.0, 0, 0, doc->size().width, doc->size().height) : Image();
}

using List = std::vector<std::shared_ptr<IImageLoader>>;

List builtins() {
    auto make = [](const char* name, std::vector<std::string> exts, Probe p, Decode d, BuiltinFormat f = BuiltinFormat::Other,
                   CountPages count = nullptr, DecodePage page = nullptr) {
        return std::make_shared<BuiltinLoader>(name, std::move(exts), p, d, f, count, page);
    };
    return {
        make("PNG", {".png", ".apng"}, isPng, decodePngImage, BuiltinFormat::Png),
        make("JPEG", {".jpg", ".jpeg", ".jpe", ".jfif"}, isJpeg, decodeJpegImage, BuiltinFormat::Jpeg),
        make("GIF", {".gif"}, isGif, decodeGif, BuiltinFormat::Gif),
        make("WebP", {".webp"}, isWebp, decodeWebp, BuiltinFormat::Webp),
        make("TIFF", {".tif", ".tiff"}, isTiff, decodeTiff, BuiltinFormat::Tiff, tiffPageCount, decodeTiffPage),
        make("BMP", {".bmp", ".dib"}, isBmp, decodeBmp),
        make("EPS", {".eps", ".epsi", ".epsf", ".ps"}, isEps, decodeEps, BuiltinFormat::Eps),
        make("PSD", {".psd", ".psb"}, isPsd, decodePsdImage, BuiltinFormat::Psd),
        make("PDF", {".pdf", ".ai"}, isPdf, decodePdfFirstPage, BuiltinFormat::Pdf, pdfPageCount, decodePdf),
        make("HEIF", {".heic", ".heif", ".hif", ".avif"}, isHeif, decodeHeif),
        make("QOI", {".qoi"}, isQoi, decodeQoi),
        make("PNM", {".pbm", ".pgm", ".ppm", ".pnm", ".pam"}, isPnm, decodePnm),
        make("ICO", {".ico", ".cur"}, isIco, decodeIco, BuiltinFormat::Other, icoPageCount, decodeIcoPage),
        make("SVG", {".svg", ".svgz"}, isSvg, decodeSvgImage, BuiltinFormat::Svg),
        make("TGA", {".tga", ".icb", ".vda", ".vst"}, isTga, decodeTga), // last: TGA has no signature
    };
}

std::mutex registryMutex;
std::shared_ptr<const List> registry; // copied on change, so readers never hold the lock while decoding

std::shared_ptr<const List> snapshot() {
    std::lock_guard<std::mutex> lock(registryMutex);
    if (!registry)
        registry = std::make_shared<const List>(builtins());
    return registry;
}

} // namespace

std::shared_ptr<IImageLoader> findImageLoader(const std::uint8_t* data, std::size_t size) {
    if (data == nullptr || size == 0)
        return nullptr;
    for (const auto& l : *snapshot()) {
        try {
            if (l->canLoad(data, size))
                return l;
        } catch (const std::exception&) { // a host loader's failure must not end the search
        }
    }
    return nullptr;
}

BuiltinFormat builtinFormat(const IImageLoader& loader) {
    const auto* b = dynamic_cast<const BuiltinLoader*>(&loader);
    return b ? b->format() : BuiltinFormat::None;
}

bool isImageExtension(const std::string& ext) {
    std::string e = ext;
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const auto& l : *snapshot()) {
        const auto exts = l->extensions();
        if (std::find(exts.begin(), exts.end(), e) != exts.end())
            return true;
    }
    return false;
}

Image loadWith(const IImageLoader& loader, const std::uint8_t* data, std::size_t size, std::string& error) {
    try {
        Image img = loader.load(data, size, error);
        if (img.isNull() && error.empty())
            error = loader.name() + ": cannot decode image";
        // (also for loaders that render at a size of their own: SVG, EPS, a host's)
        if (std::int64_t{img.width()} * img.height() > decodeLimits().maxPixels) {
            error = loader.name() + ": the picture is larger than the decode limit";
            return {};
        }
        return img;
    } catch (const std::exception& e) {
        error = loader.name() + ": " + e.what();
    } catch (...) {
        error = loader.name() + ": unknown error";
    }
    return {};
}

bool isImageFormat(const std::uint8_t* data, std::size_t size) { return findImageLoader(data, size) != nullptr; }

Image decodeImage(const std::uint8_t* data, std::size_t size, std::string& error) {
    if (data == nullptr || size == 0) {
        error = "empty data";
        return {};
    }
    const auto loader = findImageLoader(data, size);
    if (!loader) {
        error = "unsupported image format";
        return {};
    }
    return loadWith(*loader, data, size, error);
}

} // namespace detail

void registerImageLoader(std::shared_ptr<IImageLoader> loader) {
    if (!loader)
        return;
    const std::string name = loader->name();
    detail::snapshot(); // (the built-ins first)
    std::lock_guard<std::mutex> lock(detail::registryMutex);
    auto list = std::make_shared<detail::List>();
    list->push_back(std::move(loader));
    for (const auto& l : *detail::registry)
        if (l->name() != name)
            list->push_back(l);
    detail::registry = std::move(list);
}

bool unregisterImageLoader(const std::string& name) {
    detail::snapshot();
    std::lock_guard<std::mutex> lock(detail::registryMutex);
    auto list = std::make_shared<detail::List>();
    for (const auto& l : *detail::registry)
        if (l->name() != name)
            list->push_back(l);
    if (list->size() == detail::registry->size())
        return false;
    detail::registry = std::move(list);
    return true;
}

std::vector<std::shared_ptr<IImageLoader>> imageLoaders() { return *detail::snapshot(); }

void resetImageLoaders() {
    std::lock_guard<std::mutex> lock(detail::registryMutex);
    detail::registry = std::make_shared<const detail::List>(detail::builtins());
}

} // namespace lmb
