#pragma once

// The CPU compositor's interface: a program of layer operations (Push / Layer / Pop) per
// pixel, view parameters, and the rows to render.

#include <cstdint>
#include <memory>
#include <vector>

#include "lmb/loupe_media_box.h"

namespace lmb::detail {

struct RenderParams {
    double factor = 1.0;
    double offsetX = 0.0;
    double offsetY = 0.0;
    bool nearest = true;
    bool upscale = false;        // image layers above 100 %: the enhanced upscaling raster (Auto + zoom.enhancedUpscaling)
    DownscaleFilter downscale = DownscaleFilter::Mipmap; // image layers below 100 % (not nearest)
    bool drawBackground = true;  // false: transparent outside and behind the image
    Color backgroundColor;
    TransparencyBackground transparency = TransparencyBackground::Checkerboard;
    Color transparencyColor;
    Color checkerColor1;
    Color checkerColor2;
    int checkerSize = 8;
};

struct RenderLayer {
    const Image* image = nullptr;  // the image or one of its mipmap levels
    double scale = 1.0;            // level size / full size (1, 1/2, 1/4, ...; a vector raster: the zoom factor)
    double originX = 0.0;          // image coordinates of the level's pixel (0, 0) (vector rasters of a region)
    double originY = 0.0;
    bool screen = false;           // already in target pixels (a cached part of the view): pixel (x, y) = target (x, y)
    const Layer* source = nullptr; // the layer it comes from (layer cache)
    std::uint64_t version = 0;     // its renderVersion when the program was built
    Affine toDoc;                  // layer pixels (origin/scale applied) -> document (layer.transform; identity: at the origin)
};

// One step of the per-pixel compositing program (a small stack machine):
//   Push  - start an isolated group: a new transparent accumulator
//   Layer - composite layers[layer] into the top accumulator
//   Pop   - composite the top accumulator into the one below it
// The program starts with one transparent accumulator; at the end it is
// composited over the transparency background (checkerboard / solid color).
struct RenderOp {
    enum class Type : std::uint8_t { Push, Layer, Pop };
    Type type = Type::Layer;
    int layer = -1;                     // Layer: index into the layers list
    BlendMode mode = BlendMode::Normal; // Layer, Pop
    double opacity = 1.0;               // Layer, Pop
    int mask = -1;                      // Layer, Pop: index into layers (a gray mask image), -1 = none
    const Layer* source = nullptr;      // Push/Pop: the group (null for a blend scope pair)
};

struct RenderProgram {
    std::vector<RenderLayer> layers;
    std::vector<RenderOp> ops;
    std::vector<std::shared_ptr<const Image>> owned; // images made just for this program (layers point into them)
};

// CPU compositor (premultiplied BGRA), multi-threaded for large targets.
// `clip`: only that part of the target (the rest stays as it is); nullptr: all of it.
void renderProgram(const RenderProgram& program, Size content, const RenderParams& params, const RenderTarget& target,
                   const Rect* clip = nullptr);

} // namespace lmb::detail
