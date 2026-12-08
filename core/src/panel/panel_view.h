#pragma once

// The built-in control panel: layout, hit testing, drawing, mouse
// handling and the fade in / out. Drawn by the core on top of the scene, so
// every adapter shows the same panel. All actions go through the public
// controlPanel API (events, cancelable events included).

#include <string>
#include <vector>

#include "lmb/control_panel_view.h"
#include "lmb/input.h"
#include "lmb/loupe_media_box.h"

namespace lmb::detail {
struct BoxImpl;
}

namespace lmb::detail::panel {

class Canvas;

enum class Item {
    None, Panel, Track, RangeStart, RangeEnd, Stop, Prev, Play, Next, Repeat, Speed, Ranges, Mute, Volume, Fullscreen,
    MarkStart, MarkEnd, PrevRange, NextRange, DeleteRange, SoloRange // time range editing (left of the play controls)
};

struct Rect {
    double x = 0, y = 0, w = 0, h = 0;
    bool contains(PointF p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    double cx() const { return x + w / 2; }
    double cy() const { return y + h / 2; }
    bool valid() const { return w > 0 && h > 0; }
};

struct Layout {
    double u = 1;           // device pixels per design unit (DPR)
    Rect panel;             // the rounded background
    Rect track;             // the timeline's hit area; the bar runs along its center
    Rect stop, prev, play, next;
    Rect time;              // the time text (empty when there is no room)
    Rect ranges, repeat, speed, mute, volume, fullscreen; // empty when there is no room
    Rect markStart, markEnd, prevRange, nextRange, deleteRange, soloRange; // time range editing, empty when off / no room
};

// The built-in implementation of IControlPanel.
class PanelView : public IControlPanel {
public:
    explicit PanelView(BoxImpl& d) : d_(d) {}
    bool hasFocus() const override { return focus_ != Item::None; } // a control has the keyboard focus

    // Settings (controlPanel properties).
    bool enabled = true;
    double opacity = 1.0;
    bool autoHide = true;
    double autoHideDelay = 2.0;
    bool hoverPreview = true;
    double hoverPreviewWidth = 160.0;
    bool hoverPreviewExact = false;
    bool allowSeek = true, allowFrameStep = true, allowSpeedChange = true, allowVolumeChange = true, allowRepeatChange = true,
         allowTimeRangeEdit = true;

    bool available() const override; // enabled, media present, room for it
    RectF area() const override;
    Layout layout() const;
    Item hit(PointF p) const;
    double timeAt(double x) const;   // timeline position under widget x
    void render(const RenderTarget& target) override;

    bool mousePress(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e, bool panning) override; // panning: only counts as activity
    bool mouseRelease(const MouseEvent& e) override;
    bool wheel(const WheelEvent& e) override;
    void mouseLeave() override;

    // Keyboard focus inside the panel (Tab moves it, Escape leaves).
    // `apply` = false only answers whether the key would be used.
    bool key(const KeyEvent& e, bool apply) override;
    void focusIn(FocusReason reason) override;
    void focusOut() override;
    Item focus() const { return focus_; }
    std::vector<Item> focusOrder(const Layout& l) const; // the focusable controls, left to right
    static Rect rectOf(const Layout& l, Item item);

    void update();                   // fade / auto hide; call from tick and after state changes
    void update(double) override { update(); } // (its own clock: the box's)
    bool animating() const override; // needs ticks (fading)
    bool shown() const override { return visible_ > 0.0 || target() > 0.0; }
    double visibility() const { return visible_; }
    void timeChanged() override;     // repaint when the displayed time / progress changed
    void settingsChanged() override;

private:
    double target() const;           // 1 = should be visible
    double alpha() const { return visible_ * opacity; }
    bool over(PointF p) const;
    void drag(PointF p);
    void activate(Item item);
    std::string timeText() const;
    long displayKey() const;         // everything shown, incl. the fade
    long contentKey() const;         // the drawing without the fade

    BoxImpl& d_;
    double visible_ = 0.0;
    double lastUpdate_ = -1.0;
    double lastActivity_ = -1e9;     // clock() of the last mouse movement / click
    bool shownNotified_ = false;
    bool mouseInside_ = false;
    bool overPanel_ = false;        // the pointer is over the shown panel (cursor)
    PointF mouse_{-1, -1};
    Item hover_ = Item::None;
    Item pressed_ = Item::None;
    int pressedRange_ = -1;          // the time range whose edge is dragged
    bool creating_ = false;          // Shift+drag on the timeline makes a new range
    double anchor_ = 0.0;            // ... from this time
    Item focus_ = Item::None;        // the control with the keyboard focus
    mutable long drawnKey_ = -1;     // displayKey() of the last render
    // the panel drawn once into a buffer (panel plus the time bubble above it),
    // redrawn only when what it shows changes; composited with the fade alpha
    void draw(const RenderTarget& buffer, double ox, double oy) const;
    void drawHoverPreview(const RenderTarget& target, const Layout& l);
    static void drawSpinner(Canvas& cv, double cx, double cy, double u, double now);
    bool previewPending() const;      // the pointer's preview isn't there yet
public:
    bool previewWaiting() const { return previewWaiting_; } // the loading indicator is shown (tests)
private:
    // the preview's loading indicator: shown after 0.3 s of waiting, at once when the last wait was > 1 s
    double previewStaleSince_ = -1.0; // clock() since when the picture is older than the pointer (-1: up to date)
    double previewLastWait_ = 0.0;    // how long the last picture took
    bool previewWaiting_ = false;     // the indicator is spinning (keeps ticking)
    mutable std::vector<std::uint8_t> cache_;
    mutable std::vector<std::uint8_t> background_;
    mutable int cacheX_ = 0, cacheY_ = 0, cacheW_ = 0, cacheH_ = 0;
    mutable long cacheKey_ = -1;
};

// "m:ss" or "h:mm:ss" (tenths when `tenths`).
std::string formatTime(double seconds, bool hours, bool tenths);
std::string formatSpeed(double speed);

} // namespace lmb::detail::panel
