#include <cstdlib>
#include <string>
#include <vector>
#include <filesystem>
#include <stdexcept>

#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;
using testutil::solidImage;

namespace {

const Color kRed = Color::fromRgb(255, 0, 0);
const Color kGreen = Color::fromRgb(0, 255, 0);
const Color kBlue = Color::fromRgb(0, 0, 255);
const Color kWhite = Color::fromRgb(255, 255, 255);
const Color kClear = Color::fromRgba(0, 0, 0, 0);

// 1x1 box with a solid black backdrop, so results are easy to predict.
struct Pixel {
    LoupeMediaBox box;
    Pixel() {
        box.zoom.fitOnLoad = false;
        box.setViewportSize({1, 1});
        box.transparencyBackground = TransparencyBackground::SolidColor;
        box.transparencyColor = Color::fromRgb(0, 0, 0);
    }
    Layer& add(Layers& into, Color c) {
        Layer& l = into.add();
        l.setImage(solidImage(1, 1, c));
        return l;
    }
    Color render() { return box.renderToImage().pixelColor(0, 0); }
};

bool near(Color a, Color b) {
    return std::abs(a.r - b.r) <= 1 && std::abs(a.g - b.g) <= 1 && std::abs(a.b - b.b) <= 1;
}

} // namespace

TEST_CASE("groups: tree structure, parent, index and path") {
    LoupeMediaBox box;
    Layer& base = box.layers.add();
    base.name = "Base";
    Layer& fx = box.layers.addGroup("Effects");
    Layer& vignette = fx.children().add();
    vignette.name = "Vignette";
    Layer& sub = fx.children().addGroup("Sub");
    Layer& deep = sub.children().add();
    deep.name = "Deep";

    CHECK(fx.isGroup());
    CHECK(!base.isGroup());
    CHECK(fx.parent() == nullptr);
    CHECK(vignette.parent() == &fx);
    CHECK(deep.parent() == &sub);
    CHECK(sub.index() == std::optional<std::size_t>(1));
    CHECK_EQ(deep.path(), std::string("Effects/Sub/Deep"));
    CHECK(fx.children().owner() == &fx);
    CHECK(box.layers.owner() == nullptr);

    CHECK(box.layers.find("Effects/Sub/Deep") == &deep);
    CHECK(box.layers.find("Effects/Vignette") == &vignette);
    CHECK(box.layers.find("Effects") == &fx);
    CHECK(box.layers.find("Effects/Nope") == nullptr);
    CHECK(box.layers.find("Base/Child") == nullptr);
    CHECK(fx.children().find("Sub/Deep") == &deep);

    Layer& dup = box.layers.add(); // equal names: the topmost wins
    dup.name = "Base";
    CHECK(box.layers.find("Base") == &dup);
}

TEST_CASE("groups: groups have no image, normal layers have no children") {
    LoupeMediaBox box;
    Layer& g = box.layers.addGroup("G");
    Layer& l = box.layers.add();
    CHECK_THROWS(g.load("x.png"), std::logic_error);
    CHECK_THROWS(g.setImage(solidImage(1, 1, kRed)), std::logic_error);
    CHECK_THROWS(l.children(), std::logic_error);
    g.clearImage(); // harmless
    CHECK(g.image().isNull());
}

TEST_CASE("groups: content size and messages include nested layers") {
    LoupeMediaBox box;
    Layer& g = box.layers.addGroup("G");
    g.children().add().setImage(solidImage(30, 5, kRed));
    Layer& inner = g.children().addGroup("Inner");
    inner.children().add().setImage(solidImage(4, 40, kRed));
    CHECK(box.contentSize() == (Size{30, 5})); // the first layer set the document

    Layer& bad = inner.children().add();
    bad.name = "missing";
    bad.load("/no/such.png");
    CHECK_EQ(box.messages().size(), std::size_t{1});
    g.visible = false; // a hidden group hides its children's messages
    CHECK(box.messages().empty());
}

TEST_CASE("groups: a hidden group hides its children; pass-through equals flat") {
    Pixel p;
    p.add(p.box.layers, kRed);
    Layer& g = p.box.layers.addGroup("G");
    p.add(g.children(), Color::fromRgba(0, 0, 255, 128));
    const Color withGroup = p.render();
    CHECK(near(withGroup, Color::fromRgb(127, 0, 128)));
    g.visible = false;
    CHECK(near(p.render(), kRed));
}

TEST_CASE("groups: group opacity applies to the composed group (isolation)") {
    Pixel p;
    Layer& g = p.box.layers.addGroup("G");
    p.add(g.children(), kRed);
    p.add(g.children(), kGreen); // covers red completely
    g.opacity = 0.5;
    // isolated: 50 % of pure green over black. Without isolation red would show through.
    CHECK(near(p.render(), Color::fromRgb(0, 128, 0)));
}

TEST_CASE("groups: group blend mode applies to the group result") {
    Pixel p;
    p.add(p.box.layers, Color::fromRgb(200, 200, 200));
    Layer& g = p.box.layers.addGroup("G");
    p.add(g.children(), Color::fromRgb(128, 255, 0));
    g.blendMode = BlendMode::Multiply;
    CHECK(near(p.render(), Color::fromRgb(100, 200, 0)));
}

