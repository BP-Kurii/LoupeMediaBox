// SVG filter effects: all primitives of Filter Effects 1, with subregions, in linearRGB
// by default.

#include "svg/svg_filter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>
#include <vector>

#include "blend.h"
#include "pixel_ops.h"

namespace lmb::detail::svg {

namespace {

using xml::Node;

std::string_view localName(std::string_view name) {
    const std::size_t colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

std::string_view trimView(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

std::vector<double> numbers(std::string_view s) {
    std::vector<double> out;
    double v;
    for (;;) {
        skipSeparators(s);
        if (s.empty() || !readNumber(s, v))
            break;
        out.push_back(v);
    }
    return out;
}

double attrNumber(const Node& n, const char* name, double fallback) {
    if (const std::string* a = n.attribute(name)) {
        std::string_view s = *a;
        double v;
        if (readNumber(s, v))
            return v;
    }
    return fallback;
}

// sRGB <-> linearRGB on 8-bit values (applied to straight colors)
struct Luts {
    std::array<std::uint8_t, 256> toLinear{}, toSrgb{};
    Luts() {
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            const double lin = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            const double srgb = c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055;
            toLinear[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::lround(lin * 255));
            toSrgb[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::lround(srgb * 255));
        }
    }
};
const Luts& luts() {
    static const Luts l;
    return l;
}

void convert(Image& img, const std::array<std::uint8_t, 256>& lut) {
    for (int y = 0; y < img.height(); ++y) {
        std::uint8_t* p = img.scanLine(y);
        for (int x = 0; x < img.width(); ++x, p += 4) {
            const std::uint8_t a = p[3];
            if (a == 0)
                continue;
            for (int k = 0; k < 3; ++k)
                p[k] = div255(std::uint32_t{lut[unpremultiply(p[k], a)]} * a);
        }
    }
}

// Box blur along one axis: window [i - left, i + right], transparent outside.
void boxBlur(const Image& src, Image& dst, int left, int right, bool horizontal) {
    const int w = src.width(), h = src.height();
    const int n = horizontal ? w : h, lines = horizontal ? h : w;
    const int size = left + right + 1;
    std::vector<std::uint32_t> line(static_cast<std::size_t>(n) * 4u);
    for (int l = 0; l < lines; ++l) {
        auto at = [&](const Image& img, int i) -> const std::uint8_t* {
            return horizontal ? img.scanLine(l) + static_cast<std::size_t>(i) * 4u : img.scanLine(i) + static_cast<std::size_t>(l) * 4u;
        };
        std::uint32_t sum[4] = {};
        // window for i = 0: [-left, right]
        for (int j = 0; j <= std::min(right, n - 1); ++j)
            for (int k = 0; k < 4; ++k)
                sum[k] += at(src, j)[k];
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 4; ++k)
                line[static_cast<std::size_t>(i) * 4u + static_cast<std::size_t>(k)] = (sum[k] + static_cast<std::uint32_t>(size) / 2u) / static_cast<std::uint32_t>(size);
            const int add = i + right + 1, drop = i - left;
            if (add < n)
                for (int k = 0; k < 4; ++k)
                    sum[k] += at(src, add)[k];
            if (drop >= 0)
                for (int k = 0; k < 4; ++k)
                    sum[k] -= at(src, drop)[k];
        }
        for (int i = 0; i < n; ++i) {
            std::uint8_t* d = const_cast<std::uint8_t*>(at(dst, i));
            for (int k = 0; k < 4; ++k)
                d[k] = static_cast<std::uint8_t>(line[static_cast<std::size_t>(i) * 4u + static_cast<std::size_t>(k)]);
        }
    }
}

// Exact Gaussian along one axis (small deviations).
void gaussBlur(const Image& src, Image& dst, double sigma, bool horizontal) {
    const int r = std::max(1, static_cast<int>(std::ceil(sigma * 3)));
    std::vector<double> kernel(static_cast<std::size_t>(2 * r + 1));
    double total = 0;
    for (int i = -r; i <= r; ++i)
        total += kernel[static_cast<std::size_t>(i + r)] = std::exp(-(i * i) / (2 * sigma * sigma));
    for (double& k : kernel)
        k /= total;
    const int w = src.width(), h = src.height();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double acc[4] = {};
            for (int i = -r; i <= r; ++i) {
                const int sx = horizontal ? x + i : x, sy = horizontal ? y : y + i;
                if (sx < 0 || sy < 0 || sx >= w || sy >= h)
                    continue;
                const std::uint8_t* p = src.scanLine(sy) + static_cast<std::size_t>(sx) * 4u;
                const double kw = kernel[static_cast<std::size_t>(i + r)];
                for (int k = 0; k < 4; ++k)
                    acc[k] += p[k] * kw;
            }
            std::uint8_t* d = dst.scanLine(y) + static_cast<std::size_t>(x) * 4u;
            for (int k = 0; k < 4; ++k)
                d[k] = static_cast<std::uint8_t>(std::clamp(std::lround(acc[k]), 0L, 255L));
            d[0] = std::min(d[0], d[3]);
            d[1] = std::min(d[1], d[3]);
            d[2] = std::min(d[2], d[3]);
        }
}

void blurAxis(Image& img, double sigma, bool horizontal) {
    if (sigma <= 0)
        return;
    Image tmp(img.width(), img.height());
    // small deviations: the exact Gaussian (the spec's box approximation is too coarse;
    // librsvg uses a narrower kernel here, so edges of tiny blurs differ slightly from it)
    if (sigma < 2.0) {
        gaussBlur(img, tmp, sigma, horizontal);
        img = std::move(tmp);
        return;
    }
    // Filter Effects 1: three box blurs approximate the Gaussian
    // (bounded before the conversion: a huge stdDeviation from the file)
    const double dd = std::floor(sigma * 3 * std::sqrt(2 * std::numbers::pi) / 4 + 0.5);
    const int d = dd < 65536.0 ? static_cast<int>(dd) : 65536;
    if (d % 2) {
        const int r = (d - 1) / 2;
        boxBlur(img, tmp, r, r, horizontal);
        boxBlur(tmp, img, r, r, horizontal);
        boxBlur(img, tmp, r, r, horizontal);
    } else {
        boxBlur(img, tmp, d / 2, d / 2 - 1, horizontal);
        boxBlur(tmp, img, d / 2 - 1, d / 2, horizontal);
        boxBlur(img, tmp, d / 2, d / 2, horizontal);
    }
    img = std::move(tmp);
}

