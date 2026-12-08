#pragma once
// The toolkit-independent part of the mask painting demo (Qt6 and Win32 use it), after the
// user's "Mask Paint": a label map (one class index per pixel) over the image, shown as a
// layer of class colors with an opacity. Tools: a pixel-exact brush (no anti-aliasing,
// snapped to the pixel grid, the library's brush cursor), an eraser (class 0), and a fill
// by the image's color with a tolerance (a magic wand). Undo/redo; the mask is saved as a
// gray PNG (value = class index) and loaded back. The library ships no tools; these are
// built on its editing hooks (onEditPress/Move/Release with the pixel under the cursor).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "../demo_actions.h"
#include "../selection.h"
#include "lmb/lmb.h"

namespace demo {

struct MaskClass {
    const char* name;
    lmb::Color color;
};
// class 0 is "unlabeled" (transparent)
inline const std::vector<MaskClass>& maskClasses() {
    static const std::vector<MaskClass> classes = {
        {"(none)", lmb::Color::fromRgba(0, 0, 0, 0)},     {"person", lmb::Color::fromRgb(230, 60, 60)},
        {"hair", lmb::Color::fromRgb(150, 90, 40)},        {"skin", lmb::Color::fromRgb(250, 190, 150)},
        {"clothes", lmb::Color::fromRgb(60, 110, 230)},    {"background", lmb::Color::fromRgb(60, 180, 90)},
        {"object", lmb::Color::fromRgb(240, 200, 40)},     {"sky", lmb::Color::fromRgb(120, 200, 240)},
    };
    return classes;
}

enum class MaskTool { Hand, Brush, Eraser, Fill, SelectRect, SelectEllipse, SelectLasso, SelectWand };
inline const char* maskToolLabel(MaskTool t) {
    switch (t) {
    case MaskTool::Hand: return "Hand (pan)";
    case MaskTool::Brush: return "Brush (pixel-exact)";
    case MaskTool::Eraser: return "Eraser";
    case MaskTool::Fill: return "Fill (by color)";
    case MaskTool::SelectRect: return "Select: rectangle";
    case MaskTool::SelectEllipse: return "Select: ellipse";
    case MaskTool::SelectLasso: return "Select: lasso";
    case MaskTool::SelectWand: return "Select: magic wand (by color)";
    }
    return "";
}
constexpr MaskTool kMaskTools[] = {MaskTool::Hand,       MaskTool::Brush,         MaskTool::Eraser,      MaskTool::Fill,
                                   MaskTool::SelectRect, MaskTool::SelectEllipse, MaskTool::SelectLasso, MaskTool::SelectWand};

class MaskCore {
public:
    MaskCore(lmb::LoupeMediaBox& box, std::function<void()> onChange, std::function<void(const std::string&)> onMessage)
        : box_(box), onChange_(std::move(onChange)), onMessage_(std::move(onMessage)), selection_(box) {
        box.zoom.interpolation = lmb::Interpolation::Nearest; // pixel-exact (Nearest always stays exact)
        box.editing.pixelGrid = true;
        box.editing.brushRadius = 4;
        box.editing.brushExactMinZoom = 4; // the cursor snaps to whole pixels from 400 %
        box.onEditPress.connect([this](const lmb::EditEvent& e) { press(e.x, e.y, e.image, e.modifiers); });
        box.onEditMove.connect([this](const lmb::EditEvent& e) { move(e.x, e.y, e.image); });
        box.onEditRelease.connect([this](const lmb::EditEvent&) { release(); });
        setTool(MaskTool::Brush);
    }

    lmb::LoupeMediaBox& box() { return box_; }
    MaskTool tool() const { return tool_; }
    int activeClass = 1;
    int tolerance = 24;   // fill: the largest color difference (0 .. 255) that still counts
    int radius() const { return static_cast<int>(std::lround(box_.editing.brushRadius.get())); }
    bool hasImage() const { return image_ != nullptr; }
    lmb::Size size() const { return {width_, height_}; }
    int labelAt(int x, int y) const { return x >= 0 && y >= 0 && x < width_ && y < height_ ? labels_[index(x, y)] : -1; }

