// Markers (`box.markers`): storage, events, mouse placement and drawing.
// Markers are drawn after the layers (outside the layer cache) and below the
// control panel, at a fixed screen size.

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "box_impl.h"
#include "lmb/painter.h"
#include "panel/canvas.h"
#include "panel/panel_view.h"

namespace lmb {

// ---- Marker ---------------------------------------------------------------------

Marker::Marker(detail::BoxImpl& d, double px, double py)
    : x([this]() -> const double& { return x_; }, [this](const double& v) { d_.moveMarker(*this, v, y_); }),
      y([this]() -> const double& { return y_; }, [this](const double& v) { d_.moveMarker(*this, x_, v); }),
      d_(d),
      x_(px),
      y_(py) {}

bool Marker::moveTo(double newX, double newY) { return d_.moveMarker(*this, newX, newY); }
std::size_t Marker::index() const { return d_.markerIndex(*this); }
Color Marker::color() const { return d_.markerColor(index()); }

// ---- Markers --------------------------------------------------------------------

namespace {
// A property of d.markers that repaints on change.
template <typename T>
Property<T> markerProperty(detail::BoxImpl& d, T detail::BoxImpl::MarkerState::*member) {
    return Property<T>([&d, member]() -> const T& { return d.markers.*member; },
                       [&d, member](const T& v) {
                           if (d.markers.*member == v)
                               return;
                           d.markers.*member = v;
                           d.requestUpdate();
                       });
}

double positive(double v, double fallback) { return std::isfinite(v) && v > 0 ? v : fallback; }
} // namespace

Markers::Markers(detail::BoxImpl& d)
    : enabled([&d]() -> const bool& { return d.markers.enabled; },
              [&d](const bool& v) {
                  if (v == d.markers.enabled)
                      return;
                  d.markers.enabled = v;
                  d.updateIdleCursor();
                  d.requestUpdate();
              }),
      style(markerProperty(d, &detail::BoxImpl::MarkerState::style)),
      numbered(markerProperty(d, &detail::BoxImpl::MarkerState::numbered)),
      colorMode(markerProperty(d, &detail::BoxImpl::MarkerState::colorMode)),
      color(markerProperty(d, &detail::BoxImpl::MarkerState::color)),
      colorSequence([&d]() -> const std::vector<Color>& { return d.markers.sequence; },
                    [&d](const std::vector<Color>& v) {
                        if (v == d.markers.sequence)
                            return;
                        d.markers.sequence = v;
                        d.requestUpdate();
                    }),
      size([&d]() -> const double& { return d.markers.size; },
           [&d](const double& v) {
               d.markers.size = std::clamp(positive(v, d.markers.size), 1.0, 200.0);
               d.requestUpdate();
           }),
      lineWidth([&d]() -> const double& { return d.markers.lineWidth; },
                [&d](const double& v) {
                    d.markers.lineWidth = std::clamp(positive(v, d.markers.lineWidth), 0.25, 50.0);
                    d.requestUpdate();
                }),
      modifiers(markerProperty(d, &detail::BoxImpl::MarkerState::modifiers)),
      d_(d) {}

void Markers::enterMarkerMode() {
    d_.markers.mode = true;
    d_.updateIdleCursor();
}

void Markers::exitMarkerMode() {
    d_.markers.mode = false;
    d_.updateIdleCursor();
}

bool Markers::markerModeActive() const { return d_.markers.mode; }

Marker* Markers::add(double x, double y) { return d_.addMarker(x, y); }

bool Markers::remove(std::size_t index) {
    if (index >= d_.markers.items.size())
        throw std::out_of_range("Markers::remove: index out of range");
    return d_.removeMarker(index);
}

int Markers::removeNear(double x, double y, double maxDistance) {
    const int i = d_.nearestMarker(x, y, maxDistance);
    return i >= 0 && d_.removeMarker(static_cast<std::size_t>(i)) ? i : -1;
}

int Markers::nearest(double x, double y, double maxDistance) const { return d_.nearestMarker(x, y, maxDistance); }

void Markers::removeAll() {
    for (std::size_t i = d_.markers.items.size(); i-- > 0;)
        if (i < d_.markers.items.size()) // a slot may have removed some
            d_.removeMarker(i);
}

std::size_t Markers::count() const { return d_.markers.items.size(); }

Marker& Markers::operator[](std::size_t index) {
    if (index >= d_.markers.items.size())
        throw std::out_of_range("Markers: index out of range");
    return *d_.markers.items[index];
}

const Marker& Markers::operator[](std::size_t index) const {
    if (index >= d_.markers.items.size())
        throw std::out_of_range("Markers: index out of range");
    return *d_.markers.items[index];
}

namespace detail {

// ---- BoxImpl: marker operations -------------------------------------------------

Marker* BoxImpl::addMarker(double x, double y, bool mirrored) {
    if (!std::isfinite(x) || !std::isfinite(y))
        return nullptr;
    if (!mirrored) {
        Cancelable cancel;
        box.onBeforeMarkerAdd.notify(x, y, cancel);
        if (cancel.canceled())
            return nullptr;
    }
    markers.items.push_back(std::unique_ptr<Marker>(new Marker(*this, x, y)));
    Marker* m = markers.items.back().get();
    pushMarkerAdd(*m); // the synced boxes first: then every list has it when the events run
    box.onMarkerAdd.notify(*m);
    requestUpdate();
    return std::find_if(markers.items.begin(), markers.items.end(), [m](const auto& p) { return p.get() == m; }) != markers.items.end()
               ? m
               : nullptr; // (a slot removed it again)
}

bool BoxImpl::removeMarker(std::size_t index, bool mirrored) {
    if (index >= markers.items.size())
        return false;
    Marker* m = markers.items[index].get();
    if (!mirrored) {
        Cancelable cancel;
        box.onBeforeMarkerRemove.notify(*m, cancel);
        if (cancel.canceled())
            return false;
    }
    // a slot may have changed the list: look the marker up again
    auto find = [&] { return std::find_if(markers.items.begin(), markers.items.end(), [m](const auto& p) { return p.get() == m; }); };
    if (find() == markers.items.end())
        return false;
    pushMarkerRemove(static_cast<std::size_t>(find() - markers.items.begin()));
    box.onMarkerRemove.notify(*m);
    if (const auto it = find(); it != markers.items.end()) // (and again after this event)
        markers.items.erase(it);
    requestUpdate();
    return true;
}

bool BoxImpl::moveMarker(Marker& m, double x, double y, bool mirrored) {
    if (!std::isfinite(x) || !std::isfinite(y))
        return false;
    if (x == m.x_ && y == m.y_)
        return true;
    if (!mirrored) {
        Cancelable cancel;
        box.onBeforeMarkerMove.notify(m, x, y, cancel);
        if (cancel.canceled())
            return false;
    }
    m.x_ = x;
    m.y_ = y;
    pushMarkerMove(m);
    box.onMarkerMove.notify(m);
    requestUpdate();
    return true;
}

int BoxImpl::nearestMarker(double x, double y, double maxDistance) const {
    int best = -1;
    double bestD = maxDistance * maxDistance;
    if (std::isnan(bestD))
        return -1;
    for (std::size_t i = 0; i < markers.items.size(); ++i) {
        const double dx = markers.items[i]->x_ - x, dy = markers.items[i]->y_ - y;
        const double d2 = dx * dx + dy * dy;
        if (d2 <= bestD && (best < 0 || d2 < bestD)) {
            best = static_cast<int>(i);
            bestD = d2;
        }
    }
    return best;
}

std::size_t BoxImpl::markerIndex(const Marker& m) const {
    for (std::size_t i = 0; i < markers.items.size(); ++i)
        if (markers.items[i].get() == &m)
            return i;
    return markers.items.size();
}

Color BoxImpl::markerColor(std::size_t index) const {
    if (markers.colorMode == MarkerColorMode::Sequence && !markers.sequence.empty())
        return markers.sequence[index % markers.sequence.size()];
    return markers.color;
}

bool BoxImpl::markerClick(const MouseEvent& e) {
    if (!markers.enabled || (e.button != MouseButton::Left && e.button != MouseButton::Right))
        return false;
    if (!markers.mode && (markers.modifiers == Modifiers::None || e.modifiers != markers.modifiers))
        return false;
    const PointF p = widgetToImage(e.position);
    if (e.button == MouseButton::Left) {
        const Size content = contentSize();
        // only on the image (a click beside it is still used, so it doesn't start a pan)
        if (RectF{0.0, 0.0, static_cast<double>(content.width), static_cast<double>(content.height)}.contains(p))
            addMarker(p.x, p.y);
    } else {
        const int i = nearestMarker(p.x, p.y, std::numeric_limits<double>::infinity());
        if (i >= 0)
            removeMarker(static_cast<std::size_t>(i));
    }
    return true;
}

// ---- drawing --------------------------------------------------------------------

void BoxImpl::drawMarkers(const RenderTarget& target) const {
    if (!markers.enabled || markers.items.empty() || target.data == nullptr)
        return;
    const double u = devicePixelRatio;
    const double r = markers.size * u;            // ring radius
    const double lw = markers.lineWidth * u;
    const double edge = lw + 1.6 * u;             // dark edge under each line
    const double arm = r * 1.6;                   // crosshair arm end
    const double fontSize = std::max(9.0, r * 1.5);
    const Color dark = Color::fromRgba(0, 0, 0, 190);
    const double margin = arm + edge + panel::Canvas::textWidth("0000", fontSize);
    panel::Canvas cv(target, 1.0);
    for (std::size_t i = 0; i < markers.items.size(); ++i) {
        const PointF w = imageToWidget({markers.items[i]->x_, markers.items[i]->y_});
        if (w.x < -margin || w.y < -margin || w.x > target.width + margin || w.y > target.height + margin)
            continue; // outside the view
        const Color c = markerColor(i);
        VectorPath lines;  // stroked
        VectorPath filled; // Dot
        switch (markers.style) {
        case MarkerStyle::Crosshair:
            lines.addEllipse({w.x - r, w.y - r, 2 * r, 2 * r});
            lines.moveTo(w.x - arm, w.y).lineTo(w.x - r * 0.55, w.y);
            lines.moveTo(w.x + r * 0.55, w.y).lineTo(w.x + arm, w.y);
            lines.moveTo(w.x, w.y - arm).lineTo(w.x, w.y - r * 0.55);
            lines.moveTo(w.x, w.y + r * 0.55).lineTo(w.x, w.y + arm);
            break;
        case MarkerStyle::Cross:
            lines.moveTo(w.x - r, w.y).lineTo(w.x + r, w.y);
            lines.moveTo(w.x, w.y - r).lineTo(w.x, w.y + r);
            break;
        case MarkerStyle::Circle:
            lines.addEllipse({w.x - r, w.y - r, 2 * r, 2 * r});
            break;
        case MarkerStyle::Dot: {
            const double d = r * 0.7;
            filled.addEllipse({w.x - d, w.y - d, 2 * d, 2 * d});
            break;
        }
        }
        if (!lines.isEmpty()) {
            cv.stroke(lines, edge, dark, true);
            cv.stroke(lines, lw, c, true);
        }
        if (!filled.isEmpty()) {
            cv.stroke(filled, edge - lw + 0.5 * u, dark, true);
            cv.fill(filled, c);
        }
        if (markers.numbered) {
            const std::string n = std::to_string(i + 1);
            const double tx = w.x + (markers.style == MarkerStyle::Crosshair ? r : r * 0.8) + 3 * u;
            const double ty = w.y - (markers.style == MarkerStyle::Crosshair ? r : r * 0.8) - 1 * u;
            cv.strokeText(n, tx, ty, fontSize, 2.6 * u, dark);
            cv.text(n, tx, ty, fontSize, c);
        }
    }
}

void BoxImpl::drawOverlays(const RenderTarget& target) const {
    // like Mask Paint: grid, the host's overlays, the brush cursor; then markers, minimap, panel
    drawPixelGrid(target);
    drawHostOverlays(target);
    if (box.onDrawOverlay.connectionCount() > 0 && target.data) {
        Painter painter(target);
        box.onDrawOverlay.notify(painter);
    }
    drawBrushCursor(target);
    drawMarkers(target);
    drawMinimap(target);
    ui().render(target);
}

} // namespace detail
} // namespace lmb
