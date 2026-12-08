// The enhanced still frame: neighboring frames aligned to the shown one (motion per tile)
// and merged, which lowers noise and compression artifacts while paused.

#include "media/still_enhance.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <thread>

#include "image_access.h"
#include "media/background.h"

namespace lmb::detail {

namespace {

constexpr int kTile = 16;        // motion tile at full resolution
constexpr int kCoarseRange = 4;  // search radius on the coarsest level (x 2^levels at full resolution)
constexpr int kMaxLevels = 3;    // pyramid levels below full resolution (+-32 px of motion)

struct Plane {
    int w = 0, h = 0;
    std::vector<std::uint8_t> p;
    std::uint8_t at(int x, int y) const {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        return p[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
    }
};

Plane luma(const Image& img) {
    Plane l;
    l.w = img.width();
    l.h = img.height();
    l.p.resize(static_cast<std::size_t>(l.w) * static_cast<std::size_t>(l.h));
    for (int y = 0; y < l.h; ++y) {
        const std::uint8_t* s = img.scanLine(y);
        std::uint8_t* d = &l.p[static_cast<std::size_t>(y) * static_cast<std::size_t>(l.w)];
        for (int x = 0; x < l.w; ++x, s += 4)
            d[x] = static_cast<std::uint8_t>((29u * s[0] + 150u * s[1] + 77u * s[2]) >> 8);
    }
    return l;
}

Plane half(const Plane& s) {
    Plane h;
    h.w = (s.w + 1) / 2;
    h.h = (s.h + 1) / 2;
    h.p.resize(static_cast<std::size_t>(h.w) * static_cast<std::size_t>(h.h));
    for (int y = 0; y < h.h; ++y)
        for (int x = 0; x < h.w; ++x)
            h.p[static_cast<std::size_t>(y) * static_cast<std::size_t>(h.w) + static_cast<std::size_t>(x)] = static_cast<std::uint8_t>(
                (s.at(2 * x, 2 * y) + s.at(2 * x + 1, 2 * y) + s.at(2 * x, 2 * y + 1) + s.at(2 * x + 1, 2 * y + 1) + 2) / 4);
    return h;
}

std::vector<Plane> pyramid(const Image& img, int levels) {
    std::vector<Plane> pyr;
    pyr.push_back(luma(img));
    for (int l = 0; l < levels; ++l)
        pyr.push_back(half(pyr.back()));
    return pyr;
}

// Sum of absolute differences of the window [x0, x1) x [y0, y1) of r and n moved by (dx, dy).
long sad(const Plane& r, const Plane& n, int x0, int y0, int x1, int y1, int dx, int dy) {
    long s = 0;
    const bool inside = x0 + dx >= 0 && y0 + dy >= 0 && x1 + dx <= n.w && y1 + dy <= n.h && x0 >= 0 && y0 >= 0 && x1 <= r.w && y1 <= r.h;
    if (inside) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* a = &r.p[static_cast<std::size_t>(y) * static_cast<std::size_t>(r.w)];
            const std::uint8_t* b = &n.p[static_cast<std::size_t>(y + dy) * static_cast<std::size_t>(n.w) + static_cast<std::size_t>(dx)];
            for (int x = x0; x < x1; ++x)
                s += std::abs(static_cast<int>(a[x]) - static_cast<int>(b[x]));
        }
        return s;
    }
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            s += std::abs(static_cast<int>(r.at(x, y)) - static_cast<int>(n.at(x + dx, y + dy)));
    return s;
}

// Noise of a single picture (Immerkaer 1996: a Laplacian-difference mask, mean
// absolute response). Texture raises it, so it is an upper bound for the noise.
double pictureNoise(const Plane& p) {
    if (p.w < 3 || p.h < 3)
        return 0.0;
    double sum = 0;
    for (int y = 1; y < p.h - 1; ++y) {
        const std::uint8_t* a = &p.p[static_cast<std::size_t>(y - 1) * static_cast<std::size_t>(p.w)];
        const std::uint8_t* b = a + p.w;
        const std::uint8_t* c = b + p.w;
        for (int x = 1; x < p.w - 1; ++x) {
            const int v = a[x - 1] - 2 * a[x] + a[x + 1] - 2 * b[x - 1] + 4 * b[x] - 2 * b[x + 1] + c[x - 1] - 2 * c[x] + c[x + 1];
            sum += std::abs(v);
        }
    }
    return std::sqrt(3.14159265358979 / 2.0) * sum / (6.0 * (p.w - 2) * (p.h - 2));
}

struct Motion {
    float x = 0, y = 0;
    float err = 0;    // mean absolute luma difference per pixel at the match
    float bias = 0;   // mean signed difference (a fade or cross-fade: noise averages out, this doesn't)
    float area = 1;   // pixels of the window
    float weight = 0; // 0..1, from err
};

// Tile-wise motion of `nb` relative to `ref` (where each reference tile is found in the neighbor).
void estimate(const std::vector<Plane>& ref, const std::vector<Plane>& nb, int tilesX, int tilesY, std::vector<Motion>& out,
              const std::atomic<bool>& stop) {
    const int levels = static_cast<int>(ref.size()) - 1;
    out.assign(static_cast<std::size_t>(tilesX) * static_cast<std::size_t>(tilesY), Motion{});
    parallelFor(tilesY, [&](int ty) {
        if (stop)
            return;
        for (int tx = 0; tx < tilesX; ++tx) {
            int vx = 0, vy = 0;
            long best = 0;
            for (int l = levels; l >= 0; --l) {
                const Plane& r = ref[static_cast<std::size_t>(l)];
                const Plane& n = nb[static_cast<std::size_t>(l)];
                // the tile's window on this level (at least 8 px, so coarse levels have enough texture)
                const double cx = (tx * kTile + kTile / 2.0) / (1 << l), cy = (ty * kTile + kTile / 2.0) / (1 << l);
                const int hs = std::max(kTile >> l, 8) / 2;
                const int x0 = std::max(0, static_cast<int>(cx) - hs), y0 = std::max(0, static_cast<int>(cy) - hs);
                const int x1 = std::min(r.w, static_cast<int>(cx) + hs), y1 = std::min(r.h, static_cast<int>(cy) + hs);
                if (x1 <= x0 || y1 <= y0)
                    continue;
                const int range = l == levels ? kCoarseRange : 1;
                if (l != levels) {
                    vx *= 2;
                    vy *= 2;
                }
                int bx = vx, by = vy;
                best = -1;
                for (int dy = -range; dy <= range; ++dy)
                    for (int dx = -range; dx <= range; ++dx) {
                        const long s = sad(r, n, x0, y0, x1, y1, vx + dx, vy + dy);
                        // ties: prefer the smaller motion (flat areas)
                        if (best < 0 || s < best || (s == best && std::abs(vx + dx) + std::abs(vy + dy) < std::abs(bx) + std::abs(by))) {
                            best = s;
                            bx = vx + dx;
                            by = vy + dy;
                        }
                    }
                vx = bx;
                vy = by;
                if (l == 0) {
                    // sub-pixel: a parabola through the neighbors of the minimum
                    Motion& m = out[static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx)];
                    const double s0 = static_cast<double>(best);
                    auto subpixel = [&](double sm, double sp) {
                        const double den = sm - 2 * s0 + sp;
                        return den > 0 ? std::clamp((sm - sp) / (2 * den), -0.5, 0.5) : 0.0;
                    };
                    const double fx = subpixel(static_cast<double>(sad(r, n, x0, y0, x1, y1, vx - 1, vy)),
                                               static_cast<double>(sad(r, n, x0, y0, x1, y1, vx + 1, vy)));
                    const double fy = subpixel(static_cast<double>(sad(r, n, x0, y0, x1, y1, vx, vy - 1)),
                                               static_cast<double>(sad(r, n, x0, y0, x1, y1, vx, vy + 1)));
                    m.x = static_cast<float>(vx + fx);
                    m.y = static_cast<float>(vy + fy);
                    m.err = static_cast<float>(s0 / ((x1 - x0) * (y1 - y0)));
                    long sum = 0;
                    for (int y = y0; y < y1; ++y)
                        for (int x = x0; x < x1; ++x)
                            sum += static_cast<int>(r.at(x, y)) - static_cast<int>(n.at(x + vx, y + vy));
                    m.area = static_cast<float>((x1 - x0) * (y1 - y0));
                    m.bias = static_cast<float>(static_cast<double>(sum) / m.area);
                }
            }
        }
    });
}