    void setTool(MaskTool t) {
        tool_ = t;
        box_.editing.enabled = t != MaskTool::Hand;
        box_.editing.brushCursor = t == MaskTool::Brush || t == MaskTool::Eraser;
        onChange_();
    }

    void setRadius(int r) { box_.editing.brushRadius = std::clamp(r, 0, 200); }

    // ---- image and mask ----
    bool openImage(const std::string& path) {
        box_.layers.clear();
        box_.document.reset();
        image_ = &box_.layers.add();
        if (!image_->load(path)) {
            onMessage_(image_->errorMessage());
            box_.layers.clear();
            image_ = nullptr;
            return false;
        }
        image_->name = std::string("Image");
        startLabels();
        return true;
    }

    void setImage(lmb::Image img) { // (the self test, and hosts with pictures in memory)
        box_.layers.clear();
        box_.document.reset();
        image_ = &box_.layers.add();
        image_->name = std::string("Image");
        image_->setImage(std::move(img));
        startLabels();
    }

    void setOverlayOpacity(double o) {
        if (overlay_)
            overlay_->opacity = std::clamp(o, 0.0, 1.0);
    }
    void setOverlayVisible(bool on) {
        if (overlay_)
            overlay_->visible = on;
    }

    // the mask as a gray PNG (value = class index)
    bool saveMask(const std::string& path) {
        if (!image_)
            return false;
        lmb::Image gray(width_, height_);
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_; ++x) {
                const auto v = labels_[index(x, y)];
                gray.setPixelColor(x, y, lmb::Color::fromRgb(v, v, v));
            }
        std::string error;
        if (!lmb::PngSaveOptions().save(gray, path, &error)) {
            onMessage_(error);
            return false;
        }
        onMessage_("Mask saved: " + path);
        return true;
    }

    // the colored overlay on its own (for a look)
    bool saveOverlay(const std::string& path) {
        std::string error;
        if (!overlay_ || !overlay_->save(path, &error)) {
            onMessage_(error);
            return false;
        }
        return true;
    }

