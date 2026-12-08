// ICC color management: our engine against LittleCMS (fixtures from
// tests/data/generate_icc_fixtures.py), profiles, the layer and display pipeline.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

#include "color/icc.h"
#include "lmb/lmb.h"
#include "lmbtest.h"
#include "pixel_ops.h"

using namespace lmb;

namespace {

const std::string kIcc = std::string(LMB_TEST_DATA_DIR) + "/icc/";

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

ColorProfile profile(const std::string& name) {
    std::string error;
    ColorProfile p = ColorProfile::load(kIcc + name, &error);
    if (p.isNull())
        lmbtest::fail(__FILE__, __LINE__, name + ": " + error);
    return p;
}

Image fromRgba(const std::vector<std::uint8_t>& rgba, int w, int h) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* s = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
            detail::storePremultiplied(img.scanLine(y) + x * 4, s[0], s[1], s[2], s[3]);
        }
    return img;
}

int maxDiff(const Image& img, const std::vector<std::uint8_t>& rgba, double* mean = nullptr) {
    int worst = 0;
    long long sum = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const std::uint8_t* got = img.scanLine(y) + x * 4;
            const std::uint8_t* ex = &rgba[(static_cast<std::size_t>(y) * img.width() + x) * 4];
            for (int d : {std::abs(got[2] - ex[0]), std::abs(got[1] - ex[1]), std::abs(got[0] - ex[2])}) {
                worst = std::max(worst, d);
                sum += d;
            }
        }
    if (mean)
        *mean = static_cast<double>(sum) / (img.width() * img.height() * 3.0);
    return worst;
}

constexpr int kW = 64, kH = 48;

} // namespace

TEST_CASE("color: profiles parse (matrix/TRC every curve type, gray, lut8/lut16/lutAtoB)") {
    for (const char* n : {"srgb_v4_para3", "srgb_v2_table", "adobe_v2_gamma", "p3_v4_para", "prophoto_v2_gamma"}) {
        const ColorProfile p = profile(std::string(n) + ".icc");
        CHECK(p.colorModel() == ColorModel::Rgb && p.canBeOutput());
    }
    CHECK(profile("adobe_v2_gamma.icc").description() == "lmb test Adobe RGB");
    CHECK(profile("p3_v4_para.icc").description() == "lmb test P3"); // (v4 mluc)
    const ColorProfile gray = profile("gray_v2_gamma18.icc");
    CHECK(gray.colorModel() == ColorModel::Gray && !gray.canBeOutput());
    for (const char* n : {"lut16_lab", "lut8_lab", "lutatob_xyz"}) {
        const ColorProfile p = profile(std::string(n) + ".icc");
        CHECK(p.colorModel() == ColorModel::Rgb && !p.canBeOutput()); // (a source only)
    }
    std::string error;
    const std::uint8_t junk[200] = {};
    CHECK(ColorProfile::fromIcc(junk, sizeof junk, &error).isNull());
    CHECK(!error.empty());
    CHECK(ColorProfile::fromIcc(junk, 10, &error).isNull());
}

TEST_CASE("color: conversions match LittleCMS") {
    std::ifstream in(kIcc + "manifest.txt");
    std::string line;
    int count = 0;
    const Image pattern = fromRgba(readAll(kIcc + "pattern.rgba"), kW, kH);
    const Image patternGray = fromRgba(readAll(kIcc + "pattern_gray.rgba"), kW, kH);
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string src, dst, expected;
        int maxdiff = 0;
        double maxMean = 0.5;
        if (!(s >> src >> dst >> expected >> maxdiff >> maxMean))
            continue;
        ++count;
        const ColorProfile sp = profile(src), dp = profile(dst);
        const auto xf = detail::ColorTransform::create(sp, dp);
        if (!xf && !sp.isEquivalent(dp)) {
            lmbtest::fail(__FILE__, __LINE__, src + " -> " + dst + ": no transform");
            continue;
        }
        Image img = src.rfind("gray", 0) == 0 ? patternGray : pattern;
        if (xf) // (none between equivalent profiles: the pixels stay)
            xf->apply(img);
        double mean = 0.0;
        const int d = maxDiff(img, readAll(kIcc + expected), &mean);
        if (d > maxdiff || mean > maxMean)
            lmbtest::fail(__FILE__, __LINE__, src + " -> " + dst + ": max diff " + std::to_string(d) + ", mean " + std::to_string(mean));
    }
    CHECK(count >= 14);
}

