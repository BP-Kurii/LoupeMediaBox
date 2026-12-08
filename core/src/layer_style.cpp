// Layer styles: Photoshop's layer effects computed from the layer's shape.
//
// Everything works on float planes of the shape's alpha (times its mask) with a margin around
// the layer: exact Euclidean distance transforms (Felzenszwalb & Huttenlocher) for the hard
// edged effects (stroke, precise glows, chisel bevels, spread / choke), three box blurs for
// the soft ones (an approximate Gaussian: shadows, softer glows, satin), a height field lit
// from the light's angle and altitude for bevel & emboss. Each effect ends as a premultiplied
// image with its blend mode and opacity; the renderer composites them in Photoshop's order
// around the layer's own pixels.

#include "layer_style_render.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lmb {

// ---- contours and gradients ----

double Contour::map(double v) const {
    v = std::clamp(v, 0.0, 1.0);
    if (points.empty())
        return v;
    if (v <= points.front().x)
        return std::clamp(points.front().y, 0.0, 1.0);
    for (std::size_t i = 1; i < points.size(); ++i)
        if (v <= points[i].x) {
            const PointF a = points[i - 1], b = points[i];
            const double t = b.x > a.x ? (v - a.x) / (b.x - a.x) : 1.0;
            return std::clamp(a.y + (b.y - a.y) * t, 0.0, 1.0);
        }
    return std::clamp(points.back().y, 0.0, 1.0);
}

namespace {
constexpr double kPi = 3.14159265358979323846;

Contour curve(double (*f)(double)) { // a smooth preset as 33 points
    Contour c;
    c.points.clear();
    for (int i = 0; i <= 32; ++i) {
        const double x = i / 32.0;
        c.points.push_back({x, std::clamp(f(x), 0.0, 1.0)});
    }
    return c;
}
} // namespace

Contour Contour::linear() { return {}; }
Contour Contour::cone() { return {{{0.0, 0.0}, {0.5, 1.0}, {1.0, 0.0}}}; }
Contour Contour::coneInverted() { return {{{0.0, 1.0}, {0.5, 0.0}, {1.0, 1.0}}}; }
Contour Contour::cove() { return curve([](double x) { return 1.0 - std::sqrt(std::max(0.0, 1.0 - x * x)); }); }
Contour Contour::gaussian() { return curve([](double x) { return 0.5 - 0.5 * std::cos(x * kPi); }); }
Contour Contour::halfRound() { return curve([](double x) { return std::sqrt(std::max(0.0, 1.0 - (1.0 - x) * (1.0 - x))); }); }
Contour Contour::ring() { return curve([](double x) { return std::sin(x * kPi); }); }
Contour Contour::ringDouble() { return curve([](double x) { return std::abs(std::sin(x * 2.0 * kPi)); }); }
Contour Contour::rollingSlope() { return curve([](double x) { return x + 0.15 * std::sin(x * 2.0 * kPi) * (1.0 - x); }); }
Contour Contour::sawtooth() {
    return {{{0.0, 0.0}, {0.25, 1.0}, {0.25, 0.0}, {0.5, 1.0}, {0.5, 0.0}, {0.75, 1.0}, {0.75, 0.0}, {1.0, 1.0}}};
}

Color Gradient::at(double t) const {
    if (stops.empty())
        return Color::fromRgba(0, 0, 0, 0);
    t = std::clamp(t, 0.0, 1.0);
    if (t <= stops.front().position)
        return stops.front().color;
    for (std::size_t i = 1; i < stops.size(); ++i)
        if (t <= stops[i].position) {
            const GradientStop& a = stops[i - 1];
            const GradientStop& b = stops[i];
            const double f = b.position > a.position ? (t - a.position) / (b.position - a.position) : 1.0;
            auto mixc = [f](std::uint8_t x, std::uint8_t y) { return static_cast<std::uint8_t>(std::lround(x + (y - x) * f)); };
            return {mixc(a.color.r, b.color.r), mixc(a.color.g, b.color.g), mixc(a.color.b, b.color.b), mixc(a.color.a, b.color.a)};
        }
    return stops.back().color;
}

Gradient Gradient::between(Color a, Color b) { return {{{0.0, a}, {1.0, b}}}; }

} // namespace lmb

namespace lmb::detail {
namespace {

constexpr float kInf = 1e20f;

struct Plane {
    int w = 0, h = 0;
    std::vector<float> v;
    Plane() = default;
    Plane(int width, int height, float fill = 0.0f)
        : w(width), h(height), v(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), fill) {}
    std::size_t at(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x); }
    float& operator()(int x, int y) { return v[at(x, y)]; }
    float operator()(int x, int y) const { return v[at(x, y)]; }
    float get(int x, int y, float outside) const { return x < 0 || y < 0 || x >= w || y >= h ? outside : v[at(x, y)]; }
};

