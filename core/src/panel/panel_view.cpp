// PanelView: the built-in control panel. Layout (scaled by the device pixel ratio), hit
// testing, mouse and keyboard handling, fading, the timeline with time ranges and the hover
// preview, and the drawing. Every action goes through the public controlPanel API.

#include "panel/panel_view.h"

#include <algorithm>
#include <tuple>
#include <array>
#include <cmath>
#include <cstdio>

#include "box_impl.h"
#include "panel/canvas.h"

namespace lmb::detail::panel {

namespace {

constexpr std::array<double, 10> kSpeeds = {0.1, 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0};
constexpr double kFadeIn = 0.15, kFadeOut = 0.4; // seconds

const Color kIcon = Color::fromRgb(232, 234, 237);
const Color kAccent = Color::fromRgb(90, 170, 255);
const Color kRange = Color::fromRgba(255, 176, 46, 160);
const Color kRangeOff = Color::fromRgba(170, 170, 170, 90);
const Color kRangeSelected = Color::fromRgba(255, 214, 120, 230);

VectorPath roundRect(double x, double y, double w, double h, double r) {
    VectorPath p;
    if (w > 0 && h > 0)
        p.addRoundedRect({x, y, w, h}, std::min(r, std::min(w, h) / 2));
    return p;
}
VectorPath circle(double cx, double cy, double r) {
    VectorPath p;
    p.addEllipse({cx - r, cy - r, 2 * r, 2 * r});
    return p;
}

} // namespace

std::string formatTime(double seconds, bool hours, bool tenths) {
    if (!std::isfinite(seconds) || seconds < 0)
        seconds = 0;
    const auto t = static_cast<long long>(std::floor(seconds * 10.0 + 1e-6));
    const long long tenth = t % 10, s = t / 10 % 60, m = t / 600 % 60, h = t / 36000;
    char buf[48];
    if (hours || h > 0)
        std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", h, m, s);
    else
        std::snprintf(buf, sizeof buf, "%lld:%02lld", t / 600, s);
    std::string out = buf;
    if (tenths)
        out += "." + std::to_string(tenth);
    return out;
}

std::string formatSpeed(double speed) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", speed);
    std::string s = buf;
    while (s.back() == '0')
        s.pop_back();
    if (s.back() == '.')
        s.pop_back();
    return s + "×";
}

// ---- state ------------------------------------------------------------------

bool PanelView::available() const {
    const double u = d_.devicePixelRatio;
    return enabled && !d_.controlPanelDock() && d_.playback.duration > 0 && d_.viewport.width >= 200 * u &&
           d_.viewport.height >= 84 * u;
}

double PanelView::target() const {
    if (!available() || opacity <= 0.0)
        return 0.0;
    if (!autoHide || !d_.playback.playing || pressed_ != Item::None || focus_ != Item::None)
        return 1.0;
    if (mouseInside_ && over(mouse_))
        return 1.0; // the pointer rests on the panel
    return d_.now() - lastActivity_ < autoHideDelay ? 1.0 : 0.0;
}

bool PanelView::animating() const {
    if (previewPending())
        return true; // the preview's loading indicator: due soon, or turning
    return visible_ != target();
}

bool PanelView::previewPending() const {
    const bool onTrack = hover_ == Item::Track || hover_ == Item::RangeStart || hover_ == Item::RangeEnd || pressed_ == Item::Track ||
                         pressed_ == Item::RangeStart || pressed_ == Item::RangeEnd;
    return hoverPreview && onTrack && mouseInside_ && previewStaleSince_ >= 0 && visible_ > 0;
}

void PanelView::update() {
    const double now = d_.now();
    const double dt = lastUpdate_ < 0 ? 0.0 : std::clamp(now - lastUpdate_, 0.0, 0.1);
    lastUpdate_ = now;
    const double t = target();
    const double before = visible_;
    if (visible_ < t)
        visible_ = std::min(t, visible_ + dt / kFadeIn);
    else if (visible_ > t)
        visible_ = std::max(t, visible_ - dt / kFadeOut);
    if (visible_ != before || (visible_ > 0 && displayKey() != drawnKey_))
        d_.requestUpdate();
    const bool s = shown();
    if (s != shownNotified_) {
        shownNotified_ = s;
        d_.box.onControlPanelVisibilityChange.notify(s);
    }
    if (visible_ != t && !d_.playback.playing)
        d_.box.onTickRequest.notify(); // fading needs ticks
    if (previewPending())
        d_.requestUpdate(); // (the indicator: due, or one more step of its turn)
}

void PanelView::timeChanged() {
    if (visible_ > 0 && displayKey() != drawnKey_)
        d_.requestUpdate();
}

void PanelView::settingsChanged() {
    opacity = std::clamp(opacity, 0.0, 1.0);
    autoHideDelay = std::max(0.0, autoHideDelay);
    if (!available() || opacity <= 0.0)
        visible_ = 0.0; // off at once
    d_.requestUpdate();
    update();
}

long PanelView::displayKey() const {
    std::size_t h = static_cast<std::size_t>(contentKey());
    h = (h ^ static_cast<std::size_t>(std::llround(visible_ * 255))) * 1099511628211ull;
    h = (h ^ static_cast<std::size_t>(std::llround(opacity * 255))) * 1099511628211ull;
    return static_cast<long>(h);
}

long PanelView::contentKey() const {
    const Layout l = layout();
    const auto& pb = d_.playback;
    const double progress = pb.duration > 0 ? pb.time / pb.duration : 0.0;
    std::size_t h = 1469598103934665603ull;
    auto mix = [&h](long long v) { h = (h ^ static_cast<std::size_t>(v)) * 1099511628211ull; };
    mix(pb.playing);
    mix(pb.muted);
    mix(pb.repeat);
    mix(pb.rangesEnabled);
    mix(pb.selectedRange);
    mix(pb.selectedOnly);
    mix(static_cast<long long>(pb.ranges.size()));
    for (std::size_t i = 0; i < pb.ranges.size(); ++i) {
        mix(std::llround(d_.rangeStart(i) * 1000));
        mix(std::llround(d_.rangeEnd(i) * 1000));
    }
    mix(d_.fullscreen);
    mix(std::llround(pb.volume));
    mix(std::llround(pb.speed * 100));
    mix(std::llround(progress * l.track.w * 4)); // quarter pixels of the bar
    mix(std::llround(std::floor(pb.time)));
    mix(std::llround(pb.duration * 10));
    mix(static_cast<long long>(hover_));
    mix(static_cast<long long>(pressed_));
    mix(static_cast<long long>(focus_));
    mix(allowSeek + 2 * allowFrameStep + 4 * allowSpeedChange + 8 * allowVolumeChange + 16 * allowRepeatChange + 32 * allowTimeRangeEdit +
        64 * d_.allowFullscreen + 128 * d_.playback.hasAudio);
    mix(std::llround(l.panel.x));
    mix(std::llround(l.panel.y));
    mix(std::llround(l.panel.w));
    mix(std::llround(l.u * 1000));
    if (hover_ == Item::Track || pressed_ != Item::None)
        mix(std::llround(mouse_.x));
    return static_cast<long>(h);
}