    bool loadMask(const std::string& path) {
        if (!image_)
            return false;
        std::string error;
        const lmb::Image m = lmb::Image::load(path, &error);
        if (m.isNull() || m.size() != lmb::Size{width_, height_}) {
            onMessage_(m.isNull() ? error : std::string("The mask must have the image's size"));
            return false;
        }
        pushUndo({0, 0, width_, height_});
        const int classes = static_cast<int>(maskClasses().size());
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_; ++x)
                labels_[index(x, y)] = static_cast<std::uint8_t>(std::min<int>(m.pixelColor(x, y).r, classes - 1));
        showLabels({0, 0, width_, height_});
        return true;
    }

    // ---- undo / redo (a snapshot of the changed rectangle) ----
    void undo() { swapStep(undo_, redo_); }
    void redo() { swapStep(redo_, undo_); }
    std::size_t undoSteps() const { return undo_.size(); }

    // ---- the tools (pixel coordinates from the edit events; the selection tools: sub-pixel) ----
    void press(int x, int y, lmb::PointF p = {}, lmb::Modifiers mods = lmb::Modifiers::None) {
        if (!image_ || tool_ == MaskTool::Hand)
            return;
        if (tool_ == MaskTool::SelectWand) {
            const lmb::Image& img = image_->image();
            if (labelAt(x, y) < 0)
                return;
            const lmb::Color seed = img.pixelColor(x, y);
            selection_.wand(x, y, mods, [&](int px, int py) {
                const lmb::Color c = img.pixelColor(px, py);
                return std::max({std::abs(c.r - seed.r), std::abs(c.g - seed.g), std::abs(c.b - seed.b)}) <= tolerance;
            });
            onChange_();
            return;
        }
        if (isSelectTool()) {
            selection_.begin(tool_ == MaskTool::SelectRect ? SelectShape::Rectangle : tool_ == MaskTool::SelectEllipse ? SelectShape::Ellipse : SelectShape::Lasso,
                             p, mods);
            return;
        }
        if (tool_ == MaskTool::Fill) {
            fill(x, y);
            return;
        }
        stroke_ = {};
        strokeUndo_ = labels_; // (the whole map: simple; the step keeps only the changed part)
        painting_ = true;
        lastX_ = x;
        lastY_ = y;
        stamp(x, y);
    }

    void move(int x, int y, lmb::PointF p = {}) {
        if (selection_.dragging()) {
            selection_.update(p);
            return;
        }
        if (!painting_)
            return;
        // every pixel on the way (Bresenham): no gaps at any speed
        int x0 = lastX_, y0 = lastY_;
        const int dx = std::abs(x - x0), dy = -std::abs(y - y0), sx = x0 < x ? 1 : -1, sy = y0 < y ? 1 : -1;
        int err = dx + dy;
        while (x0 != x || y0 != y) {
            const int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
            stamp(x0, y0);
        }
        lastX_ = x;
        lastY_ = y;
    }

    void release() {
        if (selection_.dragging()) {
            selection_.finish();
            onChange_();
            return;
        }
        if (!painting_)
            return;
        painting_ = false;
        if (stroke_.isEmpty())
            return;
        // the undo step: the old labels of the changed rectangle
        Step s{stroke_, {}};
        s.labels.reserve(static_cast<std::size_t>(stroke_.width) * static_cast<std::size_t>(stroke_.height));
        for (int y = stroke_.y; y < stroke_.y + stroke_.height; ++y)
            for (int x = stroke_.x; x < stroke_.x + stroke_.width; ++x)
                s.labels.push_back(strokeUndo_[index(x, y)]);
        undo_.push_back(std::move(s));
        trim();
        redo_.clear();
        strokeUndo_.clear();
        onChange_();
    }

    // ---- the selection's commands (on the labels) ----
    Selection& selection() { return selection_; }
    bool isSelectTool() const {
        return tool_ == MaskTool::SelectRect || tool_ == MaskTool::SelectEllipse || tool_ == MaskTool::SelectLasso || tool_ == MaskTool::SelectWand;
    }
    void copy() { // the selected labels (and where they were)
        clip_.clear();
        if (selection_.empty())
            return onMessage_("Nothing selected");
        clipRect_ = selection_.bounds();
        for (int y = clipRect_.y; y < clipRect_.y + clipRect_.height; ++y)
            for (int x = clipRect_.x; x < clipRect_.x + clipRect_.width; ++x)
                clip_.push_back(selection_.contains(x, y) ? static_cast<std::int16_t>(labels_[index(x, y)]) : std::int16_t{-1});
    }
    void cut() {
        copy();
        if (!clip_.empty())
            setSelected(0);
    }
    void paste() { // the copied labels back where they were (over the current ones)
        if (clip_.empty())
            return onMessage_("The clipboard is empty");
        const lmb::Rect r = clipRect_.intersected({0, 0, width_, height_});
        pushUndo(r);
        std::size_t i = 0;
        for (int y = clipRect_.y; y < clipRect_.y + clipRect_.height; ++y)
            for (int x = clipRect_.x; x < clipRect_.x + clipRect_.width; ++x, ++i)
                if (clip_[i] >= 0 && labelAt(x, y) >= 0)
                    labels_[index(x, y)] = static_cast<std::uint8_t>(clip_[i]);
        showLabels(r);
        selection_.set(r);
        onChange_();
    }
    void setSelected(int cls) { // every selected pixel gets the class (0: cleared)
        if (selection_.empty())
            return onMessage_("Nothing selected");
        const lmb::Rect b = selection_.bounds();
        pushUndo(b);
        for (int y = b.y; y < b.y + b.height; ++y)
            for (int x = b.x; x < b.x + b.width; ++x)
                if (selection_.contains(x, y))
                    labels_[index(x, y)] = static_cast<std::uint8_t>(cls);
        showLabels(b);
        onChange_();
    }
    bool hasClipboard() const { return !clip_.empty(); }

    // the menu commands for the UIs (Edit and Select)
    std::vector<Action> actions() {
        std::vector<Action> a = {
            {"Edit", "Copy", "Ctrl+C", [this] { copy(); }, nullptr, true},
            {"Edit", "Cut", "Ctrl+X", [this] { cut(); }, nullptr},
            {"Edit", "Paste", "Ctrl+V", [this] { paste(); }, nullptr},
            {"Edit", "Clear the selection (class 0)", "Del", [this] { setSelected(0); }, nullptr},
            {"Edit", "Fill the selection with the class", "Shift+F5", [this] { setSelected(activeClass); }, nullptr},
            {"Select", "All", "Ctrl+A", [this] { selection_.selectAll(); }, nullptr},
            {"Select", "None", "Ctrl+Shift+A", [this] { selection_.clear(); }, nullptr},
            {"Select", "Invert", "Ctrl+Shift+I", [this] { selection_.invert(); }, nullptr},
            {"Select", "Every pixel of the active class", "", [this] { selectActiveClass(); }, nullptr},
        };
        bool first = true;
        for (SelectMode m : kSelectModes) {
            a.push_back({"Select", selectModeLabel(m), "", [this, m] { selection_.mode = m; }, [this, m] { return selection_.mode == m; }, first});
            first = false;
        }
        return a;
    }

    // every pixel of the active class (combined by the selection mode)
    void selectActiveClass() {
        const auto cls = static_cast<std::uint8_t>(activeClass);
        selection_.selectWhere([&](int x, int y) { return labels_[index(x, y)] == cls; });
        onChange_();
    }

    // Headless check: painting (pixel-exact), the eraser, the fill, undo/redo, save/load.
    int selfTest(const std::string& outDir, const std::function<void()>& pump) {
        int failures = 0;
        auto check = [&](bool ok, const char* what) {
            if (!ok) {
                std::printf("FAILED: %s\n", what);
                ++failures;
            }
        };
        // a test picture: left half dark, right half light
        lmb::Image img(64, 48);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x)
                img.setPixelColor(x, y, x < 32 ? lmb::Color::fromRgb(40, 40, 40) : lmb::Color::fromRgb(220, 220, 220));
        setImage(img);
        check(box_.layers.count() == 2, "the image and the overlay");
        setTool(MaskTool::Brush);
        activeClass = 1;
        setRadius(0); // one pixel
        press(5, 5);
        move(15, 5);
        release();
        check(labelAt(5, 5) == 1 && labelAt(10, 5) == 1 && labelAt(15, 5) == 1 && labelAt(10, 6) == 0, "a one-pixel line, no gaps, no neighbors");
        const lmb::Color c = overlay_->image().pixelColor(10, 5);
        check(c.a == 255 && c.r == maskClasses()[1].color.r, "the overlay shows the class color");
        setRadius(2);
        press(40, 30);
        release();
        check(labelAt(40, 30) == 1 && labelAt(42, 30) == 1 && labelAt(43, 30) == 0 && labelAt(42, 32) == 0, "a round pixel brush of radius 2, hard edges");
        setTool(MaskTool::Eraser);
        press(40, 30);
        release();
        check(labelAt(40, 30) == 0, "the eraser");
        undo();
        check(labelAt(40, 30) == 1, "undo");
        redo();
        check(labelAt(40, 30) == 0, "redo");
        setTool(MaskTool::Fill);
        activeClass = 5;
        press(50, 10); // the light half
        check(labelAt(33, 40) == 5 && labelAt(63, 0) == 5 && labelAt(31, 40) == 0, "the fill stops at the color edge");
        undo();
        check(labelAt(50, 10) == 0, "the fill undone");
        const std::string path = outDir + "/mask.png";
        check(saveMask(path), "the mask saved");
        setTool(MaskTool::Brush);
        activeClass = 3;
        press(1, 1);
        release();
        check(loadMask(path) && labelAt(1, 1) == 0 && labelAt(10, 5) == 1, "the mask loaded back");
        setOverlayOpacity(0.3);
        check(std::abs(overlay_->opacity.get() - 0.3) < 1e-9, "the overlay opacity");
        check(box_.zoom.interpolation.get() == lmb::Interpolation::Nearest, "pixel-exact zoom");
        // ---- the selection ----
        setTool(MaskTool::SelectRect);
        press(0, 0, {2, 2});
        move(0, 0, {12, 8});
        release();
        check(selection_.contains(5, 5) && !selection_.contains(12, 5), "a rectangle");
        setTool(MaskTool::Brush);
        activeClass = 2;
        setRadius(6);
        press(8, 5);
        release();
        check(labelAt(8, 5) == 2 && labelAt(14, 5) == 1 && labelAt(15, 5) == 1, "the brush stays inside the selection");
        copy();
        selection_.clear();
        setTool(MaskTool::Eraser);
        press(8, 5);
        release();
        check(labelAt(8, 5) == 0, "erased");
        paste();
        check(labelAt(8, 5) == 2 && selection_.contains(8, 5), "pasted back where it was");
        selection_.set({30, 0, 34, 48});
        setSelected(6);
        check(labelAt(40, 20) == 6 && labelAt(29, 20) == 0, "the selection filled with a class");
        undo();
        check(labelAt(40, 20) == 0, "and undone");
        selection_.clear();
        setTool(MaskTool::SelectWand);
        press(50, 10);
        check(selection_.contains(33, 40) && !selection_.contains(31, 40), "the magic wand by color");
        setTool(MaskTool::SelectRect);
        press(0, 0, {32, 0}, lmb::Modifiers::Ctrl);
        move(0, 0, {64, 48});
        release();
        check(selection_.empty(), "Ctrl subtracts");
        activeClass = 2;
        selectActiveClass();
        check(selection_.contains(8, 5) && !selection_.contains(20, 20), "every pixel of a class");
        check(actions().size() >= 12, "the menu commands");
        pump();
        std::printf(failures ? "mask paint self test: %d failure(s)\n" : "mask paint self test: OK\n", failures);
        return failures ? 1 : 0;
    }

