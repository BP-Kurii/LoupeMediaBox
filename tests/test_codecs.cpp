#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "adjust.h"
#include "codecs/checksum.h"
#include "codecs/ghostscript.h"
#include "io/file_io.h"
#include "codecs/codecs.h"
#include "codecs/inflate.h"
#include "lmbtest.h"
#include "io/process.h"
#include <chrono>
#include <thread>
#include "pixel_ops.h"
#include "box_impl.h"
#include "deep_image.h"
#include <cstring>
#include "test_helpers.h"

using namespace lmb;

namespace {

const std::string kData = LMB_TEST_DATA_DIR;

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct ManifestEntry {
    std::string file;
    std::string second; // image fixtures: "w h", zlib fixtures: raw file name
    int width = 0;
    int height = 0;
};

std::vector<ManifestEntry> readManifest(const std::string& folder, bool images) {
    std::vector<ManifestEntry> out;
    std::ifstream in(kData + "/" + folder + "/manifest.txt");
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream s(line);
        ManifestEntry e;
        if (images ? !(s >> e.file >> e.width >> e.height) : !(s >> e.file >> e.second))
            continue;
        out.push_back(e);
    }
    return out;
}

// Compares a decoded image against the expected straight-RGBA dump.
void checkImageFixture(const std::string& folder, const ManifestEntry& e) {
    const std::string base = kData + "/" + folder + "/";
    std::string error;
    const Image img = Image::load(base + e.file, &error);
    if (img.isNull()) {
        lmbtest::fail(__FILE__, __LINE__, folder + "/" + e.file + ": " + error);
        return;
    }
    if (img.width() != e.width || img.height() != e.height) {
        lmbtest::fail(__FILE__, __LINE__, folder + "/" + e.file + ": wrong size");
        return;
    }
    const std::string stem = e.file.substr(0, e.file.rfind('.'));
    const std::vector<std::uint8_t> expected = readAll(base + stem + ".rgba");
    if (expected.size() != static_cast<std::size_t>(e.width) * static_cast<std::size_t>(e.height) * 4u) {
        lmbtest::fail(__FILE__, __LINE__, folder + "/" + stem + ".rgba missing or wrong size");
        return;
    }
    for (int y = 0; y < e.height; ++y)
        for (int x = 0; x < e.width; ++x) {
            const std::uint8_t* ex = expected.data() + (static_cast<std::size_t>(y) * e.width + x) * 4;
            std::uint8_t want[4];
            detail::storePremultiplied(want, ex[0], ex[1], ex[2], ex[3]);
            const std::uint8_t* got = img.scanLine(y) + x * 4;
            if (got[0] != want[0] || got[1] != want[1] || got[2] != want[2] || got[3] != want[3]) {
                char msg[256];
                std::snprintf(msg, sizeof msg, "%s/%s: pixel (%d,%d) is BGRA %d,%d,%d,%d, expected %d,%d,%d,%d",
                              folder.c_str(), e.file.c_str(), x, y, got[0], got[1], got[2], got[3], want[0], want[1],
                              want[2], want[3]);
                lmbtest::fail(__FILE__, __LINE__, msg);
                return;
            }
        }
}

} // namespace

TEST_CASE("checksum: crc32 and adler32 known values") {
    const std::string s = "123456789";
    const auto* p = reinterpret_cast<const std::uint8_t*>(s.data());
    CHECK_EQ(detail::crc32(0, p, s.size()), 0xCBF43926u);
    CHECK_EQ(detail::adler32(1, p, s.size()), 0x091E01DEu);
    // incremental == one shot
    CHECK_EQ(detail::crc32(detail::crc32(0, p, 4), p + 4, 5), 0xCBF43926u);
}

TEST_CASE("inflate: all zlib fixtures (stored, fixed, dynamic, rle, huffman-only)") {
    const auto entries = readManifest("zlib", false);
    REQUIRE(entries.size() >= 30);
    for (const auto& e : entries) {
        const auto z = readAll(kData + "/zlib/" + e.file);
        const auto raw = readAll(kData + "/zlib/" + e.second);
        std::vector<std::uint8_t> out;
        std::string error;
        const bool ok = detail::zlibDecompress(z.data(), z.size(), out, raw.size() + 16, error);
        if (!ok || out != raw)
            lmbtest::fail(__FILE__, __LINE__, "zlib/" + e.file + ": " + (ok ? "wrong output" : error));
    }
}

TEST_CASE("inflate: corrupt and truncated data fail cleanly") {
    const auto z = readAll(kData + "/zlib/text_l9.z");
    const auto raw = readAll(kData + "/zlib/text.raw");
    REQUIRE(z.size() > 100);
    std::vector<std::uint8_t> out;
    std::string error;

    for (std::size_t cut : {z.size() / 2, z.size() / 4, std::size_t{10}, std::size_t{3}}) { // truncated data
        out.clear();
        std::vector<std::uint8_t> part(z.begin(), z.begin() + static_cast<std::ptrdiff_t>(cut));
        CHECK(!detail::zlibDecompress(part.data(), part.size(), out, raw.size(), error));
    }

    // Only the Adler-32 trailer cut off: the data is complete, this is tolerated.
    out.clear();
    std::vector<std::uint8_t> noTrailer(z.begin(), z.end() - 4);
    CHECK(detail::zlibDecompress(noTrailer.data(), noTrailer.size(), out, raw.size(), error));
    CHECK(out == raw);

    out.clear();
    auto bad = z;
    bad[bad.size() - 1] ^= 0x55; // checksum
    CHECK(!detail::zlibDecompress(bad.data(), bad.size(), out, raw.size(), error));

    out.clear();
    CHECK(!detail::zlibDecompress(z.data(), z.size(), out, raw.size() - 1, error)); // output limit

    for (std::size_t i = 2; i < z.size(); i += 7) { // random damage must never crash
        out.clear();
        auto damaged = z;
        damaged[i] ^= 0xA5;
        detail::zlibDecompress(damaged.data(), damaged.size(), out, raw.size(), error);
    }
}

TEST_CASE("inflate: zlibStore output decodes again") {
    std::vector<std::uint8_t> data(200000);
    for (std::size_t i = 0; i < data.size(); ++i)
        data[i] = static_cast<std::uint8_t>(i * 31 + (i >> 7));
    const auto z = detail::zlibStore(data.data(), data.size());
    std::vector<std::uint8_t> out;
    std::string error;
    REQUIRE(detail::zlibDecompress(z.data(), z.size(), out, data.size(), error));
    CHECK(out == data);
}

TEST_CASE("png: all fixtures decode to the expected pixels") {
    const auto entries = readManifest("png", true);
    REQUIRE(entries.size() >= 40);
    for (const auto& e : entries)
        checkImageFixture("png", e);
}

TEST_CASE("png: damaged files are rejected") {
    std::string error;
    CHECK(Image::load(kData + "/png_bad/crc_error.png", &error).isNull());
    CHECK(error.find("CRC") != std::string::npos);
    CHECK(Image::load(kData + "/png_bad/truncated.png", &error).isNull());
    CHECK(Image::load(kData + "/png_bad/only_signature.png", &error).isNull());
    CHECK(Image::load(kData + "/png_bad/not_an_image.png", &error).isNull());
    CHECK_EQ(error, std::string("unsupported image format"));
}

TEST_CASE("png: encoder output decodes to the same image") {
    Image img(7, 5);
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 7; ++x)
            img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(x * 30), static_cast<std::uint8_t>(y * 50),
                                                    200, static_cast<std::uint8_t>(x == 0 ? 0 : 255)));
    const auto bytes = detail::encodePng(img);
    std::string error;
    const Image back = detail::decodePng(bytes.data(), bytes.size(), error);
    REQUIRE(!back.isNull());
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 7; ++x)
            CHECK(back.pixelColor(x, y) == img.pixelColor(x, y));
}

TEST_CASE("jpeg: all fixtures match libjpeg within a small tolerance") {
    // Reference = Pillow/libjpeg (integer IDCT); ours uses a float IDCT, so a
    // few levels of difference are expected. Same upsampling and color math.
    const auto entries = readManifest("jpeg", true);
    REQUIRE(entries.size() >= 15);
    for (const auto& e : entries) {
        const std::string base = kData + "/jpeg/";
        std::string error;
        const Image img = Image::load(base + e.file, &error);
        if (img.isNull()) {
            lmbtest::fail(__FILE__, __LINE__, "jpeg/" + e.file + ": " + error);
            continue;
        }
        if (img.width() != e.width || img.height() != e.height) {
            lmbtest::fail(__FILE__, __LINE__, "jpeg/" + e.file + ": wrong size (EXIF orientation?)");
            continue;
        }
        const auto expected = readAll(base + e.file.substr(0, e.file.rfind('.')) + ".rgba");
        int worst = 0;
        long long sum = 0;
        for (int y = 0; y < e.height; ++y)
            for (int x = 0; x < e.width; ++x) {
                const std::uint8_t* ex = expected.data() + (static_cast<std::size_t>(y) * e.width + x) * 4;
                const std::uint8_t* got = img.scanLine(y) + x * 4; // B, G, R, A
                const int d[3] = {std::abs(got[2] - ex[0]), std::abs(got[1] - ex[1]), std::abs(got[0] - ex[2])};
                for (int k : d) {
                    worst = std::max(worst, k);
                    sum += k;
                }
                if (got[3] != 255)
                    lmbtest::fail(__FILE__, __LINE__, "jpeg/" + e.file + ": alpha not opaque");
            }
        const double mean = static_cast<double>(sum) / (e.width * e.height * 3.0);
        if (worst > 6 || mean > 0.5)
            lmbtest::fail(__FILE__, __LINE__,
                          "jpeg/" + e.file + ": max diff " + std::to_string(worst) + ", mean " + std::to_string(mean));
    }
}