// squared distance transform of a sampled function along one line (Felzenszwalb & Huttenlocher)
void edt1d(const float* f, float* d, int n, std::vector<int>& vbuf, std::vector<float>& zbuf) {
    vbuf.assign(static_cast<std::size_t>(n), 0);
    zbuf.assign(static_cast<std::size_t>(n) + 1, 0.0f);
    std::size_t k = 0;
    vbuf[0] = 0;
    zbuf[0] = -kInf;
    zbuf[1] = kInf;
    for (int q = 1; q < n; ++q) {
        for (;;) {
            const int p = vbuf[k];
            const float s = ((f[q] + static_cast<float>(q) * static_cast<float>(q)) - (f[p] + static_cast<float>(p) * static_cast<float>(p))) /
                            static_cast<float>(2 * (q - p));
            if (s > zbuf[k]) {
                ++k;
                vbuf[k] = q;
                zbuf[k] = s;
                zbuf[k + 1] = kInf;
                break;
            }
            if (k == 0) {
                vbuf[0] = q;
                zbuf[0] = -kInf;
                zbuf[1] = kInf;
                break;
            }
            --k;
        }
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (zbuf[k + 1] < static_cast<float>(q))
            ++k;
        const int p = vbuf[k];
        d[q] = static_cast<float>(q - p) * static_cast<float>(q - p) + f[p];
    }
}

// Euclidean distance of every pixel to the nearest feature pixel (feature: 0, else kInf in `f`)
Plane edt(Plane f) {
    std::vector<int> vbuf;
    std::vector<float> zbuf, line(static_cast<std::size_t>(std::max(f.w, f.h))), out(line.size());
    for (int x = 0; x < f.w; ++x) {
        for (int y = 0; y < f.h; ++y)
            line[static_cast<std::size_t>(y)] = f(x, y);
        edt1d(line.data(), out.data(), f.h, vbuf, zbuf);
        for (int y = 0; y < f.h; ++y)
            f(x, y) = out[static_cast<std::size_t>(y)];
    }
    for (int y = 0; y < f.h; ++y) {
        float* row = &f.v[f.at(0, y)];
        std::copy(row, row + f.w, line.begin());
        edt1d(line.data(), row, f.w, vbuf, zbuf);
    }
    for (float& x : f.v)
        x = x >= kInf * 0.5f ? kInf : std::sqrt(x);
    return f;
}

// distance from outside pixels to the shape (0 inside), anti-aliased by partial alpha
Plane distanceOutside(const Plane& a) {
    Plane f(a.w, a.h);
    for (std::size_t i = 0; i < a.v.size(); ++i)
        f.v[i] = a.v[i] >= 0.5f ? 0.0f : kInf;
    Plane d = edt(std::move(f));
    for (std::size_t i = 0; i < a.v.size(); ++i) {
        const float al = a.v[i];
        float x = al >= 0.5f ? 0.0f : std::max(0.0f, d.v[i] - 0.5f);
        if (al > 0.0f && al < 0.5f)
            x = std::min(x, 0.5f - al);
        d.v[i] = x;
    }
    return d;
}

// distance from inside pixels to the edge (0 outside)
Plane distanceInside(const Plane& a) {
    Plane f(a.w, a.h);
    for (std::size_t i = 0; i < a.v.size(); ++i)
        f.v[i] = a.v[i] < 0.5f ? 0.0f : kInf;
    Plane d = edt(std::move(f));
    for (std::size_t i = 0; i < a.v.size(); ++i) {
        const float al = a.v[i];
        float x = al < 0.5f ? 0.0f : std::max(0.0f, d.v[i] - 0.5f);
        if (al >= 0.5f && al < 1.0f)
            x = std::min(x, al - 0.5f);
        d.v[i] = x;
    }
    return d;
}

// one box blur pass along x or y (`pad` beyond the plane)
void boxPass(Plane& p, int r, float pad, bool horizontal) {
    if (r <= 0)
        return;
    const int n = horizontal ? p.w : p.h, lines = horizontal ? p.h : p.w;
    std::vector<float> src(static_cast<std::size_t>(n));
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    for (int l = 0; l < lines; ++l) {
        for (int i = 0; i < n; ++i)
            src[static_cast<std::size_t>(i)] = horizontal ? p(i, l) : p(l, i);
        auto val = [&](int i) { return i < 0 || i >= n ? pad : src[static_cast<std::size_t>(i)]; };
        double sum = 0.0;
        for (int i = -r; i <= r; ++i)
            sum += val(i);
        for (int i = 0; i < n; ++i) {
            (horizontal ? p(i, l) : p(l, i)) = static_cast<float>(sum) * inv;
            sum += val(i + r + 1) - val(i - r);
        }
    }
}

// an approximate Gaussian that fades over about `size` pixels (three box blurs)
void blur(Plane& p, double size, float pad = 0.0f) {
    if (size <= 0.0)
        return;
    const int r = std::max(1, static_cast<int>(std::lround(size / 3.0)));
    for (int i = 0; i < 3; ++i) {
        boxPass(p, r, pad, true);
        boxPass(p, r, pad, false);
    }
}

// the plane moved by (dx, dy), bilinear; `pad` comes in from beyond the edges
Plane shifted(const Plane& p, double dx, double dy, float pad) {
    if (std::abs(dx) < 1e-6 && std::abs(dy) < 1e-6)
        return p;
    Plane o(p.w, p.h);
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            const double sx = x - dx, sy = y - dy;
            const int x0 = static_cast<int>(std::floor(sx)), y0 = static_cast<int>(std::floor(sy));
            const float fx = static_cast<float>(sx - x0), fy = static_cast<float>(sy - y0);
            const float a = p.get(x0, y0, pad), b = p.get(x0 + 1, y0, pad), c = p.get(x0, y0 + 1, pad), d = p.get(x0 + 1, y0 + 1, pad);
            o(x, y) = (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
        }
    return o;
}

