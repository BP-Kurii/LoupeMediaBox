// Layer adjustments: an unsharp mask on the luma (separable
// Gaussian, 16-bit planes), one 256-entry table per channel for contrast,
// brightness and gamma, a fixed-point 3x3 matrix for saturation and hue
// (rotation and scaling of Cb/Cr, BT.601), luma film grain from a hashed
// Gaussian table, then the threshold. Colors are adjusted straight
// (unpremultiplied); opaque pixels skip the conversion.

#include "adjust.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <vector>

#include "render_pool.h"

namespace lmb {

bool AdjustmentSettings::isIdentity() const {
    return brightness == 0.0 && contrast == 1.0 && gamma == 1.0 && saturation == 1.0 && hue == 0.0 && sharpen == 0.0 &&
           grainVariance == 0.0 && !threshold && deblock == 0.0 && dering == 0.0 && deband == 0.0 && shadows == 0.0 && highlights == 0.0 && denoiseLumaSpatial == 0.0 && denoiseLumaTemporal == 0.0 &&
           denoiseChromaSpatial == 0.0 && denoiseChromaTemporal == 0.0 && antiFlicker == 0.0;
}

namespace detail {

namespace {
double clampOr(double v, double lo, double hi, double fallback) { return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback; }

struct Prepared {
    std::array<std::uint8_t, 256> lut{};
    bool lutIdentity = true;
    bool matrix = false;
    int m[9]{}; // 1 << 14 fixed point, RGB order
    int grain = 0; // standard deviation x 256 (0: none)
    std::uint32_t seed = 0;
    int originX = 0, originY = 0; // where this image sits in the whole frame (the grain follows the frame)
    bool threshold = false;
    int level = 128; // luma (x256) at which a pixel turns white
    double sharpen = 0.0, radius = 1.0;
};

Prepared prepare(const AdjustmentSettings& s, std::uint32_t seed) {
    Prepared p;
    for (int i = 0; i < 256; ++i) {
        double x = (i / 255.0 - 0.5) * s.contrast + 0.5 + s.brightness;
        x = std::clamp(x, 0.0, 1.0);
        if (s.gamma != 1.0)
            x = std::pow(x, 1.0 / s.gamma);
        p.lut[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::lround(x * 255.0));
        p.lutIdentity = p.lutIdentity && p.lut[static_cast<std::size_t>(i)] == i;
    }
    if (s.saturation != 1.0 || s.hue != 0.0) {
        // T: RGB -> YCbCr (full range BT.601), C: chroma rotation + scale, M = T^-1 * C * T
        const double T[3][3] = {{0.299, 0.587, 0.114}, {-0.168736, -0.331264, 0.5}, {0.5, -0.418688, -0.081312}};
        const double Ti[3][3] = {{1.0, 0.0, 1.402}, {1.0, -0.344136, -0.714136}, {1.0, 1.772, 0.0}};
        const double a = s.hue * std::numbers::pi / 180.0;
        const double c = std::cos(a) * s.saturation, sn = std::sin(a) * s.saturation;
        const double C[3][3] = {{1.0, 0.0, 0.0}, {0.0, c, -sn}, {0.0, sn, c}};
        double CT[3][3]{}, M[3][3]{};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 3; ++j)
                    CT[r][k] += C[r][j] * T[j][k];
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 3; ++j)
                    M[r][k] += Ti[r][j] * CT[j][k];
        p.matrix = true;
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                p.m[r * 3 + k] = static_cast<int>(std::lround(M[r][k] * 16384.0));
    }
    p.grain = static_cast<int>(std::lround(std::sqrt(s.grainVariance) * 256.0));
    p.seed = seed;
    p.threshold = s.threshold;
    p.level = static_cast<int>(std::lround(s.thresholdLevel * 255.0 * 256.0));
    p.sharpen = s.sharpen;
    p.radius = s.sharpenRadius;
    return p;
}

inline std::uint8_t clamp8(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }

// N(0, 1) x 256, 4096 samples (Box-Muller from a fixed generator: the same everywhere)
const std::array<std::int16_t, 4096>& gaussTable() {
    static const std::array<std::int16_t, 4096> table = [] {
        std::array<std::int16_t, 4096> t{};
        std::uint32_t state = 0x12345678u;
        auto next = [&state] {
            state = state * 1664525u + 1013904223u;
            return ((state >> 8) + 0.5) / 16777216.0; // (0, 1)
        };
        for (std::size_t i = 0; i < t.size(); i += 2) {
            const double r = std::sqrt(-2.0 * std::log(next())), phi = 2.0 * std::numbers::pi * next();
            t[i] = static_cast<std::int16_t>(std::clamp(std::lround(r * std::cos(phi) * 256.0), -32000L, 32000L));
            t[i + 1] = static_cast<std::int16_t>(std::clamp(std::lround(r * std::sin(phi) * 256.0), -32000L, 32000L));
        }
        return t;
    }();
    return table;
}

inline std::uint32_t hash3(std::uint32_t x, std::uint32_t y, std::uint32_t seed) {
    std::uint32_t h = x * 0x9E3779B1u ^ (y + 0x7F4A7C15u) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

// one straight color (r, g, b) in place, at (x, y)
inline void adjustColor(const Prepared& p, int x, int y, int& r, int& g, int& b) {
    if (!p.lutIdentity) {
        r = p.lut[static_cast<std::size_t>(r)];
        g = p.lut[static_cast<std::size_t>(g)];
        b = p.lut[static_cast<std::size_t>(b)];
    }
    if (p.matrix) {
        const int nr = (p.m[0] * r + p.m[1] * g + p.m[2] * b + 8192) >> 14;
        const int ng = (p.m[3] * r + p.m[4] * g + p.m[5] * b + 8192) >> 14;
        const int nb = (p.m[6] * r + p.m[7] * g + p.m[8] * b + 8192) >> 14;
        r = clamp8(nr);
        g = clamp8(ng);
        b = clamp8(nb);
    }
    if (p.grain > 0) { // luma grain: the same offset on all channels
        const int n = gaussTable()[hash3(static_cast<std::uint32_t>(x + p.originX), static_cast<std::uint32_t>(y + p.originY), p.seed) & 4095u];
        const int delta = (n * p.grain + (1 << 15)) >> 16;
        r = clamp8(r + delta);
        g = clamp8(g + delta);
        b = clamp8(b + delta);
    }
    if (p.threshold) {
        const int l = 77 * r + 150 * g + 29 * b; // luma x 256
        r = g = b = l >= p.level ? 255 : 0;
    }
}

// The unsharp mask: the luma (premultiplied, x256) blurred horizontally into
// one 16-bit plane; the vertical pass runs row by row in the pixel loop.
struct SharpenPlane {
    std::vector<std::uint16_t> tmp;
    std::vector<std::int32_t> w; // 1 << 14 fixed point
    int radius = 0;
};

SharpenPlane sharpenPlane(const std::uint8_t* src, int width, int height, int stride, double sigma) {
    SharpenPlane sp;
    const std::size_t n = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    sp.tmp.resize(n);
    const int radius = sp.radius = std::max(1, static_cast<int>(std::ceil(3.0 * sigma)));
    sp.w.resize(static_cast<std::size_t>(2 * radius + 1));
    {
        std::vector<double> wd(sp.w.size());
        double sum = 0;
        for (int k = -radius; k <= radius; ++k)
            sum += wd[static_cast<std::size_t>(k + radius)] = std::exp(-0.5 * k * k / (sigma * sigma));
        int isum = 0;
        for (std::size_t k = 0; k < sp.w.size(); ++k)
            isum += sp.w[k] = static_cast<int>(std::lround(wd[k] / sum * 16384.0));
        sp.w[static_cast<std::size_t>(radius)] += 16384 - isum; // exactly 1.0
    }
    const std::size_t taps = sp.w.size();
    // 32-bit sums: 65280 x 16384 < 2^31. Tap-outer loops over whole rows vectorize.
    parallelRows(height, n * taps, [&](int y0, int y1) {
        std::vector<std::uint16_t> padded(static_cast<std::size_t>(width + 2 * radius));
        std::vector<std::int32_t> acc(static_cast<std::size_t>(width));
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* row = src + static_cast<std::ptrdiff_t>(y) * stride;
            std::uint16_t* pl = padded.data() + radius;
            for (int x = 0; x < width; ++x, row += 4)
                pl[x] = static_cast<std::uint16_t>(29 * row[0] + 150 * row[1] + 77 * row[2]);
            for (int k = 1; k <= radius; ++k) {
                pl[-k] = pl[0];
                pl[width - 1 + k] = pl[width - 1];
            }
            std::fill(acc.begin(), acc.end(), 8192);
            for (std::size_t k = 0; k < taps; ++k) {
                const std::int32_t wk = sp.w[k];
                const std::uint16_t* in = padded.data() + k;
                std::int32_t* a = acc.data();
                for (int x = 0; x < width; ++x)
                    a[x] += wk * in[x];
            }
            std::uint16_t* t = sp.tmp.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
            for (int x = 0; x < width; ++x)
                t[x] = static_cast<std::uint16_t>(acc[static_cast<std::size_t>(x)] >> 14);
        }
    });
    return sp;
}

// ---- denoising (the hqdn3d scheme: recursive low passes whose weight falls
// with the difference, horizontally, vertically and over time) ----------------

constexpr int kDiffMax = 4095; // values are 12 bits (8-bit levels x16; 16-bit sources >> 4)

// the largest channel value of a pixel type (8 or 16 bits)
template <typename T>
constexpr int kMax = sizeof(T) == 1 ? 255 : 65535;

// table[d + kDiffMax] = how far a sample moves towards a neighbor that differs by d
std::shared_ptr<const std::vector<int>> lowpassTable(double strength) {
    static std::mutex m;
    static std::map<double, std::shared_ptr<const std::vector<int>>> cache;
    std::lock_guard<std::mutex> lock(m);
    if (auto it = cache.find(strength); it != cache.end())
        return it->second;
    auto t = std::make_shared<std::vector<int>>(2 * kDiffMax + 1);
    const double gamma = std::log(0.25) / std::log(1.0 - std::min(strength, 252.0) / 255.0 - 0.00001);
    for (int d = -kDiffMax; d <= kDiffMax; ++d) {
        const double simil = std::max(0.0, 1.0 - std::abs(d) / static_cast<double>(kDiffMax));
        (*t)[static_cast<std::size_t>(d + kDiffMax)] = static_cast<int>(std::lround(std::pow(simil, gamma) * d));
    }
    if (cache.size() > 32)
        cache.clear();
    cache.emplace(strength, t);
    return t;
}

inline int lowpass(int prev, int cur, const int* table) { return cur + table[prev - cur + kDiffMax]; }

// premultiplied BGRA -> Y, Cb, Cr in 12 bits (BT.601 full range; Cb/Cr around 2048)
template <typename T>
inline void toYcc(const T* p, int& y, int& cb, int& cr) {
    const int b = p[0], g = p[1], r = p[2];
    constexpr int shift = sizeof(T) == 1 ? 4 : 12; // 8 bits x256 >> 4, 16 bits x256 >> 12
    constexpr int round = 1 << (shift - 1);
    y = (77 * r + 150 * g + 29 * b + round) >> shift;
    cb = ((-43 * r - 85 * g + 128 * b) >> shift) + 2048;
    cr = ((128 * r - 107 * g - 21 * b) >> shift) + 2048;
}

// a change in 12-bit units in the pixel's own units
template <typename T>
inline int fromTwelve(int d) {
    if constexpr (sizeof(T) == 1)
        return d >> 4;
    else
        return (d * 257 + (d >= 0 ? 8 : -8)) / 16;
}

// strides in elements (bytes for 8 bits)
template <typename T>
void denoise(const T* src, T* dst, int width, int height, int srcStride, int dstStride, const AdjustmentSettings& s,
             const TemporalState* prev, TemporalState* next) {
    const double spatial[3] = {s.denoiseLumaSpatial, s.denoiseChromaSpatial, s.denoiseChromaSpatial};
    const double temporal[3] = {s.denoiseLumaTemporal, s.denoiseChromaTemporal, s.denoiseChromaTemporal};
    std::shared_ptr<const std::vector<int>> sTab[3], tTab[3];
    const bool hasPrev = prev && prev->hasPlanes && prev->size == Size{width, height};
    for (int c = 0; c < 3; ++c) {
        if (spatial[c] > 0)
            sTab[c] = lowpassTable(spatial[c]);
        if (temporal[c] > 0)
            tTab[c] = lowpassTable(temporal[c]);
    }
    const std::size_t n = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    // pass 1, rows: Y/Cb/Cr and the horizontal low pass (buffers reused from frame to frame)
    TemporalState local;
    TemporalState& out = next ? *next : local;
    std::vector<std::uint16_t>* h = out.scratch;
    for (int c = 0; c < 3; ++c) {
        h[c].resize(n);
        out.planes[c].resize(n);
    }
    out.size = {width, height};
    parallelRows(height, n * 6, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const T* row = src + static_cast<std::ptrdiff_t>(y) * srcStride;
            const std::size_t o = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
            int ant[3] = {0, 0, 0};
            for (int x = 0; x < width; ++x, row += 4) {
                int v[3];
                toYcc(row, v[0], v[1], v[2]);
                for (int c = 0; c < 3; ++c) {
                    ant[c] = x == 0 || !sTab[c] ? v[c] : lowpass(ant[c], v[c], sTab[c]->data());
                    h[c][o + static_cast<std::size_t>(x)] = static_cast<std::uint16_t>(ant[c]);
                }
            }
        }
    });
    // pass 2, column strips top to bottom: the vertical and the temporal low pass, then
    // the change goes back into the pixel (unchanged channels stay exact)
    parallelRows(width, n * 8, [&](int x0, int x1) {
        std::vector<int> line[3];
        for (auto& l : line)
            l.resize(static_cast<std::size_t>(x1 - x0));
        for (int y = 0; y < height; ++y) {
            const std::size_t o = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
            const T* srow = src + static_cast<std::ptrdiff_t>(y) * srcStride;
            T* drow = dst + static_cast<std::ptrdiff_t>(y) * dstStride;
            for (int x = x0; x < x1; ++x) {
                const std::size_t i = o + static_cast<std::size_t>(x);
                const T* sp = srow + x * 4;
                int v[3];
                toYcc(sp, v[0], v[1], v[2]);
                int f[3];
                for (int c = 0; c < 3; ++c) {
                    int& l = line[c][static_cast<std::size_t>(x - x0)];
                    const int hv = h[c][i];
                    l = y == 0 || !sTab[c] ? hv : lowpass(l, hv, sTab[c]->data());
                    f[c] = hasPrev && tTab[c] ? lowpass(prev->planes[c][i], l, tTab[c]->data()) : l;
                    out.planes[c][i] = static_cast<std::uint16_t>(std::clamp(f[c], 0, kDiffMax + 15));
                }
                const int dy = f[0] - v[0], dcb = f[1] - v[1], dcr = f[2] - v[2]; // x16
                const int a = sp[3];
                // inverse BT.601 of the difference (x256 coefficients, x16 values -> >> 12)
                const int dr = (4096 * dy + 5743 * dcr + 2048) >> 12;
                const int dg = (4096 * dy - 1410 * dcb - 2925 * dcr + 2048) >> 12;
                const int db = (4096 * dy + 7258 * dcb + 2048) >> 12;
                T* dp = drow + x * 4;
                dp[0] = static_cast<T>(std::clamp(sp[0] + fromTwelve<T>(db), 0, a));
                dp[1] = static_cast<T>(std::clamp(sp[1] + fromTwelve<T>(dg), 0, a));
                dp[2] = static_cast<T>(std::clamp(sp[2] + fromTwelve<T>(dr), 0, a));
                dp[3] = static_cast<T>(a);
            }
        }
    });
    out.hasPlanes = true;
}

