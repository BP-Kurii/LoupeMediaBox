#pragma once

// IControlPanel: a control panel the core draws and drives.
// The built-in panel is one implementation; a host sets its own with
// box.controlPanel.setImplementation(). Like the built-in one it is drawn on
// top of the scene (after markers and minimap), gets the mouse and keys first
// and works the same in every adapter. Its actions should go through the
// public box API (controlPanel.play(), currentTime, ...), so events and the
// cancelable onBefore* events apply. Coordinates are widget device pixels;
// box.devicePixelRatio() converts design sizes. Draw with lmb::Painter.
//
// (A panel made of native widgets instead is a dock area with the ControlPanel
// role, see lmb/docks.h.)

#include "lmb/export.h"
#include "lmb/input.h"
#include "lmb/types.h"

namespace lmb {

class LoupeMediaBox;
struct RenderTarget;

class LMB_API IControlPanel {
public:
    virtual ~IControlPanel() = default;

    // Set as the box's panel / replaced by another one (or the box goes away).
    virtual void attach(LoupeMediaBox& box) { (void)box; }
    virtual void detach() {}

    // Takes part now (e.g. media is loaded and there is room); false: not drawn, no input.
    virtual bool available() const = 0;
    // Visible at all (fading counts); controlPanel.isShown().
    virtual bool shown() const = 0;
    // The rectangle it covers while shown (the minimap goes above it); empty: none.
    virtual RectF area() const = 0;
    // Draws over the scene (premultiplied BGRA); called for every frame the box renders.
    virtual void render(const RenderTarget& target) = 0;

    // Input; true = used (not passed on to the minimap, markers or panning).
    virtual bool mousePress(const MouseEvent& e) { (void)e; return false; }
    // `panning`: the view is being panned (only counts as activity).
    virtual bool mouseMove(const MouseEvent& e, bool panning) { (void)e; (void)panning; return false; }
    virtual bool mouseRelease(const MouseEvent& e) { (void)e; return false; }
    virtual bool wheel(const WheelEvent& e) { (void)e; return false; }
    virtual void mouseLeave() {}
    // Keyboard focus inside the panel. `apply` = false only asks whether the key
    // would be used (adapters ask before letting the dialog/shortcut system have it).
    // Tab returning false leaves the panel: the adapter moves the focus on.
    virtual bool key(const KeyEvent& e, bool apply) { (void)e; (void)apply; return false; }
    virtual bool hasFocus() const { return false; }
    virtual void focusIn(FocusReason reason) { (void)reason; }
    virtual void focusOut() {}

    // From tick() and after state changes (play, pause, volume, ...): fades, auto hide.
    // Call box.requestUpdate() when the drawing changed.
    virtual void update(double now) { (void)now; }
    virtual bool animating() const { return false; } // keep the box ticking (a fade)
    virtual void timeChanged() {}                     // the playback position moved
    virtual void settingsChanged() {}                 // a controlPanel property or the media changed
};

} // namespace lmb