// ---- layout -----------------------------------------------------------------

Layout PanelView::layout() const {
    Layout l;
    const double u = d_.devicePixelRatio;
    l.u = u;
    // in the free area (pinned dock areas take the rest)
    const RectF area = d_.freeArea();
    const double vw = area.width;
    const double margin = 8 * u, height = 68 * u;
    const double w = std::min(vw - 2 * margin, 1400 * u);
    l.panel = {area.x + (vw - w) / 2, area.bottom() - margin - height, w, height};
    l.track = {l.panel.x + 14 * u, l.panel.y + 6 * u, w - 28 * u, 16 * u};
    const double cx = l.panel.cx(), cy = l.panel.y + 45 * u;
    const double b = 28 * u; // button size
    auto at = [&](double x) { return Rect{x - b / 2, cy - b / 2, b, b}; };
    l.play = {cx - 17 * u, cy - 17 * u, 34 * u, 34 * u};
    if (allowFrameStep) {
        l.prev = at(cx - 44 * u);
        l.next = at(cx + 44 * u);
        l.stop = at(cx - 78 * u);
    } else {
        l.stop = at(cx - 44 * u);
    }

    // the time text on the left, if it fits
    const bool hours = d_.playback.duration >= 3600;
    const std::string sample = formatTime(d_.playback.duration, hours, false);
    const double tw = Canvas::textWidth(sample + " / " + sample, 12.5 * u) + 4 * u;
    const double leftEnd = l.stop.x - 8 * u;
    if (l.panel.x + 14 * u + tw <= leftEnd)
        l.time = {l.panel.x + 14 * u, cy - 9 * u, tw, 18 * u};

    // time range editing, after the time text (dropped from the least important when there is no room)
    if (allowTimeRangeEdit) {
        const bool any = !d_.playback.ranges.empty();
        struct Left {
            Rect* rect;
            int priority; // higher stays longer
        };
        std::vector<Left> items = {{&l.markStart, 5}, {&l.markEnd, 5}};
        if (any) {
            items.push_back({&l.prevRange, 3});
            items.push_back({&l.nextRange, 3});
            items.push_back({&l.deleteRange, 2});
            items.push_back({&l.soloRange, 1});
        }
        const double rb = 24 * u, rgap = 1 * u;
        const double x0 = (l.time.valid() ? l.time.x + l.time.w + 6 * u : l.panel.x + 12 * u);
        for (int minPriority = 0; minPriority <= 6; ++minPriority) {
            double total = 0;
            for (const Left& it : items)
                if (it.priority >= minPriority)
                    total += rb + rgap;
            if (x0 + total > leftEnd && minPriority < 6)
                continue;
            double x = x0;
            for (const Left& it : items) {
                if (it.priority < minPriority) {
                    *it.rect = Rect{};
                    continue;
                }
                *it.rect = Rect{x, cy - rb / 2, rb, rb};
                x += rb + rgap;
            }
            break;
        }
    }

    // the right cluster, from the right edge; items are dropped when there is no room
    const double rightStart = (l.next.valid() ? l.next.x + l.next.w : l.play.x + l.play.w + 10 * u) + 8 * u;
    struct Slot {
        Rect* rect;
        double width;
        int priority; // lower = dropped first
    };
    std::vector<Slot> slots; // right to left
    if (d_.allowFullscreen)
        slots.push_back({&l.fullscreen, b, 5});
    if (allowVolumeChange && d_.playback.hasAudio) {
        slots.push_back({&l.volume, 84 * u, 2});
        slots.push_back({&l.mute, b, 4});
    }
    if (allowSpeedChange)
        slots.push_back({&l.speed, 46 * u, 1});
    if (allowRepeatChange)
        slots.push_back({&l.repeat, b, 3});
    if (allowTimeRangeEdit && !d_.playback.ranges.empty())
        slots.push_back({&l.ranges, b, 0});
    const double gap = 2 * u;
    for (int minPriority = 0; minPriority <= 6; ++minPriority) {
        double total = 0;
        for (const Slot& s : slots)
            if (s.priority >= minPriority)
                total += s.width + gap;
        if (l.panel.x + w - 12 * u - total < rightStart && minPriority < 6)
            continue;
        double x = l.panel.x + w - 12 * u;
        for (const Slot& s : slots) {
            if (s.priority < minPriority) {
                *s.rect = Rect{};
                continue;
            }
            x -= s.width;
            *s.rect = Rect{x, cy - b / 2, s.width, b};
            x -= gap;
        }
        break;
    }
    return l;
}

bool PanelView::over(PointF p) const { return available() && layout().panel.contains(p); }

double PanelView::timeAt(double x) const {
    const Rect t = layout().track;
    return std::clamp((x - t.x) / t.w, 0.0, 1.0) * d_.playback.duration;
}

namespace {
// the time range edge under p: index and which edge, or -1
int rangeEdgeAt(const BoxImpl& d, const Layout& l, PointF p, bool& start) {
    if (!d.rangesActive() || !l.track.contains(p) || d.playback.duration <= 0)
        return -1;
    const double grab = 5 * l.u;
    int best = -1;
    double bestDist = grab;
    for (std::size_t i = 0; i < d.playback.ranges.size(); ++i) {
        const double xs = l.track.x + l.track.w * d.rangeStart(i) / d.playback.duration;
        const double xe = l.track.x + l.track.w * d.rangeEnd(i) / d.playback.duration;
        if (std::abs(p.x - xs) <= bestDist) {
            bestDist = std::abs(p.x - xs);
            best = static_cast<int>(i);
            start = true;
        }
        if (std::abs(p.x - xe) < bestDist) {
            bestDist = std::abs(p.x - xe);
            best = static_cast<int>(i);
            start = false;
        }
    }
    return best;
}
} // namespace

namespace {
// the time range under p on the timeline (the shortest one containing its time), or -1
int rangeAtPoint(const BoxImpl& d, const Layout& l, PointF p) {
    if (d.playback.ranges.empty() || !l.track.contains(p) || d.playback.duration <= 0)
        return -1;
    const double t = std::clamp((p.x - l.track.x) / l.track.w, 0.0, 1.0) * d.playback.duration;
    const double slack = 3 * l.u / l.track.w * d.playback.duration; // a few pixels around tiny ranges
    int best = -1;
    double bestLen = 0;
    for (std::size_t i = 0; i < d.playback.ranges.size(); ++i) {
        const double s = d.rangeStart(i), e = d.rangeEnd(i);
        if (t >= s - slack && t <= e + slack && (best < 0 || e - s < bestLen)) {
            best = static_cast<int>(i);
            bestLen = e - s;
        }
    }
    return best;
}
} // namespace

