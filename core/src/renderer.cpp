// The CPU compositor: runs the layer program for every pixel of the view, bottom layer
// first. Plain normal layers take a fast row-wise path on packed pixels (compose_rows.h);
// everything else (blend modes, masks, isolated groups, free rotation) the general path.
// Rows are split into bands on the render pool for big frames.

#include "renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>

#include "blend.h"
#include "compose_rows.h"
#include "render_pool.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

using rows::loadPixel;
using rows::overPixel;

// Target pixel i has its center at i + 0.5; in image space that is
// u = (i + 0.5 - offset) / factor.
void buildAxis(std::vector<AxisSample>& out, int n, double offset, double factor, int extent, bool nearest) {
    out.assign(static_cast<std::size_t>(n), AxisSample{});
    for (int i = 0; i < n; ++i) {
        const double u = (i + 0.5 - offset) / factor;
        if (!(u >= 0.0 && u < extent))
            continue;
        AxisSample& s = out[static_cast<std::size_t>(i)];
        s.valid = true;
        if (nearest) {
            int idx = static_cast<int>(u);
            if (idx >= extent)
                idx = extent - 1;
            s.i0 = s.i1 = idx;
        } else {
            const double pos = u - 0.5;
            const double fl = std::floor(pos);
            int x0 = static_cast<int>(fl);
            int x1 = x0 + 1;
            s.w1 = static_cast<std::uint32_t>(std::lround((pos - fl) * 256.0));
            if (x0 < 0) x0 = 0;
            if (x1 < 0) x1 = 0;
            if (x0 >= extent) x0 = extent - 1;
            if (x1 >= extent) x1 = extent - 1;
            s.i0 = x0;
            s.i1 = x1;
        }
    }
}