// ---- deblocking: the step at a block edge becomes a ramp where both sides are flat --


// One edge: six pixels p2 p1 p0 | q0 q1 q2 (`step` bytes apart), each channel on its own
// (chroma is often coded at half resolution: its block edges show where the luma is flat).
inline void deblockEdge(std::uint8_t* q0, std::ptrdiff_t step, int alpha, int beta) {
    std::uint8_t* px[6] = {q0 - 3 * step, q0 - 2 * step, q0 - step, q0, q0 + step, q0 + 2 * step};
    const int a = px[2][3];
    if (px[0][3] != a || px[1][3] != a || px[3][3] != a || px[4][3] != a || px[5][3] != a)
        return; // alpha changes here: leave it
    // strong: p2 += d/8, p1 += d/4, p0 += 3d/8, mirrored; weak: p0 += d/4, q0 -= d/4
    static constexpr int ws[6] = {1, 2, 3, -3, -2, -1};
    static constexpr int ww[6] = {0, 0, 2, -2, 0, 0};
    for (int c = 0; c < 3; ++c) {
        int v[6];
        for (int i = 0; i < 6; ++i)
            v[i] = px[i][c];
        const int d = v[3] - v[2];
        if (d == 0 || std::abs(d) > alpha)
            continue; // no step, or a real edge
        // the sides: flat -> a 6-pixel ramp; a little texture -> only the two edge pixels
        // (like a codec's weak loop filter); more -> texture, left alone. The step must
        // stand out against the variation next to it.
        const int inner = std::max({std::abs(v[1] - v[2]), std::abs(v[4] - v[3]), std::abs(v[0] - v[1]), std::abs(v[5] - v[4])});
        if (std::abs(d) <= inner || inner > 3 * beta)
            continue;
        const int* w = inner <= beta ? ws : ww;
        for (int i = 0; i < 6; ++i) {
            const int t = d * w[i]; // /8, rounded symmetrically
            px[i][c] = static_cast<std::uint8_t>(std::clamp(v[i] + (t + (t >= 0 ? 4 : -4)) / 8, 0, a));
        }
    }
}

