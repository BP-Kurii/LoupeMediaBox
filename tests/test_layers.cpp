#include <stdexcept>

#include <vector>

#include "lmbtest.h"
#include "test_helpers.h"

using namespace lmb;

TEST_CASE("layers: add, insert, move, remove and indexOf") {
    LoupeMediaBox box;
    Layer& a = box.layers.add();
    a.name = "a";
    Layer& c = box.layers.add();
    c.name = "c";
    Layer& b = box.layers.insert(1);
    b.name = "b";
    REQUIRE(box.layers.count() == 3);
    CHECK_EQ(box.layers[0].name.get(), std::string("a"));
    CHECK_EQ(box.layers[1].name.get(), std::string("b"));
    CHECK_EQ(box.layers[2].name.get(), std::string("c"));
    CHECK(box.layers.indexOf(c) == std::optional<std::size_t>(2));

    box.layers.move(0, 2); // a to the top
    CHECK_EQ(box.layers[2].name.get(), std::string("a"));
    CHECK_EQ(box.layers[0].name.get(), std::string("b"));

    box.layers.remove(1);  // c
    CHECK_EQ(box.layers.count(), std::size_t{2});
    CHECK(box.layers.indexOf(b).has_value());
    box.layers.clear();
    CHECK(box.layers.empty());
}

TEST_CASE("layers: moveUp and moveDown, one step, false at the ends or when canceled") {
    LoupeMediaBox box;
    box.layers.add().name = "a";
    box.layers.add().name = "b";
    box.layers.add().name = "c";
    int reorders = 0;
    auto conn = box.onLayerReorder.connect([&](Layer&) { ++reorders; });
    CHECK(box.layers.moveUp(0)); // b a c
    CHECK_EQ(box.layers[1].name.get(), std::string("a"));
    CHECK(!box.layers.moveUp(2));  // c is on top
    CHECK(!box.layers.moveDown(0));
    CHECK(box.layers.moveDown(2)); // b c a
    CHECK_EQ(box.layers[1].name.get(), std::string("c"));
    CHECK_EQ(reorders, 2);
    auto veto = box.onBeforeLayerReorder.connect([](Layer&, std::size_t, Cancelable& c) { c.cancel(); });
    CHECK(!box.layers.moveUp(0));
    CHECK_EQ(box.layers[0].name.get(), std::string("b"));
    CHECK_THROWS(box.layers.moveUp(3), std::out_of_range);
    CHECK_THROWS(box.layers.moveDown(3), std::out_of_range);
}

TEST_CASE("layers: invalid indexes throw") {
    LoupeMediaBox box;
    CHECK_THROWS(box.layers[0], std::out_of_range);
    CHECK_THROWS(box.layers.remove(0), std::out_of_range);
    CHECK_THROWS(box.layers.insert(1), std::out_of_range);
    box.layers.add();
    CHECK_THROWS(box.layers.move(0, 1), std::out_of_range);
}

TEST_CASE("layers: events") {
    LoupeMediaBox box;
    std::vector<std::string> log;
    box.onLayerAdd.connect([&](Layer&) { log.push_back("add"); });
    box.onLayerRemove.connect([&](Layer& l) { log.push_back("remove " + l.name.get()); });
    box.onLayerReorder.connect([&](Layer& l) { log.push_back("reorder " + l.name.get()); });
    box.onLayerVisibilityChange.connect([&](Layer& l) { log.push_back(std::string("visible ") + (l.visible ? "1" : "0")); });

    Layer& l1 = box.layers.add();
    l1.name = "one";
    Layer& l2 = box.layers.add();
    l2.name = "two";
    l1.visible = false;
    l1.visible = false; // no change, no event
    box.layers.move(1, 0);
    box.layers.remove(0);

    const std::vector<std::string> expected = {"add", "add", "visible 0", "reorder two", "remove two"};
    CHECK(log == expected);
}

TEST_CASE("layers: opacity is clamped") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    l.opacity = 1.7;
    CHECK_EQ(l.opacity.get(), 1.0);
    l.opacity = -3.0;
    CHECK_EQ(l.opacity.get(), 0.0);
}

