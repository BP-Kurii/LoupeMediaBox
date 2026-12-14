#pragma once

// Small value types shared by the whole API: sizes, points, rectangles, colors, and the
// hardware decoding modes.

#include <cstddef>
#include <cstdint>

namespace lmb {

// Room at the end of a settings or event struct for fields that later 1.x versions add. A
// program built against an older version allocates and passes these structs with its own
// size, so the size must not change within a major version: a new field takes its bytes from
// here. Old programs leave the bytes zero, so a field taken from here means "default / off"
// when it is zero, and only plain values (numbers, flags, enums) can go here.
template <std::size_t Bytes>
struct Reserved {
    static_assert(Bytes % 8 == 0, "whole 8-byte slots");
    alignas(8) std::byte bytes[Bytes]{};
    friend bool operator==(const Reserved&, const Reserved&) = default;
};

// Video decoding on the GPU through FFmpeg's hwaccel (box.hardwareDecoding).
// Off by default: a hardware decoder takes GPU memory (a 4K stream a few
// hundred MB), which can make other GPU programs (e.g. ML training) run out
// of memory. Auto tries the platform's APIs in order (Linux: VA-API, CUDA,
// VDPAU; Windows: D3D11VA, DXVA2, CUDA); a named API is tried alone.
// Without a working one, or when the GPU fails while decoding, the video is
// decoded in software. The environment variable LMB_HWDEC (off, auto, cuda,
// vaapi, vdpau, d3d11va, dxva2) overrides the setting for the whole process.
enum class HardwareDecoding : std::uint8_t { Off, Auto, Cuda, Vaapi, Vdpau, D3d11va, Dxva2 };

struct Size {
    int width = 0;
    int height = 0;

    constexpr bool isEmpty() const { return width <= 0 || height <= 0; }
    friend constexpr bool operator==(const Size&, const Size&) = default;
};

struct SizeF {
    double width = 0.0;
    double height = 0.0;

    constexpr bool isEmpty() const { return width <= 0.0 || height <= 0.0; }
    friend constexpr bool operator==(const SizeF&, const SizeF&) = default;
};

// Integer point (pixels).
struct Point {
    int x = 0;
    int y = 0;

    friend constexpr Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
    friend constexpr Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
    friend constexpr bool operator==(const Point&, const Point&) = default;
};

// Integer rectangle (pixels), half-open like RectF.
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    constexpr int right() const { return x + width; }
    constexpr int bottom() const { return y + height; }
    constexpr bool isEmpty() const { return width <= 0 || height <= 0; }
    constexpr Point topLeft() const { return {x, y}; }
    constexpr Size size() const { return {width, height}; }
    constexpr bool contains(Point p) const { return p.x >= x && p.x < right() && p.y >= y && p.y < bottom(); }
    // The smallest rectangle holding both (an empty one is ignored).
    constexpr Rect united(const Rect& o) const {
        if (o.isEmpty())
            return *this;
        if (isEmpty())
            return o;
        const int l = x < o.x ? x : o.x, t = y < o.y ? y : o.y;
        const int r = right() > o.right() ? right() : o.right(), b = bottom() > o.bottom() ? bottom() : o.bottom();
        return {l, t, r - l, b - t};
    }
    constexpr Rect intersected(const Rect& o) const {
        const int l = x > o.x ? x : o.x, t = y > o.y ? y : o.y;
        const int r = right() < o.right() ? right() : o.right(), b = bottom() < o.bottom() ? bottom() : o.bottom();
        return r > l && b > t ? Rect{l, t, r - l, b - t} : Rect{};
    }
    friend constexpr bool operator==(const Rect&, const Rect&) = default;
};

struct PointF {
    double x = 0.0;
    double y = 0.0;

    friend constexpr PointF operator+(PointF a, PointF b) { return {a.x + b.x, a.y + b.y}; }
    friend constexpr PointF operator-(PointF a, PointF b) { return {a.x - b.x, a.y - b.y}; }
    friend constexpr PointF operator*(PointF a, double s) { return {a.x * s, a.y * s}; }
    friend constexpr bool operator==(const PointF&, const PointF&) = default;
};

struct RectF {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;

    constexpr double right() const { return x + width; }
    constexpr double bottom() const { return y + height; }
    constexpr bool isEmpty() const { return width <= 0.0 || height <= 0.0; }
    // Half-open: the right and bottom edges are outside.
    constexpr bool contains(PointF p) const { return p.x >= x && p.x < right() && p.y >= y && p.y < bottom(); }
    constexpr PointF topLeft() const { return {x, y}; }
    constexpr PointF center() const { return {x + width / 2.0, y + height / 2.0}; }
    constexpr SizeF size() const { return {width, height}; }
    constexpr RectF intersected(const RectF& o) const {
        const double l = x > o.x ? x : o.x, t = y > o.y ? y : o.y;
        const double r = right() < o.right() ? right() : o.right(), b = bottom() < o.bottom() ? bottom() : o.bottom();
        return r > l && b > t ? RectF{l, t, r - l, b - t} : RectF{};
    }
    constexpr RectF united(const RectF& o) const {
        if (o.isEmpty())
            return *this;
        if (isEmpty())
            return o;
        const double l = x < o.x ? x : o.x, t = y < o.y ? y : o.y;
        const double r = right() > o.right() ? right() : o.right(), b = bottom() > o.bottom() ? bottom() : o.bottom();
        return {l, t, r - l, b - t};
    }
    friend constexpr bool operator==(const RectF&, const RectF&) = default;
};

// Straight (non-premultiplied) 8-bit RGBA color.
struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;

    static constexpr Color fromRgb(std::uint8_t r, std::uint8_t g, std::uint8_t b) { return {r, g, b, 255}; }
    static constexpr Color fromRgba(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) { return {r, g, b, a}; }
    // 0xRRGGBB, fully opaque.
    static constexpr Color fromHex(std::uint32_t rgb) {
        return {static_cast<std::uint8_t>((rgb >> 16) & 0xFF), static_cast<std::uint8_t>((rgb >> 8) & 0xFF),
                static_cast<std::uint8_t>(rgb & 0xFF), 255};
    }
    friend constexpr bool operator==(const Color&, const Color&) = default;
};

} // namespace lmb
