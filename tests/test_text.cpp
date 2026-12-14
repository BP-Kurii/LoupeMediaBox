// Text layers and the keyboard hooks for text editing.

#include <clocale>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

#include "box_impl.h"
#include "c_numbers.h"
#include "font/font_index.h"
#include "lmb/loupe_media_box.h"
#include "lmbtest.h"
#include "text_layout.h"

using namespace lmb;

namespace {
bool noFonts() {
    if (detail::font::indexedFaces() != 0)
        return false;
    std::printf("    (no system fonts found: skipped)\n");
    return true;
}

int inkPixels(const Image& img) {
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            n += img.pixelColor(x, y).a > 0;
    return n;
}
} // namespace

TEST_CASE("text: UTF-8 code points, invalid bytes become U+FFFD") {
    const auto cps = detail::decodeUtf8("Größe €😀");
    REQUIRE(cps.size() == 8);
    CHECK(cps[2] == U'ö');
    CHECK(cps[3] == U'ß');
    CHECK(cps[5] == U' ');
    CHECK(cps[6] == U'€');
    CHECK(cps[7] == U'😀');
    std::string back;
    for (char32_t c : cps)
        back += detail::encodeUtf8(c);
    CHECK(back == "Größe €😀");
    const auto bad = detail::decodeUtf8(std::string("a\xff" "b"));
    CHECK(bad.size() == 3 && bad[1] == 0xFFFD);
}

TEST_CASE("text: a text layer draws its text and follows its size") {
    if (noFonts())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    TextSettings s;
    s.text = "Hello";
    s.size = 40;
    s.color = Color::fromRgb(200, 0, 0);
    l.setText(s);
    CHECK(l.isText());
    CHECK(l.isVector());
    CHECK(l.textLength() == 5);
    CHECK(l.textSettings().text == "Hello");
    const Size small = l.size();
    CHECK(small.height >= 40);
    CHECK(inkPixels(l.image()) > 100);
    bool red = false;
    for (int y = 0; y < l.image().height() && !red; ++y)
        for (int x = 0; x < l.image().width() && !red; ++x)
            red = l.image().pixelColor(x, y) == Color::fromRgb(200, 0, 0);
    CHECK(red);
    s.text = "Hello, world";
    l.setText(s);
    CHECK(l.size().width > small.width);
    s.text = "Hello\nworld";
    l.setText(s);
    CHECK(l.size().height > small.height);
    // an empty text: still a layer with a caret
    s.text.clear();
    l.setText(s);
    CHECK(l.isText());
    CHECK(l.size().width >= 1);
    CHECK(inkPixels(l.image()) == 0);
    CHECK(l.textCaret(0).height > 0);
    // a picture again: no longer text
    l.setImage(Image(4, 4));
    CHECK(!l.isText());
    CHECK(!l.isVector());
    CHECK(l.textLength() == 0);
    Layer& g = box.layers.addGroup("g");
    CHECK_THROWS(g.setText(s), std::logic_error);
}

namespace {
// switches LC_NUMERIC to a locale with a decimal comma (as a Qt application does at start-up
// on a German desktop); false when none is installed
struct CommaLocale {
    std::string old;
    bool active = false;
    CommaLocale() {
        old = std::setlocale(LC_NUMERIC, nullptr);
        for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "German_Germany.1252", "fr_FR.UTF-8", "fr_FR.utf8"}) {
            if (std::setlocale(LC_NUMERIC, name)) {
                char buf[16];
                std::snprintf(buf, sizeof buf, "%.1f", 1.5);
                active = std::string(buf) == "1,5";
                if (active)
                    return;
            }
        }
        std::setlocale(LC_NUMERIC, old.c_str());
    }
    ~CommaLocale() { std::setlocale(LC_NUMERIC, old.c_str()); }
};
} // namespace