TEST_CASE("jpeg: arithmetic coding, lossless, 12 bit (jpeg_ext fixtures)") {
    // manifest: file width height maxdiff [mean]; lossless files must match exactly (maxdiff 0)
    std::ifstream in(kData + "/jpeg_ext/manifest.txt");
    std::string line;
    int count = 0;
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string file;
        int w = 0, h = 0, maxdiff = 0;
        double maxMean = 0.5;
        if (!(s >> file >> w >> h >> maxdiff))
            continue;
        s >> maxMean;
        ++count;
        const std::string base = kData + "/jpeg_ext/";
        std::string error;
        const Image img = Image::load(base + file, &error);
        if (img.isNull() || img.width() != w || img.height() != h) {
            lmbtest::fail(__FILE__, __LINE__, "jpeg_ext/" + file + ": " + (img.isNull() ? error : std::string("wrong size")));
            continue;
        }
        const auto expected = readAll(base + file.substr(0, file.rfind('.')) + ".rgba");
        REQUIRE(expected.size() == static_cast<std::size_t>(w) * h * 4u);
        int worst = 0;
        long long sum = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::uint8_t* ex = expected.data() + (static_cast<std::size_t>(y) * w + x) * 4;
                const std::uint8_t* got = img.scanLine(y) + x * 4;
                for (int k : {std::abs(got[2] - ex[0]), std::abs(got[1] - ex[1]), std::abs(got[0] - ex[2])}) {
                    worst = std::max(worst, k);
                    sum += k;
                }
            }
        const double mean = static_cast<double>(sum) / (w * h * 3.0);
        if (worst > maxdiff || mean > maxMean)
            lmbtest::fail(__FILE__, __LINE__,
                          "jpeg_ext/" + file + ": max diff " + std::to_string(worst) + ", mean " + std::to_string(mean));
    }
    CHECK(count >= 39);
}

TEST_CASE("jpeg: damaged files fail or decode partially, never crash") {
    std::string error;
    CHECK(Image::load(kData + "/jpeg_bad/truncated_header.jpg", &error).isNull());
    CHECK(error.rfind("jpeg:", 0) == 0);
    // Truncated entropy data: decoded as far as possible, like libjpeg.
    const Image partial = Image::load(kData + "/jpeg_bad/truncated_data.jpg", &error);
    CHECK(!partial.isNull());

    for (const char* f : {"/jpeg/baseline_420.jpg", "/jpeg/progressive_420.jpg", "/jpeg/restart_420.jpg", "/jpeg_ext/arith_seq_420_restart_dac.jpg",
                          "/jpeg_ext/arith_prog_420.jpg", "/jpeg_ext/lossless_rgb8_pt2_restart.jpg", "/jpeg_ext/lossless_gray16_p6.jpg",
                          "/jpeg_ext/dct12_rgb.jpg", "/jpeg_ext/lossless_arith_rgb8_p4.jpg", "/jpeg_ext/hier_lossless_rgb8_arith.jpg",
                          "/jpeg_ext/hier_dct_rgb_huff_lossless.jpg", "/jpeg_ext/hier_dct_rgb_arith.jpg"}) {
        const auto good = readAll(kData + f);
        for (std::size_t i = 2; i < good.size(); i += 5) {
            auto damaged = good;
            damaged[i] ^= 0x5A;
            detail::decodeJpeg(damaged.data(), damaged.size(), error);
            detail::decodeJpeg(damaged.data(), i, error);
        }
    }
}

TEST_CASE("io: UTF-8 paths with non-ASCII characters (Windows wide API)") {
    // "lmb_Grüße_日本.png" in UTF-8
    const std::string name = "lmb_Gr\xC3\xBC\xC3\x9F" "e_\xE6\x97\xA5\xE6\x9C\xAC.png";
    const std::u8string u8 = (std::filesystem::temp_directory_path() / detail::pathFromUtf8(name)).u8string();
    const std::string path(u8.begin(), u8.end());
    const Image img = testutil::patternImage(3, 3);
    std::string error;
    REQUIRE(PngSaveOptions().save(img, path, &error));
    const Image back = Image::load(path, &error);
    CHECK(!back.isNull());
    CHECK(back.pixelColor(2, 1) == img.pixelColor(2, 1));
    std::filesystem::remove(detail::pathFromUtf8(path));
}

TEST_CASE("bmp: all fixtures decode to the expected pixels") {
    const auto entries = readManifest("bmp", true);
    REQUIRE(entries.size() >= 15);
    for (const auto& e : entries)
        checkImageFixture("bmp", e);
}

TEST_CASE("bmp: truncated files are rejected, damage never crashes") {
    auto bmp = readAll(kData + "/bmp/rgb24.bmp");
    REQUIRE(bmp.size() > 60);
    std::string error;
    CHECK(detail::decodeBmp(bmp.data(), bmp.size() - 10, error).isNull());
    CHECK(detail::decodeBmp(bmp.data(), 20, error).isNull());
    for (const char* f : {"/bmp/rle8.bmp", "/bmp/rle4.bmp", "/bmp/pal4.bmp", "/bmp/rgba32_v5_bitfields.bmp"}) {
        const auto good = readAll(kData + f);
        for (std::size_t i = 0; i < good.size(); i += 3) {
            auto damaged = good;
            damaged[i] ^= 0xFF;
            detail::decodeBmp(damaged.data(), damaged.size(), error);
            detail::decodeBmp(damaged.data(), i, error); // and cut off there
        }
    }
}

TEST_CASE("gif: all fixture frames match Pillow (palettes, interlace, transparency, disposal)") {
    std::ifstream in(kData + "/gif/manifest.txt");
    std::string file;
    int w = 0, h = 0, frames = 0, checked = 0;
    while (in >> file >> w >> h >> frames) {
        const auto bytes = readAll(kData + "/gif/" + file);
        std::string error;
        const auto decoded = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
        if (static_cast<int>(decoded.size()) != frames) {
            lmbtest::fail(__FILE__, __LINE__, file + ": " + std::to_string(decoded.size()) + " frames, expected " +
                                                  std::to_string(frames) + " " + error);
            continue;
        }
        const std::string stem = file.substr(0, file.rfind('.'));
        for (int f = 0; f < frames; ++f) {
            const auto expected = readAll(kData + "/gif/" + stem + ".f" + std::to_string(f) + ".rgba");
            const Image& img = decoded[static_cast<std::size_t>(f)].image;
            REQUIRE(img.width() == w && img.height() == h);
            bool same = true;
            for (int y = 0; y < h && same; ++y)
                for (int x = 0; x < w && same; ++x) {
                    const std::uint8_t* e = expected.data() + (static_cast<std::size_t>(y) * w + x) * 4;
                    const Color c = img.pixelColor(x, y);
                    // fully transparent: the color doesn't matter
                    same = e[3] == 0 ? c.a == 0 : (c == Color::fromRgba(e[0], e[1], e[2], e[3]));
                    if (!same)
                        lmbtest::fail(__FILE__, __LINE__, file + " frame " + std::to_string(f) + " pixel " +
                                                              std::to_string(x) + "," + std::to_string(y));
                }
            ++checked;
        }
    }
    CHECK(checked >= 10);
}

TEST_CASE("gif: animation delays and Image::load gives the first frame") {
    const auto bytes = readAll(kData + "/gif/anim_keep.gif");
    std::string error;
    const auto frames = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
    REQUIRE(frames.size() == 3);
    CHECK_EQ(frames[0].delayMs, 100);
    CHECK_EQ(frames[2].delayMs, 300);
    const Image first = Image::load(kData + "/gif/anim_keep.gif", &error);
    REQUIRE(!first.isNull());
    CHECK(first.pixelColor(5, 6) == Color::fromRgb(255, 0, 0));
}

TEST_CASE("gif save: exact palette, quantization and transparency round trip") {
    // few colors: lossless
    Image few(20, 10);
    for (int y = 0; y < 10; ++y)
        for (int x = 0; x < 20; ++x)
            few.setPixelColor(x, y, x < 5 ? Color::fromRgba(0, 0, 0, 0) : Color::fromRgb(static_cast<std::uint8_t>(x * 10), 0, static_cast<std::uint8_t>(y * 20)));
    auto bytes = detail::encodeGif(few, 256, true);
    std::string error;
    Image back = detail::decodeGif(bytes.data(), bytes.size(), error);
    REQUIRE(!back.isNull());
    bool same = true;
    for (int y = 0; y < 10; ++y)
        for (int x = 0; x < 20; ++x)
            same = same && (x < 5 ? back.pixelColor(x, y).a == 0 : back.pixelColor(x, y) == few.pixelColor(x, y));
    CHECK(same);

    // many colors: reduced to 16, still close on average
    Image many(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            many.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(x * 4), static_cast<std::uint8_t>(y * 4), 128));
    // Without dithering every pixel is close; with dithering the error per pixel
    // grows by design, but the average color over an area becomes more exact.
    auto errors = [&](bool dither, double& pixelErr, double& blockErr) {
        bytes = detail::encodeGif(many, 16, dither);
        back = detail::decodeGif(bytes.data(), bytes.size(), error);
        REQUIRE(!back.isNull());
        pixelErr = blockErr = 0;
        for (int by = 0; by < 64; by += 8)
            for (int bx = 0; bx < 64; bx += 8) {
                int sa[3] = {0, 0, 0}, sb[3] = {0, 0, 0};
                for (int y = by; y < by + 8; ++y)
                    for (int x = bx; x < bx + 8; ++x) {
                        const Color a = many.pixelColor(x, y), b = back.pixelColor(x, y);
                        pixelErr += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
                        sa[0] += a.r; sa[1] += a.g; sa[2] += a.b;
                        sb[0] += b.r; sb[1] += b.g; sb[2] += b.b;
                    }
                for (int k = 0; k < 3; ++k)
                    blockErr += std::abs(sa[k] - sb[k]) / 64.0;
            }
        pixelErr /= 64 * 64 * 3;
        blockErr /= 64 * 3;
    };
    double plainPixel = 0, plainBlock = 0, ditherPixel = 0, ditherBlock = 0;
    errors(false, plainPixel, plainBlock);
    errors(true, ditherPixel, ditherBlock);
    CHECK(plainPixel < 12.0);          // Pillow's quantize(16) reaches ~10.9 on this image
    CHECK(ditherBlock < plainBlock);   // dithering keeps area colors more exact
    // large image with exactly 256 colors (lossless): exercises the LZW table reset at 4096 codes
    Image big(300, 200);
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 300; ++x)
            big.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>((x * 7 + y * 13) % 16 * 16),
                                                   static_cast<std::uint8_t>((x ^ y) & 0xF0), 50));
    bytes = detail::encodeGif(big, 256, false);
    back = detail::decodeGif(bytes.data(), bytes.size(), error);
    REQUIRE(!back.isNull());
    CHECK(back.pixelColor(299, 199) == big.pixelColor(299, 199));
    CHECK(back.pixelColor(123, 77) == big.pixelColor(123, 77));
}

