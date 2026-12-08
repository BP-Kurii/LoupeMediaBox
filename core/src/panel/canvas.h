#pragma once

// Anti-aliased drawing onto a premultiplied BGRA render target for the
// built-in control panel: filled paths (solid or vertical
// gradient), strokes and text (own font engine, or built-in segment digits
// when no font is installed). Everything is blended source-over, scaled by a
// global alpha (fade and panel opacity).

#include <string>

#include "lmb/types.h"
#include "lmb/loupe_media_box.h"
#include "lmb/vector_path.h"

namespace lmb::detail::panel {

class Canvas {
public:
    // Drawing coordinates (ox, oy) land on the target's pixel (0, 0).
    Canvas(const RenderTarget& target, double alpha, double ox = 0, double oy = 0) : t_(target), alpha_(alpha), ox_(ox), oy_(oy) {}

    void fill(const VectorPath& path, Color c);
    // A vertical gradient from `top` (at y0) to `bottom` (at y1).
    void fillGradient(const VectorPath& path, Color top, Color bottom, double y0, double y1);
    void stroke(const VectorPath& path, double width, Color c, bool roundCaps = true);

    // Text with its baseline at y; returns the advance width.
    double text(const std::string& utf8, double x, double baseline, double size, Color c);
    static double textWidth(const std::string& utf8, double size);
    // The outline of the same text (a dark edge under text() for any background).
    void strokeText(const std::string& utf8, double x, double baseline, double size, double width, Color c);

private:
    template <class ColorAt>
    void fillPolygons(const std::vector<std::vector<PointF>>& polygons, ColorAt colorAt);

    RenderTarget t_; // by value: callers may pass a temporary
    double alpha_;
    double ox_, oy_;
};

} // namespace lmb::detail::panel
