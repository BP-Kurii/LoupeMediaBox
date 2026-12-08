#pragma once

// Geometry helpers for the SVG renderer: affine transforms, number/path-data
// parsing (incl. arcs), and stroking (joins, caps, dashes) to polygons.

#include <string_view>
#include <vector>

#include "lmb/vector_path.h"

namespace lmb::detail::svg {

struct Affine {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; // x' = a x + c y + e, y' = b x + d y + f

    PointF map(PointF p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    // (this * o)(p) = this(o(p))
    Affine operator*(const Affine& o) const {
        return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.e + c * o.f + e, b * o.e + d * o.f + f};
    }
    double det() const { return a * d - b * c; }
    Affine inverse() const;
    double meanScale() const; // sqrt(|det|): how lengths scale on average

    static Affine translate(double x, double y) { return {1, 0, 0, 1, x, y}; }
    static Affine scale(double sx, double sy) { return {sx, 0, 0, sy, 0, 0}; }
};

// Skips whitespace and at most one comma.
void skipSeparators(std::string_view& s);
// Reads a number (locale independent): [+-]digits[.digits][e[+-]digits]. false if none.
bool readNumber(std::string_view& s, double& v);
// "translate(...) rotate(...) ..." -> the product. false on syntax errors (identity then).
bool parseTransform(std::string_view s, Affine& out);
// SVG path data -> path in user units. Stops at the first error (as browsers do).
VectorPath parsePathData(std::string_view s);
// The path with every point mapped by `t` (Bezier curves stay exact under affine maps).
VectorPath transformPath(const VectorPath& p, const Affine& t);
// Adds an elliptical arc (SVG endpoint form) from `from` as cubic curves.
void arcTo(VectorPath& path, PointF from, double rx, double ry, double angleDeg, bool largeArc, bool sweep, PointF to);

enum class LineCap { Butt, Round, Square };
enum class LineJoin { Miter, Round, Bevel };

struct StrokeStyle {
    double width = 1.0;
    LineCap cap = LineCap::Butt;
    LineJoin join = LineJoin::Miter;
    double miterLimit = 4.0;
    std::vector<double> dashes; // empty: solid
    double dashOffset = 0.0;
};

// The stroke outline of `path` as polygons that all have positive
// orientation, so filling them NonZero gives their union. `tolerance` is in
// path units (flattening and round joins/caps).
std::vector<std::vector<PointF>> strokeToPolygons(const VectorPath& path, const StrokeStyle& style, double tolerance);

} // namespace lmb::detail::svg
