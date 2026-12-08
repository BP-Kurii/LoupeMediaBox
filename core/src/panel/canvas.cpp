// Canvas: the small drawing engine of the control panel and the overlays: filled paths,
// strokes, text with the library's own font engine.

#include "panel/canvas.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

#include "font/font_index.h"
#include "raster.h"
#include "svg/svg_geometry.h"

namespace lmb::detail::panel {

namespace {

std::u32string decodeUtf8(const std::string& s) {
    std::u32string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || i + static_cast<std::size_t>(n) >= s.size() + (n == 0 ? 1u : 0u)) {
            ++i;
            continue;
        }
        char32_t cp = n == 0 ? c : n == 1 ? (c & 0x1Fu) : n == 2 ? (c & 0x0Fu) : (c & 0x07u);
        for (int k = 1; k <= n; ++k)
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]) & 0x3Fu);
        out.push_back(cp);
        i += static_cast<std::size_t>(n) + 1;
    }
    return out;
}

// the UI font: the platform's UI face, else any sans-serif (nullptr without fonts)
std::shared_ptr<const font::Font> uiFont() {
    static const std::shared_ptr<const font::Font> f =
        font::match({"Segoe UI", "Noto Sans", "DejaVu Sans", "Liberation Sans", "Arial", "sans-serif"}, 400, false);
    return f;
}

// ---- fallback without fonts: segment digits (0-9 : . / x and space) ----
// Seven segments a..g in a 0.5 x 1 cell (y down from the cap height).
constexpr double kSegW = 0.5, kSegT = 0.09;
void addSegment(VectorPath& p, double x, double top, double size, char seg) {
    const double w = kSegW * size, h = 0.72 * size, t = kSegT * size;
    const double y0 = top, ym = top + h / 2, y1 = top + h;
    switch (seg) {
    case 'a': p.addRect({x + t, y0, w - 2 * t, t}); break;
    case 'g': p.addRect({x + t, ym - t / 2, w - 2 * t, t}); break;
    case 'd': p.addRect({x + t, y1 - t, w - 2 * t, t}); break;
    case 'f': p.addRect({x, y0 + t / 2, t, h / 2 - t / 2}); break;
    case 'b': p.addRect({x + w - t, y0 + t / 2, t, h / 2 - t / 2}); break;
    case 'e': p.addRect({x, ym, t, h / 2 - t / 2}); break;
    case 'c': p.addRect({x + w - t, ym, t, h / 2 - t / 2}); break;
    default: break;
    }
}
double segmentGlyph(VectorPath& p, char32_t ch, double x, double baseline, double size) {
    static const char* const digits[10] = {"abcdef", "bc", "abged", "abgcd", "fgbc", "afgcd", "afgedc", "abc", "abcdefg", "abcdfg"};
    const double top = baseline - 0.72 * size, t = kSegT * size;
    if (ch >= U'0' && ch <= U'9') {
        for (const char* s = digits[ch - U'0']; *s; ++s)
            addSegment(p, x, top, size, *s);
        return (kSegW + 0.12) * size;
    }
    switch (ch) {
    case U':':
        p.addRect({x + 0.05 * size, top + 0.18 * size, t, t});
        p.addRect({x + 0.05 * size, baseline - 0.2 * size, t, t});
        return 0.25 * size;
    case U'.':
        p.addRect({x + 0.04 * size, baseline - t, t, t});
        return 0.2 * size;
    case U'/':
        p.addPolygon({{x + 0.3 * size, top}, {x + 0.3 * size + t, top}, {x + t, baseline}, {x, baseline}});
        return 0.42 * size;
    case U'x':
    case U'×': {
        const double s = 0.36 * size, y = baseline - s;
        p.addPolygon({{x, y}, {x + t, y}, {x + s, baseline}, {x + s - t, baseline}});
        p.addPolygon({{x + s - t, y}, {x + s, y}, {x + t, baseline}, {x, baseline}});
        return s + 0.12 * size;
    }
    default: return 0.3 * size; // space and anything else
    }
}

// The text as one path; returns the advance width.
double textPath(const std::string& utf8, double x, double baseline, double size, VectorPath* out) {
    const std::u32string text = decodeUtf8(utf8);
    const std::shared_ptr<const font::Font> f = uiFont();
    double pen = x;
    if (!f) {
        VectorPath dummy;
        for (char32_t ch : text)
            pen += segmentGlyph(out ? *out : dummy, ch, pen, baseline, size);
        return pen - x;
    }
    const double scale = size / f->unitsPerEm();
    int prev = -1;
    for (char32_t ch : text) {
        const int g = f->glyphIndex(ch);
        if (prev >= 0)
            pen += f->kerning(prev, g) * scale;
        if (out) {
            const VectorPath glyph = f->outline(g);
            auto m = [&](PointF q) { return PointF{pen + q.x * scale, baseline - q.y * scale}; };
            for (const VectorPath::Element& e : glyph.elements()) {
                const PointF a = m(e.p[0]), b = m(e.p[1]), c = m(e.p[2]);
                switch (e.command) {
                case VectorPath::Command::MoveTo: out->moveTo(a.x, a.y); break;
                case VectorPath::Command::LineTo: out->lineTo(a.x, a.y); break;
                case VectorPath::Command::QuadTo: out->quadTo(a.x, a.y, b.x, b.y); break;
                case VectorPath::Command::CubicTo: out->cubicTo(a.x, a.y, b.x, b.y, c.x, c.y); break;
                case VectorPath::Command::Close: out->close(); break;
                }
            }
        }
        pen += f->advance(g) * scale;
        prev = g;
    }
    return pen - x;
}

} // namespace

