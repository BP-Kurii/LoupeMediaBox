#include <cmath>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "lmbtest.h"
#include "lmb/lmb.h"
#include "pixel_ops.h"
#include "raster.h"
#include "box_impl.h"
#include "font/font_index.h"
#include "svg/svg.h"
#include "svg/svg_geometry.h"
#include "svg/xml.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

struct Stats {
    double mean = 0;  // mean absolute difference per channel (premultiplied)
    double strong = 0; // share of pixels with a channel differing by more than 32
};

Stats compare(const Image& img, const std::vector<std::uint8_t>& rgba) {
    Stats s;
    const int w = img.width(), h = img.height();
    std::size_t strong = 0;
    double sum = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* e = rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4;
            std::uint8_t want[4];
            detail::storePremultiplied(want, e[0], e[1], e[2], e[3]);
            int worst = 0;
            for (int k = 0; k < 4; ++k) {
                const int d = std::abs(img.scanLine(y)[x * 4 + k] - want[k]);
                sum += d;
                worst = std::max(worst, d);
            }
            strong += worst > 32;
        }
    s.mean = sum / (4.0 * w * h);
    s.strong = static_cast<double>(strong) / (static_cast<double>(w) * h);
    return s;
}
} // namespace

TEST_CASE("svg: renders like librsvg (shapes, paths, strokes, gradients, groups, use/css, units/images)") {
    std::ifstream in(kData + "/svg/manifest.txt");
    std::string file;
    int w = 0, h = 0, checked = 0;
    while (in >> file >> w >> h) {
        const auto bytes = readAll(kData + "/svg/" + file);
        std::string error;
        const auto doc = detail::SvgDocument::parse(bytes.data(), bytes.size(), "", error);
        if (!doc) {
            lmbtest::fail(__FILE__, __LINE__, file + ": " + error);
            continue;
        }
        CHECK(doc->size() == Size(w, h));
        const std::string stem = file.substr(0, file.rfind('.'));
        if (stem.substr(0, 4) == "text") { // needs the fonts the librsvg reference used
            bool fonts = true;
            for (const char* family : {"DejaVu Sans", "Noto Serif", "Noto Sans"}) {
                const auto f = detail::font::match({family}, 400, false);
                fonts = fonts && f && f->info().family == family;
            }
            if (!fonts) {
                std::printf("    text: reference fonts (DejaVu Sans, Noto Serif, Noto Sans) not installed, skipped\n");
                continue;
            }
        }
        for (int scale : {1, 2}) {
            const Image img = doc->render(scale, 0, 0, w * scale, h * scale);
            const auto ref = readAll(kData + "/svg/" + stem + ".s" + std::to_string(scale) + ".rgba");
            REQUIRE(ref.size() == static_cast<std::size_t>(w * scale) * static_cast<std::size_t>(h * scale) * 4u);
            const Stats s = compare(img, ref);
            std::printf("    %-16s x%d: mean %.2f, strong %.3f %%\n", stem.c_str(), scale, s.mean, s.strong * 100);
            // filters: librsvg blurs small deviations (< 2 px) with its own narrower kernel, we use the exact Gaussian
            const double strongLimit = stem == "filters" && scale == 1 ? 0.01 : 0.004;
            if (s.mean > 0.8 || s.strong > strongLimit)
                lmbtest::fail(__FILE__, __LINE__, file + " x" + std::to_string(scale) + " differs from librsvg");
            ++checked;
        }
    }
    CHECK(checked >= 14);
}