// the shape grown by `grow` pixels (spread / choke), keeping an anti-aliased edge
Plane grown(const Plane& a, double grow) {
    if (grow <= 0.0)
        return a;
    const Plane d = distanceOutside(a);
    Plane o(a.w, a.h);
    for (std::size_t i = 0; i < a.v.size(); ++i)
        o.v[i] = std::clamp(static_cast<float>(grow) + 0.5f - d.v[i], a.v[i], 1.0f);
    return o;
}

// where plane pixel (0, 0) lies in the whole effect image (a window of it: StyleInput::window),
// so noise and fills don't depend on the window
thread_local int planeOriginX = 0, planeOriginY = 0;

float noiseAt(int x, int y, std::uint32_t seed) {
    x += planeOriginX;
    y += planeOriginY;
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000); // 0..1
}

void applyContour(Plane& p, const Contour& c, double noise, std::uint32_t seed) {
    const bool identity = c == Contour::linear();
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            float& v = p(x, y);
            if (!identity)
                v = static_cast<float>(c.map(v));
            if (noise > 0.0 && v > 0.0f)
                v *= 1.0f - static_cast<float>(noise) * noiseAt(x, y, seed);
        }
}

std::uint8_t to8(double v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v * 255.0), 0L, 255L)); }
double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
double radians(double degrees) { return degrees * kPi / 180.0; }

// alpha plane x a straight color per pixel -> premultiplied BGRA
template <typename ColorAt>
Image toImage(const Plane& alpha, ColorAt colorAt) {
    Image img(alpha.w, alpha.h);
    for (int y = 0; y < alpha.h; ++y) {
        std::uint8_t* row = img.scanLine(y);
        for (int x = 0; x < alpha.w; ++x) {
            const float al = alpha(x, y);
            if (al <= 0.0f)
                continue;
            const Color c = colorAt(x, y);
            const double a = std::min(1.0f, al) * (c.a / 255.0);
            std::uint8_t* px = row + static_cast<std::ptrdiff_t>(x) * 4;
            px[0] = to8(c.b / 255.0 * a);
            px[1] = to8(c.g / 255.0 * a);
            px[2] = to8(c.r / 255.0 * a);
            px[3] = to8(a);
        }
    }
    return img;
}

Image solid(const Plane& alpha, Color c) {
    return toImage(alpha, [c](int, int) { return c; });
}

// where a fill (gradient / pattern) lies: the layer's bounds or the document, in plane pixels
struct FillFrame {
    double x0, y0, w, h;
};

struct Context {
    const StyleInput& in;
    const LayerStyle& style;
    int margin = 0;
    double ps = 1.0; // shape pixels per layer pixel
    int lw = 0, lh = 0; // the shape's size (without the margin)
    Plane alpha;        // the shape with the margin
    Plane dOut, dIn;    // made when needed
    bool haveOut = false, haveIn = false;

    const Plane& outside() {
        if (!haveOut) {
            dOut = distanceOutside(alpha);
            haveOut = true;
        }
        return dOut;
    }
    const Plane& inside() {
        if (!haveIn) {
            dIn = distanceInside(alpha);
            haveIn = true;
        }
        return dIn;
    }
    FillFrame frame(bool alignWithLayer) const {
        if (alignWithLayer || in.documentWidth <= 0 || in.documentHeight <= 0) { // the content's bounds (like Photoshop)
            int x0 = alpha.w, y0 = alpha.h, x1 = -1, y1 = -1;
            for (int y = 0; y < alpha.h; ++y)
                for (int x = 0; x < alpha.w; ++x)
                    if (alpha(x, y) > 0.0f) {
                        x0 = std::min(x0, x), y0 = std::min(y0, y);
                        x1 = std::max(x1, x), y1 = std::max(y1, y);
                    }
            if (x1 < 0)
                return {static_cast<double>(margin), static_cast<double>(margin), static_cast<double>(lw), static_cast<double>(lh)};
            return {static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1 - x0 + 1), static_cast<double>(y1 - y0 + 1)};
        }
        return {margin - in.layerX * ps - planeOriginX, margin - in.layerY * ps - planeOriginY, in.documentWidth * ps, in.documentHeight * ps};
    }
    double light(bool global, double own) const { return global ? in.lightAngle : own; }
};

// 0..1 along a gradient fill at plane pixel (x, y); shape burst: from the edge (burst / its maximum)
double gradientT(const GradientFill& g, const FillFrame& f, int x, int y, const Plane* burst, double burstMax) {
    double t;
    if (g.style == GradientStyle::ShapeBurst && burst) {
        t = burstMax > 0 ? (*burst)(x, y) / burstMax : 0.0; // (the start color at the edge)
    } else {
        const double a = radians(g.angle), dx = std::cos(a), dy = -std::sin(a);
        const double cx = f.x0 + f.w * (0.5 + g.offsetX), cy = f.y0 + f.h * (0.5 + g.offsetY);
        const double half = 0.5 * std::max(1e-6, (std::abs(f.w * dx) + std::abs(f.h * dy)) * std::max(0.1, g.scale));
        const double px = x + 0.5 - cx, py = y + 0.5 - cy;
        const double along = (px * dx + py * dy) / half, across = (-px * dy + py * dx) / half;
        switch (g.style) {
        case GradientStyle::Radial: t = std::hypot(along, across); break;
        case GradientStyle::Angle: t = std::fmod(std::atan2(across, along) / (2 * kPi) + 1.0, 1.0); break;
        case GradientStyle::Reflected: t = std::abs(along); break;
        case GradientStyle::Diamond: t = std::abs(along) + std::abs(across); break;
        default: t = (along + 1.0) / 2.0; break; // Linear (and ShapeBurst without a burst plane)
        }
    }
    if (g.reverse)
        t = 1.0 - t;
    if (g.dither)
        t += (noiseAt(x, y, 7) - 0.5) / 256.0;
    return clamp01(t);
}

