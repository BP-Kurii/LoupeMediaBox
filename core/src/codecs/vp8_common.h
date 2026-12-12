#pragma once

// VP8 pieces shared by the WebP lossy decoder and encoder (RFC 6386): tables,
// prediction modes, edges, inverse transforms. Both sides must reconstruct
// identically, so there is only this one implementation.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lmb::detail::vp8 {

#include "codecs/vp8_tables.inc"

inline constexpr std::array<std::uint8_t, 16> kZigzag = {0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15};
inline constexpr std::array<std::uint8_t, 17> kBands = {0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7, 0};
inline constexpr std::uint8_t kCat3[] = {173, 148, 140, 0};
inline constexpr std::uint8_t kCat4[] = {176, 155, 140, 135, 0};
inline constexpr std::uint8_t kCat5[] = {180, 157, 141, 134, 130, 0};
inline constexpr std::uint8_t kCat6[] = {254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 0};
inline constexpr const std::uint8_t* kCatProbs[4] = {kCat3, kCat4, kCat5, kCat6};
inline constexpr int kCatBase[4] = {11, 19, 35, 67};

enum { B_DC, B_TM, B_VE, B_HE, B_LD, B_RD, B_VR, B_VL, B_HD, B_HU };
enum { DC_PRED, V_PRED, H_PRED, TM_PRED, B_PRED };

// RFC 6386 section 7: boolean entropy decoder.
inline int clip255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
inline int avg3(int a, int b, int c) { return (a + 2 * b + c + 2) >> 2; }
inline int avg2(int a, int b) { return (a + b + 1) >> 1; }


inline constexpr int kYmodeTree[8] = {-B_PRED, 2, 4, 6, -DC_PRED, -V_PRED, -H_PRED, -TM_PRED};
inline constexpr std::uint8_t kYmodeProbs[4] = {145, 156, 163, 128};
inline constexpr int kUvTree[6] = {-DC_PRED, 2, -V_PRED, 4, -H_PRED, -TM_PRED};
inline constexpr std::uint8_t kUvProbs[3] = {142, 114, 183};
inline constexpr int kBmodeTree[18] = {-B_DC, 2, -B_TM, 4, -B_VE, 6, 8, 12, -B_HE, 10, -B_RD, -B_VR, -B_LD, 14, -B_VL, 16, -B_HD, -B_HU};


inline void inverseWht(const std::int16_t* in, std::int16_t* out) {
    int tmp[16];
    for (int i = 0; i < 4; ++i) {
        const int a1 = in[i] + in[12 + i], b1 = in[4 + i] + in[8 + i];
        const int c1 = in[4 + i] - in[8 + i], d1 = in[i] - in[12 + i];
        tmp[i] = a1 + b1;
        tmp[4 + i] = c1 + d1;
        tmp[8 + i] = a1 - b1;
        tmp[12 + i] = d1 - c1;
    }
    for (int i = 0; i < 4; ++i) {
        const int* r = tmp + 4 * i;
        const int a1 = r[0] + r[3], b1 = r[1] + r[2], c1 = r[1] - r[2], d1 = r[0] - r[3];
        out[4 * i + 0] = static_cast<std::int16_t>((a1 + b1 + 3) >> 3);
        out[4 * i + 1] = static_cast<std::int16_t>((c1 + d1 + 3) >> 3);
        out[4 * i + 2] = static_cast<std::int16_t>((a1 - b1 + 3) >> 3);
        out[4 * i + 3] = static_cast<std::int16_t>((d1 - c1 + 3) >> 3);
    }
}

