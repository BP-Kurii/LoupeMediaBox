// Layer styles: each of Photoshop's effects, checked by where it puts its pixels.

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "box_impl.h"
#include "lmb/loupe_media_box.h"
#include "lmbtest.h"

using namespace lmb;

namespace {
// a 120 x 120 document with a 40 x 40 square at (40, 40) on a transparent layer
struct Scene {
    LoupeMediaBox box;
    Layer* layer;
    explicit Scene(Color fill = Color::fromRgb(255, 255, 255)) {
        box.document.setSize({120, 120});
        layer = &box.layers.add();
        layer->setImage(square(fill));
    }
    static Image square(Color fill) {
        Image img(120, 120);
        for (int y = 40; y < 80; ++y)
            for (int x = 40; x < 80; ++x)
                img.setPixelColor(x, y, fill);
        return img;
    }
    Color at(int x, int y) const { return box.composite().pixelColor(x, y); }
};

int luminance(Color c) { return (c.r * 299 + c.g * 587 + c.b * 114) / 1000; }
} // namespace

TEST_CASE("layer style: none by default; a switched-off style draws exactly the layer") {
    Scene s;
    CHECK(!s.layer->style().active());
    const Image before = s.box.composite();
    LayerStyle st;
    st.dropShadow.enabled = true;
    st.enabled = false; // (all off)
    s.layer->setStyle(st);
    const Image after = s.box.composite();
    CHECK(before.pixelColor(60, 60) == after.pixelColor(60, 60));
    CHECK(after.pixelColor(85, 85).a == 0);
}

TEST_CASE("layer style: drop shadow away from the light, size, global light, knock-out") {
    Scene s;
    LayerStyle st;
    st.dropShadow.enabled = true;
    st.dropShadow.opacity = 1.0;
    st.dropShadow.blendMode = BlendMode::Normal;
    st.dropShadow.distance = 10;
    st.dropShadow.size = 0;
    st.dropShadow.angle = 120; // light from the upper left: the shadow goes down right
    s.layer->setStyle(st);
    CHECK(s.at(84, 86).a > 200); // (+5, +8.7)
    CHECK(s.at(84, 86).r < 30);  // black
    CHECK(s.at(36, 36).a == 0);  // not on the light's side
    CHECK(s.at(60, 60) == Color::fromRgb(255, 255, 255)); // the layer on top
    st.dropShadow.size = 12; // a soft shadow fades out
    s.layer->setStyle(st);
    CHECK(s.at(84, 86).a < 255);
    CHECK(s.at(84, 86).a > s.at(88, 93).a);
    st.dropShadow.size = 0; // the global light turns it
    s.layer->setStyle(st);
    s.box.document.globalLightAngle = 300.0; // light from the lower right
    CHECK(s.at(36, 32).a > 200);
    CHECK(s.at(84, 86).a == 0);
    st.dropShadow.useGlobalLight = false; // its own angle again
    s.layer->setStyle(st);
    CHECK(s.at(84, 86).a > 200);
    st.fillOpacity = 0.0; // fill opacity 0: no shadow under the layer, unless asked for
    s.layer->setStyle(st);
    CHECK(s.at(70, 70).a == 0);
    st.dropShadow.layerKnocksOut = false;
    s.layer->setStyle(st);
    CHECK(s.at(70, 70).a > 200);
}

TEST_CASE("layer style: stroke outside, inside and centered; fill opacity keeps the stroke; shape burst") {
    Scene s;
    LayerStyle st;
    st.stroke.enabled = true;
    st.stroke.size = 4;
    st.stroke.color = Color::fromRgb(0, 0, 255);
    s.layer->setStyle(st);
    CHECK(s.at(38, 60) == Color::fromRgb(0, 0, 255)); // outside
    CHECK(s.at(34, 60).a == 0);
    CHECK(s.at(42, 60) == Color::fromRgb(255, 255, 255));
    st.stroke.position = StrokePosition::Inside;
    s.layer->setStyle(st);
    CHECK(s.at(38, 60).a == 0);
    CHECK(s.at(41, 60) == Color::fromRgb(0, 0, 255));
    CHECK(s.at(46, 60) == Color::fromRgb(255, 255, 255));
    st.stroke.position = StrokePosition::Center;
    s.layer->setStyle(st);
    CHECK(s.at(39, 60) == Color::fromRgb(0, 0, 255));
    CHECK(s.at(40, 60) == Color::fromRgb(0, 0, 255));
    CHECK(s.at(43, 60) == Color::fromRgb(255, 255, 255));
    st.stroke.position = StrokePosition::Outside;
    st.fillOpacity = 0.0;
    s.layer->setStyle(st);
    CHECK(s.at(60, 60).a == 0);
    CHECK(s.at(38, 60) == Color::fromRgb(0, 0, 255));
    st.stroke.fillType = FillType::Gradient; // shape burst: from the outer edge inwards
    st.stroke.gradient.gradient = Gradient::between(Color::fromRgb(255, 0, 0), Color::fromRgb(0, 255, 0));
    st.stroke.gradient.style = GradientStyle::ShapeBurst;
    st.stroke.size = 8;
    s.layer->setStyle(st);
    CHECK(s.at(32, 60).r > s.at(32, 60).g);
    CHECK(s.at(39, 60).g > s.at(39, 60).r);
}