// Parity of the checkerboard square for each column/row; the squares move
// with the image (anchored at its top-left corner) but keep their size.
void buildChecker(std::vector<std::uint8_t>& out, int n, double offset, int size) {
    out.resize(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        out[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(static_cast<long long>(std::floor((i - offset) / size)) & 1);
}

struct Premul {
    std::uint8_t c[4];
};

Premul premul(Color c) {
    Premul p{};
    storePremultiplied(p.c, c);
    return p;
}

inline void sampleBilinear(const Image& img, const AxisSample& sx, const AxisSample& sy, std::uint32_t out[4]) {
    const std::uint8_t* r0 = img.scanLine(sy.i0);
    const std::uint8_t* r1 = img.scanLine(sy.i1);
    const std::uint8_t* p00 = r0 + sx.i0 * 4;
    const std::uint8_t* p10 = r0 + sx.i1 * 4;
    const std::uint8_t* p01 = r1 + sx.i0 * 4;
    const std::uint8_t* p11 = r1 + sx.i1 * 4;
    const std::uint32_t wx1 = sx.w1, wx0 = 256u - sx.w1;
    const std::uint32_t wy1 = sy.w1, wy0 = 256u - sy.w1;
    for (int k = 0; k < 4; ++k) {
        const std::uint32_t top = p00[k] * wx0 + p10[k] * wx1;
        const std::uint32_t bottom = p01[k] * wx0 + p11[k] * wx1;
        out[k] = (top * wy0 + bottom * wy1 + 32768u) >> 16;
    }
}

} // namespace

void renderProgram(const RenderProgram& program, Size content, const RenderParams& params, const RenderTarget& target, const Rect* clip) {
    if (target.data == nullptr || target.width <= 0 || target.height <= 0 || target.stride < target.width * 4)
        return;

    const int tw = target.width;
    const int th = target.height;
    // the part to draw: [clipX0, clipX1) x [clipY0, clipY1)
    const Rect area = clip ? clip->intersected({0, 0, tw, th}) : Rect{0, 0, tw, th};
    if (area.isEmpty())
        return;
    const int clipX0 = area.x, clipX1 = area.right(), clipY0 = area.y, clipY1 = area.bottom();
    const double f = params.factor > 0.0 ? params.factor : 1.0;

    const Premul outside = params.drawBackground ? premul(params.backgroundColor) : Premul{};
    const Premul solid = premul(params.transparencyColor);
    const Premul check1 = premul(params.checkerColor1);
    const Premul check2 = premul(params.checkerColor2);
    const bool checker = params.drawBackground && params.transparency == TransparencyBackground::Checkerboard;
    const int checkSize = params.checkerSize > 0 ? params.checkerSize : 8;

    std::vector<AxisSample> contentCols, contentRows;
    buildAxis(contentCols, tw, params.offsetX, f, content.width, true);
    buildAxis(contentRows, th, params.offsetY, f, content.height, true);

    std::vector<std::uint8_t> checkCols, checkRows;
    if (checker) {
        buildChecker(checkCols, tw, params.offsetX, checkSize);
        buildChecker(checkRows, th, params.offsetY, checkSize);
    }

    struct Prepared {
        const Image* image;
        std::vector<AxisSample> cols, rows;
        bool screen = false;  // 1:1 in target pixels: always read directly (no interpolation)
        bool general = false; // turned by a free angle: sampled through `inverse` per pixel
        Affine inverse;       // target pixel -> level pixel
    };
    std::vector<Prepared> prepared;
    prepared.reserve(program.layers.size());
    for (const RenderLayer& l : program.layers) {
        Prepared p{l.image, {}, {}, l.screen, false, {}};
        if (l.screen && l.image != nullptr && !l.image->isNull()) { // a cached part of the view: 1:1
            buildAxis(p.cols, tw, 0.0, 1.0, l.image->width(), true);
            buildAxis(p.rows, th, 0.0, 1.0, l.image->height(), true);
        } else if (l.image != nullptr && !l.image->isNull()) {
            // level pixel -> layer pixel -> document -> widget
            const double s = l.scale > 0.0 ? l.scale : 1.0;
            const Affine m = Affine::scaling(1.0 / s, 1.0 / s)
                                 .then(Affine::translation(l.originX, l.originY))
                                 .then(l.toDoc)
                                 .then(Affine::scaling(f, f))
                                 .then(Affine::translation(params.offsetX, params.offsetY));
            if (m.axisAligned()) { // (mirrored: a negative factor)
                buildAxis(p.cols, tw, m.e, m.a, l.image->width(), params.nearest);
                buildAxis(p.rows, th, m.f, m.d, l.image->height(), params.nearest);
            } else if (m.invertible()) {
                p.general = true;
                p.inverse = m.inverted();
            } else {
                p.image = nullptr; // squeezed to nothing
            }
        }
        prepared.push_back(std::move(p));
    }
    // a layer turned by a free angle: where target pixel (x, y) samples it
    auto generalSample = [&](const Prepared& l, int x, int y, AxisSample& sx, AxisSample& sy) {
        const PointF u = l.inverse.map({x + 0.5, y + 0.5});
        const int w = l.image->width(), h = l.image->height();
        if (!(u.x >= 0.0 && u.x < w && u.y >= 0.0 && u.y < h))
            return false;
        auto axis = [&](double v, int extent, AxisSample& a) {
            a.valid = true;
            if (params.nearest) {
                a.i0 = a.i1 = std::min(static_cast<int>(v), extent - 1);
                a.w1 = 0;
                return;
            }
            const double pos = v - 0.5;
            const double fl = std::floor(pos);
            a.i0 = std::clamp(static_cast<int>(fl), 0, extent - 1);
            a.i1 = std::clamp(static_cast<int>(fl) + 1, 0, extent - 1);
            a.w1 = static_cast<std::uint32_t>(std::lround((pos - fl) * 256.0));
        };
        axis(u.x, w, sx);
        axis(u.y, h, sy);
        return true;
    };

    // Opacity as 0..255 per op; the depth of the accumulator stack.
    struct Op {
        RenderOp::Type type;
        int layer;
        BlendMode mode;
        std::uint32_t opacity;
        int mask;
    };
    std::vector<Op> ops;
    std::size_t depth = 1, maxDepth = 1;
    for (const RenderOp& o : program.ops) {
        if (o.type == RenderOp::Type::Layer &&
            (o.layer < 0 || static_cast<std::size_t>(o.layer) >= prepared.size() || !prepared[static_cast<std::size_t>(o.layer)].image ||
             prepared[static_cast<std::size_t>(o.layer)].image->isNull() || o.opacity <= 0.0))
            continue; // nothing to draw
        if (o.type == RenderOp::Type::Push)
            maxDepth = std::max(maxDepth, ++depth);
        else if (o.type == RenderOp::Type::Pop && depth > 1)
            --depth;
        else if (o.type == RenderOp::Type::Pop)
            continue; // unbalanced: ignore
        const bool maskOk = o.mask >= 0 && static_cast<std::size_t>(o.mask) < prepared.size() &&
                            prepared[static_cast<std::size_t>(o.mask)].image && !prepared[static_cast<std::size_t>(o.mask)].image->isNull();
        ops.push_back({o.type, o.layer, o.mode, static_cast<std::uint32_t>(std::lround(std::clamp(o.opacity, 0.0, 1.0) * 255.0)),
                       maskOk ? o.mask : -1});
    }
    while (depth-- > 1) // unbalanced Push: close it
        ops.push_back({RenderOp::Type::Pop, -1, BlendMode::Normal, 255, -1});

    auto composite = [](BlendMode mode, std::uint32_t s[4], std::uint32_t opacity, std::uint32_t d[4]) {
        if (opacity < 255u)
            for (int k = 0; k < 4; ++k)
                s[k] = div255(s[k] * opacity);
        if (s[3] == 0)
            return;
        if (mode != BlendMode::Normal) {
            blendPixel(mode, s, d);
        } else if (s[3] == 255) {
            for (int k = 0; k < 4; ++k)
                d[k] = s[k];
        } else {
            const std::uint32_t inv = 255u - s[3];
            for (int k = 0; k < 4; ++k)
                d[k] = s[k] + div255(d[k] * inv);
        }
    };

    // Fast path for the common case: only Layer ops in Normal mode without
    // masks (no isolated groups). Same arithmetic as the general path
    // (layers over transparency, then over the background), on packed pixels.
    const bool simple = std::all_of(ops.begin(), ops.end(), [](const Op& o) {
        return o.type == RenderOp::Type::Layer && o.mode == BlendMode::Normal && o.mask < 0;
    }) && std::none_of(prepared.begin(), prepared.end(), [](const Prepared& p) { return p.general; });
    const std::uint32_t outsidePx = loadPixel(outside.c), solidPx = loadPixel(solid.c);
    const std::uint32_t check1Px = loadPixel(check1.c), check2Px = loadPixel(check2.c);
    // the content's columns form one contiguous range (within the clip)
    int cx0 = 0, cx1 = 0;
    for (int x = clipX0; x < clipX1; ++x)
        if (contentCols[static_cast<std::size_t>(x)].valid) {
            if (cx1 == 0)
                cx0 = x;
            cx1 = x + 1;
        }
    // (row by row: each layer's samples into `src`, composited over `acc` with the SIMD row
    // operations of compose_rows.h, then the background; bit-identical to the general path)
    auto renderRowsSimple = [&](int yBegin, int yEnd) {
        const std::size_t n = static_cast<std::size_t>(tw);
        std::vector<std::uint32_t> acc(n), src(n), bg(n);
        for (int y = yBegin; y < yEnd; ++y) {
            auto* row = reinterpret_cast<std::uint32_t*>(target.data + static_cast<std::size_t>(y) * static_cast<std::size_t>(target.stride));
            if (!contentRows[static_cast<std::size_t>(y)].valid || cx1 <= cx0) {
                for (int x = clipX0; x < clipX1; ++x)
                    std::memcpy(row + x, &outsidePx, 4);
                continue;
            }
            const int width = cx1 - cx0;
            std::fill(acc.begin() + cx0, acc.begin() + cx1, 0u); // the layers over transparency, layer by layer
            for (const Op& op : ops) {
                const Prepared& l = prepared[static_cast<std::size_t>(op.layer)];
                const AxisSample& sy = l.rows[static_cast<std::size_t>(y)];
                if (!sy.valid)
                    continue;
                const AxisSample* cols = l.cols.data();
                const std::uint32_t* in = src.data() + cx0;
                if (l.screen) { // a buffered part of the view: the same pixel
                    in = reinterpret_cast<const std::uint32_t*>(l.image->scanLine(y)) + cx0;
                } else if (params.nearest) {
                    const std::uint8_t* line = l.image->scanLine(sy.i0);
                    for (int x = cx0; x < cx1; ++x)
                        src[static_cast<std::size_t>(x)] = cols[x].valid ? loadPixel(line + cols[x].i0 * 4) : 0u;
                } else {
                    rows::bilinearRow(src.data() + cx0, l.image->scanLine(sy.i0), l.image->scanLine(sy.i1), cols + cx0, width, sy.w1);
                }
                rows::overRow(acc.data() + cx0, in, width, op.opacity);
            }
            for (int x = clipX0; x < cx0; ++x)
                std::memcpy(row + x, &outsidePx, 4);
            for (int x = cx1; x < clipX1; ++x)
                std::memcpy(row + x, &outsidePx, 4);
            const std::uint8_t cy = checker ? checkRows[static_cast<std::size_t>(y)] : 0;
            for (int x = cx0; x < cx1; ++x)
                bg[static_cast<std::size_t>(x)] = !params.drawBackground ? 0u
                                                  : checker ? ((checkCols[static_cast<std::size_t>(x)] ^ cy) ? check2Px : check1Px)
                                                            : solidPx;
            rows::overBackground(row + cx0, acc.data() + cx0, bg.data() + cx0, width);
        }
    };

    auto renderRows = [&](int yBegin, int yEnd) {
    std::vector<std::array<std::uint32_t, 4>> stack(maxDepth);
    for (int y = yBegin; y < yEnd; ++y) {
        std::uint8_t* row = target.data + static_cast<std::size_t>(y) * static_cast<std::size_t>(target.stride);
        const bool rowInside = contentRows[static_cast<std::size_t>(y)].valid;
        for (int x = clipX0; x < clipX1; ++x) {
            std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
            if (!rowInside || !contentCols[static_cast<std::size_t>(x)].valid) {
                std::memcpy(px, outside.c, 4);
                continue;
            }

            std::size_t sp = 0;
            stack[0] = {0, 0, 0, 0};
            for (const Op& op : ops) {
                if (op.type == RenderOp::Type::Push) {
                    stack[++sp] = {0, 0, 0, 0};
                    continue;
                }
                std::uint32_t s[4];
                if (op.type == RenderOp::Type::Pop) {
                    for (int k = 0; k < 4; ++k)
                        s[k] = stack[sp][static_cast<std::size_t>(k)];
                    --sp;
                } else {
                    const Prepared& l = prepared[static_cast<std::size_t>(op.layer)];
                    AxisSample gx, gy;
                    if (l.general && !generalSample(l, x, y, gx, gy))
                        continue;
                    const AxisSample& sx = l.general ? gx : l.cols[static_cast<std::size_t>(x)];
                    const AxisSample& sy = l.general ? gy : l.rows[static_cast<std::size_t>(y)];
                    if (!sx.valid || !sy.valid)
                        continue;
                    if (params.nearest || l.screen) {
                        const std::uint8_t* src = l.image->scanLine(sy.i0) + sx.i0 * 4;
                        for (int k = 0; k < 4; ++k)
                            s[k] = src[k];
                    } else {
                        sampleBilinear(*l.image, sx, sy, s);
                    }
                }
                if (op.mask >= 0) { // gray mask: scales all premultiplied channels
                    const Prepared& m = prepared[static_cast<std::size_t>(op.mask)];
                    AxisSample gx, gy;
                    const bool inside = !m.general || generalSample(m, x, y, gx, gy);
                    const AxisSample& mx = m.general ? gx : m.cols[static_cast<std::size_t>(x)];
                    const AxisSample& my = m.general ? gy : m.rows[static_cast<std::size_t>(y)];
                    std::uint32_t mv = 0;
                    if (inside && mx.valid && my.valid) {
                        if (params.nearest) {
                            mv = m.image->scanLine(my.i0)[mx.i0 * 4];
                        } else {
                            std::uint32_t ms[4];
                            sampleBilinear(*m.image, mx, my, ms);
                            mv = ms[0];
                        }
                    }
                    if (mv == 0)
                        continue;
                    if (mv < 255u)
                        for (int k = 0; k < 4; ++k)
                            s[k] = div255(s[k] * mv);
                }
                composite(op.mode, s, op.opacity, stack[sp].data());
            }

            // the layers' result over the transparency background
            std::uint32_t d[4] = {0, 0, 0, 0};
            if (params.drawBackground) {
                const Premul& bg = checker ? ((checkCols[static_cast<std::size_t>(x)] ^ checkRows[static_cast<std::size_t>(y)]) ? check2 : check1)
                                           : solid;
                for (int k = 0; k < 4; ++k)
                    d[k] = bg.c[k];
            }
            std::uint32_t r[4] = {stack[0][0], stack[0][1], stack[0][2], stack[0][3]};
            composite(BlendMode::Normal, r, 255, d);
            for (int k = 0; k < 4; ++k)
                px[k] = static_cast<std::uint8_t>(d[k]);
        }
    }
    };

    // Rows are independent: split them into bands for the pool. Cheap frames
    // stay on the calling thread (waking threads costs more than it saves).
    const int rowsToDo = clipY1 - clipY0;
    const std::size_t work = static_cast<std::size_t>(clipX1 - clipX0) * static_cast<std::size_t>(rowsToDo) * (ops.size() + 1) * (simple ? 1u : 4u);
    parallelRows(rowsToDo, work, [&](int y0, int y1) {
        if (simple)
            renderRowsSimple(clipY0 + y0, clipY0 + y1);
        else
            renderRows(clipY0 + y0, clipY0 + y1);
    });
}

} // namespace lmb::detail