// the pattern's straight color at plane pixel (x, y)
Color patternAt(const PatternFill& p, const Context& c, int x, int y) {
    if (!p.pattern || p.pattern->isNull())
        return Color::fromRgba(0, 0, 0, 0);
    const Image& img = *p.pattern;
    const double scale = std::max(0.01, p.scale);
    x += planeOriginX;
    y += planeOriginY;
    double lx = (x - c.margin + 0.5) / (scale * c.ps) - p.offsetX, ly = (y - c.margin + 0.5) / (scale * c.ps) - p.offsetY;
    if (!p.linkWithLayer) {
        lx += c.in.layerX / scale;
        ly += c.in.layerY / scale;
    }
    const int px = ((static_cast<int>(std::floor(lx)) % img.width()) + img.width()) % img.width();
    const int py = ((static_cast<int>(std::floor(ly)) % img.height()) + img.height()) % img.height();
    const std::uint8_t* q = img.scanLine(py) + static_cast<std::ptrdiff_t>(px) * 4;
    if (q[3] == 0)
        return Color::fromRgba(0, 0, 0, 0);
    auto un = [q](std::uint8_t v) { return static_cast<std::uint8_t>(std::min(255, (v * 255 + q[3] / 2) / q[3])); };
    return {un(q[2]), un(q[1]), un(q[0]), q[3]};
}

// ---- the effects ----

void dropShadow(Context& c, const ShadowEffect& e, std::vector<StyleImage>& out) {
    const double a = radians(c.light(e.useGlobalLight, e.angle)), dist = e.distance * c.ps, size = e.size * c.ps;
    Plane s = shifted(c.alpha, -std::cos(a) * dist, std::sin(a) * dist, 0.0f);
    s = grown(s, e.spread * size);
    blur(s, (1.0 - e.spread) * size);
    applyContour(s, e.contour, e.noise, 11);
    if (e.layerKnocksOut)
        for (std::size_t i = 0; i < s.v.size(); ++i)
            s.v[i] *= 1.0f - c.alpha.v[i];
    out.push_back({solid(s, e.color), e.blendMode, clamp01(e.opacity), true});
}

void innerShadow(Context& c, const ShadowEffect& e, std::vector<StyleImage>& out) {
    const double a = radians(c.light(e.useGlobalLight, e.angle)), dist = e.distance * c.ps, size = e.size * c.ps;
    Plane inv(c.alpha.w, c.alpha.h);
    for (std::size_t i = 0; i < inv.v.size(); ++i)
        inv.v[i] = 1.0f - c.alpha.v[i];
    Plane s = shifted(inv, -std::cos(a) * dist, std::sin(a) * dist, 1.0f);
    s = grown(s, e.spread * size); // (choke)
    blur(s, (1.0 - e.spread) * size, 1.0f);
    applyContour(s, e.contour, e.noise, 12);
    for (std::size_t i = 0; i < s.v.size(); ++i)
        s.v[i] *= c.alpha.v[i];
    out.push_back({solid(s, e.color), e.blendMode, clamp01(e.opacity), false});
}

// a glow's 0..1 strength -> its picture (color or gradient, range, jitter)
Image glowImage(const GlowEffect& e, Plane& v, std::uint32_t seed) {
    // range: the part of the glow the contour shapes (a linear contour leaves the glow as it is)
    if (!(e.contour == Contour::linear())) {
        const double range = std::clamp(e.range, 0.01, 1.0);
        for (float& x : v.v)
            x = static_cast<float>(e.contour.map(clamp01((x - (1.0 - range)) / range)));
    }
    applyContour(v, Contour::linear(), e.noise, seed);
    if (!e.useGradient)
        return solid(v, e.color);
    Plane strength = v;
    for (float& x : v.v)
        x = x > 0.0f ? 1.0f : 0.0f;
    return toImage(v, [&](int x, int y) {
        double t = 1.0 - strength(x, y);
        if (e.jitter > 0)
            t += (noiseAt(x, y, seed + 1) - 0.5) * e.jitter;
        Color col = e.gradient.at(t);
        col.a = to8(col.a / 255.0 * strength(x, y));
        return col;
    });
}

void outerGlow(Context& c, std::vector<StyleImage>& out) {
    const GlowEffect& e = c.style.outerGlow;
    const double size = std::max(0.5, e.size * c.ps), grow = e.spread * size;
    Plane v(c.alpha.w, c.alpha.h);
    if (e.technique == GlowTechnique::Precise) {
        const Plane& d = c.outside();
        const double fade = std::max(0.5, size - grow);
        for (std::size_t i = 0; i < v.v.size(); ++i)
            v.v[i] = static_cast<float>(clamp01(1.0 - (d.v[i] - grow) / fade));
    } else {
        v = grown(c.alpha, grow);
        blur(v, (size - grow) * 2);
        for (float& x : v.v) // (full at the edge, fading over the size: the blur is centered on the edge)
            x = std::min(1.0f, 2.0f * x);
    }
    out.push_back({glowImage(e, v, 13), e.blendMode, clamp01(e.opacity), true});
}

