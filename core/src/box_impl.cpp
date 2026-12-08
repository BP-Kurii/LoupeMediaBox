// BoxImpl: view changes (setView with pan limits and auto fit), content and document size,
// dirty notes for partial rendering, the mouse cursor (also hidden in fullscreen), and
// fullscreen.

#include "box_impl.h"
#include "hover_preview.h"

#include "media/audio_engine.h"
#include "panel/panel_view.h"

#include <algorithm>
#include <cmath>

namespace lmb::detail {

namespace {
void unionSize(const Layers& layers, Size& s) {
    for (std::size_t i = 0; i < layers.count(); ++i) {
        const Layer& l = layers[i];
        if (l.isGroup()) {
            unionSize(l.children(), s);
            continue;
        }
        if (l.transform.isIdentity()) {
            s.width = std::max(s.width, l.size().width);
            s.height = std::max(s.height, l.size().height);
        } else if (!l.size().isEmpty()) { // where it lands (from the origin: the part left/above is cut)
            const RectF b = l.transform.bounds();
            s.width = std::max(s.width, static_cast<int>(std::ceil(b.x + b.width)));
            s.height = std::max(s.height, static_cast<int>(std::ceil(b.y + b.height)));
        }
    }
}
} // namespace

// The document; before one exists the union of all layers, also hidden
// ones (so toggling visibility doesn't move the view).
Size BoxImpl::contentSize() const {
    if (!document.size.isEmpty())
        return document.size;
    Size s;
    unionSize(box.layers, s);
    return s;
}

void BoxImpl::applyPendingDocument() {
    // the other side of a defined document stays: document.width = 500 keeps the height
    if (document.pending.width > 0 && document.pending.height == 0 && !document.size.isEmpty())
        document.pending.height = document.size.height;
    if (document.pending.height > 0 && document.pending.width == 0 && !document.size.isEmpty())
        document.pending.width = document.size.width;
    if (document.pending.width > 0 && document.pending.height > 0) {
        setDocumentSize(document.pending, false);
        contentChanged(); // view, masks, minimap
    }
}

void BoxImpl::setDocumentSize(Size s, bool automatic) {
    if (s.width <= 0 || s.height <= 0)
        s = Size{};
    document.automatic = automatic && !s.isEmpty();
    if (s == document.size)
        return;
    document.size = s;
    document.pending = s;
    box.onDocumentSizeChange.notify(s);
}

void BoxImpl::requestUpdate() { box.onUpdateRequest.notify(); }

void BoxImpl::noteDirty(const Layer* layer, RectF doc, std::uint64_t before, std::uint64_t after, double spread) {
    if (!partialRendering)
        return;
    auto it = dirtyNotes.find(layer);
    if (it != dirtyNotes.end() && it->second.latest == before) { // one more edit since the last frame
        it->second.doc = it->second.doc.united(doc);
        it->second.latest = after;
        it->second.spread = std::max(it->second.spread, spread);
    } else {
        dirtyNotes[layer] = {before, after, doc, spread};
    }
}

void BoxImpl::extendDirty(const Layer* layer, std::uint64_t before, std::uint64_t after, double pad) const {
    const auto it = dirtyNotes.find(layer);
    if (it == dirtyNotes.end() || it->second.latest != before)
        return;
    it->second.latest = after;
    RectF& r = it->second.doc;
    r = {r.x - pad, r.y - pad, r.width + 2 * pad, r.height + 2 * pad};
}

double BoxImpl::clampFactor(double f) const { return std::clamp(f, minFactor, maxFactor); }

void BoxImpl::limitPan(double f, double& ox, double& oy) const {
    const Size content = contentSize();
    if (panLimit == PanLimit::None || content.isEmpty() || viewport.isEmpty())
        return;
    const RectF area = freeArea();
    auto axis = [&](double& o, double a0, double len, double s) {
        if (panLimit == PanLimit::Visible) {
            const double m = std::min({panLimitMargin, s, len});
            o = std::clamp(o, a0 + m - s, a0 + len - m);
        } else if (s >= len) { // covers the view
            o = std::clamp(o, a0 + len - s, a0);
        } else if (panLimit == PanLimit::Center) {
            o = a0 + (len - s) / 2.0;
        } else {
            o = std::clamp(o, a0, a0 + len - s);
        }
    };
    axis(ox, area.x, area.width, content.width * f);
    axis(oy, area.y, area.height, content.height * f);
}

void BoxImpl::reapplyPanLimit() {
    if (panLimit == PanLimit::None)
        return;
    double ox = offsetX, oy = offsetY;
    limitPan(factor, ox, oy);
    if (ox != offsetX || oy != offsetY) {
        const bool keep = applyingViewKeep;
        applyingViewKeep = true; // (a correction, not a new view: fit and the kept view stay)
        setView(factor, ox, oy);
        applyingViewKeep = keep;
    }
}

void BoxImpl::setView(double newFactor, double newOffsetX, double newOffsetY) {
    if (!std::isfinite(newFactor) || !std::isfinite(newOffsetX) || !std::isfinite(newOffsetY))
        return;
    newFactor = clampFactor(newFactor);
    limitPan(newFactor, newOffsetX, newOffsetY);
    const bool zoomChanged = newFactor != factor;
    const bool panChanged = newOffsetX != offsetX || newOffsetY != offsetY;
    if (!applyingViewKeep) {
        viewKeep.active = false; // the view was changed otherwise: no more rescaling on resize
        fitted = PendingView::None;
    }
    if (!zoomChanged && !panChanged)
        return;
    Cancelable cancel;
    if (zoomChanged)
        box.onBeforeZoomChange.notify(newFactor, cancel);
    if (panChanged && !cancel.canceled())
        box.onBeforePan.notify(newOffsetX, newOffsetY, cancel);
    if (cancel.canceled())
        return;
    factor = newFactor;
    offsetX = newOffsetX;
    offsetY = newOffsetY;
    if (zoomChanged)
        box.onZoomChange.notify(factor);
    if (panChanged)
        box.onPan.notify(offsetX, offsetY);
    requestUpdate();
    pushView(); // synced boxes follow
}

void BoxImpl::zoomAt(PointF p, double newFactor) {
    if (!std::isfinite(newFactor))
        return;
    newFactor = clampFactor(newFactor);
    const double ratio = newFactor / factor;
    setView(newFactor, p.x - (p.x - offsetX) * ratio, p.y - (p.y - offsetY) * ratio);
}

void BoxImpl::zoomTo(double newFactor) {
    zoomAt(freeCenter(), newFactor);
}

void BoxImpl::applyView(PendingView mode) {
    const Size content = contentSize();
    if (viewport.isEmpty() || content.isEmpty()) {
        pendingView = mode; // done as soon as both are known
        pendingAutoFit = false; // (contentChanged marks its own fit afterwards)
        return;
    }
    pendingView = PendingView::None;
    pendingAutoFit = false;
    const RectF area = freeArea(); // (without pinned dock areas)
    const double sx = area.width / content.width;
    const double sy = area.height / content.height;
    double f = 1.0;
    if (mode == PendingView::Fit)
        f = std::min(sx, sy);
    else if (mode == PendingView::Fill)
        f = std::max(sx, sy);
    f = clampFactor(f);
    setView(f, area.x + (area.width - content.width * f) / 2.0, area.y + (area.height - content.height * f) / 2.0);
    if (mode != PendingView::Original && factor == f) // (not canceled)
        fitted = mode;
}

bool BoxImpl::keepAutoFit() {
    if (!autoFit || fitted == PendingView::None || viewport.isEmpty() || contentSize().isEmpty())
        return false;
    applyingViewKeep = true;
    applyView(fitted);
    applyingViewKeep = false;
    return true;
}

void BoxImpl::centerOn(PointF imagePoint) {
    const PointF c = freeCenter();
    setView(factor, c.x - imagePoint.x * factor, c.y - imagePoint.y * factor);
}

double BoxImpl::fitFactor() const {
    const Size content = contentSize();
    if (viewport.isEmpty() || content.isEmpty())
        return 0.0;
    const RectF area = freeArea();
    return std::min(area.width / content.width, area.height / content.height);
}

void BoxImpl::setViewportSize(Size s) {
    if (s.width < 0) s.width = 0;
    if (s.height < 0) s.height = 0;
    if (s == viewport)
        return;
    viewport = s;
    if (pendingView != PendingView::None) {
        if (pendingAutoFit && adoptGroupView()) // fit on load, but synced: the group's view
            pendingView = PendingView::None, pendingAutoFit = false;
        else
            applyView(pendingView);
    } else if (keepAutoFit()) {
    } else if (viewKeep.active && fitFactor() > 0) {
        const double f = clampFactor(viewKeep.relativeZoom * fitFactor());
        applyingViewKeep = true;
        const PointF c = freeCenter();
        setView(f, c.x - viewKeep.center.x * f, c.y - viewKeep.center.y * f);
        applyingViewKeep = false;
    }
    updateDocks(); // (geometry for the new size)
    reapplyPanLimit();
    requestUpdate();
}

void BoxImpl::contentChanged() {
    // no document yet: the first layer with a size sets it; an automatic one is given up
    // when the box has no content any more (a viewer opening another file starts fresh)
    Size layers;
    unionSize(box.layers, layers);
    if (document.size.isEmpty() && !layers.isEmpty())
        setDocumentSize(layers, true);
    else if (document.automatic && layers.isEmpty())
        setDocumentSize(Size{}, true);
    const Size content = contentSize();
    const bool appeared = lastContent.isEmpty() && !content.isEmpty();
    const bool resized = content != lastContent;
    lastContent = content;
    if (pendingView != PendingView::None)
        applyView(pendingView);
    else if (appeared && fitOnLoad && !adoptGroupView()) { // synced: the group's view instead of "fit"
        applyView(PendingView::Fit);
        pendingAutoFit = pendingView == PendingView::Fit; // no viewport yet
    } else if (resized)
        keepAutoFit();
    if (resized)
        reapplyPanLimit();
    updateDuration(); // media may have been added or removed
    syncAudio();
    requestUpdate();
}

void BoxImpl::setCursor(CursorShape c) {
    if (c == cursor)
        return;
    cursor = c;
    box.onCursorChange.notify(c);
}

EditEvent BoxImpl::editEvent(const MouseEvent& e, MouseButton button) const {
    EditEvent ev;
    ev.widget = e.position;
    ev.image = widgetToImage(e.position);
    ev.x = static_cast<int>(std::floor(ev.image.x));
    ev.y = static_cast<int>(std::floor(ev.image.y));
    ev.button = button;
    ev.modifiers = e.modifiers;
    const Size c = contentSize();
    ev.insideImage = ev.image.x >= 0 && ev.image.y >= 0 && ev.image.x < c.width && ev.image.y < c.height;
    return ev;
}

void BoxImpl::updateCursorHiding() {
    // fullscreen, resting pointer, no panel in sight: no cursor
    const bool hide = fullscreen && fullscreenHideCursor && pointerInside && !panning && !edit.pressed && !ui().shown() &&
                      now() - lastPointerMove >= panel->autoHideDelay;
    if (hide == cursorHidden)
        return;
    cursorHidden = hide;
    if (hide)
        setCursor(CursorShape::Hidden);
    else
        updateIdleCursor();
}

void BoxImpl::updateIdleCursor() {
    if (cursorHidden)
        return; // (until the pointer moves)
    if (panning)
        setCursor(CursorShape::ClosedHand);
    else if (edit.enabled && edit.brush && edit.hidePointer)
        setCursor(CursorShape::Hidden); // (the brush cursor shows where it is)
    else if ((markers.mode && markers.enabled) || edit.enabled)
        setCursor(CursorShape::Crosshair);
    else if (panMode)
        setCursor(CursorShape::OpenHand);
    else if (zoomMode)
        setCursor(CursorShape::ZoomIn);
    else
        setCursor(CursorShape::Arrow);
}

void BoxImpl::stopPanning() {
    if (!panning)
        return;
    panning = false;
    updateIdleCursor();
}

BoxImpl::BoxImpl(LoupeMediaBox& b) : box(b), panel(std::make_unique<panel::PanelView>(*this)) { resetHotkeys(); }

IControlPanel& BoxImpl::ui() const {
    if (customPanel)
        return *customPanel;
    return *panel;
}
void BoxImpl::panelRefresh() { ui().update(now()); }
void BoxImpl::panelSettingsChanged() {
    panel->settingsChanged();
    if (customPanel)
        customPanel->settingsChanged();
}

bool BoxImpl::setFullscreen(bool on) {
    if (on == fullscreen)
        return true;
    Cancelable cancel;
    box.onBeforeFullscreenChange.notify(on, cancel);
    if (cancel.canceled())
        return false;
    fullscreen = on;
    lastPointerMove = now(); // (the cursor hides only after a rest in fullscreen)
    altArmed = false;
    if (!on && cursorHidden) {
        cursorHidden = false;
        updateIdleCursor();
    }
    if (const double fit = fitFactor(); fit > 0) // the adapter resizes the view in the slot or a bit later
        viewKeep = {true, factor / fit, widgetToImage(freeCenter())};
    box.onFullscreenChange.notify(on);
    requestUpdate(); // the panel's fullscreen icon
    return true;
}
BoxImpl::~BoxImpl() { // (AudioEngine is complete here)
    if (customPanel)
        customPanel->detach();
    unsync();
}

} // namespace lmb::detail
