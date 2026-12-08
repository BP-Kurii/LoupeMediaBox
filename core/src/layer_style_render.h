#pragma once

// Layer styles: the effects of a LayerStyle as images around the layer.

#include <cstdint>
#include <vector>

#include "lmb/layer_style.h"

namespace lmb::detail {

// One effect, ready to composite: premultiplied BGRA covering the layer plus `margin`
// pixels on each side (its pixel (0, 0) is shape pixel (-margin, -margin)).
struct StyleImage {
    Image image;
    BlendMode mode = BlendMode::Normal;
    double opacity = 1.0;
    bool below = false; // under the layer's own pixels (drop shadow, outer glow)
};

struct StyleResult {
    int margin = 0;
    std::vector<StyleImage> images; // bottom to top
};

struct StyleInput {
    const Image* shape = nullptr; // the layer's pixels as shown (only the alpha is used)
    const Image* mask = nullptr;  // gray, null: none; mask pixel (x, y) = shape pixel (x * maskScale, y * maskScale)
    double maskScale = 1.0;       // mask pixels per shape pixel
    double pixelScale = 1.0;      // shape pixels per layer pixel (a reduced video frame: < 1); sizes are scaled by it
    double lightAngle = 120.0, lightAltitude = 30.0; // the document's global light
    int documentWidth = 0, documentHeight = 0;       // gradients / patterns not aligned with the layer
    double layerX = 0.0, layerY = 0.0;               // where layer pixel (0, 0) is in the document (unaligned fills)
    // only this part of the effect images (their pixels, margin included; empty: all): the
    // result's images are the window's size. Exact (up to float rounding) for the pixels at
    // least styleReach() inside the window when styleIsLocal().
    Rect window;
};

// The extra pixels around the layer the style draws into (in shape pixels).
int styleMargin(const LayerStyle& style, double pixelScale);
// How far a change of the shape changes the effects (in shape pixels).
int styleReach(const LayerStyle& style, double pixelScale);
// Whether the effects depend on the shape only nearby (no fills aligned with its bounds, no
// overlay shape burst): then a window can be computed again on its own.
bool styleIsLocal(const LayerStyle& style);

StyleResult renderLayerStyle(const StyleInput& in, const LayerStyle& style);

// A layer's computed effects with their mipmaps (LayerAccess::style / styleLevel).
struct StyleCache {
    std::uint64_t key = 0;
    StyleResult result;
    double pixelScale = 1.0;              // effect image pixels per layer pixel
    std::uint64_t content = 0, rest = 0;  // the key's parts: the shape's version, everything else
    std::vector<std::vector<Image>> mips; // per image: levels 1, 2, ...
};

} // namespace lmb::detail