// Bilinear sample of the 4 channels at (x, y), clamped to the image.
inline void sample(const Image& img, float x, float y, float out[4]) {
    x = std::clamp(x, 0.0f, static_cast<float>(img.width() - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(img.height() - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, img.width() - 1), y1 = std::min(y0 + 1, img.height() - 1);
    const float ax = x - static_cast<float>(x0), ay = y - static_cast<float>(y0);
    const std::uint8_t* r0 = img.scanLine(y0);
    const std::uint8_t* r1 = img.scanLine(y1);
    for (int c = 0; c < 4; ++c) {
        const float top = r0[x0 * 4 + c] + (r0[x1 * 4 + c] - r0[x0 * 4 + c]) * ax;
        const float bottom = r1[x0 * 4 + c] + (r1[x1 * 4 + c] - r1[x0 * 4 + c]) * ax;
        out[c] = top + (bottom - top) * ay;
    }
}

} // namespace

namespace {
float lumaOf(const float c[4]) { return (29.0f * c[0] + 150.0f * c[1] + 77.0f * c[2]) / 256.0f; }

// The median of the motions of the tiles around (tx, ty) that matched well (its own match
// is useless when the tile is broken).
void surroundingMotion(const std::vector<Motion>& m, int tilesX, int tilesY, int tx, int ty, float& vx, float& vy) {
    std::vector<float> xs, ys;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int x = tx + dx, y = ty + dy;
            if ((dx == 0 && dy == 0) || x < 0 || y < 0 || x >= tilesX || y >= tilesY)
                continue;
            const Motion& t = m[static_cast<std::size_t>(y) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(x)];
            if (t.weight >= 0.5f) {
                xs.push_back(t.x);
                ys.push_back(t.y);
            }
        }
    vx = vy = 0.0f;
    if (xs.empty())
        return;
    std::nth_element(xs.begin(), xs.begin() + static_cast<std::ptrdiff_t>(xs.size() / 2), xs.end());
    std::nth_element(ys.begin(), ys.begin() + static_cast<std::ptrdiff_t>(ys.size() / 2), ys.end());
    vx = xs[xs.size() / 2];
    vy = ys[ys.size() / 2];
}
} // namespace

