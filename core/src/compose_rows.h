#pragma once
// Row operations of the renderer's fast path on packed premultiplied BGRA (0xAARRGGBB in a
// little-endian uint32): a scalar reference and SSE2 versions (x86-64 always has SSE2)
// with exactly the same rounding, so the output is bit-identical (tests/test_compose_rows.cpp).

#include <cstdint>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define LMB_HAVE_SSE2 1
#include <emmintrin.h>
#endif

namespace lmb::detail {

// Where one target column (or row) samples a source image.
struct AxisSample {
    int i0 = 0;
    int i1 = 0;
    std::uint32_t w1 = 0; // weight of i1, 0..256 (bilinear)
    bool valid = false;
};

namespace rows {

// ---- scalar reference ----
// Same rounding as div255 per channel, two channels per multiplication.
inline std::uint32_t mul255x2(std::uint32_t pair, std::uint32_t f) {
    const std::uint32_t t = pair * f + 0x00800080u;
    return ((t + ((t >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
}
inline std::uint32_t scalePixel(std::uint32_t p, std::uint32_t f) {
    return mul255x2(p & 0x00FF00FFu, f) | (mul255x2((p >> 8) & 0x00FF00FFu, f) << 8);
}
// source over destination (premultiplied)
inline std::uint32_t overPixel(std::uint32_t s, std::uint32_t d) {
    const std::uint32_t sa = s >> 24;
    if (sa == 255u)
        return s;
    if (sa == 0u)
        return d;
    return s + scalePixel(d, 255u - sa);
}
inline std::uint32_t loadPixel(const std::uint8_t* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
inline std::uint32_t bilinearPixel(const std::uint8_t* r0, const std::uint8_t* r1, const AxisSample& sx, std::uint32_t wy1) {
    const std::uint32_t wx1 = sx.w1, wx0 = 256u - sx.w1, wy0 = 256u - wy1;
    const std::uint8_t* a = r0 + sx.i0 * 4;
    const std::uint8_t* b = r0 + sx.i1 * 4;
    const std::uint8_t* c = r1 + sx.i0 * 4;
    const std::uint8_t* d = r1 + sx.i1 * 4;
    std::uint32_t out = 0;
    for (int k = 0; k < 4; ++k) {
        const std::uint32_t top = a[k] * wx0 + b[k] * wx1, bottom = c[k] * wx0 + d[k] * wx1;
        out |= ((top * wy0 + bottom * wy1 + 32768u) >> 16) << (8 * k);
    }
    return out;
}

// acc[x] = over(src[x] x opacity, acc[x])
inline void overRowScalar(std::uint32_t* acc, const std::uint32_t* src, int n, std::uint32_t opacity) {
    for (int x = 0; x < n; ++x) {
        std::uint32_t p = src[x];
        if (opacity < 255u)
            p = scalePixel(p, opacity);
        acc[x] = overPixel(p, acc[x]);
    }
}
// out[x] = over(acc[x], bg[x])
inline void overBackgroundScalar(std::uint32_t* out, const std::uint32_t* acc, const std::uint32_t* bg, int n) {
    for (int x = 0; x < n; ++x)
        out[x] = overPixel(acc[x], bg[x]);
}
// out[x] = bilinear sample of rows r0/r1 (weight wy1 of r1) at cols[x]; 0 where not valid
inline void bilinearRowScalar(std::uint32_t* out, const std::uint8_t* r0, const std::uint8_t* r1, const AxisSample* cols, int n,
                              std::uint32_t wy1) {
    for (int x = 0; x < n; ++x)
        out[x] = cols[x].valid ? bilinearPixel(r0, r1, cols[x], wy1) : 0u;
}

#ifdef LMB_HAVE_SSE2
// 4 pixels x f (div255 rounding); f in every 16-bit lane, per pixel (fLo for pixels 0-1, fHi for 2-3)
inline __m128i scale4(__m128i p, __m128i fLo, __m128i fHi) {
    const __m128i zero = _mm_setzero_si128(), half = _mm_set1_epi16(0x80);
    __m128i lo = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(p, zero), fLo), half);
    __m128i hi = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(p, zero), fHi), half);
    lo = _mm_srli_epi16(_mm_add_epi16(lo, _mm_srli_epi16(lo, 8)), 8);
    hi = _mm_srli_epi16(_mm_add_epi16(hi, _mm_srli_epi16(hi, 8)), 8);
    return _mm_packus_epi16(lo, hi);
}

// 4 pixels: over(s, d)
inline __m128i over4(__m128i s, __m128i d) {
    const __m128i alpha = _mm_srli_epi32(s, 24);
    const __m128i inv32 = _mm_sub_epi32(_mm_set1_epi32(255), alpha);
    const __m128i inv16 = _mm_unpacklo_epi16(_mm_packs_epi32(inv32, inv32), _mm_packs_epi32(inv32, inv32)); // i0 i0 i1 i1 i2 i2 i3 i3
    const __m128i fLo = _mm_unpacklo_epi32(inv16, inv16), fHi = _mm_unpackhi_epi32(inv16, inv16);
    const __m128i blended = _mm_add_epi32(s, scale4(d, fLo, fHi)); // (packed add like the scalar code)
    const __m128i transparent = _mm_cmpeq_epi32(alpha, _mm_setzero_si128()); // sa == 0: d
    return _mm_or_si128(_mm_and_si128(transparent, d), _mm_andnot_si128(transparent, blended));
}

inline void overRow(std::uint32_t* acc, const std::uint32_t* src, int n, std::uint32_t opacity) {
    int x = 0;
    const __m128i f = _mm_set1_epi16(static_cast<short>(opacity));
    for (; x + 4 <= n; x += 4) {
        __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x));
        if (opacity < 255u)
            s = scale4(s, f, f);
        const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(acc + x));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(acc + x), over4(s, d));
    }
    overRowScalar(acc + x, src + x, n - x, opacity);
}