TEST_CASE("layer style: overlays replace the color (color, gradient, pattern), inside the shape only") {
    Scene s;
    LayerStyle st;
    st.colorOverlay.enabled = true;
    st.colorOverlay.color = Color::fromRgb(255, 0, 0);
    s.layer->setStyle(st);
    CHECK(s.at(60, 60) == Color::fromRgb(255, 0, 0));
    CHECK(s.at(30, 30).a == 0);
    st.colorOverlay.enabled = false;
    st.gradientOverlay.enabled = true; // black (start) to white, 90 degrees: upwards
    st.gradientOverlay.fill.gradient = Gradient::between(Color::fromRgb(0, 0, 0), Color::fromRgb(255, 255, 255));
    s.layer->setStyle(st);
    CHECK(luminance(s.at(60, 41)) > 200);
    CHECK(luminance(s.at(60, 78)) < 55);
    st.gradientOverlay.fill.style = GradientStyle::Radial; // the middle is the start
    s.layer->setStyle(st);
    CHECK(luminance(s.at(60, 60)) < 30);
    CHECK(luminance(s.at(41, 41)) > luminance(s.at(50, 50)));
    st.gradientOverlay.enabled = false;
    st.patternOverlay.enabled = true;
    auto pattern = std::make_shared<Image>(2, 2);
    pattern->setPixelColor(0, 0, Color::fromRgb(255, 0, 0));
    pattern->setPixelColor(1, 1, Color::fromRgb(255, 0, 0));
    pattern->setPixelColor(1, 0, Color::fromRgb(0, 0, 255));
    pattern->setPixelColor(0, 1, Color::fromRgb(0, 0, 255));
    st.patternOverlay.fill.pattern = pattern;
    s.layer->setStyle(st);
    CHECK(s.at(60, 60) == Color::fromRgb(255, 0, 0));
    CHECK(s.at(61, 60) == Color::fromRgb(0, 0, 255));
}

TEST_CASE("layer style: outer and inner glow, inner shadow, satin") {
    Scene s;
    LayerStyle st;
    st.outerGlow.enabled = true;
    st.outerGlow.blendMode = BlendMode::Normal;
    st.outerGlow.opacity = 1.0;
    st.outerGlow.size = 10;
    st.outerGlow.technique = GlowTechnique::Precise;
    s.layer->setStyle(st);
    CHECK(s.at(38, 60).a > s.at(34, 60).a);
    CHECK(s.at(34, 60).a > 0);
    CHECK(s.at(25, 60).a == 0);
    st.outerGlow.technique = GlowTechnique::Softer;
    s.layer->setStyle(st);
    CHECK(s.at(37, 60).a > 0);
    st.outerGlow.enabled = false;
    st.innerGlow.enabled = true; // edge: yellow near the edge, the middle unchanged
    st.innerGlow.blendMode = BlendMode::Normal;
    st.innerGlow.opacity = 1.0;
    st.innerGlow.color = Color::fromRgb(255, 255, 0);
    st.innerGlow.size = 8;
    s.layer->setStyle(st);
    CHECK(s.at(41, 60).b < 100);
    CHECK(s.at(60, 60) == Color::fromRgb(255, 255, 255));
    st.innerGlow.source = GlowSource::Center; // the other way round
    s.layer->setStyle(st);
    CHECK(s.at(60, 60).b < 100);
    CHECK(s.at(40, 60).b > 200);
    st.innerGlow.enabled = false;
    st.innerShadow.enabled = true; // dark along the edges facing the light (top left)
    st.innerShadow.opacity = 1.0;
    st.innerShadow.blendMode = BlendMode::Normal;
    st.innerShadow.distance = 6;
    st.innerShadow.size = 0;
    s.layer->setStyle(st);
    CHECK(luminance(s.at(42, 60)) < 60);
    CHECK(luminance(s.at(77, 60)) > 240);
    CHECK(s.at(30, 30).a == 0);
    st.innerShadow.enabled = false;
    st.satin.enabled = true;
    st.satin.opacity = 1.0;
    s.layer->setStyle(st);
    int minL = 255, maxL = 0;
    for (int x = 41; x < 79; ++x) {
        minL = std::min(minL, luminance(s.at(x, 60)));
        maxL = std::max(maxL, luminance(s.at(x, 60)));
    }
    CHECK(maxL - minL > 40); // (bands across the shape)
}

