// Dock areas (lmb/docks.h): when each area shows, how far it slid in, where
// its content goes, and the free area left for the image by pinned areas.

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "box_impl.h"
#include "panel/panel_view.h"

namespace lmb {

namespace detail {

namespace {
constexpr int kLeft = 0, kTop = 1, kRight = 2, kBottom = 3;

double ease(double t) { return t * t * (3.0 - 2.0 * t); } // smoothstep

bool sameRect(const RectF& a, const RectF& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
} // namespace

bool BoxImpl::controlPanelDock() const {
    return std::any_of(docks.begin(), docks.end(), [](const DockState& s) { return s.enabled && s.role == DockRole::ControlPanel; });
}

RectF BoxImpl::freeArea() const {
    double x0 = 0, y0 = 0, x1 = viewport.width, y1 = viewport.height;
    const double u = devicePixelRatio;
    for (int i = 0; i < 4; ++i) {
        const DockState& s = docks[static_cast<std::size_t>(i)];
        if (!s.enabled || s.mode != DockMode::Pinned || docksAllHidden)
            continue;
        const double sz = s.size * u;
        switch (i) {
        case kLeft: x0 = std::max(x0, sz); break;
        case kTop: y0 = std::max(y0, sz); break;
        case kRight: x1 = std::min(x1, viewport.width - sz); break;
        default: y1 = std::min(y1, viewport.height - sz); break;
        }
    }
    if (x1 - x0 < 16 || y1 - y0 < 16) // no room left for the image: ignore the pins
        return {0, 0, static_cast<double>(viewport.width), static_cast<double>(viewport.height)};
    return {x0, y0, x1 - x0, y1 - y0};
}

PointF BoxImpl::freeCenter() const {
    const RectF f = freeArea();
    return {f.x + f.width / 2, f.y + f.height / 2};
}

RectF BoxImpl::dockGeometry(int i) const {
    const DockState& s = docks[static_cast<std::size_t>(i)];
    if (!s.enabled || s.progress <= 0.0 || viewport.isEmpty())
        return {};
    const double u = devicePixelRatio;
    const double vw = viewport.width, vh = viewport.height;
    const double full = std::min(s.size * u, i == kLeft || i == kRight ? vw : vh);
    const double shown = full * ease(std::clamp(s.progress, 0.0, 1.0));
    // top/bottom areas lie between pinned left/right areas
    double left = 0, right = vw;
    for (int j : {kLeft, kRight}) {
        const DockState& o = docks[static_cast<std::size_t>(j)];
        if (o.enabled && o.mode == DockMode::Pinned)
            (j == kLeft ? left : right) = j == kLeft ? o.size * u : vw - o.size * u;
    }
    if (right - left < 16)
        left = 0, right = vw;
    switch (i) {
    case kLeft: return {shown - full, 0, full, vh};
    case kRight: return {vw - shown, 0, full, vh};
    case kTop: return {left, shown - full, right - left, full};
    default: return {left, vh - shown, right - left, full};
    }
}

double BoxImpl::dockTarget(int i) const {
    const DockState& s = docks[static_cast<std::size_t>(i)];
    if (!s.enabled || viewport.isEmpty() || docksAllHidden)
        return 0.0;
    if (s.mode == DockMode::Pinned || s.manual || s.hostFocus)
        return 1.0;
    if (s.mode == DockMode::Hidden)
        return 0.0;
    const double t = now();
    if (s.role == DockRole::ControlPanel) {
        // the built-in panel's rules: shown with media, hidden while playing after the delay
        if (playback.duration <= 0.0)
            return 0.0;
        if (s.hostHover || !panel->autoHide || !playback.playing)
            return 1.0;
        return t - s.lastActivity < panel->autoHideDelay ? 1.0 : 0.0;
    }
    if (s.hostHover)
        return 1.0;
    if (pointerInside) { // resting at the edge or on the shown area
        const double zone = std::max(1.0, s.revealZone * devicePixelRatio);
        const bool atEdge = (i == kLeft && pointer.x < zone) || (i == kRight && pointer.x >= viewport.width - zone) ||
                            (i == kTop && pointer.y < zone) || (i == kBottom && pointer.y >= viewport.height - zone);
        const RectF g = dockGeometry(i);
        if (atEdge || (!g.isEmpty() && g.contains(pointer)))
            return 1.0;
    }
    return t - s.lastNear < s.hideDelay ? 1.0 : 0.0;
}

void BoxImpl::docksPointer(PointF p, bool inside) {
    pointer = p;
    pointerInside = inside;
    const double t = now();
    const double u = devicePixelRatio;
    for (int i = 0; i < 4; ++i) {
        DockState& s = docks[static_cast<std::size_t>(i)];
        if (!s.enabled)
            continue;
        bool near = false;
        if (inside) {
            s.lastActivity = t;
            const double zone = std::max(1.0, s.revealZone * u);
            const bool atEdge = (i == kLeft && p.x < zone) || (i == kRight && p.x >= viewport.width - zone) ||
                                (i == kTop && p.y < zone) || (i == kBottom && p.y >= viewport.height - zone);
            // on the shown area itself (without a native child that takes the mouse)
            const RectF g = dockGeometry(i);
            near = atEdge || (!g.isEmpty() && g.contains(p));
        }
        if (near || s.pointerNear) // there now, or just left: the hide delay counts from here
            s.lastNear = t;
        s.pointerNear = near;
    }
    updateDocks();
}

void BoxImpl::updateDocks() {
    const double t = now();
    const double dt = docksLastUpdate < 0 ? 0.0 : std::clamp(t - docksLastUpdate, 0.0, 0.1);
    docksLastUpdate = t;
    for (int i = 0; i < 4; ++i) {
        DockState& s = docks[static_cast<std::size_t>(i)];
        double target = dockTarget(i);
        if (target <= 0.0)
            s.vetoed = false; // the next showing asks again
        if (target > 0.0 && s.progress <= 0.0 && s.mode != DockMode::Pinned) {
            if (!s.vetoed) {
                Cancelable cancel;
                box.onBeforeDockShow.notify(static_cast<DockSide>(i), cancel);
                s.vetoed = cancel.canceled();
            }
            if (s.vetoed) {
                s.manual = false;
                target = 0.0;
            }
        }
        if (s.mode == DockMode::Pinned || s.slideTime <= 0.0)
            s.progress = target;
        else if (s.progress < target)
            s.progress = std::min(target, s.progress + (dt > 0 ? dt : 1e-3) / s.slideTime);
        else if (s.progress > target)
            s.progress = std::max(target, s.progress - (dt > 0 ? dt : 1e-3) / s.slideTime);
        const RectF g = dockGeometry(i);
        if (!sameRect(g, s.lastGeometry)) {
            s.lastGeometry = g;
            box.onDockGeometryChange.notify(static_cast<DockSide>(i));
        }
        const bool shown = s.progress > 0.0;
        if (shown != s.notifiedShown) {
            s.notifiedShown = shown;
            box.onDockVisibilityChange.notify(static_cast<DockSide>(i), shown);
        }
    }
    // pinned areas changed the free area (not a resize of the box): the image keeps its
    // spot in the middle of the free area
    const RectF free = freeArea();
    const RectF insets{free.x, free.y, viewport.width - free.right(), viewport.height - free.bottom()}; // left, top, right, bottom
    if (!sameRect(insets, lastFreeArea)) {
        const double dx = ((insets.x - lastFreeArea.x) - (insets.width - lastFreeArea.width)) / 2;
        const double dy = ((insets.y - lastFreeArea.y) - (insets.height - lastFreeArea.height)) / 2;
        lastFreeArea = insets;
        if (!keepAutoFit() && (dx != 0 || dy != 0) && !contentSize().isEmpty() && !viewport.isEmpty())
            setView(factor, offsetX + dx, offsetY + dy);
        reapplyPanLimit();
        requestUpdate(); // (the built-in panel and the minimap follow the free area)
    }
}

bool BoxImpl::docksPending() const {
    for (int i = 0; i < 4; ++i) {
        const DockState& s = docks[static_cast<std::size_t>(i)];
        if (!s.enabled)
            continue;
        if (s.progress != (s.vetoed ? 0.0 : dockTarget(i)))
            return true;
        // shown by the pointer: the hide comes later
        if (s.progress > 0.0 && s.mode == DockMode::AutoReveal && !s.manual && !s.hostHover && !s.hostFocus &&
            ((s.role == DockRole::Tools && now() - s.lastNear < s.hideDelay + 0.05) ||
             (s.role == DockRole::ControlPanel && playback.playing && panel->autoHide)))
            return true;
    }
    return false;
}

} // namespace detail

// ---- public API -----------------------------------------------------------------

namespace {
template <typename T>
Property<T> dockProperty(detail::BoxImpl& d, int i, T detail::BoxImpl::DockState::*member) {
    return Property<T>([&d, i, member]() -> const T& { return d.docks[static_cast<std::size_t>(i)].*member; },
                       [&d, i, member](const T& v) {
                           auto& s = d.docks[static_cast<std::size_t>(i)];
                           if (s.*member == v)
                               return;
                           s.*member = v;
                           d.updateDocks();
                           d.panelSettingsChanged(); // (the built-in panel steps back for a ControlPanel area)
                           d.requestUpdate();
                           d.box.onTickRequest.notify();
                       });
}
Property<double> dockNumber(detail::BoxImpl& d, int i, double detail::BoxImpl::DockState::*member, double lo, double hi) {
    return Property<double>([&d, i, member]() -> const double& { return d.docks[static_cast<std::size_t>(i)].*member; },
                            [&d, i, member, lo, hi](const double& v) {
                                if (!std::isfinite(v))
                                    return;
                                d.docks[static_cast<std::size_t>(i)].*member = std::clamp(v, lo, hi);
                                d.updateDocks();
                                d.box.onTickRequest.notify();
                            });
}
} // namespace

Dock::Dock(detail::BoxImpl& d, DockSide side)
    : enabled(dockProperty(d, static_cast<int>(side), &detail::BoxImpl::DockState::enabled)),
      mode(dockProperty(d, static_cast<int>(side), &detail::BoxImpl::DockState::mode)),
      role(dockProperty(d, static_cast<int>(side), &detail::BoxImpl::DockState::role)),
      size(dockNumber(d, static_cast<int>(side), &detail::BoxImpl::DockState::size, 8.0, 4000.0)),
      revealZone(dockNumber(d, static_cast<int>(side), &detail::BoxImpl::DockState::revealZone, 1.0, 200.0)),
      hideDelay(dockNumber(d, static_cast<int>(side), &detail::BoxImpl::DockState::hideDelay, 0.0, 60.0)),
      slideTime(dockNumber(d, static_cast<int>(side), &detail::BoxImpl::DockState::slideTime, 0.0, 5.0)),
      d_(d),
      side_(side) {}

DockSide Dock::side() const { return side_; }

void Dock::show() {
    auto& s = d_.docks[static_cast<std::size_t>(side_)];
    s.manual = true;
    s.vetoed = false; // an explicit show asks again
    d_.updateDocks();
    d_.box.onTickRequest.notify();
}

void Dock::hide() {
    auto& s = d_.docks[static_cast<std::size_t>(side_)];
    s.manual = false;
    s.lastNear = s.lastActivity = -1e9;
    d_.updateDocks();
    d_.box.onTickRequest.notify();
}

void Dock::toggle() { isShown() && d_.dockTarget(static_cast<int>(side_)) > 0 ? hide() : show(); }
bool Dock::isShown() const { return d_.docks[static_cast<std::size_t>(side_)].progress > 0.0; }
double Dock::progress() const { return d_.docks[static_cast<std::size_t>(side_)].progress; }
RectF Dock::geometry() const { return d_.dockGeometry(static_cast<int>(side_)); }

Docks::Docks(detail::BoxImpl& d)
    : left(leftStorage_), top(topStorage_), right(rightStorage_), bottom(bottomStorage_),
      allHidden([&d]() -> const bool& { return d.docksAllHidden; },
                [&d](const bool& v) {
                    if (v == d.docksAllHidden)
                        return;
                    d.docksAllHidden = v;
                    if (v) // (shown again later: by the usual rules, not by an old show())
                        for (auto& s : d.docks)
                            s.manual = false;
                    d.updateDocks();
                    d.box.onTickRequest.notify();
                }),
      d_(d), leftStorage_(d, DockSide::Left), topStorage_(d, DockSide::Top), rightStorage_(d, DockSide::Right),
      bottomStorage_(d, DockSide::Bottom) {}

void Docks::toggleAll() { allHidden = !d_.docksAllHidden; }

Dock& Docks::operator[](DockSide side) {
    switch (side) {
    case DockSide::Left: return left;
    case DockSide::Top: return top;
    case DockSide::Right: return right;
    case DockSide::Bottom: return bottom;
    }
    throw std::out_of_range("Docks: invalid side");
}

void Docks::hideAll() {
    for (Dock* dk : {&left, &top, &right, &bottom})
        dk->hide();
}

RectF Docks::freeArea() const { return d_.freeArea(); }

void LoupeMediaBox::processDockHover(DockSide side, bool inside) {
    auto& s = d_->docks[static_cast<std::size_t>(side)];
    s.hostHover = inside;
    const double t = d_->now();
    s.lastNear = s.lastActivity = t; // leaving starts the hide delay
    d_->updateDocks();
    onTickRequest.notify();
}

void LoupeMediaBox::processDockFocus(DockSide side, bool inside) {
    d_->docks[static_cast<std::size_t>(side)].hostFocus = inside;
    d_->updateDocks();
    onTickRequest.notify();
}

} // namespace lmb
