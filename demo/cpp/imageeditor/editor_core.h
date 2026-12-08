#pragma once
// The toolkit-independent part of the image editor demo (Qt6 and Win32 use it): documents,
// the layer tree, brush / eraser / mask painting on the library's editing hooks, and undo.
// The library ships no tools; they are built here on lockPixels and the edit events.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "../demo_actions.h"
#include "../selection.h"
#include "../text_tool.h"
#include "lmb/lmb.h"

namespace demo {

enum class Tool { Hand, Move, Brush, Eraser, MaskHide, MaskReveal, SelectRect, SelectEllipse, SelectLasso, SelectWand, Text };
inline const char* toolLabel(Tool t) {
    switch (t) {
    case Tool::Hand: return "Hand (pan)";
    case Tool::Move: return "Move layer";
    case Tool::Brush: return "Brush";
    case Tool::Eraser: return "Eraser";
    case Tool::MaskHide: return "Mask: hide";
    case Tool::MaskReveal: return "Mask: reveal";
    case Tool::SelectRect: return "Select: rectangle";
    case Tool::SelectEllipse: return "Select: ellipse";
    case Tool::SelectLasso: return "Select: lasso";
    case Tool::SelectWand: return "Select: magic wand";
    case Tool::Text: return "Text";
    }
    return "";
}
constexpr Tool kTools[] = {Tool::Hand,       Tool::Move,       Tool::Brush,         Tool::Eraser,      Tool::MaskHide,  Tool::MaskReveal,
                           Tool::SelectRect, Tool::SelectEllipse, Tool::SelectLasso, Tool::SelectWand, Tool::Text};

class EditorCore {
public:
    // onChange: the layers, the selection or the tool changed (the UI refreshes, later is fine)
    // onMessage: a status text
    EditorCore(lmb::LoupeMediaBox& box, std::function<void()> onChange, std::function<void(const std::string&)> onMessage)
        : box_(box), onChange_(std::move(onChange)), onMessage_(std::move(onMessage)), selection_(box),
          text_(box, [this] { onChange_(); },
                [this](lmb::Layer& l, const std::optional<lmb::TextSettings>& before) { // an undo step per finished edit
                    UndoStep step{&l, false, {}};
                    step.text = before;
                    step.textEdit = true;
                    pushUndo(std::move(step));
                    onChange_();
                },
                [this] { undo(); }) {
        box.transparencyBackground = lmb::TransparencyBackground::Checkerboard;
        box.editing.pixelGrid = true;
        box.editing.brushRadius = 8;
        box.onEditPress.connect([this](const lmb::EditEvent& e) { strokeStart(e.image, e.modifiers); });
        box.onEditMove.connect([this](const lmb::EditEvent& e) { strokeMove(e.image); });
        box.onEditRelease.connect([this](const lmb::EditEvent&) { strokeEnd(); });
        box.onEditHover.connect([this](const lmb::EditEvent& e) {
            if (tool_ == Tool::Text)
                text_.hover(e.image);
        });
        box.onEditLeave.connect([this] { text_.hover(std::nullopt); });
        // fullscreen: the tool bar and the layers appear when the pointer reaches their edge
        box.onFullscreenChange.connect([this](bool on) { fullscreenPanels(on); });
        // (a removed layer, by whoever: not the current one any more)
        box.onLayerRemove.connect([this](lmb::Layer& l) {
            if (&l == current_)
                current_ = nullptr;
            std::erase_if(undo_, [&l](const UndoStep& s) { return s.layer == &l; });
        });
        for (auto* s : {&box.onLayerAdd, &box.onLayerRemove, &box.onLayerReorder, &box.onLayerVisibilityChange})
            s->connect([this](lmb::Layer&) { onChange_(); });
        // the selection covers the document (a new size or a turn: it starts empty)
        box.onDocumentSizeChange.connect([this](lmb::Size s) {
            if (s != selection_.size())
                selection_.resize(s.width, s.height);
        });
        setTool(Tool::Hand);
    }