Item PanelView::hit(PointF p) const {
    if (!available())
        return Item::None;
    const Layout l = layout();
    if (!l.panel.contains(p))
        return Item::None;
    bool start = false;
    if (allowTimeRangeEdit && rangeEdgeAt(d_, l, p, start) >= 0)
        return start ? Item::RangeStart : Item::RangeEnd;
    if (allowSeek && l.track.contains(p))
        return Item::Track;
    auto inCircle = [&](const Rect& r) {
        const double dx = p.x - r.cx(), dy = p.y - r.cy();
        return r.valid() && dx * dx + dy * dy <= (r.w / 2) * (r.w / 2);
    };
    if (inCircle(l.play))
        return Item::Play;
    const std::pair<const Rect*, Item> items[] = {{&l.stop, Item::Stop},     {&l.prev, Item::Prev},       {&l.next, Item::Next},
                                                  {&l.repeat, Item::Repeat}, {&l.speed, Item::Speed},     {&l.ranges, Item::Ranges},
                                                  {&l.mute, Item::Mute},     {&l.volume, Item::Volume},   {&l.fullscreen, Item::Fullscreen},
                                                  {&l.markStart, Item::MarkStart}, {&l.markEnd, Item::MarkEnd},
                                                  {&l.prevRange, Item::PrevRange}, {&l.nextRange, Item::NextRange},
                                                  {&l.deleteRange, Item::DeleteRange}, {&l.soloRange, Item::SoloRange}};
    for (const auto& [r, item] : items)
        if (r->valid() && r->contains(p))
            return item;
    return Item::Panel;
}

// ---- input --------------------------------------------------------------------

bool PanelView::mousePress(const MouseEvent& e) {
    lastActivity_ = d_.now();
    mouse_ = e.position;
    mouseInside_ = true;
    if (visible_ <= 0.0 || !over(e.position)) {
        update();
        return false;
    }
    const Item it = hit(e.position);
    focus_ = Item::None; // the mouse takes over: no focus ring
    ControlPanel& cp = d_.box.controlPanel;
    const bool onTrack = it == Item::Track || it == Item::RangeStart || it == Item::RangeEnd;
    const Layout lay = layout();
    if (e.button == MouseButton::Left && onTrack && allowTimeRangeEdit && hasModifier(e.modifiers, Modifiers::Shift) &&
        lay.track.contains(e.position)) {
        // Shift+drag: a new range from here
        anchor_ = timeAt(e.position.x);
        const std::size_t i = cp.addTimeRange(anchor_, anchor_);
        cp.timeRangesEnabled = true;
        cp.selectedTimeRange = static_cast<int>(i);
        pressed_ = Item::RangeEnd;
        pressedRange_ = static_cast<int>(i);
        creating_ = true;
    } else if (e.button == MouseButton::Left) {
        pressed_ = it;
        if (it == Item::RangeStart || it == Item::RangeEnd) {
            bool start = false;
            pressedRange_ = rangeEdgeAt(d_, lay, e.position, start);
            if (pressedRange_ >= 0)
                cp.selectedTimeRange = pressedRange_; // the one being edited
        } else if (it == Item::Track && allowTimeRangeEdit && d_.rangesActive()) {
            const int r = rangeAtPoint(d_, lay, e.position); // a click into a range selects it
            if (r >= 0)
                cp.selectedTimeRange = r;
        }
        if (it == Item::Track || it == Item::Volume || it == Item::RangeStart || it == Item::RangeEnd)
            drag(e.position);
    } else if (e.button == MouseButton::Right && onTrack && allowTimeRangeEdit) {
        const int r = rangeAtPoint(d_, lay, e.position); // right click on a range removes it
        if (r >= 0)
            cp.removeTimeRange(static_cast<std::size_t>(r));
    } else if (e.button == MouseButton::Right && it == Item::Speed) {
        cp.speed = 1.0;
    }
    update();
    d_.requestUpdate();
    return true;
}

void PanelView::drag(PointF p) {
    ControlPanel& cp = d_.box.controlPanel;
    switch (pressed_) {
    case Item::Track: cp.currentTime = timeAt(p.x); break;
    case Item::Volume: {
        const Rect r = layout().volume;
        const double pad = 6 * d_.devicePixelRatio;
        if (r.valid())
            cp.volume = std::clamp((p.x - r.x - pad) / (r.w - 2 * pad), 0.0, 1.0) * 100.0;
        break;
    }
    case Item::RangeStart:
    case Item::RangeEnd: {
        if (pressedRange_ < 0 || static_cast<std::size_t>(pressedRange_) >= d_.playback.ranges.size())
            break;
        const auto i = static_cast<std::size_t>(pressedRange_);
        const double t = timeAt(p.x);
        if (creating_)
            cp.setTimeRange(i, {std::min(anchor_, t), std::max(anchor_, t)});
        else if (pressed_ == Item::RangeStart)
            cp.setTimeRangeStart(i, std::min(t, d_.rangeEnd(i)));
        else
            cp.setTimeRangeEnd(i, std::max(t, d_.rangeStart(i)));
        break;
    }
    default: break;
    }
}

bool PanelView::mouseMove(const MouseEvent& e, bool panning) {
    if (e.position.x != mouse_.x || e.position.y != mouse_.y || !mouseInside_)
        lastActivity_ = d_.now();
    mouse_ = e.position;
    mouseInside_ = true;
    if (pressed_ != Item::None) {
        drag(e.position);
        update();
        return true;
    }
    const bool on = !panning && visible_ > 0.0 && over(e.position);
    const Item h = on ? hit(e.position) : Item::None;
    if (h != hover_) {
        hover_ = h;
        d_.requestUpdate();
    }
    if (on != overPanel_) {
        overPanel_ = on;
        if (on)
            d_.setCursor(CursorShape::Arrow);
        else
            d_.updateIdleCursor();
    }
    update();
    return on;
}

bool PanelView::mouseRelease(const MouseEvent& e) {
    if (pressed_ == Item::None || e.button != MouseButton::Left)
        return pressed_ != Item::None;
    const Item it = pressed_;
    pressed_ = Item::None;
    if (creating_) { // a Shift+click without dragging makes no range
        creating_ = false;
        if (pressedRange_ >= 0 && static_cast<std::size_t>(pressedRange_) < d_.playback.ranges.size() &&
            d_.rangeEnd(static_cast<std::size_t>(pressedRange_)) - d_.rangeStart(static_cast<std::size_t>(pressedRange_)) < 1e-6)
            d_.box.controlPanel.removeTimeRange(static_cast<std::size_t>(pressedRange_));
        pressedRange_ = -1;
        update();
        d_.requestUpdate();
        return true;
    }
    pressedRange_ = -1;
    if (hit(e.position) == it)
        activate(it);
    hover_ = over(e.position) ? hit(e.position) : Item::None;
    update();
    d_.requestUpdate();
    return true;
}