TEST_CASE("color: equivalence, built-in profiles, no transform between equal spaces") {
    const ColorProfile a = profile("srgb_v4_para3.icc"), b = profile("srgb_v2_table.icc");
    CHECK(a.isEquivalent(b));
    CHECK(a.isEquivalent(ColorProfile::srgb()));
    CHECK(ColorProfile().isEquivalent(ColorProfile::srgb())); // no profile = sRGB
    CHECK(!a.isEquivalent(profile("adobe_v2_gamma.icc")));
    // our built-ins describe the same colors as the profiles written independently in Python
    CHECK(ColorProfile::adobeRgb().isEquivalent(profile("adobe_v2_gamma.icc")));
    CHECK(detail::ColorTransform::create(ColorProfile(), a) == nullptr);
    CHECK(detail::ColorTransform::create(a, profile("adobe_v2_gamma.icc")) != nullptr);
    for (const ColorProfile& p : {ColorProfile::srgb(), ColorProfile::displayP3(), ColorProfile::adobeRgb(), ColorProfile::proPhotoRgb(),
                                  ColorProfile::rec2020(), ColorProfile::linearSrgb()}) {
        CHECK(!p.isNull() && p.canBeOutput());
        const ColorProfile again = ColorProfile::fromIcc(p.iccData());
        CHECK(again == p && again.description() == p.description());
    }
    CHECK(ColorProfile::builtin("display p3") == ColorProfile::displayP3());
    CHECK(ColorProfile::builtin("Adobe RGB") == ColorProfile::adobeRgb());
    CHECK(ColorProfile::builtin("nonsense").isNull());
    // grays survive a round trip sRGB -> Adobe -> sRGB (saturated colors lose precision
    // in 8-bit Adobe near zero: that is no error)
    Image img(256, 1);
    for (int x = 0; x < 256; ++x)
        img.setPixelColor(x, 0, Color::fromRgb(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(x)));
    const Image before = img;
    detail::ColorTransform::create(ColorProfile::srgb(), ColorProfile::adobeRgb())->apply(img);
    detail::ColorTransform::create(ColorProfile::adobeRgb(), ColorProfile::srgb())->apply(img);
    int worst = 0;
    for (int i = 0; i < 256 * 4; ++i)
        worst = std::max(worst, std::abs(img.data()[i] - before.data()[i]));
    CHECK(worst <= 1);
}