Image offset(const Image& src, int dx, int dy) {
    Image out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        const int sy = y - dy;
        if (sy < 0 || sy >= src.height())
            continue;
        for (int x = 0; x < src.width(); ++x) {
            const int sx = x - dx;
            if (sx >= 0 && sx < src.width())
                std::memcpy(out.scanLine(y) + static_cast<std::size_t>(x) * 4u, src.scanLine(sy) + static_cast<std::size_t>(sx) * 4u, 4);
        }
    }
    return out;
}

void over(Image& dst, const Image& src) { // src over dst
    for (int y = 0; y < dst.height(); ++y) {
        std::uint8_t* d = dst.scanLine(y);
        const std::uint8_t* s = src.scanLine(y);
        for (int x = 0; x < dst.width() * 4; x += 4) {
            const std::uint32_t inv = 255u - s[x + 3];
            for (int k = 0; k < 4; ++k)
                d[x + k] = static_cast<std::uint8_t>(s[x + k] + div255(d[x + k] * inv));
        }
    }
}

struct Settings {
    double sx = 1, sy = 1;      // user -> buffer pixel scale per axis
    double bw = 1, bh = 1;      // primitiveUnits objectBoundingBox scale
};

// ---- feTurbulence: the reference code of Filter Effects 1 (section 15.17) ----
class Turbulence {
public:
    explicit Turbulence(long seed) {
        seed = setupSeed(seed);
        int i = 0, j = 0, k = 0;
        for (k = 0; k < 4; ++k)
            for (i = 0; i < kB; ++i) {
                lattice_[i] = i;
                for (j = 0; j < 2; ++j)
                    gradient_[k][i][j] = static_cast<double>(((seed = random(seed)) % (kB + kB)) - kB) / kB;
                const double s = std::sqrt(gradient_[k][i][0] * gradient_[k][i][0] + gradient_[k][i][1] * gradient_[k][i][1]);
                if (s > 0) {
                    gradient_[k][i][0] /= s;
                    gradient_[k][i][1] /= s;
                }
            }
        while (--i) {
            k = lattice_[i];
            lattice_[i] = lattice_[j = static_cast<int>((seed = random(seed)) % kB)];
            lattice_[j] = k;
        }
        for (i = 0; i < kB + 2; ++i) {
            lattice_[kB + i] = lattice_[i];
            for (k = 0; k < 4; ++k)
                for (j = 0; j < 2; ++j)
                    gradient_[k][kB + i][j] = gradient_[k][i][j];
        }
    }

    struct Stitch {
        int width, height, wrapX, wrapY;
    };

    double turbulence(int channel, double px, double py, double fx, double fy, int octaves, bool fractal, bool stitching, double tileX,
                      double tileY, double tileW, double tileH) const {
        Stitch st{};
        const Stitch* sp = nullptr;
        if (stitching) { // the base frequencies adjusted so the tile wraps
            if (fx != 0.0) {
                const double lo = std::floor(tileW * fx) / tileW, hi = std::ceil(tileW * fx) / tileW;
                fx = lo > 0 && fx / lo < hi / fx ? lo : hi;
            }
            if (fy != 0.0) {
                const double lo = std::floor(tileH * fy) / tileH, hi = std::ceil(tileH * fy) / tileH;
                fy = lo > 0 && fy / lo < hi / fy ? lo : hi;
            }
            st.width = static_cast<int>(tileW * fx + 0.5);
            st.wrapX = static_cast<int>(tileX * fx + kN + st.width);
            st.height = static_cast<int>(tileH * fy + 0.5);
            st.wrapY = static_cast<int>(tileY * fy + kN + st.height);
            sp = &st;
        }
        double sum = 0.0, vx = px * fx, vy = py * fy, ratio = 1.0;
        for (int o = 0; o < octaves; ++o) {
            const double n = noise2(channel, vx, vy, sp);
            sum += (fractal ? n : std::abs(n)) / ratio;
            vx *= 2;
            vy *= 2;
            ratio *= 2;
            if (sp) {
                st.width *= 2;
                st.wrapX = 2 * st.wrapX - kN;
                st.height *= 2;
                st.wrapY = 2 * st.wrapY - kN;
            }
        }
        return sum;
    }

private:
    static constexpr int kB = 0x100, kBM = 0xff, kN = 0x1000;
    static constexpr long kM = 2147483647, kA = 16807, kQ = 127773, kR = 2836;
    static long setupSeed(long s) {
        if (s <= 0)
            s = -(s % (kM - 1)) + 1;
        if (s > kM - 1)
            s = kM - 1;
        return s;
    }
    static long random(long s) {
        long r = kA * (s % kQ) - kR * (s / kQ);
        if (r <= 0)
            r += kM;
        return r;
    }
    double noise2(int channel, double x, double y, const Stitch* st) const {
        // (the lattice indexes are compared with the stitch wrap before they are masked, like
        // librsvg and Firefox: the spec's code masks first, so its stitching never wraps)
        double t = x + kN;
        int bx0 = static_cast<int>(t), bx1 = bx0 + 1;
        const double rx0 = t - static_cast<int>(t), rx1 = rx0 - 1.0;
        t = y + kN;
        int by0 = static_cast<int>(t), by1 = by0 + 1;
        const double ry0 = t - static_cast<int>(t), ry1 = ry0 - 1.0;
        if (st) {
            if (bx0 >= st->wrapX)
                bx0 -= st->width;
            if (bx1 >= st->wrapX)
                bx1 -= st->width;
            if (by0 >= st->wrapY)
                by0 -= st->height;
            if (by1 >= st->wrapY)
                by1 -= st->height;
        }
        bx0 &= kBM;
        bx1 &= kBM;
        by0 &= kBM;
        by1 &= kBM;
        const int i = lattice_[bx0], j = lattice_[bx1];
        const int b00 = lattice_[i + by0], b10 = lattice_[j + by0], b01 = lattice_[i + by1], b11 = lattice_[j + by1];
        auto curve = [](double v) { return v * v * (3.0 - 2.0 * v); };
        auto lerp = [](double a, double l, double h) { return l + a * (h - l); };
        const double sx = curve(rx0), sy = curve(ry0);
        const double* q = gradient_[channel][b00];
        double u = rx0 * q[0] + ry0 * q[1];
        q = gradient_[channel][b10];
        double v = rx1 * q[0] + ry0 * q[1];
        const double a = lerp(sx, u, v);
        q = gradient_[channel][b01];
        u = rx0 * q[0] + ry1 * q[1];
        q = gradient_[channel][b11];
        v = rx1 * q[0] + ry1 * q[1];
        const double b = lerp(sx, u, v);
        return lerp(sy, a, b);
    }
    int lattice_[kB + kB + 2] = {};
    double gradient_[4][kB + kB + 2][2] = {};
};