TEST_CASE("layer style: bevel & emboss lights the edges facing the light; styles, techniques and direction") {
    Scene s(Color::fromRgb(128, 128, 128)); // a mid gray square shows both
    LayerStyle st;
    st.bevel.enabled = true;
    st.bevel.size = 8;
    st.bevel.highlightOpacity = st.bevel.shadowOpacity = 1.0;
    s.layer->setStyle(st);
    const int topLeft = luminance(s.at(42, 60)), bottomRight = luminance(s.at(77, 60)), middle = luminance(s.at(60, 60));
    CHECK(topLeft > middle + 30);
    CHECK(bottomRight < middle - 30);
    CHECK(std::abs(middle - 128) < 4);
    st.bevel.direction = BevelDirection::Down;
    s.layer->setStyle(st);
    CHECK(luminance(s.at(42, 60)) < middle - 30);
    st.bevel.direction = BevelDirection::Up;
    st.bevel.style = BevelStyle::OuterBevel; // outside the shape
    s.layer->setStyle(st);
    CHECK(s.at(36, 60).a > 0);
    CHECK(std::abs(luminance(s.at(46, 60)) - 128) < 4);
    for (BevelStyle bs : {BevelStyle::Emboss, BevelStyle::PillowEmboss, BevelStyle::StrokeEmboss})
        for (BevelTechnique t : {BevelTechnique::Smooth, BevelTechnique::ChiselHard, BevelTechnique::ChiselSoft}) {
            st.bevel.style = bs;
            st.bevel.technique = t;
            st.stroke.enabled = bs == BevelStyle::StrokeEmboss;
            s.layer->setStyle(st);
            CHECK(s.box.composite().width() == 120); // (each combination renders)
        }
}

TEST_CASE("layer style: effects follow the mask; layer opacity applies to them; zoomed out and turned") {
    Scene s;
    LayerStyle st;
    st.stroke.enabled = true;
    st.stroke.size = 3;
    st.stroke.color = Color::fromRgb(0, 0, 255);
    s.layer->setStyle(st);
    Image mask(120, 120);
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 60; ++x)
            mask.setPixelColor(x, y, Color::fromRgb(255, 255, 255)); // the left half
    s.layer->setMask(mask);
    CHECK(s.at(61, 60) == Color::fromRgb(0, 0, 255)); // the stroke along the mask's cut
    CHECK(s.at(70, 60).a == 0);
    s.layer->opacity = 0.5;
    CHECK(std::abs(s.at(38, 60).a - 128) <= 2);
    s.layer->opacity = 1.0;
    s.box.setViewportSize({60, 60}); // the view below 100 % and a turned layer
    s.box.zoom.factor = 0.5;
    Image view(60, 60);
    s.box.render({view.data(), 60, 60, view.stride()});
    s.layer->transform.angle = 30.0;
    s.box.render({view.data(), 60, 60, view.stride()});
    CHECK(s.box.composite().width() == 120);
}

