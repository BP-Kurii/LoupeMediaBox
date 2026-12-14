#pragma once

// Dock areas (`box.docks.left/top/right/bottom`): the host puts its own tool
// windows at the edges of the box (a toolbox left, layers right, its own
// control panel at the bottom, ...). The core decides when an area is shown
// and where (geometry(), with a slide-in animation); the adapter places the
// host's native widget there (Qt: setDockWidget / setCustomControlPanel).
//
// Modes:
//   AutoReveal (default) - shown while the cursor touches that edge of the
//                          box or rests on the area, hidden hideDelay seconds
//                          after it left; over the image
//   Pinned               - always shown; the image area gets smaller (fit,
//                          fill and centering use the free area)
//   Hidden               - only through show() / toggle()
// Role ControlPanel: the area follows the built-in panel's rules instead
// (shown with media on mouse movement, hidden while playing after
// controlPanel.autoHideDelay); the built-in panel then steps back.
//
// Left and right areas span the box's height, top and bottom areas the width
// between them. Sizes are logical pixels (x devicePixelRatio).

#include <cstdint>

#include "lmb/export.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

enum class DockSide : std::uint8_t { Left, Top, Right, Bottom };
enum class DockMode : std::uint8_t { AutoReveal, Pinned, Hidden };
enum class DockRole : std::uint8_t { Tools, ControlPanel };

class LMB_API Dock {
public:
    Dock(const Dock&) = delete;
    Dock& operator=(const Dock&) = delete;

    Property<bool> enabled;        // the area has content (adapters set it with the widget), default false
    Property<DockMode> mode;       // default AutoReveal
    Property<DockRole> role;       // default Tools
    Property<double> size;         // width (left/right) or height (top/bottom), logical pixels, default 240
    Property<double> revealZone;   // logical pixels at the edge that reveal it, default 8
    Property<double> hideDelay;    // seconds after the cursor left, default 0.6
    Property<double> slideTime;    // seconds to slide in or out, default 0.15 (0: at once)

    DockSide side() const;
    void show();                   // shown until hide() (AutoReveal/Hidden); with onBeforeDockShow
    void hide();
    void toggle();
    bool isShown() const;          // visible at all (sliding in or out counts)
    double progress() const;       // 0 hidden .. 1 fully shown
    // Where the content goes now, in widget (device) pixels; moves while sliding.
    // Empty when hidden or disabled.
    RectF geometry() const;

private:
    friend class Docks;
    Dock(detail::BoxImpl& d, DockSide side);
    detail::BoxImpl& d_;
    DockSide side_;
};

class LMB_API Docks {
public:
    Docks(const Docks&) = delete;
    Docks& operator=(const Docks&) = delete;

    Dock& left;
    Dock& top;
    Dock& right;
    Dock& bottom;
    Dock& operator[](DockSide side);

    void hideAll();                 // ends show() on every area
    // All areas out of the way, the pinned ones too (the image gets the whole
    // viewport) and no auto reveal, until set false again (Photoshop's Tab).
    Property<bool> allHidden;       // default false
    void toggleAll();               // allHidden = !allHidden
    // The part of the box not covered by pinned areas (widget pixels).
    RectF freeArea() const;

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Docks(detail::BoxImpl& d);
    detail::BoxImpl& d_;
    Dock leftStorage_, topStorage_, rightStorage_, bottomStorage_; // behind the references above
};

} // namespace lmb