void PanelView::activate(Item item) {
    ControlPanel& cp = d_.box.controlPanel;
    switch (item) {
    case Item::Stop: cp.stop(); break;
    case Item::Prev: cp.prevFrame(); break;
    case Item::Play: cp.togglePlay(); break;
    case Item::Next: cp.nextFrame(); break;
    case Item::Repeat: cp.repeat = !d_.playback.repeat; break;
    case Item::Speed: {
        auto next = std::upper_bound(kSpeeds.begin(), kSpeeds.end(), d_.playback.speed + 1e-9);
        cp.speed = next == kSpeeds.end() ? kSpeeds.front() : *next;
        break;
    }
    case Item::Ranges: cp.timeRangesEnabled = !d_.playback.rangesEnabled; break;
    case Item::MarkStart: cp.markTimeRangeStart(); break;
    case Item::MarkEnd: cp.markTimeRangeEnd(); break;
    case Item::PrevRange: cp.selectPrevTimeRange(); break;
    case Item::NextRange: cp.selectNextTimeRange(); break;
    case Item::DeleteRange: cp.removeSelectedTimeRange(); break;
    case Item::SoloRange: cp.playSelectedTimeRangeOnly = !d_.playback.selectedOnly; break;
    case Item::Mute: cp.muted = !d_.playback.muted; break;
    case Item::Fullscreen: d_.box.toggleFullscreen(); break;
    default: break;
    }
}

bool PanelView::wheel(const WheelEvent& e) {
    lastActivity_ = d_.now();
    if (visible_ <= 0.0 || !over(e.position))
        return false;
    ControlPanel& cp = d_.box.controlPanel;
    switch (hit(e.position)) {
    case Item::Volume:
    case Item::Mute: cp.volume = d_.playback.volume + 5.0 * e.delta; break;
    case Item::Speed: cp.speed = std::round((d_.playback.speed + 0.1 * e.delta) * 10.0) / 10.0; break;
    case Item::Track:
    case Item::RangeStart:
    case Item::RangeEnd: cp.currentTime = d_.playback.time + 5.0 * e.delta; break;
    default: break;
    }
    update();
    return true;
}

// ---- keyboard ---------------------------------------------------------------------

Rect PanelView::rectOf(const Layout& l, Item item) {
    switch (item) {
    case Item::Track: return l.track;
    case Item::Stop: return l.stop;
    case Item::Prev: return l.prev;
    case Item::Play: return l.play;
    case Item::Next: return l.next;
    case Item::Ranges: return l.ranges;
    case Item::MarkStart: return l.markStart;
    case Item::MarkEnd: return l.markEnd;
    case Item::PrevRange: return l.prevRange;
    case Item::NextRange: return l.nextRange;
    case Item::DeleteRange: return l.deleteRange;
    case Item::SoloRange: return l.soloRange;
    case Item::Repeat: return l.repeat;
    case Item::Speed: return l.speed;
    case Item::Mute: return l.mute;
    case Item::Volume: return l.volume;
    case Item::Fullscreen: return l.fullscreen;
    default: return {};
    }
}

std::vector<Item> PanelView::focusOrder(const Layout& l) const {
    std::vector<Item> out;
    if (!available())
        return out;
    for (Item it : {Item::Track, Item::MarkStart, Item::MarkEnd, Item::PrevRange, Item::NextRange, Item::DeleteRange, Item::SoloRange,
                    Item::Stop, Item::Prev, Item::Play, Item::Next, Item::Ranges, Item::Repeat, Item::Speed, Item::Mute,
                    Item::Volume, Item::Fullscreen})
        if (rectOf(l, it).valid() && (it != Item::Track || allowSeek))
            out.push_back(it);
    return out;
}

void PanelView::focusIn(FocusReason reason) {
    if (reason != FocusReason::Tab && reason != FocusReason::Backtab)
        return;
    const std::vector<Item> order = focusOrder(layout());
    if (order.empty())
        return;
    focus_ = reason == FocusReason::Tab ? order.front() : order.back();
    lastActivity_ = d_.now();
    update();
    d_.requestUpdate();
}

void PanelView::focusOut() {
    if (focus_ == Item::None)
        return;
    focus_ = Item::None;
    update();
    d_.requestUpdate();
}

bool PanelView::key(const KeyEvent& e, bool apply) {
    const bool shift = hasModifier(e.modifiers, Modifiers::Shift);
    if (hasModifier(e.modifiers, Modifiers::Ctrl) || hasModifier(e.modifiers, Modifiers::Alt) || hasModifier(e.modifiers, Modifiers::AltGr))
        return false;
    ControlPanel& cp = d_.box.controlPanel;
    const std::vector<Item> order = focusOrder(layout());
    auto pos = std::find(order.begin(), order.end(), focus_);
    if (focus_ != Item::None && pos == order.end()) { // the control disappeared
        if (apply)
            focus_ = Item::None;
        pos = order.end();
    }
    if (focus_ == Item::None || pos == order.end())
        return false; // not the panel's: the hotkeys (Escape leaves fullscreen there)
    auto done = [&] {
        lastActivity_ = d_.now();
        update();
        d_.requestUpdate();
        return true;
    };
    switch (e.key) {
    case Key::Tab: {
        const auto i = pos - order.begin() + (shift ? -1 : 1);
        if (i < 0 || i >= static_cast<std::ptrdiff_t>(order.size())) {
            if (apply) { // out of the panel: the adapter moves the focus on
                focus_ = Item::None;
                update();
                d_.requestUpdate();
            }
            return false;
        }
        if (apply)
            focus_ = order[static_cast<std::size_t>(i)];
        return !apply || done();
    }
    case Key::Escape:
        if (apply)
            focus_ = Item::None;
        return !apply || done();
    case Key::Enter:
    case Key::Space:
        if (apply) {
            if (focus_ == Item::Track)
                cp.togglePlay();
            else if (focus_ == Item::Volume)
                cp.muted = !d_.playback.muted;
            else
                activate(focus_);
        }
        return !apply || done();
    case Key::Left:
    case Key::Right: {
        const double dir = e.key == Key::Right ? 1.0 : -1.0;
        if (!apply)
            return true;
        switch (focus_) {
        case Item::Track:
            if (shift) {
                if (dir > 0)
                    cp.nextFrame();
                else
                    cp.prevFrame();
            } else {
                cp.currentTime = d_.playback.time + 5.0 * dir;
            }
            break;
        case Item::Volume: cp.volume = d_.playback.volume + 5.0 * dir; break;
        case Item::Speed: cp.speed = std::round((d_.playback.speed + 0.1 * dir) * 10.0) / 10.0; break;
        default: { // a button: the neighbour, like a toolbar
            const auto i = pos - order.begin() + static_cast<std::ptrdiff_t>(dir);
            if (i >= 0 && i < static_cast<std::ptrdiff_t>(order.size()))
                focus_ = order[static_cast<std::size_t>(i)];
            break;
        }
        }
        return done();
    }
    case Key::Up:
    case Key::Down: {
        if (focus_ != Item::Volume && focus_ != Item::Speed && focus_ != Item::Mute)
            return false;
        if (!apply)
            return true;
        const double dir = e.key == Key::Up ? 1.0 : -1.0;
        if (focus_ == Item::Speed)
            cp.speed = std::round((d_.playback.speed + 0.1 * dir) * 10.0) / 10.0;
        else
            cp.volume = d_.playback.volume + 5.0 * dir;
        return done();
    }
    case Key::Home:
    case Key::End: {
        if (focus_ != Item::Track && focus_ != Item::Volume && focus_ != Item::Speed)
            return false;
        if (!apply)
            return true;
        const bool end = e.key == Key::End;
        if (focus_ == Item::Track)
            cp.currentTime = end ? d_.playback.duration : 0.0;
        else if (focus_ == Item::Volume)
            cp.volume = end ? 100.0 : 0.0;
        else
            cp.speed = end ? 5.0 : 0.1;
        return done();
    }
    case Key::PageUp:
    case Key::PageDown:
        if (focus_ != Item::Track)
            return false;
        if (apply)
            cp.currentTime = d_.playback.time + (e.key == Key::PageUp ? 60.0 : -60.0);
        return !apply || done();
    default: return false;
    }
}