TEST_CASE("layer style: JSON round trip; .lmb keeps it (patterns too) and the global light") {
    LayerStyle st;
    st.dropShadow.enabled = true;
    st.dropShadow.contour = Contour::ring();
    st.outerGlow.enabled = true;
    st.outerGlow.useGradient = true;
    st.outerGlow.gradient = Gradient::between(Color::fromRgba(1, 2, 3, 4), Color::fromRgb(9, 8, 7));
    st.innerGlow.source = GlowSource::Center;
    st.bevel.enabled = true;
    st.bevel.style = BevelStyle::PillowEmboss;
    st.bevel.technique = BevelTechnique::ChiselSoft;
    st.bevel.textureEnabled = true;
    st.gradientOverlay.enabled = true;
    st.gradientOverlay.fill.style = GradientStyle::Diamond;
    st.stroke.enabled = true;
    st.stroke.fillType = FillType::Pattern;
    auto pattern = std::make_shared<Image>(3, 2);
    pattern->setPixelColor(1, 1, Color::fromRgb(10, 20, 30));
    st.stroke.pattern.pattern = pattern;
    st.fillOpacity = 0.25;
    std::vector<Pattern> patterns;
    const std::string json = layerStyleToJson(st, &patterns);
    REQUIRE(patterns.size() == 1);
    LayerStyle back;
    REQUIRE(layerStyleFromJson(json, back, patterns));
    CHECK(back == st);
    std::string error;
    CHECK(!layerStyleFromJson("[1, 2]", back, {}, &error));
    CHECK(!error.empty());
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "lmb_test_style";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    Scene a;
    a.layer->setStyle(st);
    a.box.document.globalLightAngle = 45.0;
    REQUIRE(a.box.document.save((dir / "style.lmb").string(), {}, &error));
    LoupeMediaBox b;
    std::vector<std::string> warnings;
    REQUIRE(b.document.load((dir / "style.lmb").string(), &error, &warnings));
    REQUIRE(b.layers.count() == 1);
    const LayerStyle& loaded = b.layers[0].style();
    REQUIRE(loaded.stroke.pattern.pattern != nullptr);
    CHECK(loaded.stroke.pattern.pattern->pixelColor(1, 1) == Color::fromRgb(10, 20, 30));
    LayerStyle cmp = loaded;
    cmp.stroke.pattern.pattern = st.stroke.pattern.pattern; // (another image object)
    CHECK(cmp == st);
    CHECK(b.document.globalLightAngle.get() == 45.0);
}

TEST_CASE("layer style: the schema for dialogs and values by path") {
    const auto schema = layerStyleSchema();
    REQUIRE(schema.size() == 11); // the general settings + 10 effects
    CHECK(schema[0].key.empty());
    int fields = 0;
    LayerStyle st;
    for (const LayerStyleSection& sec : schema)
        for (const LayerStyleField& f : sec.fields) {
            ++fields;
            const std::string path = sec.key.empty() ? f.key : sec.key + "." + f.key;
            CHECK(!layerStyleValue(st, path).empty()); // every schema field exists in the style
            if (f.type == "enum")
                CHECK(!f.options.empty());
        }
    CHECK(fields > 100);
    CHECK(layerStyleValue(st, "dropShadow.distance") == "5");
    CHECK(setLayerStyleValue(st, "dropShadow.distance", "12.5"));
    CHECK(st.dropShadow.distance == 12.5);
    CHECK(setLayerStyleValue(st, "gradientOverlay.fill.style", "\"Diamond\""));
    CHECK(st.gradientOverlay.fill.style == GradientStyle::Diamond);
    CHECK(setLayerStyleValue(st, "stroke.color", "\"#00ff0080\""));
    CHECK(st.stroke.color == Color::fromRgba(0, 255, 0, 128));
    CHECK(setLayerStyleValue(st, "fillOpacity", "0.5"));
    CHECK(st.fillOpacity == 0.5);
    CHECK(!setLayerStyleValue(st, "dropShadow.nothing", "1"));
    CHECK(layerStyleValue(st, "nope").empty());
    CHECK(contourPresets().size() == 10);
    CHECK(gradientPresets().size() >= 5);
    CHECK(layerStyleSchemaJson().find("\"contours\"") != std::string::npos);
}

