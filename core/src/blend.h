#pragma once

#include <cstdint>

#include "lmb/blend_mode.h"

namespace lmb::detail {

// Composites source s over backdrop d with the given mode. Both are
// premultiplied B, G, R, A in 0..255 (as uint32 for headroom); d is updated.
// W3C formula: co = cs*(1-ab) + cb*(1-as) + as*ab*B(Cb, Cs), ao = as + ab - as*ab.
void blendPixel(BlendMode mode, const std::uint32_t s[4], std::uint32_t d[4]);

// The blend function B for unpremultiplied colors in 0..1 (R, G, B order).
void blendColor(BlendMode mode, const float cb[3], const float cs[3], float out[3]);

} // namespace lmb::detail
