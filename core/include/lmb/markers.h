#pragma once

// Markers (`box.markers`): numbered points on the image, e.g. to compare the
// same spot in several synced boxes. Positions are image coordinates
// (content pixels, sub-pixel), so they stay on the spot under zoom and pan;
// size and line width are screen sizes (independent of the zoom).
//
// Disabled by default: then markers are neither drawn nor placed with the
// mouse. With markers enabled, the mouse places them in marker mode (left
// click adds, right click removes the nearest one) or, outside marker mode,
// with the configured modifiers held (default Ctrl+click).
// The functions below always work, also while disabled (like zoomLocked).

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

#include "lmb/export.h"
#include "lmb/input.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

enum class MarkerStyle : std::uint8_t {
    Crosshair, // a ring with four arms (default)
    Cross,     // a plain "+"
    Circle,    // a ring
    Dot,       // a filled dot
};

// Single: every marker in `color`. Sequence: marker i in colorSequence[i % n].
enum class MarkerColorMode : std::uint8_t { Single, Sequence };

class LMB_API Marker {
public:
    Marker(const Marker&) = delete;
    Marker& operator=(const Marker&) = delete;

    // Image coordinates. Setting one fires onBeforeMarkerMove / onMarkerMove.
    Property<double> x;
    Property<double> y;
    // Both at once (one event).
    bool moveTo(double newX, double newY);

    std::size_t index() const;  // position in box.markers (numbers start at index + 1)
    Color color() const;        // the color it is drawn in (color mode)

private:
    friend struct detail::BoxImpl;
    friend class Markers;
    Marker(detail::BoxImpl& d, double px, double py);
    detail::BoxImpl& d_;
    double x_;
    double y_;
};

class LMB_API Markers {
public:
    Markers(const Markers&) = delete;
    Markers& operator=(const Markers&) = delete;

    Property<bool> enabled;                    // drawn + mouse; default false
    Property<MarkerStyle> style;               // default Crosshair
    Property<bool> numbered;                   // number next to each marker, default true
    Property<MarkerColorMode> colorMode;       // default Single
    Property<Color> color;                     // default #ffd23f (yellow)
    Property<std::vector<Color>> colorSequence; // default red, blue, yellow, green, violet, cyan, orange, magenta
    Property<double> size;                     // radius in logical pixels (x devicePixelRatio), default 7
    Property<double> lineWidth;                // logical pixels, default 1.5
    Property<Modifiers> modifiers;             // held to place/remove outside marker mode, default Ctrl

    // Marker mode: plain clicks place (left) and remove (right) markers.
    void enterMarkerMode();
    void exitMarkerMode();
    bool markerModeActive() const;

    // Adds a marker at image coordinates; nullptr when onBeforeMarkerAdd canceled it.
    Marker* add(double x, double y);
    // Removes marker `index` (std::out_of_range if invalid); false when canceled.
    bool remove(std::size_t index);
    // Removes the marker nearest to (x, y) within maxDistance image pixels;
    // its former index, or -1 when there is none (or it was canceled).
    int removeNear(double x, double y, double maxDistance = std::numeric_limits<double>::infinity());
    // The index of the nearest marker within maxDistance, -1 if none.
    int nearest(double x, double y, double maxDistance = std::numeric_limits<double>::infinity()) const;
    void removeAll(); // each removal can be canceled on its own

    std::size_t count() const;
    bool isEmpty() const { return count() == 0; }
    Marker& operator[](std::size_t index);             // std::out_of_range if invalid
    const Marker& operator[](std::size_t index) const;

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Markers(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