TEST_CASE("layer style: built-in patterns: seamless gray tiles, by name in JSON and values, the default") {
    const auto& presets = patternPresets();
    REQUIRE(presets.size() >= 8);
    CHECK(&patternPresets() == &presets); // made once
    for (const auto& [name, p] : presets) {
        REQUIRE(p != nullptr);
        CHECK(!p->isNull());
        bool varies = false;
        for (int y = 0; y < p->height(); ++y)
            for (int x = 0; x < p->width(); ++x) {
                const Color c = p->pixelColor(x, y);
                CHECK(c.a == 255);
                CHECK((c.r == c.g && c.g == c.b));
                varies = varies || !(c == p->pixelColor(0, 0));
            }
        CHECK(varies);
    }
    LayerStyle st;
    CHECK(st.patternOverlay.fill.pattern == defaultPattern());
    CHECK(layerStyleValue(st, "patternOverlay.fill.pattern") == "\"" + presets.front().first + "\"");
    CHECK(setLayerStyleValue(st, "stroke.pattern.pattern", "\"Bricks\""));
    REQUIRE(st.stroke.pattern.pattern != nullptr);
    CHECK(layerStyleValue(st, "stroke.pattern.pattern") == "\"Bricks\"");
    // by name through JSON without a pattern list; a custom pattern keeps its place on a value change
    std::vector<Pattern> patterns;
    LayerStyle back;
    REQUIRE(layerStyleFromJson(layerStyleToJson(st, &patterns), back, patterns));
    CHECK(patterns.empty());
    CHECK(back == st);
    auto own = std::make_shared<Image>(2, 2);
    st.bevel.texture.pattern = own;
    CHECK(setLayerStyleValue(st, "bevel.texture.scale", "2"));
    CHECK(st.bevel.texture.pattern == own);
    CHECK(layerStylePattern(st, "bevel.texture.pattern") == own);
    CHECK(setLayerStylePattern(st, "patternOverlay.fill.pattern", own) && st.patternOverlay.fill.pattern == own);
    CHECK(!setLayerStylePattern(st, "dropShadow.color", own));
    CHECK(layerStylePattern(st, "nope") == nullptr);
    CHECK(setLayerStyleValue(st, "bevel.texture.pattern", "null"));
    CHECK(st.bevel.texture.pattern == nullptr);
    bool listed = false;
    for (const LayerStyleSection& sec : layerStyleSchema())
        for (const LayerStyleField& f : sec.fields)
            if (f.type == "pattern")
                listed = f.options.size() == presets.size();
    CHECK(listed);
}

TEST_CASE("layer style: onLayerStyleChange fires once per change") {
    Scene s;
    int changes = 0;
    s.box.onLayerStyleChange.connect([&](Layer&) { ++changes; });
    LayerStyle st;
    st.colorOverlay.enabled = true;
    s.layer->setStyle(st);
    s.layer->setStyle(st); // (the same: nothing)
    CHECK(changes == 1);
}