// RFC 6386 section 14.3: inverse DCT, added to the prediction in dst.
inline void inverseDctAdd(const std::int16_t* in, std::uint8_t* dst, int stride) {
    constexpr int c1k = 20091, s1k = 35468;
    // (a * k) >> 16 in 64 bits: damaged streams give coefficients whose product overflows an
    // int; for valid ones the result is the same as libwebp's 32-bit arithmetic
    const auto mul = [](int a, int k) { return static_cast<int>((std::int64_t{a} * k) >> 16); };
    int tmp[16];
    for (int i = 0; i < 4; ++i) {
        const int a1 = in[i] + in[8 + i];
        const int b1 = in[i] - in[8 + i];
        int t1 = mul(in[4 + i], s1k);
        int t2 = in[12 + i] + (mul(in[12 + i], c1k));
        const int c1 = t1 - t2;
        t1 = in[4 + i] + (mul(in[4 + i], c1k));
        t2 = mul(in[12 + i], s1k);
        const int d1 = t1 + t2;
        tmp[i] = a1 + d1;
        tmp[12 + i] = a1 - d1;
        tmp[4 + i] = b1 + c1;
        tmp[8 + i] = b1 - c1;
    }
    for (int i = 0; i < 4; ++i) {
        const int* r = tmp + 4 * i;
        const int a1 = r[0] + r[2];
        const int b1 = r[0] - r[2];
        int t1 = mul(r[1], s1k);
        int t2 = r[3] + (mul(r[3], c1k));
        const int c1 = t1 - t2;
        t1 = r[1] + (mul(r[1], c1k));
        t2 = mul(r[3], s1k);
        const int d1 = t1 + t2;
        std::uint8_t* o = dst + i * stride;
        o[0] = static_cast<std::uint8_t>(clip255(o[0] + ((a1 + d1 + 4) >> 3)));
        o[3] = static_cast<std::uint8_t>(clip255(o[3] + ((a1 - d1 + 4) >> 3)));
        o[1] = static_cast<std::uint8_t>(clip255(o[1] + ((b1 + c1 + 4) >> 3)));
        o[2] = static_cast<std::uint8_t>(clip255(o[2] + ((b1 - c1 + 4) >> 3)));
    }
}

// ---- intra prediction ----
// Edges outside the frame: above = 127, left = 129, above-left = 127
// on the top row and 129 on the left column (as in libwebp).
struct Edges {
    std::uint8_t top[16 + 4];  // above row + above-right
    std::uint8_t left[16];
    std::uint8_t topLeft;
    bool hasTop, hasLeft;
};

// Prediction edges of a block (127 above / 129 left outside the frame, like libwebp).
inline void makeEdges(const std::uint8_t* plane, int stride, int x0, int y0, int size, int mbx, int mby, int mbw, Edges& e,
                      bool withTopRight) {
    e.hasTop = mby > 0;
    e.hasLeft = mbx > 0;
    for (int i = 0; i < size; ++i) {
        e.top[i] = e.hasTop ? plane[static_cast<std::size_t>(y0 - 1) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x0 + i)] : 127;
        e.left[i] = e.hasLeft ? plane[static_cast<std::size_t>(y0 + i) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x0 - 1)] : 129;
    }
    if (!e.hasTop)
        e.topLeft = 127;
    else if (!e.hasLeft)
        e.topLeft = 129;
    else
        e.topLeft = plane[static_cast<std::size_t>(y0 - 1) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x0 - 1)];
    if (withTopRight) {
        for (int i = 0; i < 4; ++i) {
            std::uint8_t v = 127;
            if (e.hasTop) {
                if (mbx < mbw - 1)
                    v = plane[static_cast<std::size_t>(y0 - 1) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x0 + 16 + i)];
                else
                    v = e.top[15]; // rightmost macroblock: repeat the last above pixel
            }
            e.top[16 + i] = v;
        }
    }
}

