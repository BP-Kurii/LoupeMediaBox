// Layer transforms (lmb/transform.h).

#include <algorithm>
#include <cmath>

#include "box_impl.h"

namespace lmb {

Affine Affine::rotation(double deg) {
    double r = std::fmod(deg, 360.0);
    if (r < 0)
        r += 360.0;
    // exact quarter turns (no 6e-17 dust: axis-aligned stays axis-aligned)
    if (r == 0.0) return {1, 0, 0, 1, 0, 0};
    if (r == 90.0) return {0, 1, -1, 0, 0, 0};
    if (r == 180.0) return {-1, 0, 0, -1, 0, 0};
    if (r == 270.0) return {0, -1, 1, 0, 0, 0};
    const double t = r * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(t), sn = std::sin(t);
    // clockwise on screen (y down): x' = x cos - y sin, y' = x sin + y cos
    return {cs, sn, -sn, cs, 0, 0};
}

namespace {
TransformSettings clampTransform(TransformSettings s) {
    auto finite = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    s.x = finite(s.x, 0.0);
    s.y = finite(s.y, 0.0);
    s.scaleX = std::clamp(finite(s.scaleX, 1.0), 1e-4, 1e4);
    s.scaleY = std::clamp(finite(s.scaleY, 1.0), 1e-4, 1e4);
    double a = std::fmod(finite(s.angle, 0.0), 360.0);
    if (a > 180.0) a -= 360.0;
    if (a <= -180.0) a += 360.0;
    s.angle = a;
    return s;
}

template <class T>
Property<T> transformProperty(Layer& l, TransformSettings& s, T TransformSettings::*member) {
    return Property<T>([&s, member]() -> const T& { return s.*member; },
                       [&l, &s, member](const T& v) {
                           TransformSettings n = s;
                           n.*member = v;
                           l.transform.setSettings(n);
                       });
}
} // namespace

LayerTransform::LayerTransform(Layer& l)
    : x(transformProperty(l, l.transform_, &TransformSettings::x)),
      y(transformProperty(l, l.transform_, &TransformSettings::y)),
      scaleX(transformProperty(l, l.transform_, &TransformSettings::scaleX)),
      scaleY(transformProperty(l, l.transform_, &TransformSettings::scaleY)),
      angle(transformProperty(l, l.transform_, &TransformSettings::angle)),
      flipHorizontal(transformProperty(l, l.transform_, &TransformSettings::flipHorizontal)),
      flipVertical(transformProperty(l, l.transform_, &TransformSettings::flipVertical)),
      layer_(l) {}

TransformSettings LayerTransform::settings() const { return layer_.transform_; }

void LayerTransform::setSettings(const TransformSettings& s) {
    const TransformSettings n = clampTransform(s);
    if (n == layer_.transform_)
        return;
    layer_.transform_ = n;
    layer_.transformChanged();
}

void LayerTransform::reset() { setSettings(TransformSettings{}); }
bool LayerTransform::isIdentity() const { return layer_.transform_ == TransformSettings{}; }

void LayerTransform::moveBy(double dx, double dy) {
    TransformSettings s = layer_.transform_;
    s.x += dx;
    s.y += dy;
    setSettings(s);
}

void LayerTransform::resizeTo(double width, double height) {
    const Size sz = layer_.size();
    if (sz.isEmpty() || !(width > 0) || !(height > 0))
        return;
    TransformSettings s = layer_.transform_;
    s.scaleX = width / sz.width;
    s.scaleY = height / sz.height;
    setSettings(s);
}

Affine LayerTransform::matrix() const {
    const TransformSettings& s = layer_.transform_;
    const Size sz = layer_.size();
    const double w = sz.width, h = sz.height;
    // p - c, then F * S, then R, then + (x, y) + (sx w / 2, sy h / 2)
    Affine m = Affine::translation(-w / 2.0, -h / 2.0);
    m = m.then(Affine::scaling((s.flipHorizontal ? -1.0 : 1.0) * s.scaleX, (s.flipVertical ? -1.0 : 1.0) * s.scaleY));
    m = m.then(Affine::rotation(s.angle));
    m = m.then(Affine::translation(s.x + s.scaleX * w / 2.0, s.y + s.scaleY * h / 2.0));
    if (s == TransformSettings{})
        return Affine{}; // exactly the identity
    return m;
}

PointF LayerTransform::mapToDocument(PointF p) const { return matrix().map(p); }
PointF LayerTransform::mapFromDocument(PointF p) const { return matrix().inverted().map(p); }

RectF LayerTransform::bounds() const {
    const Size sz = layer_.size();
    return matrix().mapRect({0, 0, static_cast<double>(sz.width), static_cast<double>(sz.height)});
}

void Layer::transformChanged() {
    ++renderVersion_;
    ++viewBumps_; // (the layer style's effects are in layer pixels)
    d_.box.onLayerTransformChange.notify(*this);
    d_.contentChanged(); // (the layers' union while there is no document) + repaint
}

} // namespace lmb