private:
    struct Step {
        lmb::Rect rect;
        std::vector<std::uint8_t> labels; // the labels in rect, row by row
    };

    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x); }

    void startLabels() {
        width_ = image_->image().width();
        height_ = image_->image().height();
        labels_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_), 0);
        selection_.resize(width_, height_);
        undo_.clear();
        redo_.clear();
        overlay_ = &box_.layers.add();
        overlay_->name = std::string("Mask");
        overlay_->opacity = 0.6;
        overlay_->setImage(lmb::Image(width_, height_));
        box_.zoom.zoomFit();
        onChange_();
    }

    // the class colors of `r` into the overlay layer
    void showLabels(lmb::Rect r) {
        r = r.intersected({0, 0, width_, height_});
        lmb::Image* px = overlay_ ? overlay_->lockPixels() : nullptr;
        if (!px || r.isEmpty()) {
            if (px)
                overlay_->unlockPixels({});
            return;
        }
        const auto& classes = maskClasses();
        for (int y = r.y; y < r.y + r.height; ++y) {
            std::uint8_t* row = px->scanLine(y);
            for (int x = r.x; x < r.x + r.width; ++x) {
                const lmb::Color c = classes[labels_[index(x, y)]].color;
                std::uint8_t* p = row + x * 4; // premultiplied BGRA (colors opaque or nothing)
                p[0] = c.a ? c.b : 0, p[1] = c.a ? c.g : 0, p[2] = c.a ? c.r : 0, p[3] = c.a;
            }
        }
        overlay_->unlockPixels(r);
    }

    // a hard-edged disk: the pixels whose centers are within the radius (radius 0: one pixel)
    void stamp(int cx, int cy) {
        const int r = radius();
        const auto value = static_cast<std::uint8_t>(tool_ == MaskTool::Eraser ? 0 : activeClass);
        const lmb::Rect area = lmb::Rect{cx - r, cy - r, 2 * r + 1, 2 * r + 1}.intersected({0, 0, width_, height_});
        if (area.isEmpty())
            return;
        for (int y = area.y; y < area.y + area.height; ++y)
            for (int x = area.x; x < area.x + area.width; ++x)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r + r && selection_.allows(x, y)) // (r*r + r: the usual pixel disk)
                    labels_[index(x, y)] = value;
        stroke_ = stroke_.isEmpty() ? area : stroke_.united(area);
        showLabels(area);
    }

    // the 4-connected region of similar image color around (x, y) gets the class
    void fill(int sx, int sy) {
        if (labelAt(sx, sy) < 0)
            return;
        const lmb::Image& img = image_->image();
        const lmb::Color seed = img.pixelColor(sx, sy);
        auto similar = [&](int x, int y) {
            const lmb::Color c = img.pixelColor(x, y);
            return std::max({std::abs(c.r - seed.r), std::abs(c.g - seed.g), std::abs(c.b - seed.b)}) <= tolerance;
        };
        std::vector<std::uint8_t> seen(labels_.size(), 0);
        std::vector<std::pair<int, int>> todo{{sx, sy}};
        seen[index(sx, sy)] = 1;
        std::vector<std::size_t> region;
        int x0 = sx, x1 = sx, y0 = sy, y1 = sy;
        while (!todo.empty()) {
            const auto [x, y] = todo.back();
            todo.pop_back();
            region.push_back(index(x, y));
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
            for (const auto& n : nb)
                if (n[0] >= 0 && n[1] >= 0 && n[0] < width_ && n[1] < height_ && !seen[index(n[0], n[1])] && similar(n[0], n[1])) {
                    seen[index(n[0], n[1])] = 1;
                    todo.emplace_back(n[0], n[1]);
                }
        }
        const lmb::Rect r{x0, y0, x1 - x0 + 1, y1 - y0 + 1};
        pushUndo(r);
        for (std::size_t i : region)
            if (selection_.allows(static_cast<int>(i % static_cast<std::size_t>(width_)), static_cast<int>(i / static_cast<std::size_t>(width_))))
                labels_[i] = static_cast<std::uint8_t>(activeClass);
        showLabels(r);
        onChange_();
    }

    void pushUndo(lmb::Rect r) {
        Step s{r, {}};
        for (int y = r.y; y < r.y + r.height; ++y)
            for (int x = r.x; x < r.x + r.width; ++x)
                s.labels.push_back(labels_[index(x, y)]);
        undo_.push_back(std::move(s));
        trim();
        redo_.clear();
    }

    void trim() {
        while (undo_.size() > 50)
            undo_.pop_front();
    }

    // takes the newest step of `from`, puts the current labels of its rectangle on `to`
    void swapStep(std::deque<Step>& from, std::deque<Step>& to) {
        if (from.empty())
            return;
        Step s = std::move(from.back());
        from.pop_back();
        Step back{s.rect, {}};
        std::size_t i = 0;
        for (int y = s.rect.y; y < s.rect.y + s.rect.height; ++y)
            for (int x = s.rect.x; x < s.rect.x + s.rect.width; ++x, ++i) {
                back.labels.push_back(labels_[index(x, y)]);
                labels_[index(x, y)] = s.labels[i];
            }
        to.push_back(std::move(back));
        showLabels(s.rect);
        onChange_();
    }

    lmb::LoupeMediaBox& box_;
    std::function<void()> onChange_;
    std::function<void(const std::string&)> onMessage_;
    lmb::Layer* image_ = nullptr;
    lmb::Layer* overlay_ = nullptr;
    int width_ = 0, height_ = 0;
    std::vector<std::uint8_t> labels_, strokeUndo_;
    std::deque<Step> undo_, redo_;
    MaskTool tool_ = MaskTool::Brush;
    bool painting_ = false;
    int lastX_ = 0, lastY_ = 0;
    lmb::Rect stroke_;
    Selection selection_;
    std::vector<std::int16_t> clip_; // the copied labels in clipRect_ (-1: not selected)
    lmb::Rect clipRect_;
};

} // namespace demo