void PanelView::mouseLeave() {
    mouseInside_ = false;
    if (hover_ != Item::None) {
        hover_ = Item::None;
        d_.requestUpdate();
    }
    overPanel_ = false;
    if (pressed_ == Item::None)
        lastActivity_ = -1e9; // hide soon while playing
    update();
}

std::string PanelView::timeText() const {
    const bool hours = d_.playback.duration >= 3600;
    return formatTime(d_.playback.time, hours, false) + " / " + formatTime(d_.playback.duration, hours, false);
}

// ---- drawing --------------------------------------------------------------------

RectF PanelView::area() const {
    if (!available())
        return {};
    const Rect& p = layout().panel;
    return {p.x, p.y, p.w, p.h};
}

void PanelView::render(const RenderTarget& target) {
    drawnKey_ = displayKey();
    if (visible_ <= 0.0 || opacity <= 0.0 || !available() || !target.data)
        return;
    // the content key: what is drawn, without the fade (applied when compositing)
    const Layout l = layout();
    const int bx = static_cast<int>(std::floor(l.panel.x)), by = static_cast<int>(std::floor(l.panel.y - 36 * l.u));
    const int bw = static_cast<int>(std::ceil(l.panel.x + l.panel.w)) - bx, bh = static_cast<int>(std::ceil(l.panel.y + l.panel.h)) - by;
    const long key = contentKey();
    if (key != cacheKey_ || bw != cacheW_ || bh != cacheH_ || bx != cacheX_ || by != cacheY_) {
        const std::size_t bytes = static_cast<std::size_t>(bw) * static_cast<std::size_t>(bh) * 4u;
        if (bw != cacheW_ || bh != cacheH_ || bx != cacheX_ || by != cacheY_ || background_.size() != bytes) {
            background_.assign(bytes, 0); // the glass background only changes with the geometry
            Canvas bg({background_.data(), bw, bh, bw * 4}, 1.0, bx, by);
            const Rect& P = l.panel;
            bg.fillGradient(roundRect(P.x, P.y, P.w, P.h, 10 * l.u), Color::fromRgba(46, 50, 57, 232), Color::fromRgba(16, 18, 21, 242), P.y,
                            P.y + P.h);
            bg.stroke(roundRect(P.x + 0.5, P.y + 0.5, P.w - 1, P.h - 1, 10 * l.u), 1.0, Color::fromRgba(255, 255, 255, 30), false);
        }
        cache_ = background_;
        draw({cache_.data(), bw, bh, bw * 4}, bx, by);
        cacheKey_ = key;
        cacheX_ = bx;
        cacheY_ = by;
        cacheW_ = bw;
        cacheH_ = bh;
    }
    // composite: premultiplied buffer over the target, scaled by the fade
    const auto a = static_cast<std::uint32_t>(std::lround(std::clamp(alpha(), 0.0, 1.0) * 256));
    for (int y = std::max(0, -by); y < bh && by + y < target.height; ++y) {
        const std::uint8_t* src = cache_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(bw) * 4u;
        std::uint8_t* dst = target.data + static_cast<std::size_t>(by + y) * static_cast<std::size_t>(target.stride);
        for (int x = std::max(0, -bx); x < bw && bx + x < target.width; ++x) {
            const std::uint8_t* s = src + static_cast<std::size_t>(x) * 4u;
            if (s[3] == 0)
                continue;
            std::uint8_t* d = dst + static_cast<std::size_t>(bx + x) * 4u;
            const std::uint32_t sa = (s[3] * a) >> 8, inv = 255u - sa;
            for (int k = 0; k < 4; ++k)
                d[k] = static_cast<std::uint8_t>(((s[k] * a) >> 8) + (d[k] * inv + 127u) / 255u);
        }
    }
    drawHoverPreview(target, l);
}