TEST_CASE("svg: vector layer stays sharp when zoomed (view raster == direct render)") {
    LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    Layer& l = box.layers.add();
    REQUIRE(l.load(kData + "/svg/gradients.svg"));
    CHECK(l.isVector());
    CHECK(l.size() == Size(200, 140));
    box.setViewportSize({300, 200});
    std::string error;
    const auto bytes = readAll(kData + "/svg/gradients.svg");
    const auto doc = detail::SvgDocument::parse(bytes.data(), bytes.size(), "", error);
    REQUIRE(doc != nullptr);
    // zoom 3 (whole drawing fits the raster budget) and 37 (only the visible part is rendered)
    for (double f : {3.0, 37.0}) {
        box.zoom.factor = f;
        box.zoom.offsetX = -123.0 * f / 3;
        box.zoom.offsetY = -57.0 * f / 3;
        box.transparencyBackground = TransparencyBackground::SolidColor;
        box.transparencyColor = Color::fromRgba(0, 0, 0, 0);
        // (the synchronous path: slow renders, as under ASan, would go to the worker; that one has its own test)
        detail::LayerAccess::setVectorRenderMsForTests(l, 0.0);
        const Image view = box.renderToImage();
        const Image direct = doc->render(f, -box.zoom.offsetX / f, -box.zoom.offsetY / f, 300, 200);
        int worst = 0;
        for (int y = 0; y < 200; ++y)
            for (int x = 0; x < 300 * 4; ++x)
                worst = std::max(worst, std::abs(view.scanLine(y)[x] - direct.scanLine(y)[x]));
        if (worst > 1)
            lmbtest::fail(__FILE__, __LINE__, "zoom " + std::to_string(f) + ": view differs from the direct render by " + std::to_string(worst));
    }
    // panning within the cached margin reuses the raster
    double ox1, oy1, ox2, oy2;
    detail::LayerAccess::setVectorRenderMsForTests(l, 0.0);
    const Image* r1 = detail::LayerAccess::vectorRaster(l, 37.0, -1517.0, -703.0, {300, 200}, ox1, oy1);
    detail::LayerAccess::setVectorRenderMsForTests(l, 0.0);
    const Image* r2 = detail::LayerAccess::vectorRaster(l, 37.0, -1537.0, -713.0, {300, 200}, ox2, oy2);
    CHECK(r1 == r2);
    CHECK(ox1 == ox2 && oy1 == oy2);
    // at 100 % the plain image is used, and setImage drops the vector data
    CHECK(detail::LayerAccess::vectorRaster(l, 1.0, 0, 0, {300, 200}, ox1, oy1) == nullptr);
    l.setImage(Image(4, 4));
    CHECK(!l.isVector());
}

TEST_CASE("svg: svgz, Image::load, sniffing") {
    std::string error;
    const Image a = Image::load(kData + "/svg/shapes.svgz", &error);
    const Image b = Image::load(kData + "/svg/shapes.svg", &error);
    REQUIRE(!a.isNull());
    CHECK(a.size() == Size(160, 120));
    CHECK(std::memcmp(a.data(), b.data(), static_cast<std::size_t>(a.stride()) * 120u) == 0);
    const std::string notSvg = "<html><body>no</body></html>";
    CHECK(!detail::isSvg(reinterpret_cast<const std::uint8_t*>(notSvg.data()), notSvg.size()));
}

TEST_CASE("svg: xml parser (entities, CDATA, comments, errors)") {
    std::string error;
    auto root = detail::xml::parse("\xEF\xBB\xBF<?xml version='1.0'?><!DOCTYPE svg [<!ENTITY x 'y'>]><!-- c -->"
                                   "<a k=\"1 &lt; 2 &amp; &#x41;&#66;\"><b/><![CDATA[<raw>]]>t&gt;</a>",
                                   error);
    REQUIRE(root != nullptr);
    CHECK_EQ(root->name, std::string("a"));
    CHECK_EQ(*root->attribute("k"), std::string("1 < 2 & AB"));
    REQUIRE(root->children.size() == 2); // <b/> and the text (CDATA + character data, in document order)
    CHECK_EQ(root->children[1]->name, std::string("#text"));
    CHECK_EQ(root->children[1]->text, std::string("<raw>t>"));
    CHECK_EQ(root->text, std::string("<raw>t>"));
    for (const char* bad : {"<a><b></a>", "<a", "<a k=1/>", "", "<a k='x/>"}) // content after the root is ignored on purpose
        CHECK(detail::xml::parse(bad, error) == nullptr);
}

TEST_CASE("svg: path data syntax (compact numbers, arc flags, implicit commands)") {
    const VectorPath p = detail::svg::parsePathData("M1.5.5L2-3e-1 h1 v1 a1 1 0 00 1 1 z m1,1 2,2");
    std::vector<VectorPath::Command> cmds;
    for (const auto& e : p.elements())
        cmds.push_back(e.command);
    REQUIRE(cmds.size() >= 8);
    CHECK(p.elements()[0].p[0].x == 1.5 && p.elements()[0].p[0].y == 0.5);
    CHECK(p.elements()[1].p[0].x == 2.0 && std::abs(p.elements()[1].p[0].y + 0.3) < 1e-12);
    CHECK(cmds.back() == VectorPath::Command::LineTo); // "m1,1 2,2": implicit lineto
    // an error stops parsing but keeps what came before
    CHECK_EQ(detail::svg::parsePathData("M0 0 L1 1 X 5 5").elements().size(), std::size_t{2});
    detail::svg::Affine t;
    CHECK(detail::svg::parseTransform("translate(10) rotate(90, 5, 5) scale(2,3)", t));
    CHECK(!detail::svg::parseTransform("rotate(1 2)", t));
}

