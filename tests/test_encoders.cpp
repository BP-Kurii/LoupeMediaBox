#include "io/file_io.h"
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "codecs/codecs.h"
#include "codecs/exif.h"
#include "codecs/deflate.h"
#include "codecs/inflate.h"
#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string tempPath(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

Image gradient(int w, int h, bool withAlpha) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(x * 255 / std::max(1, w - 1)),
                                                    static_cast<std::uint8_t>(y * 255 / std::max(1, h - 1)),
                                                    static_cast<std::uint8_t>((x / 8 + y / 8) % 2 * 200),
                                                    withAlpha ? static_cast<std::uint8_t>((x + y) % 256) : 255));
    return img;
}
} // namespace

TEST_CASE("deflate: every level round-trips all zlib fixture inputs") {
    for (const char* name : {"text", "random", "zeros", "empty", "one"}) {
        const auto raw = readAll(kData + "/zlib/" + name + ".raw");
        for (int level = 0; level <= 9; ++level) {
            const auto z = detail::zlibCompress(raw.data(), raw.size(), level);
            std::vector<std::uint8_t> back;
            std::string error;
            const bool ok = detail::zlibDecompress(z.data(), z.size(), back, raw.size() + 1, error);
            if (!ok || back != raw)
                lmbtest::fail(__FILE__, __LINE__, std::string(name) + " level " + std::to_string(level) + ": " + error);
        }
    }
}

TEST_CASE("deflate: compresses (text, repetitive data, incompressible data)") {
    const auto text = readAll(kData + "/zlib/text.raw");
    const auto zeros = readAll(kData + "/zlib/zeros.raw");
    const auto random = readAll(kData + "/zlib/random.raw");
    CHECK(detail::zlibCompress(text.data(), text.size(), 6).size() < text.size() * 40 / 100);
    CHECK(detail::zlibCompress(zeros.data(), zeros.size(), 6).size() < 200);
    // incompressible: falls back to stored blocks, only a few bytes overhead
    CHECK(detail::zlibCompress(random.data(), random.size(), 9).size() <= random.size() + 32);
}

TEST_CASE("deflate: long input across many blocks and the 32 KiB window") {
    std::vector<std::uint8_t> data(400000);
    std::uint32_t x = 12345;
    for (std::size_t i = 0; i < data.size(); ++i) {
        x = x * 1103515245u + 12345u;
        data[i] = static_cast<std::uint8_t>(i % 40000 < 20000 ? (x >> 24) & 0x0F : data[i - 20000]); // repeats 20000 back
    }
    for (int level : {1, 5, 9}) {
        const auto z = detail::zlibCompress(data.data(), data.size(), level);
        std::vector<std::uint8_t> back;
        std::string error;
        CHECK(detail::zlibDecompress(z.data(), z.size(), back, data.size(), error));
        CHECK(back == data);
    }
}

TEST_CASE("deflate: length-limited Huffman codes are complete and within the limit") {
    // Fibonacci frequencies force very deep unrestricted trees.
    std::vector<std::uint32_t> freqs(30);
    std::uint32_t a = 1, b = 1;
    for (auto& f : freqs) {
        f = a;
        const std::uint32_t c = a + b;
        a = b;
        b = c;
    }
    for (int maxBits : {7, 15}) {
        const auto lengths = detail::limitedHuffmanLengths(freqs, maxBits);
        double kraft = 0;
        for (std::uint8_t l : lengths) {
            CHECK(l >= 1 && l <= maxBits);
            kraft += std::ldexp(1.0, -l);
        }
        CHECK_NEAR(kraft, 1.0, 1e-12);
    }
    CHECK(detail::limitedHuffmanLengths({0, 5, 0}, 15)[1] == 1); // single symbol
}

