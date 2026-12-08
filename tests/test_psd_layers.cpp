// PSD layers (tests/data/psd_layers, generate_psd_layer_fixtures.py): files from the own
// writer (cross-read by GIMP) and one written by GIMP; the records exactly, and the layer
// tree through layers.addLayered() composed like GIMP flattens it.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

#include "codecs/codecs.h"
#include "io/file_io.h"
#include "io/json.h"
#include "lmb/lmb.h"
#include "lmbtest.h"

using namespace lmb;

namespace {
const std::string kDir = std::string(LMB_TEST_DATA_DIR) + "/psd_layers/";

const detail::Json& manifest() {
    static detail::Json j = [] {
        std::vector<std::uint8_t> bytes;
        std::string error;
        detail::Json out;
        if (detail::readFile(kDir + "manifest.json", bytes, error))
            detail::Json::parse(std::string(bytes.begin(), bytes.end()), out, error);
        return out;
    }();
    return j;
}

std::vector<std::uint8_t> bytesOf(const std::string& path) {
    std::vector<std::uint8_t> b;
    std::string error;
    detail::readFile(path, b, error);
    return b;
}

// the largest difference to straight RGBA `expected`, compared premultiplied (fully transparent pixels agree)
int maxDiff(const Image& img, const std::vector<std::uint8_t>& expected) {
    if (expected.size() != static_cast<std::size_t>(img.width()) * static_cast<std::size_t>(img.height()) * 4u)
        return 1000;
    int worst = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const std::uint8_t* e = expected.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width()) + static_cast<std::size_t>(x)) * 4u;
            const std::uint8_t* p = img.scanLine(y) + static_cast<std::size_t>(x) * 4u; // BGRA premultiplied
            const int a = e[3];
            const int pr = (e[0] * a + 127) / 255, pg = (e[1] * a + 127) / 255, pb = (e[2] * a + 127) / 255;
            worst = std::max({worst, std::abs(p[2] - pr), std::abs(p[1] - pg), std::abs(p[0] - pb), std::abs(p[3] - a)});
        }
    return worst;
}

void checkRecords(const std::string& stem) {
    const detail::Json& m = manifest()[stem];
    REQUIRE(m.isObject());
    const std::vector<std::uint8_t> file = bytesOf(kDir + m["file"].toString());
    REQUIRE(!file.empty());
    std::string error;
    std::vector<std::string> warnings;
    Size canvas;
    const auto layers = detail::decodePsdLayers(file.data(), file.size(), error, &warnings, &canvas);
    CHECK_EQ(error, std::string());
    CHECK(canvas == (Size{m["width"].toInt(), m["height"].toInt()}));
    const detail::Json& exp = m["layers"];
    REQUIRE(layers.size() == exp.size());
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const detail::PsdLayer& l = layers[i];
        const detail::Json& e = exp[i];
        const std::string what = stem + " layer " + std::to_string(i);
        const std::string kind = e["kind"].toString();
        CHECK(l.kind == (kind == "divider" ? detail::PsdLayer::Kind::GroupStart
                                           : kind == "group" ? detail::PsdLayer::Kind::GroupEnd : detail::PsdLayer::Kind::Image));
        if (kind != "image") {
            if (kind == "group")
                CHECK_EQ(l.name, e["name"].toString());
            continue;
        }
        CHECK_EQ(l.name, e["name"].toString());
        CHECK_EQ(l.special, e["special"].toString());
        if (!l.special.empty())
            continue;
        CHECK_EQ(l.left, e["left"].toInt());
        CHECK_EQ(l.top, e["top"].toInt());
        CHECK_EQ(l.visible, e["visible"].toBool());
        CHECK(std::abs(l.opacity * 255.0 - e["opacity"].toNumber()) < (e["gimp"].toBool() ? 1.01 : 0.01)); // (GIMP rounds 70 % its way)
        CHECK_EQ(l.blendKey, e["key"].toString());
        CHECK_EQ(l.clipping, e["clipping"].toBool());
        REQUIRE(l.image.width() == e["width"].toInt() && l.image.height() == e["height"].toInt());
        const int d = maxDiff(l.image, bytesOf(kDir + stem + "." + std::to_string(i) + ".rgba"));
        if (d != 0)
            lmbtest::fail(__FILE__, __LINE__, what + " (" + l.name + "): pixels off by " + std::to_string(d));
        if (e.has("mask")) {
            const detail::Json& mk = e["mask"];
            REQUIRE(l.hasMask);
            CHECK_EQ(l.maskLeft, mk["left"].toInt());
            CHECK_EQ(l.maskTop, mk["top"].toInt());
            CHECK_EQ(static_cast<int>(l.maskDefault), mk["default"].toInt());
            CHECK_EQ(l.maskDisabled, mk["disabled"].toBool());
            const std::vector<std::uint8_t> gray = bytesOf(kDir + stem + "." + std::to_string(i) + ".mask");
            REQUIRE(l.mask.width() == mk["width"].toInt() && l.mask.height() == mk["height"].toInt());
            int worst = 0;
            for (int y = 0; y < l.mask.height(); ++y)
                for (int x = 0; x < l.mask.width(); ++x)
                    worst = std::max(worst, std::abs(l.mask.pixelColor(x, y).r - gray[static_cast<std::size_t>(y * l.mask.width() + x)]));
            CHECK_EQ(worst, 0);
        }
    }
}
} // namespace

