#pragma once

// The minimap (`box.minimap`), VLC's "interactive zoom": a small picture of
// the whole image in a corner with a frame around the visible part. A click
// centers the view there and dragging keeps moving it; an optional slider
// below the picture sets the zoom. It shows the current frame of videos.
//
// The core draws it into render() output (like the control panel), above the
// image and markers and below the panel; in a bottom corner it stays above
// the panel. Hidden by default.

#include <cstdint>

#include "lmb/export.h"
#include "lmb/property.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

enum class MinimapCorner : std::uint8_t { TopLeft, TopRight, BottomLeft, BottomRight };

class LMB_API Minimap {
public:
    Minimap(const Minimap&) = delete;
    Minimap& operator=(const Minimap&) = delete;

    Property<bool> visible;              // default false (see box.showMinimap())
    Property<MinimapCorner> corner;      // default TopRight
    Property<double> size;               // longest side of the picture, logical pixels, default 200
    Property<double> opacity;            // 0 .. 1, default 0.9
    Property<bool> clickToJump;          // click/drag in the picture moves the view, default true
    Property<bool> zoomSlider;           // a zoom slider below the picture, default false
    Property<bool> autoHide;             // hidden while the whole image is in view, default true

    // Visible and drawn right now (visible, content, not auto-hidden, room for it).
    bool isShown() const;

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Minimap(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