void deblock(std::uint8_t* img, int width, int height, int stride, double strength, int gridX, int gridY, int block) {
    const int alpha = static_cast<int>(std::lround(4.0 + 32.0 * strength)); // the largest step taken for a block edge
    const int beta = static_cast<int>(std::lround(1.0 + 7.0 * strength));   // how flat the sides must be (x3: the weak filter)
    // vertical edges (between columns), rows in parallel
    parallelRows(height, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) / 4, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* row = img + static_cast<std::ptrdiff_t>(y) * stride;
            for (int x = ((gridX % block) + block) % block; x < width; x += block)
                if (x >= 3 && x + 2 < width)
                    deblockEdge(row + x * 4, 4, alpha, beta);
        }
    });
    // horizontal edges (between rows): the edges are 8 rows apart, so they don't overlap
    const int first = ((gridY % block) + block) % block;
    const int edges = first < height ? (height - first + block - 1) / block : 0;
    parallelRows(edges, static_cast<std::size_t>(width) * static_cast<std::size_t>(edges) * 2, [&](int e0, int e1) {
        for (int e = e0; e < e1; ++e) {
            const int y = first + e * block;
            if (y < 3 || y + 2 >= height)
                continue;
            std::uint8_t* row = img + static_cast<std::ptrdiff_t>(y) * stride;
            for (int x = 0; x < width; ++x)
                deblockEdge(row + x * 4, stride, alpha, beta);
        }
    });
}

inline int lumaAt(const std::uint8_t* p) { return (77 * p[2] + 150 * p[1] + 29 * p[0] + 128) >> 8; }

// ---- deringing: a sigma filter (only similar neighbors) next to hard edges ----------

void dering(std::uint8_t* img, int width, int height, int stride, double strength) {
    const std::size_t n = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const std::size_t w = static_cast<std::size_t>(width);
    std::vector<std::uint8_t> luma(n);
    parallelRows(height, n, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* p = img + static_cast<std::ptrdiff_t>(y) * stride;
            std::uint8_t* l = luma.data() + static_cast<std::size_t>(y) * w;
            for (int x = 0; x < width; ++x, p += 4)
                l[x] = static_cast<std::uint8_t>(lumaAt(p));
        }
    });
    // hard edges -> per row: within `reach` of one (two scans) -> per column: a prefix count
    constexpr int kEdge = 48, reach = 4;
    std::vector<std::uint8_t> rows(n);
    std::atomic<bool> anyEdge{false};
    parallelRows(height, n * 3, [&](int y0, int y1) {
        bool found = false;
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* l = luma.data() + static_cast<std::size_t>(y) * w;
            const std::uint8_t* lu = luma.data() + static_cast<std::size_t>(std::max(0, y - 1)) * w;
            const std::uint8_t* ld = luma.data() + static_cast<std::size_t>(std::min(height - 1, y + 1)) * w;
            std::uint8_t* r = rows.data() + static_cast<std::size_t>(y) * w;
            int last = -1000000;
            for (int x = 0; x < width; ++x) {
                const int gx = std::abs(l[std::min(width - 1, x + 1)] - l[std::max(0, x - 1)]);
                if (gx + std::abs(ld[x] - lu[x]) >= kEdge)
                    last = x;
                r[x] = x - last <= reach ? 1 : 0;
            }
            last = 1000000;
            for (int x = width - 1; x >= 0; --x) {
                const int gx = std::abs(l[std::min(width - 1, x + 1)] - l[std::max(0, x - 1)]);
                if (gx + std::abs(ld[x] - lu[x]) >= kEdge) {
                    last = x;
                    found = true;
                }
                if (last - x <= reach)
                    r[x] = 1;
            }
        }
        if (found)
            anyEdge = true;
    });
    if (!anyEdge)
        return; // no hard edge: nothing rings
    std::vector<std::uint8_t> near(n);
    parallelRows(width, n * 2, [&](int x0, int x1) { // column strips: a running count over +-reach rows
        std::vector<int> count(static_cast<std::size_t>(x1 - x0), 0);
        auto at = [&](int y, int x) { return rows[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)]; };
        for (int y = 0; y < std::min(height, reach); ++y)
            for (int x = x0; x < x1; ++x)
                count[static_cast<std::size_t>(x - x0)] += at(y, x);
        for (int y = 0; y < height; ++y)
            for (int x = x0; x < x1; ++x) {
                int& c = count[static_cast<std::size_t>(x - x0)];
                if (y + reach < height)
                    c += at(y + reach, x);
                if (y - reach - 1 >= 0)
                    c -= at(y - reach - 1, x);
                near[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)] = c > 0 ? 1 : 0;
            }
    });
    // the sigma filter (5x5, neighbors within `limit` of the center), per channel; the
    // results go to a copy first (the filter reads the originals), then back where changed
    const int limit = static_cast<int>(std::lround(3.0 + 17.0 * strength));
    std::vector<std::uint8_t> out(static_cast<std::size_t>(height) * static_cast<std::size_t>(stride));
    parallelRows(height, n * 4, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* o = out.data() + static_cast<std::ptrdiff_t>(y) * stride;
            const std::uint8_t* nr = near.data() + static_cast<std::size_t>(y) * w;
            for (int x = 0; x < width; ++x) {
                if (!nr[x])
                    continue;
                const std::uint8_t* cp = img + static_cast<std::ptrdiff_t>(y) * stride + x * 4;
                const int c0 = cp[0], c1 = cp[1], c2 = cp[2];
                int sum0 = 0, sum1 = 0, sum2 = 0, n0 = 0, n1 = 0, n2 = 0;
                auto take = [&](const std::uint8_t* q) { // a neighbor, all three channels at once
                    if (q[3] != cp[3])
                        return;
                    if (std::abs(q[0] - c0) <= limit) {
                        sum0 += q[0];
                        ++n0;
                    }
                    if (std::abs(q[1] - c1) <= limit) {
                        sum1 += q[1];
                        ++n1;
                    }
                    if (std::abs(q[2] - c2) <= limit) {
                        sum2 += q[2];
                        ++n2;
                    }
                };
                if (x >= 2 && x + 2 < width && y >= 2 && y + 2 < height) { // inside: no clamping
                    for (int dy = -2; dy <= 2; ++dy) {
                        const std::uint8_t* q = cp + static_cast<std::ptrdiff_t>(dy) * stride - 8;
                        for (int dx = 0; dx < 5; ++dx, q += 4)
                            take(q);
                    }
                } else {
                    for (int dy = -2; dy <= 2; ++dy) {
                        const std::uint8_t* r = img + static_cast<std::ptrdiff_t>(std::clamp(y + dy, 0, height - 1)) * stride;
                        for (int dx = -2; dx <= 2; ++dx)
                            take(r + std::clamp(x + dx, 0, width - 1) * 4);
                    }
                }
                o[x * 4] = static_cast<std::uint8_t>((sum0 + n0 / 2) / n0);
                o[x * 4 + 1] = static_cast<std::uint8_t>((sum1 + n1 / 2) / n1);
                o[x * 4 + 2] = static_cast<std::uint8_t>((sum2 + n2 / 2) / n2);
            }
        }
    });
    parallelRows(height, n, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* nr = near.data() + static_cast<std::size_t>(y) * w;
            const std::uint8_t* o = out.data() + static_cast<std::ptrdiff_t>(y) * stride;
            std::uint8_t* d = img + static_cast<std::ptrdiff_t>(y) * stride;
            for (int x = 0; x < width; ++x)
                if (nr[x])
                    std::copy_n(o + x * 4, 3, d + x * 4);
        }
    });
}

