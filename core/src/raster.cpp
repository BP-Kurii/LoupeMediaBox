// A scanline rasterizer for vector masks and overlays: 16 sub-scanlines per pixel row,
// exact horizontal coverage, an active edge list, nonzero and even-odd fill rules.

#include "raster.h"

#include <algorithm>
#include <cmath>

namespace lmb::detail {

namespace {
struct Edge {
    double x0, y0, y1, dxdy;
    int dir; // +1 downwards, -1 upwards
};
constexpr int kSubY = 16; // sub-scanlines per pixel row; horizontally the coverage is exact
} // namespace

std::vector<std::uint8_t> rasterizePolygons(const std::vector<std::vector<PointF>>& polygons, FillRule rule, int width,
                                            int height) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(height, 0)), 0);
    if (width <= 0 || height <= 0)
        return out;

    std::vector<Edge> edges;
    for (const auto& poly : polygons) {
        for (std::size_t i = 0; i < poly.size(); ++i) {
            const PointF a = poly[i], b = poly[(i + 1) % poly.size()];
            if (a.y == b.y || !std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y))
                continue; // horizontal edges never cross a scanline
            const PointF top = a.y < b.y ? a : b, bottom = a.y < b.y ? b : a;
            if (bottom.y <= 0.0 || top.y >= height)
                continue;
            edges.push_back({top.x, top.y, bottom.y, (bottom.x - top.x) / (bottom.y - top.y), a.y < b.y ? 1 : -1});
        }
    }
    if (edges.empty())
        return out;
    std::sort(edges.begin(), edges.end(), [](const Edge& l, const Edge& r) { return l.y0 < r.y0; });

    const auto W = static_cast<std::size_t>(width);
    std::vector<float> cover(W + 1), full(W + 1);
    std::vector<const Edge*> active;
    std::vector<std::pair<double, int>> crossings;
    std::size_t next = 0;
    const double top = std::floor(edges.front().y0); // (huge for damaged paths)
    const int firstRow = top >= 0.0 ? (top < height ? static_cast<int>(top) : height) : 0;
    constexpr float w = 1.0f / kSubY;

    for (int y = firstRow; y < height; ++y) {
        if (active.empty() && next >= edges.size())
            break;
        std::fill(cover.begin(), cover.end(), 0.0f);
        std::fill(full.begin(), full.end(), 0.0f);
        bool any = false;
        for (int sy = 0; sy < kSubY; ++sy) {
            const double scan = y + (sy + 0.5) / kSubY;
            while (next < edges.size() && edges[next].y0 <= scan)
                active.push_back(&edges[next++]);
            active.erase(std::remove_if(active.begin(), active.end(), [scan](const Edge* e) { return e->y1 <= scan; }), active.end());
            crossings.clear();
            for (const Edge* e : active)
                if (scan >= e->y0)
                    crossings.push_back({e->x0 + (scan - e->y0) * e->dxdy, e->dir});
            if (crossings.size() < 2)
                continue;
            std::sort(crossings.begin(), crossings.end());
            int winding = 0;
            for (std::size_t i = 0; i + 1 < crossings.size(); ++i) {
                winding += crossings[i].second;
                const bool inside = rule == FillRule::NonZero ? winding != 0 : (winding & 1) != 0;
                if (!inside)
                    continue;
                const double xa = std::clamp(crossings[i].first, 0.0, static_cast<double>(width));
                const double xb = std::clamp(crossings[i + 1].first, 0.0, static_cast<double>(width));
                if (xb <= xa)
                    continue;
                any = true;
                const auto ia = static_cast<std::size_t>(xa), ib = static_cast<std::size_t>(xb);
                if (ia == ib) {
                    cover[ia] += static_cast<float>(xb - xa) * w;
                } else {
                    cover[ia] += static_cast<float>(static_cast<double>(ia + 1) - xa) * w;
                    full[ia + 1] += w;
                    full[ib] -= w;
                    cover[ib] += static_cast<float>(xb - static_cast<double>(ib)) * w;
                }
            }
        }
        if (!any)
            continue;
        std::uint8_t* row = &out[static_cast<std::size_t>(y) * W];
        float run = 0.0f;
        for (std::size_t x = 0; x < W; ++x) {
            run += full[x];
            const float c = std::min(1.0f, cover[x] + run);
            row[x] = static_cast<std::uint8_t>(std::lround(std::max(0.0f, c) * 255.0f));
        }
    }
    return out;
}

std::vector<std::uint8_t> rasterizePath(const VectorPath& path, FillRule rule, int width, int height) {
    return rasterizePolygons(path.toPolygons(0.1), rule, width, height);
}

} // namespace lmb::detail
