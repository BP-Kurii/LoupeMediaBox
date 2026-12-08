#pragma once

// Deblurring of the enhanced still: Richardson-Lucy deconvolution
// of the luma, the change added to all channels.
//   motion  - a line blur per pixel along the content's motion (MotionField of
//             the still enhancement), length = motion per frame x shutter
//   spatial - a Gaussian blur of the given sigma
// Runs on the still job's thread; slow (about a second per 1080p frame).

#include <atomic>

#include "lmb/image.h"
#include "media/still_enhance.h"

namespace lmb::detail {

struct DeblurSettings {
    double spatial = 0.0;  // 0 .. 1 (0: off)
    double radius = 1.5;   // sigma of the assumed Gaussian, pixels
    double motion = 0.0;   // 0 .. 1 (0: off)
    double shutter = 0.5;  // the part of the frame interval the shutter was open
    bool active() const { return spatial > 0 || motion > 0; }
    bool operator==(const DeblurSettings&) const = default;
};

// In place (premultiplied BGRA). `field` may be null or empty: no motion
// deblurring then. Returns false when stopped.
bool deblurStill(Image& img, const MotionField* field, const DeblurSettings& s, const std::atomic<bool>& stop);

} // namespace lmb::detail