TEST_CASE("layer style: on a group the effects follow its children composed; cached; children changes and fill opacity") {
    LoupeMediaBox box;
    box.document.setSize({120, 120});
    Layer& g = box.layers.addGroup("Group");
    auto half = [](int x0, int x1, Color c) {
        Image img(120, 120);
        for (int y = 40; y < 80; ++y)
            for (int x = x0; x < x1; ++x)
                img.setPixelColor(x, y, c);
        return img;
    };
    Layer& a = g.children().add();
    a.setImage(half(40, 60, Color::fromRgb(255, 0, 0)));
    Layer& b = g.children().add();
    b.setImage(half(60, 80, Color::fromRgb(0, 255, 0)));
    LayerStyle st;
    st.stroke.enabled = true;
    st.stroke.size = 3;
    st.stroke.position = StrokePosition::Inside;
    st.stroke.color = Color::fromRgb(0, 0, 255);
    g.setStyle(st);
    Image pic = box.composite();
    CHECK(pic.pixelColor(41, 60) == Color::fromRgb(0, 0, 255)); // the outer edge of both together
    CHECK(pic.pixelColor(78, 60) == Color::fromRgb(0, 0, 255));
    CHECK(pic.pixelColor(59, 60) == Color::fromRgb(255, 0, 0)); // no stroke where the children meet
    CHECK(pic.pixelColor(61, 60) == Color::fromRgb(0, 255, 0));
    CHECK(pic.pixelColor(36, 60).a == 0);
    // the view draws them too, zoomed in and out (the effects are made once for the document)
    box.setViewportSize({240, 240});
    box.zoom.factor = 2.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    Image view(240, 240);
    box.render({view.data(), 240, 240, view.stride()});
    CHECK(view.pixelColor(2 * 41, 2 * 60) == Color::fromRgb(0, 0, 255));
    CHECK(view.pixelColor(2 * 59, 2 * 60) == Color::fromRgb(255, 0, 0));
    const std::uint64_t version = detail::LayerAccess::renderVersion(g);
    box.zoom.factor = 0.5;
    box.render({view.data(), 240, 240, view.stride()});
    CHECK(detail::LayerAccess::renderVersion(g) == version); // (no new effects for another zoom)
    // a child moves: the effects follow
    b.transform.x = 20.0;
    pic = box.composite();
    CHECK(pic.pixelColor(97, 60) == Color::fromRgb(0, 0, 255));
    CHECK(pic.pixelColor(85, 60) == Color::fromRgb(0, 255, 0));
    CHECK(pic.pixelColor(58, 60) == Color::fromRgb(0, 0, 255)); // a's right edge is an outer edge now
    CHECK(pic.pixelColor(70, 60).a == 0);
    CHECK(detail::LayerAccess::renderVersion(g) != version);
    // fill opacity 0: only the effects stay (the group's children are hidden)
    st.fillOpacity = 0.0;
    g.setStyle(st);
    pic = box.composite();
    CHECK(pic.pixelColor(41, 60) == Color::fromRgb(0, 0, 255));
    CHECK(pic.pixelColor(50, 60).a == 0);
    // painting into a child (a partial frame would miss the effects' change): the view follows
    box.zoom.factor = 1.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    const Color blue = Color::fromRgb(0, 0, 255);
    box.render({view.data(), 240, 240, view.stride()});
    CHECK(view.pixelColor(41, 30) != blue);
    CHECK(view.pixelColor(50, 41) == blue);
    if (Image* px = a.lockPixels()) {
        for (int y = 20; y < 40; ++y)
            for (int x = 40; x < 60; ++x)
                px->setPixelColor(x, y, Color::fromRgb(255, 0, 0));
        a.unlockPixels({40, 20, 20, 20});
    }
    box.render({view.data(), 240, 240, view.stride()});
    CHECK(view.pixelColor(41, 30) == Color::fromRgb(0, 0, 255)); // the stroke along the new edge
    CHECK(view.pixelColor(50, 41) != blue);                       // (fill opacity 0: the old top edge is gone)
    // a styled group inside a styled group
    st.fillOpacity = 1.0;
    g.setStyle(st);
    Layer& outer = box.layers.addGroup("Outer");
    REQUIRE(g.moveTo(outer.children(), 0));
    LayerStyle os;
    os.stroke.enabled = true;
    os.stroke.size = 2;
    os.stroke.color = Color::fromRgb(255, 255, 0);
    outer.setStyle(os);
    pic = box.composite();
    CHECK(pic.pixelColor(39, 60) == Color::fromRgb(255, 255, 0)); // the outer group's stroke, outside
    CHECK(pic.pixelColor(41, 60) == Color::fromRgb(0, 0, 255));   // the inner group's, inside
}

TEST_CASE("layer style: vector layers zoomed in get sharper effects (the drawing at a higher scale)") {
    LoupeMediaBox box;
    box.document.setSize({120, 120});
    Layer& l = box.layers.add();
    const std::string svg = R"(<svg xmlns="http://www.w3.org/2000/svg" width="120" height="120">)"
                            R"(<circle cx="60" cy="60" r="20" fill="white"/></svg>)";
    REQUIRE(l.loadFromMemory(svg.data(), svg.size()));
    REQUIRE(l.isVector());
    LayerStyle st;
    st.stroke.enabled = true;
    st.stroke.size = 3;
    st.stroke.position = StrokePosition::Inside;
    st.stroke.color = Color::fromRgb(0, 0, 255);
    l.setStyle(st);
    box.setViewportSize({240, 240});
    box.zoom.factor = 8.0;
    box.zoom.offsetX = -320.0; // image x 40 at the left edge
    box.zoom.offsetY = -360.0; // image y 60 in the middle
    Image view(240, 240);
    for (int i = 0; i < 3; ++i)
        box.render({view.data(), 240, 240, view.stride()});
    // along y = 60 the stroke ends at x = 43 (screen 24): blue -> white within a pixel or two
    int between = 0, blue = 0;
    for (int x = 8; x < 72; ++x) {
        const Color c = view.pixelColor(x, 120);
        if (c.r < 20 && c.b > 235)
            ++blue;
        else if (!(c.r > 235 && c.b > 235))
            ++between;
    }
    CHECK(blue >= 12);
    CHECK(between <= 3);
    // zoomed out the effects are made at 100 % again
    box.zoom.factor = 1.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    box.render({view.data(), 240, 240, view.stride()});
    CHECK(view.pixelColor(41, 60) == Color::fromRgb(0, 0, 255));
}

