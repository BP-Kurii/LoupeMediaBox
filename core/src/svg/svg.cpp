// SVG: the document model (CSS, inheritance, use, image, clip paths, masks, patterns,
// markers, gradients, text) and its rendering into an Image at any scale.

#include "svg/svg.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <optional>
#include <unordered_map>

#include "codecs/codecs.h"
#include "codecs/inflate.h"
#include "flatten.h"
#include "io/file_io.h"
#include "pixel_ops.h"
#include "raster.h"
#include "font/font_index.h"
#include "svg/svg_filter.h"
#include "svg/svg_geometry.h"
#include "svg/xml.h"

namespace lmb::detail {

using svg::Affine;
using svg::LineCap;
using svg::LineJoin;
using xml::Node;

namespace {

#include "svg/css_colors.inc"

constexpr double kTolerance = 0.15; // flattening tolerance in device pixels
constexpr int kMaxDepth = 48;       // nesting incl. <use> indirections
constexpr double kDefaultFontSize = 16.0;

// ---- small string helpers ----------------------------------------------------

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

std::string_view localName(std::string_view name) { // "svg:rect" -> "rect"
    const std::size_t colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

const std::string* href(const Node& n) {
    if (const std::string* h = n.attribute("href"))
        return h;
    return n.attribute("xlink:href");
}

// "#id" or "url(#id)" -> "id"
std::string refId(std::string_view s) {
    s = trim(s);
    if (s.substr(0, 4) == "url(") {
        const std::size_t close = s.find(')');
        s = trim(s.substr(4, close == std::string_view::npos ? std::string_view::npos : close - 4));
        if (!s.empty() && (s.front() == '"' || s.front() == '\''))
            s = s.substr(1, s.size() >= 2 ? s.size() - 2 : 0);
    }
    if (!s.empty() && s.front() == '#')
        return std::string(s.substr(1));
    return {};
}

// ---- colors and paints ---------------------------------------------------------

bool parseColor(std::string_view s, Color& out) {
    s = trim(s);
    if (s.empty())
        return false;
    if (s.front() == '#') {
        std::string_view h = s.substr(1);
        std::uint32_t v = 0;
        for (char c : h) {
            int d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else return false;
            v = v * 16u + static_cast<std::uint32_t>(d);
        }
        auto x2 = [](std::uint32_t n) { return static_cast<std::uint8_t>(n * 17u); };
        switch (h.size()) {
        case 3: out = Color::fromRgb(x2(v >> 8), x2((v >> 4) & 15), x2(v & 15)); return true;
        case 4: out = Color::fromRgba(x2(v >> 12), x2((v >> 8) & 15), x2((v >> 4) & 15), x2(v & 15)); return true;
        case 6: out = Color::fromHex(v); return true;
        case 8: out = Color::fromRgba(static_cast<std::uint8_t>(v >> 24), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8),
                                      static_cast<std::uint8_t>(v)); return true;
        default: return false;
        }
    }
    const std::string l = lower(s);
    const std::size_t paren = l.find('(');
    if (paren != std::string::npos && l.back() == ')') {
        const std::string fn(trim(std::string_view(l).substr(0, paren)));
        std::string_view args = std::string_view(l).substr(paren + 1, l.size() - paren - 2);
        double v[4] = {0, 0, 0, 1};
        bool pct[4] = {};
        int n = 0;
        for (; n < 4; ++n) {
            svg::skipSeparators(args);
            if (!args.empty() && args.front() == '/') { // CSS 4: "rgb(1 2 3 / 50%)"
                args.remove_prefix(1);
                svg::skipSeparators(args);
            }
            if (args.empty() || !svg::readNumber(args, v[n]))
                break;
            if (!args.empty() && args.front() == '%') {
                pct[n] = true;
                args.remove_prefix(1);
            } else if (args.substr(0, 3) == "deg") {
                args.remove_prefix(3);
            }
        }
        if (n < 3)
            return false;
        const double alpha = std::clamp(pct[3] ? v[3] / 100.0 : v[3], 0.0, 1.0);
        auto byte = [](double x) { return static_cast<std::uint8_t>(std::lround(std::clamp(x, 0.0, 255.0))); };
        if (fn == "rgb" || fn == "rgba") {
            for (int k = 0; k < 3; ++k)
                if (pct[k])
                    v[k] *= 2.55;
            out = Color::fromRgba(byte(v[0]), byte(v[1]), byte(v[2]), byte(alpha * 255.0));
            return true;
        }
        if (fn == "hsl" || fn == "hsla") {
            const double hue = std::fmod(std::fmod(v[0], 360.0) + 360.0, 360.0) / 360.0;
            const double sat = std::clamp(v[1] / 100.0, 0.0, 1.0), li = std::clamp(v[2] / 100.0, 0.0, 1.0);
            const double q = li < 0.5 ? li * (1 + sat) : li + sat - li * sat, p = 2 * li - q;
            auto ch = [&](double t) {
                t = t < 0 ? t + 1 : (t > 1 ? t - 1 : t);
                if (t < 1.0 / 6) return p + (q - p) * 6 * t;
                if (t < 0.5) return q;
                if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
                return p;
            };
            out = Color::fromRgba(byte(ch(hue + 1.0 / 3) * 255), byte(ch(hue) * 255), byte(ch(hue - 1.0 / 3) * 255), byte(alpha * 255.0));
            return true;
        }
        return false;
    }
    if (l == "transparent") {
        out = Color::fromRgba(0, 0, 0, 0);
        return true;
    }
    const auto* end = std::end(kCssColors);
    const auto* it = std::lower_bound(std::begin(kCssColors), end, l,
                                      [](const NamedColor& c, const std::string& k) { return std::strcmp(c.name, k.c_str()) < 0; });
    if (it != end && l == it->name) {
        out = Color::fromHex(it->rgb);
        return true;
    }
    return false;
}

struct Paint {
    enum class Kind : std::uint8_t { None, Solid, Url, CurrentColor };
    Kind kind = Kind::None;
    Color color;
    std::string url;
    Kind fallbackKind = Kind::None;
    Color fallback;
};

bool parsePaint(std::string_view s, Paint& p) {
    s = trim(s);
    if (s == "none") {
        p = {};
        return true;
    }
    if (s == "currentColor" || lower(s) == "currentcolor") {
        p = {};
        p.kind = Paint::Kind::CurrentColor;
        return true;
    }
    if (s.substr(0, 4) == "url(") {
        const std::size_t close = s.find(')');
        if (close == std::string_view::npos)
            return false;
        Paint r;
        r.kind = Paint::Kind::Url;
        r.url = refId(s.substr(0, close + 1));
        const std::string_view rest = trim(s.substr(close + 1));
        if (rest == "none") {
            r.fallbackKind = Paint::Kind::None;
        } else if (lower(rest) == "currentcolor") {
            r.fallbackKind = Paint::Kind::CurrentColor;
        } else if (!rest.empty() && parseColor(rest, r.fallback)) {
            r.fallbackKind = Paint::Kind::Solid;
        }
        p = r;
        return true;
    }
    Color c;
    if (!parseColor(s, c))
        return false;
    p = {};
    p.kind = Paint::Kind::Solid;
    p.color = c;
    return true;
}

// ---- lengths -----------------------------------------------------------------

enum class Axis { X, Y, Other };

struct Viewport {
    double w = 100, h = 100;
    double ref(Axis a) const { return a == Axis::X ? w : a == Axis::Y ? h : std::sqrt((w * w + h * h) / 2); }
};

// A length in user units; % relative to the viewport (or `percentBase` when >= 0).
bool parseLength(std::string_view s, double& v, const Viewport& vp, Axis axis, double percentBase = -1) {
    s = trim(s);
    if (!svg::readNumber(s, v))
        return false;
    s = trim(s);
    const std::string u = lower(s);
    if (u.empty() || u == "px") return true;
    if (u == "%") { v = v / 100.0 * (percentBase >= 0 ? percentBase : vp.ref(axis)); return true; }
    if (u == "pt") { v *= 4.0 / 3.0; return true; }
    if (u == "pc") { v *= 16.0; return true; }
    if (u == "mm") { v *= 96.0 / 25.4; return true; }
    if (u == "cm") { v *= 96.0 / 2.54; return true; }
    if (u == "in") { v *= 96.0; return true; }
    if (u == "em" || u == "rem") { v *= kDefaultFontSize; return true; }
    if (u == "ex") { v *= kDefaultFontSize / 2; return true; }
    return false;
}

double lengthAttr(const Node& n, const char* name, const Viewport& vp, Axis axis, double fallback) {
    double v;
    if (const std::string* a = n.attribute(name); a && parseLength(*a, v, vp, axis))
        return v;
    return fallback;
}

// ---- CSS ---------------------------------------------------------------------

using Props = std::vector<std::pair<std::string, std::string>>;

const char* const kProperties[] = {"fill", "fill-opacity", "fill-rule", "stroke", "stroke-width", "stroke-opacity",
                                   "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray",
                                   "stroke-dashoffset", "opacity", "display", "visibility", "color", "stop-color",
                                   "stop-opacity", "clip-path", "clip-rule", "mask", "filter", "flood-color",
                                   "flood-opacity", "color-interpolation-filters", "font", "font-family", "font-size",
                                   "font-weight", "font-style", "text-anchor", "letter-spacing", "word-spacing",
                                   "text-decoration", "dominant-baseline", "alignment-baseline", "baseline-shift",
                                   "marker", "marker-start", "marker-mid", "marker-end", "lighting-color"};

bool isProperty(std::string_view name) {
    for (const char* p : kProperties)
        if (name == p)
            return true;
    return false;
}

// "a: b; c: d" -> declarations (unknown properties dropped), with !important split off
void parseDeclarations(std::string_view s, Props& normal, Props& important) {
    while (!s.empty()) {
        const std::size_t semi = s.find(';');
        std::string_view decl = s.substr(0, semi);
        s = semi == std::string_view::npos ? std::string_view{} : s.substr(semi + 1);
        const std::size_t colon = decl.find(':');
        if (colon == std::string_view::npos)
            continue;
        const std::string name = lower(trim(decl.substr(0, colon)));
        std::string_view value = trim(decl.substr(colon + 1));
        bool imp = false;
        if (const std::size_t bang = value.find('!'); bang != std::string_view::npos) {
            imp = lower(trim(value.substr(bang + 1))) == "important";
            value = trim(value.substr(0, bang));
        }
        if (isProperty(name))
            (imp ? important : normal).emplace_back(name, std::string(value));
    }
}

struct Compound {
    std::string tag; // "" = any
    std::string id;
    std::vector<std::string> classes;
};
struct Rule {
    std::vector<Compound> parts; // descendant chain, last = subject
    int specificity = 0;
    int order = 0;
    Props normal, important;
};

bool parseSelector(std::string_view sel, Rule& rule) {
    sel = trim(sel);
    if (sel.empty())
        return false;
    std::size_t i = 0;
    while (i < sel.size()) {
        while (i < sel.size() && (std::isspace(static_cast<unsigned char>(sel[i])) || sel[i] == '>'))
            ++i;
        if (i >= sel.size())
            break;
        Compound c;
        auto ident = [&] {
            const std::size_t s0 = i;
            while (i < sel.size() && (std::isalnum(static_cast<unsigned char>(sel[i])) || sel[i] == '-' || sel[i] == '_' ||
                                      static_cast<unsigned char>(sel[i]) >= 0x80))
                ++i;
            return std::string(sel.substr(s0, i - s0));
        };
        if (sel[i] == '*') {
            ++i;
        } else if (std::isalpha(static_cast<unsigned char>(sel[i]))) {
            c.tag = ident();
            rule.specificity += 1;
        }
        while (i < sel.size() && (sel[i] == '.' || sel[i] == '#')) {
            const char kind = sel[i++];
            const std::string name = ident();
            if (name.empty())
                return false;
            if (kind == '.') {
                c.classes.push_back(name);
                rule.specificity += 10;
            } else {
                c.id = name;
                rule.specificity += 100;
            }
        }
        if (i < sel.size() && !std::isspace(static_cast<unsigned char>(sel[i])) && sel[i] != '>')
            return false; // attribute selectors, pseudo classes, +, ~: not supported
        rule.parts.push_back(std::move(c));
    }
    return !rule.parts.empty();
}

std::vector<Rule> parseStyleSheet(std::string css, int& order) {
    // strip comments
    for (std::size_t p; (p = css.find("/*")) != std::string::npos;) {
        const std::size_t e = css.find("*/", p + 2);
        css.erase(p, e == std::string::npos ? std::string::npos : e + 2 - p);
    }
    std::vector<Rule> rules;
    std::string_view s = css;
    while (!s.empty()) {
        s = trim(s);
        if (s.empty())
            break;
        if (s.front() == '@') { // at-rules: skip the statement or the whole block
            std::size_t i = 0, depth = 0;
            for (; i < s.size(); ++i) {
                if (s[i] == ';' && depth == 0) break;
                if (s[i] == '{') ++depth;
                if (s[i] == '}' && depth > 0 && --depth == 0) break;
            }
            s = i < s.size() ? s.substr(i + 1) : std::string_view{};
            continue;
        }
        const std::size_t open = s.find('{');
        if (open == std::string_view::npos)
            break;
        const std::size_t close = s.find('}', open);
        if (close == std::string_view::npos)
            break;
        const std::string_view selectors = s.substr(0, open), body = s.substr(open + 1, close - open - 1);
        s = s.substr(close + 1);
        Props normal, important;
        parseDeclarations(body, normal, important);
        std::string_view list = selectors;
        while (!list.empty()) {
            const std::size_t comma = list.find(',');
            Rule r;
            if (parseSelector(list.substr(0, comma), r)) {
                r.order = order++;
                r.normal = normal;
                r.important = important;
                rules.push_back(std::move(r));
            }
            list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
        }
    }
    return rules;
}

bool matches(const Compound& c, const Node& n) {
    if (!c.tag.empty() && c.tag != localName(n.name))
        return false;
    if (!c.id.empty()) {
        const std::string* id = n.attribute("id");
        if (!id || *id != c.id)
            return false;
    }
    if (!c.classes.empty()) {
        const std::string* cls = n.attribute("class");
        if (!cls)
            return false;
        for (const std::string& want : c.classes) {
            bool found = false;
            std::string_view list = *cls;
            while (!list.empty() && !found) {
                list = trim(list);
                const std::size_t sp = list.find_first_of(" \t\n\r");
                found = list.substr(0, sp) == want;
                list = sp == std::string_view::npos ? std::string_view{} : list.substr(sp);
            }
            if (!found)
                return false;
        }
    }
    return true;
}

bool matches(const Rule& r, const Node& n) {
    if (!matches(r.parts.back(), n))
        return false;
    const Node* anc = n.parent;
    for (std::size_t k = r.parts.size() - 1; k-- > 0;) {
        while (anc && !matches(r.parts[k], *anc))
            anc = anc->parent;
        if (!anc)
            return false;
        anc = anc->parent;
    }
    return true;
}

// ---- gradients ---------------------------------------------------------------

struct PaintSource {
    enum class Kind : std::uint8_t { None, Solid, Linear, Radial, Pattern };
    Kind kind = Kind::None;
    // pattern: the tile rendered at the device resolution, repeated over pattern space
    std::shared_ptr<const Image> tile;
    double tileX = 0, tileY = 0, tileW = 1, tileH = 1; // the tile in pattern space
    mutable std::uint8_t sampled[4] = {};              // (fills run on one thread)
    std::uint8_t solid[4] = {};             // premultiplied BGRA
    std::array<std::array<std::uint8_t, 4>, 256> ramp{}; // premultiplied BGRA
    Affine toGradient;                      // device -> gradient space
    double x1 = 0, y1 = 0, x2 = 1, y2 = 0;  // linear
    double cx = 0.5, cy = 0.5, r = 0.5, fx = 0.5, fy = 0.5, fr = 0; // radial
    int spread = 0;                         // 0 pad, 1 reflect, 2 repeat

