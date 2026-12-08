#pragma once
// The image editor demo's text tool (C++; demo/python/text_tool.py and demo/dotnet/TextTool.cs
// do the same): a click makes a text layer (or edits the one under the pointer), typing goes
// in through the library's keyboard hooks (editing.textInput, onEditKey, onEditText), the caret
// and the selection are overlays placed with the layer's caret geometry (textCaret,
// textIndexAt, textRangeRects). The library ships no text tool; this is what a host builds.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "lmb/lmb.h"

namespace demo {

inline std::u32string toU32(const std::string& s) {
    std::u32string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        char32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
        for (int k = 1; k <= n && i + static_cast<std::size_t>(k) < s.size(); ++k)
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]) & 0x3F);
        out += cp;
        i += static_cast<std::size_t>(n) + 1;
    }
    return out;
}

inline std::string toUtf8(const std::u32string& s) {
    std::string o;
    for (char32_t c : s) {
        if (c < 0x80) {
            o += static_cast<char>(c);
        } else if (c < 0x800) {
            o += static_cast<char>(0xC0 | (c >> 6));
            o += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            o += static_cast<char>(0xE0 | (c >> 12));
            o += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            o += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            o += static_cast<char>(0xF0 | (c >> 18));
            o += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            o += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            o += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return o;
}

class TextTool {
public:
    // onCommit: an edit ended: the layer, its settings before (nullopt: it was made now)
    TextTool(lmb::LoupeMediaBox& box, std::function<void()> onChange,
             std::function<void(lmb::Layer&, const std::optional<lmb::TextSettings>&)> onCommit, std::function<void()> onUndo)
        : box_(box), onChange_(std::move(onChange)), onCommit_(std::move(onCommit)), onUndo_(std::move(onUndo)) {
        style.size = 48;
        box.onEditKey.connect([this](const lmb::KeyEvent& e) { key(e); });
        box.onEditText.connect([this](const std::string& t) { insert(toU32(t)); });
        box.onLayerRemove.connect([this](lmb::Layer& l) {
            if (&l == layer_) { // (removed from outside: nothing to finish)
                layer_ = nullptr;
                box_.editing.textInput = false;
                show();
            }
        });
    }

    lmb::TextSettings style; // for new text, and what the Text menu changes
    lmb::Layer* layer() const { return layer_; }
    bool editing() const { return layer_ != nullptr; }
    const std::u32string& text() const { return text_; }
    int caret() const { return caret_; }
    int anchor() const { return anchor_; }

    // the topmost visible text layer under a document point
    lmb::Layer* textLayerAt(lmb::PointF p) {
        lmb::Layer* hit = nullptr;
        find(box_.layers, p, hit);
        return hit;
    }

    // a click of the text tool: in the edited text it moves the caret (Shift: extends the
    // selection), on another text layer it edits that one, elsewhere it makes a new one
    void press(lmb::PointF p, lmb::Modifiers mods, lmb::Layers& target, lmb::Color color, int number) {
        if (layer_ && inside(*layer_, p)) {
            caret_ = indexAt(p);
            if ((mods & lmb::Modifiers::Shift) == lmb::Modifiers::None)
                anchor_ = caret_;
            dragging_ = true;
            show();
            return;
        }
        finish();
        if (lmb::Layer* hit = textLayerAt(p)) {
            begin(*hit, false);
            caret_ = anchor_ = indexAt(p);
            dragging_ = true;
            show();
            return;
        }
        lmb::Layer& l = target.add();
        l.name = "Text " + std::to_string(number);
        lmb::TextSettings s = style;
        s.text.clear();
        s.color = color;
        l.setText(s);
        const lmb::RectF c = l.textCaret(0); // the caret's middle where the click was
        l.transform.x = p.x - c.x;
        l.transform.y = p.y - c.y - c.height / 2;
        begin(l, true);
    }

    // the pointer without a button: a text layer under it gets a frame (a click edits it)
    void hover(std::optional<lmb::PointF> p) {
        lmb::Layer* l = p ? textLayerAt(*p) : nullptr;
        if (l == layer_)
            l = nullptr; // (the edited one has its frame already)
        lmb::Overlay& o = overlay(hoverOverlay_);
        o.visible = l != nullptr;
        if (!l)
            return;
        lmb::VectorPath box;
        addRect(box, *l, {0, 0, static_cast<double>(l->size().width), static_cast<double>(l->size().height)});
        o.strokeColor = lmb::Color::fromRgb(60, 120, 255);
        o.strokeWidth = 1.0;
        o.dashLength = 0.0;
        o.setPath(box);
    }

    void move(lmb::PointF p) {
        if (!dragging_ || !layer_)
            return;
        caret_ = indexAt(p);
        show();
    }

    void release() { dragging_ = false; }

    // the edit ends (the tool changed, Escape, a click elsewhere); an empty new text goes away
    void finish() {
        hover(std::nullopt);
        if (!layer_)
            return;
        lmb::Layer* l = layer_;
        layer_ = nullptr;
        box_.editing.textInput = false;
        show();
        if (text_.empty() && created_) {
            if (auto i = l->index())
                (l->parent() ? l->parent()->children() : box_.layers).remove(*i);
        } else if (created_ || !(l->textSettings() == before_)) {
            onCommit_(*l, created_ ? std::nullopt : std::optional<lmb::TextSettings>(before_));
        }
        onChange_();
    }

    // a style change from the Text menu: the edited layer (or `other`, a selected text layer) follows
    void setStyle(const std::function<void(lmb::TextSettings&)>& change, lmb::Layer* other) {
        change(style);
        lmb::Layer* l = layer_ ? layer_ : (other && other->isText() ? other : nullptr);
        if (!l)
            return;
        lmb::TextSettings s = l->textSettings();
        const lmb::TextSettings old = s;
        change(s);
        if (layer_) {
            s.text = toUtf8(text_);
            l->setText(s);
            show();
        } else {
            l->setText(s);
            onCommit_(*l, old);
        }
    }

    // the keys while editing (the library sends them because editing.textInput is on)
    void key(const lmb::KeyEvent& e) {
        if (!layer_)
            return;
        const bool shift = (e.modifiers & lmb::Modifiers::Shift) != lmb::Modifiers::None;
        const bool ctrl = (e.modifiers & lmb::Modifiers::Ctrl) != lmb::Modifiers::None;
        const int n = static_cast<int>(text_.size());
        auto go = [&](int to) {
            caret_ = std::clamp(to, 0, n);
            if (!shift)
                anchor_ = caret_;
            show();
        };
        switch (e.key) {
        case lmb::Key::Left: return go(ctrl ? wordStart(caret_) : caret_ - 1);
        case lmb::Key::Right: return go(ctrl ? wordEnd(caret_) : caret_ + 1);
        case lmb::Key::Home: return go(ctrl ? 0 : layer_->textLineStart(caret_));
        case lmb::Key::End: return go(ctrl ? n : layer_->textLineEnd(caret_));
        case lmb::Key::Up:
        case lmb::Key::Down: {
            const lmb::RectF c = layer_->textCaret(caret_);
            const double y = e.key == lmb::Key::Up ? c.y - c.height / 2 : c.bottom() + c.height / 2;
            if (y < 0 || y > layer_->image().height())
                return go(e.key == lmb::Key::Up ? 0 : n);
            return go(layer_->textIndexAt({c.x, y}));
        }
        case lmb::Key::Backspace:
            if (caret_ == anchor_ && caret_ > 0)
                anchor_ = caret_ - 1;
            return insert(U"");
        case lmb::Key::Delete:
            if (caret_ == anchor_ && caret_ < n)
                anchor_ = caret_ + 1;
            return insert(U"");
        case lmb::Key::Enter: return insert(U"\n");
        case lmb::Key::Escape: return finish();
        default: break;
        }
        if (!ctrl)
            return; // (characters come as onEditText)
        switch (e.key) {
        case lmb::Key::A:
            anchor_ = 0;
            caret_ = n;
            return show();
        case lmb::Key::C: clip_ = selected(); return;
        case lmb::Key::X:
            clip_ = selected();
            return insert(U"");
        case lmb::Key::V: return insert(clip_);
        case lmb::Key::B: return setStyle([](lmb::TextSettings& s) { s.weight = s.weight >= 700 ? 400 : 700; }, nullptr);
        case lmb::Key::I: return setStyle([](lmb::TextSettings& s) { s.italic = !s.italic; }, nullptr);
        case lmb::Key::U: return setStyle([](lmb::TextSettings& s) { s.underline = !s.underline; }, nullptr);
        case lmb::Key::Z:
            finish();
            return onUndo_();
        default: return;
        }
    }

    // typed text (or "" to delete): replaces the selection
    void insert(const std::u32string& s) {
        if (!layer_)
            return;
        const int a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
        text_.replace(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a), s);
        caret_ = anchor_ = a + static_cast<int>(s.size());
        lmb::TextSettings t = layer_->textSettings();
        t.text = toUtf8(text_);
        layer_->setText(t);
        show();
    }

    std::u32string selected() const {
        const int a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
        return text_.substr(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a));
    }

private:
    void begin(lmb::Layer& l, bool created) {
        layer_ = &l;
        created_ = created;
        before_ = l.textSettings();
        text_ = toU32(before_.text);
        caret_ = anchor_ = static_cast<int>(text_.size());
        box_.editing.textInput = true;
        show();
        onChange_();
    }

    static bool inside(lmb::Layer& l, lmb::PointF p) {
        const lmb::PointF q = l.transform.mapFromDocument(p);
        return q.x >= 0 && q.y >= 0 && q.x < l.size().width && q.y < l.size().height;
    }

    void find(lmb::Layers& s, lmb::PointF p, lmb::Layer*& hit) {
        for (std::size_t i = s.count(); i-- > 0 && !hit;) {
            lmb::Layer& l = s[i];
            if (!l.visible.get())
                continue;
            if (l.isGroup())
                find(l.children(), p, hit);
            else if (l.isText() && inside(l, p))
                hit = &l;
        }
    }

    int indexAt(lmb::PointF p) const { return layer_->textIndexAt(layer_->transform.mapFromDocument(p)); }

    int wordStart(int i) const {
        while (i > 0 && text_[static_cast<std::size_t>(i - 1)] == U' ')
            --i;
        while (i > 0 && text_[static_cast<std::size_t>(i - 1)] != U' ' && text_[static_cast<std::size_t>(i - 1)] != U'\n')
            --i;
        return i;
    }
    int wordEnd(int i) const {
        const int n = static_cast<int>(text_.size());
        while (i < n && text_[static_cast<std::size_t>(i)] == U' ')
            ++i;
        while (i < n && text_[static_cast<std::size_t>(i)] != U' ' && text_[static_cast<std::size_t>(i)] != U'\n')
            ++i;
        return i;
    }

    lmb::Overlay& overlay(lmb::Overlay*& slot) {
        if (!slot) {
            slot = &box_.overlays.add();
            slot->z = 90;
        }
        return *slot;
    }

    // a layer rectangle as a closed polygon in the document
    void addRect(lmb::VectorPath& path, const lmb::RectF& r) const { addRect(path, *layer_, r); }
    static void addRect(lmb::VectorPath& path, const lmb::Layer& l, const lmb::RectF& r) {
        const lmb::PointF a = l.transform.mapToDocument({r.x, r.y}), b = l.transform.mapToDocument({r.right(), r.y});
        const lmb::PointF c = l.transform.mapToDocument({r.right(), r.bottom()}), d = l.transform.mapToDocument({r.x, r.bottom()});
        path.moveTo(a.x, a.y).lineTo(b.x, b.y).lineTo(c.x, c.y).lineTo(d.x, d.y).close();
    }

    // the caret blinks like the system's (seconds on, as long off)
    static constexpr double kCaretBlink = 0.53;

    // the caret, the selection and a dashed frame around the edited text
    void show() {
        lmb::Overlay& caret = overlay(caretOverlay_);
        lmb::Overlay& sel = overlay(selectionOverlay_);
        lmb::Overlay& frame = overlay(frameOverlay_);
        caret.visible = sel.visible = frame.visible = layer_ != nullptr;
        if (!layer_) {
            box_.editing.setTextCursor({});
            return;
        }
        const lmb::RectF c = layer_->textCaret(caret_);
        const lmb::PointF top = layer_->transform.mapToDocument({c.x, c.y}), bottom = layer_->transform.mapToDocument({c.x, c.bottom()});
        lmb::VectorPath line;
        line.moveTo(top.x, top.y).lineTo(bottom.x, bottom.y);
        caret.strokeColor = lmb::Color::fromRgb(0, 0, 0);
        caret.strokeWidth = 2.0;
        caret.blinkInterval = kCaretBlink; // (setPath shows it at once: steady while typing)
        caret.setPath(line);
        // the input method's windows next to the caret
        box_.editing.setTextCursor({std::min(top.x, bottom.x), std::min(top.y, bottom.y), std::abs(bottom.x - top.x), std::abs(bottom.y - top.y)});
        lmb::VectorPath marked;
        for (const lmb::RectF& r : layer_->textRangeRects(anchor_, caret_))
            addRect(marked, r);
        sel.fillColor = lmb::Color::fromRgba(60, 120, 255, 90);
        sel.strokeWidth = 0.0;
        sel.setPath(marked);
        lmb::VectorPath box;
        addRect(box, {0, 0, static_cast<double>(layer_->size().width), static_cast<double>(layer_->size().height)});
        frame.strokeColor = lmb::Color::fromRgb(255, 255, 255);
        frame.gapColor = lmb::Color::fromRgb(0, 0, 0);
        frame.dashLength = 4.0;
        frame.strokeWidth = 1.0;
        frame.setPath(box);
    }

    lmb::LoupeMediaBox& box_;
    std::function<void()> onChange_;
    std::function<void(lmb::Layer&, const std::optional<lmb::TextSettings>&)> onCommit_;
    std::function<void()> onUndo_;
    lmb::Layer* layer_ = nullptr;
    bool created_ = false, dragging_ = false;
    lmb::TextSettings before_;
    std::u32string text_, clip_;
    int caret_ = 0, anchor_ = 0;
    lmb::Overlay* caretOverlay_ = nullptr;
    lmb::Overlay* selectionOverlay_ = nullptr;
    lmb::Overlay* frameOverlay_ = nullptr;
    lmb::Overlay* hoverOverlay_ = nullptr;
};

} // namespace demo
