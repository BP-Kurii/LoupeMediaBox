#pragma once

// Editing hooks (`box.editing`): the library has no tools; it hands
// the host the mouse in image coordinates, pixel access (Layer::lockPixels),
// a brush cursor, a pixel grid and overlays (lmb/overlays.h).

#include "lmb/export.h"
#include "lmb/image.h"
#include "lmb/input.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

// What the edit events carry.
struct EditEvent {
    PointF image;             // image (document) coordinates, sub-pixel (vector tools)
    int x = 0, y = 0;         // the pixel under it (floor of image; raster tools)
    PointF widget;            // widget coordinates
    MouseButton button = MouseButton::None; // the edit button (None for hover / moves)
    Modifiers modifiers = Modifiers::None;
    bool insideImage = false; // within the document
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

class LMB_API Editing {
public:
    Editing(const Editing&) = delete;
    Editing& operator=(const Editing&) = delete;

    // While on, the edit button goes to the host (onEditPress/Move/Release, onEditHover)
    // instead of panning; the control panel, minimap and markers come first. Default false.
    Property<bool> enabled;
    Property<MouseButton> button;    // default Left
    bool isPressed() const;          // a stroke is going on (between press and release)

    // ---- the pixel grid: 1 device pixel lines between the image pixels, from a zoom on ----
    Property<bool> pixelGrid;           // default false
    Property<double> pixelGridMinZoom;  // default 8 (800 %)
    Property<Color> pixelGridColor;     // default white at alpha 40

    // ---- the brush cursor at the pointer (drawn by the core, follows the mouse) ----
    // Zoomed in (from brushExactMinZoom) it outlines exactly the pixels the brush covers,
    // centered on the pixel under the pointer; below that a circle. Black with white dashes.
    Property<bool> brushCursor;         // default false
    Property<double> brushRadius;       // image pixels, default 12 (0: one pixel)
    Property<double> brushExactMinZoom; // default 8
    Property<bool> hidePointer;         // the system cursor hidden while the brush cursor shows; default false

    // ---- typing: while on, every key but Tab goes to onEditKey (before the
    // hotkeys; a focused control panel comes first) and typed characters to onEditText.
    // Hosts turn it on while their text tool edits. Default false.
    Property<bool> textInput;
    // Where the text caret is (image coordinates; an empty rectangle: unknown). The adapters
    // put the input method's composition and candidate windows there while textInput is on.
    void setTextCursor(RectF rect);
    RectF textCursor() const;
    // The caret in widget device pixels (the view applied); empty while textInput is off or
    // without a caret. Adapters read it when they paint.
    RectF textCursorInWidget() const;
    // The covered pixels of your own brush (gray: nonzero = covered), its center pixel on the
    // pointer's pixel (width / 2, height / 2); a null image: the disk of brushRadius again.
    void setBrushStamp(const Image& stamp);

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Editing(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