void innerGlow(Context& c, std::vector<StyleImage>& out) {
    const GlowEffect& e = c.style.innerGlow;
    const double size = std::max(0.5, e.size * c.ps), choke = e.spread * size;
    Plane v(c.alpha.w, c.alpha.h);
    if (e.technique == GlowTechnique::Precise) {
        const Plane& d = c.inside();
        const double fade = std::max(0.5, size - choke);
        for (std::size_t i = 0; i < v.v.size(); ++i)
            v.v[i] = static_cast<float>(clamp01(1.0 - (d.v[i] - choke) / fade));
    } else {
        Plane inv(c.alpha.w, c.alpha.h);
        for (std::size_t i = 0; i < inv.v.size(); ++i)
            inv.v[i] = 1.0f - c.alpha.v[i];
        v = grown(inv, choke);
        blur(v, (size - choke) * 2, 1.0f);
        for (float& x : v.v) // (full at the edge, fading over the size)
            x = std::min(1.0f, 2.0f * x);
    }
    for (float& x : v.v)
        x = std::min(e.source == GlowSource::Center ? 1.0f - x : x, 1.0f);
    Image img = glowImage(e, v, 14);
    for (int y = 0; y < img.height(); ++y) { // inside the shape only
        std::uint8_t* row = img.scanLine(y);
        for (int x = 0; x < img.width(); ++x) {
            const float al = c.alpha(x, y);
            for (int k = 0; k < 4; ++k)
                row[x * 4 + k] = static_cast<std::uint8_t>(std::lround(row[x * 4 + k] * al));
        }
    }
    out.push_back({std::move(img), e.blendMode, clamp01(e.opacity), false});
}

void satin(Context& c, std::vector<StyleImage>& out) {
    const SatinEffect& e = c.style.satin;
    const double a = radians(e.angle), dist = e.distance * c.ps, size = e.size * c.ps;
    Plane b = c.alpha;
    blur(b, size);
    const Plane p1 = shifted(b, std::cos(a) * dist, -std::sin(a) * dist, 0.0f);
    const Plane p2 = shifted(b, -std::cos(a) * dist, std::sin(a) * dist, 0.0f);
    Plane v(b.w, b.h);
    for (std::size_t i = 0; i < v.v.size(); ++i)
        v.v[i] = std::min(1.0f, std::abs(p1.v[i] - p2.v[i]));
    applyContour(v, e.contour, 0.0, 15);
    for (std::size_t i = 0; i < v.v.size(); ++i)
        v.v[i] = (e.invert ? 1.0f - v.v[i] : v.v[i]) * c.alpha.v[i];
    out.push_back({solid(v, e.color), e.blendMode, clamp01(e.opacity), false});
}

void gradientOverlay(Context& c, const GradientOverlayEffect& e, std::vector<StyleImage>& out) {
    const GradientFill& g = e.fill;
    const FillFrame f = c.frame(g.alignWithLayer);
    const Plane* burst = nullptr;
    double maxIn = 0;
    if (g.style == GradientStyle::ShapeBurst) {
        burst = &c.inside();
        for (float d : burst->v)
            maxIn = std::max(maxIn, static_cast<double>(d));
    }
    out.push_back({toImage(c.alpha, [&](int x, int y) { return g.gradient.at(gradientT(g, f, x, y, burst, maxIn)); }), e.blendMode,
                   clamp01(e.opacity), false});
}

void overlays(Context& c, std::vector<StyleImage>& out) {
    const LayerStyle& s = c.style;
    if (s.patternOverlay.enabled)
        out.push_back({toImage(c.alpha, [&](int x, int y) { return patternAt(s.patternOverlay.fill, c, x, y); }), s.patternOverlay.blendMode,
                       clamp01(s.patternOverlay.opacity), false});
    if (s.gradientOverlay.enabled)
        gradientOverlay(c, s.gradientOverlay, out);
    for (const GradientOverlayEffect& e : s.moreGradientOverlays)
        if (e.enabled)
            gradientOverlay(c, e, out);
    if (s.colorOverlay.enabled)
        out.push_back({solid(c.alpha, s.colorOverlay.color), s.colorOverlay.blendMode, clamp01(s.colorOverlay.opacity), false});
    for (const ColorOverlayEffect& e : s.moreColorOverlays)
        if (e.enabled)
            out.push_back({solid(c.alpha, e.color), e.blendMode, clamp01(e.opacity), false});
}

// the stroke's coverage (also the shape of a stroke emboss)
Plane strokeCoverage(Context& c, const StrokeEffect& e) {
    const double size = std::max(0.0, e.size * c.ps);
    double outer = 0, inner = 0;
    switch (e.position) {
    case StrokePosition::Outside: outer = size; break;
    case StrokePosition::Inside: inner = size; break;
    case StrokePosition::Center: outer = inner = size / 2; break;
    }
    Plane v(c.alpha.w, c.alpha.h);
    const Plane& dOut = c.outside();
    const Plane* dIn = inner > 0 ? &c.inside() : nullptr;
    for (std::size_t i = 0; i < v.v.size(); ++i) {
        const float al = c.alpha.v[i];
        const float o = outer > 0 ? std::clamp(static_cast<float>(outer) + 0.5f - dOut.v[i], 0.0f, 1.0f) * (1.0f - al) : 0.0f;
        const float n = dIn ? std::clamp(static_cast<float>(inner) + 0.5f - dIn->v[i], 0.0f, 1.0f) * al : 0.0f;
        v.v[i] = std::min(1.0f, o + n);
    }
    return v;
}