    lmb::LoupeMediaBox& box() { return box_; }
    lmb::Layer* current() const { return current_; }
    Tool tool() const { return tool_; }
    lmb::Color color = lmb::Color::fromRgb(220, 40, 40);
    double strength = 1.0;
    int wandTolerance = 32; // the magic wand: the largest color difference that still counts
    Selection& selection() { return selection_; }
    // ---- the layer style dialog (the library draws Photoshop's layer effects) ----
    // begin: remembers the current layer's style (false: no layer; groups have styles too); values are JSON text
    // by path ("dropShadow.distance"), set live on the layer; cancel puts the old style back,
    // commit makes it an undo step
    bool styleBegin() {
        if (!current_)
            return false;
        styleLayer_ = current_;
        styleBefore_ = current_->style();
        return true;
    }
    std::string styleValue(const std::string& path) const { return styleLayer_ ? lmb::layerStyleValue(styleLayer_->style(), path) : std::string(); }
    bool setStyleValue(const std::string& path, const std::string& json) {
        if (!styleLayer_ || !exists(styleLayer_))
            return false;
        lmb::LayerStyle s = styleLayer_->style();
        if (!lmb::setLayerStyleValue(s, path, json))
            return false;
        styleLayer_->setStyle(s);
        return true;
    }
    // a pattern field from an image file (the dialog's "Load image..."); its value is then a
    // number (an own picture, no preset)
    bool styleLoadPattern(const std::string& path, const std::string& file) {
        if (!styleLayer_ || !exists(styleLayer_))
            return false;
        auto img = std::make_shared<lmb::Image>(lmb::Image::load(file));
        lmb::LayerStyle s = styleLayer_->style();
        if (img->isNull() || !lmb::setLayerStylePattern(s, path, img))
            return false;
        styleLayer_->setStyle(s);
        return true;
    }
    // the dialog's entries: every schema section, plus one per effect of a kind added with
    // "Add another" ("Drop Shadow 2": prefix "moreDropShadows.0", more = the list, index 0)
    struct StyleEntry {
        std::string label, prefix;              // prefix + "." + field key = the path ("" + key: general)
        const lmb::LayerStyleSection* section;  // its fields
        int index = -1;                         // >= 0: an added one (removable)
    };
    std::vector<StyleEntry> styleEntries() const {
        static const std::vector<lmb::LayerStyleSection> schema = lmb::layerStyleSchema();
        std::vector<StyleEntry> out;
        for (const lmb::LayerStyleSection& sec : schema) {
            out.push_back({sec.label, sec.key, &sec, -1});
            for (int i = 0; !sec.more.empty() && i < styleMoreCount(sec.more); ++i)
                out.push_back({sec.label + " " + std::to_string(i + 2), sec.more + "." + std::to_string(i), &sec, i});
        }
        return out;
    }
    int styleMoreCount(const std::string& list) const {
        if (!styleLayer_)
            return 0;
        const lmb::LayerStyle& s = styleLayer_->style();
        return list == "moreDropShadows"        ? static_cast<int>(s.moreDropShadows.size())
               : list == "moreInnerShadows"     ? static_cast<int>(s.moreInnerShadows.size())
               : list == "moreColorOverlays"    ? static_cast<int>(s.moreColorOverlays.size())
               : list == "moreGradientOverlays" ? static_cast<int>(s.moreGradientOverlays.size())
               : list == "moreStrokes"          ? static_cast<int>(s.moreStrokes.size())
                                                : 0;
    }
    // another effect of a section's kind (switched on, else the defaults), or one of them removed
    bool styleAddMore(const std::string& section) { return editMore(section, -1); }
    bool styleRemoveMore(const std::string& section, int index) { return editMore(section, index); }
    void styleCancel() {
        if (styleLayer_ && exists(styleLayer_))
            styleLayer_->setStyle(styleBefore_);
        styleLayer_ = nullptr;
    }
    void styleCommit() {
        if (styleLayer_ && exists(styleLayer_) && !(styleLayer_->style() == styleBefore_)) {
            UndoStep step{styleLayer_, false, {}};
            step.styleEdit = true;
            step.style = styleBefore_;
            pushUndo(std::move(step));
        }
        styleLayer_ = nullptr;
        onChange_();
    }
    bool editMore(const std::string& section, int remove) {
        if (!styleLayer_ || !exists(styleLayer_))
            return false;
        lmb::LayerStyle s = styleLayer_->style();
        const lmb::LayerStyle defaults;
        auto edit = [remove](auto& list, auto item) {
            if (remove < 0) {
                item.enabled = true;
                list.push_back(item);
                return true;
            }
            if (static_cast<std::size_t>(remove) >= list.size())
                return false;
            list.erase(list.begin() + remove);
            return true;
        };
        const bool ok = section == "dropShadow"        ? edit(s.moreDropShadows, defaults.dropShadow)
                        : section == "innerShadow"     ? edit(s.moreInnerShadows, defaults.innerShadow)
                        : section == "colorOverlay"    ? edit(s.moreColorOverlays, defaults.colorOverlay)
                        : section == "gradientOverlay" ? edit(s.moreGradientOverlays, defaults.gradientOverlay)
                        : section == "stroke"          ? edit(s.moreStrokes, defaults.stroke)
                                                       : false;
        if (ok)
            styleLayer_->setStyle(s);
        return ok;
    }
    // the JSON text of a preset (to show which preset a contour / gradient field holds)
    static std::string contourJson(const lmb::Contour& c) {
        lmb::LayerStyle s;
        s.dropShadow.contour = c;
        return lmb::layerStyleValue(s, "dropShadow.contour");
    }
    static std::string gradientJson(const lmb::Gradient& g) {
        lmb::LayerStyle s;
        s.outerGlow.gradient = g;
        return lmb::layerStyleValue(s, "outerGlow.gradient");
    }

    // fullscreen: the tool bar and the layers show when the pointer reaches their edge
    void fullscreenPanels(bool fullscreen) {
        for (lmb::Dock* d : {&box_.docks.left, &box_.docks.right})
            d->mode = fullscreen ? lmb::DockMode::AutoReveal : lmb::DockMode::Pinned;
    }
    TextTool& textTool() { return text_; }