    const std::uint8_t* at(double px, double py) const {
        if (kind == Kind::Solid)
            return solid;
        const PointF g = toGradient.map({px, py});
        if (kind == Kind::Pattern) {
            double u = std::fmod(g.x - tileX, tileW), v = std::fmod(g.y - tileY, tileH);
            if (u < 0)
                u += tileW;
            if (v < 0)
                v += tileH;
            // bilinear, wrapping around the tile (a turned pattern keeps smooth edges)
            const int tw = tile->width(), th = tile->height();
            const double sx = u / tileW * tw - 0.5, sy = v / tileH * th - 0.5;
            const double sx0 = std::floor(sx), sy0 = std::floor(sy);
            const double ax = sx - sx0, ay = sy - sy0;
            auto wrap = [](int i, int n) { return ((i % n) + n) % n; };
            const int ix0 = wrap(static_cast<int>(sx0), tw), ix1 = wrap(static_cast<int>(sx0) + 1, tw);
            const int iy0 = wrap(static_cast<int>(sy0), th), iy1 = wrap(static_cast<int>(sy0) + 1, th);
            const std::uint8_t* p00 = tile->scanLine(iy0) + static_cast<std::size_t>(ix0) * 4u;
            const std::uint8_t* p10 = tile->scanLine(iy0) + static_cast<std::size_t>(ix1) * 4u;
            const std::uint8_t* p01 = tile->scanLine(iy1) + static_cast<std::size_t>(ix0) * 4u;
            const std::uint8_t* p11 = tile->scanLine(iy1) + static_cast<std::size_t>(ix1) * 4u;
            for (int k = 0; k < 4; ++k) {
                const double top = p00[k] + (p10[k] - p00[k]) * ax, bottom = p01[k] + (p11[k] - p01[k]) * ax;
                sampled[k] = static_cast<std::uint8_t>(std::lround(top + (bottom - top) * ay));
            }
            return sampled;
        }
        double t;
        if (kind == Kind::Linear) {
            const double dx = x2 - x1, dy = y2 - y1, len2 = dx * dx + dy * dy;
            t = len2 > 0 ? ((g.x - x1) * dx + (g.y - y1) * dy) / len2 : 1.0;
        } else {
            // two-point conical: |p - (f + t (c - f))| = fr + t (r - fr), the largest t with radius >= 0
            const double cdx = cx - fx, cdy = cy - fy, dr = r - fr;
            const double pdx = g.x - fx, pdy = g.y - fy;
            const double a = cdx * cdx + cdy * cdy - dr * dr;
            const double b = pdx * cdx + pdy * cdy + fr * dr;
            const double c = pdx * pdx + pdy * pdy - fr * fr;
            if (std::abs(a) < 1e-12) {
                t = b != 0 ? c / (2 * b) : 0.0;
            } else {
                const double disc = b * b - a * c;
                if (disc < 0)
                    return nullptr;
                const double sq = std::sqrt(disc);
                t = (b + sq) / a;
                if (fr + t * dr < 0)
                    t = (b - sq) / a;
                if (fr + t * dr < 0)
                    return nullptr;
            }
        }
        if (spread == 1) {
            t = std::fmod(std::abs(t), 2.0);
            if (t > 1)
                t = 2 - t;
        } else if (spread == 2) {
            t -= std::floor(t);
        }
        const int i = static_cast<int>(std::lround(std::clamp(t, 0.0, 1.0) * 255.0));
        return ramp[static_cast<std::size_t>(i)].data();
    }
};

// ---- computed style ----------------------------------------------------------

struct Style {
    Paint fill;
    double fillOpacity = 1;
    FillRule fillRule = FillRule::NonZero;
    Paint stroke;
    double strokeOpacity = 1;
    std::string strokeWidth = "1";
    svg::StrokeStyle strokeStyle;
    std::string dashArray;
    std::string dashOffset = "0";
    Color color = Color::fromRgb(0, 0, 0);
    bool visible = true;
    FillRule clipRule = FillRule::NonZero;
    // text
    std::vector<std::string> fontFamily{"sans-serif"};
    double fontSize = kDefaultFontSize;
    int fontWeight = 400;
    bool italic = false;
    int textAnchor = 0; // 0 start, 1 middle, 2 end
    double letterSpacing = 0, wordSpacing = 0;
    int decoration = 0; // bits: 1 underline, 2 overline, 4 line-through
    std::string baseline = "auto";
    std::string markerStart, markerMid, markerEnd; // ids (empty: none)

    Style() {
        fill.kind = Paint::Kind::Solid;
        fill.color = Color::fromRgb(0, 0, 0);
    }
};

double opacityValue(std::string_view s, double fallback) {
    s = trim(s);
    double v;
    std::string_view t = s;
    if (!svg::readNumber(t, v))
        return fallback;
    if (trim(t) == "%")
        v /= 100.0;
    return std::clamp(v, 0.0, 1.0);
}

std::vector<std::string> parseFamilies(std::string_view s) {
    std::vector<std::string> out;
    while (!s.empty()) {
        const std::size_t comma = s.find(',');
        std::string_view f = trim(s.substr(0, comma));
        if (f.size() >= 2 && (f.front() == '"' || f.front() == '\''))
            f = f.substr(1, f.size() - 2);
        if (!f.empty())
            out.emplace_back(f);
        s = comma == std::string_view::npos ? std::string_view{} : s.substr(comma + 1);
    }
    return out;
}

// font-size relative to the parent's size
bool parseFontSize(std::string_view v, double parent, const Viewport& vp, double& out) {
    v = trim(v);
    static const std::pair<const char*, double> keywords[] = {{"xx-small", 9}, {"x-small", 10}, {"small", 13}, {"medium", 16},
                                                              {"large", 18}, {"x-large", 24}, {"xx-large", 32}};
    for (const auto& [k, px] : keywords)
        if (v == k) {
            out = px;
            return true;
        }
    if (v == "larger") { out = parent * 1.2; return true; }
    if (v == "smaller") { out = parent / 1.2; return true; }
    std::string_view t = v;
    double n;
    if (!svg::readNumber(t, n))
        return false;
    const std::string unit = lower(trim(t));
    if (unit == "em") { out = n * parent; return true; }
    if (unit == "%") { out = n / 100.0 * parent; return true; }
    if (unit == "ex") { out = n * parent / 2; return true; }
    return parseLength(v, out, vp, Axis::Other) && out >= 0;
}

int parseFontWeight(std::string_view v, int parent) {
    v = trim(v);
    if (v == "normal") return 400;
    if (v == "bold") return 700;
    if (v == "bolder") return parent < 400 ? 400 : parent < 600 ? 700 : 900;
    if (v == "lighter") return parent > 700 ? 700 : parent > 500 ? 400 : 100;
    std::string_view t = v;
    double n;
    if (svg::readNumber(t, n) && trim(t).empty() && n >= 1 && n <= 1000)
        return static_cast<int>(n);
    return parent;
}

std::u32string utf8ToUtf32(std::string_view s) {
    std::u32string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        char32_t cp;
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { ++i; out += U'\uFFFD'; continue; }
        ++i;
        for (int k = 0; k < extra; ++k, ++i) {
            if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
                cp = 0xFFFD;
                break;
            }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        }
        out += cp;
    }
    return out;
}

} // namespace

// ---- document ------------------------------------------------------------------

struct SvgDocument::Impl {
    std::unique_ptr<Node> root;
    std::unordered_map<std::string, const Node*> ids;
    std::unordered_map<const Node*, Props> props;  // cascaded declarations (later entries win)
    std::unordered_map<const Node*, Image> images; // decoded <image> elements
    double width = 300, height = 150;              // intrinsic size in CSS px
    Affine rootTransform;                          // root user space -> document px
    Viewport rootViewport;
    std::string baseDir;

    const std::string* declared(const Node& n, std::string_view name) const {
        const auto it = props.find(&n);
        if (it == props.end())
            return nullptr;
        for (auto p = it->second.rbegin(); p != it->second.rend(); ++p)
            if (p->first == name)
                return &p->second;
        return nullptr;
    }
    const Node* byId(const std::string& id) const {
        const auto it = ids.find(id);
        return it == ids.end() ? nullptr : it->second;
    }
};

namespace {

// viewBox + preserveAspectRatio -> transform into the viewport (x, y, w, h)
Affine viewBoxTransform(const Node& n, double x, double y, double w, double h, bool& hasViewBox, Viewport& inner) {
    hasViewBox = false;
    inner = {w, h};
    const std::string* vb = n.attribute("viewBox");
    double v[4];
    if (vb) {
        std::string_view s = *vb;
        int k = 0;
        for (; k < 4; ++k) {
            svg::skipSeparators(s);
            if (!svg::readNumber(s, v[k]))
                break;
        }
        hasViewBox = k == 4 && v[2] > 0 && v[3] > 0;
    }
    if (!hasViewBox)
        return Affine::translate(x, y);
    inner = {v[2], v[3]};
    std::string par = "xmidymid meet"; // compared in lower case
    if (const std::string* p = n.attribute("preserveAspectRatio"))
        par = lower(*p);
    double sx = w / v[2], sy = h / v[3];
    if (par.find("none") != std::string::npos)
        return Affine::translate(x, y) * Affine::scale(sx, sy) * Affine::translate(-v[0], -v[1]);
    const double s = par.find("slice") != std::string::npos ? std::max(sx, sy) : std::min(sx, sy);
    double tx = x - v[0] * s, ty = y - v[1] * s;
    const double ex = w - v[2] * s, ey = h - v[3] * s;
    if (par.find("xmid") != std::string::npos) tx += ex / 2;
    else if (par.find("xmax") != std::string::npos) tx += ex;
    if (par.find("ymid") != std::string::npos) ty += ey / 2;
    else if (par.find("ymax") != std::string::npos) ty += ey;
    return Affine::translate(tx, ty) * Affine::scale(s, s);
}

std::vector<std::uint8_t> base64Decode(std::string_view s) {
    std::vector<std::uint8_t> out;
    std::uint32_t buf = 0;
    int bits = 0;
    for (char c : s) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else continue; // whitespace, padding
        buf = (buf << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>(buf >> bits));
        }
    }
    return out;
}

bool isRenderable(std::string_view name) {
    static const char* const skip[] = {"#text", "defs", "symbol", "clipPath", "mask", "linearGradient", "radialGradient", "pattern",
                                       "marker", "style", "title", "desc", "metadata", "script", "filter", "tspan", "textPath",
                                       "foreignObject", "font", "font-face", "cursor", "view", "animate", "set"};
    for (const char* s : skip)
        if (name == s)
            return false;
    return true;
}

bool isShape(std::string_view n) {
    return n == "path" || n == "rect" || n == "circle" || n == "ellipse" || n == "line" || n == "polyline" || n == "polygon";
}

struct Ctx {
    Affine ctm;
    Style style;
    Viewport vp;
    int depth = 0;
    int markerDepth = 0;  // markers inside marker content: each level multiplies the work by the vertex count
    int patternDepth = 0; // patterns inside pattern tiles: each level renders a tile per shape
};

class Renderer {
public:
    Renderer(const SvgDocument::Impl& doc) : doc_(doc) {}