inline void predictBlock(int mode, const Edges& e, int size, std::uint8_t* dst, int stride) {
    switch (mode) {
    case DC_PRED: {
        int sum = 0, shift = size == 16 ? 3 : 2;
        int dc;
        if (e.hasTop && e.hasLeft) {
            for (int i = 0; i < size; ++i)
                sum += e.top[i] + e.left[i];
            dc = (sum + size) >> (shift + 2);
        } else if (e.hasTop) {
            for (int i = 0; i < size; ++i)
                sum += e.top[i];
            dc = (sum + size / 2) >> (shift + 1);
        } else if (e.hasLeft) {
            for (int i = 0; i < size; ++i)
                sum += e.left[i];
            dc = (sum + size / 2) >> (shift + 1);
        } else {
            dc = 128;
        }
        for (int y = 0; y < size; ++y)
            std::memset(dst + y * stride, dc, static_cast<std::size_t>(size));
        break;
    }
    case V_PRED:
        for (int y = 0; y < size; ++y)
            std::memcpy(dst + y * stride, e.top, static_cast<std::size_t>(size));
        break;
    case H_PRED:
        for (int y = 0; y < size; ++y)
            std::memset(dst + y * stride, e.left[y], static_cast<std::size_t>(size));
        break;
    default: // TM_PRED
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                dst[y * stride + x] = static_cast<std::uint8_t>(clip255(e.left[y] + e.top[x] - e.topLeft));
        break;
    }
}