TEST_CASE("png save: RGB and RGBA round trip at several levels") {
    for (bool withAlpha : {false, true})
        for (int level : {0, 1, 6, 9}) {
            const Image img = gradient(67, 41, withAlpha);
            const auto bytes = detail::encodePng(img, level, true);
            CHECK_EQ(static_cast<int>(bytes[25]), withAlpha ? 6 : 2); // IHDR color type
            std::string error;
            const Image back = detail::decodePng(bytes.data(), bytes.size(), error);
            REQUIRE(!back.isNull());
            bool same = true;
            for (int y = 0; y < img.height() && same; ++y)
                for (int x = 0; x < img.width() && same; ++x)
                    same = back.pixelColor(x, y) == img.pixelColor(x, y);
            if (!same)
                lmbtest::fail(__FILE__, __LINE__, "png level " + std::to_string(level) + " alpha " + std::to_string(withAlpha));
        }
}

TEST_CASE("png save: compression and filters make files much smaller than level 0") {
    const Image img = gradient(256, 256, false);
    const auto stored = detail::encodePng(img, 0, true);
    const auto compressed = detail::encodePng(img, 6, true);
    CHECK(compressed.size() * 5 < stored.size());
}

TEST_CASE("png save: keepAlpha = false drops alpha") {
    const auto bytes = detail::encodePng(gradient(8, 8, true), 6, false);
    CHECK_EQ(static_cast<int>(bytes[25]), 2);
}

TEST_CASE("bmp save: 24-bit and 32-bit round trip") {
    for (bool withAlpha : {false, true}) {
        const Image img = gradient(13, 7, withAlpha); // odd width: row padding
        const auto bytes = detail::encodeBmp(img, true);
        std::string error;
        const Image back = detail::decodeBmp(bytes.data(), bytes.size(), error);
        REQUIRE(!back.isNull());
        CHECK_EQ(static_cast<int>(bytes[28]), withAlpha ? 32 : 24);
        bool same = true;
        for (int y = 0; y < 7 && same; ++y)
            for (int x = 0; x < 13 && same; ++x)
                same = back.pixelColor(x, y) == img.pixelColor(x, y);
        CHECK(same);
    }
}

TEST_CASE("save: format by file extension") {
    CHECK(ISaveOptions::forPath("a/b/C.PNG") != nullptr);
    CHECK_EQ(ISaveOptions::forPath("x.png")->formatName(), std::string("PNG"));
    CHECK_EQ(ISaveOptions::forPath("x.Bmp")->formatName(), std::string("BMP"));
    CHECK(ISaveOptions::forPath("x.xyz") == nullptr);
    CHECK(ISaveOptions::forPath("noextension") == nullptr);

    LoupeMediaBox box;
    box.layers.add().setImage(gradient(20, 10, true));
    for (const char* name : {"lmb_save_ext.png", "lmb_save_ext.bmp"}) {
        const std::string path = tempPath(name);
        std::string error;
        REQUIRE(box.save(path, &error));
        const Image back = Image::load(path, &error);
        CHECK(back.size() == (Size{20, 10}));
        std::remove(path.c_str());
    }
    std::string error;
    CHECK(!box.save(tempPath("lmb_save_ext.xyz"), &error));
    CHECK(error.find("unknown file extension") != std::string::npos);
}

namespace {
// Peak signal-to-noise ratio between two images of the same size (RGB).
double psnr(const Image& a, const Image& b) {
    double se = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const Color p = a.pixelColor(x, y), q = b.pixelColor(x, y);
            se += (p.r - q.r) * (p.r - q.r) + (p.g - q.g) * (p.g - q.g) + (p.b - q.b) * (p.b - q.b);
        }
    const double mse = se / (a.width() * a.height() * 3.0);
    return mse == 0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}

Image photoLike(int w, int h) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(128 + 100 * std::sin(x * 0.07)),
                                                   static_cast<std::uint8_t>(128 + 90 * std::cos(y * 0.05 + x * 0.02)),
                                                   static_cast<std::uint8_t>((x * y) % 256 / 2 + 60)));
    return img;
}
} // namespace