// ---- debanding: where the surroundings (8 points on a ring of radius r, luma) stay
// within a few levels of the pixel, it becomes the mean of the (2r+1)² box around it (on a
// stepped gradient that is the ramp itself), kept in fractions and dithered ----------

void deband(std::uint8_t* img, int width, int height, int stride, double strength, std::uint32_t seed, int originX = 0, int originY = 0) {
    const int threshold = static_cast<int>(std::lround(2.0 + 4.0 * strength)); // levels
    const int r = static_cast<int>(std::lround(8.0 + 16.0 * strength));       // pixels
    const int d = static_cast<int>(std::lround(r * 0.70710678));
    const int ring[8][2] = {{r, 0}, {-r, 0}, {0, r}, {0, -r}, {d, d}, {-d, d}, {d, -d}, {-d, -d}};
    const std::size_t w = static_cast<std::size_t>(width), n = w * static_cast<std::size_t>(height);
    const int span = 2 * r + 1;
    // pass 1, rows: horizontal box sums per channel (edges repeated)
    std::vector<std::uint16_t> hs(n * 3);
    parallelRows(height, n * 3, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* row = img + static_cast<std::ptrdiff_t>(y) * stride;
            std::uint16_t* o = hs.data() + static_cast<std::size_t>(y) * w * 3;
            for (int c = 0; c < 3; ++c) {
                int sum = 0;
                for (int k = -r; k <= r; ++k)
                    sum += row[std::clamp(k, 0, width - 1) * 4 + c];
                for (int x = 0; x < width; ++x) {
                    o[static_cast<std::size_t>(x) * 3 + static_cast<std::size_t>(c)] = static_cast<std::uint16_t>(sum);
                    sum += row[std::min(width - 1, x + r + 1) * 4 + c] - row[std::max(0, x - r) * 4 + c];
                }
            }
        }
    });
    // the ring test runs on the luma (1 byte per pixel: cache friendly); the mean test
    // below checks every channel
    std::vector<std::uint8_t> luma(n);
    parallelRows(height, n, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* row = img + static_cast<std::ptrdiff_t>(y) * stride;
            std::uint8_t* l = luma.data() + static_cast<std::size_t>(y) * w;
            for (int x = 0; x < width; ++x)
                l[x] = row[x * 4 + 3] == 255 ? static_cast<std::uint8_t>(lumaAt(row + x * 4)) : 0;
        }
    });
    // pass 2, row bands: vertical sums set up at the band's first row, then slid down row by row
    std::vector<std::uint8_t> out(n * 3);
    std::vector<std::uint8_t> use(n);
    const std::uint32_t area = static_cast<std::uint32_t>(span) * static_cast<std::uint32_t>(span);
    // mean x256 = sum * 256 / area, as a multiplication: sum * inv >> 24 (sum < 2^24)
    const std::uint64_t inv = ((std::uint64_t{256} << 24) + area / 2) / area;
    parallelRows(height, n * 16, [&](int y0, int y1) {
        std::vector<std::uint32_t> sum(w * 3, 0);
        auto hsRow = [&](int y) { return hs.data() + static_cast<std::size_t>(std::clamp(y, 0, height - 1)) * w * 3; };
        for (int k = y0 - r; k <= y0 + r; ++k) {
            const std::uint16_t* h = hsRow(k);
            for (std::size_t i = 0; i < w * 3; ++i)
                sum[i] += h[i];
        }
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* row = img + static_cast<std::ptrdiff_t>(y) * stride;
            const std::uint8_t* lc = luma.data() + static_cast<std::size_t>(y) * w;
            const std::uint8_t* ringRows[8];
            for (int k = 0; k < 8; ++k)
                ringRows[k] = luma.data() + static_cast<std::size_t>(std::clamp(y + ring[k][1], 0, height - 1)) * w;
            for (int x = 0; x < width; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x);
                const std::uint8_t* cp = row + x * 4;
                bool flat = cp[3] == 255;
                const int lv = lc[x];
                for (int k = 0; k < 8 && flat; ++k)
                    flat = std::abs(ringRows[k][std::clamp(x + ring[k][0], 0, width - 1)] - lv) <= threshold;
                if (flat) {
                    const std::uint32_t* sp = &sum[static_cast<std::size_t>(x) * 3];
                    const std::uint32_t hv = hash3(static_cast<std::uint32_t>(x + originX), static_cast<std::uint32_t>(y + originY), seed ^ 0xD1B54A32u);
                    const int dither = static_cast<int>(hv & 0xFF) + static_cast<int>((hv >> 8) & 0xFF) - 255; // x1/256
                    for (int c = 0; c < 3 && flat; ++c) {
                        const int mean = static_cast<int>((sp[c] * inv + (std::uint64_t{1} << 23)) >> 24); // x256
                        if (std::abs(mean - cp[c] * 256) > threshold * 256)
                            flat = false; // detail inside the ring pulls the mean away: keep the pixel
                        else
                            out[i * 3 + static_cast<std::size_t>(c)] = clamp8((mean + dither + 128) >> 8);
                    }
                }
                use[i] = flat ? 1 : 0;
            }
            if (y + 1 < y1) { // slide the sums one row down
                const std::uint16_t* add = hsRow(y + r + 1);
                const std::uint16_t* sub = hsRow(y - r);
                for (std::size_t k = 0; k < w * 3; ++k)
                    sum[k] += static_cast<std::uint32_t>(add[k]) - sub[k];
            }
        }
    });
    parallelRows(height, n, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* row = img + static_cast<std::ptrdiff_t>(y) * stride;
            for (int x = 0; x < width; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x);
                if (use[i])
                    std::copy_n(&out[i * 3], 3, row + x * 4);
            }
        }
    });
}

// ---- shadows / highlights: a self-guided filter of the luma is the local base; a
// tone curve on the base gives each pixel a gain (detail and color stay) ------------

// Box mean of radius r (edges repeated), separable running sums.
void boxMean(const std::vector<float>& in, std::vector<float>& out, int w, int h, int r) {
    std::vector<float> tmp(in.size());
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    parallelRows(h, in.size() * 2, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* s = in.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
            float* d = tmp.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
            double sum = 0;
            for (int k = -r; k <= r; ++k)
                sum += s[std::clamp(k, 0, w - 1)];
            for (int x = 0; x < w; ++x) {
                d[x] = static_cast<float>(sum) * inv;
                sum += s[std::min(w - 1, x + r + 1)] - s[std::max(0, x - r)];
            }
        }
    });
    parallelRows(h, in.size() * 2, [&](int y0, int y1) { // row bands: column sums set up once, then slid down
        std::vector<double> sum(static_cast<std::size_t>(w), 0.0);
        auto row = [&](int y) { return tmp.data() + static_cast<std::size_t>(std::clamp(y, 0, h - 1)) * static_cast<std::size_t>(w); };
        for (int k = y0 - r; k <= y0 + r; ++k) {
            const float* t = row(k);
            for (int x = 0; x < w; ++x)
                sum[static_cast<std::size_t>(x)] += t[x];
        }
        for (int y = y0; y < y1; ++y) {
            float* d = out.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
            for (int x = 0; x < w; ++x)
                d[x] = static_cast<float>(sum[static_cast<std::size_t>(x)]) * inv;
            if (y + 1 < y1) {
                const float* add = row(y + r + 1);
                const float* sub = row(y - r);
                for (int x = 0; x < w; ++x)
                    sum[static_cast<std::size_t>(x)] += add[x] - sub[x];
            }
        }
    });
}

// The guided filter's subsampling for radius r (fast guided filter, He & Sun 2015): the
// coefficients are computed on s x s cells and interpolated back (r >= 16: 4, else 2 or 1)
int guidedCell(int r) { return r >= 16 ? 4 : r >= 8 ? 2 : 1; }
int guidedRadius(double radius, Size size) {
    return std::max(1, static_cast<int>(std::lround(radius > 0 ? radius : std::max(8.0, 0.02 * std::max(size.width, size.height)))));
}