TEST_CASE("psd layers: records, pixels and masks of the own files (8 bit, 16 bit in Lr16, PSB) and of GIMP's") {
    REQUIRE(manifest().isObject());
    checkRecords("layers8");
    checkRecords("layers16");
    checkRecords("layers8_psb");
    checkRecords("gimp_layers");
}

TEST_CASE("psd layers: addLayered builds the tree (groups, hidden, opacity, masks, clipping) and reports what is left out") {
    LoupeMediaBox box;
    std::string error;
    std::vector<std::string> warnings;
    Layer* root = box.layers.addLayered(kDir + "layers8.psd", &error, &warnings);
    REQUIRE(root != nullptr);
    CHECK(root->isGroup());
    CHECK_EQ(root->name.get(), std::string("layers8"));
    CHECK(box.document.size() == (Size{40, 30}));
    Layers& c = root->children();
    // bottom to top: Background, Offset, Multiply, Hidden, Group (2 children), Base, Clipped (the Levels layer is left out)
    REQUIRE(c.count() == 7);
    CHECK_EQ(c[1].name.get(), std::string("Offset"));
    CHECK(std::abs(c[1].opacity.get() - 200.0 / 255.0) < 1e-9);
    CHECK(c[1].transform.x.get() == 5.0 && c[1].transform.y.get() == 4.0);
    CHECK(c[2].blendMode.get() == BlendMode::Multiply);
    CHECK(!c[3].visible.get());
    Layer& g = c[4];
    REQUIRE(g.isGroup());
    CHECK_EQ(g.name.get(), std::string("Group"));
    CHECK(std::abs(g.opacity.get() - 180.0 / 255.0) < 1e-9);
    REQUIRE(g.children().count() == 2);
    CHECK_EQ(g.children()[0].name.get(), std::string("Ébène ✓"));
    CHECK(g.children()[0].maskEnabled.get());
    CHECK(!g.children()[1].maskEnabled.get()); // the disabled mask
    CHECK(c[6].blendMode.get() == BlendMode::Screen);
    CHECK(std::find_if(warnings.begin(), warnings.end(), [](const std::string& w) { return w.find("levl") != std::string::npos; }) != warnings.end());
    // the clipped layer shows only where its base (x < 6 of the base, i.e. document x < 34) is
    const Image all = box.composite();
    c[6].visible = false;
    const Image without = box.composite();
    CHECK(all.pixelColor(31, 21) != without.pixelColor(31, 21)); // over the base: the screen layer shows
    CHECK(all.pixelColor(36, 21) == without.pixelColor(36, 21)); // beside it: clipped away
    // a file without layers: a plain image layer
    LoupeMediaBox flat;
    Layer* one = flat.layers.addLayered(std::string(LMB_TEST_DATA_DIR) + "/psd/rgb8_rle.psd", &error);
    REQUIRE(one != nullptr);
    CHECK(!one->isGroup());
    CHECK(flat.layers.addLayered(kDir + "does_not_exist.psd", &error) == nullptr);
    CHECK(!error.empty());
}

TEST_CASE("psd layers: GIMP's layered file composes like GIMP flattens it") {
    LoupeMediaBox box;
    std::string error;
    REQUIRE(box.layers.addLayered(kDir + "gimp_layers.psd", &error) != nullptr);
    const Image img = box.composite();
    const std::vector<std::uint8_t> ref = bytesOf(kDir + "gimp_layers.composite.rgba");
    const int d = maxDiff(img, ref);
    if (d > 2) {
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const Color p = img.pixelColor(x, y);
                const std::uint8_t* e = ref.data() + (static_cast<std::size_t>(y) * 48u + static_cast<std::size_t>(x)) * 4u;
                if (std::abs(p.r - e[0]) > 2 || std::abs(p.g - e[1]) > 2 || std::abs(p.b - e[2]) > 2 || std::abs(p.a - e[3]) > 2) {
                    lmbtest::fail(__FILE__, __LINE__, "composite off by " + std::to_string(d) + ", first at " + std::to_string(x) + "," + std::to_string(y) + ": " +
                                                          std::to_string(p.r) + " " + std::to_string(p.g) + " " + std::to_string(p.b) + " " + std::to_string(p.a) + " vs " +
                                                          std::to_string(e[0]) + " " + std::to_string(e[1]) + " " + std::to_string(e[2]) + " " + std::to_string(e[3]));
                    return;
                }
            }
    }
}