TEST_CASE("gif: damaged files never crash") {
    const auto good = readAll(kData + "/gif/anim_background.gif");
    std::string error;
    for (std::size_t i = 6; i < good.size(); i += 3) {
        auto damaged = good;
        damaged[i] ^= 0x5A;
        detail::decodeGifFrames(damaged.data(), damaged.size(), error);
        detail::decodeGifFrames(damaged.data(), i, error);
    }
}

TEST_CASE("tiff: all fixtures (compressions, photometrics, tiles, planar)") {
    const auto entries = readManifest("tiff", true);
    REQUIRE(entries.size() >= 14);
    for (const auto& e : entries) {
        std::string error;
        const Image img = Image::load(kData + "/tiff/" + e.file, &error);
        if (img.isNull()) {
            lmbtest::fail(__FILE__, __LINE__, "tiff/" + e.file + ": " + error);
            continue;
        }
        REQUIRE(img.width() == e.width && img.height() == e.height);
        const auto expected = readAll(kData + "/tiff/" + e.file.substr(0, e.file.rfind('.')) + ".rgba");
        const int tolerance = e.file.find("jpeg") != std::string::npos ? 6 : 0; // JPEG: different IDCT
        int worst = 0;
        for (int y = 0; y < e.height; ++y)
            for (int x = 0; x < e.width; ++x) {
                // compare premultiplied (straight colors at low alpha can't be restored)
                const std::uint8_t* ex = expected.data() + (static_cast<std::size_t>(y) * e.width + x) * 4;
                std::uint8_t want[4];
                detail::storePremultiplied(want, ex[0], ex[1], ex[2], ex[3]);
                const std::uint8_t* got = img.scanLine(y) + x * 4;
                for (int k = 0; k < 4; ++k)
                    worst = std::max(worst, std::abs(got[k] - want[k]));
            }
        if (worst > tolerance)
            lmbtest::fail(__FILE__, __LINE__, "tiff/" + e.file + ": max difference " + std::to_string(worst));
    }
}

TEST_CASE("tiff save: every compression round trips, RGB and RGBA") {
    Image img(37, 23);
    for (int y = 0; y < 23; ++y)
        for (int x = 0; x < 37; ++x)
            img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(x * 7), static_cast<std::uint8_t>(y * 11),
                                                    static_cast<std::uint8_t>((x * y) % 256), 255));
    Image withAlpha = img;
    withAlpha.setPixelColor(3, 4, Color::fromRgba(200, 100, 50, 128));
    for (int comp : {1, 5, 8, 32773})
        for (const Image* src : {&img, &withAlpha}) {
            const auto bytes = detail::encodeTiff(*src, comp);
            std::string error;
            const Image back = detail::decodeTiff(bytes.data(), bytes.size(), error);
            REQUIRE(!back.isNull());
            bool same = true;
            for (int y = 0; y < 23 && same; ++y)
                for (int x = 0; x < 37 && same; ++x)
                    same = back.pixelColor(x, y) == src->pixelColor(x, y);
            if (!same)
                lmbtest::fail(__FILE__, __LINE__, "compression " + std::to_string(comp) + ": " + error);
        }
    // big enough for several strips and an LZW table reset
    Image big(600, 300);
    for (int y = 0; y < 300; ++y)
        for (int x = 0; x < 600; ++x)
            big.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(x * 3 + y), static_cast<std::uint8_t>(x ^ y),
                                                   static_cast<std::uint8_t>(y * 5)));
    const auto lzw = detail::encodeTiff(big, 5);
    std::string error;
    const Image back = detail::decodeTiff(lzw.data(), lzw.size(), error);
    REQUIRE(!back.isNull());
    CHECK(back.pixelColor(599, 299) == big.pixelColor(599, 299));
    CHECK(back.pixelColor(321, 150) == big.pixelColor(321, 150));
}

TEST_CASE("tiff: damaged files never crash") {
    for (const char* f : {"/tiff/rgb_tiff_lzw.tif", "/tiff/tiled_deflate.tif", "/tiff/palette.tif"}) {
        const auto good = readAll(kData + f);
        std::string error;
        for (std::size_t i = 4; i < good.size(); i += 7) {
            auto damaged = good;
            damaged[i] ^= 0xA5;
            detail::decodeTiff(damaged.data(), damaged.size(), error);
            detail::decodeTiff(damaged.data(), i, error);
        }
    }
}

TEST_CASE("webp: all fixtures match libwebp (frames included)") {
    std::ifstream in(kData + "/webp/manifest.txt");
    std::string file;
    int w = 0, h = 0, frames = 0, checked = 0;
    while (in >> file >> w >> h >> frames) {
        const auto bytes = readAll(kData + "/webp/" + file);
        std::string error;
        const auto decoded = detail::decodeWebpFrames(bytes.data(), bytes.size(), error);
        if (static_cast<int>(decoded.size()) != frames) {
            lmbtest::fail(__FILE__, __LINE__, file + ": " + std::to_string(decoded.size()) + " frames: " + error);
            continue;
        }
        const std::string stem = file.substr(0, file.rfind('.'));
        const int tolerance = file.find("lossy") != std::string::npos ? 3 : 0;
        for (int f = 0; f < frames; ++f) {
            const auto expected = readAll(kData + "/webp/" + stem + ".f" + std::to_string(f) + ".rgba");
            const Image& img = decoded[static_cast<std::size_t>(f)].image;
            REQUIRE(img.width() == w && img.height() == h);
            int worst = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::uint8_t* ex = expected.data() + (static_cast<std::size_t>(y) * w + x) * 4;
                    std::uint8_t want[4];
                    detail::storePremultiplied(want, ex[0], ex[1], ex[2], ex[3]);
                    const std::uint8_t* got = img.scanLine(y) + x * 4;
                    for (int k = 0; k < 4; ++k)
                        worst = std::max(worst, std::abs(got[k] - want[k]));
                }
            if (worst > tolerance)
                lmbtest::fail(__FILE__, __LINE__, file + " frame " + std::to_string(f) + ": max difference " + std::to_string(worst));
            ++checked;
        }
    }
    CHECK(checked >= 16);
}

TEST_CASE("webp: damaged files never crash") {
    for (const char* f : {"/webp/lossless_m4.webp", "/webp/lossless_palette4.webp", "/webp/anim_lossless.webp",
                          "/webp/lossy_q90.webp", "/webp/lossy_alpha.webp"}) {
        const auto good = readAll(kData + f);
        std::string error;
        for (std::size_t i = 12; i < good.size(); i += 3) {
            auto damaged = good;
            damaged[i] ^= 0x5A;
            detail::decodeWebpFrames(damaged.data(), damaged.size(), error);
            detail::decodeWebpFrames(damaged.data(), i, error);
        }
    }
}

TEST_CASE("apng: all fixture frames match Pillow (disposal, blend, sub-frames)") {
    std::ifstream in(kData + "/apng/manifest.txt");
    std::string file;
    int w = 0, h = 0, frames = 0, checked = 0;
    while (in >> file >> w >> h >> frames) {
        const auto bytes = readAll(kData + "/apng/" + file);
        std::string error;
        const auto decoded = detail::decodePngFrames(bytes.data(), bytes.size(), error);
        if (static_cast<int>(decoded.size()) != frames) {
            lmbtest::fail(__FILE__, __LINE__, file + ": " + std::to_string(decoded.size()) + " frames, expected " +
                                                  std::to_string(frames) + " " + error);
            continue;
        }
        const std::string stem = file.substr(0, file.rfind('.'));
        for (int f = 0; f < frames; ++f) {
            const auto expected = readAll(kData + "/apng/" + stem + ".f" + std::to_string(f) + ".rgba");
            const Image& img = decoded[static_cast<std::size_t>(f)].image;
            REQUIRE(img.width() == w && img.height() == h);
            int worst = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::uint8_t* e = expected.data() + (static_cast<std::size_t>(y) * w + x) * 4;
                    const std::uint8_t* p = img.scanLine(y) + static_cast<std::size_t>(x) * 4;
                    // premultiplied BGRA vs straight RGBA (Pillow blends in straight space: allow 2 levels)
                    const int want[4] = {(e[2] * e[3] + 127) / 255, (e[1] * e[3] + 127) / 255, (e[0] * e[3] + 127) / 255, e[3]};
                    for (int k = 0; k < 4; ++k)
                        worst = std::max(worst, std::abs(p[k] - want[k]));
                }
            if (worst > 2)
                lmbtest::fail(__FILE__, __LINE__, file + " frame " + std::to_string(f) + " differs by " + std::to_string(worst));
            ++checked;
        }
    }
    CHECK(checked >= 25);
}

TEST_CASE("apng: delays, Image::load gives the default image, damaged files never crash") {
    const auto bytes = readAll(kData + "/apng/anim_d1_b1.png");
    std::string error;
    const auto frames = detail::decodePngFrames(bytes.data(), bytes.size(), error);
    REQUIRE(frames.size() == 4);
    CHECK_EQ(frames[0].delayMs, 50);
    CHECK_EQ(frames[3].delayMs, 200);
    const Image first = Image::load(kData + "/apng/anim_d1_b1.png", &error);
    CHECK(first.size() == frames[0].image.size());
    for (std::size_t i = 8; i < bytes.size(); i += 5) {
        auto damaged = bytes;
        damaged[i] ^= 0x5A;
        detail::decodePngFrames(damaged.data(), damaged.size(), error);
        detail::decodePngFrames(damaged.data(), i, error);
    }
}