void stroke(Context& c, const StrokeEffect& e, std::vector<StyleImage>& out) {
    const Plane v = strokeCoverage(c, e);
    Image img;
    if (e.fillType == FillType::Gradient) {
        const GradientFill& g = e.gradient;
        const FillFrame f = c.frame(g.alignWithLayer);
        Plane across; // shape burst: across the stroke's width, from its outer edge
        double maxD = 0;
        const bool burst = g.style == GradientStyle::ShapeBurst;
        if (burst) {
            const double size = std::max(0.0, e.size * c.ps);
            const double outer = e.position == StrokePosition::Outside ? size : e.position == StrokePosition::Center ? size / 2 : 0.0;
            const Plane& dOut = c.outside();
            const Plane& dIn = c.inside();
            across = Plane(v.w, v.h);
            for (std::size_t i = 0; i < across.v.size(); ++i)
                across.v[i] = static_cast<float>(c.alpha.v[i] >= 0.5f ? outer + dIn.v[i] : outer - dOut.v[i]);
            maxD = std::max(1e-6, size);
        }
        img = toImage(v, [&](int x, int y) { return g.gradient.at(gradientT(g, f, x, y, burst ? &across : nullptr, maxD)); });
    } else if (e.fillType == FillType::Pattern) {
        img = toImage(v, [&](int x, int y) { return patternAt(e.pattern, c, x, y); });
    } else {
        img = solid(v, e.color);
    }
    out.push_back({std::move(img), e.blendMode, clamp01(e.opacity), false});
}

void bevel(Context& c, std::vector<StyleImage>& out) {
    const BevelEffect& e = c.style.bevel;
    const double size = std::max(0.5, e.size * c.ps);
    const int w = c.alpha.w, h = c.alpha.h;
    Plane hgt(w, h), region(w, h); // the height field (0..1) and where the bevel shows
    auto profile = [&](double d) {  // 0 at the edge .. 1 at `size` from it
        double t = clamp01(d / size);
        if (e.technique == BevelTechnique::Smooth)
            t = std::sin(t * kPi / 2); // (rounded)
        if (e.contourEnabled)
            t = e.contour.map(clamp01(t / std::max(0.01, e.contourRange)));
        return t;
    };
    if (e.style == BevelStyle::StrokeEmboss) {
        const Plane ring = strokeCoverage(c, c.style.stroke);
        const Plane d = distanceInside(ring);
        for (std::size_t i = 0; i < hgt.v.size(); ++i) {
            hgt.v[i] = static_cast<float>(profile(d.v[i]));
            region.v[i] = ring.v[i];
        }
    } else {
        const Plane& dIn = c.inside();
        const Plane& dOut = c.outside();
        for (std::size_t i = 0; i < hgt.v.size(); ++i) {
            const float al = c.alpha.v[i];
            switch (e.style) {
            case BevelStyle::InnerBevel:
                hgt.v[i] = static_cast<float>(profile(dIn.v[i]));
                region.v[i] = al;
                break;
            case BevelStyle::OuterBevel: // a slope from the background up to the edge
                hgt.v[i] = al >= 0.5f ? 1.0f : static_cast<float>(profile(size - std::min(static_cast<double>(dOut.v[i]), size)));
                region.v[i] = dOut.v[i] <= size + 1.0 ? 1.0f - al : 0.0f;
                break;
            case BevelStyle::Emboss: // half inside, half outside
                hgt.v[i] = al >= 0.5f ? static_cast<float>(0.5 + 0.5 * profile(dIn.v[i] * 2)) : static_cast<float>(0.5 - 0.5 * profile(dOut.v[i] * 2));
                region.v[i] = al >= 0.5f ? al : (dOut.v[i] <= size / 2 + 1.0 ? 1.0f - al : 0.0f);
                break;
            case BevelStyle::PillowEmboss: // a crease along the edge
                hgt.v[i] = al >= 0.5f ? static_cast<float>(profile(dIn.v[i] * 2)) : static_cast<float>(profile(dOut.v[i] * 2));
                region.v[i] = al >= 0.5f ? al : (dOut.v[i] <= size / 2 + 1.0 ? 1.0f - al : 0.0f);
                break;
            default: break;
            }
        }
    }
    if (e.technique == BevelTechnique::ChiselSoft)
        blur(hgt, std::max(1.0, size / 8));
    if (e.soften > 0)
        blur(hgt, e.soften * c.ps);
    if (e.textureEnabled && e.texture.pattern && !e.texture.pattern->isNull())
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Color p = patternAt(e.texture, c, x, y);
                double lum = (0.299 * p.r + 0.587 * p.g + 0.114 * p.b) / 255.0;
                if (e.textureInvert)
                    lum = 1.0 - lum;
                hgt(x, y) += static_cast<float>((lum - 0.5) * 0.1 * std::clamp(e.textureDepth, -10.0, 10.0) * region(x, y));
            }
    // lighting: normals from the height field (scaled by depth), the light from angle and altitude
    const double ang = radians(c.light(e.useGlobalLight, e.angle));
    const double alt = radians(std::clamp(e.useGlobalLight ? c.in.lightAltitude : e.altitude, 0.0, 90.0));
    const double lx = std::cos(alt) * std::cos(ang), ly = -std::cos(alt) * std::sin(ang), lz = std::sin(alt);
    const double slope = std::clamp(e.depth, 0.01, 10.0) * (e.direction == BevelDirection::Down ? -1.0 : 1.0);
    Plane hi(w, h), sh(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float r = region(x, y);
            if (r <= 0.0f)
                continue;
            const float here = hgt(x, y);
            const double gx = (hgt.get(x + 1, y, here) - hgt.get(x - 1, y, here)) * 0.5 * slope;
            const double gy = (hgt.get(x, y + 1, here) - hgt.get(x, y - 1, here)) * 0.5 * slope;
            // (heights are 0..1 over `size` pixels: a slope of 1 over the bevel at depth 1 is ~45 degrees)
            const double nx = -gx * size, ny = -gy * size, len = std::sqrt(nx * nx + ny * ny + 1.0);
            const double shade = (nx * lx + ny * ly + lz) / len;
            const double up = lz < 1.0 ? clamp01((shade - lz) / (1.0 - lz)) : 0.0;
            const double down = lz > 0.0 ? clamp01((lz - shade) / lz) : 0.0;
            hi(x, y) = static_cast<float>(e.glossContour.map(up)) * r;
            sh(x, y) = static_cast<float>(e.glossContour.map(down)) * r;
        }
    out.push_back({solid(sh, e.shadowColor), e.shadowMode, clamp01(e.shadowOpacity), false});
    out.push_back({solid(hi, e.highlightColor), e.highlightMode, clamp01(e.highlightOpacity), false});
}