    // ---- documents ----
    void newDocument(int w, int h) {
        text_.finish();
        box_.layers.clear();
        undo_.clear();
        box_.document.setSize({w, h});
        lmb::Layer& bg = box_.layers.add();
        bg.name = std::string("Background");
        lmb::Image white(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                white.setPixelColor(x, y, lmb::Color::fromRgb(255, 255, 255));
        bg.setImage(std::move(white));
        select(&bg);
        box_.zoom.zoomFit();
    }

    bool openImage(const std::string& path) { // a new document from one picture (PSD/TIFF: its layers)
        text_.finish();
        box_.layers.clear();
        box_.document.reset();
        undo_.clear();
        std::string error;
        lmb::Layer* l = box_.layers.addLayered(path, &error);
        if (!l) {
            onMessage_(error);
            return false;
        }
        select(l);
        return true;
    }

    lmb::Layer* importLayer(const std::string& path, const std::string& name) {
        lmb::Layer& l = targetStack().add();
        if (!l.load(path)) {
            onMessage_(l.errorMessage());
            return nullptr;
        }
        l.name = name;
        select(&l);
        return &l;
    }

    bool saveLmb(const std::string& path) {
        std::string error;
        if (!box_.document.save(path, {}, &error)) {
            onMessage_(error);
            return false;
        }
        onMessage_("Saved " + path);
        return true;
    }

    bool openLmb(const std::string& path) {
        text_.finish();
        std::string error;
        std::vector<std::string> warnings;
        undo_.clear();
        if (!box_.document.load(path, &error, &warnings)) {
            onMessage_(error);
            return false;
        }
        select(box_.layers.count() ? &box_.layers[box_.layers.count() - 1] : nullptr);
        return true;
    }

    bool exportPicture(const std::string& path) {
        std::string error;
        if (box_.save(path, &error))
            return true;
        onMessage_(error);
        return false;
    }

    // ---- layers ----
    void select(lmb::Layer* l) {
        if (l != text_.layer())
            text_.finish();
        current_ = l;
        onChange_();
    }

    lmb::Layers& stackOf(lmb::Layer& l) { return l.parent() ? l.parent()->children() : box_.layers; }

    lmb::Layers& targetStack() { // new layers go above the current one, into its group
        if (current_ && current_->isGroup())
            return current_->children();
        if (current_ && current_->parent())
            return current_->parent()->children();
        return box_.layers;
    }

    lmb::Layer& addEmptyLayer() {
        lmb::Size s = box_.document.size();
        if (s.isEmpty())
            s = {800, 600};
        lmb::Layer& l = targetStack().add();
        l.name = "Layer " + std::to_string(++counter_);
        l.setImage(lmb::Image(s.width, s.height)); // transparent
        select(&l);
        return l;
    }

    lmb::Layer& addGroup() {
        lmb::Layer& g = targetStack().addGroup("Group " + std::to_string(++counter_));
        select(&g);
        return g;
    }

    void addMask(lmb::Layer* l) {
        if (!l || l->isGroup())
            return;
        const lmb::Size s = l->image().size();
        lmb::Image m(s.width, s.height);
        for (int y = 0; y < s.height; ++y)
            for (int x = 0; x < s.width; ++x)
                m.setPixelColor(x, y, lmb::Color::fromRgb(255, 255, 255)); // all visible
        l->setMask(m);
        onChange_();
    }

    void removeCurrent() {
        lmb::Layer* l = current_;
        if (!l)
            return;
        lmb::Layers& stack = stackOf(*l);
        const auto i = l->index();
        current_ = nullptr;
        std::erase_if(undo_, [l](const UndoStep& s) { return s.layer == l; });
        if (i)
            stack.remove(*i);
        onChange_();
    }

    void moveCurrent(int dir) {
        lmb::Layer* l = current_;
        if (!l || !l->index())
            return;
        lmb::Layers& stack = stackOf(*l);
        dir > 0 ? stack.moveUp(*l->index()) : stack.moveDown(*l->index());
        onChange_();
    }

    void intoGroupBelow() { // into the group directly below it (else nothing)
        lmb::Layer* l = current_;
        if (!l || !l->index() || *l->index() == 0)
            return;
        lmb::Layer& below = stackOf(*l)[*l->index() - 1];
        if (below.isGroup())
            l->moveTo(below.children(), below.children().count());
        onChange_();
    }

    void outOfGroup() {
        lmb::Layer* l = current_;
        if (!l || !l->parent())
            return;
        lmb::Layer* g = l->parent();
        l->moveTo(stackOf(*g), g->index().value_or(0) + 1);
        onChange_();
    }

    bool exists(const lmb::Layer* l) {
        bool found = false;
        walk([&](lmb::Layer& x, int) { found = found || &x == l; });
        return found;
    }

    // every layer, top first, a group before its children (depth 0 = top level)
    void walk(const std::function<void(lmb::Layer&, int)>& f) { walkStack(box_.layers, 0, f); }

    // ---- painting ----
    void setTool(Tool t) {
        if (t != Tool::Text)
            text_.finish();
        tool_ = t;
        const bool paints = t == Tool::Brush || t == Tool::Eraser || t == Tool::MaskHide || t == Tool::MaskReveal;
        box_.editing.enabled = t != Tool::Hand;
        box_.editing.brushCursor = paints;
        onChange_();
    }

    void strokeStart(lmb::PointF p, lmb::Modifiers mods = lmb::Modifiers::None) {
        lmb::Layer* l = current_;
        if (tool_ == Tool::Text) {
            text_.press(p, mods, targetStack(), color, counter_ + 1);
            if (text_.layer() && text_.layer() != current_) {
                ++counter_;
                current_ = text_.layer();
                onChange_();
            }
            return;
        }
        if (isSelectTool()) {
            if (tool_ == Tool::SelectWand)
                wand(p, mods);
            else
                selection_.begin(tool_ == Tool::SelectRect ? SelectShape::Rectangle : tool_ == Tool::SelectEllipse ? SelectShape::Ellipse : SelectShape::Lasso, p, mods);
            return;
        }
        if (tool_ == Tool::Move) {
            if (l && !l->isGroup()) {
                moving_ = true;
                last_ = p;
            }
            return;
        }
        if (!l || tool_ == Tool::Hand)
            return;
        if (l->isText() && !isMaskTool()) {
            onMessage_("A text layer: change it with the text tool");
            return;
        }
        const bool mask = isMaskTool();
        if (mask && !l->hasMask())
            addMask(l);
        if (l->rotation.get() != lmb::Rotation::None) {
            onMessage_("This demo paints on layers without a quarter-turn rotation");
            return;
        }
        const lmb::Rect all{0, 0, l->image().width(), l->image().height()};
        UndoStep step{l, mask, mask ? l->copyMaskRegion(all) : l->copyRegion(all)};
        if (step.before.isNull()) {
            onMessage_("Not an image layer (group, media, vector or empty)");
            return;
        }
        undo_.push_back(std::move(step));
        if (undo_.size() > 30)
            undo_.pop_front();
        painting_ = true;
        last_ = p;
        dab(p);
    }

    void strokeMove(lmb::PointF p) {
        if (tool_ == Tool::Text)
            return text_.move(p);
        if (selection_.dragging()) {
            selection_.update(p);
            return;
        }
        if (moving_ && current_) {
            current_->transform.moveBy(p.x - last_.x, p.y - last_.y);
            last_ = p;
            onChange_();
            return;
        }
        if (!painting_)
            return;
        const double r = std::max(0.5, box_.editing.brushRadius.get());
        const int n = std::max(1, static_cast<int>(std::hypot(p.x - last_.x, p.y - last_.y) / (r * 0.25))); // dabs a quarter radius apart
        for (int i = 1; i <= n; ++i)
            dab({last_.x + (p.x - last_.x) * i / n, last_.y + (p.y - last_.y) * i / n});
        last_ = p;
    }

    void strokeEnd() {
        text_.release();
        if (selection_.dragging()) {
            selection_.finish();
            onChange_();
        }
        painting_ = false;
        moving_ = false;
    }

    void undo() {
        if (undo_.empty())
            return;
        UndoStep s = std::move(undo_.back());
        undo_.pop_back();
        if (!exists(s.layer))
            return;
        if (s.styleEdit) {
            s.layer->setStyle(s.style);
            onChange_();
            return;
        }
        if (s.textEdit) { // a text edit: the settings before, or a new text layer goes away
            if (s.text) {
                s.layer->setText(*s.text);
            } else if (auto i = s.layer->index()) {
                if (current_ == s.layer)
                    current_ = nullptr;
                stackOf(*s.layer).remove(*i);
            }
            onChange_();
            return;
        }
        s.mask ? s.layer->pasteMaskRegion(s.before, 0, 0) : s.layer->pasteRegion(s.before, 0, 0);
    }

    // ---- the selection's commands ----
    void copy() { // the selected pixels of the current layer
        clip_ = selectedPixels(current_);
        if (clip_.isNull())
            onMessage_("Nothing to copy (no selection or not an image layer)");
    }
    void copyMerged() { // the selected part of the whole picture
        if (selection_.empty())
            return onMessage_("Nothing selected");
        const lmb::Image all = box_.composite();
        const lmb::Rect b = selection_.bounds();
        clip_ = lmb::Image(b.width, b.height);
        for (int y = 0; y < b.height; ++y)
            for (int x = 0; x < b.width; ++x)
                if (selection_.contains(b.x + x, b.y + y) && b.x + x < all.width() && b.y + y < all.height())
                    std::copy_n(all.scanLine(b.y + y) + (b.x + x) * 4, 4, clip_.scanLine(y) + x * 4);
        clipOrigin_ = {static_cast<double>(b.x), static_cast<double>(b.y)};
    }
    void cut() {
        copy();
        if (!clip_.isNull())
            deleteSelected();
    }
    lmb::Layer* paste() { // the clipboard as a new layer where it came from, selected
        if (clip_.isNull()) {
            onMessage_("The clipboard is empty");
            return nullptr;
        }
        lmb::Layer& l = targetStack().add();
        l.name = "Pasted " + std::to_string(++counter_);
        l.setImage(clip_);
        l.transform.x = clipOrigin_.x;
        l.transform.y = clipOrigin_.y;
        select(&l);
        selection_.set({static_cast<int>(clipOrigin_.x), static_cast<int>(clipOrigin_.y), clip_.width(), clip_.height()});
        return &l;
    }
    void deleteSelected() { editSelected([](std::uint8_t* p) { p[0] = p[1] = p[2] = p[3] = 0; }); }
    void fillSelected() {
        const lmb::Color c = color;
        editSelected([c](std::uint8_t* p) {
            p[0] = static_cast<std::uint8_t>(c.b * c.a / 255), p[1] = static_cast<std::uint8_t>(c.g * c.a / 255),
            p[2] = static_cast<std::uint8_t>(c.r * c.a / 255), p[3] = c.a;
        });
    }
    bool hasClipboard() const { return !clip_.isNull(); }

    // the menu commands for the UIs (Edit and Select)
    std::vector<Action> actions() {
        std::vector<Action> a = {
            {"Edit", "Copy", "Ctrl+C", [this] { copy(); }, nullptr, true},
            {"Edit", "Copy merged (all layers)", "Ctrl+Shift+C", [this] { copyMerged(); }, nullptr},
            {"Edit", "Cut", "Ctrl+X", [this] { cut(); }, nullptr},
            {"Edit", "Paste as a new layer", "Ctrl+V", [this] { paste(); }, nullptr},
            {"Edit", "Delete the selected pixels", "Del", [this] { deleteSelected(); }, nullptr},
            {"Edit", "Fill the selection with the color", "Shift+F5", [this] { fillSelected(); }, nullptr},
            {"Select", "All", "Ctrl+A", [this] { selection_.selectAll(); }, nullptr},
            {"Select", "None", "Ctrl+Shift+A", [this] { selection_.clear(); }, nullptr},
            {"Select", "Invert", "Ctrl+Shift+I", [this] { selection_.invert(); }, nullptr},
        };
        bool first = true;
        for (SelectMode m : kSelectModes) {
            a.push_back({"Select", selectModeLabel(m), "", [this, m] { selection_.mode = m; }, [this, m] { return selection_.mode == m; }, first});
            first = false;
        }
        a.push_back({"View", "Fullscreen (F11; Escape leaves): the panels show at the edges", "", [this] { box_.toggleFullscreen(); },
                     [this] { return box_.fullscreen.get(); }, true});
        // the Text menu: the style of the edited (or selected) text layer and of new ones
        auto style = [this](std::function<void(lmb::TextSettings&)> f) { return [this, f] { text_.setStyle(f, current_); }; };
        auto styled = [this](std::function<bool(const lmb::TextSettings&)> f) { return [this, f] { return f(text_.style); }; };
        a.push_back({"Text", "Bold (Ctrl+B while typing)", "", style([](lmb::TextSettings& s) { s.weight = s.weight >= 700 ? 400 : 700; }),
                     styled([](const lmb::TextSettings& s) { return s.weight >= 700; })});
        a.push_back({"Text", "Italic (Ctrl+I)", "", style([](lmb::TextSettings& s) { s.italic = !s.italic; }), styled([](const lmb::TextSettings& s) { return s.italic; })});
        a.push_back({"Text", "Underline (Ctrl+U)", "", style([](lmb::TextSettings& s) { s.underline = !s.underline; }),
                     styled([](const lmb::TextSettings& s) { return s.underline; })});
        a.push_back({"Text", "Outline", "", style([](lmb::TextSettings& s) {
                         s.strokeWidth = s.strokeWidth > 0 ? 0.0 : std::max(1.0, s.size / 24);
                         s.strokeColor = lmb::Color::fromRgb(255, 255, 255);
                     }),
                     styled([](const lmb::TextSettings& s) { return s.strokeWidth > 0; })});
        a.push_back({"Text", "Wrap lines at 400 px", "", style([](lmb::TextSettings& s) { s.boxWidth = s.boxWidth > 0 ? 0.0 : 400.0; }),
                     styled([](const lmb::TextSettings& s) { return s.boxWidth > 0; })});
        a.push_back({"Text", "The brush color", "", style([this](lmb::TextSettings& s) { s.color = color; }), nullptr});
        first = true;
        for (auto [align, label] : {std::pair{lmb::TextAlign::Left, "Align left"}, std::pair{lmb::TextAlign::Center, "Center"},
                                    std::pair{lmb::TextAlign::Right, "Align right"}}) {
            a.push_back({"Text", label, "", style([al = align](lmb::TextSettings& s) { s.align = al; }),
                         styled([al = align](const lmb::TextSettings& s) { return s.align == al; }), first});
            first = false;
        }
        first = true;
        for (int size : {16, 24, 32, 48, 72, 96, 144}) {
            a.push_back({"Text", "Size " + std::to_string(size), "", style([size](lmb::TextSettings& s) { s.size = size; }),
                         styled([size](const lmb::TextSettings& s) { return s.size == size; }), first});
            first = false;
        }
        first = true;
        for (const std::string& f : textFonts()) {
            a.push_back({"Text", "Font: " + f, "", style([f](lmb::TextSettings& s) { s.fontFamily = f; }),
                         styled([f](const lmb::TextSettings& s) { return s.fontFamily == f; }), first});
            first = false;
        }
        return a;
    }

    // the generic families and a few common installed ones (a real editor would offer all of availableFontFamilies())
    static std::vector<std::string> textFonts() {
        std::vector<std::string> out = {"sans-serif", "serif", "monospace"};
        const auto installed = lmb::availableFontFamilies();
        for (const char* f : {"DejaVu Sans", "Noto Sans", "Noto Serif", "Liberation Serif", "Ubuntu", "Arial", "Times New Roman", "Georgia",
                              "Verdana", "Segoe UI", "Courier New"})
            if (out.size() < 9 && std::find(installed.begin(), installed.end(), f) != installed.end())
                out.emplace_back(f);
        return out;
    }

    // Headless check: a document with layers, a group, styles, a mask, a transform, painting
    // with undo, effects, .lmb save/load and export. `pump` runs the UI's events.
    int selfTest(const std::string& outDir, const std::function<void()>& pump) {
        int failures = 0;
        auto check = [&](bool ok, const char* what) {
            if (!ok) {
                std::printf("FAILED: %s\n", what);
                ++failures;
            }
        };
        newDocument(200, 150);
        check(box_.layers.count() == 1 && box_.document.size() == lmb::Size(200, 150), "a new document with a background");
        lmb::Layer& red = addEmptyLayer();
        setTool(Tool::Brush);
        strokeStart({50, 50});
        strokeMove({120, 60});
        strokeEnd();
        check(red.image().pixelColor(80, 55).a > 200 && red.image().pixelColor(80, 55).r > 150, "the brush painted");
        undo();
        check(red.image().pixelColor(80, 55).a == 0, "undo took it back");
        strokeStart({120, 60});
        strokeEnd();
        red.blendMode = lmb::BlendMode::Multiply;
        red.opacity = 0.5;
        lmb::Layer& g = addGroup();
        check(g.isGroup(), "a group");
        select(&red);
        moveCurrent(+1);
        intoGroupBelow();
        check(red.parent() == &g, "into the group");
        outOfGroup();
        check(red.parent() == nullptr, "out of the group");
        select(&red);
        addMask(&red);
        setTool(Tool::MaskHide);
        strokeStart({120, 60});
        strokeEnd();
        check(red.hasMask(), "a mask was added and painted");
        red.transform.moveBy(10, 5);
        check(red.transform.x.get() == 10.0, "the layer moved");
        red.adjustments.brightness = 0.2;
        pump();
        const std::string lmbPath = outDir + "/selftest.lmb";
        check(saveLmb(lmbPath), ".lmb saved");
        newDocument(10, 10);
        check(openLmb(lmbPath), ".lmb opened");
        pump();
        check(box_.layers.count() == 3 && box_.document.size() == lmb::Size(200, 150), "the layers came back");
        bool found = false;
        walk([&](lmb::Layer& l, int) {
            if (!l.isGroup() && l.blendMode.get() == lmb::BlendMode::Multiply)
                found = l.hasMask() && l.transform.x.get() == 10.0 && std::abs(l.adjustments.brightness.get() - 0.2) < 1e-9;
        });
        check(found, "style, mask, transform and effects came back");
        check(exportPicture(outDir + "/selftest.png"), "exported");
        box_.document.turn(1);
        check(box_.document.size() == lmb::Size(150, 200), "the document turned");
        pump();
        // ---- the selection ----
        newDocument(200, 150);
        check(selection_.size() == lmb::Size(200, 150) && selection_.empty(), "the selection covers the document");
        lmb::Layer& paint = addEmptyLayer();
        setTool(Tool::SelectRect);
        strokeStart({10, 10});
        strokeMove({50, 40});
        strokeEnd();
        check(selection_.contains(20, 20) && !selection_.contains(60, 20) && selection_.bounds() == lmb::Rect(10, 10, 40, 30), "a rectangle");
        strokeStart({60, 10}, lmb::Modifiers::Shift);
        strokeMove({80, 40});
        strokeEnd();
        check(selection_.contains(20, 20) && selection_.contains(70, 20), "Shift adds");
        strokeStart({15, 15}, lmb::Modifiers::Ctrl);
        strokeMove({25, 25});
        strokeEnd();
        check(!selection_.contains(20, 20) && selection_.contains(30, 30), "Ctrl subtracts");
        selection_.set({30, 30, 20, 10});
        setTool(Tool::Brush);
        box_.editing.brushRadius = 30;
        strokeStart({40, 35});
        strokeEnd();
        check(paint.image().pixelColor(35, 32).a > 200 && paint.image().pixelColor(60, 35).a == 0, "the brush stays inside the selection");
        copy();
        check(hasClipboard(), "copied");
        lmb::Layer* pasted = paste();
        check(pasted && pasted->transform.x.get() == 30.0 && pasted->image().size() == lmb::Size(20, 10) && pasted->image().pixelColor(5, 2).a > 200,
              "pasted as a new layer where it was");
        select(&paint);
        deleteSelected();
        check(paint.image().pixelColor(35, 32).a == 0, "the selected pixels deleted");
        undo();
        check(paint.image().pixelColor(35, 32).a > 200, "and back (undo)");
        selection_.invert();
        check(!selection_.contains(35, 32) && selection_.contains(0, 0), "inverted");
        selection_.clear();
        setTool(Tool::SelectWand);
        select(&box_.layers[0]); // the white background: the wand takes all of it
        strokeStart({5, 5});
        check(selection_.contains(199, 149), "the magic wand");
        check(actions().size() >= 12, "the menu commands");
        // ---- the layer style dialog's logic ----
        {
            lmb::Layer& styled = addEmptyLayer();
            check(styleBegin(), "a layer style for the layer");
            check(styleValue("stroke.enabled") == "false", "the defaults");
            check(setStyleValue("stroke.enabled", "true") && setStyleValue("stroke.size", "6"), "values set live");
            check(styled.style().stroke.enabled && styled.style().stroke.size == 6.0, "the layer shows them");
            styleCancel();
            check(!styled.style().stroke.enabled, "cancel puts the old style back");
            check(styleBegin() && setStyleValue("dropShadow.enabled", "true"), "again");
            check(setStyleValue("dropShadow.contour", contourJson(lmb::Contour::cone())) && styled.style().dropShadow.contour == lmb::Contour::cone(), "a contour preset");
            check(setStyleValue("patternOverlay.fill.pattern", "\"Bricks\"") && styleValue("patternOverlay.fill.pattern") == "\"Bricks\"",
                  "a built-in pattern by name");
            check(styleLoadPattern("bevel.texture.pattern", outDir + "/selftest.png") && styleValue("bevel.texture.pattern") == "0" &&
                      styled.style().bevel.texture.pattern->width() == 200,
                  "an own pattern from a file");
            check(!styleLoadPattern("bevel.texture.pattern", outDir + "/missing.png"), "a missing file");
            styleCommit();
            check(styled.style().dropShadow.enabled, "committed");
            undo();
            check(!styled.style().dropShadow.enabled, "and undone");
            check(lmb::layerStyleSchema().size() == 11, "the schema for the dialog");
            lmb::Layer& group = addGroup();
            select(&group);
            check(styleBegin() && setStyleValue("stroke.enabled", "true") && group.style().stroke.enabled, "a group's style");
            check(styleAddMore("stroke") && styleAddMore("stroke") && styleMoreCount("moreStrokes") == 2 && styleEntries().size() == lmb::layerStyleSchema().size() + 2,
                  "two more strokes");
            check(setStyleValue("moreStrokes.1.size", "7") && group.style().moreStrokes[1].size == 7.0, "an added stroke's setting");
            check(styleRemoveMore("stroke", 0) && styleMoreCount("moreStrokes") == 1 && group.style().moreStrokes[0].size == 7.0, "one removed");
            check(!styleAddMore("satin"), "satin has no more");
            styleCancel();
            removeCurrent();
            select(&styled);
        }
        // (the panels' part of fullscreen; the self test opens no fullscreen window on the screen)
        fullscreenPanels(true);
        check(box_.docks.left.mode.get() == lmb::DockMode::AutoReveal && box_.docks.right.mode.get() == lmb::DockMode::AutoReveal,
              "fullscreen: the panels show at the edges");
        fullscreenPanels(false);
        check(box_.docks.left.mode.get() == lmb::DockMode::Pinned, "back: the panels pinned again");
        // ---- the text tool ----
        selection_.clear();
        const std::size_t layersBefore = box_.layers.count();
        setTool(Tool::Text);
        strokeStart({40, 60});
        strokeEnd();
        lmb::Layer* t = text_.layer();
        check(t && t->isText() && box_.editing.textInput.get() && current_ == t, "a click makes a text layer and types into it");
        check(!box_.editing.textCursorInWidget().isEmpty(), "the input method knows the caret");
        if (t) {
            box_.processTextInput("Hlo");
            box_.processKeyPress({lmb::Key::Left, lmb::Modifiers::None, false});
            box_.processKeyPress({lmb::Key::Left, lmb::Modifiers::None, false});
            box_.processTextInput("el");
            check(t->textSettings().text == "Hello", "typed with the caret moved");
            box_.processKeyPress({lmb::Key::End, lmb::Modifiers::None, false});
            box_.processKeyPress({lmb::Key::Enter, lmb::Modifiers::None, false});
            box_.processTextInput("Wörld");
            box_.processKeyPress({lmb::Key::Home, lmb::Modifiers::Shift, false});
            check(toUtf8(text_.selected()) == "Wörld", "Shift+Home selects the line");
            box_.processKeyPress({lmb::Key::C, lmb::Modifiers::Ctrl, false});
            box_.processKeyPress({lmb::Key::Backspace, lmb::Modifiers::None, false});
            box_.processKeyPress({lmb::Key::V, lmb::Modifiers::Ctrl, false});
            box_.processKeyPress({lmb::Key::V, lmb::Modifiers::Ctrl, false});
            check(t->textSettings().text == "Hello\nWörldWörld", "copy, delete, paste twice");
            box_.processKeyPress({lmb::Key::Up, lmb::Modifiers::None, false});
            check(text_.caret() <= 5, "Up goes to the first line");
            const lmb::RectF c = t->textCaret(text_.caret());
            check(c.height > 40, "the caret has the line's height");
            box_.processKeyPress({lmb::Key::B, lmb::Modifiers::Ctrl, false});
            check(t->textSettings().weight == 700, "Ctrl+B: bold");
            const lmb::Size big = t->size();
            text_.setStyle([](lmb::TextSettings& s) { s.size = 24; }, nullptr);
            check(t->size().height < big.height, "a smaller size");
            box_.processKeyPress({lmb::Key::Escape, lmb::Modifiers::None, false});
            check(!text_.editing() && !box_.editing.textInput.get(), "Escape ends the edit");
            check(t->image().pixelColor(0, 0).a == 0, "text pixels only where the letters are");
            // a click on the text edits it again; a click outside with nothing typed leaves no layer
            const lmb::PointF inText = t->transform.mapToDocument({t->textCaret(2).x, t->textCaret(2).y + 5});
            strokeStart(inText);
            strokeEnd();
            const bool fonts = !lmb::availableFontFamilies().empty(); // (Wine has none: every character is 0 wide)
            check(text_.layer() == t && (!fonts || text_.caret() == 2), "clicked into the text: the caret there");
            setTool(Tool::Hand);
            setTool(Tool::Text);
            text_.hover(inText);
            strokeStart(inText); // (over a text layer: edits it, no new layer)
            strokeEnd();
            check(text_.layer() == t && box_.layers.count() == layersBefore + 1, "the text tool over a text layer edits it");
            strokeStart({190, 140});
            strokeEnd();
            check(text_.layer() != t && box_.layers.count() == layersBefore + 2, "a click elsewhere: a new text");
            setTool(Tool::Hand);
            check(box_.layers.count() == layersBefore + 1, "an empty new text goes away");
            check(exists(t), "the text stays");
            undo(); // the bold/size edit and the typing are one step each... back to the empty new layer
            undo();
            check(!exists(t) && box_.layers.count() == layersBefore, "undo takes the new text layer away");
        }
        pump();
        std::printf(failures ? "image editor self test: %d failure(s)\n" : "image editor self test: OK\n", failures);
        return failures ? 1 : 0;
    }

private:
    struct UndoStep { // a layer's pixels (or mask) before a stroke
        UndoStep(lmb::Layer* l, bool m, lmb::Image b) : layer(l), mask(m), before(std::move(b)) {}
        lmb::Layer* layer = nullptr;
        bool mask = false;
        lmb::Image before;
        bool textEdit = false;                 // a text edit instead:
        std::optional<lmb::TextSettings> text; // the settings before (nullopt: the layer was made by it)
        bool styleEdit = false;                // a layer style edit: the style before
        lmb::LayerStyle style;
    };

    void pushUndo(UndoStep step) {
        undo_.push_back(std::move(step));
        if (undo_.size() > 30)
            undo_.pop_front();
    }

    bool isMaskTool() const { return tool_ == Tool::MaskHide || tool_ == Tool::MaskReveal; }
    bool isSelectTool() const {
        return tool_ == Tool::SelectRect || tool_ == Tool::SelectEllipse || tool_ == Tool::SelectLasso || tool_ == Tool::SelectWand;
    }

    // the layer pixel (x, y) is in the selection (its center mapped to the document)
    bool insideSelection(lmb::Layer& l, int x, int y) const {
        if (selection_.empty())
            return true;
        const lmb::PointF d = l.transform.mapToDocument({x + 0.5, y + 0.5});
        return selection_.contains(static_cast<int>(std::floor(d.x)), static_cast<int>(std::floor(d.y)));
    }

    // the magic wand on the current layer's colors (as shown in the document)
    void wand(lmb::PointF p, lmb::Modifiers mods) {
        lmb::Layer* l = current_;
        if (!l || l->isGroup() || l->image().isNull())
            return;
        const lmb::Image& img = l->image();
        auto colorAt = [&](int x, int y, lmb::Color& c) {
            const lmb::PointF q = l->transform.mapFromDocument({x + 0.5, y + 0.5});
            const int lx = static_cast<int>(std::floor(q.x)), ly = static_cast<int>(std::floor(q.y));
            if (lx < 0 || ly < 0 || lx >= img.width() || ly >= img.height())
                return false;
            c = img.pixelColor(lx, ly);
            return true;
        };
        lmb::Color seed;
        const int sx = static_cast<int>(std::floor(p.x)), sy = static_cast<int>(std::floor(p.y));
        if (!colorAt(sx, sy, seed))
            return;
        selection_.wand(sx, sy, mods, [&](int x, int y) {
            lmb::Color c;
            return colorAt(x, y, c) && std::max({std::abs(c.r - seed.r), std::abs(c.g - seed.g), std::abs(c.b - seed.b), std::abs(c.a - seed.a)}) <= wandTolerance;
        });
        onChange_();
    }

    // the selected pixels of a layer, cut to the selection's bounds (its origin: clipOrigin_)
    lmb::Image selectedPixels(lmb::Layer* l) {
        if (!l || l->isGroup() || l->image().isNull() || selection_.empty())
            return {};
        const lmb::Image& img = l->image();
        const lmb::Rect b = selection_.bounds();
        lmb::Image out(b.width, b.height);
        for (int y = 0; y < b.height; ++y)
            for (int x = 0; x < b.width; ++x) {
                if (!selection_.contains(b.x + x, b.y + y))
                    continue;
                const lmb::PointF q = l->transform.mapFromDocument({b.x + x + 0.5, b.y + y + 0.5});
                const int lx = static_cast<int>(std::floor(q.x)), ly = static_cast<int>(std::floor(q.y));
                if (lx >= 0 && ly >= 0 && lx < img.width() && ly < img.height())
                    std::copy_n(img.scanLine(ly) + lx * 4, 4, out.scanLine(y) + x * 4);
            }
        clipOrigin_ = {static_cast<double>(b.x), static_cast<double>(b.y)};
        return out;
    }

    // changes the current layer's selected pixels (with an undo step)
    void editSelected(const std::function<void(std::uint8_t*)>& f) {
        lmb::Layer* l = current_;
        if (!l || l->isGroup() || l->image().isNull() || selection_.empty())
            return onMessage_("Nothing selected, or not an image layer");
        const lmb::Rect all{0, 0, l->image().width(), l->image().height()};
        UndoStep step{l, false, l->copyRegion(all)};
        lmb::Image* img = l->lockPixels();
        if (!img)
            return;
        for (int y = 0; y < img->height(); ++y)
            for (int x = 0; x < img->width(); ++x)
                if (insideSelection(*l, x, y))
                    f(img->scanLine(y) + x * 4);
        l->unlockPixels(all);
        undo_.push_back(std::move(step));
        if (undo_.size() > 30)
            undo_.pop_front();
    }

    static void walkStack(lmb::Layers& s, int depth, const std::function<void(lmb::Layer&, int)>& f) {
        for (std::size_t i = s.count(); i-- > 0;) {
            lmb::Layer& l = s[i];
            f(l, depth);
            if (l.isGroup())
                walkStack(l.children(), depth + 1, f);
        }
    }

    // a round dab at document point p on the current layer (or its mask)
    void dab(lmb::PointF p) {
        lmb::Layer* l = current_;
        if (!l)
            return;
        const lmb::PointF q = l->transform.mapFromDocument(p);
        const bool mask = isMaskTool();
        lmb::Image* img = mask ? l->lockMaskPixels() : l->lockPixels();
        if (!img)
            return;
        const double r = std::max(0.5, box_.editing.brushRadius.get());
        const int x0 = std::max(0, static_cast<int>(std::floor(q.x - r))), x1 = std::min(img->width() - 1, static_cast<int>(std::ceil(q.x + r)));
        const int y0 = std::max(0, static_cast<int>(std::floor(q.y - r))), y1 = std::min(img->height() - 1, static_cast<int>(std::ceil(q.y + r)));
        int target[4]; // BGRA premultiplied (the mask: gray, 0 hides)
        if (mask) {
            const int v = tool_ == Tool::MaskReveal ? 255 : 0;
            target[0] = target[1] = target[2] = v, target[3] = 255;
        } else if (tool_ == Tool::Eraser) {
            target[0] = target[1] = target[2] = target[3] = 0;
        } else {
            target[0] = color.b * color.a / 255, target[1] = color.g * color.a / 255, target[2] = color.r * color.a / 255, target[3] = color.a;
        }
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double cover = std::clamp(r + 0.5 - std::hypot(x + 0.5 - q.x, y + 0.5 - q.y), 0.0, 1.0) * strength; // soft one-pixel edge
                if (cover <= 0 || !insideSelection(*l, x, y))
                    continue;
                std::uint8_t* px = img->scanLine(y) + x * 4;
                for (int c = 0; c < (mask ? 3 : 4); ++c)
                    px[c] = static_cast<std::uint8_t>(std::lround(px[c] + (target[c] - px[c]) * cover));
            }
        const lmb::Rect changed{x0, y0, std::max(0, x1 - x0 + 1), std::max(0, y1 - y0 + 1)};
        mask ? l->unlockMaskPixels(changed) : l->unlockPixels(changed);
    }

    lmb::LoupeMediaBox& box_;
    std::function<void()> onChange_;
    std::function<void(const std::string&)> onMessage_;
    lmb::Layer* current_ = nullptr;
    Tool tool_ = Tool::Hand;
    bool painting_ = false, moving_ = false;
    lmb::PointF last_;
    std::deque<UndoStep> undo_;
    int counter_ = 0;
    Selection selection_;
    TextTool text_;
    lmb::Layer* styleLayer_ = nullptr; // the layer style dialog's layer and its style before
    lmb::LayerStyle styleBefore_;
    lmb::Image clip_;          // the clipboard (inside the program)
    lmb::PointF clipOrigin_;   // where it was in the document
};

} // namespace demo