TEST_CASE("svg: rasterizer coverage is exact horizontally") {
    // a rectangle from x = 1.25 to 3.5: pixel 1 is 75 % covered, pixel 3 50 %
    const auto cov = detail::rasterizePolygons({{{1.25, 0}, {3.5, 0}, {3.5, 2}, {1.25, 2}}}, FillRule::NonZero, 5, 2);
    CHECK_EQ(int{cov[0]}, 0);
    CHECK_EQ(int{cov[1]}, 191);
    CHECK_EQ(int{cov[2]}, 255);
    CHECK_EQ(int{cov[3]}, 128);
    CHECK_EQ(int{cov[4]}, 0);
}

TEST_CASE("svg: hostile documents never crash or hang") {
    const char* docs[] = {
        "<svg xmlns='http://www.w3.org/2000/svg'><use id='a' href='#a'/></svg>",
        "<svg><g id='a'><use href='#b'/></g><g id='b'><use href='#a'/></g><use href='#a'/></svg>",
        "<svg width='1e400' height='-5'><rect width='1e308' height='1e308' stroke='red' stroke-width='1e300'/></svg>",
        "<svg><path d='M0 0 C1e300 1e300 -1e300 1e300 5 5 Z' stroke='black' stroke-dasharray='1e-300'/></svg>",
        "<svg><linearGradient id='g' href='#g'/><rect width='10' height='10' fill='url(#g)'/></svg>",
        "<svg><circle r='5' fill='url(#nothing) red' clip-path='url(#nope)' mask='url(#none)' filter='url(#x)'/></svg>",
        "<svg viewBox='0 0 0 0'><rect width='5' height='5'/></svg>",
        "<svg><style>@media x { a { b } } .q{fill:</style><rect class='q' width='4' height='4'/></svg>",
        "<svg><polyline points='1 2 3' stroke='black'/><path d='M 5 5' stroke='black' stroke-linecap='round'/></svg>",
    };
    std::string error;
    for (const char* d : docs) {
        const auto doc = detail::SvgDocument::parse(reinterpret_cast<const std::uint8_t*>(d), std::strlen(d), "", error);
        if (doc)
            doc->render(1.0, 0, 0, std::min(doc->size().width, 64), std::min(doc->size().height, 64));
    }
    // byte flips over a real fixture
    const auto good = readAll(kData + "/svg/use_css.svg");
    for (std::size_t i = 0; i < good.size(); i += 7) {
        auto bad = good;
        bad[i] = static_cast<std::uint8_t>(bad[i] ^ 0x21);
        const auto doc = detail::SvgDocument::parse(bad.data(), bad.size(), "", error);
        if (doc)
            doc->render(1.0, 0, 0, 40, 40);
    }
}

namespace {
// ink (alpha sum) in a column range of an image
long inkIn(const Image& img, int x0, int x1) {
    long sum = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = std::max(0, x0); x < std::min(img.width(), x1); ++x)
            sum += img.scanLine(y)[x * 4 + 3];
    return sum;
}
Image renderSvg(const std::string& text) {
    std::string error;
    const auto doc = detail::SvgDocument::parse(reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), "", error);
    return doc ? doc->render(1.0, 0, 0, doc->size().width, doc->size().height) : Image();
}
} // namespace

TEST_CASE("fonts: system index, TrueType and CFF outlines, GPOS kerning, fallback") {
    if (detail::font::indexedFaces() == 0) {
        std::printf("    (no system fonts found: skipped)\n");
        return;
    }
    const auto sans = detail::font::match({"sans-serif"}, 400, false);
    REQUIRE(sans != nullptr);
    const int a = sans->glyphIndex(U'A'), v = sans->glyphIndex(U'V');
    CHECK(a != 0 && v != 0);
    CHECK(!sans->outline(a).isEmpty());
    CHECK(sans->outline(sans->glyphIndex(U' ')).isEmpty());
    CHECK(sans->advance(a) > 0);
    CHECK(sans->kerning(a, v) <= 0); // A-V is kerned together (or not at all)
    const auto bold = detail::font::match({"sans-serif"}, 700, false);
    REQUIRE(bold != nullptr);
    CHECK(bold->info().weight >= 600);
    // a character the main font lacks comes from a fallback face (if the system has one)
    if (sans->glyphIndex(U'中') == 0)
        if (const auto fb = detail::font::fallbackFor(U'中', 400, false))
            CHECK(!fb->outline(fb->glyphIndex(U'中')).isEmpty());
}