template <class ColorAt>
void Canvas::fillPolygons(const std::vector<std::vector<PointF>>& polygons, ColorAt colorAt) {
    if (polygons.empty() || alpha_ <= 0.0 || !t_.data)
        return;
    double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
    std::vector<std::vector<PointF>> local = polygons;
    for (auto& poly : local)
        for (PointF& q : poly) {
            q.x -= ox_;
            q.y -= oy_;
        }
    for (const auto& poly : local)
        for (const PointF& q : poly) {
            minX = std::min(minX, q.x);
            minY = std::min(minY, q.y);
            maxX = std::max(maxX, q.x);
            maxY = std::max(maxY, q.y);
        }
    const int x0 = std::max(0, static_cast<int>(std::floor(minX)));
    const int y0 = std::max(0, static_cast<int>(std::floor(minY)));
    const int x1 = std::min(t_.width, static_cast<int>(std::ceil(maxX)));
    const int y1 = std::min(t_.height, static_cast<int>(std::ceil(maxY)));
    if (x0 >= x1 || y0 >= y1)
        return;
    for (auto& poly : local)
        for (PointF& q : poly) {
            q.x -= x0;
            q.y -= y0;
        }
    const int w = x1 - x0, h = y1 - y0;
    const std::vector<std::uint8_t> cov = rasterizePolygons(local, FillRule::NonZero, w, h);
    for (int y = 0; y < h; ++y) {
        std::uint8_t* row = t_.data + static_cast<std::size_t>(y0 + y) * static_cast<std::size_t>(t_.stride) +
                            static_cast<std::size_t>(x0) * 4u;
        const Color c = colorAt(y0 + y + 0.5 + oy_);
        const auto base = static_cast<std::uint32_t>(std::lround(c.a * std::clamp(alpha_, 0.0, 1.0))); // 0..255
        if (base == 0)
            continue;
        for (int x = 0; x < w; ++x) {
            const std::uint32_t k = cov[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
            if (k == 0)
                continue;
            const std::uint32_t a = (base * k + 127u) / 255u, inv = 255u - a; // premultiplied source over
            std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
            p[0] = static_cast<std::uint8_t>((c.b * a + p[0] * inv + 127u) / 255u);
            p[1] = static_cast<std::uint8_t>((c.g * a + p[1] * inv + 127u) / 255u);
            p[2] = static_cast<std::uint8_t>((c.r * a + p[2] * inv + 127u) / 255u);
            p[3] = static_cast<std::uint8_t>((255u * a + p[3] * inv + 127u) / 255u);
        }
    }
}

void Canvas::fill(const VectorPath& path, Color c) {
    fillPolygons(path.toPolygons(0.2), [c](double) { return c; });
}

void Canvas::fillGradient(const VectorPath& path, Color top, Color bottom, double y0, double y1) {
    fillPolygons(path.toPolygons(0.2), [&](double y) {
        const double f = y1 > y0 ? std::clamp((y - y0) / (y1 - y0), 0.0, 1.0) : 0.0;
        auto mix = [f](std::uint8_t a, std::uint8_t b) { return static_cast<std::uint8_t>(std::lround(a + (b - a) * f)); };
        return Color::fromRgba(mix(top.r, bottom.r), mix(top.g, bottom.g), mix(top.b, bottom.b), mix(top.a, bottom.a));
    });
}

void Canvas::stroke(const VectorPath& path, double width, Color c, bool roundCaps) {
    svg::StrokeStyle st;
    st.width = width;
    st.cap = roundCaps ? svg::LineCap::Round : svg::LineCap::Butt;
    st.join = svg::LineJoin::Round;
    fillPolygons(svg::strokeToPolygons(path, st, 0.2), [c](double) { return c; });
}

double Canvas::text(const std::string& utf8, double x, double baseline, double size, Color c) {
    VectorPath p;
    const double w = textPath(utf8, x, baseline, size, &p);
    fill(p, c);
    return w;
}

double Canvas::textWidth(const std::string& utf8, double size) { return textPath(utf8, 0, 0, size, nullptr); }

void Canvas::strokeText(const std::string& utf8, double x, double baseline, double size, double width, Color c) {
    VectorPath p;
    textPath(utf8, x, baseline, size, &p);
    stroke(p, width, c, true);
}

} // namespace lmb::detail::panel
