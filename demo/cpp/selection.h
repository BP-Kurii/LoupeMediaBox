#pragma once
// A pixel selection for the demo editors (image editor and mask paint): a mask of 0/1 per
// pixel in document coordinates, made with a rectangle, an ellipse, a lasso or a magic wand,
// combined with the existing one (replace, add, subtract, intersect). It is shown with the
// library's overlays: moving dashes along its outline ("marching ants"), and a dashed
// preview of the shape while dragging.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

#include "lmb/lmb.h"

namespace demo {

enum class SelectShape { Rectangle, Ellipse, Lasso, Wand };
enum class SelectMode { Replace, Add, Subtract, Intersect };
inline const char* selectModeLabel(SelectMode m) {
    switch (m) {
    case SelectMode::Replace: return "New selection";
    case SelectMode::Add: return "Add to the selection (Shift)";
    case SelectMode::Subtract: return "Subtract from the selection (Ctrl)";
    case SelectMode::Intersect: return "Intersect with the selection";
    }
    return "";
}
constexpr SelectMode kSelectModes[] = {SelectMode::Replace, SelectMode::Add, SelectMode::Subtract, SelectMode::Intersect};

class Selection {
public:
    explicit Selection(lmb::LoupeMediaBox& box) : box_(box) {}

    SelectMode mode = SelectMode::Replace;

    void resize(int w, int h) {
        w_ = w, h_ = h;
        mask_.assign(static_cast<std::size_t>(std::max(0, w)) * static_cast<std::size_t>(std::max(0, h)), 0);
        show();
    }
    lmb::Size size() const { return {w_, h_}; }
    // (empty() and bounds() are kept up to date on every change: painting asks per pixel)
    bool empty() const { return bounds_.isEmpty(); }
    bool contains(int x, int y) const { return x >= 0 && y >= 0 && x < w_ && y < h_ && mask_[idx(x, y)]; }
    // painting tools stay inside a selection (everything when there is none)
    bool allows(int x, int y) const { return empty() || contains(x, y); }

    lmb::Rect bounds() const { return bounds_; }

    void selectAll() {
        std::fill(mask_.begin(), mask_.end(), std::uint8_t{1});
        show();
    }
    void clear() {
        std::fill(mask_.begin(), mask_.end(), std::uint8_t{0});
        show();
    }
    void invert() {
        for (auto& m : mask_)
            m = m ? 0 : 1;
        show();
    }

    // ---- making one (the edit events in document coordinates) ----
    // modifiers at the press: Shift adds, Ctrl subtracts, both intersect (else the chosen mode)
    void begin(SelectShape shape, lmb::PointF p, lmb::Modifiers mods) {
        shape_ = shape;
        const bool shift = (mods & lmb::Modifiers::Shift) != lmb::Modifiers::None, ctrl = (mods & lmb::Modifiers::Ctrl) != lmb::Modifiers::None;
        current_ = shift && ctrl ? SelectMode::Intersect : shift ? SelectMode::Add : ctrl ? SelectMode::Subtract : mode;
        start_ = last_ = p;
        points_ = {p};
        dragging_ = true;
        preview();
    }
    void update(lmb::PointF p) {
        if (!dragging_)
            return;
        last_ = p;
        if (shape_ == SelectShape::Lasso && std::hypot(p.x - points_.back().x, p.y - points_.back().y) >= 1.0)
            points_.push_back(p);
        preview();
    }
    void finish() {
        if (!dragging_)
            return;
        dragging_ = false;
        if (preview_)
            preview_->visible = false;
        std::vector<std::uint8_t> shape(mask_.size(), 0);
        const double x0 = std::min(start_.x, last_.x), x1 = std::max(start_.x, last_.x), y0 = std::min(start_.y, last_.y), y1 = std::max(start_.y, last_.y);
        const bool click = std::abs(last_.x - start_.x) < 1 && std::abs(last_.y - start_.y) < 1 && shape_ != SelectShape::Lasso;
        for (int y = 0; y < h_; ++y)
            for (int x = 0; x < w_; ++x) {
                const double cx = x + 0.5, cy = y + 0.5; // the pixel's center decides
                bool in = false;
                if (shape_ == SelectShape::Rectangle)
                    in = cx >= x0 && cx < x1 && cy >= y0 && cy < y1;
                else if (shape_ == SelectShape::Ellipse) {
                    const double rx = (x1 - x0) / 2, ry = (y1 - y0) / 2;
                    in = rx > 0 && ry > 0 && std::pow((cx - (x0 + rx)) / rx, 2) + std::pow((cy - (y0 + ry)) / ry, 2) <= 1.0;
                } else
                    in = insidePolygon(cx, cy);
                shape[idx(x, y)] = in ? 1 : 0;
            }
        if (click && current_ == SelectMode::Replace) { // a click without dragging: deselect (as usual)
            clear();
            return;
        }
        combine(shape);
    }
    bool dragging() const { return dragging_; }