TEST_CASE("jpeg save: decodes again with good quality, all subsamplings") {
    const Image src = photoLike(97, 61); // not a multiple of the MCU size
    for (int sub = 0; sub < 3; ++sub)
        for (bool opt : {false, true}) {
            const auto bytes = detail::encodeJpeg(src, 92, sub, opt, Color::fromRgb(255, 255, 255));
            std::string error;
            const Image back = detail::decodeJpeg(bytes.data(), bytes.size(), error);
            REQUIRE(!back.isNull());
            REQUIRE(back.size() == src.size());
            // the test image has sharp chroma detail, which subsampling loses by design;
            // libjpeg reaches 32.8 / 26.8 / 24.2 dB here (q90), so require nearly that
            const double minimum[3] = {31.0, 25.5, 23.0};
            const double p = psnr(src, back);
            if (p < minimum[sub])
                lmbtest::fail(__FILE__, __LINE__, "psnr " + std::to_string(p) + " sub " + std::to_string(sub));
        }
}

TEST_CASE("jpeg save: quality controls size and fidelity; optimized tables are smaller") {
    const Image src = photoLike(128, 128);
    const auto low = detail::encodeJpeg(src, 20, 2, false, {});
    const auto high = detail::encodeJpeg(src, 95, 2, false, {});
    const auto highOpt = detail::encodeJpeg(src, 95, 2, true, {});
    CHECK(low.size() < high.size());
    CHECK(highOpt.size() < high.size());
    std::string error;
    CHECK(psnr(src, detail::decodeJpeg(high.data(), high.size(), error)) >
          psnr(src, detail::decodeJpeg(low.data(), low.size(), error)));
}

TEST_CASE("jpeg save: gray images become 1-channel, alpha is flattened") {
    Image gray(16, 16);
    gray.fill(Color::fromRgb(90, 90, 90));
    const auto g = detail::encodeJpeg(gray, 90, 2, true, {});
    // SOF0 component count
    std::size_t sof = 2;
    while (!(g[sof] == 0xFF && g[sof + 1] == 0xC0))
        ++sof;
    CHECK_EQ(static_cast<int>(g[sof + 9]), 1);

    Image clear(8, 8);
    clear.fill(Color::fromRgba(0, 0, 0, 0));
    const auto c = detail::encodeJpeg(clear, 95, 0, true, Color::fromRgb(255, 0, 0));
    std::string error;
    const Image back = detail::decodeJpeg(c.data(), c.size(), error);
    REQUIRE(!back.isNull());
    const Color px = back.pixelColor(4, 4);
    CHECK(px.r > 245 && px.g < 10 && px.b < 10);
}

TEST_CASE("jpeg save: by extension") {
    LoupeMediaBox box;
    box.layers.add().setImage(photoLike(40, 30));
    const std::string path = tempPath("lmb_save.jpeg");
    std::string error;
    REQUIRE(box.save(path, &error));
    const Image back = Image::load(path, &error);
    CHECK(back.size() == (Size{40, 30}));
    std::remove(path.c_str());
    CHECK_EQ(ISaveOptions::forPath("a.JPG")->formatName(), std::string("JPEG"));
}

TEST_CASE("webp save: lossless round trip (alpha, sizes, efforts)") {
    struct Case { int w, h; bool alpha; int effort; };
    for (const Case c : {Case{1, 1, false, 6}, Case{37, 23, true, 0}, Case{64, 48, false, 6}, Case{200, 120, true, 9}}) {
        Image img(c.w, c.h);
        for (int y = 0; y < c.h; ++y)
            for (int x = 0; x < c.w; ++x)
                img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(x * 7 + y), static_cast<std::uint8_t>((x / 4 + y / 4) * 20),
                                                        static_cast<std::uint8_t>(x ^ y), c.alpha ? static_cast<std::uint8_t>((x * 13) % 256) : 255));
        const auto bytes = detail::encodeWebpLossless(img, c.effort);
        std::string error;
        const Image back = detail::decodeWebp(bytes.data(), bytes.size(), error);
        REQUIRE(!back.isNull());
        REQUIRE(back.size() == img.size());
        // lossless in premultiplied space
        if (std::memcmp(back.data(), img.data(), static_cast<std::size_t>(img.stride()) * static_cast<std::size_t>(img.height())) != 0)
            lmbtest::fail(__FILE__, __LINE__, "webp round trip differs " + std::to_string(c.w) + "x" + std::to_string(c.h) + " " + error);
    }
}

