// Fuzz targets: every parser that reads bytes from a file. Each takes arbitrary input and
// must neither crash nor read out of bounds nor run away with memory or time (ASan/UBSan and
// libFuzzer's -rss_limit_mb / -timeout check that). Used two ways:
//  - lmb_fuzz (clang, preset linux-fuzz): libFuzzer, the target from LMB_FUZZ_TARGET
//  - lmb_fuzz_replay (any build, CTest): runs the seeds and the saved findings once

#include "fuzz_targets.h"

#include <cstdlib>
#include <cstring>

#include "codecs/codecs.h"
#include "codecs/exif.h"
#include "codecs/inflate.h"
#include "color/icc.h"
#include "deep_image.h"
#include "font/truetype.h"
#include "io/json.h"
#include "io/zip.h"
#include "lmb/color_profile.h"
#include "svg/svg.h"

namespace lmb::fuzz {
namespace {

using detail::DeepImage;

constexpr std::size_t kMaxOutput = std::size_t(64) << 20; // what decompressors may produce here

// Touches every pixel row, so a wrong size or stride shows up under ASan.
unsigned touch(const Image& img) {
    unsigned sum = 0;
    for (int y = 0; y < img.height(); ++y)
        sum += static_cast<unsigned>(img.scanLine(y)[0]) + img.scanLine(y)[static_cast<std::size_t>(img.width()) * 4 - 1];
    return sum;
}

void image(const std::uint8_t* d, std::size_t n) {
    std::string error;
    const Image img = detail::decodeImage(d, n, error); // every built-in format by its signature
    touch(img);
}

void deep(const std::uint8_t* d, std::size_t n) { // the decoders' 16-bit paths
    std::string error;
    DeepImage deepImg;
    if (detail::isPng(d, n))
        touch(detail::decodePng(d, n, error, &deepImg));
    else if (detail::isJpeg(d, n))
        touch(detail::decodeJpeg(d, n, error, &deepImg));
    else if (detail::isPsd(d, n))
        touch(detail::decodePsd(d, n, error, &deepImg));
    else
        for (int page = 0; page < 3; ++page)
            touch(detail::decodeTiffPage(d, n, page, error, &deepImg));
}

void frames(const std::uint8_t* d, std::size_t n) { // animations: GIF, APNG, WebP frame by frame
    std::string error;
    int count = 0;
    const detail::FrameSink sink = [&](detail::AnimationFrame&& f) {
        touch(f.image);
        return ++count < 200;
    };
    if (detail::isGif(d, n))
        detail::decodeGifFrames(d, n, error, false, &sink);
    else if (detail::isWebp(d, n))
        detail::decodeWebpFrames(d, n, error, false, &sink);
    else
        detail::decodePngFrames(d, n, error, false, &sink);
}

void psd(const std::uint8_t* d, std::size_t n) { // layers, masks, effects
    std::string error;
    std::vector<std::string> warnings;
    Size canvas;
    detail::PsdLight light;
    for (const detail::PsdLayer& l : detail::decodePsdLayers(d, n, error, &warnings, &canvas, &light))
        touch(l.image);
    LayerStyle style;
    detail::readPsdLegacyEffects(d, n, style);
}

void svg(const std::uint8_t* d, std::size_t n) {
    std::string error;
    const auto doc = detail::SvgDocument::parse(d, n, "", error);
    if (doc) {
        touch(doc->render(1.0, 0, 0, 64, 64));
        touch(doc->render(3.0, 10, 10, 48, 48));
    }
}

void font(const std::uint8_t* d, std::size_t n) {
    std::string error;
    detail::font::FaceInfo info;
    detail::font::Font::readInfo(d, n, 0, info);
    const auto f = detail::font::Font::load(std::vector<std::uint8_t>(d, d + n), 0, error);
    if (!f)
        return;
    for (char32_t c : {U'A', U'g', U'1', U'ä', U'€', U' '}) {
        const int g = f->glyphIndex(c);
        f->advance(g);
        f->kerning(g, f->glyphIndex(U'V'));
        f->outline(g);
    }
    for (int g = 0; g < 64; ++g)
        f->outline(g);
}

void icc(const std::uint8_t* d, std::size_t n) {
    std::string error;
    const ColorProfile p = ColorProfile::fromIcc(d, n, &error);
    if (p.isNull())
        return;
    Image img(16, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 16; ++x) {
            std::uint8_t* px = img.scanLine(y) + x * 4;
            px[0] = static_cast<std::uint8_t>(x * 17);
            px[1] = static_cast<std::uint8_t>(y * 80);
            px[2] = static_cast<std::uint8_t>(255 - x * 17);
            px[3] = static_cast<std::uint8_t>(y == 3 ? 128 : 255);
        }
    if (const auto t = detail::ColorTransform::create(p, ColorProfile::srgb()))
        t->apply(img);
    if (const auto t = detail::ColorTransform::create(ColorProfile::srgb(), p))
        t->apply(img);
}

void exif(const std::uint8_t* d, std::size_t n) {
    detail::ExifData data;
    if (detail::parseExif(d, n, data)) {
        detail::normalizeExif(data, Size(10, 10));
        detail::buildExif(data);
    }
    detail::exifFromTiffFile(d, n);
    detail::exifForSave(std::vector<std::uint8_t>(d, d + n), Size(10, 10));
}

void zip(const std::uint8_t* d, std::size_t n) { // the .lmb container and its manifest
    const std::vector<std::uint8_t> archive(d, d + n);
    detail::ZipReader reader;
    std::string error;
    if (reader.open(archive, error))
        for (const auto& e : reader.entries()) {
            std::vector<std::uint8_t> out;
            reader.read(e, out, error, kMaxOutput);
        }
    detail::Json json;
    detail::Json::parse(std::string(reinterpret_cast<const char*>(d), n), json, error);
}

void inflate(const std::uint8_t* d, std::size_t n) {
    std::vector<std::uint8_t> out;
    std::string error;
    detail::zlibDecompress(d, n, out, kMaxOutput, error);
    out.clear();
    detail::inflateRaw(d, n, out, kMaxOutput, error);
}

const Target kTargets[] = {
    {"image", image, {"png", "png_bad", "bmp", "jpeg", "jpeg_bad", "jpeg_ext", "jpeg_ext_ijg", "gif", "webp", "tiff", "tiff_ext", "psd",
                      "qoi", "pnm", "ico", "tga", "eps", "heif", "svg"}},
    {"deep", deep, {"png", "jpeg_ext", "psd", "tiff", "tiff_ext"}},
    {"frames", frames, {"gif", "apng", "webp"}},
    {"psd", psd, {"psd", "psd_layers"}},
    {"svg", svg, {"svg"}},
    {"font", font, {}},
    {"icc", icc, {"icc"}},
    {"exif", exif, {"tiff"}},
    {"zip", zip, {"zip"}},
    {"inflate", inflate, {"zlib"}},
};

} // namespace

std::span<const Target> targets() { return kTargets; }

const Target* findTarget(std::string_view name) {
    for (const Target& t : kTargets)
        if (name == t.name)
            return &t;
    return nullptr;
}

void prepare() {
    // no external programs: they are not what is tested, and fuzz input must never reach them
    setenv("LMB_GHOSTSCRIPT", "none", 1);
    setenv("LMB_FFMPEG", "none", 1);
    // A picture at the default limit (2^28 pixels) may need several GB while it is decoded
    // (16-bit planes, the 8-bit result, the deep copy): that is what the limit is for. With 16 MP
    // the fuzzer's memory cap only catches allocations the limit does not bound.
    setDecodeLimits({std::int64_t{1} << 24, std::int64_t{1} << 26});
}

} // namespace lmb::fuzz