    void renderRoot(const Affine& base, Image& target) {
        Ctx ctx;
        ctx.ctm = base;
        ctx.vp = doc_.rootViewport;
        renderNode(*doc_.root, ctx, target, true);
    }

private:
    // ---- style ----
    void applyStyle(const Node& n, Ctx& ctx) const {
        const auto it = doc_.props.find(&n);
        if (it == doc_.props.end())
            return;
        Style& s = ctx.style;
        for (const auto& [name, raw] : it->second) {
            const std::string_view v = trim(raw);
            if (v == "inherit")
                continue;
            if (name == "fill") parsePaint(v, s.fill);
            else if (name == "stroke") parsePaint(v, s.stroke);
            else if (name == "fill-opacity") s.fillOpacity = opacityValue(v, s.fillOpacity);
            else if (name == "stroke-opacity") s.strokeOpacity = opacityValue(v, s.strokeOpacity);
            else if (name == "fill-rule") s.fillRule = v == "evenodd" ? FillRule::EvenOdd : FillRule::NonZero;
            else if (name == "clip-rule") s.clipRule = v == "evenodd" ? FillRule::EvenOdd : FillRule::NonZero;
            else if (name == "stroke-width") s.strokeWidth = std::string(v);
            else if (name == "stroke-linecap") s.strokeStyle.cap = v == "round" ? LineCap::Round : v == "square" ? LineCap::Square : LineCap::Butt;
            else if (name == "stroke-linejoin")
                s.strokeStyle.join = v == "round" ? LineJoin::Round : v == "bevel" ? LineJoin::Bevel : LineJoin::Miter;
            else if (name == "stroke-miterlimit") {
                std::string_view t = v;
                double m;
                if (svg::readNumber(t, m) && m >= 1)
                    s.strokeStyle.miterLimit = m;
            } else if (name == "stroke-dasharray") s.dashArray = std::string(v);
            else if (name == "stroke-dashoffset") s.dashOffset = std::string(v);
            else if (name == "marker" || name == "marker-start" || name == "marker-mid" || name == "marker-end") {
                const std::string id = v == "none" ? std::string() : refId(v);
                if (name != "marker-mid" && name != "marker-end")
                    s.markerStart = id;
                if (name != "marker-start" && name != "marker-end")
                    s.markerMid = id;
                if (name != "marker-start" && name != "marker-mid")
                    s.markerEnd = id;
            }
            else if (name == "color") parseColor(v, s.color);
            else if (name == "visibility") s.visible = v != "hidden" && v != "collapse";
            else if (name == "font-family") s.fontFamily = parseFamilies(v);
            else if (name == "font-size") parseFontSize(v, s.fontSize, ctx.vp, s.fontSize);
            else if (name == "font-weight") s.fontWeight = parseFontWeight(v, s.fontWeight);
            else if (name == "font-style") s.italic = v == "italic" || v == "oblique";
            else if (name == "text-anchor") s.textAnchor = v == "middle" ? 1 : v == "end" ? 2 : 0;
            else if (name == "letter-spacing" || name == "word-spacing") {
                double len = 0;
                if (v != "normal" && !parseLength(v, len, ctx.vp, Axis::X))
                    len = 0;
                (name == "letter-spacing" ? s.letterSpacing : s.wordSpacing) = len;
            } else if (name == "text-decoration") {
                s.decoration = (v.find("underline") != std::string_view::npos ? 1 : 0) | (v.find("overline") != std::string_view::npos ? 2 : 0) |
                               (v.find("line-through") != std::string_view::npos ? 4 : 0);
            } else if (name == "dominant-baseline" || name == "alignment-baseline") s.baseline = std::string(v);
            else if (name == "font") { // [style] [variant] [weight] size[/line-height] family
                std::string_view rest = v;
                while (!rest.empty()) {
                    rest = trim(rest);
                    const std::size_t sp = rest.find_first_of(" \t");
                    const std::string_view tok = rest.substr(0, sp);
                    if (tok == "italic" || tok == "oblique") s.italic = true;
                    else if (tok == "normal" || tok == "small-caps") {}
                    else if (tok == "bold" || tok == "bolder" || tok == "lighter" ||
                             (std::isdigit(static_cast<unsigned char>(tok.front())) && tok.size() == 3 && tok.back() == '0'))
                        s.fontWeight = parseFontWeight(tok, s.fontWeight);
                    else if (std::isdigit(static_cast<unsigned char>(tok.front())) || tok.front() == '.') {
                        parseFontSize(tok.substr(0, tok.find('/')), s.fontSize, ctx.vp, s.fontSize);
                        s.fontFamily = parseFamilies(trim(rest.substr(tok.size())));
                        break;
                    } else {
                        break;
                    }
                    rest = sp == std::string_view::npos ? std::string_view{} : rest.substr(sp);
                }
            }
        }
    }

    svg::StrokeStyle strokeStyle(const Ctx& ctx) const {
        svg::StrokeStyle st = ctx.style.strokeStyle;
        double w;
        st.width = parseLength(ctx.style.strokeWidth, w, ctx.vp, Axis::Other) && w >= 0 ? w : 1.0;
        st.dashes.clear();
        std::string_view d = ctx.style.dashArray;
        if (trim(d) != "none") {
            double v;
            for (;;) {
                svg::skipSeparators(d);
                if (d.empty())
                    break;
                // a length, possibly with a unit or %
                std::size_t end = 0;
                while (end < d.size() && d[end] != ',' && !std::isspace(static_cast<unsigned char>(d[end])))
                    ++end;
                if (!parseLength(d.substr(0, end), v, ctx.vp, Axis::Other)) {
                    st.dashes.clear();
                    break;
                }
                st.dashes.push_back(v);
                d.remove_prefix(end);
            }
        }
        if (!parseLength(ctx.style.dashOffset, st.dashOffset, ctx.vp, Axis::Other))
            st.dashOffset = 0;
        return st;
    }

    // ---- geometry ----
    VectorPath shapePath(const Node& n, std::string_view name, const Viewport& vp) const {
        VectorPath p;
        if (name == "path") {
            if (const std::string* d = n.attribute("d"))
                p = svg::parsePathData(*d);
        } else if (name == "rect") {
            const double x = lengthAttr(n, "x", vp, Axis::X, 0), y = lengthAttr(n, "y", vp, Axis::Y, 0);
            const double w = lengthAttr(n, "width", vp, Axis::X, 0), h = lengthAttr(n, "height", vp, Axis::Y, 0);
            if (w <= 0 || h <= 0)
                return p;
            double rx = lengthAttr(n, "rx", vp, Axis::X, -1), ry = lengthAttr(n, "ry", vp, Axis::Y, -1);
            if (rx < 0) rx = ry;
            if (ry < 0) ry = rx;
            rx = std::clamp(rx, 0.0, w / 2);
            ry = std::clamp(ry, 0.0, h / 2);
            if (rx <= 0 || ry <= 0) {
                p.moveTo(x, y).lineTo(x + w, y).lineTo(x + w, y + h).lineTo(x, y + h).close();
            } else {
                p.moveTo(x + rx, y).lineTo(x + w - rx, y);
                svg::arcTo(p, {x + w - rx, y}, rx, ry, 0, false, true, {x + w, y + ry});
                p.lineTo(x + w, y + h - ry);
                svg::arcTo(p, {x + w, y + h - ry}, rx, ry, 0, false, true, {x + w - rx, y + h});
                p.lineTo(x + rx, y + h);
                svg::arcTo(p, {x + rx, y + h}, rx, ry, 0, false, true, {x, y + h - ry});
                p.lineTo(x, y + ry);
                svg::arcTo(p, {x, y + ry}, rx, ry, 0, false, true, {x + rx, y});
                p.close();
            }
        } else if (name == "circle" || name == "ellipse") {
            const double cx = lengthAttr(n, "cx", vp, Axis::X, 0), cy = lengthAttr(n, "cy", vp, Axis::Y, 0);
            double rx, ry;
            if (name == "circle") {
                rx = ry = lengthAttr(n, "r", vp, Axis::Other, 0);
            } else {
                rx = lengthAttr(n, "rx", vp, Axis::X, -1);
                ry = lengthAttr(n, "ry", vp, Axis::Y, -1);
                if (rx < 0) rx = ry; // SVG 2: auto
                if (ry < 0) ry = rx;
            }
            if (rx <= 0 || ry <= 0)
                return p;
            p.moveTo(cx + rx, cy);
            svg::arcTo(p, {cx + rx, cy}, rx, ry, 0, false, true, {cx, cy + ry});
            svg::arcTo(p, {cx, cy + ry}, rx, ry, 0, false, true, {cx - rx, cy});
            svg::arcTo(p, {cx - rx, cy}, rx, ry, 0, false, true, {cx, cy - ry});
            svg::arcTo(p, {cx, cy - ry}, rx, ry, 0, false, true, {cx + rx, cy});
            p.close();
        } else if (name == "line") {
            p.moveTo(lengthAttr(n, "x1", vp, Axis::X, 0), lengthAttr(n, "y1", vp, Axis::Y, 0));
            p.lineTo(lengthAttr(n, "x2", vp, Axis::X, 0), lengthAttr(n, "y2", vp, Axis::Y, 0));
        } else if (name == "polyline" || name == "polygon") {
            const std::string* pts = n.attribute("points");
            if (!pts)
                return p;
            std::string_view s = *pts;
            double x, y;
            bool first = true;
            for (;;) {
                svg::skipSeparators(s);
                if (!svg::readNumber(s, x))
                    break;
                svg::skipSeparators(s);
                if (!svg::readNumber(s, y))
                    break;
                if (first) p.moveTo(x, y);
                else p.lineTo(x, y);
                first = false;
            }
            if (name == "polygon" && !first)
                p.close();
        }
        return p;
    }