TEST_CASE("webp save: compresses and is chosen by extension") {
    Image flat(256, 256);
    flat.fill(Color::fromRgb(10, 120, 200));
    CHECK(detail::encodeWebpLossless(flat, 6).size() < 400);
    CHECK_EQ(ISaveOptions::forPath("a.WEBP")->formatName(), std::string("WebP"));
}

TEST_CASE("tga, ico, pnm, qoi save: lossless round trips") {
    struct Case { int w, h; bool alpha, gray; };
    for (const Case c : {Case{1, 1, false, false}, Case{37, 23, true, false}, Case{64, 9, false, true}, Case{130, 40, true, true}}) {
        Image img(c.w, c.h);
        for (int y = 0; y < c.h; ++y)
            for (int x = 0; x < c.w; ++x) {
                const auto v = static_cast<std::uint8_t>(x * 7 + y);
                // runs and noise, so RLE / QOI runs and literals are both used
                const auto r = static_cast<std::uint8_t>(x < c.w / 2 ? 40 : v);
                img.setPixelColor(x, y, c.gray ? Color::fromRgba(r, r, r, c.alpha ? static_cast<std::uint8_t>(x * 9) : 255)
                                               : Color::fromRgba(r, static_cast<std::uint8_t>(y * 11), static_cast<std::uint8_t>(x ^ y),
                                                                 c.alpha ? static_cast<std::uint8_t>((x * 13) % 256) : 255));
            }
        const std::vector<std::pair<std::string, std::vector<std::uint8_t>>> files = {
            {"tga rle", detail::encodeTga(img, true, true)}, {"tga raw", detail::encodeTga(img, false, true)},
            {"ico", detail::encodeIco(img)}, {"pnm", detail::encodePnm(img, true)}, {"qoi", detail::encodeQoi(img)}};
        for (const auto& [name, bytes] : files) {
            std::string error;
            const Image back = detail::decodeImage(bytes.data(), bytes.size(), error);
            const std::string what = name + " " + std::to_string(c.w) + "x" + std::to_string(c.h);
            if (back.isNull() || back.size() != img.size()) {
                lmbtest::fail(__FILE__, __LINE__, what + ": " + error);
                continue;
            }
            // lossless up to the premultiply/unpremultiply round trip (exact when alpha is 255 or 0)
            int worst = 0;
            for (int y = 0; y < c.h; ++y)
                for (int x = 0; x < c.w * 4; ++x)
                    worst = std::max(worst, std::abs(back.scanLine(y)[x] - img.scanLine(y)[x]));
            if (worst > 0)
                lmbtest::fail(__FILE__, __LINE__, what + " differs by " + std::to_string(worst));
        }
    }
}

TEST_CASE("tga, ico, pnm, qoi save: chosen by extension, limits") {
    CHECK_EQ(ISaveOptions::forPath("a.TGA")->formatName(), std::string("TGA"));
    CHECK_EQ(ISaveOptions::forPath("a.ico")->formatName(), std::string("ICO"));
    CHECK_EQ(ISaveOptions::forPath("a.pgm")->formatName(), std::string("PNM"));
    CHECK_EQ(ISaveOptions::forPath("a.pam")->formatName(), std::string("PNM"));
    CHECK_EQ(ISaveOptions::forPath("a.qoi")->formatName(), std::string("QOI"));
    std::string error;
    CHECK(!IcoSaveOptions().save(Image(300, 10), "/nonexistent/x.ico", &error));
    CHECK(error.find("256") != std::string::npos);
}

