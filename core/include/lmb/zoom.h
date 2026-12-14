#pragma once

// box.zoom: the view transform (widget = image * factor + offset) and how the mouse
// changes it (wheel zoom, drag pan, modifier keys, locks, pan limits, fit/fill, the
// interpolation used when zoomed in or out).

#include <cstdint>

#include "lmb/export.h"
#include "lmb/input.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

enum class PanAxis : std::uint8_t { Both, HorizontalOnly, VerticalOnly };

// Nearest: hard pixels, always (pixel-exact work, e.g. painting masks).
// Bilinear: smooth. Auto: smooth below 100 %; above it the enhanced upscaling
// (zoom.enhancedUpscaling, default on: bicubic without halos) or, with that
// switched off, Nearest (the pixel view).
enum class Interpolation : std::uint8_t { Auto, Nearest, Bilinear };
// Below 100 % (not with Interpolation::Nearest): how image layers are reduced.
//   Mipmap    - the mipmap level just above the zoom factor, bilinear (fast; the default)
//   Trilinear - the two levels around the factor blended (no jump when zooming over a level)
//   Lanczos   - Lanczos-3 from the level above (the sharpest; slower)
enum class DownscaleFilter : std::uint8_t { Mipmap, Trilinear, Lanczos };
// How far the image may be moved out of the view (zoom.panLimit). It applies to every view
// change (dragging, the wheel, the API, synced boxes) and to the free area (pinned docks).
//   None    - anywhere (default)
//   Visible - at least zoom.panLimitMargin pixels of the image stay in the view on each axis
//   Contain - an image larger than the view keeps covering it (no empty margin), a smaller
//             one stays completely inside
//   Center  - like Contain, but a smaller image stays centered on that axis
enum class PanLimit : std::uint8_t { None, Visible, Contain, Center };

// Zoom and pan settings and actions (`box.zoom`).
//
// View transform: widget = image * factor + offset.
// offsetX/offsetY are the widget position of the image's top-left corner.
//
// zoomLocked/panLocked/panAxis only restrict the *user* (mouse wheel and
// dragging). The functions and properties below always work, so a host can
// still position the view in code.
class LMB_API Zoom {
public:
    Zoom(const Zoom&) = delete;
    Zoom& operator=(const Zoom&) = delete;

    Property<double> factor;          // 1.0 = 100 %. Setting it zooms around the viewport center.
    Property<double> offsetX;
    Property<double> offsetY;
    Property<double> minFactor;       // default 0.01
    Property<double> maxFactor;       // default 256
    Property<double> step;            // factor per wheel notch / zoomIn(), default 1.25 (> 1)

    Property<bool> zoomLocked;        // default false
    Property<bool> panLocked;         // default false
    Property<PanAxis> panAxis;        // default Both
    Property<PanLimit> panLimit;      // default None
    Property<double> panLimitMargin;  // Visible: device pixels that stay in view, default 32 (>= 0)

    // Modifiers that must be held (exactly) to zoom with the wheel / to pan by
    // dragging. Default None. Not needed while zoom/pan mode is active.
    Property<Modifiers> wheelModifiers;
    Property<Modifiers> panModifiers;
    Property<MouseButton> panButton;  // default Left

    Property<Interpolation> interpolation; // default Auto
    Property<bool> fitOnLoad;         // fit when content first appears, default true
    // After zoomFit()/zoomFill() (and the fit on load) the view stays fitted when the viewport,
    // the free area (pinned docks) or the content size changes, until it is zoomed or panned
    // otherwise. Default false (the view keeps its factor and offset on a resize).
    Property<bool> autoFit;
    // Interpolation::Auto above 100 %: smooth, sharp-edged upscaling instead of
    // the pixel grid. Default true. Nearest is never affected.
    Property<bool> enhancedUpscaling;
    Property<DownscaleFilter> downscaleFilter; // default Mipmap

    void zoomIn();
    void zoomOut();
    void zoomOriginal();              // 100 %, centered
    void zoomFit();                   // whole image visible, centered
    void zoomFill();                  // viewport completely covered, centered
    void zoomTo(double newFactor);    // around the viewport center
    void zoomAt(PointF widgetPoint, double newFactor); // keeps widgetPoint fixed
    void panBy(double dx, double dy);
    void centerOn(PointF imagePoint);

    // Zoom mode: the wheel zooms without the configured modifiers.
    void enterZoomMode();
    void exitZoomMode();
    bool zoomModeActive() const;
    // Pan mode: dragging pans without the configured modifiers.
    void enterPanMode();
    void exitPanMode();
    bool panModeActive() const;

    PointF widgetToImage(PointF widgetPoint) const;
    PointF imageToWidget(PointF imagePoint) const;
    // The visible part of the image, in image coordinates.
    RectF visibleImageRect() const;

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Zoom(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
