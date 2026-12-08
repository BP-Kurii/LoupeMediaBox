// Richardson-Lucy on the luma: u <- u * K(f / K(u)), K symmetric (a line
// along the local motion, or a Gaussian), so K^T = K. The ratio is clamped
// per iteration to keep noise from blowing up; the iteration count follows the
// strength. Only the luma change goes back into the pixel (no color fringes).

#include "media/deblur.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "media/background.h"

namespace lmb::detail {

namespace {

struct Plane {
    int w = 0, h = 0;
    std::vector<float> p;
    float at(int x, int y) const { return p[static_cast<std::size_t>(std::clamp(y, 0, h - 1)) * static_cast<std::size_t>(w) + static_cast<std::size_t>(std::clamp(x, 0, w - 1))]; }
    float* row(int y) { return p.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w); }
    const float* row(int y) const { return p.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w); }
};

float bilinear(const Plane& pl, float x, float y) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const float ax = x - fx, ay = y - fy;
    const float a = pl.at(x0, y0), b = pl.at(x0 + 1, y0), c = pl.at(x0, y0 + 1), d = pl.at(x0 + 1, y0 + 1);
    return (a + (b - a) * ax) * (1 - ay) + (c + (d - c) * ax) * ay;
}

// The blur along the motion: per pixel the field's motion (bilinear between tile
// centers) x shutter, sampled every pixel along the line.
class LineBlur {
public:
    LineBlur(const MotionField& f, double shutter, int w, int h) : f_(f), shutter_(static_cast<float>(shutter)), w_(w), h_(h) {}

    void blur(const Plane& in, Plane& out) const {
        parallelFor(h_, [&](int y) {
            float* o = out.row(y);
            for (int x = 0; x < w_; ++x) {
                float vx, vy;
                motionAt(x, y, vx, vy);
                const float len = std::min(40.0f, std::hypot(vx, vy));
                if (len < 1.0f) {
                    o[x] = in.row(y)[x];
                    continue;
                }
                const int n = static_cast<int>(std::ceil(len)) + 1;
                const float dx = vx / len, dy = vy / len;
                float sum = 0;
                for (int j = 0; j < n; ++j) {
                    const float t = (static_cast<float>(j) / static_cast<float>(n - 1) - 0.5f) * len;
                    sum += bilinear(in, static_cast<float>(x) + t * dx, static_cast<float>(y) + t * dy);
                }
                o[x] = sum / static_cast<float>(n);
            }
        });
    }

private:
    void motionAt(int x, int y, float& vx, float& vy) const {
        const float t = static_cast<float>(f_.tile);
        const float fx = std::clamp((static_cast<float>(x) - t / 2 + 0.5f) / t, 0.0f, static_cast<float>(f_.tilesX - 1));
        const float fy = std::clamp((static_cast<float>(y) - t / 2 + 0.5f) / t, 0.0f, static_cast<float>(f_.tilesY - 1));
        const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
        const int x1 = std::min(x0 + 1, f_.tilesX - 1), y1 = std::min(y0 + 1, f_.tilesY - 1);
        const float ax = fx - static_cast<float>(x0), ay = fy - static_cast<float>(y0);
        auto mix = [&](const std::vector<float>& v) {
            auto at = [&](int tx, int ty) {
                const std::size_t i = static_cast<std::size_t>(ty) * static_cast<std::size_t>(f_.tilesX) + static_cast<std::size_t>(tx);
                return v[i] * f_.confidence[i]; // unsure tiles: less motion
            };
            const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * ax;
            const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * ax;
            return top + (bottom - top) * ay;
        };
        vx = mix(f_.vx) * shutter_;
        vy = mix(f_.vy) * shutter_;
    }

    const MotionField& f_;
    float shutter_;
    int w_, h_;
};

