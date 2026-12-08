// box.editing (lmb/editing.h): the pixel grid and the brush cursor.

#include <algorithm>
#include <cmath>

#include "box_impl.h"
#include "panel/canvas.h"

namespace lmb {

Editing::Editing(detail::BoxImpl& d)
    : enabled([&d]() -> const bool& { return d.edit.enabled; },
              [&d](const bool& v) {
                  if (v == d.edit.enabled)
                      return;
                  d.edit.enabled = v;
                  if (!v && d.edit.pressed) // (switched off mid-stroke: the stroke ends without a release)
                      d.edit.pressed = false;
                  d.updateIdleCursor();
                  d.requestUpdate();
              }),
      button([&d]() -> const MouseButton& { return d.edit.button; },
             [&d](const MouseButton& v) {
                 if (!d.edit.pressed)
                     d.edit.button = v;
             }),
      pixelGrid([&d]() -> const bool& { return d.edit.grid; },
                [&d](const bool& v) {
                    d.edit.grid = v;
                    d.requestUpdate();
                }),
      pixelGridMinZoom([&d]() -> const double& { return d.edit.gridMinZoom; },
                       [&d](const double& v) {
                           if (std::isfinite(v) && v > 0) {
                               d.edit.gridMinZoom = v;
                               d.requestUpdate();
                           }
                       }),
      pixelGridColor([&d]() -> const Color& { return d.edit.gridColor; },
                     [&d](const Color& v) {
                         d.edit.gridColor = v;
                         d.requestUpdate();
                     }),
      brushCursor([&d]() -> const bool& { return d.edit.brush; },
                  [&d](const bool& v) {
                      d.edit.brush = v;
                      d.updateIdleCursor();
                      d.requestUpdate();
                  }),
      brushRadius([&d]() -> const double& { return d.edit.brushRadius; },
                  [&d](const double& v) {
                      if (std::isfinite(v)) {
                          d.edit.brushRadius = std::clamp(v, 0.0, 4096.0);
                          d.requestUpdate();
                      }
                  }),
      brushExactMinZoom([&d]() -> const double& { return d.edit.brushExactMinZoom; },
                        [&d](const double& v) {
                            if (std::isfinite(v) && v > 0) {
                                d.edit.brushExactMinZoom = v;
                                d.requestUpdate();
                            }
                        }),
      hidePointer([&d]() -> const bool& { return d.edit.hidePointer; },
                  [&d](const bool& v) {
                      d.edit.hidePointer = v;
                      d.updateIdleCursor();
                  }),
      textInput([&d]() -> const bool& { return d.edit.textInput; }, [&d](const bool& v) { d.edit.textInput = v; }),
      d_(d) {}

bool Editing::isPressed() const { return d_.edit.pressed; }

void Editing::setTextCursor(RectF rect) {
    if (!(std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) && std::isfinite(rect.height)))
        rect = RectF();
    const RectF& old = d_.edit.textCursor;
    if (rect.x == old.x && rect.y == old.y && rect.width == old.width && rect.height == old.height)
        return;
    d_.edit.textCursor = rect;
    d_.requestUpdate(); // (the adapters read it when they paint)
}

RectF Editing::textCursor() const { return d_.edit.textCursor; }

RectF Editing::textCursorInWidget() const {
    const RectF& r = d_.edit.textCursor;
    if (!d_.edit.textInput || (r.width <= 0 && r.height <= 0))
        return RectF();
    const double f = d_.factor;
    // (a caret line has no width: one device pixel)
    return {d_.offsetX + r.x * f, d_.offsetY + r.y * f, std::max(1.0, r.width * f), std::max(1.0, r.height * f)};
}

void Editing::setBrushStamp(const Image& stamp) {
    d_.edit.stamp = stamp;
    d_.requestUpdate();
}