// 4x4 sub-block prediction (libwebp's DC4 ... HU4).
inline void predict4(int mode, const std::uint8_t* top /* [-1..7] valid */, const std::uint8_t* left, std::uint8_t* dst,
                     int stride) {
    const int X = top[-1];
    const int A = top[0], B = top[1], C = top[2], D = top[3], E = top[4], F = top[5], G = top[6], H = top[7];
    const int I = left[0], J = left[1], K = left[2], L = left[3];
    auto at = [&](int x, int y) -> std::uint8_t& { return dst[y * stride + x]; };
    switch (mode) {
    case B_DC: {
        int dc = 4;
        for (int i = 0; i < 4; ++i)
            dc += top[i] + left[i];
        for (int y = 0; y < 4; ++y)
            std::memset(dst + y * stride, dc >> 3, 4);
        break;
    }
    case B_TM:
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                at(x, y) = static_cast<std::uint8_t>(clip255(left[y] + top[x] - X));
        break;
    case B_VE: {
        const std::uint8_t v[4] = {static_cast<std::uint8_t>(avg3(X, A, B)), static_cast<std::uint8_t>(avg3(A, B, C)),
                                   static_cast<std::uint8_t>(avg3(B, C, D)), static_cast<std::uint8_t>(avg3(C, D, E))};
        for (int y = 0; y < 4; ++y)
            std::memcpy(dst + y * stride, v, 4);
        break;
    }
    case B_HE: {
        const int r[4] = {avg3(X, I, J), avg3(I, J, K), avg3(J, K, L), avg3(K, L, L)};
        for (int y = 0; y < 4; ++y)
            std::memset(dst + y * stride, r[y], 4);
        break;
    }
    case B_LD:
        at(0, 0) = static_cast<std::uint8_t>(avg3(A, B, C));
        at(1, 0) = at(0, 1) = static_cast<std::uint8_t>(avg3(B, C, D));
        at(2, 0) = at(1, 1) = at(0, 2) = static_cast<std::uint8_t>(avg3(C, D, E));
        at(3, 0) = at(2, 1) = at(1, 2) = at(0, 3) = static_cast<std::uint8_t>(avg3(D, E, F));
        at(3, 1) = at(2, 2) = at(1, 3) = static_cast<std::uint8_t>(avg3(E, F, G));
        at(3, 2) = at(2, 3) = static_cast<std::uint8_t>(avg3(F, G, H));
        at(3, 3) = static_cast<std::uint8_t>(avg3(G, H, H));
        break;
    case B_RD:
        at(0, 3) = static_cast<std::uint8_t>(avg3(J, K, L));
        at(1, 3) = at(0, 2) = static_cast<std::uint8_t>(avg3(I, J, K));
        at(2, 3) = at(1, 2) = at(0, 1) = static_cast<std::uint8_t>(avg3(X, I, J));
        at(3, 3) = at(2, 2) = at(1, 1) = at(0, 0) = static_cast<std::uint8_t>(avg3(A, X, I));
        at(3, 2) = at(2, 1) = at(1, 0) = static_cast<std::uint8_t>(avg3(B, A, X));
        at(3, 1) = at(2, 0) = static_cast<std::uint8_t>(avg3(C, B, A));
        at(3, 0) = static_cast<std::uint8_t>(avg3(D, C, B));
        break;
    case B_VR:
        at(0, 0) = at(1, 2) = static_cast<std::uint8_t>(avg2(X, A));
        at(1, 0) = at(2, 2) = static_cast<std::uint8_t>(avg2(A, B));
        at(2, 0) = at(3, 2) = static_cast<std::uint8_t>(avg2(B, C));
        at(3, 0) = static_cast<std::uint8_t>(avg2(C, D));
        at(0, 3) = static_cast<std::uint8_t>(avg3(K, J, I));
        at(0, 2) = static_cast<std::uint8_t>(avg3(J, I, X));
        at(0, 1) = at(1, 3) = static_cast<std::uint8_t>(avg3(I, X, A));
        at(1, 1) = at(2, 3) = static_cast<std::uint8_t>(avg3(X, A, B));
        at(2, 1) = at(3, 3) = static_cast<std::uint8_t>(avg3(A, B, C));
        at(3, 1) = static_cast<std::uint8_t>(avg3(B, C, D));
        break;
    case B_VL:
        at(0, 0) = static_cast<std::uint8_t>(avg2(A, B));
        at(1, 0) = at(0, 2) = static_cast<std::uint8_t>(avg2(B, C));
        at(2, 0) = at(1, 2) = static_cast<std::uint8_t>(avg2(C, D));
        at(3, 0) = at(2, 2) = static_cast<std::uint8_t>(avg2(D, E));
        at(0, 1) = static_cast<std::uint8_t>(avg3(A, B, C));
        at(1, 1) = at(0, 3) = static_cast<std::uint8_t>(avg3(B, C, D));
        at(2, 1) = at(1, 3) = static_cast<std::uint8_t>(avg3(C, D, E));
        at(3, 1) = at(2, 3) = static_cast<std::uint8_t>(avg3(D, E, F));
        at(3, 2) = static_cast<std::uint8_t>(avg3(E, F, G));
        at(3, 3) = static_cast<std::uint8_t>(avg3(F, G, H));
        break;
    case B_HD:
        at(0, 0) = at(2, 1) = static_cast<std::uint8_t>(avg2(I, X));
        at(0, 1) = at(2, 2) = static_cast<std::uint8_t>(avg2(J, I));
        at(0, 2) = at(2, 3) = static_cast<std::uint8_t>(avg2(K, J));
        at(0, 3) = static_cast<std::uint8_t>(avg2(L, K));
        at(3, 0) = static_cast<std::uint8_t>(avg3(A, B, C));
        at(2, 0) = static_cast<std::uint8_t>(avg3(X, A, B));
        at(1, 0) = at(3, 1) = static_cast<std::uint8_t>(avg3(I, X, A));
        at(1, 1) = at(3, 2) = static_cast<std::uint8_t>(avg3(J, I, X));
        at(1, 2) = at(3, 3) = static_cast<std::uint8_t>(avg3(K, J, I));
        at(1, 3) = static_cast<std::uint8_t>(avg3(L, K, J));
        break;
    default: // B_HU
        at(0, 0) = static_cast<std::uint8_t>(avg2(I, J));
        at(2, 0) = at(0, 1) = static_cast<std::uint8_t>(avg2(J, K));
        at(2, 1) = at(0, 2) = static_cast<std::uint8_t>(avg2(K, L));
        at(1, 0) = static_cast<std::uint8_t>(avg3(I, J, K));
        at(3, 0) = at(1, 1) = static_cast<std::uint8_t>(avg3(J, K, L));
        at(3, 1) = at(1, 2) = static_cast<std::uint8_t>(avg3(K, L, L));
        at(3, 2) = at(2, 2) = at(0, 3) = at(1, 3) = at(2, 3) = at(3, 3) = static_cast<std::uint8_t>(L);
        break;
    }
}

