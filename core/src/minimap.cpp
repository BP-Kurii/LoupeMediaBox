// The minimap (lmb/minimap.h): layout, mouse and drawing. The picture comes
// from minimapPicture() (loupe_media_box.cpp), rendered again only when the
// layers change; everything else is drawn with the panel's Canvas.

#include <algorithm>
#include <cmath>

#include "box_impl.h"
#include "panel/canvas.h"
#include "panel/panel_view.h"

namespace lmb {

namespace detail {

namespace {
VectorPath roundRect(const RectF& r, double radius) {
    VectorPath p;
    p.addRoundedRect(r, radius);
    return p;
}
VectorPath rectPath(const RectF& r) {
    VectorPath p;
    p.addRect(r);
    return p;
}
} // namespace

BoxImpl::MinimapLayout BoxImpl::minimapLayout() const {
    MinimapLayout l;
    const Size content = contentSize();
    if (!minimap.visible || content.isEmpty() || viewport.isEmpty())
        return l;
    if (minimap.autoHide) { // the whole image is in view: nothing to navigate
        const PointF a = widgetToImage({0.0, 0.0});
        const PointF b = widgetToImage({static_cast<double>(viewport.width), static_cast<double>(viewport.height)});
        constexpr double kEps = 0.5;
        if (a.x <= kEps && a.y <= kEps && b.x >= content.width - kEps && b.y >= content.height - kEps)
            return l;
    }
    const double u = devicePixelRatio;
    const double margin = 10 * u, pad = 4 * u;
    const double side = std::max(16.0, minimap.size * u);
    l.scale = side / std::max(content.width, content.height);
    const double mw = std::max(8.0, std::round(content.width * l.scale));
    const double mh = std::max(8.0, std::round(content.height * l.scale));
    const double sliderH = minimap.zoomSlider ? 18 * u : 0.0;
    const double fw = mw + 2 * pad, fh = mh + 2 * pad + sliderH;
    // in the free area (pinned dock areas take the rest); in a bottom corner the minimap
    // stays above the panel (also while the panel is faded out)
    const RectF area = freeArea();
    const RectF pa = ui().available() ? ui().area() : RectF{};
    const double bottom = !pa.isEmpty() ? std::min(pa.y, area.bottom()) : area.bottom();
    const bool left = minimap.corner == MinimapCorner::TopLeft || minimap.corner == MinimapCorner::BottomLeft;
    const bool top = minimap.corner == MinimapCorner::TopLeft || minimap.corner == MinimapCorner::TopRight;
    const double x = left ? area.x + margin : area.right() - margin - fw;
    const double y = top ? area.y + margin : bottom - margin - fh;
    if (x < area.x || y < area.y || x + fw > area.right() || y + fh > bottom)
        return l; // no room
    l.shown = true;
    l.frame = {std::round(x), std::round(y), fw, fh};
    l.map = {l.frame.x + pad, l.frame.y + pad, mw, mh};
    if (minimap.zoomSlider)
        l.slider = {l.map.x, l.map.bottom(), mw, sliderH + pad};
    return l;
}

void BoxImpl::setMinimapVisible(bool on) {
    if (on == minimap.visible)
        return;
    minimap.visible = on;
    minimap.drag = MinimapState::Drag::None;
    box.onMinimapVisibilityChange.notify(on);
    requestUpdate();
}

// ---- zoom slider: logarithmic between "fit" (or 100 % for small images) and 16x that

double BoxImpl::sliderFactor(double t) const {
    const double fit = fitFactor();
    const double lo = clampFactor(std::min(fit > 0 ? fit : 1.0, 1.0));
    const double hi = clampFactor(std::max(lo * 16.0, 8.0));
    return clampFactor(lo * std::pow(hi / lo, std::clamp(t, 0.0, 1.0)));
}

double BoxImpl::sliderPosition() const {
    const double lo = sliderFactor(0.0), hi = sliderFactor(1.0);
    if (hi <= lo)
        return 0.0;
    return std::clamp(std::log(factor / lo) / std::log(hi / lo), 0.0, 1.0);
}

// ---- mouse ----------------------------------------------------------------------

bool BoxImpl::minimapPress(const MouseEvent& e) {
    const MinimapLayout l = minimapLayout();
    if (!l.shown || !l.frame.contains(e.position))
        return false;
    if (e.button != MouseButton::Left)
        return true; // used: no pan or marker under the minimap
    auto jump = [&] {
        centerOn({(e.position.x - l.map.x) / l.scale, (e.position.y - l.map.y) / l.scale});
    };
    if (minimap.clickToJump && l.map.contains(e.position)) {
        minimap.drag = MinimapState::Drag::Map;
        jump();
    } else if (l.slider.width > 0 && l.slider.contains(e.position)) {
        minimap.drag = MinimapState::Drag::Slider;
        zoomTo(sliderFactor((e.position.x - l.slider.x) / l.slider.width));
    }
    return true;
}

bool BoxImpl::minimapMove(const MouseEvent& e) {
    if (minimap.drag == MinimapState::Drag::None)
        return false;
    const MinimapLayout l = minimapLayout();
    if (!l.shown) { // auto-hidden while dragging (zoomed out to "fit")
        if (minimap.drag == MinimapState::Drag::Slider)
            return true; // keep the drag until the release
        minimap.drag = MinimapState::Drag::None;
        return false;
    }
    if (minimap.drag == MinimapState::Drag::Map) {
        const double x = std::clamp(e.position.x, l.map.x, l.map.right()), y = std::clamp(e.position.y, l.map.y, l.map.bottom());
        centerOn({(x - l.map.x) / l.scale, (y - l.map.y) / l.scale});
    } else if (l.slider.width > 0) {
        zoomTo(sliderFactor((e.position.x - l.slider.x) / l.slider.width));
    }
    return true;
}

bool BoxImpl::minimapRelease(const MouseEvent& e) {
    if (minimap.drag == MinimapState::Drag::None || e.button != MouseButton::Left)
        return false;
    minimap.drag = MinimapState::Drag::None;
    return true;
}

// ---- drawing --------------------------------------------------------------------

void BoxImpl::drawMinimap(const RenderTarget& target) const {
    const MinimapLayout l = minimapLayout();
    if (!l.shown || target.data == nullptr)
        return;
    const double u = devicePixelRatio;
    const double alpha = std::clamp(minimap.opacity, 0.0, 1.0);
    if (alpha <= 0.0)
        return;
    panel::Canvas cv(target, alpha);
    cv.fill(roundRect(l.frame, 5 * u), Color::fromRgba(20, 20, 20, 200));

    // the picture, blended in with the opacity; outside the visible part darkened
    const Size psize{static_cast<int>(l.map.width), static_cast<int>(l.map.height)};
    const Image& pic = minimapPicture(psize, l.scale);
    const PointF a = widgetToImage({0.0, 0.0});
    const PointF b = widgetToImage({static_cast<double>(viewport.width), static_cast<double>(viewport.height)});
    const RectF view{a.x * l.scale, a.y * l.scale, (b.x - a.x) * l.scale, (b.y - a.y) * l.scale}; // in picture pixels
    if (!pic.isNull()) {
        const int x0 = static_cast<int>(l.map.x), y0 = static_cast<int>(l.map.y);
        const auto a256 = static_cast<std::uint32_t>(std::lround(alpha * 256.0));
        for (int y = 0; y < pic.height(); ++y) {
            const int ty = y0 + y;
            if (ty < 0 || ty >= target.height)
                continue;
            const std::uint8_t* s = pic.scanLine(y);
            std::uint8_t* d = target.data + static_cast<std::ptrdiff_t>(ty) * target.stride;
            const bool rowInside = y + 0.5 >= view.y && y + 0.5 < view.bottom();
            for (int x = 0; x < pic.width(); ++x) {
                const int tx = x0 + x;
                if (tx < 0 || tx >= target.width)
                    continue;
                const bool inside = rowInside && x + 0.5 >= view.x && x + 0.5 < view.right();
                std::uint32_t k = inside ? a256 : a256 * 150 / 256; // darker outside the view
                std::uint8_t* p = d + tx * 4;
                const std::uint8_t* q = s + x * 4;
                // premultiplied: source (dimmed to k) over the destination, with the box's opacity
                const std::uint32_t sa = q[3] * a256 >> 8;
                for (int c = 0; c < 3; ++c)
                    p[c] = static_cast<std::uint8_t>((q[c] * k >> 8) + (p[c] * (256 - sa) >> 8));
                p[3] = static_cast<std::uint8_t>(sa + (p[3] * (256 - sa) >> 8));
            }
        }
    }
    // the frame of the visible part
    RectF vr{l.map.x + view.x, l.map.y + view.y, view.width, view.height};
    const double x1 = std::clamp(vr.x, l.map.x, l.map.right()), y1 = std::clamp(vr.y, l.map.y, l.map.bottom());
    const double x2 = std::clamp(vr.right(), l.map.x, l.map.right()), y2 = std::clamp(vr.bottom(), l.map.y, l.map.bottom());
    if (x2 > x1 && y2 > y1) {
        const RectF r{x1 + 0.75 * u, y1 + 0.75 * u, std::max(1.0, x2 - x1 - 1.5 * u), std::max(1.0, y2 - y1 - 1.5 * u)};
        cv.stroke(rectPath(r), 3.0 * u, Color::fromRgba(0, 0, 0, 170), false);
        cv.stroke(rectPath(r), 1.4 * u, Color::fromRgb(255, 210, 63), false);
    }
    // the zoom slider
    if (l.slider.width > 0) {
        const double cy = l.slider.y + l.slider.height / 2;
        VectorPath track;
        track.moveTo(l.slider.x + 5 * u, cy).lineTo(l.slider.right() - 5 * u, cy);
        cv.stroke(track, 3 * u, Color::fromRgba(255, 255, 255, 70), true);
        const double kx = l.slider.x + 5 * u + sliderPosition() * (l.slider.width - 10 * u);
        VectorPath done;
        done.moveTo(l.slider.x + 5 * u, cy).lineTo(kx, cy);
        cv.stroke(done, 3 * u, Color::fromRgb(255, 210, 63), true);
        VectorPath knob;
        knob.addEllipse({kx - 5 * u, cy - 5 * u, 10 * u, 10 * u});
        cv.fill(knob, Color::fromRgb(240, 240, 240));
    }
}

} // namespace detail

// ---- public API -----------------------------------------------------------------

namespace {
template <typename T>
Property<T> minimapProperty(detail::BoxImpl& d, T detail::BoxImpl::MinimapState::*member) {
    return Property<T>([&d, member]() -> const T& { return d.minimap.*member; },
                       [&d, member](const T& v) {
                           if (d.minimap.*member == v)
                               return;
                           d.minimap.*member = v;
                           d.requestUpdate();
                       });
}
} // namespace

Minimap::Minimap(detail::BoxImpl& d)
    : visible([&d]() -> const bool& { return d.minimap.visible; }, [&d](const bool& v) { d.setMinimapVisible(v); }),
      corner(minimapProperty(d, &detail::BoxImpl::MinimapState::corner)),
      size([&d]() -> const double& { return d.minimap.size; },
           [&d](const double& v) {
               if (std::isfinite(v) && v > 0) {
                   d.minimap.size = std::clamp(v, 32.0, 2000.0);
                   d.requestUpdate();
               }
           }),
      opacity([&d]() -> const double& { return d.minimap.opacity; },
              [&d](const double& v) {
                  if (std::isfinite(v)) {
                      d.minimap.opacity = std::clamp(v, 0.0, 1.0);
                      d.requestUpdate();
                  }
              }),
      clickToJump(minimapProperty(d, &detail::BoxImpl::MinimapState::clickToJump)),
      zoomSlider(minimapProperty(d, &detail::BoxImpl::MinimapState::zoomSlider)),
      autoHide(minimapProperty(d, &detail::BoxImpl::MinimapState::autoHide)),
      d_(d) {}

bool Minimap::isShown() const { return d_.minimapLayout().shown; }

void LoupeMediaBox::showMinimap() { d_->setMinimapVisible(true); }
void LoupeMediaBox::hideMinimap() { d_->setMinimapVisible(false); }
void LoupeMediaBox::toggleMinimap() { d_->setMinimapVisible(!d_->minimap.visible); }

} // namespace lmb