namespace {
Image photoLike(int w, int h, bool alpha) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double fx = x / static_cast<double>(w), fy = y / static_cast<double>(h);
            const auto r = static_cast<std::uint8_t>(128 + 100 * std::sin(fx * 7 + fy * 3));
            const auto g = static_cast<std::uint8_t>(128 + 90 * std::cos(fy * 9 - fx * 2));
            const auto b = static_cast<std::uint8_t>(((x / 8 + y / 8) % 2) ? 200 : 40); // hard edges too
            const auto a = static_cast<std::uint8_t>(alpha ? (x * 255 / std::max(1, w - 1)) : 255);
            img.setPixelColor(x, y, Color::fromRgba(r, g, b, a));
        }
    return img;
}
double psnrOpaque(const Image& a, const Image& b) {
    double se = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width() * 4; ++x)
            if (x % 4 != 3) {
                const double d = a.scanLine(y)[x] - b.scanLine(y)[x];
                se += d * d;
            }
    const double mse = se / (3.0 * a.width() * a.height());
    return mse == 0 ? 99 : 10 * std::log10(255.0 * 255.0 / mse);
}
} // namespace

TEST_CASE("webp save: lossy (VP8) round trip, quality controls size and error") {
    const Image img = photoLike(200, 120, false);
    std::size_t prevSize = 0;
    double prevPsnr = 0;
    for (int q : {20, 60, 90}) {
        const auto bytes = detail::encodeWebpLossy(img, q);
        CHECK(std::memcmp(bytes.data() + 12, "VP8 ", 4) == 0);
        std::string error;
        const Image back = detail::decodeWebp(bytes.data(), bytes.size(), error);
        REQUIRE(back.size() == img.size());
        const double p = psnrOpaque(img, back);
        // hard 8x8 edges in blue suffer from 4:2:0 chroma: libwebp reaches only 17..20 dB here, we 24..25 dB
        CHECK(p > 22.0);
        CHECK(bytes.size() > prevSize); // higher quality: bigger file, smaller error
        CHECK(p > prevPsnr);
        prevSize = bytes.size();
        prevPsnr = p;
    }
    CHECK(prevPsnr > 24.0); // q90
}

TEST_CASE("webp save: lossy keeps alpha exactly, odd sizes, lossless switch") {
    for (const Size s : {Size(1, 1), Size(17, 9), Size(33, 31), Size(64, 48)}) {
        const Image img = photoLike(s.width, s.height, true);
        const auto bytes = detail::encodeWebpLossy(img, 75);
        std::string error;
        const Image back = detail::decodeWebp(bytes.data(), bytes.size(), error);
        REQUIRE(back.size() == img.size());
        bool alphaSame = true;
        for (int y = 0; y < s.height; ++y)
            for (int x = 0; x < s.width; ++x)
                alphaSame = alphaSame && back.scanLine(y)[x * 4 + 3] == img.scanLine(y)[x * 4 + 3];
        if (!alphaSame)
            lmbtest::fail(__FILE__, __LINE__, "alpha changed at " + std::to_string(s.width) + "x" + std::to_string(s.height));
    }
    // the options choose the codec
    const std::string dir = std::filesystem::temp_directory_path().string();
    WebpSaveOptions o;
    CHECK(!o.lossless);
    CHECK_EQ(o.quality, 80);
    const Image img = photoLike(40, 30, false);
    REQUIRE(o.save(img, dir + "/lmb_lossy.webp"));
    o.lossless = true;
    REQUIRE(o.save(img, dir + "/lmb_lossless.webp"));
    std::string error;
    std::vector<std::uint8_t> a, b;
    REQUIRE(detail::readFile(dir + "/lmb_lossy.webp", a, error));
    REQUIRE(detail::readFile(dir + "/lmb_lossless.webp", b, error));
    CHECK(std::memcmp(a.data() + 12, "VP8 ", 4) == 0);
    CHECK(std::memcmp(b.data() + 12, "VP8L", 4) == 0);
    std::filesystem::remove(dir + "/lmb_lossy.webp");
    std::filesystem::remove(dir + "/lmb_lossless.webp");
}

