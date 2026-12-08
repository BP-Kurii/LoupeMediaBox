// Saving: ISaveOptions::forPath picks the format by extension; each *SaveOptions class
// checks the image and calls its encoder.

#include "lmb/save_options.h"

#include <algorithm>
#include <cctype>

#include "codecs/codecs.h"
#include "codecs/exif.h"
#include "io/file_io.h"

namespace lmb {

namespace {
bool writeEncoded(const std::string& path, const std::vector<std::uint8_t>& bytes, std::string* error) {
    std::string err;
    if (detail::writeFile(path, bytes, err))
        return true;
    if (error)
        *error = err;
    return false;
}

bool checkImage(const Image& image, const char* format, std::string* error) {
    if (!image.isNull())
        return true;
    if (error)
        *error = std::string(format) + ": cannot save an empty image";
    return false;
}
} // namespace

std::unique_ptr<ISaveOptions> ISaveOptions::forPath(const std::string& path) {
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos)
        return nullptr;
    std::string ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".png")
        return std::make_unique<PngSaveOptions>();
    if (ext == ".bmp" || ext == ".dib")
        return std::make_unique<BmpSaveOptions>();
    if (ext == ".webp")
        return std::make_unique<WebpSaveOptions>();
    if (ext == ".tif" || ext == ".tiff")
        return std::make_unique<TiffSaveOptions>();
    if (ext == ".gif")
        return std::make_unique<GifSaveOptions>();
    if (ext == ".tga" || ext == ".icb" || ext == ".vda" || ext == ".vst")
        return std::make_unique<TgaSaveOptions>();
    if (ext == ".ico")
        return std::make_unique<IcoSaveOptions>();
    if (ext == ".pam")
        return std::make_unique<PnmSaveOptions>();
    if (ext == ".ppm" || ext == ".pgm" || ext == ".pbm" || ext == ".pnm") { // classic Netpbm has no alpha
        auto o = std::make_unique<PnmSaveOptions>();
        o->keepAlpha = false;
        return o;
    }
    if (ext == ".qoi")
        return std::make_unique<QoiSaveOptions>();
    if (ext == ".jpg" || ext == ".jpeg" || ext == ".jpe" || ext == ".jfif")
        return std::make_unique<JpegSaveOptions>();
    return nullptr;
}

bool PngSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "png", error))
        return false;
    return writeEncoded(path,
                        detail::embedExifPng(detail::embedIccPng(detail::encodePng(image, compressionLevel, keepAlpha), image.iccProfile()),
                                             writeExif ? detail::exifForSave(image.exif(), image.size()) : std::vector<std::uint8_t>{}),
                        error);
}

bool BmpSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "bmp", error))
        return false;
    return writeEncoded(path, detail::encodeBmp(image, keepAlpha), error);
}

bool WebpSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "webp", error))
        return false;
    if (image.width() > 16383 || image.height() > 16383) {
        if (error)
            *error = "webp: images larger than 16383 pixels are not possible";
        return false;
    }
    return writeEncoded(path,
                        detail::embedWebpMetadata(lossless ? detail::encodeWebpLossless(image, effort) : detail::encodeWebpLossy(image, quality),
                                                  image.iccProfile(), writeExif ? detail::exifForSave(image.exif(), image.size()) : std::vector<std::uint8_t>{},
                                                  image),
                        error);
}

bool TiffSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "tiff", error))
        return false;
    static constexpr int codes[] = {1, 5, 8, 32773};
    return writeEncoded(path,
                        detail::encodeTiff(image, codes[static_cast<int>(compression) & 3], image.iccProfile(),
                                           writeExif ? detail::exifForSave(image.exif(), image.size()) : std::vector<std::uint8_t>{}),
                        error);
}

bool GifSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "gif", error))
        return false;
    return writeEncoded(path, detail::encodeGif(image, colors, dither), error);
}

bool JpegSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "jpeg", error))
        return false;
    return writeEncoded(path,
                        detail::embedIccJpeg(detail::encodeJpeg(image, quality, static_cast<int>(subsampling), optimizeHuffman, background,
                                                                progressive, writeExif ? detail::exifForSave(image.exif(), image.size()) : std::vector<std::uint8_t>{}),
                                             image.iccProfile()),
                        error);
}

bool TgaSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "tga", error))
        return false;
    if (image.width() > 65535 || image.height() > 65535) {
        if (error)
            *error = "tga: images larger than 65535 pixels are not possible";
        return false;
    }
    return writeEncoded(path, detail::encodeTga(image, rle, keepAlpha), error);
}

bool IcoSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "ico", error))
        return false;
    if (!sizes.empty()) {
        for (int s : sizes)
            if (s < 1 || s > 256) {
                if (error)
                    *error = "ico: icon sizes are 1..256";
                return false;
            }
        return writeEncoded(path, detail::encodeIcoSizes(image, sizes), error);
    }
    if (image.width() > 256 || image.height() > 256) {
        if (error)
            *error = "ico: icons can be at most 256x256 pixels";
        return false;
    }
    return writeEncoded(path, detail::encodeIco(image), error);
}

bool PnmSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "pnm", error))
        return false;
    return writeEncoded(path, detail::encodePnm(image, keepAlpha), error);
}

bool QoiSaveOptions::save(const Image& image, const std::string& path, std::string* error) const {
    if (!checkImage(image, "qoi", error))
        return false;
    return writeEncoded(path, detail::encodeQoi(image), error);
}

} // namespace lmb
