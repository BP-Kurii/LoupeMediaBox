#pragma once

// Host overlays (`box.overlays`): shapes, texts and pictures the core
// draws over the layers in every frame (selections, crop frames, vector
// contours with handles, skeletons with labels, tool previews). Change an
// overlay only when it changes; for anything else there is
// LoupeMediaBox::onDrawOverlay (a Painter per frame).
//
// Drawn after the pixel grid, before the brush cursor, markers, minimap and
// panel; by `z`, then in the order they were added. Widths, dash lengths, text
// sizes and offsets are logical pixels (x devicePixelRatio): they stay the same
// on screen at any zoom.

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "lmb/export.h"
#include "lmb/image.h"
#include "lmb/property.h"
#include "lmb/types.h"
#include "lmb/vector_path.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; struct OverlayState; }

enum class OverlaySpace : std::uint8_t { Image, Widget }; // image (document) or widget coordinates
enum class OverlayAlign : std::uint8_t { Left, Center, Right };

class LMB_API Overlay {
    // (first: the properties below are bound to them)
    detail::BoxImpl& d_;
    std::unique_ptr<detail::OverlayState> s_;

public:
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;
    ~Overlay();

    Property<bool> visible;            // default true
    Property<int> z;                   // higher on top, default 0
    Property<OverlaySpace> space;      // default Image
    Property<double> opacity;          // 0 .. 1, default 1
    Property<Color> strokeColor;       // paths: the line; texts: the text color. Default white
    Property<double> strokeWidth;      // default 1 (0: no line)
    Property<Color> fillColor;         // paths: the inside; texts: a chip behind them. Default transparent
    Property<bool> antialiased;        // default true; false: crisp lines on the pixel grid
    Property<double> dashLength;       // on and off length, 0 (default): solid
    Property<double> dashOffset;
    Property<double> dashSpeed;        // per second: moving dashes ("marching ants"), default 0
    Property<Color> gapColor;          // the gaps between dashes (black for ants), default transparent
    // Seconds shown, then as long hidden (a text caret: 0.53); 0 (default): steady. A new
    // content (setPath/setText/setImage) or restartBlink() shows it at once, from then on.
    Property<double> blinkInterval;
    void restartBlink();

    // the content (one of)
    void setPath(const VectorPath& path);
    // A text at `anchor` (in `space`), moved by textOffset; size in logical pixels.
    void setText(const std::string& utf8, PointF anchor, double size = 12.0);
    Property<double> textOffsetX, textOffsetY; // logical pixels, default 0
    Property<OverlayAlign> textAlign;          // horizontal, around the anchor; default Left
    Property<double> textPadding;              // around the text in its chip, default 4
    Property<bool> keepInView;                 // texts: moved back into the widget; default false
    // A picture shown in `where` (in `space`), sampled nearest (a selection tint, a stamp preview).
    void setImage(const Image& image, RectF where);
    void clear();                              // no content

private:
    friend class Overlays;
    friend struct detail::BoxImpl;
    Overlay(detail::BoxImpl& d);
};

class LMB_API Overlays {
public:
    Overlays(const Overlays&) = delete;
    Overlays& operator=(const Overlays&) = delete;

    Overlay& add();                    // visible, on top of those with the same z
    bool remove(const Overlay& overlay);
    void clear();
    std::size_t count() const;
    Overlay& operator[](std::size_t index); // std::out_of_range if invalid

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Overlays(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