namespace {
bool samePixels(const Image& a, const Image& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), static_cast<std::size_t>(a.stride()) * static_cast<std::size_t>(a.height())) == 0;
}
// a little-endian EXIF TIFF structure: IFD0 with Orientation (and a Make string)
std::vector<std::uint8_t> exifWithOrientation(int o) {
    std::vector<std::uint8_t> t = {'I', 'I', 42, 0, 8, 0, 0, 0, 2, 0,
                                   0x12, 0x01, 3, 0, 1, 0, 0, 0, static_cast<std::uint8_t>(o), 0, 0, 0, // Orientation
                                   0x0F, 0x01, 2, 0, 4, 0, 0, 0, 'L', 'M', 'B', 0,                      // Make "LMB"
                                   0, 0, 0, 0};
    return t;
}
// a tag's value bytes (little-endian) in IFD0 (where 0) or the Exif (1) / GPS (2) sub-IFD; "" if missing
std::string exifTag(const std::vector<std::uint8_t>& t, std::uint16_t tag, int where) {
    detail::ExifData d;
    if (!detail::parseExif(t.data(), t.size(), d))
        return "<no exif>";
    const auto& v = where == 0 ? d.ifd0 : where == 1 ? d.exif : d.gps;
    for (const auto& e : v)
        if (e.tag == tag)
            return std::string(e.data.begin(), e.data.end());
    return "";
}
int exifOrientation(const std::vector<std::uint8_t>& t) {
    for (std::size_t e = 10; e + 12 <= t.size(); e += 12)
        if (t[e] == 0x12 && t[e + 1] == 0x01)
            return t[e + 8];
    return 0;
}
} // namespace

TEST_CASE("jpeg save: progressive decodes to exactly the baseline's pixels (all subsamplings, gray, odd sizes)") {
    for (Size sz : {Size{97, 61}, Size{8, 8}, Size{1, 1}, Size{130, 17}})
        for (int sub = 0; sub < 3; ++sub)
            for (int q : {35, 90, 100}) {
                const Image src = photoLike(sz.width, sz.height);
                const auto base = detail::encodeJpeg(src, q, sub, true, {});
                const auto prog = detail::encodeJpeg(src, q, sub, true, {}, true);
                std::string e1, e2;
                const Image a = detail::decodeJpeg(base.data(), base.size(), e1), b = detail::decodeJpeg(prog.data(), prog.size(), e2);
                REQUIRE(!a.isNull());
                if (b.isNull() || !samePixels(a, b))
                    lmbtest::fail(__FILE__, __LINE__, "progressive differs: " + e2 + " size " + std::to_string(sz.width) + "x" +
                                                          std::to_string(sz.height) + " sub " + std::to_string(sub) + " q " + std::to_string(q));
                // SOF2 is there
                bool sof2 = false;
                for (std::size_t i = 2; i + 1 < prog.size() && !sof2; ++i)
                    sof2 = prog[i] == 0xFF && prog[i + 1] == 0xC2;
                CHECK(sof2);
            }
    Image gray(45, 23);
    for (int y = 0; y < 23; ++y)
        for (int x = 0; x < 45; ++x) {
            const auto v = static_cast<std::uint8_t>(x * 5 + y * 3);
            gray.setPixelColor(x, y, Color::fromRgb(v, v, v));
        }
    const auto base = detail::encodeJpeg(gray, 80, 2, true, {}), prog = detail::encodeJpeg(gray, 80, 2, true, {}, true);
    std::string err;
    CHECK(samePixels(detail::decodeJpeg(base.data(), base.size(), err), detail::decodeJpeg(prog.data(), prog.size(), err)));
}