    static bool boundsOf(const VectorPath& p, RectF& r) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const FlatContour& c : flattenPath(p, 0.01 * std::max(1.0, p.bounds().width + p.bounds().height) / 100))
            for (const PointF& q : c.points) {
                x0 = std::min(x0, q.x);
                y0 = std::min(y0, q.y);
                x1 = std::max(x1, q.x);
                y1 = std::max(y1, q.y);
            }
        if (x0 > x1)
            return false;
        r = {x0, y0, x1 - x0, y1 - y0};
        return true;
    }

    // Union bounds of the geometry below `n`, in the coordinate system `toLocal` maps into.
    void geometryBounds(const Node& n, const Affine& toLocal, const Viewport& vp, RectF& acc, bool& any, int depth) const {
        if (depth > kMaxDepth)
            return;
        const std::string_view name = localName(n.name);
        Affine t = toLocal;
        if (const std::string* tr = n.attribute("transform")) {
            Affine m;
            if (svg::parseTransform(*tr, m))
                t = t * m;
        }
        if (isShape(name)) {
            RectF r;
            if (!boundsOf(svg::transformPath(shapePath(n, name, vp), t), r))
                return;
            if (!any) {
                acc = r;
                any = true;
            } else {
                const double x0 = std::min(acc.x, r.x), y0 = std::min(acc.y, r.y);
                const double x1 = std::max(acc.x + acc.width, r.x + r.width), y1 = std::max(acc.y + acc.height, r.y + r.height);
                acc = {x0, y0, x1 - x0, y1 - y0};
            }
            return;
        }
        if (name == "text") {
            Ctx c;
            c.vp = vp;
            const TextLayout layout = layoutText(n, c);
            if (!layout.bbox)
                return;
            VectorPath box;
            box.addRect(*layout.bbox);
            RectF r;
            if (!boundsOf(svg::transformPath(box, t), r))
                return;
            if (!any) {
                acc = r;
                any = true;
            } else {
                const double x0 = std::min(acc.x, r.x), y0 = std::min(acc.y, r.y);
                const double x1 = std::max(acc.x + acc.width, r.x + r.width), y1 = std::max(acc.y + acc.height, r.y + r.height);
                acc = {x0, y0, x1 - x0, y1 - y0};
            }
            return;
        }
        if (name == "use") {
            if (const std::string* h = href(n))
                if (const Node* ref = doc_.byId(refId(*h)))
                    geometryBounds(*ref, t * Affine::translate(lengthAttr(n, "x", vp, Axis::X, 0), lengthAttr(n, "y", vp, Axis::Y, 0)),
                                   vp, acc, any, depth + 1);
            return;
        }
        if (name == "g" || name == "a" || name == "svg" || name == "switch" || name == "symbol")
            for (const auto& c : n.children)
                geometryBounds(*c, t, vp, acc, any, depth + 1);
    }

    // ---- paint ----
    const Node* gradientWith(const Node& g, const char* attr) const { // follows href for attributes
        const Node* n = &g;
        for (int i = 0; n && i < 16; ++i) {
            if (n->attribute(attr))
                return n;
            const std::string* h = href(*n);
            n = h ? doc_.byId(refId(*h)) : nullptr;
        }
        return nullptr;
    }

    const Node* gradientStops(const Node& g) const {
        const Node* n = &g;
        for (int i = 0; n && i < 16; ++i) {
            for (const auto& c : n->children)
                if (localName(c->name) == "stop")
                    return n;
            const std::string* h = href(*n);
            n = h ? doc_.byId(refId(*h)) : nullptr;
        }
        return nullptr;
    }

    // <pattern>: attributes and content follow href; the tile is rendered once at the device scale.
    bool resolvePattern(const Node& pat, double opacity, const std::optional<RectF>& bbox, const Ctx& ctx, PaintSource& out) const {
        if (ctx.patternDepth >= 2) // (one level of patterns within patterns; deeper nesting grows exponentially)
            return false;
        if (ctx.depth > kMaxDepth)
            return false;
        auto attr = [&](const char* name) -> const std::string* {
            const Node* n = gradientWith(pat, name);
            return n ? n->attribute(name) : nullptr;
        };
        const std::string* pu = attr("patternUnits");
        const bool bboxUnits = !pu || *pu != "userSpaceOnUse";
        const std::string* cu = attr("patternContentUnits");
        const bool contentBbox = cu && *cu == "objectBoundingBox";
        if ((bboxUnits || contentBbox) && (!bbox || bbox->width <= 0 || bbox->height <= 0))
            return false;
        auto len = [&](const char* name, Axis axis) {
            const std::string* v = attr(name);
            const std::string s = v ? *v : "0";
            double r = 0;
            if (bboxUnits) {
                std::string_view t = s;
                if (!svg::readNumber(t, r))
                    return 0.0;
                r = trim(t) == "%" ? r / 100.0 : r;
                return axis == Axis::X ? bbox->x + r * bbox->width - (std::string_view(name) == "width" ? bbox->x : 0.0)
                                       : bbox->y + r * bbox->height - (std::string_view(name) == "height" ? bbox->y : 0.0);
            }
            return parseLength(s, r, ctx.vp, axis) ? r : 0.0;
        };
        const double x = len("x", Axis::X), y = len("y", Axis::Y), w = len("width", Axis::X), h = len("height", Axis::Y);
        if (!(w > 0) || !(h > 0))
            return false; // (no tile: not painted)
        Affine space = ctx.ctm;
        if (const std::string* t = attr("patternTransform")) {
            Affine m;
            if (svg::parseTransform(*t, m))
                space = space * m;
        }
        // the tile's pixels: its size at the device scale (bounded)
        const double sx = std::hypot(space.a, space.b), sy = std::hypot(space.c, space.d);
        // (clamped as doubles: huge or NaN sizes from the file)
        const auto tileSide = [](double v) { return v >= 1.0 ? (v < 2048.0 ? static_cast<int>(v) : 2048) : 1; };
        const int tw = tileSide(std::ceil(w * sx)), th = tileSide(std::ceil(h * sy));
        // the content: the first pattern of the href chain that has children
        const Node* content = &pat;
        for (int i = 0; content && content->children.empty() && i < 16; ++i) {
            const std::string* hr = href(*content);
            content = hr ? doc_.byId(refId(*hr)) : nullptr;
        }
        auto img = std::make_shared<Image>(tw, th);
        if (content) {
            Ctx c;
            c.depth = ctx.depth + 1;
            c.patternDepth = ctx.patternDepth + 1;
            c.markerDepth = ctx.markerDepth;
            c.vp = ctx.vp;
            applyStyle(*content, c);
            Affine inner = Affine::scale(tw / w, th / h);
            bool hasVb = false;
            Viewport vbInner;
            if (attr("viewBox")) {
                const Node* vbNode = gradientWith(pat, "viewBox");
                inner = inner * viewBoxTransform(*vbNode, 0, 0, w, h, hasVb, vbInner);
                c.vp = vbInner;
            } else if (contentBbox) {
                inner = inner * Affine::scale(bbox->width, bbox->height);
            }
            c.ctm = inner;
            for (const auto& child : content->children)
                renderNode(*child, c, *img, false);
        }
        const double a = std::clamp(opacity, 0.0, 1.0);
        if (a < 1.0)
            for (int yy = 0; yy < th; ++yy) {
                std::uint8_t* q = img->scanLine(yy);
                for (int i = 0; i < tw * 4; ++i)
                    q[i] = static_cast<std::uint8_t>(std::lround(q[i] * a));
            }
        out.kind = PaintSource::Kind::Pattern;
        out.tile = std::move(img);
        out.toGradient = space.inverse();
        out.tileX = x;
        out.tileY = y;
        out.tileW = w;
        out.tileH = h;
        return true;
    }

    // ---- markers ----
    // The path's vertices with the directions in and out (radians; NaN: none).
    struct Vertex {
        PointF p;
        double in = std::nan(""), out = std::nan("");
    };
    static std::vector<Vertex> pathVertices(const VectorPath& path) {
        std::vector<Vertex> v;
        PointF cur{}, start{};
        std::size_t subStart = 0;
        auto dir = [](PointF a, PointF b) { return std::atan2(b.y - a.y, b.x - a.x); };
        auto same = [](PointF a, PointF b) { return std::abs(a.x - b.x) < 1e-12 && std::abs(a.y - b.y) < 1e-12; };
        auto segment = [&](PointF to, double outDir, double inDir) {
            if (!v.empty())
                v.back().out = outDir;
            v.push_back({to, inDir, std::nan("")});
            cur = to;
        };
        for (const VectorPath::Element& e : path.elements()) {
            switch (e.command) {
            case VectorPath::Command::MoveTo:
                cur = start = e.p[0];
                subStart = v.size();
                v.push_back({cur, std::nan(""), std::nan("")});
                break;
            case VectorPath::Command::LineTo: {
                const double d = dir(cur, e.p[0]);
                segment(e.p[0], d, d);
                break;
            }
            case VectorPath::Command::QuadTo: {
                const PointF c = e.p[0], to = e.p[1];
                segment(to, dir(cur, same(c, cur) ? to : c), dir(same(c, to) ? cur : c, to));
                break;
            }
            case VectorPath::Command::CubicTo: {
                const PointF c1 = e.p[0], c2 = e.p[1], to = e.p[2];
                const PointF a = same(c1, cur) ? (same(c2, cur) ? to : c2) : c1;
                const PointF b = same(c2, to) ? (same(c1, to) ? cur : c1) : c2;
                segment(to, dir(cur, a), dir(b, to));
                break;
            }
            case VectorPath::Command::Close: {
                const double d = dir(cur, start);
                if (!same(cur, start))
                    segment(start, d, d);
                // the closing vertex joins the first: its out direction is the subpath's first
                if (subStart < v.size()) {
                    v.back().out = v[subStart].out;
                    v[subStart].in = v.back().in;
                }
                cur = start;
                break;
            }
            }
        }
        return v;
    }

    void drawMarkers(const VectorPath& path, const Ctx& ctx, Image& target, double opacity) const {
        if (ctx.markerDepth >= 2) // (one level of markers within markers; deeper nesting grows exponentially)
            return;
        const Style& st = ctx.style;
        if (st.markerStart.empty() && st.markerMid.empty() && st.markerEnd.empty())
            return;
        const std::vector<Vertex> vs = pathVertices(path);
        if (vs.empty())
            return;
        const double strokeW = strokeStyle(ctx).width;
        for (std::size_t i = 0; i < vs.size(); ++i) {
            const bool first = i == 0, last = i + 1 == vs.size();
            const std::string& id = first ? st.markerStart : last ? st.markerEnd : st.markerMid;
            if (id.empty())
                continue;
            const Node* m = doc_.byId(id);
            if (!m || localName(m->name) != "marker")
                continue;
            // the direction: the bisector of in and out (one of them at the ends)
            const Vertex& v = vs[i];
            double angle = std::isnan(v.in) ? v.out : std::isnan(v.out) ? v.in : 0.0;
            if (!std::isnan(v.in) && !std::isnan(v.out)) {
                const double dx = std::cos(v.in) + std::cos(v.out), dy = std::sin(v.in) + std::sin(v.out);
                angle = std::abs(dx) + std::abs(dy) < 1e-12 ? v.in : std::atan2(dy, dx);
            }
            if (std::isnan(angle))
                angle = 0.0;
            const std::string* orient = m->attribute("orient");
            double rot = 0.0;
            if (orient && (*orient == "auto" || *orient == "auto-start-reverse")) {
                rot = angle + (first && *orient == "auto-start-reverse" ? 3.14159265358979323846 : 0.0);
            } else if (orient) {
                std::string_view t = *orient;
                double deg = 0;
                if (svg::readNumber(t, deg)) {
                    t = trim(t);
                    rot = (t == "rad" ? deg : t == "grad" ? deg * 0.9 : t == "turn" ? deg * 360 : deg) * (t == "rad" ? 1.0 : 3.14159265358979323846 / 180.0);
                }
            }
            const double mw = lengthAttr(*m, "markerWidth", ctx.vp, Axis::X, 3.0), mh = lengthAttr(*m, "markerHeight", ctx.vp, Axis::Y, 3.0);
            if (!(mw > 0) || !(mh > 0))
                continue;
            const std::string* mu = m->attribute("markerUnits");
            const double scale = mu && *mu == "userSpaceOnUse" ? 1.0 : strokeW;
            bool hasVb = false;
            Viewport inner;
            const Affine vb = viewBoxTransform(*m, 0, 0, mw, mh, hasVb, inner);
            const PointF ref = vb.map({lengthAttr(*m, "refX", inner, Axis::X, 0.0), lengthAttr(*m, "refY", inner, Axis::Y, 0.0)});
            const double c = std::cos(rot), s = std::sin(rot);
            Ctx mc;
            mc.depth = ctx.depth + 1;
            mc.markerDepth = ctx.markerDepth + 1;
            mc.patternDepth = ctx.patternDepth; // (else markers and patterns in turn would nest without end)
            if (mc.depth > kMaxDepth)
                return;
            mc.vp = hasVb ? inner : Viewport{mw, mh};
            applyStyle(*m, mc);
            mc.ctm = ctx.ctm * Affine::translate(v.p.x, v.p.y) * Affine{c, s, -s, c, 0, 0} * Affine::scale(scale, scale) *
                     Affine::translate(-ref.x, -ref.y) * vb;
            // overflow: the content is clipped to the marker viewport unless it says visible
            const std::string* ov = m->attribute("overflow");
            const bool clip = !ov || (*ov != "visible" && *ov != "auto");
            if (!clip) {
                for (const auto& child : m->children)
                    renderNode(*child, mc, target, false);
                continue;
            }
            Image layer(target.width(), target.height());
            for (const auto& child : m->children)
                renderNode(*child, mc, layer, false);
            Image region(target.width(), target.height());
            PaintSource white;
            white.kind = PaintSource::Kind::Solid;
            white.solid[3] = 255;
            const Affine t = ctx.ctm * Affine::translate(v.p.x, v.p.y) * Affine{c, s, -s, c, 0, 0} * Affine::scale(scale, scale) *
                             Affine::translate(-ref.x, -ref.y);
            fillPolygons(region, {{t.map({0, 0}), t.map({mw, 0}), t.map({mw, mh}), t.map({0, mh})}}, FillRule::NonZero, white);
            multiplyAlpha(layer, region);
            compositeOver(target, layer, opacity);
        }
    }

    // Solid color as premultiplied BGRA with an extra opacity.
    static void premul(Color c, double opacity, std::uint8_t out[4]) {
        storePremultiplied(out, c.r, c.g, c.b, static_cast<std::uint8_t>(std::lround(c.a * std::clamp(opacity, 0.0, 1.0))));
    }

    bool resolvePaint(const Paint& p, double opacity, const std::optional<RectF>& bbox, const Ctx& ctx, PaintSource& out) const {
        out = {};
        auto solid = [&](Color c) {
            out.kind = PaintSource::Kind::Solid;
            premul(c, opacity, out.solid);
            return out.solid[3] > 0;
        };
        switch (p.kind) {
        case Paint::Kind::None: return false;
        case Paint::Kind::Solid: return solid(p.color);
        case Paint::Kind::CurrentColor: return solid(ctx.style.color);
        case Paint::Kind::Url: break;
        }
        auto fallback = [&] {
            if (p.fallbackKind == Paint::Kind::Solid) return solid(p.fallback);
            if (p.fallbackKind == Paint::Kind::CurrentColor) return solid(ctx.style.color);
            return false;
        };
        const Node* g = doc_.byId(p.url);
        if (!g)
            return fallback();
        const std::string_view gname = localName(g->name);
        if (gname == "pattern")
            return resolvePattern(*g, opacity, bbox, ctx, out) || fallback();
        if (gname != "linearGradient" && gname != "radialGradient")
            return fallback();
        auto attr = [&](const char* name) -> const std::string* {
            const Node* n = gradientWith(*g, name);
            return n ? n->attribute(name) : nullptr;
        };
        const std::string* units = attr("gradientUnits");
        const bool bboxUnits = !units || *units != "userSpaceOnUse";
        Affine space = ctx.ctm;
        if (bboxUnits) {
            if (!bbox || bbox->width <= 0 || bbox->height <= 0)
                return false; // SVG: no bounding box -> the element is not painted
            space = space * Affine::translate(bbox->x, bbox->y) * Affine::scale(bbox->width, bbox->height);
        }
        if (const std::string* t = attr("gradientTransform")) {
            Affine m;
            if (svg::parseTransform(*t, m))
                space = space * m;
        }
        out.toGradient = space.inverse();
        // coordinates: fractions/percent of the bbox, or user lengths
        auto coord = [&](const char* name, const char* def, Axis axis) {
            const std::string* v = attr(name);
            const std::string s = v ? *v : def;
            double r;
            if (bboxUnits) { // a fraction or a percentage of the bounding box
                std::string_view t = s;
                if (!svg::readNumber(t, r))
                    return 0.0;
                return trim(t) == "%" ? r / 100.0 : r;
            }
            return parseLength(s, r, ctx.vp, axis) ? r : 0.0;
        };
        if (gname == "linearGradient") {
            out.kind = PaintSource::Kind::Linear;
            out.x1 = coord("x1", "0%", Axis::X);
            out.y1 = coord("y1", "0%", Axis::Y);
            out.x2 = coord("x2", "100%", Axis::X);
            out.y2 = coord("y2", "0%", Axis::Y);
        } else {
            out.kind = PaintSource::Kind::Radial;
            out.cx = coord("cx", "50%", Axis::X);
            out.cy = coord("cy", "50%", Axis::Y);
            out.r = coord("r", "50%", Axis::Other);
            out.fx = attr("fx") ? coord("fx", "50%", Axis::X) : out.cx;
            out.fy = attr("fy") ? coord("fy", "50%", Axis::Y) : out.cy;
            out.fr = coord("fr", "0%", Axis::Other);
            if (out.r <= 0)
                out.kind = PaintSource::Kind::Solid; // the last stop's color (below)
        }
        if (const std::string* sm = attr("spreadMethod"))
            out.spread = *sm == "reflect" ? 1 : *sm == "repeat" ? 2 : 0;

        // stops
        struct Stop {
            double offset;
            double c[4]; // straight 0..255 (B, G, R, A)
        };
        std::vector<Stop> stops;
        if (const Node* holder = gradientStops(*g)) {
            double last = 0;
            for (const auto& c : holder->children) {
                if (localName(c->name) != "stop")
                    continue;
                double off = 0;
                if (const std::string* o = c->attribute("offset"))
                    off = opacityValue(*o, 0); // number or percentage, clamped to 0..1
                off = std::max(off, last);
                last = off;
                Color col = Color::fromRgb(0, 0, 0);
                double sop = 1;
                // stop-color/stop-opacity: attribute, style, stylesheet (cascaded); currentColor from the stop's color
                // currentColor: the 'color' inherited along the stop's own ancestors
                Color cur = Color::fromRgb(0, 0, 0);
                for (const Node* a = c.get(); a; a = a->parent)
                    if (const std::string* cc = doc_.declared(*a, "color"); cc && trim(*cc) != "inherit") {
                        parseColor(*cc, cur);
                        break;
                    }
                if (const std::string* sc = doc_.declared(*c, "stop-color")) {
                    if (lower(trim(*sc)) == "currentcolor")
                        col = cur;
                    else
                        parseColor(*sc, col);
                }
                if (const std::string* so = doc_.declared(*c, "stop-opacity"))
                    sop = opacityValue(*so, 1);
                const double a = col.a / 255.0 * sop * std::clamp(opacity, 0.0, 1.0);
                stops.push_back({off, {static_cast<double>(col.b), static_cast<double>(col.g), static_cast<double>(col.r), a * 255.0}});
            }
        }
        if (stops.empty())
            return false;
        if (stops.size() == 1 || out.kind == PaintSource::Kind::Solid) {
            const Stop& s = stops.back();
            out.kind = PaintSource::Kind::Solid;
            storePremultiplied(out.solid, static_cast<std::uint8_t>(s.c[2]), static_cast<std::uint8_t>(s.c[1]),
                               static_cast<std::uint8_t>(s.c[0]), static_cast<std::uint8_t>(std::lround(s.c[3])));
            return out.solid[3] > 0;
        }
        for (int i = 0; i < 256; ++i) {
            const double t = i / 255.0;
            std::size_t k = 0;
            while (k + 1 < stops.size() && stops[k + 1].offset < t)
                ++k;
            const Stop& a = stops[k];
            const Stop& b = stops[std::min(k + 1, stops.size() - 1)];
            double u = 0;
            if (t <= a.offset)
                u = 0;
            else if (t >= b.offset)
                u = 1;
            else
                u = (t - a.offset) / (b.offset - a.offset);
            if (k == 0 && t < a.offset)
                u = 0;
            // interpolated in straight (non-premultiplied) color, like librsvg/cairo
            double v[4];
            for (int c = 0; c < 4; ++c)
                v[c] = a.c[c] + (b.c[c] - a.c[c]) * u;
            auto& e = out.ramp[static_cast<std::size_t>(i)];
            for (int c = 0; c < 3; ++c)
                e[static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(std::lround(v[c] * v[3] / 255.0));
            e[3] = static_cast<std::uint8_t>(std::lround(v[3]));
        }
        return true;
    }

    // ---- drawing ----
    static void blendPixel(std::uint8_t* d, const std::uint8_t* s, std::uint32_t cover) {
        std::uint32_t sa = s[3];
        std::uint32_t sc[4] = {s[0], s[1], s[2], s[3]};
        if (cover < 255) {
            for (std::uint32_t& c : sc)
                c = div255(c * cover);
            sa = sc[3];
        }
        if (sa == 0)
            return;
        const std::uint32_t inv = 255u - sa;
        for (int k = 0; k < 4; ++k)
            d[k] = static_cast<std::uint8_t>(sc[k] + div255(d[k] * inv));
    }

    static void fillPolygons(Image& target, std::vector<std::vector<PointF>> polys, FillRule rule, const PaintSource& paint) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const auto& p : polys)
            for (const PointF& q : p) {
                x0 = std::min(x0, q.x);
                y0 = std::min(y0, q.y);
                x1 = std::max(x1, q.x);
                y1 = std::max(y1, q.y);
            }
        if (x0 > x1)
            return;
        // (clamped before the conversion: huge, infinite or NaN coordinates from the file)
        const auto toPixel = [](double v, int hi) { return v >= 0 ? (v < hi ? static_cast<int>(v) : hi) : 0; };
        const int bx = toPixel(std::floor(x0), target.width()), by = toPixel(std::floor(y0), target.height());
        const int ex = toPixel(std::ceil(x1), target.width()), ey = toPixel(std::ceil(y1), target.height());
        if (ex <= bx || ey <= by)
            return;
        for (auto& p : polys)
            for (PointF& q : p) {
                q.x -= bx;
                q.y -= by;
            }
        const int w = ex - bx, h = ey - by;
        const std::vector<std::uint8_t> cov = rasterizePolygons(polys, rule, w, h);
        for (int y = 0; y < h; ++y) {
            std::uint8_t* row = target.scanLine(by + y) + static_cast<std::size_t>(bx) * 4u;
            const std::uint8_t* c = cov.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
            for (int x = 0; x < w; ++x) {
                if (!c[x])
                    continue;
                const std::uint8_t* s = paint.at(bx + x + 0.5, by + y + 0.5);
                if (s)
                    blendPixel(row + x * 4, s, c[x]);
            }
        }
    }

    static std::vector<std::vector<PointF>> mapPolys(std::vector<std::vector<PointF>> polys, const Affine& t) {
        for (auto& p : polys)
            for (PointF& q : p)
                q = t.map(q);
        return polys;
    }

    void drawShape(const Node& n, std::string_view name, const Ctx& ctx, Image& target, double opacity) const {
        if (!ctx.style.visible)
            return;
        const VectorPath path = shapePath(n, name, ctx.vp);
        if (path.isEmpty())
            return;
        std::optional<RectF> bbox;
        RectF r;
        if (boundsOf(path, r))
            bbox = r;
        drawPath(path, bbox, name != "line", ctx, target, opacity);
        if (name == "path" || name == "line" || name == "polyline" || name == "polygon")
            drawMarkers(path, ctx, target, opacity);
    }

    // Fills and strokes a path in user space with the context's style; `bbox` for objectBoundingBox paints.
    void drawPath(const VectorPath& path, const std::optional<RectF>& bbox, bool fill, const Ctx& ctx, Image& target, double opacity) const {
        PaintSource ps;
        // fill (lines have no interior; open polylines/paths are closed implicitly)
        if (fill && resolvePaint(ctx.style.fill, ctx.style.fillOpacity * opacity, bbox, ctx, ps))
            fillPolygons(target, svg::transformPath(path, ctx.ctm).toPolygons(kTolerance), ctx.style.fillRule, ps);
        if (resolvePaint(ctx.style.stroke, ctx.style.strokeOpacity * opacity, bbox, ctx, ps)) {
            const double scale = std::max(1e-9, ctx.ctm.meanScale());
            const auto polys = svg::strokeToPolygons(path, strokeStyle(ctx), kTolerance / scale);
            fillPolygons(target, mapPolys(polys, ctx.ctm), FillRule::NonZero, ps);
        }
    }

    // ---- text ----
    struct TextRun {
        const Ctx* ctx;         // style of these glyphs
        VectorPath path;        // glyph outlines (and decorations) in user space
    };
    struct TextLayout {
        std::vector<std::unique_ptr<Ctx>> contexts; // one per text/tspan element
        std::vector<TextRun> runs;
        std::optional<RectF> bbox;
    };

    std::shared_ptr<const font::Font> fontFor(const Style& s) const {
        std::string key;
        for (const std::string& f : s.fontFamily)
            key += f + ",";
        key += "#" + std::to_string(s.fontWeight) + (s.italic ? "i" : "");
        if (const auto it = fonts_.find(key); it != fonts_.end())
            return it->second;
        auto f = font::match(s.fontFamily, s.fontWeight, s.italic);
        fonts_.emplace(key, f);
        return f;
    }

    TextLayout layoutText(const Node& text, const Ctx& textCtx) const {
        TextLayout out;
        struct Glyph {
            std::shared_ptr<const font::Font> font;
            int glyph;
            double x, y;    // pen position (baseline origin)
            const Ctx* ctx;
            int chunk;
            double advance;
            double rotate = 0;   // degrees (rotate attribute)
            int path = -1;       // textPath: index into paths; x is then the distance along it
        };
        std::vector<Glyph> glyphs;
        struct Positional {
            std::vector<double> x, y, dx, dy, rotate;
            std::size_t counter = 0;
        };
        // textPath: the path flattened to a polyline with the cumulative lengths
        struct OnPath {
            std::vector<PointF> pts;
            std::vector<double> at; // distance at each point
            double length() const { return at.empty() ? 0.0 : at.back(); }
            // the point and the direction (radians) at distance s
            bool place(double s, PointF& p, double& angle) const {
                if (pts.size() < 2 || s < 0 || s > length())
                    return false;
                const auto it = std::upper_bound(at.begin(), at.end(), s);
                std::size_t i = it == at.end() ? at.size() - 1 : static_cast<std::size_t>(it - at.begin());
                i = std::max<std::size_t>(i, 1);
                const double seg = at[i] - at[i - 1], t = seg > 0 ? (s - at[i - 1]) / seg : 0.0;
                p = {pts[i - 1].x + (pts[i].x - pts[i - 1].x) * t, pts[i - 1].y + (pts[i].y - pts[i - 1].y) * t};
                angle = std::atan2(pts[i].y - pts[i - 1].y, pts[i].x - pts[i - 1].x);
                return true;
            }
        };
        std::vector<OnPath> paths;
        int currentPath = -1;
        std::vector<Positional> stack;
        double penX = 0, penY = 0;
        int chunk = -1;
        bool lastWasSpace = true; // collapses leading spaces
        bool preserve = false;
        int prevGlyph = -1;
        const font::Font* prevFont = nullptr;

        auto lengths = [&](const Node& n, const char* name, const Ctx& c, Axis axis) {
            std::vector<double> v;
            if (const std::string* a = n.attribute(name)) {
                std::string_view rest = *a;
                for (;;) {
                    svg::skipSeparators(rest);
                    if (rest.empty())
                        break;
                    std::size_t end = 0;
                    while (end < rest.size() && rest[end] != ',' && !std::isspace(static_cast<unsigned char>(rest[end])))
                        ++end;
                    double len;
                    if (!parseLength(rest.substr(0, end), len, c.vp, axis))
                        break;
                    v.push_back(len);
                    rest.remove_prefix(end);
                }
            }
            return v;
        };

        auto addChar = [&](char32_t cp, const Ctx& c) {
            // positional attributes: the innermost element with a value for this character
            std::optional<double> ax, ay, rot;
            double ddx = 0, ddy = 0;
            bool gotDx = false, gotDy = false;
            for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
                const std::size_t i = it->counter;
                if (!ax && i < it->x.size()) ax = it->x[i];
                if (!ay && i < it->y.size()) ay = it->y[i];
                if (!gotDx && i < it->dx.size()) { ddx = it->dx[i]; gotDx = true; }
                if (!gotDy && i < it->dy.size()) { ddy = it->dy[i]; gotDy = true; }
                if (!rot && !it->rotate.empty()) // (the last value goes on for the rest)
                    rot = it->rotate[std::min(i, it->rotate.size() - 1)];
            }
            if (currentPath >= 0) // (on a path x/y don't start chunks: the distance runs on)
                ax.reset(), ay.reset();
            for (Positional& p : stack)
                ++p.counter;
            if (ax || ay || chunk < 0) {
                ++chunk;
                prevGlyph = -1;
            }
            if (ax) penX = *ax;
            if (ay) penY = *ay;
            penX += ddx;
            penY += ddy;
            auto font = fontFor(c.style);
            if (!font)
                return;
            int g = font->glyphIndex(cp);
            if (g == 0 && cp > 32)
                if (auto fb = font::fallbackFor(cp, c.style.fontWeight, c.style.italic)) {
                    font = fb;
                    g = font->glyphIndex(cp);
                }
            const double scale = c.style.fontSize / font->unitsPerEm();
            if (prevGlyph >= 0 && prevFont == font.get())
                penX += font->kerning(prevGlyph, g) * scale;
            double adv = font->advance(g) * scale + c.style.letterSpacing;
            if (cp == U' ')
                adv += c.style.wordSpacing;
            glyphs.push_back({font, g, penX, penY, &c, chunk, adv, rot.value_or(0.0), currentPath});
            penX += adv;
            prevGlyph = g;
            prevFont = font.get();
        };

        // walks text, tspan and a elements in document order
        std::function<void(const Node&, const Ctx&, int)> walk = [&](const Node& n, const Ctx& parent, int depth) {
            if (depth > kMaxDepth)
                return;
            if (const std::string* d = doc_.declared(n, "display"); d && trim(*d) == "none")
                return;
            auto own = std::make_unique<Ctx>(parent);
            applyStyle(n, *own);
            const Ctx& c = *own;
            out.contexts.push_back(std::move(own));
            const bool savedPreserve = preserve;
            if (const std::string* sp = n.attribute("xml:space"))
                preserve = *sp == "preserve";
            std::vector<double> rotate;
            if (const std::string* r = n.attribute("rotate")) {
                std::string_view rest = *r;
                double v;
                for (;;) {
                    svg::skipSeparators(rest);
                    if (rest.empty() || !svg::readNumber(rest, v))
                        break;
                    rotate.push_back(v);
                }
            }
            stack.push_back({lengths(n, "x", c, Axis::X), lengths(n, "y", c, Axis::Y), lengths(n, "dx", c, Axis::X), lengths(n, "dy", c, Axis::Y),
                             std::move(rotate)});
            for (const auto& child : n.children) {
                const std::string_view cn = localName(child->name);
                if (cn == "#text") {
                    for (char32_t cp : utf8ToUtf32(child->text)) {
                        if (!preserve) { // SVG default white space handling
                            if (cp == U'\n' || cp == U'\r')
                                continue;
                            if (cp == U'\t')
                                cp = U' ';
                            if (cp == U' ' && lastWasSpace)
                                continue;
                        } else if (cp == U'\n' || cp == U'\r' || cp == U'\t') {
                            cp = U' ';
                        }
                        lastWasSpace = cp == U' ';
                        addChar(cp, c);
                    }
                } else if (cn == "tspan" || cn == "a") {
                    walk(*child, c, depth + 1);
                } else if (cn == "textPath" && currentPath < 0) {
                    // the path: href to a path element (with its transform), or SVG 2's path attribute
                    VectorPath path;
                    if (const std::string* pd = child->attribute("path")) {
                        path = svg::parsePathData(*pd);
                    } else if (const std::string* h = href(*child)) {
                        if (const Node* ref = doc_.byId(refId(*h)); ref && localName(ref->name) == "path") {
                            if (const std::string* rd = ref->attribute("d"))
                                path = svg::parsePathData(*rd);
                            if (const std::string* t = ref->attribute("transform")) {
                                Affine m;
                                if (svg::parseTransform(*t, m))
                                    path = svg::transformPath(path, m);
                            }
                        }
                    }
                    OnPath op;
                    // (open contours: toPolygons drops a two-point line, it has no area)
                    for (const FlatContour& contour : flattenPath(path, kTolerance / std::max(1e-9, c.ctm.meanScale())))
                        for (const PointF& q : contour.points) {
                            op.at.push_back(op.pts.empty() ? 0.0 : op.at.back() + std::hypot(q.x - op.pts.back().x, q.y - op.pts.back().y));
                            op.pts.push_back(q);
                        }
                    if (op.pts.size() < 2)
                        continue; // (no path: the text isn't rendered)
                    double start = 0;
                    if (const std::string* so = child->attribute("startOffset")) {
                        std::string_view t = *so;
                        double v;
                        if (svg::readNumber(t, v))
                            start = trim(t) == "%" ? v / 100.0 * op.length() : (parseLength(*so, v, c.vp, Axis::X) ? v : 0.0);
                    }
                    paths.push_back(std::move(op));
                    currentPath = static_cast<int>(paths.size()) - 1;
                    ++chunk; // a new text chunk along the path
                    prevGlyph = -1;
                    penX = start;
                    penY = 0;
                    walk(*child, c, depth + 1);
                    currentPath = -1;
                }
            }
            stack.pop_back();
            preserve = savedPreserve;
        };
        walk(text, textCtx, 0);
        // a trailing space is removed
        if (!glyphs.empty() && !preserve && glyphs.back().glyph == glyphs.back().font->glyphIndex(U' '))
            glyphs.pop_back();

        // text-anchor per chunk
        for (int k = 0; k <= chunk; ++k) {
            double x0 = 1e300, x1 = -1e300;
            int anchor = 0;
            bool first = true;
            for (const Glyph& g : glyphs)
                if (g.chunk == k) {
                    if (first)
                        anchor = g.ctx->style.textAnchor;
                    first = false;
                    x0 = std::min(x0, g.x);
                    x1 = std::max(x1, g.x + g.advance - g.ctx->style.letterSpacing);
                }
            if (first || anchor == 0)
                continue;
            const double shift = anchor == 1 ? -(x1 - x0) / 2 : -(x1 - x0);
            for (Glyph& g : glyphs)
                if (g.chunk == k)
                    g.x += shift;
        }

        // outlines, grouped into runs of the same style
        double bx0 = 1e300, by0 = 1e300, bx1 = -1e300, by1 = -1e300;
        for (const Glyph& g : glyphs) {
            if (out.runs.empty() || out.runs.back().ctx != g.ctx)
                out.runs.push_back({g.ctx, {}});
            VectorPath& p = out.runs.back().path;
            const Style& st = g.ctx->style;
            const double scale = st.fontSize / g.font->unitsPerEm();
            double base = g.y;
            const double asc = g.font->ascender() * scale, desc = g.font->descender() * scale;
            const std::string& bl = st.baseline;
            if (bl == "middle" || bl == "central") base += (asc + desc) / 2;
            else if (bl == "hanging" || bl == "text-before-edge" || bl == "text-top") base += asc;
            else if (bl == "text-after-edge" || bl == "ideographic" || bl == "text-bottom") base += desc;
            // synthetic oblique when an italic face is missing
            const double skew = st.italic && !g.font->info().italic ? 0.2 : 0.0;
            // where the glyph's origin goes and its direction: on a path the point under its middle
            PointF origin{g.x, base};
            double dirAngle = 0.0, along = 0.0;
            if (g.path >= 0) {
                PointF at;
                if (!paths[static_cast<std::size_t>(g.path)].place(g.x + g.advance / 2, at, dirAngle))
                    continue; // (beyond the path's ends: not rendered)
                origin = at;
                along = -g.advance / 2; // (the middle sits on the point)
            }
            const double ang = dirAngle + g.rotate * 3.14159265358979323846 / 180.0;
            const double ca = std::cos(ang), sa = std::sin(ang);
            const double lift = g.path >= 0 ? base : 0.0; // on a path: dy / baseline shifts move across it
            auto m = [&](PointF q) {
                const double lx = along + (q.x + q.y * skew) * scale, ly = lift - q.y * scale;
                return PointF{origin.x + lx * ca - ly * sa, origin.y + lx * sa + ly * ca};
            };
            const VectorPath glyphPath = g.font->outline(g.glyph);
            for (const VectorPath::Element& e : glyphPath.elements()) {
                const PointF a = m(e.p[0]), b = m(e.p[1]), c = m(e.p[2]);
                switch (e.command) {
                case VectorPath::Command::MoveTo: p.moveTo(a.x, a.y); break;
                case VectorPath::Command::LineTo: p.lineTo(a.x, a.y); break;
                case VectorPath::Command::QuadTo: p.quadTo(a.x, a.y, b.x, b.y); break;
                case VectorPath::Command::CubicTo: p.cubicTo(a.x, a.y, b.x, b.y, c.x, c.y); break;
                case VectorPath::Command::Close: p.close(); break;
                }
            }
            if (st.decoration && g.path < 0 && g.rotate == 0.0) {
                const double thick = g.font->underlineThickness() * scale;
                auto bar = [&](double yTop) { p.addRect({g.x, yTop, g.advance, thick}); };
                if (st.decoration & 1) bar(base - g.font->underlinePosition() * scale - thick / 2);
                if (st.decoration & 2) bar(base - asc);
                if (st.decoration & 4) bar(base - (asc + desc) * 0.35 - thick / 2);
            }
            // bbox: the glyph cells (advance x ascent..descent), as SVG defines it for text
            const double ascU = g.font->ascender(), descU = g.font->descender();
            for (const PointF q : {m({0, ascU}), m({g.advance / scale, ascU}), m({0, descU}), m({g.advance / scale, descU})}) {
                bx0 = std::min(bx0, q.x);
                bx1 = std::max(bx1, q.x);
                by0 = std::min(by0, q.y);
                by1 = std::max(by1, q.y);
            }
        }
        if (bx0 < bx1)
            out.bbox = RectF{bx0, by0, bx1 - bx0, by1 - by0};
        return out;
    }

    void drawText(const Node& text, const Ctx& ctx, Image& target, double opacity) const {
        const TextLayout layout = layoutText(text, ctx);
        for (const TextRun& run : layout.runs)
            if (run.ctx->style.visible && !run.path.isEmpty())
                drawPath(run.path, layout.bbox, true, *run.ctx, target, opacity);
    }

    void drawImage(const Node& n, const Ctx& ctx, Image& target, double opacity) const {
        const auto it = doc_.images.find(&n);
        if (it == doc_.images.end() || !ctx.style.visible)
            return;
        const Image& img = it->second;
        const double x = lengthAttr(n, "x", ctx.vp, Axis::X, 0), y = lengthAttr(n, "y", ctx.vp, Axis::Y, 0);
        const double w = lengthAttr(n, "width", ctx.vp, Axis::X, img.width()), h = lengthAttr(n, "height", ctx.vp, Axis::Y, img.height());
        drawImageAt(img, x, y, w, h, n.attribute("preserveAspectRatio"), ctx, target, opacity);
    }

    // A picture into the rectangle (x, y, w, h) of user space, by preserveAspectRatio.
    void drawImageAt(const Image& img, double x, double y, double w, double h, const std::string* par, const Ctx& ctx, Image& target,
                     double opacity) const {
        if (w <= 0 || h <= 0 || img.isNull())
            return;
        // the image as if it had viewBox="0 0 iw ih"
        Node fake;
        fake.attributes.emplace_back("viewBox", "0 0 " + std::to_string(img.width()) + " " + std::to_string(img.height()));
        if (par)
            fake.attributes.emplace_back("preserveAspectRatio", *par);
        bool hasVb;
        Viewport inner;
        const Affine toUser = viewBoxTransform(fake, x, y, w, h, hasVb, inner);
        const Affine toDevice = ctx.ctm * toUser, toImage = toDevice.inverse();
        // device bounds of the visible part (image rect clipped to the viewport rect)
        const Affine clip = ctx.ctm;
        std::vector<std::vector<PointF>> rect = {{clip.map({x, y}), clip.map({x + w, y}), clip.map({x + w, y + h}), clip.map({x, y + h})}};
        std::vector<std::vector<PointF>> irect = {{toDevice.map({0, 0}), toDevice.map({static_cast<double>(img.width()), 0}),
                                                   toDevice.map({static_cast<double>(img.width()), static_cast<double>(img.height())}),
                                                   toDevice.map({0, static_cast<double>(img.height())})}};
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const PointF& q : irect[0]) {
            x0 = std::min(x0, q.x);
            y0 = std::min(y0, q.y);
            x1 = std::max(x1, q.x);
            y1 = std::max(y1, q.y);
        }
        // (clamped before the conversion: huge, infinite or NaN coordinates from the file)
        const auto toPixel = [](double v, int hi) { return v >= 0 ? (v < hi ? static_cast<int>(v) : hi) : 0; };
        const int bx = toPixel(std::floor(x0), target.width()), by = toPixel(std::floor(y0), target.height());
        const int ex = toPixel(std::ceil(x1), target.width()), ey = toPixel(std::ceil(y1), target.height());
        if (ex <= bx || ey <= by)
            return;
        for (auto* polys : {&rect, &irect})
            for (PointF& q : (*polys)[0]) {
                q.x -= bx;
                q.y -= by;
            }
        const std::vector<std::uint8_t> c1 = rasterizePolygons(rect, FillRule::NonZero, ex - bx, ey - by);
        const std::vector<std::uint8_t> c2 = rasterizePolygons(irect, FillRule::NonZero, ex - bx, ey - by);
        const auto op = static_cast<std::uint32_t>(std::lround(std::clamp(opacity, 0.0, 1.0) * 255.0));
        const int iw = img.width(), ih = img.height();
        for (int py = by; py < ey; ++py)
            for (int px = bx; px < ex; ++px) {
                const std::size_t ci = static_cast<std::size_t>(py - by) * static_cast<std::size_t>(ex - bx) + static_cast<std::size_t>(px - bx);
                const std::uint32_t cover = div255(div255(std::uint32_t{c1[ci]} * c2[ci]) * op);
                if (!cover)
                    continue;
                // bilinear sample in premultiplied space, edges clamped
                const PointF s = toImage.map({px + 0.5, py + 0.5});
                const double fx = s.x - 0.5, fy = s.y - 0.5;
                const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
                const double ax = fx - ix, ay = fy - iy;
                std::uint8_t out[4];
                double acc[4] = {};
                for (int k = 0; k < 4; ++k) {
                    const int sx = std::clamp(ix + (k & 1), 0, iw - 1), sy = std::clamp(iy + (k >> 1), 0, ih - 1);
                    const double wgt = ((k & 1) ? ax : 1 - ax) * ((k >> 1) ? ay : 1 - ay);
                    const std::uint8_t* p = img.scanLine(sy) + static_cast<std::size_t>(sx) * 4u;
                    for (int ch = 0; ch < 4; ++ch)
                        acc[ch] += p[ch] * wgt;
                }
                for (int ch = 0; ch < 4; ++ch)
                    out[ch] = static_cast<std::uint8_t>(std::lround(acc[ch]));
                blendPixel(target.scanLine(py) + static_cast<std::size_t>(px) * 4u, out, cover);
            }
    }

    // A clip path as coverage in the alpha channel of an image the target's size.
    Image clipImage(const Node& clip, const Ctx& ctx, const std::optional<RectF>& bbox, int w, int h) const {
        Image out(w, h);
        Ctx c = ctx;
        c.depth++;
        if (const std::string* u = clip.attribute("clipPathUnits"); u && *u == "objectBoundingBox") {
            if (!bbox || bbox->width <= 0 || bbox->height <= 0)
                return out; // empty: clips everything
            c.ctm = c.ctm * Affine::translate(bbox->x, bbox->y) * Affine::scale(bbox->width, bbox->height);
        }
        if (const std::string* t = clip.attribute("transform")) {
            Affine m;
            if (svg::parseTransform(*t, m))
                c.ctm = c.ctm * m;
        }
        clipChildren(clip, c, out);
        return out;
    }

    void clipChildren(const Node& parent, const Ctx& ctx, Image& out) const {
        for (const auto& child : parent.children) {
            const Node& n = *child;
            std::string_view name = localName(n.name);
            if (const std::string* d = doc_.declared(n, "display"); d && trim(*d) == "none")
                continue;
            Ctx c = ctx;
            c.depth++;
            if (c.depth > kMaxDepth)
                return;
            applyStyle(n, c);
            if (const std::string* t = n.attribute("transform")) {
                Affine m;
                if (svg::parseTransform(*t, m))
                    c.ctm = c.ctm * m;
            }
            const Node* shape = &n;
            if (name == "use") { // only direct shape references count in a clip path
                const std::string* h = href(n);
                shape = h ? doc_.byId(refId(*h)) : nullptr;
                if (!shape)
                    continue;
                c.ctm = c.ctm * Affine::translate(lengthAttr(n, "x", c.vp, Axis::X, 0), lengthAttr(n, "y", c.vp, Axis::Y, 0));
                applyStyle(*shape, c);
                if (const std::string* t = shape->attribute("transform")) {
                    Affine m;
                    if (svg::parseTransform(*t, m))
                        c.ctm = c.ctm * m;
                }
                name = localName(shape->name);
            }
            if (!isShape(name) || !c.style.visible)
                continue;
            const VectorPath path = shapePath(*shape, name, c.vp);
            PaintSource black;
            black.kind = PaintSource::Kind::Solid;
            black.solid[3] = 255;
            fillPolygons(out, svg::transformPath(path, c.ctm).toPolygons(kTolerance), c.style.clipRule, black);
        }
    }

    Image maskImage(const Node& mask, const Ctx& ctx, const std::optional<RectF>& bbox, int w, int h) const {
        Image out(w, h);
        // the mask region (default: bbox -10 % .. +120 %)
        const std::string* mu = mask.attribute("maskUnits");
        const bool regionBbox = !mu || *mu != "userSpaceOnUse";
        RectF region;
        if (regionBbox) {
            if (!bbox || bbox->width <= 0 || bbox->height <= 0)
                return out;
            auto frac = [&](const char* name, double def) {
                const std::string* v = mask.attribute(name);
                if (!v)
                    return def;
                std::string_view t = *v;
                double r;
                if (!svg::readNumber(t, r))
                    return def;
                return trim(t) == "%" ? r / 100.0 : r;
            };
            region = {bbox->x + frac("x", -0.1) * bbox->width, bbox->y + frac("y", -0.1) * bbox->height, frac("width", 1.2) * bbox->width,
                      frac("height", 1.2) * bbox->height};
        } else {
            region = {lengthAttr(mask, "x", ctx.vp, Axis::X, -0.1 * ctx.vp.w), lengthAttr(mask, "y", ctx.vp, Axis::Y, -0.1 * ctx.vp.h),
                      lengthAttr(mask, "width", ctx.vp, Axis::X, 1.2 * ctx.vp.w), lengthAttr(mask, "height", ctx.vp, Axis::Y, 1.2 * ctx.vp.h)};
        }
        Ctx c = ctx;
        c.depth++;
        c.style = Style();
        if (const std::string* u = mask.attribute("maskContentUnits"); u && *u == "objectBoundingBox") {
            if (!bbox || bbox->width <= 0 || bbox->height <= 0)
                return out;
            c.ctm = c.ctm * Affine::translate(bbox->x, bbox->y) * Affine::scale(bbox->width, bbox->height);
        }
        for (const auto& child : mask.children)
            renderNode(*child, c, out, false);
        // luminance x alpha (on premultiplied colors), limited to the region
        PaintSource white;
        white.kind = PaintSource::Kind::Solid;
        white.solid[3] = 255;
        Image regionImg(w, h);
        const Affine t = ctx.ctm;
        fillPolygons(regionImg,
                     {{t.map({region.x, region.y}), t.map({region.x + region.width, region.y}),
                       t.map({region.x + region.width, region.y + region.height}), t.map({region.x, region.y + region.height})}},
                     FillRule::NonZero, white);
        for (int y = 0; y < h; ++y) {
            std::uint8_t* p = out.scanLine(y);
            const std::uint8_t* rg = regionImg.scanLine(y);
            for (int x = 0; x < w; ++x, p += 4) {
                const std::uint32_t lum = (std::uint32_t{p[2]} * 54u + std::uint32_t{p[1]} * 183u + std::uint32_t{p[0]} * 19u + 128u) >> 8;
                p[3] = div255(std::min(lum, 255u) * rg[x * 4 + 3]);
            }
        }
        return out;
    }

    static void multiplyAlpha(Image& img, const Image& mask) {
        for (int y = 0; y < img.height(); ++y) {
            std::uint8_t* p = img.scanLine(y);
            const std::uint8_t* m = mask.scanLine(y);
            for (int x = 0; x < img.width(); ++x, p += 4)
                if (m[x * 4 + 3] != 255)
                    for (int k = 0; k < 4; ++k)
                        p[k] = div255(std::uint32_t{p[k]} * m[x * 4 + 3]);
        }
    }

    static void compositeOver(Image& dst, const Image& src, double opacity) {
        const auto op = static_cast<std::uint32_t>(std::lround(std::clamp(opacity, 0.0, 1.0) * 255.0));
        for (int y = 0; y < dst.height(); ++y) {
            std::uint8_t* d = dst.scanLine(y);
            const std::uint8_t* s = src.scanLine(y);
            for (int x = 0; x < dst.width(); ++x)
                if (s[x * 4 + 3])
                    blendPixel(d + x * 4, s + x * 4, op);
        }
    }

    // ---- filters ----
    // Renders the content into a buffer covering the filter region (plus the
    // primitives' spread beyond the visible area), runs the filter and puts
    // the result into `layer`. false: nothing to render.
    template <typename Draw>
    bool drawFiltered(const Node& filter, const Ctx& ctx, const std::optional<RectF>& bbox, Image& layer, Draw draw) const {
        const std::string* fu = filter.attribute("filterUnits");
        const bool bboxUnits = !fu || *fu != "userSpaceOnUse";
        RectF region;
        if (bboxUnits) {
            if (!bbox || bbox->width <= 0 || bbox->height <= 0)
                return false;
            auto frac = [&](const char* nm, double def) {
                const std::string* v = filter.attribute(nm);
                if (!v)
                    return def;
                std::string_view t = *v;
                double r;
                if (!svg::readNumber(t, r))
                    return def;
                return trim(t) == "%" ? r / 100.0 : r;
            };
            region = {bbox->x + frac("x", -0.1) * bbox->width, bbox->y + frac("y", -0.1) * bbox->height,
                      frac("width", 1.2) * bbox->width, frac("height", 1.2) * bbox->height};
        } else {
            region = {lengthAttr(filter, "x", ctx.vp, Axis::X, -0.1 * ctx.vp.w), lengthAttr(filter, "y", ctx.vp, Axis::Y, -0.1 * ctx.vp.h),
                      lengthAttr(filter, "width", ctx.vp, Axis::X, 1.2 * ctx.vp.w), lengthAttr(filter, "height", ctx.vp, Axis::Y, 1.2 * ctx.vp.h)};
        }
        if (!(region.width > 0) || !(region.height > 0))
            return false;
        // device bounds of the region, limited to the visible area plus the filter's spread
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const PointF q : {PointF{region.x, region.y}, PointF{region.x + region.width, region.y},
                               PointF{region.x, region.y + region.height}, PointF{region.x + region.width, region.y + region.height}}) {
            const PointF d = ctx.ctm.map(q);
            x0 = std::min(x0, d.x);
            y0 = std::min(y0, d.y);
            x1 = std::max(x1, d.x);
            y1 = std::max(y1, d.y);
        }
        svg::FilterContext fc;
        fc.ctm = ctx.ctm;
        fc.bbox = bbox;
        fc.declared = [this](const Node& node, std::string_view prop) { return doc_.declared(node, prop); };
        fc.parseColor = [](std::string_view v, Color& c) { return parseColor(v, c); };
        fc.meanScale = ctx.ctm.meanScale();
        const double margin = svg::filterMargin(filter, fc);
        x0 = std::max(x0, -margin);
        y0 = std::max(y0, -margin);
        x1 = std::min(x1, layer.width() + margin);
        y1 = std::min(y1, layer.height() + margin);
        if (!(x1 > x0) || !(y1 > y0))
            return false;
        const int bx = static_cast<int>(std::floor(x0)), by = static_cast<int>(std::floor(y0));
        const int bw = static_cast<int>(std::ceil(x1)) - bx, bh = static_cast<int>(std::ceil(y1)) - by;
        if (static_cast<double>(bw) * bh > 64e6)
            return false; // budget against hostile documents
        Image buf(bw, bh);
        Ctx shifted = ctx;
        shifted.ctm = Affine::translate(-bx, -by) * ctx.ctm;
        draw(buf, shifted);
        fc.ctm = shifted.ctm;
        // feImage: an element of the document (rendered in the filtered element's user space) or a picture
        fc.image = [&](const Node& fe, const RectF& sub) {
            Image out(bw, bh);
            const std::string* h = href(fe);
            if (!h)
                return out;
            if (trim(*h).substr(0, 1) == "#") {
                const Node* ref = doc_.byId(refId(*h));
                if (ref && ctx.depth < kMaxDepth) {
                    Ctx c = shifted;
                    c.depth = ctx.depth + 1;
                    c.style = Style();
                    renderNode(*ref, c, out, false);
                }
                return out;
            }
            if (const auto it = doc_.images.find(&fe); it != doc_.images.end())
                drawImageAt(it->second, sub.x, sub.y, sub.width, sub.height, fe.attribute("preserveAspectRatio"), shifted, out, 1.0);
            return out;
        };
        const Image result = svg::applyFilter(filter, buf, fc);
        // the visible part of the result (clipped to the region bounds)
        // (the region may lie wholly outside the layer: then nothing is copied)
        const int cx0 = std::max(0, bx), cx1 = std::min({layer.width(), bx + bw, bx + result.width()});
        const int cy1 = std::min({layer.height(), by + bh, by + result.height()});
        if (cx1 > cx0)
            for (int y = std::max(0, by); y < cy1; ++y)
                std::memcpy(layer.scanLine(y) + static_cast<std::size_t>(cx0) * 4u, result.scanLine(y - by) + static_cast<std::size_t>(cx0 - bx) * 4u,
                            static_cast<std::size_t>(cx1 - cx0) * 4u);
        return true;
    }

    // ---- traversal ----
    void renderChildren(const Node& n, const Ctx& ctx, Image& target) const {
        for (const auto& c : n.children)
            renderNode(*c, ctx, target, false);
    }

    void renderNode(const Node& n, const Ctx& parent, Image& target, bool isRoot) const {
        const std::string_view name = localName(n.name);
        if (!isRoot && !isRenderable(name))
            return;
        if (parent.depth > kMaxDepth)
            return;
        if (const std::string* d = doc_.declared(n, "display"); d && trim(*d) == "none")
            return;
        Ctx ctx = parent;
        ctx.depth++;
        applyStyle(n, ctx);
        if (const std::string* t = n.attribute("transform")) {
            Affine m;
            if (svg::parseTransform(*t, m))
                ctx.ctm = ctx.ctm * m;
        }
        const Node* content = &n; // what gets drawn (the referenced element for <use>)
        std::string_view kind = name;
        if (name == "svg" && !isRoot) {
            const double x = lengthAttr(n, "x", ctx.vp, Axis::X, 0), y = lengthAttr(n, "y", ctx.vp, Axis::Y, 0);
            const double w = lengthAttr(n, "width", ctx.vp, Axis::X, ctx.vp.w), h = lengthAttr(n, "height", ctx.vp, Axis::Y, ctx.vp.h);
            bool hasVb;
            Viewport inner;
            ctx.ctm = ctx.ctm * viewBoxTransform(n, x, y, w, h, hasVb, inner);
            ctx.vp = inner;
        } else if (name == "use") {
            const std::string* h = href(n);
            content = h ? doc_.byId(refId(*h)) : nullptr;
            if (!content || ctx.depth + 1 > kMaxDepth)
                return;
            for (const Node* a = &n; a; a = a->parent) // a <use> inside its own target would recurse
                if (a == content)
                    return;
            ctx.ctm = ctx.ctm * Affine::translate(lengthAttr(n, "x", ctx.vp, Axis::X, 0), lengthAttr(n, "y", ctx.vp, Axis::Y, 0));
            kind = localName(content->name);
            if (kind == "symbol" || kind == "svg") {
                const double w = lengthAttr(n, "width", ctx.vp, Axis::X, lengthAttr(*content, "width", ctx.vp, Axis::X, ctx.vp.w));
                const double hh = lengthAttr(n, "height", ctx.vp, Axis::Y, lengthAttr(*content, "height", ctx.vp, Axis::Y, ctx.vp.h));
                bool hasVb;
                Viewport inner;
                ctx.ctm = ctx.ctm * viewBoxTransform(*content, 0, 0, w, hh, hasVb, inner);
                ctx.vp = inner;
                kind = "g";
            } else if (!isRenderable(kind)) {
                return;
            }
        }

        // group effects
        double opacity = 1;
        if (const std::string* o = doc_.declared(n, "opacity"))
            opacity = opacityValue(*o, 1);
        if (opacity <= 0)
            return;
        const Node* clip = nullptr;
        const Node* mask = nullptr;
        if (const std::string* cp = doc_.declared(n, "clip-path"); cp && trim(*cp) != "none")
            if (!(clip = doc_.byId(refId(*cp))) || localName(clip->name) != "clipPath")
                clip = nullptr;
        if (const std::string* mk = doc_.declared(n, "mask"); mk && trim(*mk) != "none")
            if (!(mask = doc_.byId(refId(*mk))) || localName(mask->name) != "mask")
                mask = nullptr;

        auto drawContent = [&](Image& dst, double foldOpacity, const Ctx& c) {
            if (name == "use" && kind != "g") {
                renderNode(*content, c, dst, false); // the referenced element with its own transform/style
                // (its opacity is folded into its own render; ours is applied by the caller)
                (void)foldOpacity;
                return;
            }
            if (isShape(kind))
                drawShape(*content, kind, c, dst, foldOpacity);
            else if (kind == "image")
                drawImage(*content, c, dst, foldOpacity);
            else if (kind == "text")
                drawText(*content, c, dst, foldOpacity);
            else if (kind == "switch") {
                for (const auto& child : content->children)
                    if (isRenderable(localName(child->name)) && !child->attribute("requiredExtensions") && !child->attribute("systemLanguage")) {
                        renderNode(*child, c, dst, false);
                        break;
                    }
            } else
                renderChildren(*content, c, dst);
        };

        // a single shape with only opacity, painting only fill or only stroke, needs no layer
        const bool simpleShape = isShape(kind) && name != "use" &&
                                 (ctx.style.fill.kind == Paint::Kind::None || ctx.style.stroke.kind == Paint::Kind::None);
        const Node* filter = nullptr;
        if (const std::string* f = doc_.declared(n, "filter"); f && trim(*f) != "none")
            if (!(filter = doc_.byId(refId(*f))) || localName(filter->name) != "filter")
                filter = nullptr; // a missing filter is ignored
        if (!clip && !mask && !filter && (opacity >= 1 || simpleShape || kind == "image")) {
            drawContent(target, opacity, ctx);
            return;
        }
        // offscreen budget (layer + clip/mask images): beyond it, draw directly without isolation
        const std::size_t bytes = static_cast<std::size_t>(target.width()) * static_cast<std::size_t>(target.height()) * 4u *
                                  (1u + (clip ? 1u : 0u) + (mask ? 2u : 0u));
        if (offscreenBytes_ + bytes > kOffscreenBudget) {
            drawContent(target, opacity, ctx);
            return;
        }
        offscreenBytes_ += bytes;
        struct Release {
            std::size_t& total;
            std::size_t n;
            ~Release() { total -= n; }
        } release{offscreenBytes_, bytes};
        // bounding box of the element in its user space (for objectBoundingBox units)
        std::optional<RectF> bbox;
        if (clip || mask || filter) {
            RectF r;
            bool any = false;
            if (isShape(kind))
                any = boundsOf(shapePath(*content, kind, ctx.vp), r);
            else if (kind == "text") {
                if (const auto b = layoutText(*content, ctx).bbox) {
                    r = *b;
                    any = true;
                }
            } else if (name == "use" && kind != "g")
                geometryBounds(*content, Affine(), ctx.vp, r, any, ctx.depth);
            else
                for (const auto& c : content->children)
                    geometryBounds(*c, Affine(), ctx.vp, r, any, ctx.depth);
            if (any)
                bbox = r;
        }
        Image layer(target.width(), target.height());
        if (filter) {
            if (!drawFiltered(*filter, ctx, bbox, layer, [&](Image& dst, const Ctx& c) { drawContent(dst, 1.0, c); }))
                return; // e.g. objectBoundingBox units without a bounding box: not rendered
        } else {
            drawContent(layer, 1.0, ctx);
        }
        if (clip || mask) {
            if (clip)
                multiplyAlpha(layer, clipImage(*clip, ctx, bbox, target.width(), target.height()));
            if (mask)
                multiplyAlpha(layer, maskImage(*mask, ctx, bbox, target.width(), target.height()));
        }
        compositeOver(target, layer, opacity);
    }

    const SvgDocument::Impl& doc_;
    mutable std::unordered_map<std::string, std::shared_ptr<const font::Font>> fonts_;
    mutable std::size_t offscreenBytes_ = 0;
    static constexpr std::size_t kOffscreenBudget = std::size_t{1} << 30;
};