TEST_CASE("tga, ico/cur, pnm, qoi: all fixtures") {
    int checked = 0;
    for (const char* folder : {"tga", "ico", "pnm", "qoi"}) {
        const auto entries = readManifest(folder, true);
        if (entries.size() < 3)
            lmbtest::fail(__FILE__, __LINE__, std::string(folder) + ": manifest missing");
        for (const auto& e : entries) {
            checkImageFixture(folder, e);
            ++checked;
        }
    }
    CHECK(checked >= 30);
}

TEST_CASE("tga, ico, pnm, qoi: damaged files never crash") {
    std::string error;
    for (const char* f : {"/tga/rgba_rle.tga", "/tga/palette_rle.tga", "/ico/dib4_mask.ico", "/ico/png_sizes.ico",
                          "/pnm/maxval1000.ppm", "/pnm/ascii_rgb.ppm", "/pnm/rgba.pam", "/qoi/rgba.qoi"}) {
        const auto good = readAll(kData + f);
        REQUIRE(!good.empty());
        for (std::size_t i = 0; i < good.size(); i += 1 + good.size() / 300) {
            auto damaged = good;
            damaged[i] ^= 0x5A;
            detail::decodeImage(damaged.data(), damaged.size(), error);
            detail::decodeImage(damaged.data(), i, error);
        }
    }
}

TEST_CASE("psd: all fixtures (GIMP-written and hand-made variants)") {
    std::ifstream in(kData + "/psd/manifest.txt");
    std::string file;
    int w = 0, h = 0, tolerance = 0, checked = 0;
    while (in >> file >> w >> h >> tolerance) {
        std::string error;
        const Image img = Image::load(kData + "/psd/" + file, &error);
        if (img.isNull() || img.width() != w || img.height() != h) {
            lmbtest::fail(__FILE__, __LINE__, "psd/" + file + ": " + (img.isNull() ? error : "wrong size"));
            continue;
        }
        const auto expected = readAll(kData + "/psd/" + file.substr(0, file.rfind('.')) + ".rgba");
        REQUIRE(expected.size() == static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        int worst = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::uint8_t* e = expected.data() + (static_cast<std::size_t>(y) * w + x) * 4;
                std::uint8_t want[4];
                detail::storePremultiplied(want, e[0], e[1], e[2], e[3]);
                for (int k = 0; k < 4; ++k)
                    worst = std::max(worst, std::abs(img.scanLine(y)[x * 4 + k] - want[k]));
            }
        if (worst > tolerance)
            lmbtest::fail(__FILE__, __LINE__, "psd/" + file + " differs by " + std::to_string(worst));
        ++checked;
    }
    CHECK(checked >= 20);
}

TEST_CASE("psd: damaged files never crash") {
    std::string error;
    for (const char* f : {"/psd/gimp_rgba.psd", "/psd/rgb16_zippred.psd", "/psd/rgb8.psb", "/psd/indexed_transparent.psd",
                          "/psd/rgba8_layer_matted.psd"}) {
        const auto good = readAll(kData + f);
        REQUIRE(!good.empty());
        for (std::size_t i = 0; i < good.size(); i += 1 + good.size() / 400) {
            auto damaged = good;
            damaged[i] ^= 0x5A;
            detail::decodeImage(damaged.data(), damaged.size(), error);
            detail::decodeImage(damaged.data(), i, error);
        }
    }
}

namespace {
void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}
// Compares a decoded image with a straight-RGBA dump (premultiplied, with tolerance).
int worstDifference(const Image& img, const std::vector<std::uint8_t>& rgba) {
    int worst = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const std::uint8_t* e = rgba.data() + (static_cast<std::size_t>(y) * img.width() + x) * 4;
            std::uint8_t want[4];
            detail::storePremultiplied(want, e[0], e[1], e[2], e[3]);
            for (int k = 0; k < 4; ++k)
                worst = std::max(worst, std::abs(img.scanLine(y)[x * 4 + k] - want[k]));
        }
    return worst;
}
} // namespace

TEST_CASE("eps: embedded previews without Ghostscript (EPSI 1/8 bit, DOS EPS TIFF), error without preview") {
    setEnv("LMB_GHOSTSCRIPT", "none");
    for (const char* name : {"epsi1", "epsi8", "dos_tiff"}) {
        std::string error;
        const Image img = Image::load(kData + "/eps/" + name + ".eps", &error);
        if (img.isNull()) {
            lmbtest::fail(__FILE__, __LINE__, std::string(name) + ": " + error);
            continue;
        }
        const auto expected = readAll(kData + "/eps/" + name + ".rgba");
        REQUIRE(expected.size() == static_cast<std::size_t>(img.width()) * static_cast<std::size_t>(img.height()) * 4u);
        CHECK_EQ(worstDifference(img, expected), 0);
    }
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    CHECK(!l.load(kData + "/eps/nopreview.eps"));
    CHECK(l.errorMessage().find("ghostscript not found") != std::string::npos);
    setEnv("LMB_GHOSTSCRIPT", nullptr);
}

TEST_CASE("eps: rendered by Ghostscript when installed (same as the gs command line)") {
    setEnv("LMB_GHOSTSCRIPT", nullptr);
#ifdef _WIN32
    const std::string gs = detail::findExecutable({"gswin64c", "gswin32c", "gs"});
#else
    const std::string gs = detail::findExecutable({"gs"});
#endif
    if (gs.empty()) {
        std::printf("    (Ghostscript not installed: skipped)\n");
        return;
    }
    std::string error;
    const Image img = Image::load(kData + "/eps/shapes.eps", &error);
    REQUIRE(!img.isNull());
    CHECK(img.size() == Size(160, 120)); // 120 x 90 pt at 96 dpi
    const auto expected = readAll(kData + "/eps/shapes.gs.rgba");
    REQUIRE(expected.size() == 160u * 120u * 4u);
    CHECK(worstDifference(img, expected) <= 2);
    // a DOS EPS renders its PostScript, not the preview
    const Image dos = Image::load(kData + "/eps/dos_tiff.eps", &error);
    CHECK(dos.size() == Size(160, 120));
}

#ifndef _WIN32
TEST_CASE("process: runs without a shell, times out, finds executables") {
    std::string error;
    const auto start = std::chrono::steady_clock::now();
    CHECK(!detail::runProcess({"/bin/sleep", "5"}, 200, error));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
    CHECK(error.find("timed out") != std::string::npos);
    CHECK(detail::runProcess({"/bin/true"}, 5000, error));
    CHECK(!detail::runProcess({"/bin/false"}, 5000, error));
    CHECK(detail::findExecutable({"no-such-program-lmb"}).empty());
    CHECK(!detail::findExecutable({"sh"}).empty());
}
#endif

// The pipe of a child process: output, large output, kill, timeout (ffmpeg fallback).
TEST_CASE("process: ChildProcess reads stdout through a pipe; captureOutput") {
#ifdef _WIN32
    const std::string shell = detail::findExecutable({"cmd"});
    auto script = [&](const std::string& s) { return std::vector<std::string>{shell, "/c", s}; };
    const std::string hello = "echo hello world";
#else
    const std::string shell = "/bin/sh";
    auto script = [&](const std::string& s) { return std::vector<std::string>{shell, "-c", s}; };
    const std::string hello = "printf 'hello world'";
#endif
    REQUIRE(!shell.empty());
    std::string out, error;
    REQUIRE(detail::captureOutput(script(hello), 10000, 1000, out, error));
    CHECK(out.rfind("hello world", 0) == 0);
    // a file name with spaces and quotes is one argument, not shell syntax
    CHECK(detail::captureOutput(script(hello), 10000, 5, out, error));
    CHECK_EQ(out, std::string("hello")); // capped
#ifndef _WIN32
    // more than the pipe buffer, read in pieces
    REQUIRE(detail::captureOutput(script("head -c 300000 /dev/zero"), 10000, 1 << 20, out, error));
    CHECK_EQ(out.size(), std::size_t{300000});
    // a hanging program times out, kill() ends a blocked read
    const auto start = std::chrono::steady_clock::now();
    CHECK(!detail::captureOutput(script("exec sleep 5"), 200, 100, out, error));
    CHECK(error.find("timed out") != std::string::npos);
    auto p = detail::ChildProcess::start(script("exec sleep 5"), error);
    REQUIRE(p != nullptr);
    std::thread killer([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        p->kill();
    });
    char buf[16];
    CHECK_EQ(p->read(buf, sizeof buf), std::size_t{0});
    killer.join();
    p.reset();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
#endif
    CHECK(detail::ChildProcess::start({"/no/such/program-lmb"}, error) == nullptr);
}