template <typename T>
void shadowsHighlights(T* img, int width, int height, int stride, double shadows, double highlights, double radius) {
    constexpr float kTop = static_cast<float>(kMax<T>);
    const int r = guidedRadius(radius, {width, height});
    const int c = guidedCell(r);
    // the luma's cell means (and of its square) on the subsampled grid; cells start at the image origin
    const int lw = (width + c - 1) / c, lh = (height + c - 1) / c;
    const std::size_t ln = static_cast<std::size_t>(lw) * static_cast<std::size_t>(lh);
    const int rl = std::max(1, static_cast<int>(std::lround(static_cast<double>(r) / c)));
    std::vector<float> I(ln), II(ln), mI(ln), mII(ln);
    auto lumaAt = [&](const T* p) { return (77.0f * p[2] + 150.0f * p[1] + 29.0f * p[0]) / (256.0f * kTop); };
    parallelRows(lh, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, [&](int v0, int v1) {
        for (int v = v0; v < v1; ++v) {
            const int y0 = v * c, y1 = std::min(height, y0 + c);
            for (int u = 0; u < lw; ++u) {
                const int x0 = u * c, x1 = std::min(width, x0 + c);
                float sum = 0, sq = 0;
                for (int y = y0; y < y1; ++y) {
                    const T* p = img + static_cast<std::ptrdiff_t>(y) * stride + x0 * 4;
                    for (int x = x0; x < x1; ++x, p += 4) {
                        const float l = lumaAt(p);
                        sum += l;
                        sq += l * l;
                    }
                }
                const float inv = 1.0f / static_cast<float>((y1 - y0) * (x1 - x0));
                const std::size_t i = static_cast<std::size_t>(v) * static_cast<std::size_t>(lw) + static_cast<std::size_t>(u);
                I[i] = sum * inv;
                II[i] = sq * inv;
            }
        }
    });
    boxMean(I, mI, lw, lh, rl);
    boxMean(II, mII, lw, lh, rl);
    constexpr float eps = 0.002f; // (~0.045)^2: luma steps beyond ~0.05 are edges the base keeps (larger: a dark rim next to bright edges)
    parallelRows(lh, ln, [&](int v0, int v1) { // a and b of the guided filter (in II and mII)
        for (std::size_t i = static_cast<std::size_t>(v0) * static_cast<std::size_t>(lw); i < static_cast<std::size_t>(v1) * static_cast<std::size_t>(lw); ++i) {
            const float var = std::max(0.0f, mII[i] - mI[i] * mI[i]);
            const float a = var / (var + eps);
            II[i] = a;
            mII[i] = mI[i] - a * mI[i];
        }
    });
    boxMean(II, mI, lw, lh, rl);  // mean a
    boxMean(mII, II, lw, lh, rl); // mean b
    // the tone curve as a table over the base (it depends on nothing else)
    constexpr int kSteps = 4096;
    std::vector<float> gainOf(kSteps + 2), rootOf(kSteps + 2);
    const auto sh = static_cast<float>(shadows), hl = static_cast<float>(highlights);
    for (int k = 0; k <= kSteps + 1; ++k) {
        const float base = std::min(1.0f, static_cast<float>(k) / kSteps);
        float t = base;
        if (sh > 0) { // lift: b^(1 / (1 + 1.5 s)) (a gamma for the darks), fading out towards 65 % brightness
            const float lift = std::pow(base, 1.0f / (1.0f + 1.5f * sh));
            const float f = std::max(0.0f, 1.0f - base / 0.65f);
            t += f * f * (lift - base);
        }
        if (hl > 0) { // hold back: b^(1 + 3h), fading out towards 35 % brightness
            const float hold = std::pow(base, 1.0f + 3.0f * hl);
            const float f = std::max(0.0f, (base - 0.35f) / 0.65f);
            t += f * f * (hold - base);
        }
        gainOf[static_cast<std::size_t>(k)] = std::min(8.0f, t / std::max(base, 0.004f));
        rootOf[static_cast<std::size_t>(k)] = std::sqrt(gainOf[static_cast<std::size_t>(k)]);
    }
    // the cell grid's sample positions for every column (bilinear, clamped at the edges)
    struct Tap {
        int i0, i1;
        float f;
    };
    auto taps = [&](int n, int cells) {
        std::vector<Tap> t(static_cast<std::size_t>(n));
        for (int x = 0; x < n; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(c) - 0.5f;
            const int u0 = static_cast<int>(std::floor(u));
            t[static_cast<std::size_t>(x)] = {std::clamp(u0, 0, cells - 1), std::clamp(u0 + 1, 0, cells - 1), u - static_cast<float>(u0)};
        }
        return t;
    };
    const std::vector<Tap> tx = taps(width, lw), ty = taps(height, lh);
    parallelRows(height, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            T* p = img + static_cast<std::ptrdiff_t>(y) * stride;
            const Tap& vy = ty[static_cast<std::size_t>(y)];
            const float* a0 = mI.data() + static_cast<std::size_t>(vy.i0) * static_cast<std::size_t>(lw);
            const float* a1 = mI.data() + static_cast<std::size_t>(vy.i1) * static_cast<std::size_t>(lw);
            const float* b0 = II.data() + static_cast<std::size_t>(vy.i0) * static_cast<std::size_t>(lw);
            const float* b1 = II.data() + static_cast<std::size_t>(vy.i1) * static_cast<std::size_t>(lw);
            for (int x = 0; x < width; ++x, p += 4) {
                const Tap& vx = tx[static_cast<std::size_t>(x)];
                auto lerp2 = [&](const float* r0, const float* r1) {
                    const float top = r0[vx.i0] + (r0[vx.i1] - r0[vx.i0]) * vx.f;
                    const float bottom = r1[vx.i0] + (r1[vx.i1] - r1[vx.i0]) * vx.f;
                    return top + (bottom - top) * vy.f;
                };
                const float l = lumaAt(p);
                const float base = std::clamp(lerp2(a0, a1) * l + lerp2(b0, b1), 0.0f, 1.0f);
                const float pos = base * kSteps;
                const auto k = static_cast<std::size_t>(pos);
                const float fk = pos - static_cast<float>(k);
                const float gain = gainOf[k] + (gainOf[k + 1] - gainOf[k]) * fk;
                if (std::abs(gain - 1.0f) < 0.002f)
                    continue;
                // the luma takes the full gain, the color difference only its square root:
                // a lifted shadow doesn't turn into a strongly saturated color cast
                const float alpha = p[3];
                const float luma = l * kTop;
                const float cg = rootOf[k] + (rootOf[k + 1] - rootOf[k]) * fk;
                for (int ch = 0; ch < 3; ++ch)
                    p[ch] = static_cast<T>(std::clamp(luma * gain + (p[ch] - luma) * cg + 0.5f, 0.0f, alpha));
            }
        }
    });
}

// ---- anti-flicker: the frame's mean luma follows its smoothed mean ---------------

template <typename T>
void antiFlicker(T* img, int width, int height, int stride, double frames, const TemporalState* prev, TemporalState* next) {
    constexpr double toEight = sizeof(T) == 1 ? 1.0 : 1.0 / 257.0; // the means are in 8-bit levels
    double sum = 0;
    long count = 0;
    for (int y = 0; y < height; y += 4) { // a sample is enough for the mean
        const T* p = img + static_cast<std::ptrdiff_t>(y) * stride;
        for (int x = 0; x < width; x += 4, p += 16) {
            sum += (77 * p[2] + 150 * p[1] + 29 * p[0]) / 256.0 * toEight;
            ++count;
        }
    }
    const double mean = count ? sum / static_cast<double>(count) : 0.0;
    double target = mean;
    const double before = prev ? prev->meanLuma : -1.0;
    if (before >= 0 && std::abs(mean - before) <= 0.3 * std::max({mean, before, 16.0})) { // not a scene cut
        const double alpha = 2.0 / (frames + 1.0);
        target = before + alpha * (mean - before);
    }
    if (next)
        next->meanLuma = target;
    if (mean < 1.0 || std::abs(target - mean) < 0.05)
        return;
    const int gain = static_cast<int>(std::lround(std::clamp(target / mean, 0.5, 2.0) * 4096.0));
    parallelRows(height, static_cast<std::size_t>(width) * static_cast<std::size_t>(height), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            T* p = img + static_cast<std::ptrdiff_t>(y) * stride;
            for (int x = 0; x < width; ++x, p += 4) {
                const int a = p[3];
                for (int c = 0; c < 3; ++c)
                    p[c] = static_cast<T>(std::min(a, (p[c] * gain + 2048) >> 12));
            }
        }
    });
}