class GaussBlur {
public:
    explicit GaussBlur(double sigma) {
        const int r = std::max(1, static_cast<int>(std::ceil(3.0 * sigma)));
        k_.resize(static_cast<std::size_t>(2 * r + 1));
        double sum = 0;
        for (int i = -r; i <= r; ++i)
            sum += k_[static_cast<std::size_t>(i + r)] = static_cast<float>(std::exp(-0.5 * i * i / (sigma * sigma)));
        for (float& v : k_)
            v = static_cast<float>(v / sum);
        r_ = r;
    }

    void blur(const Plane& in, Plane& out) const {
        Plane tmp = in;
        parallelFor(in.h, [&](int y) {
            float* o = tmp.row(y);
            for (int x = 0; x < in.w; ++x) {
                float s = 0;
                for (int i = -r_; i <= r_; ++i)
                    s += k_[static_cast<std::size_t>(i + r_)] * in.at(x + i, y);
                o[x] = s;
            }
        });
        parallelFor(in.h, [&](int y) {
            float* o = out.row(y);
            for (int x = 0; x < in.w; ++x) {
                float s = 0;
                for (int i = -r_; i <= r_; ++i)
                    s += k_[static_cast<std::size_t>(i + r_)] * tmp.at(x, y + i);
                o[x] = s;
            }
        });
    }

private:
    std::vector<float> k_;
    int r_ = 1;
};

template <class Blur>
bool richardsonLucy(const Plane& f, Plane& u, const Blur& k, int iterations, const std::atomic<bool>& stop) {
    Plane c = f, r = f;
    for (int it = 0; it < iterations; ++it) {
        if (stop)
            return false;
        k.blur(u, c);
        for (std::size_t i = 0; i < c.p.size(); ++i) // the ratio (clamped: noise must not explode)
            c.p[i] = std::clamp((f.p[i] + 0.5f) / (c.p[i] + 0.5f), 0.7f, 1.4f);
        k.blur(c, r);
        for (std::size_t i = 0; i < u.p.size(); ++i)
            u.p[i] = std::clamp(u.p[i] * r.p[i], 0.0f, 255.0f);
    }
    return true;
}

int iterationsFor(double strength) { return static_cast<int>(std::lround(3.0 + 22.0 * std::clamp(strength, 0.0, 1.0))); }

} // namespace

bool deblurStill(Image& img, const MotionField* field, const DeblurSettings& s, const std::atomic<bool>& stop) {
    if (img.isNull() || !s.active())
        return true;
    const int w = img.width(), h = img.height();
    Plane f;
    f.w = w;
    f.h = h;
    f.p.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* p = img.scanLine(y);
        float* o = f.row(y);
        for (int x = 0; x < w; ++x, p += 4)
            o[x] = (29.0f * p[0] + 150.0f * p[1] + 77.0f * p[2]) / 256.0f;
    }
    Plane u = f;
    if (s.motion > 0 && field && !field->empty()) {
        if (!richardsonLucy(f, u, LineBlur(*field, s.shutter, w, h), iterationsFor(s.motion), stop))
            return false;
    }
    if (s.spatial > 0) {
        const Plane g = u; // the spatial pass deblurs the motion pass's result
        if (!richardsonLucy(g, u, GaussBlur(std::clamp(s.radius, 0.3, 10.0)), iterationsFor(s.spatial), stop))
            return false;
    }
    parallelFor(h, [&](int y) { // the luma change into every channel (premultiplied: within 0 .. alpha)
        std::uint8_t* p = img.scanLine(y);
        const float* a = u.row(y);
        const float* b = f.row(y);
        for (int x = 0; x < w; ++x, p += 4) {
            const int delta = static_cast<int>(std::lround(a[x] - b[x]));
            const int alpha = p[3];
            for (int c = 0; c < 3; ++c)
                p[c] = static_cast<std::uint8_t>(std::clamp(p[c] + delta, 0, alpha)); // (the luma is premultiplied too)
        }
    });
    return true;
}

} // namespace lmb::detail
