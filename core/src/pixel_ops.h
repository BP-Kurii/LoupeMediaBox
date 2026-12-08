#pragma once

// Small pixel helpers: premultiplying, dividing by 255 with rounding, half floats, sRGB.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cstdint>

#include "lmb/types.h"

namespace lmb::detail {

// Exact round(v / 255) for v in [0, 65535].
// Linear light (0..1, clamped) -> an sRGB-encoded 8-bit value (float images: PSD 32 bit, TIFF float).
inline std::uint8_t linearToSrgb8(double v) {
    v = std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : 0.0;
    const double s = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
    return static_cast<std::uint8_t>(std::lround(s * 255.0));
}

// IEEE 754 binary16 -> float.
inline float halfToFloat(std::uint16_t h) {
    const std::uint32_t sign = (h & 0x8000u) << 16, exp = (h >> 10) & 0x1Fu, mant = h & 0x3FFu;
    std::uint32_t bits;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else { // subnormal: normalize
            int e = -1;
            std::uint32_t m = mant;
            do {
                ++e;
                m <<= 1;
            } while ((m & 0x400u) == 0);
            bits = sign | static_cast<std::uint32_t>(127 - 15 - e) << 23 | (m & 0x3FFu) << 13;
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | mant << 13;
    } else {
        bits = sign | (exp + 127 - 15) << 23 | mant << 13;
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

inline std::uint8_t div255(std::uint32_t v) {
    return static_cast<std::uint8_t>((v + 128u + ((v + 128u) >> 8)) >> 8);
}

// Writes a straight RGBA color as premultiplied B, G, R, A.
inline void storePremultiplied(std::uint8_t* p, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    p[0] = div255(std::uint32_t{b} * a);
    p[1] = div255(std::uint32_t{g} * a);
    p[2] = div255(std::uint32_t{r} * a);
    p[3] = a;
}

inline void storePremultiplied(std::uint8_t* p, Color c) { storePremultiplied(p, c.r, c.g, c.b, c.a); }

// Straight BGRA in place to premultiplied (opaque pixels stay as they are).
inline void premultiplyBgra(std::uint8_t* p, std::size_t pixels) {
    for (std::size_t i = 0; i < pixels; ++i, p += 4)
        if (p[3] != 255) {
            const std::uint8_t a = p[3];
            p[0] = div255(std::uint32_t{p[0]} * a);
            p[1] = div255(std::uint32_t{p[1]} * a);
            p[2] = div255(std::uint32_t{p[2]} * a);
        }
}

inline std::uint8_t unpremultiply(std::uint8_t v, std::uint8_t a) {
    if (a == 0)
        return 0;
    const std::uint32_t r = (std::uint32_t{v} * 255u + a / 2u) / a;
    return static_cast<std::uint8_t>(r > 255u ? 255u : r);
}

} // namespace lmb::detail