TEST_CASE("layer style: painting makes the effects again only around the change, like all at once") {
    LayerStyle st;
    st.dropShadow.enabled = true;
    st.dropShadow.distance = 6;
    st.dropShadow.size = 7;
    st.dropShadow.noise = 0.3;
    st.outerGlow.enabled = true;
    st.outerGlow.size = 5;
    st.innerGlow.enabled = true;
    st.innerGlow.technique = GlowTechnique::Precise;
    st.innerGlow.useGradient = true;
    st.innerGlow.jitter = 0.4;
    st.innerShadow.enabled = true;
    st.satin.enabled = true;
    st.patternOverlay.enabled = true;
    st.patternOverlay.opacity = 0.4;
    st.patternOverlay.fill.linkWithLayer = false;
    st.stroke.enabled = true;
    st.stroke.size = 3;
    st.stroke.fillType = FillType::Pattern;
    st.bevel.enabled = true;
    st.bevel.size = 6;
    st.bevel.soften = 2;
    st.bevel.textureEnabled = true;
    auto paint = [](Layer& l, int x0, int y0, int w, int h, Color c) {
        Image* px = l.lockPixels();
        REQUIRE(px != nullptr);
        for (int y = y0; y < y0 + h; ++y)
            for (int x = x0; x < x0 + w; ++x)
                px->setPixelColor(x, y, c);
        l.unlockPixels({x0, y0, w, h});
    };
    LoupeMediaBox box;
    box.document.setSize({200, 160});
    Layer& l = box.layers.add();
    Image img(200, 160);
    for (int y = 30; y < 130; ++y)
        for (int x = 30; x < 170; ++x)
            img.setPixelColor(x, y, Color::fromRgb(200, 120, 40));
    l.setImage(img);
    l.setStyle(st);
    box.setViewportSize({200, 160});
    box.zoom.factor = 1.0;
    box.zoom.offsetX = 0;
    box.zoom.offsetY = 0;
    Image view(200, 160);
    box.render({view.data(), 200, 160, view.stride()});
    const detail::StyleCache* made = detail::LayerAccess::style(l);
    REQUIRE(made != nullptr);
    // two strokes (a hole and a bump), then the view
    paint(l, 60, 50, 12, 10, Color::fromRgba(0, 0, 0, 0));
    paint(l, 75, 25, 15, 8, Color::fromRgb(30, 200, 90));
    box.render({view.data(), 200, 160, view.stride()});
    CHECK(detail::LayerAccess::style(l) == made); // (the same effects, made again in part)
    // the same pixels in a fresh box: all effects at once
    LoupeMediaBox ref;
    ref.document.setSize({200, 160});
    Layer& r = ref.layers.add();
    r.setImage(l.image());
    r.setStyle(st);
    ref.setViewportSize({200, 160});
    ref.zoom.factor = 1.0;
    ref.zoom.offsetX = 0;
    ref.zoom.offsetY = 0;
    Image want(200, 160);
    ref.render({want.data(), 200, 160, want.stride()});
    int worst = 0;
    for (int y = 0; y < 160; ++y)
        for (int x = 0; x < 200; ++x) {
            const Color a = view.pixelColor(x, y), b = want.pixelColor(x, y);
            worst = std::max({worst, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b), std::abs(a.a - b.a)});
        }
    CHECK(worst <= 2);
    // the hole has its inner effects now (a stroke around it, inside the shape)
    CHECK(view.pixelColor(65, 55) != want.pixelColor(100, 100));
    // a gradient aligned with the layer depends on the whole shape: all again
    st.gradientOverlay.enabled = true;
    l.setStyle(st);
    box.render({view.data(), 200, 160, view.stride()});
    made = detail::LayerAccess::style(l);
    paint(l, 40, 100, 5, 5, Color::fromRgba(0, 0, 0, 0));
    box.render({view.data(), 200, 160, view.stride()});
    CHECK(detail::LayerAccess::style(l) != made);
}