void run(const std::uint8_t* src, std::uint8_t* dst, int width, int height, int srcStride, int dstStride, const Prepared& p) {
    SharpenPlane sp;
    if (p.sharpen > 0.0)
        sp = sharpenPlane(src, width, height, srcStride, p.radius); // before dst is written (in place)
    const bool sharpen = !sp.tmp.empty();
    const int amount = static_cast<int>(std::lround(p.sharpen * 256.0)); // x256
    const bool colors = !p.lutIdentity || p.matrix || p.grain > 0 || p.threshold;
    const std::size_t work = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * (p.matrix ? 4u : 2u) * (sharpen ? sp.w.size() : 1u);
    parallelRows(height, work, [&](int y0, int y1) {
        std::vector<std::int32_t> blur(sharpen ? static_cast<std::size_t>(width) : 0u);
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* s = src + static_cast<std::ptrdiff_t>(y) * srcStride;
            std::uint8_t* d = dst + static_cast<std::ptrdiff_t>(y) * dstStride;
            if (sharpen) { // the vertical pass for this row
                std::fill(blur.begin(), blur.end(), 8192);
                for (int k = -sp.radius; k <= sp.radius; ++k) {
                    const std::int32_t wk = sp.w[static_cast<std::size_t>(k + sp.radius)];
                    const std::uint16_t* in = sp.tmp.data() + static_cast<std::size_t>(std::clamp(y + k, 0, height - 1)) * static_cast<std::size_t>(width);
                    std::int32_t* a = blur.data();
                    for (int x = 0; x < width; ++x)
                        a[x] += wk * in[x];
                }
            }
            for (int x = 0; x < width; ++x, s += 4, d += 4) {
                const int a = s[3];
                if (a == 0) {
                    d[0] = d[1] = d[2] = d[3] = 0;
                    continue;
                }
                int b = s[0], g = s[1], r = s[2];
                if (sharpen) { // premultiplied: the detail is too; stay within 0 .. a
                    const std::int64_t fine = (29 * s[0] + 150 * s[1] + 77 * s[2]) - (blur[static_cast<std::size_t>(x)] >> 14);
                    const int delta = static_cast<int>((fine * amount + (1 << 15)) >> 16);
                    b = std::clamp(b + delta, 0, a);
                    g = std::clamp(g + delta, 0, a);
                    r = std::clamp(r + delta, 0, a);
                }
                if (colors) {
                    if (a != 255) { // premultiplied -> straight
                        b = std::min(255, (b * 255 + a / 2) / a);
                        g = std::min(255, (g * 255 + a / 2) / a);
                        r = std::min(255, (r * 255 + a / 2) / a);
                    }
                    adjustColor(p, x, y, r, g, b);
                    if (a != 255) {
                        b = (b * a + 127) / 255;
                        g = (g * a + 127) / 255;
                        r = (r * a + 127) / 255;
                    }
                }
                d[0] = static_cast<std::uint8_t>(b);
                d[1] = static_cast<std::uint8_t>(g);
                d[2] = static_cast<std::uint8_t>(r);
                d[3] = static_cast<std::uint8_t>(a);
            }
        }
    });
}
} // namespace

double adjustmentSpread(const AdjustmentSettings& s, Size size) {
    if (s.denoiseLumaSpatial != 0.0 || s.denoiseChromaSpatial != 0.0 || s.denoiseLumaTemporal != 0.0 || s.denoiseChromaTemporal != 0.0 ||
        s.antiFlicker != 0.0 || s.deblur != 0.0 || s.motionDeblur != 0.0 || s.repairBlocks)
        return -1.0;
    double spread = 0.0; // the steps run one after the other: their reaches add up
    if (s.deblock != 0.0)
        spread += 12.0; // (an 8-pixel block edge and the taps beside it)
    if (s.dering != 0.0)
        spread += 12.0; // (the edge search's reach and the smoothing around it)
    if (s.deband != 0.0)
        spread += std::round(8.0 + 16.0 * s.deband) + 2.0; // the ring of samples
    if (s.shadows != 0.0 || s.highlights != 0.0) { // the guided filter: two box means
        const int r = guidedRadius(s.shadowRadius, size), c = guidedCell(r);
        spread += 2.0 * r + 3.0 * c + 1.0; // (plus the cells and their interpolation)
    }
    if (s.sharpen != 0.0)
        spread += std::max(1.0, std::ceil(3.0 * s.sharpenRadius)) + 1.0;
    return spread;
}

bool usesDeep(const AdjustmentSettings& s) {
    return s.denoiseLumaSpatial > 0 || s.denoiseLumaTemporal > 0 || s.denoiseChromaSpatial > 0 || s.denoiseChromaTemporal > 0 ||
           s.antiFlicker > 0 || s.shadows > 0 || s.highlights > 0 || s.brightness != 0.0 || s.contrast != 1.0 || s.gamma != 1.0;
}

AdjustmentSettings clampAdjustments(AdjustmentSettings s) {
    const AdjustmentSettings def;
    s.brightness = clampOr(s.brightness, -1.0, 1.0, def.brightness);
    s.contrast = clampOr(s.contrast, 0.0, 4.0, def.contrast);
    s.gamma = clampOr(s.gamma, 0.1, 10.0, def.gamma);
    s.saturation = clampOr(s.saturation, 0.0, 4.0, def.saturation);
    if (!std::isfinite(s.hue)) {
        s.hue = def.hue;
    } else {
        s.hue = std::fmod(s.hue, 360.0);
        if (s.hue > 180.0)
            s.hue -= 360.0;
        else if (s.hue <= -180.0)
            s.hue += 360.0; // -180 is 180
        if (s.hue == 0.0)
            s.hue = 0.0; // no -0
    }
    s.sharpen = clampOr(s.sharpen, 0.0, 5.0, def.sharpen);
    s.sharpenRadius = clampOr(s.sharpenRadius, 0.3, 10.0, def.sharpenRadius);
    s.grainVariance = clampOr(s.grainVariance, 0.0, 1000.0, def.grainVariance);
    s.deblock = clampOr(s.deblock, 0.0, 1.0, 0.0);
    s.dering = clampOr(s.dering, 0.0, 1.0, 0.0);
    s.deband = clampOr(s.deband, 0.0, 1.0, 0.0);
    s.denoiseLumaSpatial = clampOr(s.denoiseLumaSpatial, 0.0, 254.0, 0.0);
    s.denoiseLumaTemporal = clampOr(s.denoiseLumaTemporal, 0.0, 254.0, 0.0);
    s.denoiseChromaSpatial = clampOr(s.denoiseChromaSpatial, 0.0, 254.0, 0.0);
    s.denoiseChromaTemporal = clampOr(s.denoiseChromaTemporal, 0.0, 254.0, 0.0);
    s.antiFlicker = clampOr(s.antiFlicker, 0.0, 100.0, 0.0);
    s.shadows = clampOr(s.shadows, 0.0, 1.0, 0.0);
    s.highlights = clampOr(s.highlights, 0.0, 1.0, 0.0);
    s.shadowRadius = clampOr(s.shadowRadius, 0.0, 1000.0, 0.0);
    s.deblur = clampOr(s.deblur, 0.0, 1.0, 0.0);
    s.deblurRadius = clampOr(s.deblurRadius, 0.3, 10.0, def.deblurRadius);
    s.motionDeblur = clampOr(s.motionDeblur, 0.0, 1.0, 0.0);
    s.motionDeblurShutter = clampOr(s.motionDeblurShutter, 0.05, 1.0, def.motionDeblurShutter);
    s.thresholdLevel = clampOr(s.thresholdLevel, 0.0, 1.0, def.thresholdLevel);
    return s;
}