// The neighbours of 4x4 luma sub-block (bx, by) of a B_PRED macroblock whose
// pixels start at `mb`: top[0] = above-left, top[1..8] = above + above-right,
// left[0..3]. `e` are the macroblock's edges (with above-right).
inline void subblockNeighbours(const Edges& e, const std::uint8_t* mb, int stride, int bx, int by, std::uint8_t top[9],
                               std::uint8_t left[4]) {
    const std::uint8_t* d = mb + by * 4 * stride + bx * 4;
    if (by == 0)
        top[0] = bx == 0 ? e.topLeft : e.top[bx * 4 - 1];
    else
        top[0] = bx == 0 ? e.left[by * 4 - 1] : d[-stride - 1];
    for (int k = 0; k < 8; ++k) {
        if (by == 0)
            top[1 + k] = e.top[bx * 4 + k];
        else if (k < 4 || bx < 3)
            top[1 + k] = d[-stride + k];
        else
            top[1 + k] = e.top[16 + k - 4]; // right column: the macroblock's above-right
    }
    for (int k = 0; k < 4; ++k)
        left[k] = bx == 0 ? e.left[by * 4 + k] : d[k * stride - 1];
}

// ---- loop filter (RFC 6386 section 15; same structure as libwebp) ----
inline int abs0(int v) { return v < 0 ? -v : v; }
inline int sclip1(int v) { return std::clamp(v, -128, 127); }
inline int sclip2(int v) { return std::clamp(v, -16, 15); }
inline std::uint8_t clip1(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }

inline void filter2(std::uint8_t* p, int s) {
    const int p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s];
    const int a = 3 * (q0 - p0) + sclip1(p1 - q1);
    const int a1 = sclip2((a + 4) >> 3), a2 = sclip2((a + 3) >> 3);
    p[-s] = clip1(p0 + a2);
    p[0] = clip1(q0 - a1);
}
inline void filter4(std::uint8_t* p, int s) {
    const int p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s];
    const int a = 3 * (q0 - p0);
    const int a1 = sclip2((a + 4) >> 3), a2 = sclip2((a + 3) >> 3), a3 = (a1 + 1) >> 1;
    p[-2 * s] = clip1(p1 + a3);
    p[-s] = clip1(p0 + a2);
    p[0] = clip1(q0 - a1);
    p[s] = clip1(q1 - a3);
}
inline void filter6(std::uint8_t* p, int s) {
    const int p2 = p[-3 * s], p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s], q2 = p[2 * s];
    const int a = sclip1(3 * (q0 - p0) + sclip1(p1 - q1));
    const int a1 = (27 * a + 63) >> 7, a2 = (18 * a + 63) >> 7, a3 = (9 * a + 63) >> 7;
    p[-3 * s] = clip1(p2 + a3);
    p[-2 * s] = clip1(p1 + a2);
    p[-s] = clip1(p0 + a1);
    p[0] = clip1(q0 - a1);
    p[s] = clip1(q1 - a2);
    p[2 * s] = clip1(q2 - a3);
}
inline bool hev(const std::uint8_t* p, int s, int t) { return abs0(p[-2 * s] - p[-s]) > t || abs0(p[s] - p[0]) > t; }
inline bool needsFilter(const std::uint8_t* p, int s, int t) {
    return 4 * abs0(p[-s] - p[0]) + abs0(p[-2 * s] - p[s]) <= t;
}
inline bool needsFilter2(const std::uint8_t* p, int s, int t, int it) {
    const int p3 = p[-4 * s], p2 = p[-3 * s], p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s], q2 = p[2 * s], q3 = p[3 * s];
    if (4 * abs0(p0 - q0) + abs0(p1 - q1) > t)
        return false;
    return abs0(p3 - p2) <= it && abs0(p2 - p1) <= it && abs0(p1 - p0) <= it && abs0(q3 - q2) <= it &&
           abs0(q2 - q1) <= it && abs0(q1 - q0) <= it;
}
// hstride: across the edge; vstride: along the edge
inline void simpleEdge(std::uint8_t* p, int hstride, int vstride, int thresh) {
    const int t2 = 2 * thresh + 1;
    for (int i = 0; i < 16; ++i, p += vstride)
        if (needsFilter(p, hstride, t2))
            filter2(p, hstride);
}
inline void loop(std::uint8_t* p, int hstride, int vstride, int size, int thresh, int ithresh, int hevT, bool mbEdge) {
    const int t2 = 2 * thresh + 1;
    for (int i = 0; i < size; ++i, p += vstride) {
        if (!needsFilter2(p, hstride, t2, ithresh))
            continue;
        if (hev(p, hstride, hevT))
            filter2(p, hstride);
        else if (mbEdge)
            filter6(p, hstride);
        else
            filter4(p, hstride);
    }
}

