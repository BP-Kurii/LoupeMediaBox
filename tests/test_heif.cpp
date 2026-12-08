// HEIC / AVIF (tests/data/heif, generate_heif_fixtures.py): our container reading with FFmpeg
// decoding the coded images; the expected pixels are FFmpeg's decode of the raw streams with
// the container logic applied in Python (grids, crop, rotation, mirroring, alpha).
#include <cstdlib>
#include <fstream>
#include <string>

#include "codecs/codecs.h"
#include "io/file_io.h"
#include "lmb/lmb.h"
#include "lmbtest.h"
#include "media/media_decoder.h"
#include "media_backends.h"
#include "pixel_ops.h"

using namespace lmb;

namespace {
const std::string kDir = std::string(LMB_TEST_DATA_DIR) + "/heif/";
std::vector<std::uint8_t> bytesOf(const std::string& p) {
    std::vector<std::uint8_t> b;
    std::string e;
    detail::readFile(p, b, e);
    return b;
}
} // namespace

TEST_CASE("heif: HEIC (single, grid, turned + mirrored, alpha, ICC, EXIF) and AVIF decode like FFmpeg decodes their streams") {
    if (detail::mediaBackend() == detail::MediaBackend::None) {
        std::printf("    (FFmpeg not available: skipped)\n");
        return;
    }
    forEachMediaBackend([&](const char* backend) {
        std::ifstream manifest(kDir + "manifest.txt");
        std::string file;
        int w = 0, h = 0, n = 0;
        while (manifest >> file >> w >> h) {
            ++n;
            const auto data = bytesOf(kDir + file);
            REQUIRE(detail::isHeif(data.data(), data.size()));
            std::string error;
            const Image img = Image::load(kDir + file, &error);
            const std::string what = std::string(backend) + " " + file;
            if (img.width() != w || img.height() != h) {
                lmbtest::fail(__FILE__, __LINE__, what + ": " + error);
                continue;
            }
            const auto expected = bytesOf(kDir + file.substr(0, file.rfind('.')) + ".rgba");
            int worst = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::uint8_t* e = expected.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
                    std::uint8_t want[4];
                    detail::storePremultiplied(want, e[0], e[1], e[2], e[3]);
                    for (int k = 0; k < 4; ++k)
                        worst = std::max(worst, std::abs(img.scanLine(y)[x * 4 + k] - want[k]));
                }
            if (worst > 1)
                lmbtest::fail(__FILE__, __LINE__, what + ": off by " + std::to_string(worst));
            if (file == "alpha.heic") {
                CHECK(!img.iccProfile().empty());
                CHECK(img.exif().size() > 8);
            }
        }
        CHECK(n >= 5);
    });
}

TEST_CASE("heif: without FFmpeg a clear message; layers load HEIC by content; damaged files never crash") {
    detail::setMediaBackendForTests(detail::MediaBackend::None);
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    CHECK(!l.load(kDir + "single.heic"));
    CHECK(l.errorMessage().find("ffmpeg") != std::string::npos);
    detail::setMediaBackendForTests(std::nullopt);
    const auto data = bytesOf(kDir + "grid.heic");
    std::string error;
    for (std::size_t cut = 0; cut < data.size(); cut += 7) {
        auto bad = data;
        bad[cut] ^= 0x5A;
        if (detail::isHeif(bad.data(), bad.size()) && cut % 21 == 0) // (decoding runs FFmpeg: a sample of them)
            (void)detail::decodeHeif(bad.data(), bad.size(), error);
        (void)detail::decodeHeif(bad.data(), std::min(cut, bad.size()), error);
    }
}