namespace {
// ---- the 16-bit stage: what needs the precision runs on the deep copy,
// then a triangular dither brings it to 8 bits -------------------------------------

void deepStage(const DeepImage& in, std::uint8_t* dst, int dstStride, const AdjustmentSettings& s, std::uint32_t seed, const TemporalState* prev,
               TemporalState* next, int originX = 0, int originY = 0) {
    const int width = in.width, height = in.height;
    DeepImage w;
    w.width = width;
    w.height = height;
    w.px.assign(in.px.begin(), in.px.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u));
    std::uint16_t* p = w.px.data();
    const int stride = width * 4;
    TemporalState local;
    TemporalState* out = next ? next : &local;
    if (s.denoiseLumaSpatial > 0 || s.denoiseLumaTemporal > 0 || s.denoiseChromaSpatial > 0 || s.denoiseChromaTemporal > 0)
        denoise<std::uint16_t>(p, p, width, height, stride, stride, s, prev, out);
    else
        out->hasPlanes = false;
    if (s.antiFlicker > 0)
        antiFlicker<std::uint16_t>(p, width, height, stride, s.antiFlicker, prev, out);
    else
        out->meanLuma = -1.0;
    if (s.shadows > 0 || s.highlights > 0)
        shadowsHighlights<std::uint16_t>(p, width, height, stride, s.shadows, s.highlights, s.shadowRadius);
    // brightness, contrast, gamma: a table over all 65536 values (straight colors)
    const bool curve = s.brightness != 0.0 || s.contrast != 1.0 || s.gamma != 1.0;
    std::vector<std::uint16_t> lut;
    if (curve) {
        lut.resize(65536);
        for (int i = 0; i < 65536; ++i) {
            double x = (i / 65535.0 - 0.5) * s.contrast + 0.5 + s.brightness;
            x = std::clamp(x, 0.0, 1.0);
            if (s.gamma != 1.0)
                x = std::pow(x, 1.0 / s.gamma);
            lut[static_cast<std::size_t>(i)] = static_cast<std::uint16_t>(std::lround(x * 65535.0));
        }
    }
    parallelRows(height, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 2, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint16_t* sp = w.row(y);
            std::uint8_t* d = dst + static_cast<std::ptrdiff_t>(y) * dstStride;
            for (int x = 0; x < width; ++x, sp += 4, d += 4) {
                const std::uint32_t a = sp[3];
                float v[3] = {static_cast<float>(sp[0]), static_cast<float>(sp[1]), static_cast<float>(sp[2])};
                if (curve && a > 0) {
                    for (int ch = 0; ch < 3; ++ch) {
                        const std::uint32_t straight = a == 65535u ? sp[ch] : std::min(65535u, (sp[ch] * 65535u + a / 2) / a);
                        const std::uint32_t mapped = lut[straight];
                        v[ch] = a == 65535u ? static_cast<float>(mapped) : static_cast<float>(mapped) * static_cast<float>(a) / 65535.0f;
                    }
                }
                // to 8 bits: + triangular noise of +-1 level (the same per frame), rounded
                const std::uint32_t h = hash3(static_cast<std::uint32_t>(x + originX), static_cast<std::uint32_t>(y + originY), seed ^ 0x6A09E667u);
                const float a8 = std::round(static_cast<float>(a) / 257.0f);
                for (int ch = 0; ch < 3; ++ch) {
                    const std::uint32_t hc = h >> (ch * 8);
                    const float dither = (static_cast<float>(hc & 0xF) + static_cast<float>((hc >> 4) & 0xF) - 15.0f) / 16.0f;
                    d[ch] = static_cast<std::uint8_t>(std::clamp(std::floor(v[ch] / 257.0f + 0.5f + dither), 0.0f, a8));
                }
                d[3] = static_cast<std::uint8_t>(a8);
            }
        }
    });
}

// the pixel-local rest after the denoiser / anti-flicker (in place on dst)
void applyAll(const std::uint8_t* src, std::uint8_t* dst, int width, int height, int srcStride, int dstStride, const AdjustmentSettings& settings,
              std::uint32_t seed, const TemporalState* prev, TemporalState* next, int gridX, int gridY, int gridSize, const DeepImage* deep,
              int originX = 0, int originY = 0, Size full = {}) {
    AdjustmentSettings s = settings;
    // a part of a frame: the automatic local-tone area comes from the whole frame's size
    if (full.width > 0 && s.shadowRadius <= 0 && (s.shadows != 0.0 || s.highlights != 0.0))
        s.shadowRadius = std::max(8.0, 0.02 * std::max(full.width, full.height));
    if (deep && deep->width == width && deep->height == height && usesDeep(s)) {
        // the precision-hungry part on 16 bits, then the rest on the dithered 8 bits
        // (deblocking etc. then come after the tone changes)
        deepStage(*deep, dst, dstStride, s, seed, prev, next, originX, originY);
        s.denoiseLumaSpatial = s.denoiseLumaTemporal = s.denoiseChromaSpatial = s.denoiseChromaTemporal = 0.0;
        s.antiFlicker = s.shadows = s.highlights = s.brightness = 0.0;
        s.contrast = s.gamma = 1.0;
        src = dst;
        srcStride = dstStride;
        prev = nullptr;
        next = nullptr; // (the deep stage kept the temporal state)
    }
    if (s.deblock > 0 && gridSize >= 4) { // first, on the decoded pixels (blocks of 8, or 4 on a half-size level)
        if (src != dst)
            for (int y = 0; y < height; ++y)
                std::copy_n(src + static_cast<std::ptrdiff_t>(y) * srcStride, static_cast<std::size_t>(width) * 4u, dst + static_cast<std::ptrdiff_t>(y) * dstStride);
        deblock(dst, width, height, dstStride, s.deblock, gridX, gridY, gridSize);
        src = dst;
        srcStride = dstStride;
    }
    if (s.dering > 0 || s.deband > 0) {
        if (src != dst)
            for (int y = 0; y < height; ++y)
                std::copy_n(src + static_cast<std::ptrdiff_t>(y) * srcStride, static_cast<std::size_t>(width) * 4u, dst + static_cast<std::ptrdiff_t>(y) * dstStride);
        if (s.dering > 0)
            dering(dst, width, height, dstStride, s.dering);
        if (s.deband > 0)
            deband(dst, width, height, dstStride, s.deband, seed, originX, originY);
        src = dst;
        srcStride = dstStride;
    }
    const bool noise = s.denoiseLumaSpatial > 0 || s.denoiseLumaTemporal > 0 || s.denoiseChromaSpatial > 0 || s.denoiseChromaTemporal > 0;
    TemporalState local;
    TemporalState* out = next ? next : &local;
    if (noise) {
        denoise(src, dst, width, height, srcStride, dstStride, s, prev, out);
        src = dst; // the rest works on the denoised pixels
        srcStride = dstStride;
    } else {
        out->hasPlanes = false;
    }
    if (s.antiFlicker > 0) {
        if (src != dst) {
            for (int y = 0; y < height; ++y)
                std::copy_n(src + static_cast<std::ptrdiff_t>(y) * srcStride, static_cast<std::size_t>(width) * 4u, dst + static_cast<std::ptrdiff_t>(y) * dstStride);
            src = dst;
            srcStride = dstStride;
        }
        antiFlicker(dst, width, height, dstStride, s.antiFlicker, prev, out);
    } else {
        out->meanLuma = -1.0;
    }
    if (s.shadows > 0 || s.highlights > 0) {
        if (src != dst)
            for (int y = 0; y < height; ++y)
                std::copy_n(src + static_cast<std::ptrdiff_t>(y) * srcStride, static_cast<std::size_t>(width) * 4u, dst + static_cast<std::ptrdiff_t>(y) * dstStride);
        shadowsHighlights(dst, width, height, dstStride, s.shadows, s.highlights, s.shadowRadius);
        src = dst;
        srcStride = dstStride;
    }
    AdjustmentSettings rest = s; // the denoiser's, anti-flicker's and local tone's part is done
    rest.shadows = rest.highlights = 0.0;
    rest.deblock = rest.dering = rest.deband = rest.denoiseLumaSpatial = rest.denoiseLumaTemporal = rest.denoiseChromaSpatial = rest.denoiseChromaTemporal = rest.antiFlicker = 0.0;
    if (!rest.isIdentity() || src != dst) {
        Prepared pp = prepare(rest, seed);
        pp.originX = originX;
        pp.originY = originY;
        run(src, dst, width, height, srcStride, dstStride, pp);
    }
}
} // namespace

void blockGridOf(Size s, int quarterTurns, int& gridX, int& gridY, int gridSize) {
    switch (((quarterTurns % 4) + 4) % 4) {
    case 1: gridX = s.height % gridSize; gridY = 0; break;
    case 2: gridX = s.width % gridSize; gridY = s.height % gridSize; break;
    case 3: gridX = 0; gridY = s.width % gridSize; break;
    default: gridX = gridY = 0; break;
    }
}

void applyAdjustments(const Image& src, Image& dst, const AdjustmentSettings& s, std::uint32_t seed, const TemporalState* prev,
                      TemporalState* next, int gridX, int gridY, int gridSize, const DeepImage* deep) {
    if (src.isNull()) {
        dst = Image();
        return;
    }
    if (dst.size() != src.size())
        dst = Image(src.width(), src.height());
    if (dst.isNull())
        return;
    applyAll(src.data(), dst.data(), src.width(), src.height(), src.stride(), dst.stride(), s, seed, prev, next, gridX, gridY, gridSize, deep);
}