inline void overBackground(std::uint32_t* out, const std::uint32_t* acc, const std::uint32_t* bg, int n) {
    int x = 0;
    for (; x + 4 <= n; x += 4)
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + x), over4(_mm_loadu_si128(reinterpret_cast<const __m128i*>(acc + x)),
                                                                    _mm_loadu_si128(reinterpret_cast<const __m128i*>(bg + x))));
    overBackgroundScalar(out + x, acc + x, bg + x, n - x);
}

// (top * wy0 + bottom * wy1 + 32768) >> 16 for 8 16-bit lanes (top, bottom <= 65280, weights <= 256)
inline __m128i lerpRows(__m128i top, __m128i bottom, __m128i wy0, __m128i wy1) {
    const __m128i tl = _mm_mullo_epi16(top, wy0), th = _mm_mulhi_epu16(top, wy0);
    const __m128i bl = _mm_mullo_epi16(bottom, wy1), bh = _mm_mulhi_epu16(bottom, wy1);
    const __m128i round = _mm_set1_epi32(32768);
    const __m128i lo = _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(_mm_unpacklo_epi16(tl, th), _mm_unpacklo_epi16(bl, bh)), round), 16);
    const __m128i hi = _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(_mm_unpackhi_epi16(tl, th), _mm_unpackhi_epi16(bl, bh)), round), 16);
    return _mm_packs_epi32(lo, hi); // (values <= 255)
}

inline void bilinearRow(std::uint32_t* out, const std::uint8_t* r0, const std::uint8_t* r1, const AxisSample* cols, int n,
                        std::uint32_t wy1) {
    const __m128i zero = _mm_setzero_si128();
    const __m128i vy1 = _mm_set1_epi16(static_cast<short>(wy1)), vy0 = _mm_set1_epi16(static_cast<short>(256u - wy1));
    auto pair = [&](const std::uint8_t* row, int i, int j) { // two pixels as 8 16-bit lanes
        return _mm_unpacklo_epi8(_mm_unpacklo_epi32(_mm_cvtsi32_si128(static_cast<int>(loadPixel(row + i * 4))),
                                                    _mm_cvtsi32_si128(static_cast<int>(loadPixel(row + j * 4)))),
                                 zero);
    };
    int x = 0;
    for (; x + 2 <= n; x += 2) {
        const AxisSample& a = cols[x];
        const AxisSample& b = cols[x + 1];
        if (!a.valid || !b.valid) {
            out[x] = a.valid ? bilinearPixel(r0, r1, a, wy1) : 0u;
            out[x + 1] = b.valid ? bilinearPixel(r0, r1, b, wy1) : 0u;
            continue;
        }
        const __m128i wx1 = _mm_unpacklo_epi64(_mm_set1_epi16(static_cast<short>(a.w1)), _mm_set1_epi16(static_cast<short>(b.w1)));
        const __m128i wx0 = _mm_sub_epi16(_mm_set1_epi16(256), wx1);
        const __m128i top = _mm_add_epi16(_mm_mullo_epi16(pair(r0, a.i0, b.i0), wx0), _mm_mullo_epi16(pair(r0, a.i1, b.i1), wx1));
        const __m128i bottom = _mm_add_epi16(_mm_mullo_epi16(pair(r1, a.i0, b.i0), wx0), _mm_mullo_epi16(pair(r1, a.i1, b.i1), wx1));
        const __m128i v = lerpRows(top, bottom, vy0, vy1);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(out + x), _mm_packus_epi16(v, v));
    }
    bilinearRowScalar(out + x, r0, r1, cols + x, n - x, wy1);
}
#else
inline void overRow(std::uint32_t* acc, const std::uint32_t* src, int n, std::uint32_t opacity) { overRowScalar(acc, src, n, opacity); }
inline void overBackground(std::uint32_t* out, const std::uint32_t* acc, const std::uint32_t* bg, int n) {
    overBackgroundScalar(out, acc, bg, n);
}
inline void bilinearRow(std::uint32_t* out, const std::uint8_t* r0, const std::uint8_t* r1, const AxisSample* cols, int n,
                        std::uint32_t wy1) {
    bilinearRowScalar(out, r0, r1, cols, n, wy1);
}
#endif

} // namespace rows
} // namespace lmb::detail