TEST_CASE("svg text: per-character positions, anchors, hidden and empty text") {
    if (detail::font::indexedFaces() == 0)
        return;
    // x list: each character at its own position
    const Image img = renderSvg("<svg xmlns='http://www.w3.org/2000/svg' width='200' height='40'>"
                                "<text x='10 110' y='30' font-size='24'>II</text></svg>");
    REQUIRE(!img.isNull());
    CHECK(inkIn(img, 8, 25) > 0);
    CHECK(inkIn(img, 30, 105) == 0);
    CHECK(inkIn(img, 108, 125) > 0);
    // text-anchor end: the ink ends left of x
    const Image end = renderSvg("<svg xmlns='http://www.w3.org/2000/svg' width='200' height='40'>"
                                "<text x='100' y='30' font-size='20' text-anchor='end'>Text</text></svg>");
    CHECK(inkIn(end, 101, 200) == 0);
    CHECK(inkIn(end, 40, 100) > 0);
    // visibility hidden, display none and empty text draw nothing
    const Image none = renderSvg("<svg xmlns='http://www.w3.org/2000/svg' width='60' height='30'>"
                                 "<text x='5' y='20' visibility='hidden'>a</text><text x='5' y='20' display='none'>b</text>"
                                 "<text x='5' y='20'>  </text></svg>");
    CHECK(inkIn(none, 0, 60) == 0);
}

TEST_CASE("fonts: damaged font files never crash") {
    if (detail::font::indexedFaces() == 0)
        return;
    // byte flips over a real font file
    const char* candidates[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                                "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"};
    for (const char* path : candidates) {
        auto good = readAll(path);
        if (good.empty() || good.size() > (40u << 20))
            continue;
        for (int round = 0; round < 40; ++round) {
            auto bad = good;
            std::uint32_t seed = 2166136261u ^ static_cast<std::uint32_t>(round);
            for (int k = 0; k < 64; ++k) {
                seed = seed * 16777619u + 12345u;
                bad[seed % std::min<std::size_t>(bad.size(), 1u << 16)] ^= static_cast<std::uint8_t>(seed >> 24);
            }
            std::string error;
            if (const auto f = detail::font::Font::load(std::move(bad), 0, error))
                for (int g = 0; g < 300; ++g) {
                    (void)f->outline(g);
                    (void)f->kerning(g, g + 1);
                }
        }
    }
}

TEST_CASE("svg: rotate on characters turns each glyph about its own origin (like a rotate transform there)") {
    const auto font = detail::font::match({"DejaVu Sans"}, 400, false);
    if (!font || font->info().family != "DejaVu Sans") {
        std::printf("    (DejaVu Sans not installed: skipped)\n");
        return;
    }
    auto render = [](const std::string& body) {
        const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"80\" font-family=\"DejaVu Sans\">" + body + "</svg>";
        std::string error;
        const auto doc = detail::SvgDocument::parse(reinterpret_cast<const std::uint8_t*>(svg.data()), svg.size(), "", error);
        return doc ? doc->render(1.0, 0, 0, 120, 80) : Image();
    };
    auto same = [](const Image& a, const Image& b) {
        int worst = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width() * 4; ++x)
                worst = std::max(worst, std::abs(a.scanLine(y)[x] - b.scanLine(y)[x]));
        return worst;
    };
    for (int angle : {30, 90, -45, 180}) {
        const std::string a = std::to_string(angle);
        const Image viaAttribute = render("<text x=\"50\" y=\"45\" font-size=\"30\" rotate=\"" + a + "\">R</text>");
        const Image viaTransform = render("<text x=\"50\" y=\"45\" font-size=\"30\" transform=\"rotate(" + a + " 50 45)\">R</text>");
        REQUIRE(!viaAttribute.isNull() && !viaTransform.isNull());
        if (same(viaAttribute, viaTransform) > 2)
            lmbtest::fail(__FILE__, __LINE__, "rotate " + a);
    }
    // a list: the last value goes on; the glyphs still advance along the line
    const Image listed = render("<text x=\"10\" y=\"45\" font-size=\"20\" rotate=\"0 90\">AAA</text>");
    const Image two = render("<text x=\"10\" y=\"45\" font-size=\"20\">A</text>"
                             "<text x=\"10\" y=\"45\" font-size=\"20\" dx=\"0\"><tspan fill-opacity=\"0\">A</tspan><tspan rotate=\"90\">AA</tspan></text>");
    CHECK(same(listed, two) <= 2);
}