    // the magic wand: the 4-connected region where `similar(x, y)` holds, from (sx, sy)
    void wand(int sx, int sy, lmb::Modifiers mods, const std::function<bool(int, int)>& similar) {
        if (sx < 0 || sy < 0 || sx >= w_ || sy >= h_)
            return;
        const bool shift = (mods & lmb::Modifiers::Shift) != lmb::Modifiers::None, ctrl = (mods & lmb::Modifiers::Ctrl) != lmb::Modifiers::None;
        current_ = shift && ctrl ? SelectMode::Intersect : shift ? SelectMode::Add : ctrl ? SelectMode::Subtract : mode;
        std::vector<std::uint8_t> region(mask_.size(), 0);
        std::vector<std::pair<int, int>> todo{{sx, sy}};
        region[idx(sx, sy)] = 1;
        while (!todo.empty()) {
            const auto [x, y] = todo.back();
            todo.pop_back();
            const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
            for (const auto& n : nb)
                if (n[0] >= 0 && n[1] >= 0 && n[0] < w_ && n[1] < h_ && !region[idx(n[0], n[1])] && similar(n[0], n[1])) {
                    region[idx(n[0], n[1])] = 1;
                    todo.emplace_back(n[0], n[1]);
                }
        }
        combine(region);
    }

    // every pixel where `pick(x, y)` holds, combined like a shape (the mode, or Shift/Ctrl)
    void selectWhere(const std::function<bool(int, int)>& pick, lmb::Modifiers mods = lmb::Modifiers::None) {
        const bool shift = (mods & lmb::Modifiers::Shift) != lmb::Modifiers::None, ctrl = (mods & lmb::Modifiers::Ctrl) != lmb::Modifiers::None;
        current_ = shift && ctrl ? SelectMode::Intersect : shift ? SelectMode::Add : ctrl ? SelectMode::Subtract : mode;
        std::vector<std::uint8_t> m(mask_.size(), 0);
        for (int y = 0; y < h_; ++y)
            for (int x = 0; x < w_; ++x)
                m[idx(x, y)] = pick(x, y) ? 1 : 0;
        combine(m);
    }

    // a mask the host made (e.g. "select the pasted layer")
    void set(lmb::Rect r) {
        std::fill(mask_.begin(), mask_.end(), std::uint8_t{0});
        r = r.intersected({0, 0, w_, h_});
        for (int y = r.y; y < r.y + r.height; ++y)
            for (int x = r.x; x < r.x + r.width; ++x)
                mask_[idx(x, y)] = 1;
        show();
    }

    const std::vector<std::uint8_t>& mask() const { return mask_; }

private:
    std::size_t idx(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(x); }

    bool insidePolygon(double x, double y) const { // even-odd
        bool in = false;
        for (std::size_t i = 0, j = points_.size() - 1; i < points_.size(); j = i++) {
            const lmb::PointF a = points_[i], b = points_[j];
            if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
                in = !in;
        }
        return points_.size() >= 3 && in;
    }

