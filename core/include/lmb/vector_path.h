#pragma once

// A vector outline (used for vector masks; later also for editing overlays).
// Coordinates are image pixels.

#include <cstdint>
#include <vector>

#include "lmb/export.h"
#include "lmb/types.h"

namespace lmb {

enum class FillRule : std::uint8_t { NonZero, EvenOdd };

class LMB_API VectorPath {
public:
    enum class Command : std::uint8_t { MoveTo, LineTo, QuadTo, CubicTo, Close };
    struct Element {
        Command command;
        PointF p[3]; // MoveTo/LineTo: p[0]; QuadTo: control p[0], end p[1]; CubicTo: p[0], p[1], end p[2]
    };

    VectorPath& moveTo(double x, double y);
    VectorPath& lineTo(double x, double y);
    VectorPath& quadTo(double cx, double cy, double x, double y);
    VectorPath& cubicTo(double c1x, double c1y, double c2x, double c2y, double x, double y);
    VectorPath& close();

    // Closed shapes as their own contours.
    VectorPath& addRect(const RectF& r);
    VectorPath& addEllipse(const RectF& bounds);
    VectorPath& addRoundedRect(const RectF& r, double radius);
    VectorPath& addPolygon(const std::vector<PointF>& points);

    bool isEmpty() const { return elements_.empty(); }
    const std::vector<Element>& elements() const { return elements_; }
    RectF bounds() const; // of all points incl. control points
    void clear() { elements_.clear(); }

    // Curves flattened to closed polygons (tolerance in pixels).
    std::vector<std::vector<PointF>> toPolygons(double tolerance = 0.2) const;

private:
    std::vector<Element> elements_;
};

} // namespace lmb