TEST_CASE("exif: JPEG keeps it (orientation applied and set to 1), JPEG and PNG save write it, the document takes the first layer's") {
    // a JPEG with orientation 6 (turn clockwise)
    Image src = photoLike(24, 16);
    src.setExif(exifWithOrientation(6));
    auto bytes = detail::encodeJpeg(src, 95, 0, true, {}, false, src.exif());
    REQUIRE(exifOrientation(src.exif()) == 6);
    std::string err;
    const Image turned = detail::decodeJpeg(bytes.data(), bytes.size(), err);
    REQUIRE(!turned.isNull());
    CHECK(turned.width() == 16 && turned.height() == 24); // applied
    REQUIRE(!turned.exif().empty());
    CHECK_EQ(exifOrientation(turned.exif()), 1);
    CHECK(std::memcmp(turned.exif().data() + 30, "LMB", 3) == 0); // the rest kept

    const auto dir = std::filesystem::temp_directory_path() / "lmb_exif_test";
    std::filesystem::create_directories(dir);
    // through the box: load, save the composite as JPEG and PNG
    const std::string in = (dir / "in.jpg").string();
    {
        std::ofstream f(in, std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    LoupeMediaBox box;
    REQUIRE(box.layers.add().load(in));
    CHECK(box.document.exifAutomatic());
    CHECK_EQ(exifOrientation(box.document.exif()), 1);
    const std::string outJpg = (dir / "out.jpg").string(), outPng = (dir / "out.png").string();
    JpegSaveOptions jo;
    jo.progressive = true;
    REQUIRE(box.save(outJpg, jo));
    REQUIRE(box.save(outPng));
    const Image backJpg = Image::load(outJpg), backPng = Image::load(outPng);
    CHECK_EQ(exifTag(backJpg.exif(), 0x0112, 0), (std::string{1, 0})); // orientation 1
    CHECK_EQ(exifTag(backJpg.exif(), 0x010F, 0), std::string("LMB\0", 4));
    CHECK(backJpg.width() == 16); // not turned twice
    // PNG: the eXIf chunk
    {
        std::ifstream pf(outPng, std::ios::binary); // (closed before the cleanup: Windows)
        const std::string png((std::istreambuf_iterator<char>(pf)), std::istreambuf_iterator<char>());
        CHECK(png.find("eXIf") != std::string::npos);
    }
    (void)backPng;
    // switched off, and set explicitly
    jo.writeExif = false;
    REQUIRE(box.save(outJpg, jo));
    CHECK(Image::load(outJpg).exif().empty());
    box.document.setExif({});
    CHECK(!box.document.exifAutomatic());
    CHECK(box.document.exif().empty());
    box.document.reset();
    CHECK(box.document.exifAutomatic());
    std::filesystem::remove_all(dir);
}

namespace {
// a big-endian EXIF block: IFD0 (Orientation 8, Make, Exif and GPS pointers, a thumbnail IFD1),
// Exif IFD (DateTimeOriginal out of line, PixelXDimension, a MakerNote), GPS IFD (latitude ref)
std::vector<std::uint8_t> bigEndianExif() {
    std::vector<std::uint8_t> t = {'M', 'M', 0, 42, 0, 0, 0, 8};
    auto b16 = [&](std::uint32_t v) { t.push_back(static_cast<std::uint8_t>(v >> 8)); t.push_back(static_cast<std::uint8_t>(v)); };
    auto b32 = [&](std::uint32_t v) { for (int i = 3; i >= 0; --i) t.push_back(static_cast<std::uint8_t>(v >> (8 * i))); };
    // IFD0 at 8: 4 entries -> 8 + 2 + 48 + 4 = 62
    const std::uint32_t exifAt = 62, gpsAt = 200, ifd1At = 240, dateAt = 300;
    b16(4);
    b16(0x010F); b16(2); b32(4); t.insert(t.end(), {'C', 'a', 'm', 0});
    b16(0x0112); b16(3); b32(1); b16(8); b16(0);
    b16(0x8769); b16(4); b32(1); b32(exifAt);
    b16(0x8825); b16(4); b32(1); b32(gpsAt);
    b32(ifd1At);
    // Exif IFD at 62: 3 entries
    b16(3);
    b16(0x9003); b16(2); b32(20); b32(dateAt);
    b16(0x927C); b16(7); b32(8); b32(dateAt + 20);
    b16(0xA002); b16(4); b32(1); b32(4000);
    b32(0);
    t.resize(gpsAt, 0);
    b16(1);
    b16(0x0001); b16(2); b32(2); t.insert(t.end(), {'N', 0, 0, 0});
    b32(0);
    t.resize(ifd1At, 0);
    b16(1);
    b16(0x0103); b16(3); b32(1); b16(6); b16(0); // a thumbnail IFD (compression 6)
    b32(0);
    t.resize(dateAt, 0);
    const char date[] = "2026:11:25 10:00:00";
    t.insert(t.end(), date, date + 20);
    t.insert(t.end(), {1, 2, 3, 4, 5, 6, 7, 8}); // maker note
    return t;
}
} // namespace

TEST_CASE("exif: big-endian blocks with sub-IFDs survive JPEG, PNG, WebP and TIFF: orientation 1, pixel size, no thumbnail or maker note") {
    Image img = photoLike(21, 13);
    img.setExif(bigEndianExif());
    REQUIRE(exifTag(img.exif(), 0x9003, 1) == std::string("2026:11:25 10:00:00\0", 20));
    const auto dir = std::filesystem::temp_directory_path() / "lmb_exif_formats";
    std::filesystem::create_directories(dir);
    for (const char* name : {"a.jpg", "a.png", "a.webp", "a.tif"}) {
        const std::string path = (dir / name).string();
        const auto options = ISaveOptions::forPath(path);
        REQUIRE(options != nullptr);
        std::string error;
        REQUIRE(options->save(img, path, &error));
        const Image back = Image::load(path);
        REQUIRE(!back.isNull());
        const auto& e = back.exif();
        if (e.empty()) {
            lmbtest::fail(__FILE__, __LINE__, std::string(name) + ": no exif");
            continue;
        }
        CHECK_EQ(exifTag(e, 0x010F, 0), std::string("Cam\0", 4));
        CHECK_EQ(exifTag(e, 0x0112, 0), (std::string{1, 0}));
        CHECK_EQ(exifTag(e, 0x9003, 1), std::string("2026:11:25 10:00:00\0", 20));
        CHECK_EQ(exifTag(e, 0xA002, 1), (std::string{21, 0, 0, 0})); // the saved width
        CHECK_EQ(exifTag(e, 0xA003, 1), (std::string{13, 0, 0, 0}));
        CHECK_EQ(exifTag(e, 0x927C, 1), std::string()); // no maker note
        CHECK_EQ(exifTag(e, 0x0001, 2), std::string("N\0", 2));
        // no thumbnail: IFD0's next offset is 0
        detail::ExifData d;
        REQUIRE(detail::parseExif(e.data(), e.size(), d));
        const std::size_t ifd0 = e[4] | (e[5] << 8) | (e[6] << 16) | (std::size_t{e[7]} << 24);
        const std::size_t count = e[ifd0] | (e[ifd0 + 1] << 8);
        const std::size_t next = ifd0 + 2 + count * 12;
        CHECK(e[next] == 0 && e[next + 1] == 0 && e[next + 2] == 0 && e[next + 3] == 0);
    }
    // a damaged block never crashes and is dropped
    std::vector<std::uint8_t> bad = bigEndianExif();
    bad.resize(70);
    (void)detail::exifForSave(bad, {1, 1});
    const std::vector<std::uint8_t> whole = bigEndianExif();
    for (std::size_t cut = 0; cut < whole.size(); cut += 3) {
        std::vector<std::uint8_t> b(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(cut));
        (void)detail::exifForSave(b, {1, 1});
    }
    std::filesystem::remove_all(dir);
}