// erode (min) / dilate (max) over a (2rx+1) x (2ry+1) rectangle, separable, outside = transparent
Image morphology(const Image& src, int rx, int ry, bool dilate) {
    const int w = src.width(), h = src.height();
    auto pass = [&](const Image& in, int r, bool horizontal) {
        Image out(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                std::uint8_t best[4];
                for (int k = 0; k < 4; ++k)
                    best[k] = dilate ? 0 : 255;
                for (int i = -r; i <= r; ++i) {
                    const int sx = horizontal ? x + i : x, sy = horizontal ? y : y + i;
                    const std::uint8_t zero[4] = {0, 0, 0, 0};
                    const std::uint8_t* q = sx < 0 || sy < 0 || sx >= w || sy >= h ? zero : in.scanLine(sy) + static_cast<std::size_t>(sx) * 4u;
                    for (int k = 0; k < 4; ++k)
                        best[k] = dilate ? std::max(best[k], q[k]) : std::min(best[k], q[k]);
                }
                std::memcpy(out.scanLine(y) + static_cast<std::size_t>(x) * 4u, best, 4);
            }
        return out;
    };
    return pass(pass(src, rx, true), ry, false);
}

} // namespace

namespace {

} // namespace

double filterMargin(const xml::Node& filter, const FilterContext& ctx) {
    const double sx = std::hypot(ctx.ctm.a, ctx.ctm.b), sy = std::hypot(ctx.ctm.c, ctx.ctm.d);
    double bw = 1, bh = 1;
    if (const std::string* pu = filter.attribute("primitiveUnits"); pu && *pu == "objectBoundingBox" && ctx.bbox) {
        bw = ctx.bbox->width;
        bh = ctx.bbox->height;
    }
    double margin = 0;
    for (const auto& c : filter.children) {
        const std::string_view t = localName(c->name);
        if (t == "feGaussianBlur" || t == "feDropShadow") {
            const std::string* sd = c->attribute("stdDeviation");
            std::vector<double> v = sd ? numbers(*sd) : std::vector<double>{t == "feDropShadow" ? 2.0 : 0.0};
            if (v.empty())
                continue;
            margin += 3 * std::max(std::abs(v[0]) * sx * bw, std::abs(v.size() > 1 ? v[1] : v[0]) * sy * bh) + 2;
        }
        if (t == "feOffset" || t == "feDropShadow")
            margin += std::max(std::abs(attrNumber(*c, "dx", t == "feDropShadow" ? 2 : 0)) * sx * bw,
                               std::abs(attrNumber(*c, "dy", t == "feDropShadow" ? 2 : 0)) * sy * bh);
    }
    return std::min(margin, 4096.0);
}

