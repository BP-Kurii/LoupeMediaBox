#pragma once

// Keyboard shortcuts (`box.hotkeys`): actions bound to key combinations,
//
//   box.hotkeys.zoomIn = Key::Plus | Modifiers::Ctrl;
//   box.hotkeys.toggleFullscreen = {Key::F, Key::F11};   // several per action
//   box.hotkeys.panUp = Shortcut();                      // unbound
//
// The adapter forwards key presses while the box has the keyboard focus
// (processKeyPress). The built-in panel gets them first while one of its
// controls has the focus; then the hotkeys. With `windowWide` the Qt adapters
// also forward the keys of the whole window (not while a text field has the
// focus). A combination matches when the key and exactly the modifiers are
// pressed. An action that can't do anything right now (seeking without
// media, panning an image that is fully in view) doesn't use the key, so the
// adapter passes it on. Key repeat repeats zoom, pan, seek and volume only.
//
// Defaults (resetToDefaults()):
//   zoomIn +   zoomOut -   zoomOriginal 1   zoomFit 0   zoomFill (none)
//   panUp/Down/Left/Right Ctrl+arrows
//   playPause Space, media play/pause   nextFrame .   prevFrame ,
//   seekForward Right   seekBackward Left   goToBeginning Home   goToEnd End
//   volumeUp Up, media volume up   volumeDown Down, media volume down   mute M, media mute
//   toggleMinimap N   toggleFullscreen F, F11   exitFullscreen Escape
// Escape leaves fullscreen even when exitFullscreen is unbound, unless
// another action uses Escape.

#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "lmb/export.h"
#include "lmb/input.h"
#include "lmb/property.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

struct KeyCombo {
    Key key = Key::Unknown;
    Modifiers modifiers = Modifiers::None;

    constexpr KeyCombo() = default;
    constexpr KeyCombo(Key k, Modifiers m = Modifiers::None) : key(k), modifiers(m) {} // NOLINT: Key -> KeyCombo on purpose
    constexpr bool isValid() const { return key != Key::Unknown; }
    friend constexpr bool operator==(const KeyCombo&, const KeyCombo&) = default;
};

constexpr KeyCombo operator|(Key k, Modifiers m) { return {k, m}; }
constexpr KeyCombo operator|(KeyCombo c, Modifiers m) { return {c.key, c.modifiers | m}; }

// The key combinations of one action (empty = unbound).
class LMB_API Shortcut {
public:
    Shortcut() = default;
    Shortcut(Key key) : Shortcut(KeyCombo(key)) {}                  // NOLINT: implicit on purpose
    Shortcut(KeyCombo combo);                                       // NOLINT
    Shortcut(std::initializer_list<KeyCombo> combos);
    explicit Shortcut(std::vector<KeyCombo> combos);

    const std::vector<KeyCombo>& combos() const { return combos_; }
    bool isEmpty() const { return combos_.empty(); }
    bool contains(KeyCombo c) const;
    friend bool operator==(const Shortcut&, const Shortcut&) = default;

private:
    std::vector<KeyCombo> combos_; // valid ones, no duplicates
};

enum class HotkeyAction : std::uint8_t {
    ZoomIn, ZoomOut, ZoomOriginal, ZoomFit, ZoomFill,
    PanUp, PanDown, PanLeft, PanRight,
    PlayPause, NextFrame, PrevFrame, SeekForward, SeekBackward, GoToBeginning, GoToEnd,
    VolumeUp, VolumeDown, Mute,
    ShowMinimap, HideMinimap, ToggleMinimap,
    ToggleFullscreen, ExitFullscreen,
    ToggleDocks,       // all dock areas out of the way and back (docks.toggleAll), default Tab
    MarkTimeRangeStart, MarkTimeRangeEnd,       // I, O: a range from / to the current time
    PrevTimeRange, NextTimeRange,               // Page Up / Page Down: select and jump
    RemoveTimeRange,                            // Delete: the selected range
    ToggleSelectedTimeRangeOnly,                // (unbound) play only the selected range
    Count
};

// The camelCase name of an action ("zoomIn"), "" for invalid values.
LMB_API const char* hotkeyActionName(HotkeyAction action);

class LMB_API Hotkeys {
public:
    Hotkeys(const Hotkeys&) = delete;
    Hotkeys& operator=(const Hotkeys&) = delete;

    Property<bool> enabled;          // default true
    Property<bool> windowWide;       // Qt adapters: keys of the whole window, default false
    Property<double> panStep;        // logical pixels per pan key press, default 50
    Property<double> seekStep;       // seconds per seek key press, default 10
    Property<double> volumeStep;     // percent per volume key press, default 5

    // One property per action.
    Property<Shortcut> zoomIn, zoomOut, zoomOriginal, zoomFit, zoomFill;
    Property<Shortcut> panUp, panDown, panLeft, panRight;
    Property<Shortcut> playPause, nextFrame, prevFrame, seekForward, seekBackward, goToBeginning, goToEnd;
    Property<Shortcut> volumeUp, volumeDown, mute;
    Property<Shortcut> showMinimap, hideMinimap, toggleMinimap;
    Property<Shortcut> toggleFullscreen, exitFullscreen;
    Property<Shortcut> toggleDocks;
    Property<Shortcut> markTimeRangeStart, markTimeRangeEnd, prevTimeRange, nextTimeRange, removeTimeRange, toggleSelectedTimeRangeOnly;

    // The same by action value (C API, loops over all actions).
    const Shortcut& shortcut(HotkeyAction action) const;
    void setShortcut(HotkeyAction action, const Shortcut& shortcut);

    void resetToDefaults();
    void clear();                    // unbinds every action

    // The action a key combination triggers (the first one when there are
    // conflicts), HotkeyAction::Count if none.
    HotkeyAction actionFor(KeyCombo combo) const;
    // Combinations bound to more than one action: (combination, actions).
    std::vector<std::pair<KeyCombo, std::vector<HotkeyAction>>> conflicts() const;

    // Runs an action as if its key was pressed (with onBeforeHotkey/onHotkey);
    // false when it was canceled or can't do anything right now.
    bool trigger(HotkeyAction action);

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Hotkeys(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