TEST_CASE("groups: blend scope BelowOnly blends only with the layer directly below") {
    Pixel p;
    p.add(p.box.layers, kRed);
    p.add(p.box.layers, kClear); // the layer directly below the effect is empty
    Layer& fx = p.add(p.box.layers, kWhite);
    fx.blendMode = BlendMode::Difference;
    CHECK(near(p.render(), Color::fromRgb(0, 255, 255))); // Global: difference with red
    fx.blendScope = BlendScope::BelowOnly;
    CHECK(near(p.render(), kWhite)); // only with the empty layer: white stays white
}

TEST_CASE("groups: blend scope WithinGroup excludes everything outside the group") {
    Pixel p;
    p.add(p.box.layers, kRed);
    Layer& g = p.box.layers.addGroup("G");
    p.add(g.children(), kClear);
    Layer& fx = p.add(g.children(), kWhite);
    fx.blendMode = BlendMode::Difference;
    CHECK(near(p.render(), Color::fromRgb(0, 255, 255))); // pass-through group: sees red
    fx.blendScope = BlendScope::WithinGroup;
    CHECK(near(p.render(), kWhite)); // isolated group: red is not part of the blend
}

TEST_CASE("groups: BelowOnly with a group below blends with the whole group") {
    Pixel p;
    p.add(p.box.layers, kBlue);
    Layer& g = p.box.layers.addGroup("G");
    p.add(g.children(), kRed);
    Layer& fx = p.add(p.box.layers, Color::fromRgb(255, 255, 255));
    fx.blendMode = BlendMode::Multiply;
    fx.blendScope = BlendScope::BelowOnly;
    CHECK(near(p.render(), kRed)); // white multiplied with the red group
}

TEST_CASE("groups: moveTo between groups with events, never into itself") {
    LoupeMediaBox box;
    Layer& a = box.layers.add();
    a.name = "a";
    Layer& g = box.layers.addGroup("g");
    Layer& sub = g.children().addGroup("sub");
    int reorders = 0;
    box.onLayerReorder.connect([&](Layer&) { ++reorders; });

    CHECK(a.moveTo(g.children(), 99)); // index clamped: on top
    CHECK(a.parent() == &g);
    CHECK(a.index() == std::optional<std::size_t>(1));
    CHECK_EQ(a.path(), std::string("g/a"));
    CHECK_EQ(box.layers.count(), std::size_t{1});
    CHECK_EQ(reorders, 1);

    CHECK(!g.moveTo(sub.children(), 0));  // into its own child
    CHECK(!g.moveTo(g.children(), 0));    // into itself
    CHECK(a.moveTo(box.layers, 0));       // back to the top level, at the bottom
    CHECK(a.parent() == nullptr);
    CHECK(box.layers.indexOf(a) == std::optional<std::size_t>(0));

    box.onBeforeLayerReorder.connect([](Layer&, std::size_t, Cancelable& c) { c.cancel(); });
    CHECK(!a.moveTo(g.children(), 0));
    CHECK(a.parent() == nullptr);
}

TEST_CASE("groups: removing a group reports its descendants first") {
    LoupeMediaBox box;
    Layer& g = box.layers.addGroup("g");
    g.children().add().name = "c1";
    Layer& sub = g.children().addGroup("sub");
    sub.children().add().name = "c2";
    std::vector<std::string> removed;
    box.onLayerRemove.connect([&](Layer& l) { removed.push_back(l.name.get()); });
    CHECK(box.layers.remove(0));
    const std::vector<std::string> expected = {"c2", "sub", "c1", "g"};
    CHECK(removed == expected);
    CHECK(box.layers.empty());
}

TEST_CASE("tags: add, remove, query and find recursively") {
    LoupeMediaBox box;
    Layer& a = box.layers.add();
    Layer& g = box.layers.addGroup("G");
    Layer& b = g.children().add();
    CHECK(a.addTag("overlay"));
    CHECK(!a.addTag("overlay"));
    CHECK(b.addTag("overlay"));
    CHECK(b.addTag("debug"));
    CHECK(a.hasTag("overlay"));
    CHECK(!a.hasTag("debug"));
    const auto found = box.layers.findByTag("overlay");
    REQUIRE(found.size() == 2);
    CHECK(found[0] == &a);
    CHECK(found[1] == &b);
    CHECK(b.removeTag("debug"));
    CHECK(!b.removeTag("debug"));
    b.setTags({"x", "y", "x"});
    CHECK_EQ(b.tags().size(), std::size_t{2});
}

TEST_CASE("save: a single layer or a whole group") {
    LoupeMediaBox box;
    box.layers.add().setImage(solidImage(4, 4, kBlue));
    Layer& g = box.layers.addGroup("G");
    g.children().add().setImage(solidImage(2, 2, kRed));
    Layer& top = g.children().add();
    top.setImage(solidImage(1, 1, kGreen));
    const Image comp = g.composite();
    REQUIRE(comp.size() == (Size{4, 4})); // content size
    CHECK(comp.pixelColor(0, 0) == kGreen);
    CHECK(comp.pixelColor(1, 1) == kRed);
    CHECK_EQ(static_cast<int>(comp.pixelColor(3, 3).a), 0); // the blue layer is not part of the group
    CHECK(top.composite().pixelColor(1, 1).a == 0);
    std::string error;
    const std::string path = (std::filesystem::temp_directory_path() / "lmb_group.png").string();
    REQUIRE(g.save(path, &error));
    CHECK(Image::load(path).pixelColor(1, 1) == kRed);
    std::filesystem::remove(path);
    CHECK(!box.layers.add().save(path, &error)); // empty layer: nothing to save
}