Image applyFilter(const xml::Node& filter, const Image& source, const FilterContext& ctx) {
    const int w = source.width(), h = source.height();
    Settings st;
    st.sx = std::hypot(ctx.ctm.a, ctx.ctm.b);
    st.sy = std::hypot(ctx.ctm.c, ctx.ctm.d);
    if (const std::string* pu = filter.attribute("primitiveUnits"); pu && *pu == "objectBoundingBox") {
        if (!ctx.bbox)
            return Image(w, h);
        st.bw = ctx.bbox->width;
        st.bh = ctx.bbox->height;
    }

    // every result remembers whether it is stored in linearRGB
    struct Result {
        Image img;
        bool linear = false;
        Rect region; // its primitive subregion in buffer pixels
    };
    const Rect full{0, 0, w, h};
    std::map<std::string, Result, std::less<>> named;
    Result last{source, false, full};
    bool first = true;
    const bool bboxUnits = st.bw != 1.0 || st.bh != 1.0 ||
                           (filter.attribute("primitiveUnits") && *filter.attribute("primitiveUnits") == "objectBoundingBox");
    // user space (or bbox fractions) -> buffer pixels
    auto userX = [&](double v) { return bboxUnits && ctx.bbox ? ctx.bbox->x + v * ctx.bbox->width : v; };
    auto userY = [&](double v) { return bboxUnits && ctx.bbox ? ctx.bbox->y + v * ctx.bbox->height : v; };
    auto fraction = [&](const Node& n, const char* name, bool& has) -> double { // a number, or a percentage (bbox units)
        has = false;
        const std::string* a = n.attribute(name);
        if (!a)
            return 0.0;
        std::string_view s = *a;
        double v;
        if (!readNumber(s, v))
            return 0.0;
        has = true;
        return trimView(s) == "%" ? v / 100.0 : v;
    };
    // the primitive subregion: x/y/width/height in the primitive units; missing ones: the filter region
    auto subregion = [&](const Node& p, RectF* user) -> Rect {
        bool hx, hy, hw, hh;
        const double x = fraction(p, "x", hx), y = fraction(p, "y", hy), pw = fraction(p, "width", hw), ph = fraction(p, "height", hh);
        const Affine inv = ctx.ctm.inverse();
        const PointF a = inv.map({0, 0}), b = inv.map({static_cast<double>(w), static_cast<double>(h)});
        RectF u{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)}; // the buffer in user space
        if (hx)
            u.x = userX(x);
        if (hy)
            u.y = userY(y);
        if (hw)
            u.width = bboxUnits && ctx.bbox ? pw * ctx.bbox->width : pw;
        if (hh)
            u.height = bboxUnits && ctx.bbox ? ph * ctx.bbox->height : ph;
        if (user)
            *user = u;
        if (!hx && !hy && !hw && !hh)
            return full;
        const PointF c[4] = {ctx.ctm.map({u.x, u.y}), ctx.ctm.map({u.x + u.width, u.y}), ctx.ctm.map({u.x, u.y + u.height}),
                             ctx.ctm.map({u.x + u.width, u.y + u.height})};
        double x0 = c[0].x, x1 = c[0].x, y0 = c[0].y, y1 = c[0].y;
        for (const PointF& q : c) {
            x0 = std::min(x0, q.x);
            x1 = std::max(x1, q.x);
            y0 = std::min(y0, q.y);
            y1 = std::max(y1, q.y);
        }
        const int ix0 = static_cast<int>(std::floor(x0 + 1e-6)), iy0 = static_cast<int>(std::floor(y0 + 1e-6));
        const int ix1 = static_cast<int>(std::ceil(x1 - 1e-6)), iy1 = static_cast<int>(std::ceil(y1 - 1e-6));
        return Rect{ix0, iy0, std::max(0, ix1 - ix0), std::max(0, iy1 - iy0)}.intersected(full);
    };

    auto inherited = [&](const Node& n, std::string_view prop) -> std::string {
        for (const Node* a = &n; a; a = a->parent)
            if (const std::string* v = ctx.declared(*a, prop); v && trimView(*v) != "inherit")
                return std::string(trimView(*v));
        return {};
    };

    for (const auto& child : filter.children) {
        const Node& p = *child;
        const std::string_view type = localName(p.name);
        if (type.substr(0, 2) != "fe")
            continue;
        const bool linear = inherited(p, "color-interpolation-filters") != "sRGB";
        // a result reference ("in", "in2", a merge node's "in") in the primitive's color space
        auto resolve = [&](const std::string* ref) -> Image {
            Result r;
            if (!ref || ref->empty()) {
                r = first ? Result{source, false, full} : last;
            } else if (*ref == "SourceGraphic") {
                r = {source, false, full};
            } else if (*ref == "SourceAlpha") {
                r = {source, false, full};
                for (int y = 0; y < h; ++y) {
                    std::uint8_t* q = r.img.scanLine(y);
                    for (int x = 0; x < w * 4; x += 4)
                        q[x] = q[x + 1] = q[x + 2] = 0;
                }
            } else if (const auto it = named.find(*ref); it != named.end()) {
                r = it->second;
            } else {
                r = {Image(w, h), linear, full}; // BackgroundImage, FillPaint, unknown: transparent
            }
            if (r.linear != linear)
                convert(r.img, linear ? luts().toLinear : luts().toSrgb);
            return std::move(r.img);
        };
        auto input = [&](const char* attr) { return resolve(p.attribute(attr)); };
        // an input as it is stored (no color space conversion), with its space
        auto rawInput = [&](const char* attr, bool& isLinear) -> Image {
            const std::string* ref = p.attribute(attr);
            if (!ref || ref->empty()) {
                const Result& r = first ? Result{source, false, full} : last;
                isLinear = r.linear;
                return r.img;
            }
            if (const auto it = named.find(*ref); it != named.end()) {
                isLinear = it->second.linear;
                return it->second.img;
            }
            isLinear = linear;
            return resolve(ref);
        };
        bool outLinear = linear; // the space of this primitive's result
        auto regionOf = [&](const std::string* ref) -> Rect { // an input's subregion
            if (!ref || ref->empty())
                return first ? full : last.region;
            if (const auto it = named.find(*ref); it != named.end())
                return it->second.region;
            return full;
        };
        RectF userRegion;
        const Rect region = subregion(p, &userRegion);
        auto colorProp = [&](const char* colorName, const char* opacityName, Color def) {
            Color c = def;
            if (const std::string* v = ctx.declared(p, colorName)) {
                if (trimView(*v) == "currentColor") {
                    const std::string cur = inherited(p, "color");
                    if (!cur.empty())
                        ctx.parseColor(cur, c);
                } else {
                    ctx.parseColor(*v, c);
                }
            }
            double op = 1;
            if (const std::string* v = ctx.declared(p, opacityName)) {
                std::string_view s = *v;
                double o;
                if (readNumber(s, o))
                    op = std::clamp(trimView(s) == "%" ? o / 100 : o, 0.0, 1.0);
            }
            std::uint8_t px[4];
            const auto a = static_cast<std::uint8_t>(std::lround(c.a * op));
            if (linear)
                c = Color::fromRgba(luts().toLinear[c.r], luts().toLinear[c.g], luts().toLinear[c.b], a);
            storePremultiplied(px, c.r, c.g, c.b, a);
            return std::array<std::uint8_t, 4>{px[0], px[1], px[2], px[3]};
        };
        auto blur = [&](Image img, std::string_view spec) {
            std::vector<double> v = numbers(spec);
            if (v.empty() || v[0] < 0 || (v.size() > 1 && v[1] < 0))
                return img;
            const double dx = v[0] * st.sx * st.bw, dy = (v.size() > 1 ? v[1] : v[0]) * st.sy * st.bh;
            blurAxis(img, dx, true);
            blurAxis(img, dy, false);
            return img;
        };

        Image out;
        if (type == "feGaussianBlur") {
            const std::string* sd = p.attribute("stdDeviation");
            out = blur(input("in"), sd ? std::string_view(*sd) : std::string_view("0"));
        } else if (type == "feOffset") {
            out = offset(input("in"), static_cast<int>(std::lround(attrNumber(p, "dx", 0) * st.sx * st.bw)),
                         static_cast<int>(std::lround(attrNumber(p, "dy", 0) * st.sy * st.bh)));
        } else if (type == "feFlood") {
            out = Image(w, h);
            const auto c = colorProp("flood-color", "flood-opacity", Color::fromRgb(0, 0, 0));
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    std::memcpy(out.scanLine(y) + static_cast<std::size_t>(x) * 4u, c.data(), 4);
        } else if (type == "feDropShadow") {
            const Image in = input("in");
            Image shadow = in;
            const auto c = colorProp("flood-color", "flood-opacity", Color::fromRgb(0, 0, 0));
            for (int y = 0; y < h; ++y) {
                std::uint8_t* q = shadow.scanLine(y);
                for (int x = 0; x < w * 4; x += 4) {
                    const std::uint32_t a = q[x + 3];
                    for (int k = 0; k < 4; ++k)
                        q[x + k] = div255(c[static_cast<std::size_t>(k)] * a);
                }
            }
            const std::string* sd = p.attribute("stdDeviation");
            shadow = blur(std::move(shadow), sd ? std::string_view(*sd) : std::string_view("2"));
            out = offset(shadow, static_cast<int>(std::lround(attrNumber(p, "dx", 2) * st.sx * st.bw)),
                         static_cast<int>(std::lround(attrNumber(p, "dy", 2) * st.sy * st.bh)));
            over(out, in);
        } else if (type == "feMerge") {
            out = Image(w, h);
            for (const auto& node : p.children) {
                if (localName(node->name) != "feMergeNode")
                    continue;
                const Image layer = resolve(node->attribute("in"));
                over(out, layer);
            }
        } else if (type == "feComposite") {
            const Image a = input("in"), b = input("in2");
            out = Image(w, h);
            const std::string* opAttr = p.attribute("operator");
            const std::string op = opAttr ? std::string(trimView(*opAttr)) : "over";
            const double k1 = attrNumber(p, "k1", 0), k2 = attrNumber(p, "k2", 0), k3 = attrNumber(p, "k3", 0), k4 = attrNumber(p, "k4", 0);
            for (int y = 0; y < h; ++y) {
                const std::uint8_t* pa = a.scanLine(y);
                const std::uint8_t* pb = b.scanLine(y);
                std::uint8_t* o = out.scanLine(y);
                for (int x = 0; x < w * 4; x += 4) {
                    const std::uint32_t aa = pa[x + 3], ab = pb[x + 3];
                    if (op == "arithmetic") {
                        double res[4];
                        for (int k = 0; k < 4; ++k) {
                            const double i1 = pa[x + k] / 255.0, i2 = pb[x + k] / 255.0;
                            res[k] = std::clamp(k1 * i1 * i2 + k2 * i1 + k3 * i2 + k4, 0.0, 1.0);
                        }
                        for (int k = 0; k < 3; ++k)
                            res[k] = std::min(res[k], res[3]);
                        for (int k = 0; k < 4; ++k)
                            o[x + k] = static_cast<std::uint8_t>(std::lround(res[k] * 255));
                        continue;
                    }
                    for (int k = 0; k < 4; ++k) {
                        const std::uint32_t i1 = pa[x + k], i2 = pb[x + k];
                        std::uint32_t v;
                        if (op == "in") v = div255(i1 * ab);
                        else if (op == "out") v = div255(i1 * (255u - ab));
                        else if (op == "atop") v = div255(i1 * ab) + div255(i2 * (255u - aa));
                        else if (op == "xor") v = div255(i1 * (255u - ab)) + div255(i2 * (255u - aa));
                        else if (op == "lighter") v = std::min(255u, i1 + i2);
                        else v = i1 + div255(i2 * (255u - aa)); // over
                        o[x + k] = static_cast<std::uint8_t>(std::min(v, 255u));
                    }
                }
            }
        } else if (type == "feBlend") {
            const Image top = input("in");
            out = input("in2");
            const std::string* m = p.attribute("mode");
            const std::string mode = m ? std::string(trimView(*m)) : "normal";
            BlendMode bm = BlendMode::Normal;
            if (mode == "multiply") bm = BlendMode::Multiply;
            else if (mode == "screen") bm = BlendMode::Screen;
            else if (mode == "darken") bm = BlendMode::Darken;
            else if (mode == "lighten") bm = BlendMode::Lighten;
            else if (mode == "overlay") bm = BlendMode::Overlay;
            else if (mode == "color-dodge") bm = BlendMode::ColorDodge;
            else if (mode == "color-burn") bm = BlendMode::ColorBurn;
            else if (mode == "hard-light") bm = BlendMode::HardLight;
            else if (mode == "soft-light") bm = BlendMode::SoftLight;
            else if (mode == "difference") bm = BlendMode::Difference;
            else if (mode == "exclusion") bm = BlendMode::Exclusion;
            else if (mode == "hue") bm = BlendMode::Hue;
            else if (mode == "saturation") bm = BlendMode::Saturation;
            else if (mode == "color") bm = BlendMode::Color;
            else if (mode == "luminosity") bm = BlendMode::Luminosity;
            for (int y = 0; y < h; ++y) {
                const std::uint8_t* s = top.scanLine(y);
                std::uint8_t* d = out.scanLine(y);
                for (int x = 0; x < w * 4; x += 4) {
                    const std::uint32_t sv[4] = {s[x], s[x + 1], s[x + 2], s[x + 3]};
                    std::uint32_t dv[4] = {d[x], d[x + 1], d[x + 2], d[x + 3]};
                    if (sv[3] == 0)
                        continue;
                    blendPixel(bm, sv, dv);
                    for (int k = 0; k < 4; ++k)
                        d[x + k] = static_cast<std::uint8_t>(std::min(dv[k], 255u));
                }
            }
        } else if (type == "feColorMatrix" || type == "feComponentTransfer") {
            out = input("in");
            double m[20] = {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0};
            struct Func {
                std::string type = "identity";
                std::vector<double> table;
                double slope = 1, intercept = 0, amplitude = 1, exponent = 1, off = 0;
            } funcs[4]; // R, G, B, A
            if (type == "feColorMatrix") {
                const std::string* t = p.attribute("type");
                const std::string kind = t ? std::string(trimView(*t)) : "matrix";
                const std::string* vals = p.attribute("values");
                std::vector<double> v = vals ? numbers(*vals) : std::vector<double>{};
                if (kind == "matrix" && v.size() == 20) {
                    std::copy(v.begin(), v.end(), m);
                } else if (kind == "saturate") {
                    const double s = v.empty() ? 1 : v[0];
                    const double r[20] = {0.213 + 0.787 * s, 0.715 - 0.715 * s, 0.072 - 0.072 * s, 0, 0,
                                          0.213 - 0.213 * s, 0.715 + 0.285 * s, 0.072 - 0.072 * s, 0, 0,
                                          0.213 - 0.213 * s, 0.715 - 0.715 * s, 0.072 + 0.928 * s, 0, 0,
                                          0, 0, 0, 1, 0};
                    std::copy(r, r + 20, m);
                } else if (kind == "hueRotate") {
                    const double a = (v.empty() ? 0 : v[0]) * std::numbers::pi / 180, c = std::cos(a), s = std::sin(a);
                    const double r[20] = {0.213 + c * 0.787 - s * 0.213, 0.715 - c * 0.715 - s * 0.715, 0.072 - c * 0.072 + s * 0.928, 0, 0,
                                          0.213 - c * 0.213 + s * 0.143, 0.715 + c * 0.285 + s * 0.140, 0.072 - c * 0.072 - s * 0.283, 0, 0,
                                          0.213 - c * 0.213 - s * 0.787, 0.715 - c * 0.715 + s * 0.715, 0.072 + c * 0.928 + s * 0.072, 0, 0,
                                          0, 0, 0, 1, 0};
                    std::copy(r, r + 20, m);
                } else if (kind == "luminanceToAlpha") {
                    const double r[20] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.2125, 0.7154, 0.0721, 0, 0};
                    std::copy(r, r + 20, m);
                }
            } else {
                for (const auto& f : p.children) {
                    const std::string_view fn = localName(f->name);
                    const int idx = fn == "feFuncR" ? 0 : fn == "feFuncG" ? 1 : fn == "feFuncB" ? 2 : fn == "feFuncA" ? 3 : -1;
                    if (idx < 0)
                        continue;
                    Func& fu = funcs[idx];
                    if (const std::string* t = f->attribute("type"))
                        fu.type = std::string(trimView(*t));
                    if (const std::string* tv = f->attribute("tableValues"))
                        fu.table = numbers(*tv);
                    fu.slope = attrNumber(*f, "slope", 1);
                    fu.intercept = attrNumber(*f, "intercept", 0);
                    fu.amplitude = attrNumber(*f, "amplitude", 1);
                    fu.exponent = attrNumber(*f, "exponent", 1);
                    fu.off = attrNumber(*f, "offset", 0);
                }
            }
            auto apply = [](const Func& f, double c) {
                if (f.type == "table" && !f.table.empty()) {
                    const std::size_t n = f.table.size() - 1;
                    if (n == 0)
                        return f.table[0];
                    const double pos = c * static_cast<double>(n);
                    const std::size_t k = std::min(static_cast<std::size_t>(pos), n - 1);
                    return f.table[k] + (pos - static_cast<double>(k)) * (f.table[k + 1] - f.table[k]);
                }
                if (f.type == "discrete" && !f.table.empty()) {
                    const std::size_t n = f.table.size();
                    return f.table[std::min(static_cast<std::size_t>(c * static_cast<double>(n)), n - 1)];
                }
                if (f.type == "linear")
                    return f.slope * c + f.intercept;
                if (f.type == "gamma")
                    return f.amplitude * std::pow(c, f.exponent) + f.off;
                return c;
            };
            for (int y = 0; y < h; ++y) {
                std::uint8_t* q = out.scanLine(y);
                for (int x = 0; x < w * 4; x += 4) {
                    const std::uint8_t a8 = q[x + 3];
                    // straight color, R G B A in 0..1
                    const double in[4] = {unpremultiply(q[x + 2], a8) / 255.0, unpremultiply(q[x + 1], a8) / 255.0,
                                          unpremultiply(q[x], a8) / 255.0, a8 / 255.0};
                    double res[4];
                    if (type == "feColorMatrix") {
                        for (int r = 0; r < 4; ++r)
                            res[r] = m[r * 5] * in[0] + m[r * 5 + 1] * in[1] + m[r * 5 + 2] * in[2] + m[r * 5 + 3] * in[3] + m[r * 5 + 4];
                    } else {
                        for (int r = 0; r < 4; ++r)
                            res[r] = apply(funcs[r], in[r]);
                    }
                    for (double& v : res)
                        v = std::clamp(v, 0.0, 1.0);
                    const auto a = static_cast<std::uint8_t>(std::lround(res[3] * 255));
                    storePremultiplied(q + x, static_cast<std::uint8_t>(std::lround(res[0] * 255)), static_cast<std::uint8_t>(std::lround(res[1] * 255)),
                                       static_cast<std::uint8_t>(std::lround(res[2] * 255)), a);
                }
            }
        } else if (type == "feMorphology") {
            out = input("in");
            const std::string* rs = p.attribute("radius");
            std::vector<double> r = rs ? numbers(*rs) : std::vector<double>{0.0};
            if (r.empty())
                r = {0.0};
            const int rx = static_cast<int>(std::lround(r[0] * st.sx * st.bw)), ry = static_cast<int>(std::lround((r.size() > 1 ? r[1] : r[0]) * st.sy * st.bh));
            if (rx > 0 && ry > 0) { // (zero or negative: the input unchanged)
                const std::string* op = p.attribute("operator");
                out = morphology(out, std::min(rx, 512), std::min(ry, 512), op && trimView(*op) == "dilate");
            }
        } else if (type == "feTurbulence") {
            out = Image(w, h);
            const std::string* bf = p.attribute("baseFrequency");
            std::vector<double> f = bf ? numbers(*bf) : std::vector<double>{0.0};
            if (f.empty())
                f = {0.0};
            const double fx = f[0], fy = f.size() > 1 ? f[1] : f[0];
            const int octaves = static_cast<int>(attrNumber(p, "numOctaves", 1));
            const std::string* tt = p.attribute("type");
            const bool fractal = tt && trimView(*tt) == "fractalNoise";
            const std::string* sts = p.attribute("stitchTiles");
            // (the stitch tile is the primitive subregion in user space, as the spec says; librsvg
            // passes each pixel's offset in the region instead and so differs from it)
            const bool stitch = sts && trimView(*sts) == "stitch";
            if (fx >= 0 && fy >= 0) {
                const Turbulence noise(static_cast<long>(std::trunc(attrNumber(p, "seed", 0))));
                const Affine inv = ctx.ctm.inverse();
                for (int y = region.y; y < region.bottom(); ++y)
                    for (int x = region.x; x < region.right(); ++x) {
                        const PointF u = inv.map({static_cast<double>(x), static_cast<double>(y)});
                        double c[4];
                        for (int ch = 0; ch < 4; ++ch) {
                            const double v = noise.turbulence(ch, u.x, u.y, fx, fy, octaves, fractal, stitch, userRegion.x, userRegion.y,
                                                              userRegion.width, userRegion.height);
                            c[ch] = std::clamp(fractal ? (v * 255.0 + 255.0) / 2.0 : v * 255.0, 0.0, 255.0);
                        }
                        storePremultiplied(out.scanLine(y) + static_cast<std::size_t>(x) * 4u, static_cast<std::uint8_t>(std::lround(c[0])),
                                           static_cast<std::uint8_t>(std::lround(c[1])), static_cast<std::uint8_t>(std::lround(c[2])),
                                           static_cast<std::uint8_t>(std::lround(c[3])));
                    }
            }
        } else if (type == "feConvolveMatrix") {
            const Image in = input("in");
            out = in;
            const std::string* os = p.attribute("order");
            std::vector<double> ord = os ? numbers(*os) : std::vector<double>{3};
            const int ox = ord.empty() ? 3 : static_cast<int>(ord[0]), oy = ord.size() > 1 ? static_cast<int>(ord[1]) : ox;
            const std::string* km = p.attribute("kernelMatrix");
            const std::vector<double> k = km ? numbers(*km) : std::vector<double>{};
            if (ox > 0 && oy > 0 && ox <= 64 && oy <= 64 && k.size() == static_cast<std::size_t>(ox * oy)) {
                double sum = 0;
                for (double v : k)
                    sum += v;
                double divisor = attrNumber(p, "divisor", sum == 0 ? 1 : sum);
                if (divisor == 0)
                    divisor = 1;
                const double bias = attrNumber(p, "bias", 0);
                const int tx = static_cast<int>(attrNumber(p, "targetX", ox / 2)), ty = static_cast<int>(attrNumber(p, "targetY", oy / 2));
                const std::string* em = p.attribute("edgeMode");
                const std::string edge = em ? std::string(trimView(*em)) : "duplicate";
                const std::string* pa = p.attribute("preserveAlpha");
                const bool keepAlpha = pa && trimView(*pa) == "true";
                if (tx >= 0 && tx < ox && ty >= 0 && ty < oy) {
                    auto px = [&](int x, int y, double* v) { // the source pixel (premultiplied, or straight with keepAlpha) 0..1
                        if (edge == "wrap") {
                            x = ((x % w) + w) % w;
                            y = ((y % h) + h) % h;
                        } else if (edge == "none") {
                            if (x < 0 || y < 0 || x >= w || y >= h) {
                                v[0] = v[1] = v[2] = v[3] = 0;
                                return;
                            }
                        } else {
                            x = std::clamp(x, 0, w - 1);
                            y = std::clamp(y, 0, h - 1);
                        }
                        const std::uint8_t* q = in.scanLine(y) + static_cast<std::size_t>(x) * 4u;
                        for (int c = 0; c < 4; ++c)
                            v[c] = (keepAlpha && c < 3 ? unpremultiply(q[c], q[3]) : q[c]) / 255.0;
                    };
                    for (int y = region.y; y < region.bottom(); ++y)
                        for (int x = region.x; x < region.right(); ++x) {
                            double acc[4] = {};
                            for (int i = 0; i < oy; ++i)
                                for (int j = 0; j < ox; ++j) {
                                    double v[4];
                                    px(x - tx + j, y - ty + i, v);
                                    const double kv = k[static_cast<std::size_t>((oy - 1 - i) * ox + (ox - 1 - j))];
                                    for (int c = 0; c < 4; ++c)
                                        acc[c] += v[c] * kv;
                                }
                            std::uint8_t* o = out.scanLine(y) + static_cast<std::size_t>(x) * 4u;
                            const double alphaHere = keepAlpha ? in.scanLine(y)[x * 4 + 3] / 255.0 : 0.0;
                            double res[4];
                            for (int c = 0; c < 4; ++c)
                                res[c] = acc[c] / divisor + bias;
                            if (keepAlpha) {
                                res[3] = alphaHere;
                                for (int c = 0; c < 3; ++c)
                                    res[c] = std::clamp(res[c], 0.0, 1.0) * alphaHere;
                            } else {
                                res[3] = std::clamp(res[3], 0.0, 1.0);
                                for (int c = 0; c < 3; ++c)
                                    res[c] = std::clamp(res[c], 0.0, res[3]);
                            }
                            for (int c = 0; c < 4; ++c)
                                o[c] = static_cast<std::uint8_t>(std::lround(std::clamp(res[c], 0.0, 1.0) * 255.0));
                        }
                }
            }
        } else if (type == "feDisplacementMap") {
            // color-interpolation-filters applies to in2 only: the pixels of in move unchanged
            const Image in = rawInput("in", outLinear), map = input("in2");
            out = Image(w, h);
            const double scale = attrNumber(p, "scale", 0);
            auto channel = [&](const char* name) {
                const std::string* c = p.attribute(name);
                const std::string_view v = c ? trimView(*c) : std::string_view("A");
                return v == "R" ? 2 : v == "G" ? 1 : v == "B" ? 0 : 3; // (BGRA)
            };
            const int xc = channel("xChannelSelector"), yc = channel("yChannelSelector");
            for (int y = region.y; y < region.bottom(); ++y)
                for (int x = region.x; x < region.right(); ++x) {
                    const std::uint8_t* m = map.scanLine(y) + static_cast<std::size_t>(x) * 4u;
                    auto straight = [&](int c) { return (c == 3 ? m[3] : unpremultiply(m[c], m[3])) / 255.0; };
                    // the displaced position, sampled bilinearly (premultiplied; outside: transparent)
                    const double fx = x + scale * st.sx * st.bw * (straight(xc) - 0.5), fy = y + scale * st.sy * st.bh * (straight(yc) - 0.5);
                    const double bx = std::floor(fx), by = std::floor(fy), ax = fx - bx, ay = fy - by;
                    double acc[4] = {};
                    for (int k = 0; k < 4; ++k) {
                        const int sx = static_cast<int>(bx) + (k & 1), sy = static_cast<int>(by) + (k >> 1);
                        if (sx < 0 || sy < 0 || sx >= w || sy >= h)
                            continue;
                        const double wgt = ((k & 1) ? ax : 1 - ax) * ((k >> 1) ? ay : 1 - ay);
                        const std::uint8_t* q = in.scanLine(sy) + static_cast<std::size_t>(sx) * 4u;
                        for (int c = 0; c < 4; ++c)
                            acc[c] += q[c] * wgt;
                    }
                    std::uint8_t* o = out.scanLine(y) + static_cast<std::size_t>(x) * 4u;
                    for (int c = 0; c < 4; ++c)
                        o[c] = static_cast<std::uint8_t>(std::lround(std::clamp(acc[c], 0.0, 255.0)));
                }
        } else if (type == "feTile") {
            const Image in = input("in");
            const Rect r = regionOf(p.attribute("in"));
            out = Image(w, h);
            if (!r.isEmpty())
                for (int y = region.y; y < region.bottom(); ++y)
                    for (int x = region.x; x < region.right(); ++x) {
                        const int sx = r.x + (((x - r.x) % r.width) + r.width) % r.width, sy = r.y + (((y - r.y) % r.height) + r.height) % r.height;
                        std::memcpy(out.scanLine(y) + static_cast<std::size_t>(x) * 4u, in.scanLine(sy) + static_cast<std::size_t>(sx) * 4u, 4);
                    }
        } else if (type == "feImage") {
            out = ctx.image ? ctx.image(p, userRegion) : Image();
            if (out.width() != w || out.height() != h)
                out = Image(w, h);
            if (linear) // (the picture is sRGB)
                convert(out, luts().toLinear);
        } else if (type == "feDiffuseLighting" || type == "feSpecularLighting") {
            const Image in = input("in");
            out = Image(w, h);
            const bool specular = type == "feSpecularLighting";
            const double surfaceScale = attrNumber(p, "surfaceScale", 1);
            const double kd = attrNumber(p, "diffuseConstant", 1), ks = attrNumber(p, "specularConstant", 1);
            const double expo = std::clamp(attrNumber(p, "specularExponent", 1), 1.0, 128.0);
            const auto lc = colorProp("lighting-color", "lighting-opacity", Color::fromRgb(255, 255, 255));
            const double lr = lc[2] / 255.0, lg = lc[1] / 255.0, lb = lc[0] / 255.0;
            const Node* light = nullptr;
            for (const auto& c : p.children) {
                const std::string_view n = localName(c->name);
                if (n == "feDistantLight" || n == "fePointLight" || n == "feSpotLight") {
                    light = c.get();
                    break;
                }
            }
            if (light) {
                const std::string_view kind = localName(light->name);
                const double pi = std::numbers::pi;
                // light position / target in buffer pixels (z by the mean scale)
                auto pos = [&](const char* xn, const char* yn, const char* zn) {
                    const PointF q = ctx.ctm.map({userX(attrNumber(*light, xn, 0)), userY(attrNumber(*light, yn, 0))});
                    const double zs = bboxUnits && ctx.bbox ? std::sqrt((ctx.bbox->width * ctx.bbox->width + ctx.bbox->height * ctx.bbox->height) / 2) : 1.0;
                    return std::array<double, 3>{q.x, q.y, attrNumber(*light, zn, 0) * zs * ctx.meanScale};
                };
                const auto lp = pos("x", "y", "z"), at = pos("pointsAtX", "pointsAtY", "pointsAtZ");
                const double az = attrNumber(*light, "azimuth", 0) * pi / 180, el = attrNumber(*light, "elevation", 0) * pi / 180;
                const double spotExp = attrNumber(*light, "specularExponent", 1);
                const std::string* lca = light->attribute("limitingConeAngle");
                const double cone = lca ? std::cos(std::abs(attrNumber(*light, "limitingConeAngle", 90)) * pi / 180) : -2.0;
                double S[3] = {at[0] - lp[0], at[1] - lp[1], at[2] - lp[2]};
                const double sl = std::sqrt(S[0] * S[0] + S[1] * S[1] + S[2] * S[2]);
                if (sl > 0)
                    for (double& v : S)
                        v /= sl;
                auto alphaAt = [&](int x, int y) { return in.scanLine(y)[x * 4 + 3] / 255.0; };
                for (int y = region.y; y < region.bottom(); ++y)
                    for (int x = region.x; x < region.right(); ++x) {
                        // the surface normal (Sobel on alpha; at the edges the available neighbors, as the spec's kernels)
                        double gx = 0, gy = 0, wx = 0, wy = 0;
                        for (int d = -1; d <= 1; ++d) {
                            const int yy = y + d, xx = x + d;
                            const double wgt = d == 0 ? 2.0 : 1.0;
                            if (yy >= 0 && yy < h) {
                                const int l = std::max(0, x - 1), r = std::min(w - 1, x + 1);
                                if (r > l) {
                                    gx += wgt * (alphaAt(r, yy) - alphaAt(l, yy)) / (r - l);
                                    wx += wgt;
                                }
                            }
                            if (xx >= 0 && xx < w) {
                                const int t = std::max(0, y - 1), b = std::min(h - 1, y + 1);
                                if (b > t) {
                                    gy += wgt * (alphaAt(xx, b) - alphaAt(xx, t)) / (b - t);
                                    wy += wgt;
                                }
                            }
                        }
                        // (the spec's interior, edge and corner kernels all give -surfaceScale * 2 * the mean slope)
                        const double nx = wx > 0 ? -surfaceScale * 2.0 * gx / wx : 0.0;
                        const double ny = wy > 0 ? -surfaceScale * 2.0 * gy / wy : 0.0;
                        const double nl = std::sqrt(nx * nx + ny * ny + 1.0);
                        const double N[3] = {nx / nl, ny / nl, 1.0 / nl};
                        double L[3];
                        double cr = lr, cg = lg, cb = lb;
                        if (kind == "feDistantLight") {
                            L[0] = std::cos(az) * std::cos(el);
                            L[1] = std::sin(az) * std::cos(el);
                            L[2] = std::sin(el);
                        } else {
                            const double z = surfaceScale * alphaAt(x, y);
                            L[0] = lp[0] - x;
                            L[1] = lp[1] - y;
                            L[2] = lp[2] - z;
                            const double ll = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
                            if (ll > 0)
                                for (double& v : L)
                                    v /= ll;
                            if (kind == "feSpotLight") {
                                const double minusLS = -(L[0] * S[0] + L[1] * S[1] + L[2] * S[2]);
                                const double f = minusLS < cone || minusLS <= 0 ? 0.0 : std::pow(minusLS, spotExp);
                                cr *= f;
                                cg *= f;
                                cb *= f;
                            }
                        }
                        double r, g, b, a;
                        if (!specular) {
                            const double nDotL = std::max(0.0, N[0] * L[0] + N[1] * L[1] + N[2] * L[2]);
                            r = kd * nDotL * cr;
                            g = kd * nDotL * cg;
                            b = kd * nDotL * cb;
                            a = 1.0;
                        } else {
                            double H[3] = {L[0], L[1], L[2] + 1.0};
                            const double hl = std::sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
                            double nDotH = 0;
                            if (hl > 0)
                                nDotH = std::max(0.0, (N[0] * H[0] + N[1] * H[1] + N[2] * H[2]) / hl);
                            const double f = ks * std::pow(nDotH, expo);
                            r = f * cr;
                            g = f * cg;
                            b = f * cb;
                            a = std::max({r, g, b});
                        }
                        a = std::clamp(a, 0.0, 1.0);
                        std::uint8_t* o = out.scanLine(y) + static_cast<std::size_t>(x) * 4u;
                        const auto c8 = [](double v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0)); };
                        if (specular) { // (the result is premultiplied by construction: color <= alpha)
                            o[0] = std::min(c8(b), c8(a));
                            o[1] = std::min(c8(g), c8(a));
                            o[2] = std::min(c8(r), c8(a));
                            o[3] = c8(a);
                        } else {
                            storePremultiplied(o, c8(r), c8(g), c8(b), 255);
                        }
                    }
            }
        } else {
            out = input("in"); // unknown primitives: pass-through
        }
        // outside its subregion a result is transparent
        if (region != full)
            for (int y = 0; y < h; ++y) {
                std::uint8_t* q = out.scanLine(y);
                for (int x = 0; x < w; ++x)
                    if (y < region.y || y >= region.bottom() || x < region.x || x >= region.right())
                        std::memset(q + static_cast<std::size_t>(x) * 4u, 0, 4);
            }
        last = {std::move(out), outLinear, region};
        first = false;
        if (const std::string* res = p.attribute("result"); res && !res->empty())
            named[*res] = last;
    }
    if (last.linear)
        convert(last.img, luts().toSrgb);
    return std::move(last.img);
}

} // namespace lmb::detail::svg
