// The blend modes: the W3C Compositing and Blending formulas (plus Photoshop's linear
// dodge/burn, subtract and divide), computed in float on unpremultiplied colors.

#include "blend.h"

#include <algorithm>
#include <cmath>

namespace lmb {

const char* blendModeName(BlendMode mode) {
    static const char* const names[kBlendModeCount] = {
        "Normal",     "Multiply",   "Screen",    "Overlay",    "Darken",     "Lighten",    "ColorDodge",
        "ColorBurn",  "HardLight",  "SoftLight", "Difference", "Exclusion",  "Hue",        "Saturation",
        "Color",      "Luminosity", "LinearDodge", "LinearBurn", "Subtract", "Divide"};
    const auto i = static_cast<int>(mode);
    return i >= 0 && i < kBlendModeCount ? names[i] : "Unknown";
}

namespace detail {

namespace {

float multiply(float b, float s) { return b * s; }
float screen(float b, float s) { return b + s - b * s; }
float hardLight(float b, float s) { return s <= 0.5f ? multiply(b, 2.0f * s) : screen(b, 2.0f * s - 1.0f); }

float colorDodge(float b, float s) {
    if (b <= 0.0f)
        return 0.0f;
    if (s >= 1.0f)
        return 1.0f;
    return std::min(1.0f, b / (1.0f - s));
}

float colorBurn(float b, float s) {
    if (b >= 1.0f)
        return 1.0f;
    if (s <= 0.0f)
        return 0.0f;
    return 1.0f - std::min(1.0f, (1.0f - b) / s);
}

float softLight(float b, float s) {
    if (s <= 0.5f)
        return b - (1.0f - 2.0f * s) * b * (1.0f - b);
    const float d = b <= 0.25f ? ((16.0f * b - 12.0f) * b + 4.0f) * b : std::sqrt(b);
    return b + (2.0f * s - 1.0f) * (d - b);
}

float separable(BlendMode m, float b, float s) {
    switch (m) {
    case BlendMode::Multiply: return multiply(b, s);
    case BlendMode::Screen: return screen(b, s);
    case BlendMode::Overlay: return hardLight(s, b); // HardLight with the layers swapped
    case BlendMode::Darken: return std::min(b, s);
    case BlendMode::Lighten: return std::max(b, s);
    case BlendMode::ColorDodge: return colorDodge(b, s);
    case BlendMode::ColorBurn: return colorBurn(b, s);
    case BlendMode::HardLight: return hardLight(b, s);
    case BlendMode::SoftLight: return softLight(b, s);
    case BlendMode::Difference: return std::fabs(b - s);
    case BlendMode::Exclusion: return b + s - 2.0f * b * s;
    case BlendMode::LinearDodge: return std::min(1.0f, b + s);
    case BlendMode::LinearBurn: return std::max(0.0f, b + s - 1.0f);
    case BlendMode::Subtract: return std::max(0.0f, b - s);
    case BlendMode::Divide: return s <= 0.0f ? 1.0f : std::min(1.0f, b / s);
    default: return s; // Normal
    }
}

// ---- non-separable helpers (W3C) ----
float lum(const float c[3]) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

void clipColor(float c[3]) {
    const float l = lum(c);
    const float n = std::min({c[0], c[1], c[2]});
    const float x = std::max({c[0], c[1], c[2]});
    for (int i = 0; i < 3; ++i) {
        if (n < 0.0f)
            c[i] = l + (c[i] - l) * l / (l - n);
        if (x > 1.0f)
            c[i] = l + (c[i] - l) * (1.0f - l) / (x - l);
    }
}

void setLum(const float c[3], float l, float out[3]) {
    const float d = l - lum(c);
    for (int i = 0; i < 3; ++i)
        out[i] = c[i] + d;
    clipColor(out);
}

float sat(const float c[3]) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }

void setSat(const float c[3], float s, float out[3]) {
    int maxI = 0, minI = 0;
    for (int i = 1; i < 3; ++i) {
        if (c[i] > c[maxI]) maxI = i;
        if (c[i] < c[minI]) minI = i;
    }
    if (maxI == minI) { // all equal
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    const int midI = 3 - maxI - minI;
    const float range = c[maxI] - c[minI];
    out[midI] = (c[midI] - c[minI]) * s / range;
    out[maxI] = s;
    out[minI] = 0.0f;
}

} // namespace

void blendColor(BlendMode mode, const float cb[3], const float cs[3], float out[3]) {
    float tmp[3];
    switch (mode) {
    case BlendMode::Hue:
        setSat(cs, sat(cb), tmp);
        setLum(tmp, lum(cb), out);
        return;
    case BlendMode::Saturation:
        setSat(cb, sat(cs), tmp);
        setLum(tmp, lum(cb), out);
        return;
    case BlendMode::Color:
        setLum(cs, lum(cb), out);
        return;
    case BlendMode::Luminosity:
        setLum(cb, lum(cs), out);
        return;
    default:
        for (int i = 0; i < 3; ++i)
            out[i] = separable(mode, cb[i], cs[i]);
    }
}

void blendPixel(BlendMode mode, const std::uint32_t s[4], std::uint32_t d[4]) {
    const float as = static_cast<float>(s[3]) / 255.0f;
    const float ab = static_cast<float>(d[3]) / 255.0f;
    if (as <= 0.0f)
        return;
    // BGRA (premultiplied) -> unpremultiplied RGB
    float cs[3], cb[3];
    for (int i = 0; i < 3; ++i) {
        cs[i] = static_cast<float>(s[2 - i]) / 255.0f / as;
        cb[i] = ab > 0.0f ? static_cast<float>(d[2 - i]) / 255.0f / ab : 0.0f;
    }
    float b[3];
    blendColor(mode, cb, cs, b);
    for (int i = 0; i < 3; ++i) {
        const float psrc = static_cast<float>(s[2 - i]) / 255.0f;
        const float pdst = static_cast<float>(d[2 - i]) / 255.0f;
        const float co = psrc * (1.0f - ab) + pdst * (1.0f - as) + as * ab * std::clamp(b[i], 0.0f, 1.0f);
        d[2 - i] = static_cast<std::uint32_t>(std::lround(std::clamp(co, 0.0f, 1.0f) * 255.0f));
    }
    const float ao = as + ab - as * ab;
    d[3] = static_cast<std::uint32_t>(std::lround(std::clamp(ao, 0.0f, 1.0f) * 255.0f));
}

} // namespace detail
} // namespace lmb