TEST_CASE("svg: textPath places the glyphs along the path (straight paths equal plain or turned text), startOffset, anchor, the end") {
    const auto font = detail::font::match({"DejaVu Sans"}, 400, false);
    if (!font || font->info().family != "DejaVu Sans") {
        std::printf("    (DejaVu Sans not installed: skipped)\n");
        return;
    }
    auto render = [](const std::string& body) {
        const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"220\" height=\"120\" "
                                "font-family=\"DejaVu Sans\">" + body + "</svg>";
        std::string error;
        const auto doc = detail::SvgDocument::parse(reinterpret_cast<const std::uint8_t*>(svg.data()), svg.size(), "", error);
        return doc ? doc->render(1.0, 0, 0, 220, 120) : Image();
    };
    auto diff = [](const Image& a, const Image& b) {
        int worst = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width() * 4; ++x)
                worst = std::max(worst, std::abs(a.scanLine(y)[x] - b.scanLine(y)[x]));
        return worst;
    };
    auto alpha = [](const Image& img) {
        long s = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                s += img.pixelColor(x, y).a;
        return s;
    };
    const std::string word = "Path text";
    const Image plain = render("<text x=\"20\" y=\"60\" font-size=\"20\">" + word + "</text>");
    REQUIRE(alpha(plain) > 0);
    // a horizontal line from (20, 60): the plain text
    CHECK(diff(render("<defs><path id=\"p\" d=\"M20 60 H210\"/></defs><text font-size=\"20\"><textPath href=\"#p\">" + word + "</textPath></text>"),
               plain) <= 2);
    // SVG 2's path attribute and xlink:href
    CHECK(diff(render("<text font-size=\"20\"><textPath path=\"M20 60 H210\">" + word + "</textPath></text>"), plain) <= 2);
    CHECK(diff(render("<defs><path id=\"p\" d=\"M20 60 H210\"/></defs><text font-size=\"20\"><textPath xlink:href=\"#p\">" + word + "</textPath></text>"),
               plain) <= 2);
    // startOffset = a shift along it
    CHECK(diff(render("<defs><path id=\"p\" d=\"M0 60 H210\"/></defs><text font-size=\"20\"><textPath href=\"#p\" startOffset=\"20\">" + word +
                      "</textPath></text>"),
               plain) <= 2);
    // a turned straight line: the text turned about the start (the path's own transform counts)
    const Image turned = render("<text x=\"20\" y=\"60\" font-size=\"20\" transform=\"rotate(20 20 60)\">" + word + "</text>");
    CHECK(diff(render("<defs><path id=\"p\" d=\"M20 60 H210\" transform=\"rotate(20 20 60)\"/></defs><text font-size=\"20\"><textPath href=\"#p\">" + word +
                      "</textPath></text>"),
               turned) <= 6);
    // centered at 50 % of a line from 0 to 220: the middle of the text at x = 110
    const Image centered = render("<defs><path id=\"p\" d=\"M0 60 H220\"/></defs><text font-size=\"20\" text-anchor=\"middle\"><textPath href=\"#p\" "
                                  "startOffset=\"50%\">" + word + "</textPath></text>");
    const Image middle = render("<text x=\"110\" y=\"60\" font-size=\"20\" text-anchor=\"middle\">" + word + "</text>");
    CHECK(diff(centered, middle) <= 2);
    // glyphs beyond the end are left out
    const long full = alpha(plain);
    const long cut = alpha(render("<defs><path id=\"p\" d=\"M20 60 H45\"/></defs><text font-size=\"20\"><textPath href=\"#p\">" + word + "</textPath></text>"));
    CHECK(cut > 0 && cut < full / 2);
    // a missing path: nothing
    CHECK(alpha(render("<text font-size=\"20\"><textPath href=\"#nothing\">" + word + "</textPath></text>")) == 0);
}