TEST_CASE("text: numbers written for parsers ignore a decimal-comma locale") {
    const CommaLocale comma;
    if (!comma.active)
        std::printf("    (no decimal-comma locale installed: only the helpers are checked)\n");
    CHECK(detail::formatFixed(12.3456, 4) == "12.3456");
    CHECK(detail::formatFixed(-0.5, 6) == "-0.500000");
    double v[4] = {};
    CHECK(detail::parseNumbers(" 0 -1.5 +612.25 792", v, 4));
    CHECK(v[1] == -1.5);
    CHECK(v[2] == 612.25);
    CHECK(!detail::parseNumbers("1 2 x", v, 3));
    if (!comma.active || noFonts())
        return;
    // a text layer laid out under the comma locale draws like one laid out in the C locale
    TextSettings s;
    s.text = "Drop shadow";
    s.size = 37.5;
    s.weight = 700;
    LoupeMediaBox commaBox;
    Layer& a = commaBox.layers.add();
    a.setText(s);
    const int commaInk = inkPixels(a.image());
    std::setlocale(LC_NUMERIC, "C");
    LoupeMediaBox cBox;
    Layer& b = cBox.layers.add();
    b.setText(s);
    CHECK(a.size() == b.size());
    CHECK(commaInk == inkPixels(b.image()));
}

TEST_CASE("text: the caret geometry matches the layout (positions, lines, hit test, ranges)") {
    if (noFonts())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    TextSettings s;
    s.text = "Wide words\nab";
    s.size = 30;
    l.setText(s);
    const int n = l.textLength();
    REQUIRE(n == 13);
    // left to right on the first line, the second line below
    for (int i = 1; i <= 10; ++i)
        CHECK(l.textCaret(i).x > l.textCaret(i - 1).x);
    CHECK(l.textCaret(11).y > l.textCaret(10).y);
    CHECK(l.textCaret(11).x == l.textCaret(0).x);
    // clicking at a caret finds it again
    for (int i = 0; i <= n; ++i) {
        const RectF c = l.textCaret(i);
        CHECK(l.textIndexAt({c.x + 0.1, c.y + c.height / 2}) == i);
    }
    CHECK(l.textIndexAt({-50, 1}) == 0);
    CHECK(l.textIndexAt({5000, 1}) == 10);   // the end of the first line (before the '\n')
    CHECK(l.textIndexAt({5000, 5000}) == n); // below everything: the end
    CHECK(l.textLineStart(12) == 11);
    CHECK(l.textLineEnd(3) == 10);
    // a selection over both lines: one rectangle per line
    const auto rects = l.textRangeRects(5, 12);
    REQUIRE(rects.size() == 2);
    CHECK(rects[0].x == l.textCaret(5).x);
    CHECK(rects[1].right() == l.textCaret(12).x);
    CHECK(l.textRangeRects(3, 3).empty());
    CHECK(l.textRangeRects(12, 5).size() == 2); // (either order)
}

TEST_CASE("text: wrapping in a box and alignment") {
    if (noFonts())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    TextSettings s;
    s.text = "one two three four five six";
    s.size = 20;
    s.boxWidth = 120;
    l.setText(s);
    int lines = 1;
    for (int i = 1; i <= l.textLength(); ++i)
        lines += l.textCaret(i).y > l.textCaret(i - 1).y;
    CHECK(lines >= 3);
    // no line is wider than the box, and lines break after a space
    for (int i = 0; i < l.textLength(); ++i) {
        const int start = l.textLineStart(i);
        CHECK(start == 0 || s.text[static_cast<std::size_t>(start - 1)] == ' ');
    }
    CHECK(l.size().width <= 120 + 2 * 20); // (plus the padding)
    // a word longer than the box breaks inside the word
    s.text = "abcdefghijklmnopqrstuvwxyz";
    s.boxWidth = 60;
    l.setText(s);
    CHECK(l.textCaret(l.textLength()).y > l.textCaret(0).y);
    // centered / right: the short line moves right
    s.text = "a long first line\nx";
    s.boxWidth = 0;
    l.setText(s);
    const double left = l.textCaret(18).x;
    s.align = TextAlign::Center;
    l.setText(s);
    const double center = l.textCaret(18).x;
    s.align = TextAlign::Right;
    l.setText(s);
    const double right = l.textCaret(18).x;
    CHECK(left < center);
    CHECK(center < right);
    CHECK(std::abs(l.textCaret(19).x - l.textCaret(17).x) < 1.0); // the short line ends where the long one does
}