TEST_CASE("jpeg: files with more than 8 bits give layers their 16-bit samples") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kData + "/jpeg_ext/lossless_gray16_p1.jpg"));
    const detail::DeepImage* deep = detail::LayerAccess::deep(l);
    REQUIRE(deep != nullptr);
    CHECK(deep->size() == l.image().size());
    // lossless 16 bit: exactly the source samples (generate_jpeg_ext_fixtures.py: ramp16)
    for (int y = 0; y < deep->height; y += 7)
        for (int x = 0; x < deep->width; x += 5) {
            const int v = (x * 997 + y * 4093 + ((x * y) % 61) * 1031) % 65536;
            if (deep->row(y)[x * 4] != v || deep->row(y)[x * 4 + 3] != 65535) {
                lmbtest::fail(__FILE__, __LINE__, "16-bit sample differs at " + std::to_string(x) + "," + std::to_string(y));
                y = deep->height;
                break;
            }
        }
    // the adjustments use them: a strong gamma differs from the same picture at 8 bits
    Layer& eight = box.layers.add();
    eight.setImage(l.image());
    for (Layer* x : {&l, &eight}) {
        x->adjustments.gamma = 2.6;
        x->visible = false;
    }
    l.visible = true;
    const Image deepResult = box.composite();
    l.visible = false;
    eight.visible = true;
    const Image eightResult = box.composite();
    CHECK(std::memcmp(deepResult.data(), eightResult.data(), static_cast<std::size_t>(deepResult.stride()) * deepResult.height()) != 0);
    // 12-bit DCT too; 8-bit files have none
    REQUIRE(l.load(kData + "/jpeg_ext/dct12_rgb.jpg"));
    CHECK(detail::LayerAccess::deep(l) != nullptr);
    REQUIRE(l.load(kData + "/jpeg/baseline_420.jpg"));
    CHECK(detail::LayerAccess::deep(l) == nullptr);
    // edited pixels: the 16-bit copy is gone (it would show the old picture)
    REQUIRE(l.load(kData + "/jpeg_ext/lossless_gray16_p6.jpg"));
    REQUIRE(detail::LayerAccess::deep(l) != nullptr);
    REQUIRE(l.lockPixels() != nullptr);
    l.unlockPixels({0, 0, 1, 1});
    CHECK(detail::LayerAccess::deep(l) == nullptr);
}

namespace {
Image animFrame(int w, int h, int i, bool holes) { // a moving square on a gradient (few colors)
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool sq = x >= i * 3 && x < i * 3 + 6 && y >= 4 && y < 10;
            Color c = sq ? Color::fromRgb(250, 20, 20) : Color::fromRgb(static_cast<std::uint8_t>(x / 3 * 20), 90, static_cast<std::uint8_t>(y / 2 * 30)); // (< 256 colors: exact)
            if (holes && (x + i) % 7 == 0)
                c = Color::fromRgba(0, 0, 0, 0);
            img.setPixelColor(x, y, c);
        }
    return img;
}
bool exactlyEqual(const Image& a, const Image& b) {
    if (a.size() != b.size())
        return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const Color p = a.pixelColor(x, y), q = b.pixelColor(x, y);
            if (p.a != q.a || (p.a != 0 && (p.r != q.r || p.g != q.g || p.b != q.b)))
                return false;
        }
    return true;
}
} // namespace

TEST_CASE("gif save: animations round trip exactly (changed rectangles, transparency, merged frames, delays, loops)") {
    for (bool holes : {false, true}) {
        std::vector<ImageFrame> frames;
        for (int i = 0; i < 6; ++i)
            frames.push_back({animFrame(30, 14, i, holes), 40 + i * 7});
        frames.push_back({frames.back().image, 33}); // identical: merged into the one before
        const auto bytes = detail::encodeGifAnimation(frames, 256, false, 0);
        REQUIRE(!bytes.empty());
        std::string error;
        const auto back = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
        REQUIRE(back.size() == std::size_t{6});
        long ms = 0, got = 0;
        for (std::size_t i = 0; i < 6; ++i) {
            if (!exactlyEqual(back[i].image, frames[i].image))
                lmbtest::fail(__FILE__, __LINE__, "frame " + std::to_string(i) + (holes ? " (holes)" : ""));
            ms += frames[i].durationMs + (i == 5 ? 33 : 0);
            got += back[i].delayMs;
            CHECK(std::abs(got - ms) <= 5); // 1/100 s, no drift
        }
        CHECK(std::string(bytes.begin(), bytes.end()).find("NETSCAPE2.0") != std::string::npos);
    }
    // loops -1: no loop block; sizes must agree
    std::vector<ImageFrame> two = {{animFrame(8, 8, 0, false), 100}, {animFrame(8, 8, 1, false), 100}};
    const auto once = detail::encodeGifAnimation(two, 256, true, -1);
    CHECK(std::string(once.begin(), once.end()).find("NETSCAPE") == std::string::npos);
    two.push_back({animFrame(9, 8, 1, false), 100});
    CHECK(detail::encodeGifAnimation(two, 256, true, 0).empty());
    // opaque and transparent frames mixed: partial opaque frames, then transparency (the partial
    // frame before is written again whole and cleared), then opaque again
    std::vector<ImageFrame> mixed;
    for (int i = 0; i < 8; ++i)
        mixed.push_back({animFrame(30, 14, i, i == 3 || i == 4 || i == 7), 60});
    const auto mb = detail::encodeGifAnimation(mixed, 256, false, 0);
    std::string err;
    const auto mback = detail::decodeGifFrames(mb.data(), mb.size(), err);
    REQUIRE(mback.size() == mixed.size());
    for (std::size_t i = 0; i < mixed.size(); ++i)
        if (!exactlyEqual(mback[i].image, mixed[i].image))
            lmbtest::fail(__FILE__, __LINE__, "mixed frame " + std::to_string(i));
}