double sizeOf(double v) { return std::clamp(std::isfinite(v) ? v : 0.0, 0.0, 250.0); }

constexpr std::size_t kMoreEffects = 10; // (Photoshop's limit per kind)

LayerStyle clampedLists(const LayerStyle& style) {
    LayerStyle s = style;
    auto cut = [](auto& list) {
        if (list.size() > kMoreEffects)
            list.resize(kMoreEffects);
    };
    cut(s.moreDropShadows);
    cut(s.moreInnerShadows);
    cut(s.moreColorOverlays);
    cut(s.moreGradientOverlays);
    cut(s.moreStrokes);
    return s;
}

} // namespace

int styleReach(const LayerStyle& style, double pixelScale) {
    if (!style.enabled)
        return 0;
    const LayerStyle s = clampedLists(style);
    double m = 0;
    auto shadowReach = [&m](const ShadowEffect& e) {
        if (e.enabled)
            m = std::max(m, std::clamp(std::isfinite(e.distance) ? e.distance : 0.0, 0.0, 30000.0) + sizeOf(e.size));
    };
    shadowReach(s.dropShadow);
    shadowReach(s.innerShadow);
    for (const auto* list : {&s.moreDropShadows, &s.moreInnerShadows})
        for (const ShadowEffect& e : *list)
            shadowReach(e);
    for (const StrokeEffect& e : s.moreStrokes)
        if (e.enabled)
            m = std::max(m, sizeOf(e.size));
    for (const GlowEffect* e : {&s.outerGlow, &s.innerGlow})
        if (e->enabled)
            m = std::max(m, 2 * sizeOf(e->size));
    if (s.satin.enabled)
        m = std::max(m, sizeOf(s.satin.distance) + sizeOf(s.satin.size));
    if (s.stroke.enabled)
        m = std::max(m, sizeOf(s.stroke.size));
    if (s.bevel.enabled)
        m = std::max(m, 2 * sizeOf(s.bevel.size) + std::clamp(s.bevel.soften, 0.0, 16.0) +
                            (s.bevel.style == BevelStyle::StrokeEmboss && s.stroke.enabled ? sizeOf(s.stroke.size) : 0.0));
    return static_cast<int>(std::ceil(m * pixelScale)) + 4; // (+4: blur rounding, the bevel's slopes, anti-aliasing)
}

bool styleIsLocal(const LayerStyle& s) {
    auto global = [](const GradientFill& g) { return g.alignWithLayer || g.style == GradientStyle::ShapeBurst; };
    if (s.gradientOverlay.enabled && global(s.gradientOverlay.fill))
        return false;
    for (const GradientOverlayEffect& e : s.moreGradientOverlays)
        if (e.enabled && global(e.fill))
            return false;
    // (a stroke's shape burst runs across the stroke only: local)
    auto strokeGlobal = [](const StrokeEffect& e) { return e.enabled && e.fillType == FillType::Gradient && e.gradient.alignWithLayer; };
    if (strokeGlobal(s.stroke))
        return false;
    for (const StrokeEffect& e : s.moreStrokes)
        if (strokeGlobal(e))
            return false;
    return true;
}