TEST_CASE("psd layers: damaged files never crash (layers, effect descriptors, patterns)") {
    for (const char* name : {"layers8.psd", "effects.psd"}) {
        const std::vector<std::uint8_t> file = bytesOf(kDir + name);
        REQUIRE(!file.empty());
        std::string error;
        for (std::size_t cut = 0; cut < file.size(); cut += std::max<std::size_t>(1, file.size() / 300))
            (void)detail::decodePsdLayers(file.data(), cut, error);
        std::vector<std::uint8_t> bad = file;
        unsigned seed = 7;
        for (int round = 0; round < 300; ++round) {
            bad = file;
            for (int k = 0; k < 8; ++k) {
                seed = seed * 1103515245u + 12345u;
                bad[26 + seed % (bad.size() - 26)] = static_cast<std::uint8_t>(seed >> 16);
            }
            (void)detail::decodePsdLayers(bad.data(), bad.size(), error);
        }
    }
    // the effect descriptor and the pattern block on their own, cut and changed
    const std::vector<std::uint8_t> file = bytesOf(kDir + "effects.psd");
    for (const char* key : {"8BIMlfx2", "8BIMPatt", "8BIMlrFX"}) {
        const auto at = std::search(file.begin(), file.end(), key, key + 8);
        REQUIRE(at != file.end());
        const std::size_t start = static_cast<std::size_t>(at - file.begin()) + 12;
        const std::size_t len = (std::size_t{file[start - 4]} << 24 | std::size_t{file[start - 3]} << 16 | std::size_t{file[start - 2]} << 8) | file[start - 1];
        REQUIRE(start + len <= file.size());
        std::vector<std::uint8_t> body(file.begin() + static_cast<std::ptrdiff_t>(start), file.begin() + static_cast<std::ptrdiff_t>(start + len));
        unsigned seed = 11;
        for (int round = 0; round < 600; ++round) {
            std::vector<std::uint8_t> bad = body;
            for (int k = 0; k < 1 + round % 6; ++k) {
                seed = seed * 1103515245u + 12345u;
                bad[seed % bad.size()] = static_cast<std::uint8_t>(seed >> 16);
            }
            const std::size_t cut = round % 3 == 0 ? (seed >> 8) % (bad.size() + 1) : bad.size();
            LayerStyle st;
            std::vector<std::string> notes;
            detail::PsdPatterns pats;
            if (key[5] == 'r')
                (void)detail::readPsdLegacyEffects(bad.data(), cut, st);
            else if (key[4] == 'l')
                (void)detail::readPsdEffects(bad.data(), cut, pats, st, notes, "x");
            else
                detail::readPsdPatterns(bad.data(), cut, pats);
        }
    }
}