// the frame under the pointer, above the time bubble (controlPanel.hoverPreview)
void PanelView::drawHoverPreview(const RenderTarget& target, const Layout& l) {
    const bool onTrack = hover_ == Item::Track || hover_ == Item::RangeStart || hover_ == Item::RangeEnd || pressed_ == Item::Track ||
                         pressed_ == Item::RangeStart || pressed_ == Item::RangeEnd;
    if (!hoverPreview || !onTrack || !mouseInside_ || alpha() <= 0.0) {
        previewStaleSince_ = -1.0; // (a new hover starts its own wait; the last wait time stays)
        previewWaiting_ = false;
        return;
    }
    const double u = l.u;
    const Size doc = d_.contentSize();
    if (doc.isEmpty())
        return;
    // the size: hoverPreviewWidth wide, portrait pictures at most that high
    double w = hoverPreviewWidth * u, h = w * doc.height / doc.width;
    if (h > w) {
        h = w;
        w = h * doc.width / doc.height;
    }
    const int pw = std::max(1, static_cast<int>(std::lround(w))), ph = std::max(1, static_cast<int>(std::lround(h)));
    const double t = timeAt(pressed_ == Item::None ? mouse_.x : std::clamp(mouse_.x, l.track.x, l.track.x + l.track.w));
    const Image* pic = d_.hoverPreviewPicture(t, pw);
    // is it the picture for the pointer? (the loading indicator)
    const double now = d_.now();
    if (d_.hoverPictureFresh) {
        if (previewStaleSince_ >= 0)
            previewLastWait_ = now - previewStaleSince_;
        previewStaleSince_ = -1.0;
    } else if (previewStaleSince_ < 0) {
        previewStaleSince_ = now;
    }
    const bool stale = previewStaleSince_ >= 0;
    previewWaiting_ = stale && (previewLastWait_ > 1.0 || now - previewStaleSince_ > 0.3);
    if (stale && !previewWaiting_)
        d_.box.onTickRequest.notify(); // (ticks until the indicator is due)
    const Rect& P = l.panel;
    const double bottom = P.y - 30 * u; // above the time bubble
    const double x0 = std::clamp(mouse_.x - pw / 2.0, P.x, P.x + P.w - pw), y0 = bottom - ph;
    const double alphaF = std::clamp(alpha(), 0.0, 1.0);
    Canvas cv(target, alphaF);
    if (!pic || pic->isNull()) { // nothing yet: an empty frame, the indicator once it is due
        if (!previewWaiting_)
            return;
        cv.fill(roundRect(x0 - 3 * u, y0 - 3 * u, pw + 6 * u, ph + 6 * u, 5 * u), Color::fromRgba(10, 12, 14, 215));
        drawSpinner(cv, x0 + pw / 2.0, y0 + ph / 2.0, u, now);
        return;
    }
    cv.fill(roundRect(x0 - 3 * u, y0 - 3 * u, pw + 6 * u, ph + 6 * u, 5 * u), Color::fromRgba(10, 12, 14, 215));
    // the picture itself (premultiplied over, scaled by the fade)
    const int ix = static_cast<int>(std::lround(x0)), iy = static_cast<int>(std::lround(y0));
    const auto a = static_cast<std::uint32_t>(std::lround(alphaF * 256));
    const int rows = std::min(ph, pic->height()), cols = std::min(pw, pic->width());
    for (int y = std::max(0, -iy); y < rows && iy + y < target.height; ++y) {
        const std::uint8_t* src = pic->scanLine(y);
        std::uint8_t* dst = target.data + static_cast<std::size_t>(iy + y) * static_cast<std::size_t>(target.stride);
        for (int x = std::max(0, -ix); x < cols && ix + x < target.width; ++x) {
            const std::uint8_t* s = src + static_cast<std::size_t>(x) * 4u;
            std::uint8_t* d = dst + static_cast<std::size_t>(ix + x) * 4u;
            const std::uint32_t sa = (s[3] * a) >> 8, inv = 255u - sa;
            for (int k = 0; k < 4; ++k)
                d[k] = static_cast<std::uint8_t>(((s[k] * a) >> 8) + (d[k] * inv + 127u) / 255u);
        }
    }
    cv.stroke(roundRect(ix - 0.5, iy - 0.5, cols + 1.0, rows + 1.0, 2 * u), 1.0, Color::fromRgba(255, 255, 255, 60), false);
    if (previewWaiting_) { // an older picture: dimmed, the indicator on top
        cv.fill(roundRect(ix, iy, cols, rows, 2 * u), Color::fromRgba(0, 0, 0, 110));
        drawSpinner(cv, ix + cols / 2.0, iy + rows / 2.0, u, now);
    }
}

// a turning arc (about one turn per second)
void PanelView::drawSpinner(Canvas& cv, double cx, double cy, double u, double now) {
    const double r = 9 * u, pi = 3.14159265358979323846;
    const double start = std::fmod(now, 1.0) * 2 * pi;
    VectorPath ring;
    for (int i = 0; i <= 24; ++i) {
        const double a = start + i * (1.5 * pi / 24);
        const double x = cx + r * std::cos(a), y = cy + r * std::sin(a);
        if (i == 0)
            ring.moveTo(x, y);
        else
            ring.lineTo(x, y);
    }
    VectorPath track;
    track.addEllipse({cx - r, cy - r, 2 * r, 2 * r});
    cv.stroke(track, 2.6 * u, Color::fromRgba(255, 255, 255, 50), false);
    cv.stroke(ring, 2.6 * u, Color::fromRgb(90, 170, 255));
}

