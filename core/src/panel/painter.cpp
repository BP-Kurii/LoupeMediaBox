// lmb::Painter: the public face of the panel canvas (lmb/painter.h).

#include "lmb/painter.h"

#include "panel/canvas.h"

namespace lmb {

struct Painter::Impl {
    detail::panel::Canvas canvas;
};

Painter::Painter(const RenderTarget& target, double alpha, double originX, double originY)
    : d_(new Impl{detail::panel::Canvas(target, alpha, originX, originY)}) {}
Painter::~Painter() { delete d_; }

void Painter::fill(const VectorPath& path, Color color) { d_->canvas.fill(path, color); }
void Painter::fillGradient(const VectorPath& path, Color top, Color bottom, double y0, double y1) {
    d_->canvas.fillGradient(path, top, bottom, y0, y1);
}
void Painter::stroke(const VectorPath& path, double width, Color color, bool roundCaps) { d_->canvas.stroke(path, width, color, roundCaps); }
double Painter::text(const std::string& utf8, double x, double baseline, double size, Color color) {
    return d_->canvas.text(utf8, x, baseline, size, color);
}
double Painter::textWidth(const std::string& utf8, double size) { return detail::panel::Canvas::textWidth(utf8, size); }
void Painter::strokeText(const std::string& utf8, double x, double baseline, double size, double width, Color color) {
    d_->canvas.strokeText(utf8, x, baseline, size, width, color);
}

} // namespace lmb
