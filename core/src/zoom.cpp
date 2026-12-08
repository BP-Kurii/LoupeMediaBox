// box.zoom: the property setters (validated, clamped) and zoom actions (fit, fill, 100 %,
// zoom in/out around a point, center on a point).

#include "lmb/zoom.h"

#include <cmath>

#include "box_impl.h"

namespace lmb {

namespace {
bool finite(double v) { return std::isfinite(v); }
} // namespace

Zoom::Zoom(detail::BoxImpl& d)
    : factor([this]() -> const double& { return d_.factor; },
             [this](const double& v) { d_.zoomTo(v); }),
      offsetX([this]() -> const double& { return d_.offsetX; },
              [this](const double& v) { d_.setView(d_.factor, v, d_.offsetY); }),
      offsetY([this]() -> const double& { return d_.offsetY; },
              [this](const double& v) { d_.setView(d_.factor, d_.offsetX, v); }),
      minFactor([this]() -> const double& { return d_.minFactor; },
                [this](const double& v) {
                    if (!finite(v) || v <= 0.0)
                        return;
                    d_.minFactor = v;
                    if (d_.maxFactor < v)
                        d_.maxFactor = v;
                    d_.zoomTo(d_.factor);
                }),
      maxFactor([this]() -> const double& { return d_.maxFactor; },
                [this](const double& v) {
                    if (!finite(v) || v <= 0.0)
                        return;
                    d_.maxFactor = v;
                    if (d_.minFactor > v)
                        d_.minFactor = v;
                    d_.zoomTo(d_.factor);
                }),
      step([this]() -> const double& { return d_.step; },
           [this](const double& v) {
               if (finite(v) && v > 1.0)
                   d_.step = v;
           }),
      zoomLocked([this]() -> const bool& { return d_.zoomLocked; },
                 [this](const bool& v) { d_.zoomLocked = v; }),
      panLocked([this]() -> const bool& { return d_.panLocked; },
                [this](const bool& v) {
                    d_.panLocked = v;
                    if (v)
                        d_.stopPanning();
                }),
      panAxis([this]() -> const PanAxis& { return d_.panAxis; },
              [this](const PanAxis& v) { d_.panAxis = v; }),
      panLimit([this]() -> const PanLimit& { return d_.panLimit; },
               [this](const PanLimit& v) {
                   if (static_cast<int>(v) <= 3 && d_.panLimit != v) {
                       d_.panLimit = v;
                       d_.reapplyPanLimit();
                   }
               }),
      panLimitMargin([this]() -> const double& { return d_.panLimitMargin; },
                     [this](const double& v) {
                         if (std::isfinite(v) && v >= 0.0 && v != d_.panLimitMargin) {
                             d_.panLimitMargin = v;
                             d_.reapplyPanLimit();
                         }
                     }),
      wheelModifiers([this]() -> const Modifiers& { return d_.wheelModifiers; },
                     [this](const Modifiers& v) { d_.wheelModifiers = v; }),
      panModifiers([this]() -> const Modifiers& { return d_.panModifiers; },
                   [this](const Modifiers& v) { d_.panModifiers = v; }),
      panButton([this]() -> const MouseButton& { return d_.panButton; },
                [this](const MouseButton& v) {
                    d_.stopPanning();
                    d_.panButton = v;
                }),
      interpolation([this]() -> const Interpolation& { return d_.interpolation; },
                    [this](const Interpolation& v) {
                        if (d_.interpolation != v) {
                            d_.interpolation = v;
                            d_.requestUpdate();
                        }
                    }),
      fitOnLoad([this]() -> const bool& { return d_.fitOnLoad; },
                [this](const bool& v) { d_.fitOnLoad = v; }),
      autoFit([this]() -> const bool& { return d_.autoFit; },
              [this](const bool& v) {
                  d_.autoFit = v;
                  d_.keepAutoFit(); // (a fitted view adapts at once)
              }),
      enhancedUpscaling([this]() -> const bool& { return d_.enhancedUpscaling; },
                        [this](const bool& v) {
                            if (d_.enhancedUpscaling != v) {
                                d_.enhancedUpscaling = v;
                                d_.requestUpdate();
                            }
                        }),
      downscaleFilter([this]() -> const DownscaleFilter& { return d_.downscaleFilter; },
                      [this](const DownscaleFilter& v) {
                          if (d_.downscaleFilter != v && static_cast<int>(v) <= 2) {
                              d_.downscaleFilter = v;
                              d_.requestUpdate();
                          }
                      }),
      d_(d) {}

void Zoom::zoomIn() { d_.zoomTo(d_.factor * d_.step); }
void Zoom::zoomOut() { d_.zoomTo(d_.factor / d_.step); }
void Zoom::zoomOriginal() { d_.applyView(detail::BoxImpl::PendingView::Original); }
void Zoom::zoomFit() { d_.applyView(detail::BoxImpl::PendingView::Fit); }
void Zoom::zoomFill() { d_.applyView(detail::BoxImpl::PendingView::Fill); }
void Zoom::zoomTo(double newFactor) { d_.zoomTo(newFactor); }
void Zoom::zoomAt(PointF widgetPoint, double newFactor) { d_.zoomAt(widgetPoint, newFactor); }
void Zoom::panBy(double dx, double dy) { d_.setView(d_.factor, d_.offsetX + dx, d_.offsetY + dy); }
void Zoom::centerOn(PointF imagePoint) { d_.centerOn(imagePoint); }

void Zoom::enterZoomMode() {
    d_.zoomMode = true;
    d_.updateIdleCursor();
}
void Zoom::exitZoomMode() {
    d_.zoomMode = false;
    d_.updateIdleCursor();
}
bool Zoom::zoomModeActive() const { return d_.zoomMode; }

void Zoom::enterPanMode() {
    d_.panMode = true;
    d_.updateIdleCursor();
}
void Zoom::exitPanMode() {
    d_.panMode = false;
    d_.updateIdleCursor();
}
bool Zoom::panModeActive() const { return d_.panMode; }

PointF Zoom::widgetToImage(PointF p) const { return d_.widgetToImage(p); }
PointF Zoom::imageToWidget(PointF p) const { return d_.imageToWidget(p); }

RectF Zoom::visibleImageRect() const {
    const PointF tl = d_.widgetToImage({0.0, 0.0});
    const PointF br = d_.widgetToImage({static_cast<double>(d_.viewport.width), static_cast<double>(d_.viewport.height)});
    return {tl.x, tl.y, br.x - tl.x, br.y - tl.y};
}

} // namespace lmb
