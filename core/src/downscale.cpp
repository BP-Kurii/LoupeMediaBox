// Below 100 %: the visible part of an image layer at exactly the zoom factor (zoom.downscaleFilter).
// - trilinear: bilinear in the two mipmap levels around the factor, blended by where the
//   factor lies between them (no jump when zooming over a level)
// - Lanczos-3: separable, from the mipmap level just above the factor (ratio 0.5 .. 1)
// Premultiplied BGRA in and out; the results are clamped (Lanczos rings slightly).
#include "downscale.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "render_pool.h"

namespace lmb::detail {

namespace {

constexpr std::size_t sz(int v) { return static_cast<std::size_t>(v); }

// bilinear at level pixel coordinates (x, y) (pixel centers at .5), clamped to the edges
void bilinear(const Image& img, double x, double y, float out[4]) {
    const int w = img.width(), h = img.height();
    x = std::clamp(x - 0.5, 0.0, static_cast<double>(w - 1));
    y = std::clamp(y - 0.5, 0.0, static_cast<double>(h - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float fx = static_cast<float>(x - x0), fy = static_cast<float>(y - y0);
    const std::uint8_t* a = img.scanLine(y0) + sz(x0) * 4u;
    const std::uint8_t* b = img.scanLine(y0) + sz(x1) * 4u;
    const std::uint8_t* c = img.scanLine(y1) + sz(x0) * 4u;
    const std::uint8_t* d = img.scanLine(y1) + sz(x1) * 4u;
    for (int k = 0; k < 4; ++k) {
        const float top = a[k] + (b[k] - a[k]) * fx, bottom = c[k] + (d[k] - c[k]) * fx;
        out[k] = top + (bottom - top) * fy;
    }
}

void store(std::uint8_t* p, const float v[4]) {
    const float alpha = std::clamp(v[3], 0.0f, 255.0f);
    p[3] = static_cast<std::uint8_t>(alpha + 0.5f);
    for (int k = 0; k < 3; ++k) // premultiplied: a color never exceeds its alpha
        p[k] = static_cast<std::uint8_t>(std::clamp(v[k], 0.0f, static_cast<float>(p[3])) + 0.5f);
}

double lanczos3(double x) {
    x = std::abs(x);
    if (x < 1e-9)
        return 1.0;
    if (x >= 3.0)
        return 0.0;
    const double pi = 3.14159265358979323846;
    return 3.0 * std::sin(pi * x) * std::sin(pi * x / 3.0) / (pi * pi * x * x);
}

// The taps of one output position: source indices and normalized weights.
struct Taps {
    int first = 0;
    std::vector<float> w;
};

std::vector<Taps> taps(int count, double origin, double factor, double scale, double ratio, int srcSize) {
    std::vector<Taps> out(sz(count));
    const double support = 3.0 / ratio;
    for (int i = 0; i < count; ++i) {
        const double center = (origin + (i + 0.5) / factor) * scale - 0.5; // in source pixel indices
        const int a = static_cast<int>(std::floor(center - support)) + 1, b = static_cast<int>(std::ceil(center + support)) - 1;
        Taps& t = out[sz(i)];
        t.first = a;
        double sum = 0.0;
        for (int k = a; k <= b; ++k) {
            const double w = lanczos3((k - center) * ratio);
            t.w.push_back(static_cast<float>(w));
            sum += w;
        }
        for (float& w : t.w)
            w = static_cast<float>(w / (sum != 0.0 ? sum : 1.0));
        (void)srcSize;
    }
    return out;
}

} // namespace

void downscaleTrilinear(const Image& fine, double fineScale, const Image& coarse, double coarseScale, double t, double factor, double ox,
                        double oy, int w, int h, Image& dst) {
    if (fine.isNull() || w <= 0 || h <= 0) {
        dst = Image();
        return;
    }
    if (dst.width() != w || dst.height() != h)
        dst = Image(w, h);
    const bool blend = t > 0.0 && !coarse.isNull();
    const auto ft = static_cast<float>(t);
    parallelRows(h, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * (blend ? 2u : 1u), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* row = dst.scanLine(y);
            const double v = oy + (y + 0.5) / factor;
            for (int x = 0; x < w; ++x) {
                const double u = ox + (x + 0.5) / factor;
                float a[4], b[4];
                bilinear(fine, u * fineScale, v * fineScale, a);
                if (blend) {
                    bilinear(coarse, u * coarseScale, v * coarseScale, b);
                    for (int k = 0; k < 4; ++k)
                        a[k] += (b[k] - a[k]) * ft;
                }
                store(row + sz(x) * 4u, a);
            }
        }
    });
}

void downscaleLanczos(const Image& src, double scale, double factor, double ox, double oy, int w, int h, Image& dst) {
    if (src.isNull() || w <= 0 || h <= 0) {
        dst = Image();
        return;
    }
    if (dst.width() != w || dst.height() != h)
        dst = Image(w, h);
    const double ratio = std::clamp(factor / scale, 1e-3, 1.0);
    const std::vector<Taps> tx = taps(w, ox, factor, scale, ratio, src.width());
    const std::vector<Taps> ty = taps(h, oy, factor, scale, ratio, src.height());
    // the source rows the vertical taps need
    int r0 = ty.front().first, r1 = ty.back().first + static_cast<int>(ty.back().w.size()) - 1;
    const int rows = r1 - r0 + 1;
    std::vector<float> horiz(sz(rows) * sz(w) * 4u); // horizontal pass, per needed source row (clamped)
    parallelRows(rows, sz(rows) * sz(w) * tx.front().w.size(), [&](int a, int b) {
        for (int r = a; r < b; ++r) {
            const std::uint8_t* s = src.scanLine(std::clamp(r0 + r, 0, src.height() - 1));
            float* out = &horiz[sz(r) * sz(w) * 4u];
            for (int x = 0; x < w; ++x) {
                const Taps& t = tx[sz(x)];
                float acc[4] = {0, 0, 0, 0};
                for (std::size_t k = 0; k < t.w.size(); ++k) {
                    const std::uint8_t* p = s + sz(std::clamp(t.first + static_cast<int>(k), 0, src.width() - 1)) * 4u;
                    for (int c = 0; c < 4; ++c)
                        acc[c] += t.w[k] * p[c];
                }
                std::copy_n(acc, 4, out + sz(x) * 4u);
            }
        }
    });
    parallelRows(h, sz(h) * sz(w) * ty.front().w.size(), [&](int a, int b) {
        for (int y = a; y < b; ++y) {
            const Taps& t = ty[sz(y)];
            std::uint8_t* row = dst.scanLine(y);
            for (int x = 0; x < w; ++x) {
                float acc[4] = {0, 0, 0, 0};
                for (std::size_t k = 0; k < t.w.size(); ++k) {
                    const float* p = &horiz[(sz(t.first + static_cast<int>(k) - r0) * sz(w) + sz(x)) * 4u];
                    for (int c = 0; c < 4; ++c)
                        acc[c] += t.w[k] * p[c];
                }
                store(row + sz(x) * 4u, acc);
            }
        }
    });
}

} // namespace lmb::detail