void applyAdjustments(Image& img, const AdjustmentSettings& s, std::uint32_t seed, const TemporalState* prev, TemporalState* next, int gridX,
                      int gridY, int gridSize, const DeepImage* deep) {
    if (img.isNull())
        return;
    applyAll(img.data(), img.data(), img.width(), img.height(), img.stride(), img.stride(), s, seed, prev, next, gridX, gridY, gridSize, deep);
}

void applyAdjustmentsRegion(const Image& src, Rect region, Image& out, const AdjustmentSettings& s, std::uint32_t seed, int gridX, int gridY,
                            const DeepImage* deep) {
    region = region.intersected({0, 0, src.width(), src.height()});
    out = Image();
    const double spread = adjustmentSpread(s, src.size());
    if (region.isEmpty() || spread < 0.0)
        return;
    // the region with the adjustments' reach around it (clamped to the frame: there the frame's own edges count)
    const int m = static_cast<int>(std::ceil(spread)) + 2;
    // (the start on a multiple of 8: the local tone's cells lie as in the frame)
    const int cx = std::max(0, region.x - m) / 8 * 8, cy = std::max(0, region.y - m) / 8 * 8;
    const Rect crop = Rect{cx, cy, region.x + region.width + m - cx, region.y + region.height + m - cy}.intersected({0, 0, src.width(), src.height()});
    Image part(crop.width, crop.height);
    for (int y = 0; y < crop.height; ++y)
        std::memcpy(part.scanLine(y), src.scanLine(crop.y + y) + static_cast<std::size_t>(crop.x) * 4u, static_cast<std::size_t>(crop.width) * 4u);
    DeepImage deepPart;
    const DeepImage* dp = nullptr;
    if (deep && deep->width == src.width() && deep->height == src.height()) {
        deepPart.resize(crop.width, crop.height);
        for (int y = 0; y < crop.height; ++y)
            std::memcpy(deepPart.row(y), deep->row(crop.y + y) + static_cast<std::size_t>(crop.x) * 4u, static_cast<std::size_t>(crop.width) * 8u);
        dp = &deepPart;
    }
    // the block grid and the hashes in the frame's coordinates
    applyAll(part.data(), part.data(), part.width(), part.height(), part.stride(), part.stride(), s, seed, nullptr, nullptr, gridX - crop.x, gridY - crop.y,
             8, dp, crop.x, crop.y, src.size());
    out = Image(region.width, region.height);
    for (int y = 0; y < region.height; ++y)
        std::memcpy(out.scanLine(y), part.scanLine(region.y - crop.y + y) + static_cast<std::size_t>(region.x - crop.x) * 4u,
                    static_cast<std::size_t>(region.width) * 4u);
}

void upscaleBicubic(const Image& src, double factor, double ox, double oy, int w, int h, Image& dst) {
    if (src.isNull() || w <= 0 || h <= 0 || factor <= 0) {
        dst = Image();
        return;
    }
    if (dst.width() != w || dst.height() != h)
        dst = Image(w, h);
    if (dst.isNull())
        return;
    const int sw = src.width(), sh = src.height();
    struct Tap {
        int i0;        // the first of the 4 source pixels (clamped later)
        int wgt[4];    // Catmull-Rom weights x 4096
    };
    auto taps = [&](int n, double origin, int size) {
        std::vector<Tap> t(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            const double u = origin + (i + 0.5) / factor - 0.5; // source coordinate of the pixel center
            const double f = std::floor(u), a = u - f;
            Tap& tp = t[static_cast<std::size_t>(i)];
            tp.i0 = static_cast<int>(f) - 1;
            const double a2 = a * a, a3 = a2 * a;
            const double wd[4] = {(-a3 + 2 * a2 - a) / 2, (3 * a3 - 5 * a2 + 2) / 2, (-3 * a3 + 4 * a2 + a) / 2, (a3 - a2) / 2};
            int sum = 0;
            for (int k = 0; k < 4; ++k)
                sum += tp.wgt[k] = static_cast<int>(std::lround(wd[k] * 4096.0));
            tp.wgt[1] += 4096 - sum;
            (void)size;
        }
        return t;
    };
    const std::vector<Tap> tx = taps(w, ox, sw), ty = taps(h, oy, sh);
    const auto* s = reinterpret_cast<const std::uint8_t*>(src.data());
    const std::size_t sstride = static_cast<std::size_t>(src.stride());
    auto px = [&](int x, int y) { return s + static_cast<std::size_t>(std::clamp(y, 0, sh - 1)) * sstride + static_cast<std::size_t>(std::clamp(x, 0, sw - 1)) * 4u; };
    // the source columns a row of output needs
    const int cx0 = tx.front().i0, cx1 = tx.back().i0 + 4; // [cx0, cx1)
    const int span = cx1 - cx0;
    parallelRows(h, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 8, [&](int y0, int y1) {
        std::vector<std::int32_t> col(static_cast<std::size_t>(span) * 4u); // the 4 rows combined, x4096
        for (int y = y0; y < y1; ++y) {
            const Tap& t = ty[static_cast<std::size_t>(y)];
            for (int x = 0; x < span; ++x) {
                std::int32_t acc[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4; ++k) {
                    const std::uint8_t* p = px(cx0 + x, t.i0 + k);
                    for (int c = 0; c < 4; ++c)
                        acc[c] += t.wgt[k] * p[c];
                }
                for (int c = 0; c < 4; ++c)
                    col[static_cast<std::size_t>(x) * 4u + static_cast<std::size_t>(c)] = acc[c];
            }
            std::uint8_t* d = dst.scanLine(y);
            for (int x = 0; x < w; ++x) {
                const Tap& u = tx[static_cast<std::size_t>(x)];
                const std::size_t base = static_cast<std::size_t>(u.i0 - cx0) * 4u;
                // the 2x2 nearest source pixels bound the result: no overshoot at edges
                const std::uint8_t* n00 = px(u.i0 + 1, t.i0 + 1);
                const std::uint8_t* n10 = px(u.i0 + 2, t.i0 + 1);
                const std::uint8_t* n01 = px(u.i0 + 1, t.i0 + 2);
                const std::uint8_t* n11 = px(u.i0 + 2, t.i0 + 2);
                for (int c = 0; c < 4; ++c) {
                    std::int64_t acc = 0;
                    for (int k = 0; k < 4; ++k)
                        acc += static_cast<std::int64_t>(u.wgt[k]) * col[base + static_cast<std::size_t>(k) * 4u + static_cast<std::size_t>(c)];
                    const int v = static_cast<int>((acc + (std::int64_t{1} << 23)) >> 24);
                    const int lo = std::min({n00[c], n10[c], n01[c], n11[c]}), hi = std::max({n00[c], n10[c], n01[c], n11[c]});
                    d[x * 4 + c] = static_cast<std::uint8_t>(std::clamp(v, lo, hi));
                }
                for (int c = 0; c < 3; ++c) // premultiplied: no color above its alpha
                    d[x * 4 + c] = std::min(d[x * 4 + c], d[x * 4 + 3]);
            }
        }
    });
}

void rotateImage(const Image& src, Image& dst, int quarterTurns) {
    const int q = ((quarterTurns % 4) + 4) % 4;
    if (src.isNull()) {
        dst = Image();
        return;
    }
    const int sw = src.width(), sh = src.height();
    const int dw = q % 2 ? sh : sw, dh = q % 2 ? sw : sh;
    if (dst.width() != dw || dst.height() != dh)
        dst = Image(dw, dh);
    if (dst.isNull())
        return;
    const auto* s = reinterpret_cast<const std::uint32_t*>(src.data());
    parallelRows(dh, static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh), [&](int y0, int y1) {
        for (int v = y0; v < y1; ++v) {
            auto* d = reinterpret_cast<std::uint32_t*>(dst.scanLine(v));
            for (int u = 0; u < dw; ++u) {
                int x = u, y = v; // the source pixel of display pixel (u, v)
                switch (q) {
                case 1: x = v; y = sh - 1 - u; break;          // clockwise 90
                case 2: x = sw - 1 - u; y = sh - 1 - v; break;
                case 3: x = sw - 1 - v; y = u; break;          // clockwise 270
                default: break;
                }
                d[u] = s[static_cast<std::size_t>(y) * static_cast<std::size_t>(sw) + static_cast<std::size_t>(x)];
            }
        }
    });
}

} // namespace detail
} // namespace lmb
