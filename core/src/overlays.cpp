// box.overlays (lmb/overlays.h).

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "box_impl.h"
#include "flatten.h"
#include "panel/canvas.h"

namespace lmb {

namespace detail {

struct OverlayState {
    enum class Kind { None, Path, Text, Picture } kind = Kind::None;
    bool visible = true;
    int z = 0;
    std::uint64_t order = 0;
    OverlaySpace space = OverlaySpace::Image;
    double opacity = 1.0;
    Color stroke = Color::fromRgb(255, 255, 255);
    double strokeWidth = 1.0;
    Color fill = Color::fromRgba(0, 0, 0, 0);
    bool antialiased = true;
    double dashLength = 0.0, dashOffset = 0.0, dashSpeed = 0.0;
    Color gap = Color::fromRgba(0, 0, 0, 0);
    double blinkInterval = 0.0, blinkStart = 0.0;
    mutable long long blinkPhase = 0; // the phase last drawn (tick redraws when it changes)
    VectorPath path;
    std::string text;
    PointF anchor;
    double textSize = 12.0;
    double textOffsetX = 0.0, textOffsetY = 0.0;
    OverlayAlign align = OverlayAlign::Left;
    double padding = 4.0;
    bool keepInView = false;
    Image picture;
    RectF where;
};

} // namespace detail

namespace {
template <class T>
Property<T> overlayProperty(detail::BoxImpl& d, detail::OverlayState& s, T detail::OverlayState::*member) {
    return Property<T>([&s, member]() -> const T& { return s.*member; },
                       [&d, &s, member](const T& v) {
                           s.*member = v;
                           d.requestUpdate();
                           d.box.onTickRequest.notify(); // (moving dashes start ticking)
                       });
}
Property<double> overlayNumber(detail::BoxImpl& d, detail::OverlayState& s, double detail::OverlayState::*member, double lo, double hi) {
    return Property<double>([&s, member]() -> const double& { return s.*member; },
                            [&d, &s, member, lo, hi](const double& v) {
                                if (!std::isfinite(v))
                                    return;
                                s.*member = std::clamp(v, lo, hi);
                                d.requestUpdate();
                                d.box.onTickRequest.notify();
                            });
}
} // namespace

Overlay::Overlay(detail::BoxImpl& d)
    : d_(d),
      s_(std::make_unique<detail::OverlayState>()),
      visible(overlayProperty(d, *s_, &detail::OverlayState::visible)),
      z(overlayProperty(d, *s_, &detail::OverlayState::z)),
      space(overlayProperty(d, *s_, &detail::OverlayState::space)),
      opacity(overlayNumber(d, *s_, &detail::OverlayState::opacity, 0.0, 1.0)),
      strokeColor(overlayProperty(d, *s_, &detail::OverlayState::stroke)),
      strokeWidth(overlayNumber(d, *s_, &detail::OverlayState::strokeWidth, 0.0, 1000.0)),
      fillColor(overlayProperty(d, *s_, &detail::OverlayState::fill)),
      antialiased(overlayProperty(d, *s_, &detail::OverlayState::antialiased)),
      dashLength(overlayNumber(d, *s_, &detail::OverlayState::dashLength, 0.0, 10000.0)),
      dashOffset(overlayNumber(d, *s_, &detail::OverlayState::dashOffset, -1e9, 1e9)),
      dashSpeed(overlayNumber(d, *s_, &detail::OverlayState::dashSpeed, -1e6, 1e6)),
      gapColor(overlayProperty(d, *s_, &detail::OverlayState::gap)),
      blinkInterval(overlayNumber(d, *s_, &detail::OverlayState::blinkInterval, 0.0, 60.0)),
      textOffsetX(overlayNumber(d, *s_, &detail::OverlayState::textOffsetX, -1e6, 1e6)),
      textOffsetY(overlayNumber(d, *s_, &detail::OverlayState::textOffsetY, -1e6, 1e6)),
      textAlign(overlayProperty(d, *s_, &detail::OverlayState::align)),
      textPadding(overlayNumber(d, *s_, &detail::OverlayState::padding, 0.0, 1000.0)),
      keepInView(overlayProperty(d, *s_, &detail::OverlayState::keepInView)) {}

Overlay::~Overlay() = default;

void Overlay::restartBlink() {
    s_->blinkStart = d_.now();
    d_.requestUpdate();
}

void Overlay::setPath(const VectorPath& path) {
    s_->kind = detail::OverlayState::Kind::Path;
    s_->path = path;
    restartBlink();
}

void Overlay::setText(const std::string& utf8, PointF anchor, double size) {
    s_->kind = detail::OverlayState::Kind::Text;
    s_->text = utf8;
    s_->anchor = anchor;
    s_->textSize = std::isfinite(size) ? std::clamp(size, 1.0, 500.0) : 12.0;
    restartBlink();
}

void Overlay::setImage(const Image& image, RectF where) {
    s_->kind = detail::OverlayState::Kind::Picture;
    s_->picture = image;
    s_->where = where;
    restartBlink();
}

void Overlay::clear() {
    s_->kind = detail::OverlayState::Kind::None;
    s_->path.clear();
    s_->text.clear();
    s_->picture = Image();
    d_.requestUpdate();
}

Overlays::Overlays(detail::BoxImpl& d) : d_(d) {}

Overlay& Overlays::add() {
    d_.overlayItems.push_back(std::unique_ptr<Overlay>(new Overlay(d_)));
    Overlay& o = *d_.overlayItems.back();
    o.s_->order = ++d_.overlaySerial;
    d_.requestUpdate();
    return o;
}

bool Overlays::remove(const Overlay& overlay) {
    auto& items = d_.overlayItems;
    const auto it = std::find_if(items.begin(), items.end(), [&](const auto& p) { return p.get() == &overlay; });
    if (it == items.end())
        return false;
    items.erase(it);
    d_.requestUpdate();
    return true;
}

void Overlays::clear() {
    if (d_.overlayItems.empty())
        return;
    d_.overlayItems.clear();
    d_.requestUpdate();
}

std::size_t Overlays::count() const { return d_.overlayItems.size(); }

Overlay& Overlays::operator[](std::size_t index) {
    if (index >= d_.overlayItems.size())
        throw std::out_of_range("overlay index out of range");
    return *d_.overlayItems[index];
}

namespace detail {

namespace {

// the pieces of the contours that are "on" for a dash pattern (on = off = len)
VectorPath dashes(const std::vector<FlatContour>& contours, double len, double phase) {
    VectorPath out;
    const double period = 2 * len;
    for (const FlatContour& c : contours) {
        std::vector<PointF> pts = c.points;
        if (c.closed && !pts.empty())
            pts.push_back(pts.front());
        double along = std::fmod(phase, period);
        if (along < 0)
            along += period;
        bool drawing = false;
        for (std::size_t i = 1; i < pts.size(); ++i) {
            const PointF a = pts[i - 1], b = pts[i];
            const double seg = std::hypot(b.x - a.x, b.y - a.y);
            double done = 0;
            while (done < seg) {
                const double inPeriod = std::fmod(along, period);
                const bool on = inPeriod < len;
                const double left = (on ? len : period) - inPeriod; // to the next switch
                const double step = std::min(left, seg - done);
                const double t0 = done / seg, t1 = (done + step) / seg;
                if (on) {
                    const PointF p0{a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0};
                    const PointF p1{a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1};
                    if (!drawing)
                        out.moveTo(p0.x, p0.y);
                    out.lineTo(p1.x, p1.y);
                    drawing = true;
                } else {
                    drawing = false;
                }
                done += step;
                along += step;
                if (step == left)
                    drawing = false; // (on -> off: the piece ends; off -> on: a new one starts)
            }
        }
    }
    return out;
}

VectorPath fromContours(const std::vector<FlatContour>& contours) {
    VectorPath p;
    for (const FlatContour& c : contours) {
        if (c.points.empty())
            continue;
        p.moveTo(c.points[0].x, c.points[0].y);
        for (std::size_t i = 1; i < c.points.size(); ++i)
            p.lineTo(c.points[i].x, c.points[i].y);
        if (c.closed)
            p.close();
    }
    return p;
}
} // namespace

namespace {
// the blink phase at time t: even = shown
long long blinkPhaseAt(const OverlayState& s, double t) {
    return s.blinkInterval > 0.0 ? static_cast<long long>(std::floor(std::max(0.0, t - s.blinkStart) / s.blinkInterval)) : 0;
}
bool dashesMoving(const OverlayState& s) {
    return s.visible && s.dashSpeed != 0.0 && s.dashLength > 0.0 && s.kind == OverlayState::Kind::Path;
}
bool blinking(const OverlayState& s) { return s.visible && s.blinkInterval > 0.0 && s.kind != OverlayState::Kind::None; }
} // namespace

bool BoxImpl::overlaysAnimating() const {
    return std::any_of(overlayItems.begin(), overlayItems.end(), [](const auto& o) { return dashesMoving(*o->s_) || blinking(*o->s_); });
}

bool BoxImpl::overlaysChanged() const {
    const double t = now();
    return std::any_of(overlayItems.begin(), overlayItems.end(), [t](const auto& o) {
        const OverlayState& s = *o->s_;
        return dashesMoving(s) || (blinking(s) && blinkPhaseAt(s, t) != s.blinkPhase);
    });
}

void BoxImpl::drawHostOverlays(const RenderTarget& t) const {
    if (!t.data || overlayItems.empty())
        return;
    std::vector<const OverlayState*> order;
    const double t0 = now();
    for (const auto& o : overlayItems) {
        const OverlayState& s = *o->s_;
        if (!s.visible || s.kind == OverlayState::Kind::None)
            continue;
        s.blinkPhase = blinkPhaseAt(s, t0);
        if (s.blinkPhase % 2 == 0) // (blinking: hidden in the odd phases)
            order.push_back(&s);
    }
    std::stable_sort(order.begin(), order.end(), [](const OverlayState* a, const OverlayState* b) {
        return a->z != b->z ? a->z < b->z : a->order < b->order;
    });
    const double u = devicePixelRatio, f = factor;
    for (const OverlayState* sp : order) {
        const OverlayState& s = *sp;
        auto map = [&](PointF p) -> PointF {
            return s.space == OverlaySpace::Image ? PointF{offsetX + p.x * f, offsetY + p.y * f} : p;
        };
        panel::Canvas cv(t, std::clamp(s.opacity, 0.0, 1.0));
        if (s.kind == OverlayState::Kind::Path) {
            VectorPath mapped;
            for (const VectorPath::Element& e : s.path.elements()) {
                const PointF a = map(e.p[0]), b = map(e.p[1]), c = map(e.p[2]);
                switch (e.command) {
                case VectorPath::Command::MoveTo: mapped.moveTo(a.x, a.y); break;
                case VectorPath::Command::LineTo: mapped.lineTo(a.x, a.y); break;
                case VectorPath::Command::QuadTo: mapped.quadTo(a.x, a.y, b.x, b.y); break;
                case VectorPath::Command::CubicTo: mapped.cubicTo(a.x, a.y, b.x, b.y, c.x, c.y); break;
                case VectorPath::Command::Close: mapped.close(); break;
                }
            }
            std::vector<FlatContour> contours = flattenPath(mapped, 0.25);
            const double w = s.strokeWidth * u;
            if (!s.antialiased) // crisp: the lines on pixel centers (odd widths) or edges (even)
                for (FlatContour& c : contours)
                    for (PointF& p : c.points) {
                        const double half = std::fmod(std::max(1.0, std::round(w)), 2.0) == 1.0 ? 0.5 : 0.0;
                        p = {std::floor(p.x) + half, std::floor(p.y) + half};
                    }
            const VectorPath shape = fromContours(contours);
            if (s.fill.a > 0)
                cv.fill(shape, s.fill);
            if (w <= 0 || s.stroke.a == 0)
                continue;
            if (s.dashLength <= 0) {
                cv.stroke(shape, w, s.stroke, false);
                continue;
            }
            if (s.gap.a > 0)
                cv.stroke(shape, w, s.gap, false);
            const double len = s.dashLength * u;
            cv.stroke(dashes(contours, len, (s.dashOffset + s.dashSpeed * t0) * u), w, s.stroke, false);
        } else if (s.kind == OverlayState::Kind::Text) {
            const double size = s.textSize * u, pad = s.padding * u;
            const double tw = panel::Canvas::textWidth(s.text, size);
            const PointF a = map(s.anchor);
            double x = a.x + s.textOffsetX * u, baseline = a.y + s.textOffsetY * u;
            if (s.align == OverlayAlign::Center)
                x -= tw / 2;
            else if (s.align == OverlayAlign::Right)
                x -= tw;
            const double ascent = size * 0.78, descent = size * 0.25;
            if (s.keepInView) {
                x = std::clamp(x, pad, std::max(pad, t.width - tw - pad));
                baseline = std::clamp(baseline, ascent + pad, std::max(ascent + pad, t.height - descent - pad));
            }
            if (s.fill.a > 0) {
                VectorPath chip;
                chip.addRect({x - pad, baseline - ascent - pad, tw + 2 * pad, ascent + descent + 2 * pad});
                cv.fill(chip, s.fill);
            }
            if (s.stroke.a > 0)
                cv.text(s.text, x, baseline, size, s.stroke);
        } else if (s.kind == OverlayState::Kind::Picture && !s.picture.isNull() && !s.where.isEmpty()) {
            // nearest, over the target (premultiplied)
            const PointF p0 = map({s.where.x, s.where.y}), p1 = map({s.where.right(), s.where.bottom()});
            const double x0 = std::min(p0.x, p1.x), x1 = std::max(p0.x, p1.x), y0 = std::min(p0.y, p1.y), y1 = std::max(p0.y, p1.y);
            const int ix0 = std::max(0, static_cast<int>(std::floor(x0))), ix1 = std::min(t.width, static_cast<int>(std::ceil(x1)));
            const int iy0 = std::max(0, static_cast<int>(std::floor(y0))), iy1 = std::min(t.height, static_cast<int>(std::ceil(y1)));
            const auto alpha = static_cast<std::uint32_t>(std::lround(std::clamp(s.opacity, 0.0, 1.0) * 256));
            const double sx = s.picture.width() / (x1 - x0), sy = s.picture.height() / (y1 - y0);
            for (int y = iy0; y < iy1; ++y) {
                const double v = (y + 0.5 - y0) * sy;
                if (v < 0 || v >= s.picture.height())
                    continue;
                const std::uint8_t* src = s.picture.scanLine(static_cast<int>(v));
                std::uint8_t* dst = t.data + static_cast<std::size_t>(y) * static_cast<std::size_t>(t.stride);
                for (int x = ix0; x < ix1; ++x) {
                    const double uu = (x + 0.5 - x0) * sx;
                    if (uu < 0 || uu >= s.picture.width())
                        continue;
                    const std::uint8_t* sp2 = src + static_cast<std::size_t>(uu) * 4u;
                    if (sp2[3] == 0)
                        continue;
                    std::uint8_t* d = dst + static_cast<std::size_t>(x) * 4u;
                    const std::uint32_t sa = (sp2[3] * alpha) >> 8, inv = 255u - sa;
                    for (int k = 0; k < 4; ++k)
                        d[k] = static_cast<std::uint8_t>(((sp2[k] * alpha) >> 8) + (d[k] * inv + 127u) / 255u);
                }
            }
        }
    }
}

} // namespace detail
} // namespace lmb
