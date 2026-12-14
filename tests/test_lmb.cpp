// The .lmb file: box.document.save() / load().

#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "io/file_io.h"
#include "io/json.h"
#include "io/zip.h"
#include "lmb/loupe_media_box.h"
#include "lmbtest.h"
#include "media_backends.h"
#include "test_helpers.h"

using namespace lmb;
namespace fs = std::filesystem;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

// a fresh directory per test
fs::path tempDir(const char* name) {
    const fs::path d = fs::temp_directory_path() / (std::string("lmb_test_") + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}
std::string str(const fs::path& p) { return p.string(); }

bool sameImage(const Image& a, const Image& b) {
    if (a.size() != b.size())
        return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (!(a.pixelColor(x, y) == b.pixelColor(x, y)))
                return false;
    return true;
}

detail::Json manifestOf(const fs::path& file) {
    std::vector<std::uint8_t> bytes, text;
    std::string error;
    REQUIRE(detail::readFile(str(file), bytes, error));
    detail::ZipReader z;
    REQUIRE(z.open(bytes, error));
    REQUIRE(z.read("manifest.json", text, error));
    detail::Json j;
    REQUIRE(detail::Json::parse(std::string(text.begin(), text.end()), j, error));
    return j;
}

int frameNumber(const Layer& l) { // stripe k (10 px wide) white = bit k (generate_video_fixtures.py)
    const Image& img = l.image();
    if (img.isNull())
        return -1;
    int n = 0;
    for (int k = 0; k < 6; ++k)
        if (img.scanLine(img.height() / 2)[(k * 10 + 5) * 4 + 1] > 127)
            n |= 1 << k;
    return n;
}
void settle(LoupeMediaBox& box) {
    const auto start = std::chrono::steady_clock::now();
    while (box.needsTick() && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
} // namespace

TEST_CASE("lmb: everything round-trips (document, layers, group, masks, adjustments, markers, ranges, view)") {
    const fs::path dir = tempDir("roundtrip");
    fs::copy_file(kData + "/png/rgba8.png", dir / "photo.png");
    const fs::path file = dir / "work.lmb";

    LoupeMediaBox a;
    a.setViewportSize({200, 150});
    a.document.setSize({40, 30});
    a.document.channels = 3;
    a.document.name = "Szene ä";
    Layer& photo = a.layers.add();
    REQUIRE(photo.load(str(dir / "photo.png")));
    photo.name = "photo";
    photo.adjustments.brightness = 0.1;
    photo.adjustments.sharpen = 0.5;
    photo.adjustments.threshold = true;
    photo.adjustments.enabled = false;
    photo.rotation = Rotation::Rotate90;
    photo.transform.setSettings({3.5, -2, 1.25, 0.75, 30, true, false});
    Layer& g = a.layers.addGroup("group");
    g.opacity = 0.5;
    g.blendMode = BlendMode::Multiply;
    g.addTag("fx");
    Layer& paint = g.children().add();
    paint.name = "paint";
    paint.setImage(testutil::patternImage(40, 30));
    paint.blendScope = BlendScope::WithinGroup;
    paint.visible = false;
    Image mask(40, 30);
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40; ++x)
            mask.setPixelColor(x, y, x < 20 ? Color::fromRgb(255, 255, 255) : Color::fromRgb(30, 30, 30));
    paint.setMask(mask);
    paint.setVectorMask(VectorPath().moveTo(1, 1).lineTo(30, 2).quadTo(35, 10, 30, 25).cubicTo(20, 28, 10, 28, 2, 20).close(),
                        FillRule::EvenOdd);
    paint.maskInverted = true;
    a.markers.enabled = true;
    a.markers.style = MarkerStyle::Dot;
    a.markers.colorMode = MarkerColorMode::Sequence;
    a.markers.size = 9.5;
    a.markers.add(3.25, 4.5);
    a.markers.add(30, 20);
    a.controlPanel.addTimeRange(1.5, 2.25);
    a.controlPanel.addTimeRange(std::nullopt, 0.5);
    a.controlPanel.selectedTimeRange = 1;
    a.controlPanel.playSelectedTimeRangeOnly = true;
    a.controlPanel.speed = 1.5;
    a.controlPanel.repeat = true;
    a.backgroundColor = Color::fromRgba(1, 2, 3, 4);
    a.zoom.interpolation = Interpolation::Nearest;
    a.zoom.zoomTo(3.0);
    a.zoom.offsetX = -12.5;
    a.zoom.offsetY = 7.25;
    std::string error;
    REQUIRE(a.document.save(str(file), {}, &error));
    CHECK_EQ(a.document.revision(), 1);

    LoupeMediaBox b;
    b.setViewportSize({200, 150});
    b.layers.add().setImage(testutil::patternImage(5, 5)); // replaced by the load
    std::vector<std::string> warnings;
    REQUIRE(b.document.load(str(file), &error, &warnings));
    CHECK(warnings.empty());
    CHECK(b.document.size() == (Size{40, 30}));
    CHECK(!b.document.isAutomatic());
    CHECK_EQ(b.document.channels.get(), 3);
    CHECK(b.document.name.get() == "Szene ä");
    CHECK_EQ(b.document.revision(), 1);
    REQUIRE(b.layers.count() == 2u);
    const Layer& p2 = b.layers[0];
    CHECK(p2.name.get() == "photo");
    CHECK(p2.source() == str(dir / "photo.png") || fs::equivalent(p2.source(), dir / "photo.png"));
    CHECK(p2.rotation == Rotation::Rotate90);
    CHECK(p2.transform.settings() == photo.transform.settings());
    CHECK(p2.adjustments.settings() == photo.adjustments.settings());
    CHECK(!p2.adjustments.enabled.get());
    const Layer& g2 = b.layers[1];
    REQUIRE(g2.isGroup());
    CHECK_EQ(g2.opacity.get(), 0.5);
    CHECK(g2.blendMode == BlendMode::Multiply);
    CHECK(g2.hasTag("fx"));
    REQUIRE(g2.children().count() == 1u);
    const Layer& paint2 = g2.children()[0];
    CHECK(paint2.blendScope == BlendScope::WithinGroup);
    CHECK(!paint2.visible.get());
    CHECK(sameImage(paint2.image(), paint.image()));
    CHECK(sameImage(paint2.mask(), paint.mask()));
    CHECK(paint2.maskInverted.get());
    CHECK_EQ(paint2.vectorMask().elements().size(), paint.vectorMask().elements().size());
    CHECK_EQ(paint2.vectorMask().elements()[2].p[1].y, 25.0);
    CHECK(sameImage(b.composite(), a.composite()));
    REQUIRE(b.markers.count() == 2u);
    CHECK_EQ(b.markers[0].x.get(), 3.25);
    CHECK_EQ(b.markers[1].y.get(), 20.0);
    CHECK(b.markers.enabled.get() && b.markers.style == MarkerStyle::Dot && b.markers.colorMode == MarkerColorMode::Sequence);
    CHECK_EQ(b.markers.size.get(), 9.5);
    REQUIRE(b.controlPanel.timeRangeCount() == 2u);
    CHECK(b.controlPanel.timeRange(0).start == 1.5 && b.controlPanel.timeRange(0).end == 2.25);
    CHECK(!b.controlPanel.timeRange(1).start && b.controlPanel.timeRange(1).end == 0.5);
    CHECK_EQ(b.controlPanel.selectedTimeRange.get(), 1);
    CHECK(b.controlPanel.playSelectedTimeRangeOnly.get());
    CHECK_EQ(b.controlPanel.speed.get(), 1.5);
    CHECK(b.controlPanel.repeat.get());
    CHECK(b.backgroundColor.get() == Color::fromRgba(1, 2, 3, 4));
    CHECK(b.zoom.interpolation == Interpolation::Nearest);
    CHECK_NEAR(b.zoom.factor.get(), 3.0, 1e-12);
    CHECK_NEAR(b.zoom.offsetX.get(), -12.5, 1e-12);
    CHECK_NEAR(b.zoom.offsetY.get(), 7.25, 1e-12);
    // the file: a zip with the manifest, the layer pictures, the mask and a preview
    const detail::Json m = manifestOf(file);
    CHECK(m["format"].toString() == "LoupeMediaBox");
    CHECK_EQ(m["formatVersion"].toInt(), 1);
    CHECK(!m["library"]["version"].toString().empty() && !m["library"]["revision"].toString().empty());
    CHECK(m["preview"].toString() == "preview.png");
    CHECK(m["layers"][0]["source"]["relative"].toString() == "photo.png");
    CHECK(m["layers"][1]["children"][0]["mask"]["image"].isString());
    // saved again: the revision counts on
    REQUIRE(b.document.save(str(file), {}, &error));
    CHECK_EQ(manifestOf(file)["document"]["revision"].toInt(), 2);
}

TEST_CASE("lmb: a missing source becomes an image layer from the stored pixels; moved together, found relatively") {
    const fs::path dir = tempDir("missing");
    fs::create_directories(dir / "a");
    fs::copy_file(kData + "/png/rgba8.png", dir / "a" / "photo.png");
    LoupeMediaBox a;
    Layer& photo = a.layers.add();
    REQUIRE(photo.load(str(dir / "a" / "photo.png")));
    std::string error;
    REQUIRE(a.document.save(str(dir / "a" / "work.lmb"), {}, &error));

    // both moved: the relative path finds it
    fs::rename(dir / "a", dir / "b");
    LoupeMediaBox b;
    std::vector<std::string> warnings;
    REQUIRE(b.document.load(str(dir / "b" / "work.lmb"), &error, &warnings));
    CHECK(warnings.empty());
    CHECK(fs::equivalent(b.layers[0].source(), dir / "b" / "photo.png"));

    // the source gone: the stored pixels, the path kept, a warning
    fs::remove(dir / "b" / "photo.png");
    LoupeMediaBox c;
    REQUIRE(c.document.load(str(dir / "b" / "work.lmb"), &error, &warnings));
    REQUIRE(warnings.size() == 1u);
    CHECK(warnings[0].find("missing") != std::string::npos);
    REQUIRE(c.layers.count() == 1u);
    CHECK(sameImage(c.layers[0].image(), photo.image()));
    CHECK(!c.layers[0].source().empty());
    CHECK(!c.layers[0].hasError());

    // without layer pictures a missing source has nothing to show: a warning, an empty layer
    LmbSaveOptions bare;
    bare.layerImages = false;
    bare.preview = false;
    fs::copy_file(kData + "/png/rgba8.png", dir / "b" / "photo.png");
    LoupeMediaBox d;
    REQUIRE(d.document.load(str(dir / "b" / "work.lmb"), &error, &warnings));
    REQUIRE(d.document.save(str(dir / "b" / "bare.lmb"), bare, &error));
    CHECK(!manifestOf(dir / "b" / "bare.lmb")["layers"][0].has("image"));
    // (a layer without a source keeps its pixels even then)
    d.layers.add().setImage(testutil::patternImage(4, 4));
    REQUIRE(d.document.save(str(dir / "b" / "bare.lmb"), bare, &error));
    CHECK(manifestOf(dir / "b" / "bare.lmb")["layers"][1]["image"].isString());
}

TEST_CASE("lmb: a video comes back at the same frame; without it, that frame as a picture") {
    forEachMediaBackend([&](const char* backend) {
        (void)backend;
        const fs::path dir = tempDir("video");
        fs::copy_file(kData + "/video/frames_h264.mp4", dir / "clip.mp4");
        std::string error;
        std::vector<std::string> warnings;
        { // (closed before the video is deleted: Windows can't delete an open file)
            LoupeMediaBox a;
            Layer& v = a.layers.add();
            REQUIRE(v.load(str(dir / "clip.mp4")));
            v.delay = 0.25;
            a.controlPanel.currentTime = 0.25 + 17 / 25.0 + 0.001; // frame 17 (25 fps)
            settle(a);
            REQUIRE(frameNumber(v) == 17);
            a.markers.add(10, 10);
            a.controlPanel.addTimeRange(0.5, 1.5);
            REQUIRE(a.document.save(str(dir / "clip.lmb"), {}, &error));
            CHECK_EQ(manifestOf(dir / "clip.lmb")["layers"][0]["kind"].toString(), std::string("media"));

            LoupeMediaBox b;
            REQUIRE(b.document.load(str(dir / "clip.lmb"), &error, &warnings));
            settle(b);
            CHECK(warnings.empty());
            REQUIRE(b.layers.count() == 1u);
            CHECK(b.layers[0].isMedia());
            CHECK_EQ(b.layers[0].delay.get(), 0.25);
            CHECK_EQ(b.controlPanel.currentTime.get(), a.controlPanel.currentTime.get());
            CHECK_EQ(frameNumber(b.layers[0]), 17);
            CHECK_EQ(b.markers.count(), 1u);
            CHECK_EQ(b.controlPanel.timeRangeCount(), 1u);
        }

        fs::remove(dir / "clip.mp4");
        LoupeMediaBox c;
        REQUIRE(c.document.load(str(dir / "clip.lmb"), &error, &warnings));
        CHECK_EQ(warnings.size(), 1u);
        REQUIRE(c.layers.count() == 1u);
        CHECK(!c.layers[0].isMedia());
        CHECK_EQ(frameNumber(c.layers[0]), 17);
        CHECK(c.document.size() == (Size{64, 48}));
    });
}

TEST_CASE("lmb: not a .lmb, a broken or a newer one fail with a message and leave the box alone") {
    const fs::path dir = tempDir("broken");
    LoupeMediaBox box;
    box.layers.add().setImage(testutil::patternImage(4, 4));
    std::string error;
    CHECK(!box.document.load(str(dir / "nothing.lmb"), &error));
    CHECK(!error.empty());
    CHECK(!box.document.load(kData + "/png/rgba8.png", &error));
    CHECK(error.find("not a .lmb") != std::string::npos);
    auto writeZip = [&](const char* name, const std::string& manifest) {
        detail::ZipWriter w;
        if (!manifest.empty())
            w.add("manifest.json", reinterpret_cast<const std::uint8_t*>(manifest.data()), manifest.size(), 6);
        w.add("other", reinterpret_cast<const std::uint8_t*>("x"), 1, 0);
        std::string e;
        REQUIRE(detail::writeFile(str(dir / name), w.finish(), e));
        return str(dir / name);
    };
    CHECK(!box.document.load(writeZip("nomanifest.lmb", ""), &error));
    CHECK(!box.document.load(writeZip("badjson.lmb", "{\"format\": "), &error));
    CHECK(error.find("manifest") != std::string::npos);
    CHECK(!box.document.load(writeZip("other.lmb", "{\"format\": \"Something\"}"), &error));
    CHECK(!box.document.load(writeZip("newer.lmb", "{\"format\": \"LoupeMediaBox\", \"formatVersion\": 99}"), &error));
    CHECK(error.find("newer") != std::string::npos);
    CHECK_EQ(box.layers.count(), 1u); // untouched
    // a minimal hand-written one (older or other writers: defaults for the rest)
    REQUIRE(box.document.load(writeZip("minimal.lmb", R"({"format": "LoupeMediaBox", "formatVersion": 1,
        "document": {"width": 8, "height": 6}, "layers": [{"kind": "group", "name": "g"}]})"), &error));
    CHECK(box.document.size() == (Size{8, 6}));
    CHECK(box.layers.count() == 1u && box.layers[0].isGroup());
}

TEST_CASE("lmb: a description builds layers from their sources; only the parts it has change") {
    const fs::path dir = tempDir("description");
    fs::create_directories(dir / "images");
    fs::copy_file(kData + "/png/rgba8.png", dir / "images" / "photo.png");
    Image ref;
    REQUIRE(!(ref = Image::load(str(dir / "images" / "photo.png"))).isNull());

    LoupeMediaBox box;
    box.setViewportSize({200, 150});
    box.backgroundColor = Color::fromRgb(9, 8, 7);
    box.markers.enabled = true;
    box.markers.add(1, 1);
    const std::string json = R"({
        "document": {"width": 64, "height": 48, "name": "Card"},
        "layers": [
            {"source": "images/photo.png", "name": "photo"},
            {"kind": "group", "name": "fx", "opacity": 0.5, "children": [
                {"source": "images/photo.png", "blendMode": "Screen", "visible": false, "tags": ["a"],
                 "style": {"dropShadow": {"enabled": true, "distance": 6, "contour": "Gaussian"},
                           "gradientOverlay": {"enabled": true, "fill": {"gradient": "Spectrum"}}}},
                {"source": "images/missing.png", "name": "gone"}]}],
        "markers": {"numbered": false}
    })";
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE(box.document.loadDescription(json, str(dir), &error, &warnings));
    CHECK(box.document.size() == (Size{64, 48}));
    CHECK(box.document.name.get() == "Card");
    REQUIRE(box.layers.count() == 2u);
    CHECK(box.layers[0].name.get() == "photo");
    CHECK(sameImage(box.layers[0].image(), ref));
    const Layer& g = box.layers[1];
    REQUIRE(g.isGroup());
    CHECK_EQ(g.opacity.get(), 0.5);
    REQUIRE(g.children().count() == 2u);
    const Layer& s = g.children()[0];
    CHECK(s.blendMode == BlendMode::Screen);
    CHECK(!s.visible.get());
    CHECK(s.hasTag("a"));
    CHECK(s.style().dropShadow.enabled);
    CHECK_EQ(s.style().dropShadow.distance, 6.0);
    CHECK(s.style().dropShadow.contour == contourPresets()[4].second); // "Gaussian"
    CHECK(s.style().gradientOverlay.fill.gradient == gradientPresets()[4].second); // "Spectrum"
    CHECK(g.children()[1].image().isNull());
    REQUIRE(warnings.size() == 1u);
    CHECK(warnings[0].find("missing.png") != std::string::npos);
    // the parts it doesn't have stay as they were
    CHECK(box.backgroundColor.get() == Color::fromRgb(9, 8, 7));
    CHECK(box.markers.enabled.get());
    CHECK(!box.markers.numbered.get());
    CHECK_EQ(box.markers.count(), 1u);

    // the box as a description and back: the same picture, the sources relative
    const std::string described = box.document.description(str(dir));
    detail::Json m;
    REQUIRE(detail::Json::parse(described, m, error));
    CHECK(m["layers"][0]["source"]["relative"].toString() == fs::path("images/photo.png").string());
    CHECK(!m.has("view"));
    CHECK(!m["layers"][0].has("image"));
    LoupeMediaBox other;
    other.setViewportSize({200, 150});
    REQUIRE(other.document.loadDescription(described, str(dir), &error, &warnings));
    CHECK(sameImage(other.composite(), box.composite()));

    // a description from elsewhere never reaches a network path; broken JSON fails and changes nothing
    REQUIRE(box.document.loadDescription(R"({"layers": [{"source": "//server/share/a.png"}]})", str(dir), &error, &warnings));
    REQUIRE(box.layers.count() == 1u);
    CHECK(box.layers[0].image().isNull());
    CHECK(!box.document.loadDescription("[1, 2", str(dir), &error));
    CHECK(!error.empty());
    CHECK(!box.document.loadDescription(R"({"format": "Other"})", str(dir), &error));
    CHECK_EQ(box.layers.count(), 1u);
}