// Filters the edges of one macroblock (left/top macroblock edges and, with
// `inner`, the inner 4x4 block edges) at filter `level` (1..63).
inline void filterMacroblock(std::uint8_t* yPlane, std::uint8_t* uPlane, std::uint8_t* vPlane, int ys, int uvs, int mbx, int mby,
                             int level, int sharpness, bool simple, bool inner) {
    int ilevel = level;
    if (sharpness > 0) {
        ilevel >>= sharpness > 4 ? 2 : 1;
        ilevel = std::min(ilevel, 9 - sharpness);
    }
    ilevel = std::max(ilevel, 1);
    const int limit = 2 * level + ilevel;
    const int hevT = level >= 40 ? 2 : level >= 15 ? 1 : 0;
    std::uint8_t* y = yPlane + static_cast<std::size_t>(mby * 16) * static_cast<std::size_t>(ys) + static_cast<std::size_t>(mbx * 16);
    std::uint8_t* u = uPlane + static_cast<std::size_t>(mby * 8) * static_cast<std::size_t>(uvs) + static_cast<std::size_t>(mbx * 8);
    std::uint8_t* v = vPlane + static_cast<std::size_t>(mby * 8) * static_cast<std::size_t>(uvs) + static_cast<std::size_t>(mbx * 8);
    if (simple) {
        if (mbx > 0)
            simpleEdge(y, 1, ys, limit + 4);
        if (inner)
            for (int k = 1; k < 4; ++k)
                simpleEdge(y + 4 * k, 1, ys, limit);
        if (mby > 0)
            simpleEdge(y, ys, 1, limit + 4);
        if (inner)
            for (int k = 1; k < 4; ++k)
                simpleEdge(y + 4 * k * ys, ys, 1, limit);
        return;
    }
    if (mbx > 0) {
        loop(y, 1, ys, 16, limit + 4, ilevel, hevT, true);
        loop(u, 1, uvs, 8, limit + 4, ilevel, hevT, true);
        loop(v, 1, uvs, 8, limit + 4, ilevel, hevT, true);
    }
    if (inner) {
        for (int k = 1; k < 4; ++k)
            loop(y + 4 * k, 1, ys, 16, limit, ilevel, hevT, false);
        loop(u + 4, 1, uvs, 8, limit, ilevel, hevT, false);
        loop(v + 4, 1, uvs, 8, limit, ilevel, hevT, false);
    }
    if (mby > 0) {
        loop(y, ys, 1, 16, limit + 4, ilevel, hevT, true);
        loop(u, uvs, 1, 8, limit + 4, ilevel, hevT, true);
        loop(v, uvs, 1, 8, limit + 4, ilevel, hevT, true);
    }
    if (inner) {
        for (int k = 1; k < 4; ++k)
            loop(y + 4 * k * ys, ys, 1, 16, limit, ilevel, hevT, false);
        loop(u + 4 * uvs, uvs, 1, 8, limit, ilevel, hevT, false);
        loop(v + 4 * uvs, uvs, 1, 8, limit, ilevel, hevT, false);
    }
}

} // namespace lmb::detail::vp8