int styleMargin(const LayerStyle& style, double pixelScale) {
    if (!style.enabled)
        return 0;
    const LayerStyle s = clampedLists(style);
    double m = 0;
    auto shadowOut = [&m](const ShadowEffect& e) {
        if (e.enabled)
            m = std::max(m, std::clamp(std::isfinite(e.distance) ? e.distance : 0.0, 0.0, 30000.0) + sizeOf(e.size));
    };
    shadowOut(s.dropShadow);
    for (const ShadowEffect& e : s.moreDropShadows)
        shadowOut(e);
    if (s.outerGlow.enabled)
        m = std::max(m, sizeOf(s.outerGlow.size));
    auto outside = [](const StrokeEffect& e) {
        return !e.enabled                                ? 0.0
               : e.position == StrokePosition::Outside ? sizeOf(e.size)
               : e.position == StrokePosition::Center  ? sizeOf(e.size) / 2
                                                       : 0.0;
    };
    const double strokeOut = outside(s.stroke);
    m = std::max(m, strokeOut);
    for (const StrokeEffect& e : s.moreStrokes)
        m = std::max(m, outside(e));
    if (s.bevel.enabled && s.bevel.style != BevelStyle::InnerBevel)
        m = std::max(m, sizeOf(s.bevel.size) + (s.bevel.style == BevelStyle::StrokeEmboss ? strokeOut : 0.0));
    return static_cast<int>(std::ceil(m * pixelScale)) + 2; // (+2: an outside for the inner effects at the layer's edges)
}

StyleResult renderLayerStyle(const StyleInput& in, const LayerStyle& style) {
    StyleResult r;
    if (!in.shape || in.shape->isNull() || !style.active())
        return r;
    LayerStyle s = clampedLists(style); // (sizes in range, at most kMoreEffects more of a kind)
    auto clampShadow = [](ShadowEffect& e) {
        e.size = sizeOf(e.size);
        e.distance = std::clamp(std::isfinite(e.distance) ? e.distance : 0.0, 0.0, 30000.0);
        e.spread = clamp01(e.spread);
    };
    for (ShadowEffect* e : {&s.dropShadow, &s.innerShadow})
        clampShadow(*e);
    for (auto* list : {&s.moreDropShadows, &s.moreInnerShadows})
        for (ShadowEffect& e : *list)
            clampShadow(e);
    for (StrokeEffect& e : s.moreStrokes)
        e.size = sizeOf(e.size);
    for (GlowEffect* e : {&s.outerGlow, &s.innerGlow}) {
        e->size = sizeOf(e->size);
        e->spread = clamp01(e->spread);
    }
    s.stroke.size = sizeOf(s.stroke.size);
    s.bevel.size = sizeOf(s.bevel.size);
    s.bevel.soften = std::clamp(s.bevel.soften, 0.0, 16.0);
    s.satin.size = sizeOf(s.satin.size);
    s.satin.distance = sizeOf(s.satin.distance);
    const double ps = in.pixelScale > 0 ? in.pixelScale : 1.0;
    r.margin = styleMargin(s, ps);
    const int lw = in.shape->width(), lh = in.shape->height();
    // the plane: the whole effect image, or the window of it asked for
    Rect win{0, 0, lw + 2 * r.margin, lh + 2 * r.margin};
    if (!in.window.isEmpty())
        win = in.window.intersected(win);
    if (win.isEmpty())
        return r;
    struct Origin { // (restored when done: nested calls for groups)
        int x = planeOriginX, y = planeOriginY;
        ~Origin() { planeOriginX = x, planeOriginY = y; }
    } keep;
    planeOriginX = win.x;
    planeOriginY = win.y;
    Plane alpha(win.width, win.height);
    const int sx0 = std::max(0, win.x - r.margin), sx1 = std::min(lw, win.right() - r.margin);
    for (int y = std::max(0, win.y - r.margin); y < std::min(lh, win.bottom() - r.margin); ++y) { // the shape: alpha x mask
        const std::uint8_t* row = in.shape->scanLine(y);
        for (int x = sx0; x < sx1; ++x) {
            float a = row[x * 4 + 3] / 255.0f;
            if (in.mask && a > 0.0f) {
                const int mx = static_cast<int>(x * in.maskScale), my = static_cast<int>(y * in.maskScale);
                a *= mx < in.mask->width() && my < in.mask->height() ? in.mask->scanLine(my)[mx * 4] / 255.0f : 0.0f;
            }
            alpha(x + r.margin - win.x, y + r.margin - win.y) = a;
        }
    }
    Context c{in, s, r.margin, ps, lw, lh, std::move(alpha), Plane(), Plane(), false, false};
    // Photoshop's order, bottom to top
    if (s.dropShadow.enabled)
        dropShadow(c, s.dropShadow, r.images);
    for (const ShadowEffect& e : s.moreDropShadows)
        if (e.enabled)
            dropShadow(c, e, r.images);
    if (s.outerGlow.enabled)
        outerGlow(c, r.images);
    overlays(c, r.images);
    if (s.satin.enabled)
        satin(c, r.images);
    if (s.innerGlow.enabled)
        innerGlow(c, r.images);
    if (s.innerShadow.enabled)
        innerShadow(c, s.innerShadow, r.images);
    for (const ShadowEffect& e : s.moreInnerShadows)
        if (e.enabled)
            innerShadow(c, e, r.images);
    if (s.stroke.enabled)
        stroke(c, s.stroke, r.images);
    for (const StrokeEffect& e : s.moreStrokes)
        if (e.enabled)
            stroke(c, e, r.images);
    if (s.bevel.enabled)
        bevel(c, r.images);
    return r;
}

} // namespace lmb::detail