TEST_CASE("psd layers: layer effects (lfx2, lmfx, lrFX) become the layer style; patterns from Patt; the global light") {
    LoupeMediaBox box;
    std::string error;
    std::vector<std::string> warnings;
    Layer* root = box.layers.addLayered(kDir + "effects.psd", &error, &warnings);
    REQUIRE(root != nullptr);
    Layers& c = root->children();
    REQUIRE(c.count() == 5);
    CHECK(box.document.globalLightAngle.get() == 90.0);
    CHECK(box.document.globalLightAltitude.get() == 45.0);
    CHECK(!c[0].style().active());
    const LayerStyle& s = c[1].style();
    CHECK(s.enabled);
    // drop shadow
    CHECK(s.dropShadow.enabled);
    CHECK(s.dropShadow.blendMode == BlendMode::Multiply);
    CHECK(s.dropShadow.color == Color::fromRgb(10, 20, 30));
    CHECK(std::abs(s.dropShadow.opacity - 0.6) < 1e-9);
    CHECK(!s.dropShadow.useGlobalLight);
    CHECK(s.dropShadow.angle == 45.0 && s.dropShadow.distance == 7.0 && s.dropShadow.size == 9.0);
    CHECK(std::abs(s.dropShadow.spread - 0.2) < 1e-9 && std::abs(s.dropShadow.noise - 0.05) < 1e-9);
    CHECK(s.dropShadow.antiAliased && !s.dropShadow.layerKnocksOut);
    CHECK(s.dropShadow.contour == Contour::linear());
    // inner shadow: present but off; a gray color (100 % = black)
    CHECK(!s.innerShadow.enabled);
    CHECK(s.innerShadow.color == Color::fromRgb(0, 0, 0));
    CHECK(s.innerShadow.blendMode == BlendMode::Normal);
    // outer glow with a gradient (color + transparency stops), precise
    CHECK(s.outerGlow.enabled && s.outerGlow.useGradient);
    CHECK(s.outerGlow.blendMode == BlendMode::Screen);
    CHECK(s.outerGlow.technique == GlowTechnique::Precise);
    REQUIRE(s.outerGlow.gradient.stops.size() == 2);
    CHECK(s.outerGlow.gradient.stops[0].color == Color::fromRgba(255, 0, 0, 255));
    CHECK(s.outerGlow.gradient.stops[1].color == Color::fromRgba(0, 0, 255, 0));
    CHECK(std::abs(s.outerGlow.spread - 0.15) < 1e-9 && s.outerGlow.size == 12.0);
    CHECK(std::abs(s.outerGlow.jitter - 0.25) < 1e-9 && std::abs(s.outerGlow.range - 0.6) < 1e-9);
    CHECK(s.outerGlow.contour.points.size() > 3); // a smooth curve, sampled
    CHECK(std::abs(s.outerGlow.contour.map(128.0 / 255.0) - 200.0 / 255.0) < 0.01);
    // inner glow: an HSB color, from the center
    CHECK(s.innerGlow.enabled && !s.innerGlow.useGradient);
    CHECK(s.innerGlow.color == Color::fromRgb(0, 255, 0));
    CHECK(s.innerGlow.source == GlowSource::Center && s.innerGlow.technique == GlowTechnique::Softer);
    CHECK(s.innerGlow.blendMode == BlendMode::LinearDodge);
    // bevel & emboss with contour and texture (the pattern from the file)
    CHECK(s.bevel.enabled);
    CHECK(s.bevel.style == BevelStyle::PillowEmboss && s.bevel.technique == BevelTechnique::ChiselSoft);
    CHECK(s.bevel.direction == BevelDirection::Down);
    CHECK(std::abs(s.bevel.depth - 2.5) < 1e-9 && s.bevel.size == 8.0 && s.bevel.soften == 2.0);
    CHECK(s.bevel.angle == 30.0 && s.bevel.altitude == 40.0 && s.bevel.useGlobalLight);
    CHECK(s.bevel.highlightColor == Color::fromRgb(255, 255, 200) && s.bevel.shadowColor == Color::fromRgb(40, 0, 0));
    CHECK(std::abs(s.bevel.highlightOpacity - 0.7) < 1e-9 && std::abs(s.bevel.shadowOpacity - 0.65) < 1e-9);
    CHECK(s.bevel.contourEnabled && std::abs(s.bevel.contourRange - 0.7) < 1e-9);
    CHECK(s.bevel.textureEnabled && s.bevel.textureInvert && !s.bevel.texture.linkWithLayer);
    CHECK(std::abs(s.bevel.textureDepth + 1.5) < 1e-9 && std::abs(s.bevel.texture.scale - 2.0) < 1e-9);
    REQUIRE(s.bevel.texture.pattern != nullptr);
    CHECK(s.bevel.texture.pattern->width() == 8 && s.bevel.texture.pattern->height() == 4);
    CHECK(s.bevel.texture.pattern->pixelColor(1, 1) == Color::fromRgb(30, 60, 200));
    CHECK(s.bevel.texture.pattern->pixelColor(7, 0).a == 0); // the user-mask channel: transparency
    // satin, color / gradient / pattern overlay, stroke
    CHECK(s.satin.enabled && s.satin.blendMode == BlendMode::Overlay && !s.satin.invert);
    CHECK(s.satin.angle == -60.0 && s.satin.distance == 6.0 && s.satin.size == 10.0);
    CHECK(s.colorOverlay.enabled && s.colorOverlay.blendMode == BlendMode::Color && s.colorOverlay.color == Color::fromRgb(200, 100, 50));
    CHECK(s.gradientOverlay.enabled && s.gradientOverlay.blendMode == BlendMode::SoftLight);
    CHECK(s.gradientOverlay.fill.style == GradientStyle::Diamond && s.gradientOverlay.fill.reverse && s.gradientOverlay.fill.dither);
    CHECK(std::abs(s.gradientOverlay.fill.scale - 0.8) < 1e-9 && !s.gradientOverlay.fill.alignWithLayer);
    CHECK(std::abs(s.gradientOverlay.fill.offsetX - 0.1) < 1e-9 && std::abs(s.gradientOverlay.fill.offsetY + 0.2) < 1e-9);
    REQUIRE(s.gradientOverlay.fill.gradient.stops.size() == 3);
    CHECK(s.gradientOverlay.fill.gradient.stops[1].color.r == 255 && s.gradientOverlay.fill.gradient.stops[1].color.a == 191); // 75 % opacity halfway
    CHECK(s.patternOverlay.enabled && s.patternOverlay.fill.pattern == s.bevel.texture.pattern);
    CHECK(std::abs(s.patternOverlay.fill.scale - 1.5) < 1e-9 && s.patternOverlay.fill.offsetX == 3.0 && s.patternOverlay.fill.offsetY == 4.0);
    CHECK(s.stroke.enabled && s.stroke.position == StrokePosition::Center && s.stroke.fillType == FillType::Gradient && s.stroke.size == 5.0);
    CHECK(s.stroke.gradient.gradient.stops.front().color == Color::fromRgb(255, 255, 0));
    // lmfx: both drop shadows (the panel's top one, red, drawn above the blue); fill opacity (iOpa)
    const LayerStyle& m = c[2].style();
    CHECK(m.dropShadow.enabled && m.dropShadow.color == Color::fromRgb(0, 0, 255) && m.dropShadow.distance == 8.0);
    REQUIRE(m.moreDropShadows.size() == 1);
    CHECK(m.moreDropShadows[0].enabled && m.moreDropShadows[0].color == Color::fromRgb(255, 0, 0) && m.moreDropShadows[0].distance == 4.0);
    CHECK(std::abs(m.fillOpacity - 102.0 / 255.0) < 1e-9);
    // the old format (lrFX)
    const LayerStyle& o = c[3].style();
    CHECK(o.active());
    CHECK(o.dropShadow.enabled && o.dropShadow.size == 6.0 && o.dropShadow.distance == 7.0 && o.dropShadow.angle == 135.0);
    CHECK(std::abs(o.dropShadow.spread - 0.2) < 1e-9 && o.dropShadow.blendMode == BlendMode::Multiply && !o.dropShadow.useGlobalLight);
    CHECK(o.dropShadow.color == Color::fromRgb(10, 20, 30) && std::abs(o.dropShadow.opacity - 191.0 / 255.0) < 1e-9);
    CHECK(o.outerGlow.enabled && o.outerGlow.size == 9.0 && o.outerGlow.color == Color::fromRgb(255, 255, 0));
    CHECK(o.outerGlow.blendMode == BlendMode::Screen && std::abs(o.outerGlow.opacity - 128.0 / 255.0) < 1e-9);
    CHECK(o.innerGlow.enabled && o.innerGlow.source == GlowSource::Center && o.innerGlow.color == Color::fromRgb(0, 0, 250));
    CHECK(o.bevel.enabled && o.bevel.style == BevelStyle::Emboss && o.bevel.angle == 60.0 && o.bevel.size == 3.0);
    CHECK(o.bevel.direction == BevelDirection::Down && o.bevel.highlightColor == Color::fromRgb(250, 250, 250));
    CHECK(o.bevel.shadowMode == BlendMode::Multiply && std::abs(o.bevel.highlightOpacity - 200.0 / 255.0) < 1e-9);
    CHECK(o.colorOverlay.enabled && o.colorOverlay.color == Color::fromRgb(0, 255, 0) && o.colorOverlay.blendMode == BlendMode::Overlay);
    CHECK(!o.innerShadow.enabled && !o.stroke.enabled);
    // a cut lrFX block: not read, noted
    CHECK(!c[4].style().active());
    auto noted = [&](const char* what) {
        return std::find_if(warnings.begin(), warnings.end(), [&](const std::string& w) { return w.find(what) != std::string::npos; }) != warnings.end();
    };
    CHECK(!noted("several effects"));
    CHECK(noted("\"Broken\""));
    CHECK(!noted("\"Old\""));
    CHECK(!noted("\"Effects\""));
    // drawn: the drop shadow and stroke reach outside the square
    const Image pic = box.composite();
    c[1].setStyle(LayerStyle());
    CHECK(pic.pixelColor(31, 31) != box.composite().pixelColor(31, 31));
}