TEST_CASE("color: layers convert into the document profile; colorManaged; the display profile") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    box.setViewportSize({kW, kH});
    Layer& l = box.layers.add();
    REQUIRE(l.load(kIcc + "embedded_adobe.png"));
    CHECK(l.colorProfile().description() == "lmb test Adobe RGB");
    const Image raw = l.image();
    // sRGB document: the view shows the Adobe pixels converted
    const auto adobeToSrgb = detail::ColorTransform::create(l.colorProfile(), ColorProfile::srgb());
    REQUIRE(adobeToSrgb != nullptr);
    Image expected = raw;
    adobeToSrgb->apply(expected);
    Image frame = box.renderToImage();
    CHECK(std::memcmp(frame.data(), expected.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
    CHECK(std::memcmp(l.composite().data(), expected.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
    // not color managed: the pixels as they are
    l.colorManaged = false;
    frame = box.renderToImage();
    CHECK(std::memcmp(frame.data(), raw.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
    l.colorManaged = true;
    // an Adobe document: nothing to convert for this layer
    std::string error;
    CHECK(box.document.setColorProfile(ColorProfile::adobeRgb(), &error));
    CHECK(box.document.colorProfile() == ColorProfile::adobeRgb());
    CHECK(std::memcmp(l.composite().data(), raw.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
    // ... but the (sRGB) monitor gets the document converted
    frame = box.renderToImage();
    CHECK(std::memcmp(frame.data(), expected.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
    // with an Adobe monitor the frame is the document as it is
    CHECK(box.setDisplayProfile(ColorProfile::adobeRgb()));
    frame = box.renderToImage();
    CHECK(std::memcmp(frame.data(), raw.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
    // only matrix/TRC RGB profiles can be a document or display profile
    CHECK(!box.document.setColorProfile(profile("lut16_lab.icc"), &error));
    CHECK(!box.setDisplayProfile(profile("gray_v2_gamma18.icc"), &error));
    // a layer assigned another profile
    box.setDisplayProfile(ColorProfile());
    box.document.reset();
    CHECK(box.document.colorProfile() == ColorProfile::srgb());
    l.setColorProfile(ColorProfile());
    frame = box.renderToImage();
    CHECK(std::memcmp(frame.data(), raw.data(), static_cast<std::size_t>(kW) * kH * 4) == 0);
}

TEST_CASE("color: decoders hand over the embedded profile (JPEG, PNG, TIFF, WebP)") {
    const ColorProfile adobe = profile("adobe_v2_gamma.icc");
    for (const char* f : {"embedded_adobe.jpg", "embedded_adobe.png", "embedded_adobe.tif", "embedded_adobe.webp"}) {
        std::string error;
        const Image img = Image::load(kIcc + f, &error);
        REQUIRE(!img.isNull());
        if (ColorProfile::fromIcc(img.iccProfile()) != adobe)
            lmbtest::fail(__FILE__, __LINE__, std::string(f) + ": no (or another) profile");
    }
}

TEST_CASE("color: saved files carry the document profile (PNG, JPEG, TIFF, WebP lossless and lossy)") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    Image img(17, 9);
    img.fill(Color::fromRgba(200, 100, 50, 255));
    img.setPixelColor(3, 3, Color::fromRgba(10, 20, 30, 128)); // alpha: WebP lossy writes VP8X + ALPH
    l.setImage(img);
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "lmb_test_color";
    std::filesystem::create_directories(tmp);
    const std::string dir = tmp.string();
    // sRGB (the default) stays untagged
    REQUIRE(box.save(dir + "/plain.png"));
    CHECK(Image::load(dir + "/plain.png").iccProfile().empty());
    REQUIRE(box.document.setColorProfile(ColorProfile::displayP3()));
    WebpSaveOptions lossy;
    WebpSaveOptions lossless;
    lossless.lossless = true;
    const std::vector<std::pair<std::string, const ISaveOptions*>> files = {
        {"p3.png", nullptr}, {"p3.jpg", nullptr}, {"p3.tif", nullptr}, {"p3_lossy.webp", &lossy}, {"p3_lossless.webp", &lossless}};
    for (const auto& [name, options] : files) {
        const std::string path = dir + "/" + name;
        REQUIRE(options ? box.save(path, *options) : box.save(path));
        std::string error;
        const Image back = Image::load(path, &error);
        REQUIRE(!back.isNull());
        if (ColorProfile::fromIcc(back.iccProfile()) != ColorProfile::displayP3())
            lmbtest::fail(__FILE__, __LINE__, name + ": the profile is missing");
        CHECK(back.width() == 17 && back.height() == 9);
    }
}

TEST_CASE("color: .lmb keeps the document profile and the layers' profiles and colorManaged") {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "lmb_test_color";
    std::filesystem::create_directories(tmp);
    const std::string file = (tmp / "profiles.lmb").string();
    {
        LoupeMediaBox box;
        Layer& a = box.layers.add();
        REQUIRE(a.load(kIcc + "embedded_adobe.png"));
        Layer& b = box.layers.add();
        Image img(4, 4);
        img.fill(Color::fromRgb(1, 2, 3));
        b.setImage(img);
        b.setColorProfile(ColorProfile::proPhotoRgb());
        b.colorManaged = false;
        REQUIRE(box.document.setColorProfile(ColorProfile::displayP3()));
        std::string error;
        REQUIRE(box.document.save(file, {}, &error));
    }
    LoupeMediaBox box;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE(box.document.load(file, &error, &warnings));
    CHECK(warnings.empty());
    CHECK(box.document.colorProfile() == ColorProfile::displayP3());
    REQUIRE(box.layers.count() == 2);
    CHECK(box.layers[0].colorProfile().description() == "lmb test Adobe RGB");
    CHECK(box.layers[0].colorManaged.get());
    CHECK(box.layers[1].colorProfile() == ColorProfile::proPhotoRgb());
    CHECK(!box.layers[1].colorManaged.get());
}