TEST_CASE("text: the caret follows the layer's rotation") {
    if (noFonts())
        return;
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    TextSettings s;
    s.text = "Turn";
    l.setText(s);
    const RectF flat = l.textCaret(2);
    const Size unturned = l.size();
    l.rotation = Rotation::Rotate90;
    const RectF turned = l.textCaret(2);
    CHECK(std::abs(turned.width - flat.height) < 1e-9); // a horizontal bar now
    CHECK(std::abs(turned.y - flat.x) < 1e-9);
    CHECK(std::abs(turned.x - (unturned.height - flat.bottom())) < 1e-9);
    CHECK(l.textIndexAt({turned.x + turned.width / 2, turned.y + 0.1}) == 2);
}

TEST_CASE("text: a .lmb keeps the text settings and lays them out again") {
    if (noFonts())
        return;
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "lmb_test_text";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    LoupeMediaBox a;
    a.document.setSize({300, 200});
    Layer& l = a.layers.add();
    TextSettings s;
    s.text = "Größe & <Maß>\n\"zwei\"";
    s.fontFamily = "serif, sans-serif";
    s.size = 24.5;
    s.weight = 700;
    s.italic = true;
    s.underline = true;
    s.color = Color::fromRgba(10, 20, 30, 200);
    s.align = TextAlign::Center;
    s.lineHeight = 1.5;
    s.letterSpacing = 1.25;
    s.boxWidth = 250;
    s.strokeColor = Color::fromRgb(255, 255, 0);
    s.strokeWidth = 1.5;
    l.setText(s);
    l.transform.x = 12;
    std::string error;
    REQUIRE(a.document.save((dir / "text.lmb").string(), {}, &error));
    LoupeMediaBox b;
    std::vector<std::string> warnings;
    REQUIRE(b.document.load((dir / "text.lmb").string(), &error, &warnings));
    CHECK(warnings.empty());
    REQUIRE(b.layers.count() == 1);
    const Layer& m = b.layers[0];
    CHECK(m.isText());
    CHECK(m.textSettings() == l.textSettings());
    CHECK(m.size() == l.size());
    CHECK(m.transform.x.get() == 12.0);
}

TEST_CASE("text: editing.textInput sends keys and typed text to the host instead of the hotkeys") {
    LoupeMediaBox box;
    box.layers.add().setImage(Image(100, 100));
    box.setViewportSize({200, 200});
    box.zoom.zoomFit();
    std::vector<Key> keys;
    std::string typed;
    box.onEditKey.connect([&](const KeyEvent& e) { keys.push_back(e.key); });
    box.onEditText.connect([&](const std::string& t) { typed += t; });
    const double before = box.zoom.factor.get();
    // off: the hotkeys work, text is not used
    CHECK(box.processKeyPress({Key::Plus, Modifiers::None, false}));
    CHECK(box.zoom.factor.get() > before);
    CHECK(!box.processTextInput("a"));
    CHECK(keys.empty());
    // on: everything but Tab goes to the host
    box.editing.textInput = true;
    const double zoomed = box.zoom.factor.get();
    CHECK(box.wantsKey({Key::Plus, Modifiers::None, false}));
    CHECK(box.processKeyPress({Key::Plus, Modifiers::None, false}));
    CHECK(box.processKeyPress({Key::Left, Modifiers::Shift, false}));
    CHECK(box.processKeyPress({Key::Backspace, Modifiers::None, true}));
    CHECK(!box.processKeyPress({Key::Tab, Modifiers::None, false}));
    CHECK(box.zoom.factor.get() == zoomed);
    CHECK((keys == std::vector<Key>{Key::Plus, Key::Left, Key::Backspace}));
    CHECK(box.processTextInput("Grüße"));
    CHECK(box.processTextInput("\x01!\r"));  // (control characters are dropped)
    CHECK(!box.processTextInput("\b\x7f")); // (nothing left)
    CHECK(typed == "Grüße!");
}

TEST_CASE("text: availableFontFamilies lists the indexed families once each") {
    const auto f = availableFontFamilies();
    CHECK(f.empty() == (detail::font::indexedFaces() == 0));
    for (std::size_t i = 1; i < f.size(); ++i)
        CHECK(f[i - 1] < f[i]);
}
