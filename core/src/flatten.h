#pragma once

#include <vector>

#include "lmb/vector_path.h"

namespace lmb::detail {

// One subpath flattened to points; `closed` when it ended with Close.
struct FlatContour {
    std::vector<PointF> points;
    bool closed = false;
};

// Curves flattened so the deviation stays below `tolerance` (same units as the path).
std::vector<FlatContour> flattenPath(const VectorPath& path, double tolerance);

} // namespace lmb::detail
