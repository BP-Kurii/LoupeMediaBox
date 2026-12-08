#pragma once

#include <cstdint>
#include <vector>

#include "lmb/vector_path.h"

namespace lmb::detail {

// Anti-aliased coverage (0..255 per pixel, row-major width*height) of the
// filled polygons: 16 sub-scanlines per row, exact area coverage along each
// sub-scanline. Pixel (x, y) covers [x, x+1) x [y, y+1).
std::vector<std::uint8_t> rasterizePolygons(const std::vector<std::vector<PointF>>& polygons, FillRule rule, int width,
                                            int height);
std::vector<std::uint8_t> rasterizePath(const VectorPath& path, FillRule rule, int width, int height);

} // namespace lmb::detail