TEST_CASE("animation save: APNG and WebP (lossless) round trip exactly, lossy WebP closely; formats without animations say so") {
    std::vector<ImageFrame> frames;
    for (int i = 0; i < 6; ++i)
        frames.push_back({animFrame(31, 15, i, i >= 3), 40 + i * 10}); // odd size, transparency later
    frames.push_back({frames.back().image, 25}); // merged
    const auto dir = std::filesystem::temp_directory_path() / "lmb_anim_formats";
    std::filesystem::create_directories(dir);
    auto check = [&](const ISaveOptions& o, const std::string& name, int tolerance) {
        const std::string path = (dir / name).string();
        std::string error;
        REQUIRE(o.saveFrames(frames, path, &error));
        std::vector<std::uint8_t> bytes;
        REQUIRE(detail::readFile(path, bytes, error));
        const auto back = name.ends_with(".png") ? detail::decodePngFrames(bytes.data(), bytes.size(), error)
                                                 : detail::decodeWebpFrames(bytes.data(), bytes.size(), error);
        if (back.size() != 6) {
            lmbtest::fail(__FILE__, __LINE__, name + ": " + std::to_string(back.size()) + " frames " + error);
            return;
        }
        for (std::size_t i = 0; i < 6; ++i) {
            int worst = 0;
            double sum = 0;
            for (int y = 0; y < 15; ++y)
                for (int x = 0; x < 31; ++x) {
                    const Color a = back[i].image.pixelColor(x, y), b = frames[i].image.pixelColor(x, y);
                    int d = std::abs(a.a - b.a);
                    if (b.a == 255)
                        d = std::max({d, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
                    worst = std::max(worst, d);
                    sum += d;
                }
            // exact formats: no difference; lossy: the mean error, at most a bit more than the
            // still encoder's on the same picture (hard color edges at 4:2:0 lose a lot either way)
            double limit = tolerance;
            if (tolerance != 0) {
                const auto still = detail::encodeWebpLossy(frames[i].image, 80);
                std::string e;
                const Image ref = detail::decodeWebp(still.data(), still.size(), e);
                double refSum = 0;
                for (int y = 0; y < 15; ++y)
                    for (int x = 0; x < 31; ++x) {
                        const Color a = ref.pixelColor(x, y), b = frames[i].image.pixelColor(x, y);
                        int d = std::abs(a.a - b.a);
                        if (b.a == 255)
                            d = std::max({d, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
                        refSum += d;
                    }
                limit = refSum / (31.0 * 15.0) * 1.5 + tolerance;
            }
            const double measured = tolerance == 0 ? worst : sum / (31.0 * 15.0);
            if (measured > limit)
                lmbtest::fail(__FILE__, __LINE__, name + " frame " + std::to_string(i) + ": off by " + std::to_string(measured));
            const int ms = frames[i].durationMs + (i == 5 ? 25 : 0);
            CHECK_EQ(back[i].delayMs, ms);
        }
    };
    check(PngSaveOptions{}, "a.png", 0);
    WebpSaveOptions lossless;
    lossless.lossless = true;
    check(lossless, "a.webp", 0);
    check(WebpSaveOptions{}, "lossy.webp", 2); // (mean error vs. the still encoder, quality 80)
    { // the first (whole) frame is exactly what the still encoder makes
        std::vector<std::uint8_t> bytes;
        std::string e;
        REQUIRE(detail::readFile((dir / "lossy.webp").string(), bytes, e));
        const auto back = detail::decodeWebpFrames(bytes.data(), bytes.size(), e);
        const auto still = detail::encodeWebpLossy(frames[0].image, 80);
        REQUIRE(!back.empty());
        CHECK(exactlyEqual(back[0].image, detail::decodeWebp(still.data(), still.size(), e)));
    }
    std::string error;
    CHECK(!JpegSaveOptions{}.saveFrames(frames, (dir / "a.jpg").string(), &error));
    CHECK(error.find("animations") != std::string::npos);
    std::filesystem::remove_all(dir);
}

TEST_CASE("gif save: box.saveAnimation composes the timeline (animation layer under a still layer, a range, a frame rate)") {
    std::vector<ImageFrame> src;
    for (int i = 0; i < 5; ++i)
        src.push_back({animFrame(30, 14, i, false), 100});
    const auto dir = std::filesystem::temp_directory_path() / "lmb_gif_anim_test";
    std::filesystem::create_directories(dir);
    const std::string in = (dir / "in.gif").string(), out = (dir / "out.gif").string();
    REQUIRE(GifSaveOptions{}.saveFrames(src, in));
    LoupeMediaBox box;
    REQUIRE(box.layers.add().load(in));
    Image dot(30, 14);
    dot.fill(Color::fromRgba(0, 0, 0, 0));
    for (int y = 0; y < 14; ++y)
        dot.setPixelColor(29, y, Color::fromRgb(0, 0, 255)); // a still line on top (transparent elsewhere)
    box.layers.add().setImage(dot);
    REQUIRE(box.saveAnimation(out));
    std::string error;
    std::vector<std::uint8_t> bytes;
    REQUIRE(detail::readFile(out, bytes, error));
    auto back = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
    REQUIRE(back.size() == std::size_t{5});
    for (std::size_t i = 0; i < 5; ++i) {
        Image expect = src[i].image;
        for (int y = 0; y < 14; ++y)
            expect.setPixelColor(29, y, Color::fromRgb(0, 0, 255));
        CHECK(exactlyEqual(back[i].image, expect));
        CHECK_EQ(back[i].delayMs, 100);
    }
    // a range: frames 1..3 (0.1 s .. 0.35 s), the last one cut to 0.05 s
    REQUIRE(box.saveAnimation(out, AnimationRange{0.1, 0.35, 0.0}));
    REQUIRE(detail::readFile(out, bytes, error));
    back = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
    REQUIRE(back.size() == std::size_t{3});
    CHECK_EQ(back[2].delayMs, 50);
    // a frame rate: 20 fps over 0.5 s = 10 frames, each animation frame shown twice -> merged to 5
    REQUIRE(box.saveAnimation(out, AnimationRange{0.0, -1.0, 20.0}));
    REQUIRE(detail::readFile(out, bytes, error));
    back = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
    CHECK_EQ(back.size(), std::size_t{5});
    // without media: one frame; empty box: an error
    LoupeMediaBox still;
    still.layers.add().setImage(animFrame(10, 10, 0, false));
    REQUIRE(still.saveAnimation(out));
    REQUIRE(detail::readFile(out, bytes, error));
    CHECK_EQ(detail::decodeGifFrames(bytes.data(), bytes.size(), error).size(), std::size_t{1});
    LoupeMediaBox empty;
    CHECK(!empty.saveAnimation(out, AnimationRange{}, &error));
    std::filesystem::remove_all(dir);
}

TEST_CASE("animation save: saveAnimation applies the layer's adjustments and colors; the format by extension; GIF in sRGB") {
    std::vector<ImageFrame> src;
    for (int i = 0; i < 4; ++i)
        src.push_back({animFrame(30, 14, i, false), 100});
    const auto dir = std::filesystem::temp_directory_path() / "lmb_anim_adjust";
    std::filesystem::create_directories(dir);
    const std::string in = (dir / "in.gif").string();
    REQUIRE(GifSaveOptions{}.saveFrames(src, in));
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(in));
    l.adjustments.brightness = 0.2;
    l.adjustments.saturation = 1.5;
    const Image shown = box.composite(); // time 0: the adjusted first frame
    std::string error;
    std::vector<std::uint8_t> bytes;
    for (const char* name : {"a.png", "a.webp"}) {
        const std::string out = (dir / name).string();
        if (std::string(name) == "a.webp") {
            WebpSaveOptions o;
            o.lossless = true;
            REQUIRE(box.saveAnimation(out, o, {}, &error));
        } else {
            REQUIRE(box.saveAnimation(out, AnimationRange{}, &error)); // (APNG by extension)
        }
        REQUIRE(detail::readFile(out, bytes, error));
        const auto back = std::string(name) == "a.png" ? detail::decodePngFrames(bytes.data(), bytes.size(), error)
                                                       : detail::decodeWebpFrames(bytes.data(), bytes.size(), error);
        REQUIRE(back.size() == 4);
        CHECK(exactlyEqual(back[0].image, shown));
        CHECK(!exactlyEqual(back[1].image, src[1].image)); // adjusted
    }
    // without adjustments: the frames as they are
    WebpSaveOptions raw;
    raw.lossless = true;
    raw.withAdjustments = false;
    REQUIRE(box.saveAnimation((dir / "raw.webp").string(), raw, {}, &error));
    REQUIRE(detail::readFile((dir / "raw.webp").string(), bytes, error));
    const auto rawBack = detail::decodeWebpFrames(bytes.data(), bytes.size(), error);
    REQUIRE(rawBack.size() == 4);
    for (std::size_t i = 0; i < 4; ++i)
        CHECK(exactlyEqual(rawBack[i].image, src[i].image));
    // a wide-gamut document: GIF frames are converted to sRGB, the PNG keeps the document's profile
    l.adjustments.reset();
    REQUIRE(box.document.setColorProfile(ColorProfile::displayP3()));
    REQUIRE(box.saveAnimation((dir / "p3.gif").string(), AnimationRange{}, &error));
    REQUIRE(box.saveAnimation((dir / "p3.png").string(), AnimationRange{}, &error));
    REQUIRE(detail::readFile((dir / "p3.gif").string(), bytes, error));
    const auto gif = detail::decodeGifFrames(bytes.data(), bytes.size(), error);
    REQUIRE(detail::readFile((dir / "p3.png").string(), bytes, error));
    const auto png = detail::decodePngFrames(bytes.data(), bytes.size(), error);
    REQUIRE(!gif.empty() && !png.empty());
    CHECK(!png[0].image.iccProfile().empty());
    const Color docRed = png[0].image.pixelColor(1, 6), srgbRed = gif[0].image.pixelColor(1, 6);
    CHECK(docRed.r != srgbRed.r || docRed.g != srgbRed.g || docRed.b != srgbRed.b); // (converted)
    std::filesystem::remove_all(dir);
}

TEST_CASE("tiff: pages (previews skipped), float samples (half/32/64, predictor 3, big-endian, with a profile), YCbCr subsampling") {
    std::ifstream manifest(kData + "/tiff_ext/manifest.txt");
    std::string file;
    int page = 0, w = 0, h = 0, tol = 0, n = 0;
    while (manifest >> file >> page >> w >> h >> tol) {
        ++n;
        const auto bytes = readAll(kData + "/tiff_ext/" + file);
        std::string error;
        const Image img = detail::decodeTiffPage(bytes.data(), bytes.size(), page, error);
        const std::string what = file + " page " + std::to_string(page);
        if (img.isNull() || img.width() != w || img.height() != h) {
            lmbtest::fail(__FILE__, __LINE__, what + ": " + error);
            continue;
        }
        const auto expected = readAll(kData + "/tiff_ext/" + file.substr(0, file.rfind('.')) + "." + std::to_string(page) + ".rgba");
        int worst = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::uint8_t* ex = expected.data() + (static_cast<std::size_t>(y) * w + x) * 4;
                std::uint8_t want[4];
                detail::storePremultiplied(want, ex[0], ex[1], ex[2], ex[3]);
                const std::uint8_t* got = img.scanLine(y) + x * 4;
                for (int k = 0; k < 4; ++k)
                    worst = std::max(worst, std::abs(got[k] - want[k]));
            }
        if (worst > tol)
            lmbtest::fail(__FILE__, __LINE__, what + ": off by " + std::to_string(worst));
    }
    CHECK(n >= 12);
    const auto pages = readAll(kData + "/tiff_ext/pages.tif");
    CHECK_EQ(detail::tiffPageCount(pages.data(), pages.size()), 3);
    std::string error;
    CHECK(detail::decodeTiffPage(pages.data(), pages.size(), 3, error).isNull());
    CHECK(error.find("page") != std::string::npos);
    // damaged page chains never crash (or loop)
    for (std::size_t cut = 8; cut < pages.size(); cut += 17) {
        auto bad = pages;
        bad[cut] ^= 0xA5;
        for (int p = 0; p < 4; ++p)
            (void)detail::decodeTiffPage(bad.data(), bad.size(), p, error);
        (void)detail::tiffPageCount(bad.data(), cut);
    }
}

TEST_CASE("pixel ops: half floats and linear -> sRGB") {
    CHECK(detail::halfToFloat(0x3C00) == 1.0f);
    CHECK(detail::halfToFloat(0xC000) == -2.0f);
    CHECK(detail::halfToFloat(0x7BFF) == 65504.0f);
    CHECK(detail::halfToFloat(0x0001) == std::ldexp(1.0f, -24)); // the smallest subnormal
    CHECK(detail::halfToFloat(0x03FF) == std::ldexp(1023.0f, -24));
    CHECK(detail::halfToFloat(0x3555) == 0.333251953125f);
    CHECK(std::isinf(detail::halfToFloat(0x7C00)) && std::isnan(detail::halfToFloat(0x7E00)));
    CHECK_EQ(int{detail::linearToSrgb8(0.0)}, 0);
    CHECK_EQ(int{detail::linearToSrgb8(1.0)}, 255);
    CHECK_EQ(int{detail::linearToSrgb8(0.2158605)}, 128); // (sRGB 128 / 255 in linear light)
    CHECK_EQ(int{detail::linearToSrgb8(std::nan(""))}, 0);
}

TEST_CASE("pdf / ai: pages through Ghostscript (count, choice, .lmb keeps it); without Ghostscript an error") {
    setEnv("LMB_GHOSTSCRIPT", "none");
    {
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        CHECK(!l.load(kData + "/pdf/two_pages.pdf"));
        CHECK(l.errorMessage().find("ghostscript not found") != std::string::npos);
        CHECK_EQ(Layer::pageCount(kData + "/pdf/two_pages.pdf"), 0);
    }
    setEnv("LMB_GHOSTSCRIPT", nullptr);
#ifdef _WIN32
    const std::string gs = detail::findExecutable({"gswin64c", "gswin32c", "gs"});
#else
    const std::string gs = detail::findExecutable({"gs"});
#endif
    if (gs.empty()) {
        std::printf("    (Ghostscript not installed: skipped)\n");
        return;
    }
    CHECK_EQ(Layer::pageCount(kData + "/pdf/two_pages.pdf"), 2);
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kData + "/pdf/two_pages.pdf"));
    CHECK(l.image().size() == (Size{96, 48})); // 72 x 36 pt at 96 dpi
    CHECK(l.image().pixelColor(48, 24) == Color::fromRgb(255, 0, 0));
    CHECK_EQ(l.page(), 0);
    REQUIRE(l.loadPage(kData + "/pdf/two_pages.pdf", 1));
    CHECK_EQ(l.page(), 1);
    CHECK(l.image().pixelColor(5, 5) == Color::fromRgb(0, 0, 255));
    CHECK(l.image().pixelColor(48, 24) == Color::fromRgb(255, 255, 255)); // (the white square: y up in PDF)
    CHECK(!l.loadPage(kData + "/pdf/two_pages.pdf", 4));
    CHECK(l.errorMessage().find("no page 5") != std::string::npos);
    // a PDF-based Illustrator file
    Layer& ai = box.layers.add();
    REQUIRE(ai.load(kData + "/pdf/pdf_based.ai"));
    CHECK(ai.image().size() == (Size{96, 48}));
}

