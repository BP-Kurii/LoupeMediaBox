#pragma once
// zoom.downscaleFilter below 100 % (downscale.cpp): the visible part of an image at the zoom
// factor. Output pixel (x, y) shows image point (ox + (x + 0.5) / factor, oy + (y + 0.5) / factor);
// a level image of `scale` (its size / the image size) covers the whole image.

#include "lmb/image.h"

namespace lmb::detail {

// `t` 0 .. 1: from `fine` (the level above the factor) to `coarse` (the one below)
void downscaleTrilinear(const Image& fine, double fineScale, const Image& coarse, double coarseScale, double t, double factor, double ox,
                        double oy, int w, int h, Image& dst);
// Lanczos-3 from `src` (scale >= factor)
void downscaleLanczos(const Image& src, double scale, double factor, double ox, double oy, int w, int h, Image& dst);

} // namespace lmb::detail