Image enhanceStill(const std::vector<const Image*>& frames, std::size_t center, const std::atomic<bool>& stop, StillEnhanceStats* stats,
                   const StillEnhanceOptions& options) {
    MotionField* field = options.field;
    if (center >= frames.size() || !frames[center] || frames[center]->isNull())
        return {};
    const Image& ref = *frames[center];
    const int w = ref.width(), h = ref.height();
    std::vector<const Image*> nbs;
    std::vector<int> offsets; // frames from the reference (time order)
    for (std::size_t i = 0; i < frames.size(); ++i)
        if (i != center && frames[i] && frames[i]->width() == w && frames[i]->height() == h) {
            nbs.push_back(frames[i]);
            offsets.push_back(static_cast<int>(i) - static_cast<int>(center));
        }
    if (nbs.empty() || w < 16 || h < 16)
        return {};

    int levels = 0;
    while (levels < kMaxLevels && std::min(w, h) >> (levels + 1) >= 24)
        ++levels;
    const int tilesX = (w + kTile - 1) / kTile, tilesY = (h + kTile - 1) / kTile;
    const std::vector<Plane> refPyr = pyramid(ref, levels);
    std::vector<std::vector<Motion>> motion(nbs.size());
    for (std::size_t i = 0; i < nbs.size(); ++i) {
        if (stop)
            return {};
        estimate(refPyr, pyramid(*nbs[i], levels), tilesX, tilesY, motion[i], stop);
    }
    if (stop)
        return {};
    // duplicates of the reference (repeated frames, e.g. a lower frame rate in the stream)
    // carry no new information and would make the noise look like zero: left out. A
    // duplicate matches everywhere: fewer than 1 % of the tiles differ (dark footage
    // decoded to 8 bits matches exactly in its black parts, but not in the lit ones)
    for (std::size_t i = nbs.size(); i-- > 0;) {
        std::size_t differing = 0;
        for (const Motion& t : motion[i])
            differing += t.err > 0.5f ? 1u : 0u;
        if (differing * 100 < motion[i].size()) {
            nbs.erase(nbs.begin() + static_cast<std::ptrdiff_t>(i));
            motion.erase(motion.begin() + static_cast<std::ptrdiff_t>(i));
            offsets.erase(offsets.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    if (nbs.empty())
        return {};

    // noise level: the good matches (a low percentile of all tile errors; a scene cut
    // or moving parts only add large errors). Mean |a - b| of two noisy samples = 1.128 sigma.
    std::vector<float> errs;
    for (const auto& m : motion)
        for (const Motion& t : m)
            errs.push_back(t.err);
    const auto k = errs.begin() + static_cast<std::ptrdiff_t>(errs.size() * 3 / 10);
    std::nth_element(errs.begin(), k, errs.end());
    // ... but never above what the reference's own noise allows (when no neighbor fits at all)
    const double cap = 1.128 * 1.5 * pictureNoise(refPyr[0]) + 1.0;
    const double e0 = std::clamp(static_cast<double>(*k), 0.6, cap);
    const double sigma = e0 / 1.128;
    int used = 0;
    for (auto& m : motion) {
        bool any = false;
        for (Motion& t : m) {
            // tiles that match about as well as the good ones count fully, clearly worse ones not at all
            t.weight = static_cast<float>(std::clamp((3.0 * e0 + 1.0 - t.err) / (1.5 * e0 + 0.5), 0.0, 1.0));
            // a systematic difference (brightness change, cross-fade): noise alone gives about
            // sqrt(2) sigma / sqrt(area); clearly more is no noise
            const double biasLimit = 2.5 * 1.414 * sigma / std::sqrt(static_cast<double>(t.area)) + 0.75;
            t.weight *= static_cast<float>(std::clamp((2.0 * biasLimit - std::abs(t.bias)) / biasLimit, 0.0, 1.0));
            any = any || t.weight > 0;
        }
        used += any;
    }
    // per pixel: a neighbor counts while its color difference to the reference stays within
    // ~2 sigma. The color noise is measured on fully matching tiles: the median of the mean
    // squared channel difference is 0.79 x its expectation (chi-square, 3 degrees)
    std::vector<float> sq;
    for (std::size_t i = 0; i < nbs.size(); ++i)
        for (int ty = 0; ty < tilesY; ++ty)
            for (int tx = 0; tx < tilesX; ++tx) {
                const Motion& m = motion[i][static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx)];
                if (m.weight < 1.0f)
                    continue;
                for (int y = ty * kTile + 1; y < std::min(h, (ty + 1) * kTile); y += 5)
                    for (int x = tx * kTile + 1; x < std::min(w, (tx + 1) * kTile); x += 5) {
                        float smp[4];
                        sample(*nbs[i], static_cast<float>(x) + m.x, static_cast<float>(y) + m.y, smp);
                        const std::uint8_t* rp = ref.scanLine(y) + x * 4;
                        float q = 0;
                        for (int ch = 0; ch < 3; ++ch)
                            q += (smp[ch] - rp[ch]) * (smp[ch] - rp[ch]);
                        sq.push_back(q / 3.0f);
                    }
            }
    double pairVar = 2.0 * sigma * sigma; // fallback: from the luma
    if (sq.size() >= 32) {
        const auto mid = sq.begin() + static_cast<std::ptrdiff_t>(sq.size() / 2);
        std::nth_element(sq.begin(), mid, sq.end());
        pairVar = std::max(1.0, static_cast<double>(*mid) / 0.79);
    }
    const double limit = 4.0 * pairVar + 4.0;

    if (field) { // the motion per frame interval: matches / frame distance, the near ones count more
        field->tile = kTile;
        field->tilesX = tilesX;
        field->tilesY = tilesY;
        const std::size_t tiles = static_cast<std::size_t>(tilesX) * static_cast<std::size_t>(tilesY);
        field->vx.assign(tiles, 0.0f);
        field->vy.assign(tiles, 0.0f);
        field->confidence.assign(tiles, 0.0f);
        for (std::size_t t = 0; t < tiles; ++t) {
            float sx = 0, sy = 0, sw = 0;
            for (std::size_t i = 0; i < motion.size(); ++i) {
                const float dist = static_cast<float>(offsets[i]);
                const float wgt = motion[i][t].weight / std::abs(dist);
                sx += wgt * motion[i][t].x / dist;
                sy += wgt * motion[i][t].y / dist;
                sw += wgt;
            }
            if (sw > 0) {
                field->vx[t] = sx / sw;
                field->vy[t] = sy / sw;
                field->confidence[t] = std::min(1.0f, sw);
            }
        }
    }

    Image out = ImageAccess::padded(w, h, 256);
    if (out.isNull())
        return {};
    DeepImage* deepOut = options.deep;
    if (deepOut)
        deepOut->resize(w, h);
    std::vector<double> rowWeight(static_cast<std::size_t>(h), 0.0);
    parallelFor(h, [&](int y) {
        if (stop)
            return;
        const std::uint8_t* r = ref.scanLine(y);
        std::uint8_t* d = out.scanLine(y);
        // tile row interpolation (tile centers at i * kTile + kTile / 2 - 0.5)
        const float fy = std::clamp((static_cast<float>(y) - kTile / 2.0f + 0.5f) / kTile, 0.0f, static_cast<float>(tilesY - 1));
        const int ty0 = static_cast<int>(fy), ty1 = std::min(ty0 + 1, tilesY - 1);
        const float ay = fy - static_cast<float>(ty0);
        double wsum = 0;
        for (int x = 0; x < w; ++x) {
            const float fx = std::clamp((static_cast<float>(x) - kTile / 2.0f + 0.5f) / kTile, 0.0f, static_cast<float>(tilesX - 1));
            const int tx0 = static_cast<int>(fx), tx1 = std::min(tx0 + 1, tilesX - 1);
            const float ax = fx - static_cast<float>(tx0);
            float acc[4] = {static_cast<float>(r[x * 4]), static_cast<float>(r[x * 4 + 1]), static_cast<float>(r[x * 4 + 2]),
                            static_cast<float>(r[x * 4 + 3])};
            float total = 1.0f;
            for (std::size_t i = 0; i < nbs.size(); ++i) {
                const std::vector<Motion>& m = motion[i];
                const Motion& a = m[static_cast<std::size_t>(ty0) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx0)];
                const Motion& b = m[static_cast<std::size_t>(ty0) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx1)];
                const Motion& c = m[static_cast<std::size_t>(ty1) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx0)];
                const Motion& e = m[static_cast<std::size_t>(ty1) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx1)];
                auto mixf = [&](float va, float vb, float vc, float ve) {
                    const float top = va + (vb - va) * ax, bottom = vc + (ve - vc) * ax;
                    return top + (bottom - top) * ay;
                };
                const float tw = mixf(a.weight, b.weight, c.weight, e.weight);
                if (tw <= 0.0f)
                    continue;
                float s[4];
                sample(*nbs[i], static_cast<float>(x) + mixf(a.x, b.x, c.x, e.x), static_cast<float>(y) + mixf(a.y, b.y, c.y, e.y), s);
                const float d0 = s[0] - static_cast<float>(r[x * 4]);
                const float d1 = s[1] - static_cast<float>(r[x * 4 + 1]);
                const float d2 = s[2] - static_cast<float>(r[x * 4 + 2]);
                const float dist = (d0 * d0 + d1 * d1 + d2 * d2) / 3.0f;
                float pw = 1.0f - dist / static_cast<float>(limit);
                if (pw <= 0.0f)
                    continue;
                const float wgt = tw * pw * pw;
                for (int ch = 0; ch < 4; ++ch)
                    acc[ch] += s[ch] * wgt;
                total += wgt;
            }
            wsum += total - 1.0f;
            for (int ch = 0; ch < 4; ++ch)
                d[x * 4 + ch] = static_cast<std::uint8_t>(std::clamp(acc[ch] / total + 0.5f, 0.0f, 255.0f));
            if (deepOut) { // the merge's fractions kept
                std::uint16_t* dd = deepOut->row(y) + x * 4;
                for (int ch = 0; ch < 4; ++ch)
                    dd[ch] = static_cast<std::uint16_t>(std::clamp(acc[ch] / total * 257.0f + 0.5f, 0.0f, 65535.0f));
                for (int ch = 0; ch < 3; ++ch)
                    dd[ch] = std::min(dd[ch], dd[3]);
            }
            // premultiplied: no color above its alpha
            for (int ch = 0; ch < 3; ++ch)
                d[x * 4 + ch] = std::min(d[x * 4 + ch], d[x * 4 + 3]);
        }
        rowWeight[static_cast<std::size_t>(y)] = wsum;
    });
    // broken blocks: replaced from the direct neighbors where both agree
    int repaired = 0;
    if (options.repairBlocks && !stop) {
        int prev = -1, next = -1;
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            if (offsets[i] == -1)
                prev = static_cast<int>(i);
            if (offsets[i] == 1)
                next = static_cast<int>(i);
        }
        if (prev >= 0 && next >= 0) {
            const Image& pi = *nbs[static_cast<std::size_t>(prev)];
            const Image& ni = *nbs[static_cast<std::size_t>(next)];
            std::atomic<int> count{0};
            parallelFor(tilesY, [&](int ty) {
                for (int tx = 0; tx < tilesX; ++tx) {
                    float pvx, pvy, nvx, nvy;
                    surroundingMotion(motion[static_cast<std::size_t>(prev)], tilesX, tilesY, tx, ty, pvx, pvy);
                    surroundingMotion(motion[static_cast<std::size_t>(next)], tilesX, tilesY, tx, ty, nvx, nvy);
                    const int x0 = tx * kTile, y0 = ty * kTile, x1 = std::min(w, x0 + kTile), y1 = std::min(h, y0 + kTile);
                    double eRefP = 0, eRefN = 0, ePN = 0;
                    for (int y = y0; y < y1; ++y)
                        for (int x = x0; x < x1; ++x) {
                            float a[4], b[4], r[4];
                            sample(pi, static_cast<float>(x) + pvx, static_cast<float>(y) + pvy, a);
                            sample(ni, static_cast<float>(x) + nvx, static_cast<float>(y) + nvy, b);
                            const std::uint8_t* rp = ref.scanLine(y) + x * 4;
                            for (int c = 0; c < 4; ++c)
                                r[c] = rp[c];
                            const float la = lumaOf(a), lb = lumaOf(b), lr = lumaOf(r);
                            eRefP += std::abs(lr - la);
                            eRefN += std::abs(lr - lb);
                            ePN += std::abs(la - lb);
                        }
                    const double px = static_cast<double>((x1 - x0) * (y1 - y0));
                    eRefP /= px;
                    eRefN /= px;
                    ePN /= px;
                    // the neighbors agree (noise only), the reference differs far beyond noise from both
                    if (ePN > 2.0 * e0 + 2.0 || std::min(eRefP, eRefN) < 4.0 * e0 + 6.0)
                        continue;
                    for (int y = y0; y < y1; ++y) {
                        std::uint8_t* d = out.scanLine(y);
                        for (int x = x0; x < x1; ++x) {
                            float a[4], b[4];
                            sample(pi, static_cast<float>(x) + pvx, static_cast<float>(y) + pvy, a);
                            sample(ni, static_cast<float>(x) + nvx, static_cast<float>(y) + nvy, b);
                            for (int c = 0; c < 4; ++c)
                                d[x * 4 + c] = static_cast<std::uint8_t>(std::clamp((a[c] + b[c]) / 2.0f + 0.5f, 0.0f, 255.0f));
                            for (int c = 0; c < 3; ++c)
                                d[x * 4 + c] = std::min(d[x * 4 + c], d[x * 4 + 3]);
                            if (deepOut) {
                                std::uint16_t* dd = deepOut->row(y) + x * 4;
                                for (int c = 0; c < 4; ++c)
                                    dd[c] = static_cast<std::uint16_t>(std::clamp((a[c] + b[c]) / 2.0f * 257.0f + 0.5f, 0.0f, 65535.0f));
                                for (int c = 0; c < 3; ++c)
                                    dd[c] = std::min(dd[c], dd[3]);
                            }
                        }
                    }
                    ++count;
                }
            });
            repaired = count;
        }
    }
    if (stop)
        return {};
    if (stats) {
        stats->noiseSigma = sigma;
        stats->blocksRepaired = repaired;
        stats->neighborsUsed = used;
        double sum = 0;
        for (double v : rowWeight)
            sum += v;
        stats->weightShare = sum / (static_cast<double>(w) * h * static_cast<double>(nbs.size()));
    }
    return out;
}

} // namespace lmb::detail