std::vector<std::uint8_t> gunzip(const std::uint8_t* d, std::size_t n, std::string& error) {
    std::vector<std::uint8_t> out;
    if (n < 18 || d[0] != 0x1F || d[1] != 0x8B || d[2] != 8) {
        error = "svg: invalid gzip header";
        return out;
    }
    const int flags = d[3];
    std::size_t pos = 10;
    if (flags & 4) { // FEXTRA
        if (pos + 2 > n) return out;
        pos += 2u + (d[pos] | (d[pos + 1] << 8));
    }
    for (int f : {8, 16}) // FNAME, FCOMMENT: zero-terminated
        if (flags & f) {
            while (pos < n && d[pos]) ++pos;
            ++pos;
        }
    if (flags & 2) pos += 2; // FHCRC
    if (pos >= n) {
        error = "svg: truncated gzip data";
        return out;
    }
    if (!inflateRaw(d + pos, n - pos, out, std::size_t{64} << 20, error))
        out.clear();
    return out;
}

void collect(const Node& n, SvgDocument::Impl& doc, std::string& css) {
    if (const std::string* id = n.attribute("id"))
        doc.ids.emplace(*id, &n); // the first one wins
    if (localName(n.name) == "style")
        css += n.text + "\n";
    for (const auto& c : n.children)
        collect(*c, doc, css);
}