TEST_CASE("document: the first layer sets it, later layers keep their pixels but are cut") {
    LoupeMediaBox box;
    std::vector<Size> sizes;
    box.onDocumentSizeChange.connect([&](Size s) { sizes.push_back(s); });
    CHECK(!box.document.isDefined());
    box.layers.add().setImage(testutil::patternImage(30, 10));
    Layer& tall = box.layers.add();
    tall.setImage(testutil::patternImage(12, 25));
    CHECK(box.document.size() == (Size{30, 10}));
    CHECK(box.document.isAutomatic());
    CHECK(box.contentSize() == (Size{30, 10}));
    CHECK(tall.size() == (Size{12, 25}));            // all its pixels stay
    CHECK(box.composite().size() == (Size{30, 10})); // shown and saved: the document
    CHECK(sizes == (std::vector<Size>{{30, 10}}));
    // the spec's syntax: one side at a time, the other stays
    box.document.width = 50;
    CHECK(box.document.size() == (Size{50, 10}));
    CHECK(!box.document.isAutomatic());
    box.document.height = 40;
    CHECK(box.composite().size() == (Size{50, 40}));
    CHECK(box.composite().pixelColor(5, 20) == tall.image().pixelColor(5, 20)); // now visible
    // an automatic document goes with the last layer, a set one stays
    box.layers.clear();
    CHECK(box.document.size() == (Size{50, 40}));
    box.document.reset();
    CHECK(!box.document.isDefined());
    box.layers.add().setImage(testutil::patternImage(7, 9));
    CHECK(box.document.size() == (Size{7, 9}));
    box.layers.clear();
    CHECK(!box.document.isDefined()); // automatic: a viewer opening another file starts fresh
    // set before any layer: the first layer doesn't change it
    box.document.width = 20;
    CHECK(!box.document.isDefined()); // (the height is still missing)
    box.document.height = 15;
    box.layers.add().setImage(testutil::patternImage(40, 40));
    CHECK(box.document.size() == (Size{20, 15}));
    // other properties
    box.document.channels = 3;
    CHECK_EQ(box.document.channels.get(), 3);
    box.document.channels = 2; // invalid: ignored
    CHECK_EQ(box.document.channels.get(), 3);
    box.document.name = "Scene 1";
    CHECK(box.document.name.get() == "Scene 1");
}

TEST_CASE("layers: load errors leave the layer empty and fire onMediaError") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    std::string reported;
    box.onMediaError.connect([&](Layer&, const std::string& msg) { reported = msg; });
    CHECK(!l.load("/definitely/not/existing/file.png"));
    CHECK(l.hasError());
    CHECK(l.image().isNull());
    CHECK(!reported.empty());
    CHECK_EQ(reported, l.errorMessage());

    const char junk[] = "not an image";
    CHECK(!l.loadFromMemory(junk, sizeof(junk)));
    CHECK(l.errorMessage() == "unsupported image or media format" || l.errorMessage() == "unsupported image format"); // (without FFmpeg)
}

TEST_CASE("layers: load errors become status messages for the adapters") {
    LoupeMediaBox box;
    Layer& ok = box.layers.add();
    ok.setImage(testutil::patternImage(4, 4));
    Layer& bad = box.layers.add();
    bad.name = "video.mp4";
    CHECK(box.messages().empty());
    bad.load("/no/such/video.mp4");
    auto msgs = box.messages();
    REQUIRE(msgs.size() == 1);
    CHECK(msgs[0].layer == &bad);
    CHECK(msgs[0].text.rfind("video.mp4: cannot open file", 0) == 0);

    bad.visible = false;                 // hidden layer: no message
    CHECK(box.messages().empty());
    bad.visible = true;
    box.showMessages = false;            // host shows errors itself
    CHECK(box.messages().empty());
    box.showMessages = true;
    bad.setImage(testutil::patternImage(2, 2)); // error cleared
    CHECK(box.messages().empty());
}

TEST_CASE("layers: status message does not repeat a name the error already contains") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    l.name = "/no/such/x.png";
    l.load("/no/such/x.png");
    REQUIRE(box.messages().size() == 1);
    CHECK_EQ(box.messages()[0].text, std::string("cannot open file: /no/such/x.png"));
}

TEST_CASE("layers: source() remembers the loaded file") {
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    l.load("/no/such/y.png");
    CHECK_EQ(l.source(), std::string("/no/such/y.png"));
    l.setImage(testutil::patternImage(2, 2));
    CHECK(l.source().empty());
}