TEST_CASE("layer style: more of a kind: drawn above the first in order; JSON, paths, schema") {
    Scene s;
    LayerStyle st;
    st.stroke.enabled = true;
    st.stroke.size = 6;
    st.stroke.color = Color::fromRgb(0, 0, 255);
    StrokeEffect thin; // a second, narrower stroke above the first
    thin.enabled = true;
    thin.size = 2;
    thin.color = Color::fromRgb(255, 0, 0);
    st.moreStrokes.push_back(thin);
    s.layer->setStyle(st);
    CHECK(s.at(39, 60) == Color::fromRgb(255, 0, 0)); // the second stroke wins next to the edge
    CHECK(s.at(36, 60) == Color::fromRgb(0, 0, 255)); // the first reaches further
    CHECK(s.at(32, 60).a == 0);
    // two drop shadows, both drawn; only the extra one on: still a style
    LayerStyle two;
    ShadowEffect a, b;
    a.enabled = b.enabled = true;
    a.angle = b.angle = 0.0; // (light from the right: shadows go left)
    a.useGlobalLight = b.useGlobalLight = false;
    a.size = b.size = 0;
    a.opacity = b.opacity = 1.0;
    a.blendMode = b.blendMode = BlendMode::Normal;
    a.distance = 10;
    b.distance = 25;
    a.color = Color::fromRgb(255, 0, 0);
    b.color = Color::fromRgb(0, 255, 0);
    b.angle = 90.0; // (b goes down)
    two.moreDropShadows = {a, b};
    CHECK(two.active());
    s.layer->setStyle(two);
    CHECK(s.at(35, 60).r > 200 && s.at(35, 60).g < 50); // a: 10 px left
    CHECK(s.at(60, 95).g > 200 && s.at(60, 95).r < 50); // b: 25 px down
    two.moreDropShadows[1].angle = 0.0;                  // both left: b is above a
    s.layer->setStyle(two);
    CHECK(s.at(35, 60).g > 200 && s.at(35, 60).r < 50);
    CHECK(s.at(20, 60).g > 200);
    // JSON round trip, values by path, patterns of extra strokes
    LayerStyle all = st;
    all.moreDropShadows = {a, b};
    all.moreInnerShadows.push_back(ShadowEffect{});
    all.moreInnerShadows.back().layerKnocksOut = false;
    all.moreInnerShadows.back().spread = 0.3;
    all.moreColorOverlays.push_back({true, BlendMode::Multiply, Color::fromRgb(1, 2, 3), 0.5});
    all.moreGradientOverlays.push_back(GradientOverlayEffect{});
    all.moreGradientOverlays.back().fill.angle = 33.0;
    all.moreStrokes.back().fillType = FillType::Pattern;
    all.moreStrokes.back().pattern.pattern = patternPresets()[1].second;
    std::vector<Pattern> pats;
    const std::string json = layerStyleToJson(all, &pats);
    LayerStyle back;
    REQUIRE(layerStyleFromJson(json, back, pats));
    CHECK(back == all);
    CHECK_EQ(layerStyleValue(all, "moreDropShadows.1.distance"), std::string("25"));
    CHECK_EQ(layerStyleValue(all, "moreInnerShadows.0.choke"), std::string("0.3"));
    CHECK(layerStyleValue(all, "moreDropShadows.2.distance").empty());
    REQUIRE(setLayerStyleValue(all, "moreDropShadows.0.distance", "12"));
    CHECK(all.moreDropShadows[0].distance == 12.0 && all.moreDropShadows[1].distance == 25.0);
    CHECK(!setLayerStyleValue(all, "moreDropShadows.5.distance", "1"));
    REQUIRE(setLayerStyleValue(all, "moreColorOverlays", "[{\"enabled\": true}, {\"color\": \"#00ff00ff\"}]")); // add / remove: the list
    REQUIRE(all.moreColorOverlays.size() == 2);
    CHECK(all.moreColorOverlays[0].enabled && all.moreColorOverlays[1].color == Color::fromRgb(0, 255, 0));
    CHECK(layerStylePattern(all, "moreStrokes.0.pattern.pattern") == patternPresets()[1].second);
    CHECK(setLayerStylePattern(all, "moreStrokes.0.pattern.pattern", patternPresets()[2].second));
    CHECK(!setLayerStylePattern(all, "moreStrokes.3.pattern.pattern", patternPresets()[2].second));
    // the schema names the lists
    int more = 0;
    for (const LayerStyleSection& sec : layerStyleSchema())
        if (!sec.more.empty()) {
            ++more;
            CHECK(!layerStyleValue(all, sec.more).empty());
        }
    CHECK(more == 5);
    CHECK(layerStyleSchemaJson().find("\"more\":\"moreStrokes\"") != std::string::npos);
}