void cascade(const Node& n, SvgDocument::Impl& doc, const std::vector<Rule>& rules) {
    Props p;
    for (const auto& [k, v] : n.attributes) // presentation attributes
        if (isProperty(k))
            p.emplace_back(k, v);
    std::vector<const Rule*> hits;
    for (const Rule& r : rules)
        if (matches(r, n))
            hits.push_back(&r);
    std::stable_sort(hits.begin(), hits.end(), [](const Rule* a, const Rule* b) {
        return a->specificity != b->specificity ? a->specificity < b->specificity : a->order < b->order;
    });
    for (const Rule* r : hits)
        p.insert(p.end(), r->normal.begin(), r->normal.end());
    Props important;
    if (const std::string* st = n.attribute("style")) {
        Props inlineNormal;
        parseDeclarations(*st, inlineNormal, important);
        p.insert(p.end(), inlineNormal.begin(), inlineNormal.end());
    }
    for (const Rule* r : hits)
        p.insert(p.end(), r->important.begin(), r->important.end());
    p.insert(p.end(), important.begin(), important.end());
    if (!p.empty())
        doc.props.emplace(&n, std::move(p));
    for (const auto& c : n.children)
        cascade(*c, doc, rules);
}

// A picture reference an SVG may follow: a file in the SVG's folder or below it. Nothing
// absolute, no "..", no drive or URL scheme (':'), no network path: a file from elsewhere
// must not make the viewer open other local files or contact a server.
bool localReference(std::string_view ref) {
    if (ref.empty() || ref.front() == '/' || ref.front() == '\\' || ref.find(':') != std::string_view::npos || isRemoteOrDevicePath(ref))
        return false;
    std::size_t start = 0;
    while (start <= ref.size()) {
        std::size_t end = ref.find_first_of("/\\", start);
        if (end == std::string_view::npos)
            end = ref.size();
        if (ref.substr(start, end - start) == "..")
            return false;
        start = end + 1;
    }
    return true;
}

