// Keyboard shortcuts (lmb/hotkeys.h): bindings, matching and the actions.

#include <algorithm>
#include <cmath>

#include "box_impl.h"

namespace lmb {

// ---- Shortcut -------------------------------------------------------------------

Shortcut::Shortcut(KeyCombo combo) {
    if (combo.isValid())
        combos_.push_back(combo);
}

Shortcut::Shortcut(std::initializer_list<KeyCombo> combos) : Shortcut(std::vector<KeyCombo>(combos)) {}

Shortcut::Shortcut(std::vector<KeyCombo> combos) {
    for (const KeyCombo& c : combos)
        if (c.isValid() && !contains(c))
            combos_.push_back(c);
}

bool Shortcut::contains(KeyCombo c) const { return std::find(combos_.begin(), combos_.end(), c) != combos_.end(); }

const char* hotkeyActionName(HotkeyAction a) {
    static const char* const names[] = {"zoomIn",        "zoomOut",      "zoomOriginal", "zoomFit",       "zoomFill",    "panUp",
                                        "panDown",       "panLeft",      "panRight",     "playPause",     "nextFrame",   "prevFrame",
                                        "seekForward",   "seekBackward", "goToBeginning", "goToEnd",      "volumeUp",    "volumeDown",
                                        "mute",          "showMinimap",  "hideMinimap",  "toggleMinimap", "toggleFullscreen",
                                        "exitFullscreen", "toggleDocks",
                                        "markTimeRangeStart", "markTimeRangeEnd", "prevTimeRange", "nextTimeRange", "removeTimeRange",
                                        "toggleSelectedTimeRangeOnly"};
    static_assert(sizeof names / sizeof names[0] == static_cast<std::size_t>(HotkeyAction::Count));
    const auto i = static_cast<std::size_t>(a);
    return i < static_cast<std::size_t>(HotkeyAction::Count) ? names[i] : "";
}

namespace detail {

namespace {
using A = HotkeyAction;
constexpr Modifiers kCtrl = Modifiers::Ctrl;

bool repeats(A a) {
    switch (a) {
    case A::ZoomIn: case A::ZoomOut: case A::PanUp: case A::PanDown: case A::PanLeft: case A::PanRight:
    case A::NextFrame: case A::PrevFrame: case A::SeekForward: case A::SeekBackward: case A::VolumeUp: case A::VolumeDown:
        return true;
    default:
        return false;
    }
}
} // namespace

void BoxImpl::resetHotkeys() {
    auto& b = hotkeys.bindings;
    for (Shortcut& s : b)
        s = Shortcut();
    auto set = [&](A a, Shortcut s) { b[static_cast<std::size_t>(a)] = std::move(s); };
    set(A::ZoomIn, Key::Plus);
    set(A::ZoomOut, Key::Minus);
    set(A::ZoomOriginal, Key::Digit1);
    set(A::ZoomFit, Key::Digit0);
    set(A::PanUp, Key::Up | kCtrl);
    set(A::PanDown, Key::Down | kCtrl);
    set(A::PanLeft, Key::Left | kCtrl);
    set(A::PanRight, Key::Right | kCtrl);
    set(A::PlayPause, {Key::Space, Key::MediaPlayPause});
    set(A::NextFrame, Key::Period);
    set(A::PrevFrame, Key::Comma);
    set(A::SeekForward, Key::Right);
    set(A::SeekBackward, Key::Left);
    set(A::GoToBeginning, Key::Home);
    set(A::GoToEnd, Key::End);
    set(A::VolumeUp, {Key::Up, Key::VolumeUp});
    set(A::VolumeDown, {Key::Down, Key::VolumeDown});
    set(A::Mute, {Key::M, Key::VolumeMute});
    set(A::ToggleMinimap, Key::N);
    set(A::ToggleFullscreen, {Key::F, Key::F11});
    set(A::ExitFullscreen, Key::Escape);
    set(A::ToggleDocks, Key::Tab); // like Photoshop (Tab inside the focused panel still walks the panel)
    set(A::MarkTimeRangeStart, Key::I); // like video editors' in / out points
    set(A::MarkTimeRangeEnd, Key::O);
    set(A::PrevTimeRange, Key::PageUp);
    set(A::NextTimeRange, Key::PageDown);
    set(A::RemoveTimeRange, Key::Delete);
}

HotkeyAction BoxImpl::hotkeyFor(KeyCombo c) const {
    for (std::size_t i = 0; i < hotkeys.bindings.size(); ++i)
        if (hotkeys.bindings[i].contains(c))
            return static_cast<A>(i);
    return A::Count;
}

bool BoxImpl::hotkeyApplicable(HotkeyAction a) const {
    const bool content = !contentSize().isEmpty() && !viewport.isEmpty();
    const bool media = playback.duration > 0.0;
    switch (a) {
    case A::ZoomIn: case A::ZoomOut: case A::ZoomOriginal: case A::ZoomFit: case A::ZoomFill:
    case A::PanUp: case A::PanDown: case A::PanLeft: case A::PanRight:
        return content;
    case A::PlayPause: case A::NextFrame: case A::PrevFrame: case A::SeekForward: case A::SeekBackward:
    case A::GoToBeginning: case A::GoToEnd: case A::VolumeUp: case A::VolumeDown: case A::Mute:
        return media;
    case A::ShowMinimap: case A::HideMinimap: case A::ToggleMinimap:
        return true;
    case A::ToggleFullscreen:
        return allowFullscreen || fullscreen;
    case A::ExitFullscreen:
        return fullscreen;
    case A::MarkTimeRangeStart: case A::MarkTimeRangeEnd:
        return media;
    case A::PrevTimeRange: case A::NextTimeRange: case A::RemoveTimeRange: case A::ToggleSelectedTimeRangeOnly:
        return media && !playback.ranges.empty() && (a != A::RemoveTimeRange || playback.selectedRange >= 0);
    case A::ToggleDocks: // only with an area to hide (else Tab keeps moving the focus on)
        return std::any_of(docks.begin(), docks.end(), [](const DockState& s) { return s.enabled; });
    case A::Count: break;
    }
    return false;
}

bool BoxImpl::runHotkey(HotkeyAction a) {
    if (!hotkeyApplicable(a))
        return false;
    Cancelable cancel;
    box.onBeforeHotkey.notify(a, cancel);
    if (cancel.canceled())
        return false;
    LoupeMediaBox& b = box;
    ControlPanel& cp = b.controlPanel;
    const double pan = hotkeys.panStep * devicePixelRatio;
    switch (a) {
    case A::ZoomIn: b.zoom.zoomIn(); break;
    case A::ZoomOut: b.zoom.zoomOut(); break;
    case A::ZoomOriginal: b.zoom.zoomOriginal(); break;
    case A::ZoomFit: b.zoom.zoomFit(); break;
    case A::ZoomFill: b.zoom.zoomFill(); break;
    case A::PanUp: b.zoom.panBy(0, pan); break;     // the image moves down: the part above comes into view
    case A::PanDown: b.zoom.panBy(0, -pan); break;
    case A::PanLeft: b.zoom.panBy(pan, 0); break;
    case A::PanRight: b.zoom.panBy(-pan, 0); break;
    case A::PlayPause: cp.togglePlay(); break;
    case A::NextFrame: cp.nextFrame(); break;
    case A::PrevFrame: cp.prevFrame(); break;
    case A::SeekForward: cp.currentTime = std::min(playback.duration, playback.time + hotkeys.seekStep); break;
    case A::SeekBackward: cp.currentTime = std::max(0.0, playback.time - hotkeys.seekStep); break;
    case A::GoToBeginning: cp.currentTime = 0.0; break;
    case A::GoToEnd: cp.currentTime = playback.duration; break;
    case A::VolumeUp: cp.volume = std::min(100.0, playback.volume + hotkeys.volumeStep); break;
    case A::VolumeDown: cp.volume = std::max(0.0, playback.volume - hotkeys.volumeStep); break;
    case A::Mute: cp.muted = !playback.muted; break;
    case A::ShowMinimap: setMinimapVisible(true); break;
    case A::HideMinimap: setMinimapVisible(false); break;
    case A::ToggleMinimap: setMinimapVisible(!minimap.visible); break;
    case A::ToggleFullscreen: setFullscreen(!fullscreen); break;
    case A::ExitFullscreen: setFullscreen(false); break;
    case A::ToggleDocks: box.docks.toggleAll(); break;
    case A::MarkTimeRangeStart: cp.markTimeRangeStart(); break;
    case A::MarkTimeRangeEnd: cp.markTimeRangeEnd(); break;
    case A::PrevTimeRange: cp.selectPrevTimeRange(); break;
    case A::NextTimeRange: cp.selectNextTimeRange(); break;
    case A::RemoveTimeRange: cp.removeSelectedTimeRange(); break;
    case A::ToggleSelectedTimeRangeOnly: cp.playSelectedTimeRangeOnly = !playback.selectedOnly; break;
    case A::Count: return false;
    }
    box.onHotkey.notify(a);
    return true;
}

bool BoxImpl::hotkeyKey(const KeyEvent& e, bool apply) {
    const KeyCombo combo{e.key, e.modifiers};
    const A a = hotkeys.enabled ? hotkeyFor(combo) : A::Count;
    if (a == A::Count) {
        // Escape always leaves fullscreen, unless an action took Escape
        const bool escape = e.key == Key::Escape && e.modifiers == Modifiers::None && fullscreen &&
                            (!hotkeys.enabled || hotkeyFor(combo) == A::Count);
        if (escape && apply)
            setFullscreen(false);
        return escape;
    }
    if (!hotkeyApplicable(a))
        return false;
    if (!apply)
        return true;
    if (e.autoRepeat && !repeats(a))
        return true; // held Space: one toggle only
    runHotkey(a);
    return true;
}

} // namespace detail

// ---- Hotkeys --------------------------------------------------------------------

namespace {
Property<Shortcut> binding(detail::BoxImpl& d, HotkeyAction a) {
    const auto i = static_cast<std::size_t>(a);
    return Property<Shortcut>([&d, i]() -> const Shortcut& { return d.hotkeys.bindings[i]; },
                              [&d, i](const Shortcut& s) { d.hotkeys.bindings[i] = s; });
}
Property<double> step(detail::BoxImpl& d, double detail::BoxImpl::HotkeyState::*member) {
    return Property<double>([&d, member]() -> const double& { return d.hotkeys.*member; },
                            [&d, member](const double& v) {
                                if (std::isfinite(v) && v > 0)
                                    d.hotkeys.*member = v;
                            });
}
} // namespace

Hotkeys::Hotkeys(detail::BoxImpl& d)
    : enabled([&d]() -> const bool& { return d.hotkeys.enabled; }, [&d](const bool& v) { d.hotkeys.enabled = v; }),
      windowWide([&d]() -> const bool& { return d.hotkeys.windowWide; }, [&d](const bool& v) { d.hotkeys.windowWide = v; }),
      panStep(step(d, &detail::BoxImpl::HotkeyState::panStep)),
      seekStep(step(d, &detail::BoxImpl::HotkeyState::seekStep)),
      volumeStep(step(d, &detail::BoxImpl::HotkeyState::volumeStep)),
      zoomIn(binding(d, HotkeyAction::ZoomIn)),
      zoomOut(binding(d, HotkeyAction::ZoomOut)),
      zoomOriginal(binding(d, HotkeyAction::ZoomOriginal)),
      zoomFit(binding(d, HotkeyAction::ZoomFit)),
      zoomFill(binding(d, HotkeyAction::ZoomFill)),
      panUp(binding(d, HotkeyAction::PanUp)),
      panDown(binding(d, HotkeyAction::PanDown)),
      panLeft(binding(d, HotkeyAction::PanLeft)),
      panRight(binding(d, HotkeyAction::PanRight)),
      playPause(binding(d, HotkeyAction::PlayPause)),
      nextFrame(binding(d, HotkeyAction::NextFrame)),
      prevFrame(binding(d, HotkeyAction::PrevFrame)),
      seekForward(binding(d, HotkeyAction::SeekForward)),
      seekBackward(binding(d, HotkeyAction::SeekBackward)),
      goToBeginning(binding(d, HotkeyAction::GoToBeginning)),
      goToEnd(binding(d, HotkeyAction::GoToEnd)),
      volumeUp(binding(d, HotkeyAction::VolumeUp)),
      volumeDown(binding(d, HotkeyAction::VolumeDown)),
      mute(binding(d, HotkeyAction::Mute)),
      showMinimap(binding(d, HotkeyAction::ShowMinimap)),
      hideMinimap(binding(d, HotkeyAction::HideMinimap)),
      toggleMinimap(binding(d, HotkeyAction::ToggleMinimap)),
      toggleFullscreen(binding(d, HotkeyAction::ToggleFullscreen)),
      exitFullscreen(binding(d, HotkeyAction::ExitFullscreen)),
      toggleDocks(binding(d, HotkeyAction::ToggleDocks)),
      markTimeRangeStart(binding(d, HotkeyAction::MarkTimeRangeStart)),
      markTimeRangeEnd(binding(d, HotkeyAction::MarkTimeRangeEnd)),
      prevTimeRange(binding(d, HotkeyAction::PrevTimeRange)),
      nextTimeRange(binding(d, HotkeyAction::NextTimeRange)),
      removeTimeRange(binding(d, HotkeyAction::RemoveTimeRange)),
      toggleSelectedTimeRangeOnly(binding(d, HotkeyAction::ToggleSelectedTimeRangeOnly)),
      d_(d) {}

const Shortcut& Hotkeys::shortcut(HotkeyAction a) const {
    static const Shortcut none;
    const auto i = static_cast<std::size_t>(a);
    return i < d_.hotkeys.bindings.size() ? d_.hotkeys.bindings[i] : none;
}

void Hotkeys::setShortcut(HotkeyAction a, const Shortcut& s) {
    const auto i = static_cast<std::size_t>(a);
    if (i < d_.hotkeys.bindings.size())
        d_.hotkeys.bindings[i] = s;
}

void Hotkeys::resetToDefaults() { d_.resetHotkeys(); }

void Hotkeys::clear() {
    for (Shortcut& s : d_.hotkeys.bindings)
        s = Shortcut();
}

HotkeyAction Hotkeys::actionFor(KeyCombo c) const { return d_.hotkeyFor(c); }

std::vector<std::pair<KeyCombo, std::vector<HotkeyAction>>> Hotkeys::conflicts() const {
    std::vector<std::pair<KeyCombo, std::vector<HotkeyAction>>> out;
    const auto& b = d_.hotkeys.bindings;
    for (std::size_t i = 0; i < b.size(); ++i)
        for (const KeyCombo& c : b[i].combos()) {
            if (std::any_of(out.begin(), out.end(), [&](const auto& p) { return p.first == c; }))
                continue;
            std::vector<HotkeyAction> actions;
            for (std::size_t j = i; j < b.size(); ++j)
                if (b[j].contains(c))
                    actions.push_back(static_cast<HotkeyAction>(j));
            if (actions.size() > 1)
                out.emplace_back(c, std::move(actions));
        }
    return out;
}

bool Hotkeys::trigger(HotkeyAction a) { return d_.runHotkey(a); }

} // namespace lmb