    void combine(const std::vector<std::uint8_t>& shape) {
        for (std::size_t i = 0; i < mask_.size(); ++i)
            switch (current_) {
            case SelectMode::Replace: mask_[i] = shape[i]; break;
            case SelectMode::Add: mask_[i] = mask_[i] | shape[i]; break;
            case SelectMode::Subtract: mask_[i] = mask_[i] && !shape[i]; break;
            case SelectMode::Intersect: mask_[i] = mask_[i] && shape[i]; break;
            }
        show();
    }

    lmb::Overlay& overlay(lmb::Overlay*& slot) {
        if (!slot) {
            slot = &box_.overlays.add();
            slot->z = 100;
            slot->antialiased = false; // (crisp on the pixel grid)
            slot->strokeColor = lmb::Color::fromRgb(255, 255, 255);
            slot->gapColor = lmb::Color::fromRgb(0, 0, 0);
            slot->strokeWidth = 1.0;
            slot->dashLength = 4.0;
        }
        return *slot;
    }

    // the outline: every edge between a selected and an unselected pixel, joined into runs
    void show() {
        int bx0 = w_, by0 = h_, bx1 = -1, by1 = -1; // (once per change)
        for (int y = 0; y < h_; ++y) {
            const auto* row = mask_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w_);
            const auto* first = std::find(row, row + w_, std::uint8_t{1});
            if (first == row + w_)
                continue;
            int last = w_ - 1;
            while (!row[last])
                --last;
            bx0 = std::min(bx0, static_cast<int>(first - row));
            bx1 = std::max(bx1, last);
            by0 = std::min(by0, y);
            by1 = y;
        }
        bounds_ = bx1 < 0 ? lmb::Rect{} : lmb::Rect{bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1};
        lmb::Overlay& o = overlay(outline_);
        lmb::VectorPath path;
        auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < w_ && y < h_ && mask_[idx(x, y)]; };
        for (int y = 0; y <= h_; ++y) // horizontal edges (between rows y - 1 and y)
            for (int x = 0; x < w_;) {
                if (at(x, y - 1) == at(x, y)) {
                    ++x;
                    continue;
                }
                const int x0 = x;
                while (x < w_ && at(x, y - 1) != at(x, y))
                    ++x;
                path.moveTo(x0, y).lineTo(x, y);
            }
        for (int x = 0; x <= w_; ++x) // vertical edges (between columns x - 1 and x)
            for (int y = 0; y < h_;) {
                if (at(x - 1, y) == at(x, y)) {
                    ++y;
                    continue;
                }
                const int y0 = y;
                while (y < h_ && at(x - 1, y) != at(x, y))
                    ++y;
                path.moveTo(x, y0).lineTo(x, y);
            }
        o.setPath(path);
        o.visible = !path.isEmpty();
        o.dashSpeed = 8.0; // the ants march
    }

    void preview() {
        lmb::Overlay& o = overlay(preview_);
        lmb::VectorPath path;
        const double x0 = std::min(start_.x, last_.x), x1 = std::max(start_.x, last_.x), y0 = std::min(start_.y, last_.y), y1 = std::max(start_.y, last_.y);
        if (shape_ == SelectShape::Rectangle)
            path.addRect({x0, y0, x1 - x0, y1 - y0});
        else if (shape_ == SelectShape::Ellipse)
            path.addEllipse({x0, y0, x1 - x0, y1 - y0});
        else if (points_.size() >= 2)
            path.addPolygon(points_);
        o.setPath(path);
        o.visible = true;
    }

    lmb::LoupeMediaBox& box_;
    int w_ = 0, h_ = 0;
    std::vector<std::uint8_t> mask_;
    lmb::Rect bounds_; // of the selected pixels (empty: nothing selected)
    SelectShape shape_ = SelectShape::Rectangle;
    SelectMode current_ = SelectMode::Replace;
    lmb::PointF start_, last_;
    std::vector<lmb::PointF> points_;
    bool dragging_ = false;
    lmb::Overlay* outline_ = nullptr;
    lmb::Overlay* preview_ = nullptr;
};

} // namespace demo
