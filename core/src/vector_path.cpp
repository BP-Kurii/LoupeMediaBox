// VectorPath: move/line/curve/close commands for masks and overlays, and their bounds.

#include "lmb/vector_path.h"

#include <algorithm>
#include <cmath>

#include "flatten.h"

namespace lmb {

VectorPath& VectorPath::moveTo(double x, double y) {
    elements_.push_back({Command::MoveTo, {{x, y}, {}, {}}});
    return *this;
}
VectorPath& VectorPath::lineTo(double x, double y) {
    elements_.push_back({Command::LineTo, {{x, y}, {}, {}}});
    return *this;
}
VectorPath& VectorPath::quadTo(double cx, double cy, double x, double y) {
    elements_.push_back({Command::QuadTo, {{cx, cy}, {x, y}, {}}});
    return *this;
}
VectorPath& VectorPath::cubicTo(double c1x, double c1y, double c2x, double c2y, double x, double y) {
    elements_.push_back({Command::CubicTo, {{c1x, c1y}, {c2x, c2y}, {x, y}}});
    return *this;
}
VectorPath& VectorPath::close() {
    elements_.push_back({Command::Close, {}});
    return *this;
}

VectorPath& VectorPath::addRect(const RectF& r) {
    return moveTo(r.x, r.y).lineTo(r.right(), r.y).lineTo(r.right(), r.bottom()).lineTo(r.x, r.bottom()).close();
}

VectorPath& VectorPath::addEllipse(const RectF& b) {
    // Four cubic arcs; k makes them deviate < 0.03 % from a true ellipse.
    constexpr double k = 0.5522847498307936;
    const double cx = b.x + b.width / 2, cy = b.y + b.height / 2, rx = b.width / 2, ry = b.height / 2;
    moveTo(cx + rx, cy);
    cubicTo(cx + rx, cy + k * ry, cx + k * rx, cy + ry, cx, cy + ry);
    cubicTo(cx - k * rx, cy + ry, cx - rx, cy + k * ry, cx - rx, cy);
    cubicTo(cx - rx, cy - k * ry, cx - k * rx, cy - ry, cx, cy - ry);
    cubicTo(cx + k * rx, cy - ry, cx + rx, cy - k * ry, cx + rx, cy);
    return close();
}

VectorPath& VectorPath::addRoundedRect(const RectF& r, double radius) {
    const double rad = std::clamp(radius, 0.0, std::min(r.width, r.height) / 2);
    if (rad <= 0.0)
        return addRect(r);
    constexpr double k = 0.5522847498307936;
    const double c = rad * (1 - k);
    moveTo(r.x + rad, r.y);
    lineTo(r.right() - rad, r.y);
    cubicTo(r.right() - c, r.y, r.right(), r.y + c, r.right(), r.y + rad);
    lineTo(r.right(), r.bottom() - rad);
    cubicTo(r.right(), r.bottom() - c, r.right() - c, r.bottom(), r.right() - rad, r.bottom());
    lineTo(r.x + rad, r.bottom());
    cubicTo(r.x + c, r.bottom(), r.x, r.bottom() - c, r.x, r.bottom() - rad);
    lineTo(r.x, r.y + rad);
    cubicTo(r.x, r.y + c, r.x + c, r.y, r.x + rad, r.y);
    return close();
}

VectorPath& VectorPath::addPolygon(const std::vector<PointF>& points) {
    if (points.size() < 2)
        return *this;
    moveTo(points[0].x, points[0].y);
    for (std::size_t i = 1; i < points.size(); ++i)
        lineTo(points[i].x, points[i].y);
    return close();
}

RectF VectorPath::bounds() const {
    bool first = true;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    auto add = [&](PointF p) {
        if (first) {
            x0 = x1 = p.x;
            y0 = y1 = p.y;
            first = false;
        }
        x0 = std::min(x0, p.x);
        y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x);
        y1 = std::max(y1, p.y);
    };
    for (const Element& e : elements_) {
        const int n = e.command == Command::CubicTo ? 3 : e.command == Command::QuadTo ? 2 : e.command == Command::Close ? 0 : 1;
        for (int i = 0; i < n; ++i)
            add(e.p[i]);
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

namespace detail {

std::vector<FlatContour> flattenPath(const VectorPath& path, double tolerance) {
    using Command = VectorPath::Command;
    std::vector<FlatContour> out;
    std::vector<PointF> cur;
    PointF last{};
    PointF start{};
    // tiny tolerances are fine (strokes flatten in user space at high zoom): the segment count per curve is capped
    const double tol = std::max(tolerance, 1e-9);
    auto flush = [&](bool closed) {
        if (!cur.empty())
            out.push_back({std::move(cur), closed});
        cur.clear();
    };
    // Segments so that the deviation from the curve stays below `tol`.
    auto segmentsFor = [&](double hullLength) {
        const double n = std::ceil(std::sqrt(hullLength / (8.0 * tol)) * 2.0); // (NaN or huge for damaged paths)
        return n >= 1.0 ? (n < 4096.0 ? static_cast<int>(n) : 4096) : 1;
    };
    for (const VectorPath::Element& e : path.elements()) {
        switch (e.command) {
        case Command::MoveTo:
            flush(false);
            last = start = e.p[0];
            cur.push_back(last);
            break;
        case Command::LineTo:
            if (cur.empty())
                cur.push_back(last);
            last = e.p[0];
            cur.push_back(last);
            break;
        case Command::QuadTo: {
            if (cur.empty())
                cur.push_back(last);
            const PointF p0 = last, c = e.p[0], p1 = e.p[1];
            const int n = segmentsFor(std::hypot(c.x - p0.x, c.y - p0.y) + std::hypot(p1.x - c.x, p1.y - c.y));
            for (int i = 1; i <= n; ++i) {
                const double t = static_cast<double>(i) / n, u = 1 - t;
                cur.push_back({u * u * p0.x + 2 * u * t * c.x + t * t * p1.x, u * u * p0.y + 2 * u * t * c.y + t * t * p1.y});
            }
            last = p1;
            break;
        }
        case Command::CubicTo: {
            if (cur.empty())
                cur.push_back(last);
            const PointF p0 = last, c1 = e.p[0], c2 = e.p[1], p1 = e.p[2];
            const int n = segmentsFor(std::hypot(c1.x - p0.x, c1.y - p0.y) + std::hypot(c2.x - c1.x, c2.y - c1.y) +
                                      std::hypot(p1.x - c2.x, p1.y - c2.y));
            for (int i = 1; i <= n; ++i) {
                const double t = static_cast<double>(i) / n, u = 1 - t;
                const double a = u * u * u, b = 3 * u * u * t, cc = 3 * u * t * t, d = t * t * t;
                cur.push_back({a * p0.x + b * c1.x + cc * c2.x + d * p1.x, a * p0.y + b * c1.y + cc * c2.y + d * p1.y});
            }
            last = p1;
            break;
        }
        case Command::Close:
            flush(true);
            last = start;
            break;
        }
    }
    flush(false);
    return out;
}

} // namespace detail


std::vector<std::vector<PointF>> VectorPath::toPolygons(double tolerance) const {
    std::vector<std::vector<PointF>> out;
    for (detail::FlatContour& c : detail::flattenPath(*this, tolerance))
        if (c.points.size() >= 3) // open contours are closed implicitly for filling
            out.push_back(std::move(c.points));
    return out;
}

} // namespace lmb