namespace detail {

namespace {
// premultiplied source-over of a straight color onto one target pixel
void blend(const RenderTarget& t, int x, int y, Color c) {
    if (x < 0 || y < 0 || x >= t.width || y >= t.height || c.a == 0)
        return;
    std::uint8_t* p = t.data + static_cast<std::size_t>(y) * static_cast<std::size_t>(t.stride) + static_cast<std::size_t>(x) * 4u;
    const std::uint32_t a = c.a, inv = 255u - a;
    const std::uint32_t src[4] = {c.b * a / 255u, c.g * a / 255u, c.r * a / 255u, a};
    for (int k = 0; k < 4; ++k)
        p[k] = static_cast<std::uint8_t>(src[k] + (p[k] * inv + 127u) / 255u);
}
} // namespace

void BoxImpl::editPointer(PointF widget, bool inside) {
    const bool wasShown = edit.hover;
    const int oldX = edit.hoverX, oldY = edit.hoverY;
    edit.hover = inside;
    if (inside) {
        const PointF p = widgetToImage(widget);
        edit.hoverX = static_cast<int>(std::floor(p.x));
        edit.hoverY = static_cast<int>(std::floor(p.y));
    }
    if (edit.brush && (wasShown != edit.hover || oldX != edit.hoverX || oldY != edit.hoverY))
        requestUpdate(); // (only when the brush moves to another pixel)
}

void BoxImpl::drawPixelGrid(const RenderTarget& t) const {
    if (!t.data)
        return;
    const Size doc = contentSize();
    const double f = factor;
    if (edit.grid && f >= edit.gridMinZoom && !doc.isEmpty()) {
        const int ix0 = std::max(0, static_cast<int>(std::floor(-offsetX / f)));
        const int ix1 = std::min(doc.width, static_cast<int>(std::ceil((t.width - offsetX) / f)));
        const int iy0 = std::max(0, static_cast<int>(std::floor(-offsetY / f)));
        const int iy1 = std::min(doc.height, static_cast<int>(std::ceil((t.height - offsetY) / f)));
        const int top = std::max(0, static_cast<int>(std::floor(offsetY + iy0 * f)));
        const int bottom = std::min(t.height, static_cast<int>(std::floor(offsetY + iy1 * f)));
        const int left = std::max(0, static_cast<int>(std::floor(offsetX + ix0 * f)));
        const int right = std::min(t.width, static_cast<int>(std::floor(offsetX + ix1 * f)));
        for (int i = ix0; i <= ix1; ++i) { // vertical lines at the pixel edges
            const int x = static_cast<int>(std::floor(offsetX + i * f));
            if (x >= 0 && x < t.width)
                for (int y = top; y < bottom; ++y)
                    blend(t, x, y, edit.gridColor);
        }
        for (int j = iy0; j <= iy1; ++j) {
            const int y = static_cast<int>(std::floor(offsetY + j * f));
            if (y < 0 || y >= t.height)
                continue;
            for (int x = left; x < right; ++x) {
                const int col = static_cast<int>(std::floor((x - offsetX) / f)); // (a crossing gets one blend, not two)
                if (static_cast<int>(std::floor(offsetX + col * f)) == x || static_cast<int>(std::floor(offsetX + (col + 1) * f)) == x)
                    continue;
                blend(t, x, y, edit.gridColor);
            }
        }
    }
}

void BoxImpl::drawBrushCursor(const RenderTarget& t) const {
    if (!t.data || !edit.brush || !edit.hover)
        return;
    const double f = factor;
    const Color black = Color::fromRgb(0, 0, 0), white = Color::fromRgb(255, 255, 255);
    const int cx = edit.hoverX, cy = edit.hoverY;
    if (f >= edit.brushExactMinZoom) {
        // the covered pixels around (cx, cy): the host's stamp, else the disk
        const bool stamp = !edit.stamp.isNull();
        const int r = static_cast<int>(std::lround(edit.brushRadius));
        const int sx0 = stamp ? -(edit.stamp.width() / 2) : -r, sy0 = stamp ? -(edit.stamp.height() / 2) : -r;
        const int sw = stamp ? edit.stamp.width() : 2 * r + 1, sh = stamp ? edit.stamp.height() : 2 * r + 1;
        auto covered = [&](int dx, int dy) {
            const int u = dx - sx0, v = dy - sy0;
            if (u < 0 || v < 0 || u >= sw || v >= sh)
                return false;
            if (stamp)
                return edit.stamp.scanLine(v)[static_cast<std::size_t>(u) * 4u + 1] != 0;
            return dx * dx + dy * dy <= r * r;
        };
        auto wx = [&](double ix) { return static_cast<int>(std::floor(offsetX + ix * f)); };
        auto wy = [&](double iy) { return static_cast<int>(std::floor(offsetY + iy * f)); };
        // the edges between covered and free pixels: black, then white dashes (4 on, 4 off)
        auto edgeV = [&](double ix, double iy0, double iy1) {
            const int x = wx(ix);
            for (int y = wy(iy0); y <= wy(iy1); ++y) {
                blend(t, x, y, black);
                if (((x + y) & 7) < 4)
                    blend(t, x, y, white);
            }
        };
        auto edgeH = [&](double iy, double ix0, double ix1) {
            const int y = wy(iy);
            for (int x = wx(ix0); x <= wx(ix1); ++x) {
                blend(t, x, y, black);
                if (((x + y) & 7) < 4)
                    blend(t, x, y, white);
            }
        };
        for (int dy = sy0; dy < sy0 + sh; ++dy)
            for (int dx = sx0; dx < sx0 + sw; ++dx) {
                if (!covered(dx, dy))
                    continue;
                const double px = cx + dx, py = cy + dy;
                if (!covered(dx - 1, dy))
                    edgeV(px, py, py + 1);
                if (!covered(dx + 1, dy))
                    edgeV(px + 1, py, py + 1);
                if (!covered(dx, dy - 1))
                    edgeH(py, px, px + 1);
                if (!covered(dx, dy + 1))
                    edgeH(py + 1, px, px + 1);
            }
        return;
    }
    // zoomed out: a circle around the pixel's center, black with white dashes
    const double mx = offsetX + (cx + 0.5) * f, my = offsetY + (cy + 0.5) * f;
    const double rr = std::max(0.5, edit.brushRadius) * f;
    const double rad = std::max(1.5, rr);
    panel::Canvas cv(t, 1.0);
    VectorPath ring;
    ring.addEllipse({mx - rad, my - rad, 2 * rad, 2 * rad});
    cv.stroke(ring, 1.0, black, false);
    const double pi = 3.14159265358979323846, circumference = 2 * pi * rad;
    const int dashes = std::max(4, static_cast<int>(circumference / 8.0));
    VectorPath dash;
    for (int k = 0; k < dashes; ++k) {
        const double a0 = 2 * pi * k / dashes, a1 = a0 + pi / dashes; // half of each period
        dash.moveTo(mx + rad * std::cos(a0), my + rad * std::sin(a0));
        for (int s = 1; s <= 3; ++s) {
            const double a = a0 + (a1 - a0) * s / 3;
            dash.lineTo(mx + rad * std::cos(a), my + rad * std::sin(a));
        }
    }
    cv.stroke(dash, 1.0, white, false);
}

} // namespace detail
} // namespace lmb
