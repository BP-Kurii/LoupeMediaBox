#pragma once

// Anti-aliased drawing onto a premultiplied BGRA RenderTarget (the core's own
// rasterizer and font engine, the one the built-in control panel uses): filled
// paths (solid or vertical gradient), strokes and text. Blended source-over,
// scaled by a global alpha. For IControlPanel implementations and overlays.

#include <string>

#include "lmb/export.h"
#include "lmb/types.h"
#include "lmb/vector_path.h"

namespace lmb {

struct RenderTarget;

class LMB_API Painter {
public:
    // Drawing coordinates (originX, originY) land on the target's pixel (0, 0).
    explicit Painter(const RenderTarget& target, double alpha = 1.0, double originX = 0.0, double originY = 0.0);
    ~Painter();
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    void fill(const VectorPath& path, Color color);
    // A vertical gradient from `top` (at y0) to `bottom` (at y1).
    void fillGradient(const VectorPath& path, Color top, Color bottom, double y0, double y1);
    void stroke(const VectorPath& path, double width, Color color, bool roundCaps = true);
    // Text with its baseline at y (UTF-8, installed fonts or built-in digits); returns the advance.
    double text(const std::string& utf8, double x, double baseline, double size, Color color);
    static double textWidth(const std::string& utf8, double size);
    // The text's outline (a dark edge under text() for any background).
    void strokeText(const std::string& utf8, double x, double baseline, double size, double width, Color color);

private:
    struct Impl;
    Impl* d_;
};

} // namespace lmb