void PanelView::draw(const RenderTarget& target, double ox, double oy) const {
    const Layout l = layout();
    const double u = l.u;
    Canvas cv(target, 1.0, ox, oy);
    const auto& pb = d_.playback;
    const Rect& P = l.panel;

    // (the dark glass background comes from background_)

    // timeline
    const Rect& T = l.track;
    const double ty = T.y + 8 * u;
    const bool trackActive = hover_ == Item::Track || hover_ == Item::RangeStart || hover_ == Item::RangeEnd ||
                             pressed_ == Item::Track || pressed_ == Item::RangeStart || pressed_ == Item::RangeEnd;
    const double bh = (trackActive ? 6 : 4) * u;
    auto xOf = [&](double t) { return T.x + T.w * std::clamp(pb.duration > 0 ? t / pb.duration : 0.0, 0.0, 1.0); };
    cv.fill(roundRect(T.x, ty - bh / 2, T.w, bh, bh / 2), Color::fromRgba(255, 255, 255, 60));
    for (std::size_t i = 0; i < pb.ranges.size(); ++i) {
        const double x0 = xOf(d_.rangeStart(i)), x1 = xOf(d_.rangeEnd(i));
        const bool sel = static_cast<int>(i) == pb.selectedRange && pb.rangesEnabled;
        const bool dimmed = d_.soloRange() && !sel; // only the selected one plays
        cv.fill(roundRect(x0, ty - bh / 2 - 2 * u, std::max(x1 - x0, 2 * u), bh + 4 * u, 2 * u),
                !pb.rangesEnabled || dimmed ? kRangeOff : sel ? kRangeSelected : kRange);
        if (sel)
            cv.stroke(roundRect(x0 - 0.5 * u, ty - bh / 2 - 2.5 * u, std::max(x1 - x0, 2 * u) + 1 * u, bh + 5 * u, 2.5 * u), 1.2 * u,
                      Color::fromRgba(255, 255, 255, 200), false);
    }
    const double px = xOf(pb.time);
    if (px > T.x)
        cv.fillGradient(roundRect(T.x, ty - bh / 2, px - T.x, bh, bh / 2), Color::fromRgb(120, 196, 255), Color::fromRgb(31, 122, 224), ty - bh / 2,
                        ty + bh / 2);
    if (trackActive && allowTimeRangeEdit && d_.rangesActive())
        for (std::size_t i = 0; i < pb.ranges.size(); ++i)
            for (double x : {xOf(d_.rangeStart(i)), xOf(d_.rangeEnd(i))})
                cv.fill(roundRect(x - 1.5 * u, ty - 7 * u, 3 * u, 14 * u, 1.5 * u), Color::fromRgb(255, 190, 80));
    const double thumb = (trackActive ? 6.5 : 4.5) * u;
    cv.fill(circle(px, ty + 0.6 * u, thumb + 0.8 * u), Color::fromRgba(0, 0, 0, 70)); // soft shadow
    cv.fill(circle(px, ty, thumb), Color::fromRgb(255, 255, 255));

    // the time under the pointer while on the timeline
    if (trackActive) {
        const double t = timeAt(pressed_ == Item::None ? mouse_.x : std::clamp(mouse_.x, T.x, T.x + T.w));
        const std::string s = formatTime(t, pb.duration >= 3600, true);
        const double size = 11.5 * u, w = Canvas::textWidth(s, size) + 12 * u, h = 20 * u;
        const double bx = std::clamp(mouse_.x - w / 2, P.x, P.x + P.w - w), by = P.y - h - 6 * u;
        cv.fill(roundRect(bx, by, w, h, 5 * u), Color::fromRgba(10, 12, 14, 215));
        VectorPath tip;
        const double tx = std::clamp(mouse_.x, bx + 6 * u, bx + w - 6 * u);
        tip.addPolygon({{tx - 5 * u, by + h}, {tx + 5 * u, by + h}, {tx, by + h + 5 * u}});
        cv.fill(tip, Color::fromRgba(10, 12, 14, 215));
        cv.text(s, bx + 6 * u, by + 14.5 * u, size, Color::fromRgb(245, 246, 248));
    }

    // a round hover / press highlight behind small buttons
    auto highlight = [&](const Rect& r, Item item) {
        if (!r.valid())
            return;
        if (pressed_ == item)
            cv.fill(roundRect(r.x + 1 * u, r.y + 1 * u, r.w - 2 * u, r.h - 2 * u, r.h / 2), Color::fromRgba(255, 255, 255, 50));
        else if (hover_ == item)
            cv.fill(roundRect(r.x + 1 * u, r.y + 1 * u, r.w - 2 * u, r.h - 2 * u, r.h / 2), Color::fromRgba(255, 255, 255, 28));
    };

    // stop, frame back, play/pause, frame forward
    highlight(l.stop, Item::Stop);
    cv.fill(roundRect(l.stop.cx() - 5 * u, l.stop.cy() - 5 * u, 10 * u, 10 * u, 1.5 * u), kIcon);
    highlight(l.prev, Item::Prev);
    if (l.prev.valid()) {
        const double x = l.prev.cx(), y = l.prev.cy();
        VectorPath p;
        p.addRoundedRect({x - 7 * u, y - 6 * u, 2.4 * u, 12 * u}, 0.8 * u);
        p.addPolygon({{x + 6 * u, y - 6 * u}, {x - 3.5 * u, y}, {x + 6 * u, y + 6 * u}});
        cv.fill(p, kIcon);
    }
    highlight(l.next, Item::Next);
    if (l.next.valid()) {
        const double x = l.next.cx(), y = l.next.cy();
        VectorPath p;
        p.addRoundedRect({x + 4.6 * u, y - 6 * u, 2.4 * u, 12 * u}, 0.8 * u);
        p.addPolygon({{x - 6 * u, y - 6 * u}, {x + 3.5 * u, y}, {x - 6 * u, y + 6 * u}});
        cv.fill(p, kIcon);
    }
    {
        const Rect& r = l.play;
        const double x = r.cx(), y = r.cy(), rad = r.w / 2;
        const bool down = pressed_ == Item::Play, hot = hover_ == Item::Play;
        cv.fill(circle(x, y + 1 * u, rad + 1 * u), Color::fromRgba(0, 0, 0, 80));
        cv.fillGradient(circle(x, y, rad), down ? Color::fromRgb(61, 143, 230) : hot ? Color::fromRgb(112, 188, 255) : Color::fromRgb(88, 173, 255),
                        down ? Color::fromRgb(15, 79, 168) : hot ? Color::fromRgb(30, 118, 230) : Color::fromRgb(22, 103, 209), y - rad, y + rad);
        cv.stroke(circle(x, y, rad - 0.5 * u), 1.0 * u, Color::fromRgba(255, 255, 255, 90), false);
        VectorPath icon;
        if (pb.playing) {
            icon.addRoundedRect({x - 6 * u, y - 7 * u, 4 * u, 14 * u}, 1 * u);
            icon.addRoundedRect({x + 2 * u, y - 7 * u, 4 * u, 14 * u}, 1 * u);
        } else {
            icon.addPolygon({{x - 4.5 * u, y - 8 * u}, {x + 8.5 * u, y}, {x - 4.5 * u, y + 8 * u}});
        }
        cv.fill(icon, Color::fromRgb(255, 255, 255));
    }

    // time
    if (l.time.valid()) {
        const bool hours = pb.duration >= 3600;
        const double size = 12.5 * u, base = l.time.cy() + 4.5 * u;
        double x = l.time.x;
        x += cv.text(formatTime(pb.time, hours, false), x, base, size, Color::fromRgb(236, 238, 241));
        cv.text(" / " + formatTime(pb.duration, hours, false), x, base, size, Color::fromRgb(150, 156, 165));
    }

    // time range editing
    auto bracket = [&](VectorPath& p, double x, double y, bool open) { // "[" (open) or "]"
        const double s = open ? 1 : -1;
        p.moveTo(x + s * 3 * u, y - 6 * u).lineTo(x, y - 6 * u).lineTo(x, y + 6 * u).lineTo(x + s * 3 * u, y + 6 * u);
    };
    const bool anySelected = pb.selectedRange >= 0;
    if (l.markStart.valid()) {
        highlight(l.markStart, Item::MarkStart);
        const double x = l.markStart.cx(), y = l.markStart.cy();
        VectorPath p;
        bracket(p, x - 3 * u, y, true);
        cv.stroke(p, 1.7 * u, kIcon);
        cv.fill(roundRect(x - 0.5 * u, y - 1.2 * u, 5.5 * u, 2.4 * u, 1 * u), kRange);
    }
    if (l.markEnd.valid()) {
        highlight(l.markEnd, Item::MarkEnd);
        const double x = l.markEnd.cx(), y = l.markEnd.cy();
        VectorPath p;
        bracket(p, x + 3 * u, y, false);
        cv.stroke(p, 1.7 * u, kIcon);
        cv.fill(roundRect(x - 5 * u, y - 1.2 * u, 5.5 * u, 2.4 * u, 1 * u), kRange);
    }
    for (const auto& [r, item, dir] : {std::tuple{&l.prevRange, Item::PrevRange, -1}, std::tuple{&l.nextRange, Item::NextRange, 1}}) {
        if (!r->valid())
            continue;
        highlight(*r, item);
        const double x = r->cx(), y = r->cy(), s = dir;
        VectorPath p; // a triangle pointing to a bracket
        bracket(p, x + s * 5 * u, y, dir < 0);
        cv.stroke(p, 1.6 * u, kIcon);
        VectorPath tri;
        tri.addPolygon({{x - s * 5 * u, y - 4.5 * u}, {x + s * 2 * u, y}, {x - s * 5 * u, y + 4.5 * u}});
        cv.fill(tri, kIcon);
    }
    if (l.deleteRange.valid()) {
        highlight(l.deleteRange, Item::DeleteRange);
        const double x = l.deleteRange.cx(), y = l.deleteRange.cy(), a = 4.5 * u;
        VectorPath p;
        p.moveTo(x - a, y - a).lineTo(x + a, y + a);
        p.moveTo(x - a, y + a).lineTo(x + a, y - a);
        cv.stroke(p, 1.8 * u, anySelected ? kIcon : Color::fromRgba(232, 234, 237, 90));
    }
    if (l.soloRange.valid()) {
        highlight(l.soloRange, Item::SoloRange);
        const double x = l.soloRange.cx(), y = l.soloRange.cy();
        const Color c = pb.selectedOnly ? kAccent : kIcon;
        VectorPath p;
        bracket(p, x - 6 * u, y, true);
        bracket(p, x + 6 * u, y, false);
        cv.stroke(p, 1.6 * u, c);
        cv.fill(circle(x, y, 2.6 * u), c);
    }

    // right cluster
    if (l.ranges.valid()) {
        highlight(l.ranges, Item::Ranges);
        const double x = l.ranges.cx(), y = l.ranges.cy();
        const Color c = pb.rangesEnabled ? kAccent : kIcon;
        VectorPath br;
        br.moveTo(x - 4 * u, y - 6 * u).lineTo(x - 7 * u, y - 6 * u).lineTo(x - 7 * u, y + 6 * u).lineTo(x - 4 * u, y + 6 * u);
        br.moveTo(x + 4 * u, y - 6 * u).lineTo(x + 7 * u, y - 6 * u).lineTo(x + 7 * u, y + 6 * u).lineTo(x + 4 * u, y + 6 * u);
        cv.stroke(br, 1.7 * u, c);
        cv.fill(roundRect(x - 3.5 * u, y - 1.5 * u, 7 * u, 3 * u, 1 * u), c);
    }
    if (l.repeat.valid()) {
        highlight(l.repeat, Item::Repeat);
        const double x = l.repeat.cx(), y = l.repeat.cy();
        const Color c = pb.repeat ? kAccent : kIcon;
        VectorPath s;
        s.moveTo(x - 7 * u, y + 1.5 * u).lineTo(x - 7 * u, y - 4 * u).lineTo(x + 4 * u, y - 4 * u);
        s.moveTo(x + 7 * u, y - 1.5 * u).lineTo(x + 7 * u, y + 4 * u).lineTo(x - 4 * u, y + 4 * u);
        cv.stroke(s, 1.7 * u, c);
        VectorPath a;
        a.addPolygon({{x + 3.5 * u, y - 7.5 * u}, {x + 8 * u, y - 4 * u}, {x + 3.5 * u, y - 0.5 * u}});
        a.addPolygon({{x - 3.5 * u, y + 0.5 * u}, {x - 8 * u, y + 4 * u}, {x - 3.5 * u, y + 7.5 * u}});
        cv.fill(a, c);
    }
    if (l.speed.valid()) {
        highlight(l.speed, Item::Speed);
        const std::string s = formatSpeed(pb.speed);
        const double size = 12 * u, w = Canvas::textWidth(s, size);
        cv.text(s, l.speed.cx() - w / 2, l.speed.cy() + 4.3 * u, size, std::abs(pb.speed - 1.0) > 1e-9 ? kAccent : kIcon);
    }
    if (l.mute.valid()) {
        highlight(l.mute, Item::Mute);
        const double x = l.mute.cx() - 2.5 * u, y = l.mute.cy();
        VectorPath body;
        body.addPolygon({{x - 6 * u, y - 3 * u}, {x - 2.5 * u, y - 3 * u}, {x + 2 * u, y - 7 * u}, {x + 2 * u, y + 7 * u}, {x - 2.5 * u, y + 3 * u},
                         {x - 6 * u, y + 3 * u}});
        cv.fill(body, kIcon);
        VectorPath w;
        if (pb.muted || pb.volume <= 0) {
            w.moveTo(x + 5 * u, y - 3 * u).lineTo(x + 10 * u, y + 3 * u);
            w.moveTo(x + 5 * u, y + 3 * u).lineTo(x + 10 * u, y - 3 * u);
        } else {
            w.moveTo(x + 4.5 * u, y - 3.5 * u).quadTo(x + 7 * u, y, x + 4.5 * u, y + 3.5 * u);
            if (pb.volume >= 50)
                w.moveTo(x + 7 * u, y - 6.5 * u).quadTo(x + 11.5 * u, y, x + 7 * u, y + 6.5 * u);
        }
        cv.stroke(w, 1.6 * u, kIcon);
    }
    if (l.volume.valid()) {
        const Rect& r = l.volume;
        const double pad = 6 * u, x0 = r.x + pad, x1 = r.x + r.w - pad, y = r.cy(), h = 4 * u;
        const double vx = x0 + (x1 - x0) * std::clamp(pb.volume / 100.0, 0.0, 1.0);
        cv.fill(roundRect(x0, y - h / 2, x1 - x0, h, h / 2), Color::fromRgba(255, 255, 255, 60));
        if (vx > x0)
            cv.fill(roundRect(x0, y - h / 2, vx - x0, h, h / 2), pb.muted ? Color::fromRgb(140, 146, 155) : kAccent);
        const bool hot = hover_ == Item::Volume || pressed_ == Item::Volume;
        cv.fill(circle(vx, y, (hot ? 6.5 : 5.5) * u), Color::fromRgb(255, 255, 255));
    }
    if (l.fullscreen.valid()) {
        highlight(l.fullscreen, Item::Fullscreen);
        const double x = l.fullscreen.cx(), y = l.fullscreen.cy(), a = 7 * u, b = 3 * u;
        VectorPath c;
        if (!d_.fullscreen) {
            c.moveTo(x - a, y - b).lineTo(x - a, y - a).lineTo(x - b, y - a);
            c.moveTo(x + b, y - a).lineTo(x + a, y - a).lineTo(x + a, y - b);
            c.moveTo(x + a, y + b).lineTo(x + a, y + a).lineTo(x + b, y + a);
            c.moveTo(x - b, y + a).lineTo(x - a, y + a).lineTo(x - a, y + b);
        } else {
            c.moveTo(x - a, y - b).lineTo(x - b, y - b).lineTo(x - b, y - a);
            c.moveTo(x + b, y - a).lineTo(x + b, y - b).lineTo(x + a, y - b);
            c.moveTo(x + a, y + b).lineTo(x + b, y + b).lineTo(x + b, y + a);
            c.moveTo(x - b, y + a).lineTo(x - b, y + b).lineTo(x - a, y + b);
        }
        cv.stroke(c, 1.8 * u, kIcon);
    }
    // the keyboard focus ring
    if (focus_ != Item::None) { // light, with a little gap around the control (visible on the blue play button too)
        const Rect r = rectOf(l, focus_);
        const double g = focus_ == Item::Track ? 3 * u : 2.5 * u;
        if (r.valid())
            cv.stroke(roundRect(r.x - g, r.y - g, r.w + 2 * g, r.h + 2 * g, focus_ == Item::Play ? r.h / 2 + g : 7 * u), 1.6 * u,
                      Color::fromRgba(255, 255, 255, 225), false);
    }
}

} // namespace lmb::detail::panel