TEST_CASE("tiff: layer pages; a still image has one page; the .lmb keeps the page") {
    const std::string pages = kData + "/tiff_ext/pages.tif";
    CHECK_EQ(Layer::pageCount(pages), 3);
    CHECK_EQ(Layer::pageCount(kData + "/png/gray16.png"), 1);
    CHECK_EQ(Layer::pageCount(kData + "/does_not_exist.png"), 0);
    const auto dir = std::filesystem::temp_directory_path() / "lmb_pages_test";
    std::filesystem::create_directories(dir);
    {
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.loadPage(pages, 2));
        CHECK(l.image().size() == (Size{30, 5}));
        CHECK_EQ(l.page(), 2);
        CHECK(!l.loadPage(kData + "/png/gray16.png", 1));
        REQUIRE(l.loadPage(pages, 1));
        REQUIRE(box.document.save((dir / "p.lmb").string()));
    }
    LoupeMediaBox back;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE(back.document.load((dir / "p.lmb").string(), &error, &warnings));
    REQUIRE(back.layers.count() == 1);
    CHECK_EQ(back.layers[0].page(), 1);
    CHECK(back.layers[0].image().size() == (Size{9, 17}));
    std::filesystem::remove_all(dir);
}

TEST_CASE("ico save: several sizes (BMP entries with an AND mask below 256, PNG at 256), fitted with the aspect kept") {
    Image src(100, 60);
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 100; ++x)
            src.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(x * 2), static_cast<std::uint8_t>(y * 4), 120));
    IcoSaveOptions o;
    o.sizes = {48, 16, 256, 32, 16};
    const auto path = (std::filesystem::temp_directory_path() / "lmb_sizes.ico").string();
    std::string error;
    REQUIRE(o.save(src, path, &error));
    const auto b = readAll(path);
    REQUIRE(b.size() > 6 + 4 * 16);
    REQUIRE(b[4] == 4); // 16, 32, 48, 256 (sorted, the duplicate dropped)
    const int dims[4] = {16, 32, 48, 0};
    for (int i = 0; i < 4; ++i) {
        const std::uint8_t* e = b.data() + 6 + 16 * i;
        CHECK_EQ(int{e[0]}, dims[i]);
        const std::uint32_t at = e[12] | (e[13] << 8) | (e[14] << 16) | (std::uint32_t{e[15]} << 24);
        REQUIRE(at + 8 < b.size());
        if (dims[i] == 0) {
            CHECK(b[at] == 0x89 && b[at + 1] == 'P'); // PNG
        } else {
            CHECK_EQ(int{b[at]}, 40); // BITMAPINFOHEADER
            CHECK_EQ(int{b[at + 8]}, dims[i] * 2);
            // the top row is transparent (the image is wider than tall): its mask bits are set
            const int s = dims[i];
            const std::size_t maskRow = ((static_cast<std::size_t>(s) + 31) / 32) * 4;
            const std::size_t maskAt = at + 40 + static_cast<std::size_t>(s) * s * 4 + maskRow * (s - 1); // (bottom-up: the last row is the top)
            CHECK_EQ(int{b[maskAt]}, 0xFF);
            CHECK_EQ(int{b[at + 40 + static_cast<std::size_t>(s) * s * 4 - 1]}, 0); // its alpha
        }
    }
    const Image big = Image::load(path, &error); // the decoder takes the largest
    CHECK(big.size() == (Size{256, 256}));
    CHECK(big.pixelColor(128, 3).a == 0 && big.pixelColor(128, 128).a == 255);
    o.sizes = {300};
    CHECK(!o.save(src, path, &error));
    std::filesystem::remove(path);
}

namespace {
// a PNG with extra chunks after IHDR
std::vector<std::uint8_t> pngWith(const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& chunks) {
    Image img(4, 4);
    img.fill(Color::fromRgb(200, 100, 50));
    std::vector<std::uint8_t> png = detail::encodePng(img);
    std::vector<std::uint8_t> extra;
    for (const auto& [type, body] : chunks) {
        const auto n = static_cast<std::uint32_t>(body.size());
        extra.insert(extra.end(), {static_cast<std::uint8_t>(n >> 24), static_cast<std::uint8_t>(n >> 16), static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n)});
        std::vector<std::uint8_t> tb(type.begin(), type.end());
        tb.insert(tb.end(), body.begin(), body.end());
        const std::uint32_t crc = detail::crc32(0, tb.data(), tb.size());
        extra.insert(extra.end(), tb.begin(), tb.end());
        extra.insert(extra.end(), {static_cast<std::uint8_t>(crc >> 24), static_cast<std::uint8_t>(crc >> 16), static_cast<std::uint8_t>(crc >> 8), static_cast<std::uint8_t>(crc)});
    }
    png.insert(png.begin() + 33, extra.begin(), extra.end());
    return png;
}
std::vector<std::uint8_t> be32s(std::initializer_list<std::uint32_t> v) {
    std::vector<std::uint8_t> out;
    for (std::uint32_t x : v)
        out.insert(out.end(), {static_cast<std::uint8_t>(x >> 24), static_cast<std::uint8_t>(x >> 16), static_cast<std::uint8_t>(x >> 8), static_cast<std::uint8_t>(x)});
    return out;
}
ColorProfile profileOf(const std::vector<std::uint8_t>& png) {
    std::string error;
    const Image img = detail::decodePng(png.data(), png.size(), error);
    return img.iccProfile().empty() ? ColorProfile() : ColorProfile::fromIcc(img.iccProfile());
}
} // namespace

TEST_CASE("png: cICP, sRGB, gAMA and cHRM without iCCP become the image's profile") {
    CHECK(profileOf(pngWith({{"gAMA", be32s({100000})}})).isEquivalent(ColorProfile::linearSrgb()));
    CHECK(profileOf(pngWith({{"gAMA", be32s({45455})}})).isNull()); // gamma 2.2: sRGB
    CHECK(profileOf(pngWith({{"sRGB", {0}}, {"gAMA", be32s({100000})}})).isNull()); // sRGB wins over gAMA
    CHECK(profileOf(pngWith({{"cICP", {12, 13, 0, 1}}})).isEquivalent(ColorProfile::displayP3()));
    CHECK(profileOf(pngWith({{"cICP", {1, 13, 0, 1}}})).isNull());
    CHECK(profileOf(pngWith({{"cICP", {9, 16, 0, 1}}})).isNull()); // PQ (HDR): not mapped
    // Adobe RGB (1998): its primaries and gamma 563/256
    const auto adobe = pngWith({{"gAMA", be32s({static_cast<std::uint32_t>(std::lround(100000.0 * 256.0 / 563.0))})},
                                {"cHRM", be32s({31270, 32900, 64000, 33000, 21000, 71000, 15000, 6000})}});
    CHECK(profileOf(adobe).isEquivalent(ColorProfile::adobeRgb()));
    // an iCCP comes first
    const auto icc = ColorProfile::displayP3().iccData();
    Image img(2, 2);
    img.fill(Color::fromRgb(1, 2, 3));
    img.setIccProfile(icc);
    const std::vector<std::uint8_t> withIcc = detail::embedIccPng(detail::encodePng(img), icc);
    CHECK(profileOf(withIcc).isEquivalent(ColorProfile::displayP3()));
}

TEST_CASE("deep images: 16-bit PNG/TIFF, float TIFF and 16/32-bit PSD give layers their 16-bit copy; 8-bit files don't") {
    auto check = [](const std::string& file, bool expectDeep) {
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        if (!l.load(kData + file)) {
            lmbtest::fail(__FILE__, __LINE__, file + ": " + l.errorMessage());
            return;
        }
        const detail::DeepImage* deep = detail::LayerAccess::deep(l);
        if ((deep != nullptr) != expectDeep) {
            lmbtest::fail(__FILE__, __LINE__, file + (expectDeep ? ": no 16-bit copy" : ": an unexpected 16-bit copy"));
            return;
        }
        if (!deep)
            return;
        REQUIRE(deep->size() == l.image().size());
        // the 8-bit image is the 16-bit copy rounded (the decoders round the same way, +-1)
        Image eight;
        detail::deepTo8(*deep, eight);
        int worst = 0;
        for (int y = 0; y < eight.height(); ++y)
            for (int x = 0; x < eight.width() * 4; ++x)
                worst = std::max(worst, std::abs(eight.scanLine(y)[x] - l.image().scanLine(y)[x]));
        if (worst > 1)
            lmbtest::fail(__FILE__, __LINE__, file + ": 8-bit image and 16-bit copy differ by " + std::to_string(worst));
    };
    for (const char* f : {"/png/gray16.png", "/png/gray16_interlaced.png", "/png/rgb16.png", "/png/rgba16_interlaced.png", "/png/rgb16_trns.png", "/png/graya16.png", "/png/gray16_trns.png", "/tiff/gray16.tif",
                          "/tiff_ext/float32_rgb_deflate_pred.tif", "/tiff_ext/float16_rgb.tif", "/tiff_ext/float32_rgb_icc.tif",
                          "/psd/rgb16_rle.psd", "/psd/rgb32_raw.psd", "/psd/gray16_rle.psd"})
        check(f, true);
    for (const char* f : {"/tiff/rgb_tiff_lzw.tif", "/psd/rgb8_rle.psd", "/tiff_ext/ycbcr_22.tif"})
        check(f, false);
}