void decodeImages(const Node& n, SvgDocument::Impl& doc) {
    if (localName(n.name) == "image" || localName(n.name) == "feImage")
        if (const std::string* h = href(n); h && trim(*h).substr(0, 1) != "#") {
            std::vector<std::uint8_t> bytes;
            const std::string_view ref = trim(*h);
            if (ref.substr(0, 5) == "data:") {
                const std::size_t comma = ref.find(',');
                if (comma != std::string_view::npos && ref.substr(0, comma).find(";base64") != std::string_view::npos)
                    bytes = base64Decode(ref.substr(comma + 1));
            } else if (!doc.baseDir.empty() && localReference(ref)) {
                std::string err;
                readFile(doc.baseDir + "/" + std::string(ref), bytes, err);
            }
            std::string err;
            if (!bytes.empty() && !isSvg(bytes.data(), bytes.size())) { // no nested SVG documents
                Image img = decodeImage(bytes.data(), bytes.size(), err);
                if (!img.isNull())
                    doc.images.emplace(&n, std::move(img));
            }
        }
    for (const auto& c : n.children)
        decodeImages(*c, doc);
}

} // namespace

SvgDocument::SvgDocument(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
SvgDocument::~SvgDocument() = default;

bool isSvg(const std::uint8_t* data, std::size_t size) {
    if (size >= 18 && data[0] == 0x1F && data[1] == 0x8B) {
        std::string err;
        const std::vector<std::uint8_t> raw = gunzip(data, size, err);
        return !raw.empty() && isSvg(raw.data(), raw.size());
    }
    std::string_view s(reinterpret_cast<const char*>(data), std::min<std::size_t>(size, 4096));
    if (s.substr(0, 3) == "\xEF\xBB\xBF")
        s.remove_prefix(3);
    s = trim(s);
    return !s.empty() && s.front() == '<' && (s.find("<svg") != std::string_view::npos || s.find(":svg") != std::string_view::npos);
}

std::shared_ptr<const SvgDocument> SvgDocument::parse(const std::uint8_t* data, std::size_t size, const std::string& baseDir,
                                                      std::string& error) {
    std::vector<std::uint8_t> unzipped;
    if (size >= 2 && data[0] == 0x1F && data[1] == 0x8B) {
        unzipped = gunzip(data, size, error);
        if (unzipped.empty())
            return nullptr;
        data = unzipped.data();
        size = unzipped.size();
    }
    auto impl = std::make_unique<Impl>();
    impl->baseDir = baseDir;
    impl->root = xml::parse(std::string_view(reinterpret_cast<const char*>(data), size), error);
    if (!impl->root)
        return nullptr;
    if (localName(impl->root->name) != "svg") {
        error = "svg: the root element is not <svg>";
        return nullptr;
    }
    std::string css;
    collect(*impl->root, *impl, css);
    int order = 0;
    cascade(*impl->root, *impl, parseStyleSheet(css, order));
    decodeImages(*impl->root, *impl);

    // intrinsic size: width/height, else the viewBox, else 300 x 150
    const Node& root = *impl->root;
    const Viewport none{};
    double w = -1, h = -1;
    auto absolute = [&](const char* name, double& out) {
        const std::string* v = root.attribute(name);
        if (!v || v->find('%') != std::string::npos)
            return;
        double x;
        if (parseLength(*v, x, none, Axis::Other) && x > 0)
            out = x;
    };
    absolute("width", w);
    absolute("height", h);
    bool hasVb;
    Viewport vb;
    viewBoxTransform(root, 0, 0, 1, 1, hasVb, vb);
    if (hasVb) {
        if (w < 0 && h < 0) { w = vb.w; h = vb.h; }
        else if (w < 0) w = h * vb.w / vb.h;
        else if (h < 0) h = w * vb.h / vb.w;
    }
    if (w < 0) w = 300;
    if (h < 0) h = 150;
    // limits against hostile sizes: at most 16384 per side and 64 megapixels (the 100 % raster)
    if (!std::isfinite(w) || !std::isfinite(h)) {
        w = 300;
        h = 150;
    }
    const double shrink = std::min({1.0, 16384.0 / w, 16384.0 / h, std::sqrt(64e6 / (w * h))});
    impl->width = std::max(1.0, w * shrink);
    impl->height = std::max(1.0, h * shrink);
    impl->rootTransform = viewBoxTransform(root, 0, 0, impl->width, impl->height, hasVb, impl->rootViewport);
    return std::shared_ptr<const SvgDocument>(new SvgDocument(std::move(impl)));
}

Size SvgDocument::size() const {
    // rounded like librsvg (60 mm = 226.77 px -> 227)
    return {std::max(1, static_cast<int>(std::lround(impl_->width))), std::max(1, static_cast<int>(std::lround(impl_->height)))};
}

Image SvgDocument::render(double scale, double originX, double originY, int width, int height) const {
    Image out(width, height);
    if (out.isNull() || !(scale > 0))
        return out;
    const Affine base = Affine::translate(-originX * scale, -originY * scale) * Affine::scale(scale, scale) * impl_->rootTransform;
    Renderer(*impl_).renderRoot(base, out);
    return out;
}

} // namespace lmb::detail