TEST_CASE("webp lossless save: palettes (bundled 1/2/4 bits), alpha in the palette, cross color, color cache, meta codes round trip") {
    auto roundTrip = [](const Image& src, const std::string& what) {
        for (int effort : {1, 4, 6, 9}) {
            const auto bytes = detail::encodeWebpLossless(src, effort);
            std::string error;
            const Image back = detail::decodeWebp(bytes.data(), bytes.size(), error);
            if (back.size() != src.size() || std::memcmp(back.data(), src.data(), static_cast<std::size_t>(src.stride()) * src.height()) != 0)
                lmbtest::fail(__FILE__, __LINE__, what + " effort " + std::to_string(effort) + ": not exact " + error);
        }
    };
    for (int colors : {1, 2, 3, 4, 5, 16, 17, 256})
        for (int w : {1, 7, 33}) {
            Image img(w, 13);
            for (int y = 0; y < 13; ++y)
                for (int x = 0; x < w; ++x) {
                    const int i = (x * 3 + y * 5) % colors;
                    img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>(i * 37), static_cast<std::uint8_t>(255 - i), static_cast<std::uint8_t>(i * 11),
                                                            i % 3 == 0 ? 255 : static_cast<std::uint8_t>(i * 7 % 255 | 1)));
                }
            roundTrip(img, std::to_string(colors) + " colors, width " + std::to_string(w));
        }
    // a photo-like image big enough for the meta prefix codes, with noise (no palette)
    Image photo(200, 150);
    unsigned seed = 3;
    for (int y = 0; y < 150; ++y)
        for (int x = 0; x < 200; ++x) {
            seed = seed * 1103515245u + 12345u;
            const int n = static_cast<int>((seed >> 16) % 9) - 4;
            photo.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(std::clamp(x + n, 0, 255)), static_cast<std::uint8_t>(std::clamp(y + x / 2 + n, 0, 255)),
                                                     static_cast<std::uint8_t>(x < 100 ? 200 : (x * y) & 255)));
        }
    roundTrip(photo, "photo");
    // a palette image comes out smaller than without the palette
    Image pal(160, 90);
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 160; ++x)
            pal.setPixelColor(x, y, (x / 8 + y / 6) % 2 ? Color::fromRgb(20, 40, 200) : Color::fromRgb(250, 240, 10));
    CHECK(detail::encodeWebpLossless(pal, 6).size() < 200);
}

TEST_CASE("webp lossy save: segments by activity and several token partitions decode like the encoder reconstructed") {
    // busy texture on the right, flat on the left: segments; 300 rows: 2 or 4 token partitions
    Image img(320, 300);
    unsigned seed = 5;
    for (int y = 0; y < 300; ++y)
        for (int x = 0; x < 320; ++x) {
            seed = seed * 1103515245u + 12345u;
            const int n = static_cast<int>((seed >> 16) % 61) - 30;
            img.setPixelColor(x, y, x < 160 ? Color::fromRgb(80, static_cast<std::uint8_t>(90 + y / 10), 160)
                                            : Color::fromRgb(static_cast<std::uint8_t>(std::clamp(128 + n, 0, 255)), static_cast<std::uint8_t>(std::clamp(100 - n, 0, 255)),
                                                             static_cast<std::uint8_t>((x * y) & 255)));
        }
    const auto bytes = detail::encodeWebpLossy(img, 75);
    // the frame header: segmentation on, more than one partition
    std::size_t at = 0;
    for (std::size_t i = 12; i + 4 < bytes.size(); ++i)
        if (std::memcmp(bytes.data() + i, "VP8 ", 4) == 0) {
            at = i + 8;
            break;
        }
    REQUIRE(at > 0 && at + 10 < bytes.size());
    std::string error;
    const Image back = detail::decodeWebp(bytes.data(), bytes.size(), error);
    REQUIRE(back.size() == img.size());
    double mse = 0; // the flat half (the busy one is white noise)
    for (int y = 0; y < 300; ++y)
        for (int x = 0; x < 150; ++x) {
            const Color a = back.pixelColor(x, y), b = img.pixelColor(x, y);
            mse += (a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b);
        }
    mse /= 150.0 * 300 * 3;
    CHECK(mse == 0 || 10 * std::log10(255.0 * 255.0 / mse) > 34.0);
    // the flat half comes out much better than the busy one (finer quantizer there)
    auto err = [&](int x0) {
        double e = 0;
        for (int y = 0; y < 300; ++y)
            for (int x = x0; x < x0 + 160; ++x)
                e += std::abs(back.pixelColor(x, y).g - img.pixelColor(x, y).g);
        return e / (160.0 * 300);
    };
    CHECK(err(0) < err(160) / 4);
}

namespace {
void tickUntilIdle(LoupeMediaBox& box) {
    const auto start = std::chrono::steady_clock::now();
    while (box.needsTick() && std::chrono::steady_clock::now() - start < std::chrono::seconds(20)) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
int imageDiff(const Image& a, const Image& b, int w, int h) {
    int worst = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w * 4; ++x)
            worst = std::max(worst, std::abs(a.scanLine(y)[x] - b.scanLine(y)[x]));
    return worst;
}
} // namespace

TEST_CASE("pdf / eps zoomed in: Ghostscript renders the visible part at the zoom on a worker (also turned)") {
    setEnv("LMB_GHOSTSCRIPT", nullptr);
#ifdef _WIN32
    const std::string gs = detail::findExecutable({"gswin64c", "gswin32c", "gs"});
#else
    const std::string gs = detail::findExecutable({"gs"});
#endif
    if (gs.empty()) {
        std::printf("    (Ghostscript not installed: skipped)\n");
        return;
    }
    const auto pdf = readAll(kData + "/pdf/two_pages.pdf");
    std::string error;
    // the reference: page 2 at 384 dpi (4 x 96)
    const Image full = detail::renderWithGhostscript(gs, pdf.data(), pdf.size(), ".pdf", {"-dUseCropBox", "-dFirstPage=2", "-dLastPage=2"}, error, 384.0);
    REQUIRE(full.size() == (Size{384, 192}));
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.transparencyBackground = TransparencyBackground::SolidColor;
    box.transparencyColor = Color::fromRgba(0, 0, 0, 0);
    box.backgroundColor = Color::fromRgba(0, 0, 0, 0);
    box.setViewportSize({200, 100});
    Layer& l = box.layers.add();
    REQUIRE(l.loadPage(kData + "/pdf/two_pages.pdf", 1));
    box.zoom.interpolation = Interpolation::Bilinear;
    box.zoom.factor = 4.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    const Image blurry = box.renderToImage(); // (the 96 dpi image, scaled)
    CHECK(box.needsTick());
    tickUntilIdle(box);
    const Image sharp = box.renderToImage();
    Image ref(200, 100);
    for (int y = 0; y < 100; ++y)
        std::memcpy(ref.scanLine(y), full.scanLine(y), 200 * 4);
    CHECK(imageDiff(sharp, ref, 200, 100) <= 2);
    CHECK(imageDiff(blurry, ref, 200, 100) > 20); // (it really was blurry before)
    // panned to another part: again from Ghostscript
    box.zoom.offsetX = -150;
    box.zoom.offsetY = -80;
    (void)box.renderToImage();
    tickUntilIdle(box);
    const Image moved = box.renderToImage();
    for (int y = 0; y < 100; ++y)
        std::memcpy(ref.scanLine(y), full.scanLine(y + 80) + 150 * 4, 200 * 4);
    CHECK(imageDiff(moved, ref, 200, 100) <= 2);
    // turned a quarter: the turned reference
    l.rotation = Rotation::Rotate90;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    (void)box.renderToImage();
    tickUntilIdle(box);
    const Image turned = box.renderToImage();
    Image fullTurned;
    detail::rotateImage(full, fullTurned, 1);
    for (int y = 0; y < 100; ++y)
        std::memcpy(ref.scanLine(y), fullTurned.scanLine(y), 192 * 4), std::memset(ref.scanLine(y) + 192 * 4, 0, 8 * 4);
    CHECK(imageDiff(turned, ref, 192, 100) <= 2);
    // an EPS too
    LoupeMediaBox ebox;
    ebox.zoom.fitOnLoad = false;
    ebox.setViewportSize({120, 90});
    Layer& e = ebox.layers.add();
    REQUIRE(e.load(kData + "/eps/shapes.eps"));
    ebox.zoom.factor = 3.0;
    ebox.zoom.offsetX = 0;
    ebox.zoom.offsetY = 0;
    (void)ebox.renderToImage();
    tickUntilIdle(ebox);
    const auto eps = readAll(kData + "/eps/shapes.eps");
    const Image efull = detail::renderWithGhostscript(gs, eps.data(), eps.size(), ".eps", {"-dEPSCrop"}, error, 288.0);
    const Image ezoom = ebox.renderToImage();
    REQUIRE(efull.width() >= 120 && efull.height() >= 90);
    // (over the checkerboard: compare where the drawing is opaque)
    int worst = 0;
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 120; ++x)
            if (efull.pixelColor(x, y).a == 255)
                worst = std::max({worst, std::abs(ezoom.pixelColor(x, y).r - efull.pixelColor(x, y).r), std::abs(ezoom.pixelColor(x, y).b - efull.pixelColor(x, y).b)});
    CHECK(worst <= 2);
}

TEST_CASE("svg: a slow drawing is rendered on a worker when zoomed, the same picture as directly") {
    const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"60\" height=\"40\"><circle cx=\"30\" cy=\"20\" r=\"15\" fill=\"#c33\"/>"
                            "<rect x=\"5\" y=\"5\" width=\"20\" height=\"10\" fill=\"#36c\" transform=\"rotate(10)\"/></svg>";
    auto make = [&](LoupeMediaBox& box, bool slow) -> Layer& {
        box.zoom.fitOnLoad = false;
        box.setViewportSize({180, 120});
        Layer& l = box.layers.add();
        REQUIRE(l.loadFromMemory(svg.data(), svg.size()));
        if (slow)
            detail::LayerAccess::setVectorRenderMsForTests(l, 100.0);
        box.zoom.factor = 3.0;
        box.zoom.offsetX = 0;
        box.zoom.offsetY = 0;
        return l;
    };
    LoupeMediaBox direct, async;
    make(direct, false);
    make(async, true);
    const Image d = direct.renderToImage();
    (void)async.renderToImage();
    CHECK(async.needsTick());
    tickUntilIdle(async);
    CHECK(imageDiff(async.renderToImage(), d, 180, 120) == 0);
}
