#pragma once

// Toolkit-neutral input. The host adapters (Qt6, Win32, Python) translate
// their native events into these and pass them to LoupeMediaBox::process*().

#include <cstdint>

#include "lmb/types.h"

namespace lmb {

// Modifier keys as flags. AltGr is its own flag: adapters must report AltGr
// as AltGr, not as Ctrl+Alt (Windows sends AltGr as Ctrl+Alt).
enum class Modifiers : std::uint8_t {
    None  = 0,
    Shift = 1 << 0,
    Ctrl  = 1 << 1,
    Alt   = 1 << 2,
    AltGr = 1 << 3,
};

constexpr Modifiers operator|(Modifiers a, Modifiers b) {
    return static_cast<Modifiers>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
}
constexpr Modifiers operator&(Modifiers a, Modifiers b) {
    return static_cast<Modifiers>(static_cast<std::uint8_t>(a) & static_cast<std::uint8_t>(b));
}
constexpr Modifiers& operator|=(Modifiers& a, Modifiers b) { return a = a | b; }
constexpr bool hasModifier(Modifiers set, Modifiers flag) { return (set & flag) == flag && flag != Modifiers::None; }

enum class MouseButton : std::uint8_t { None, Left, Right, Middle, X1, X2 };

struct MouseEvent {
    PointF position;                       // widget coordinates (logical pixels)
    MouseButton button = MouseButton::None; // the button that changed (None for moves)
    Modifiers modifiers = Modifiers::None;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct WheelEvent {
    PointF position;                       // widget coordinates
    // In notches: +1.0 = one notch away from the user (zoom in).
    // Qt: angleDelta().y() / 120.0, Win32: GET_WHEEL_DELTA_WPARAM / 120.0.
    double delta = 0.0;
    Modifiers modifiers = Modifiers::None;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// Keys, toolkit-neutral. The values are stable (the C API uses them). Shift+Tab
// is Key::Tab with Modifiers::Shift (Qt's Key_Backtab maps to that).
enum class Key : std::uint16_t {
    Unknown = 0,
    // letters and digits: 'A'..'Z' and '0'..'9' as their ASCII codes
    A = 'A', B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0 = '0', Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
    Space = ' ',
    Plus = '+',
    Comma = ',',
    Minus = '-',
    Period = '.',
    // everything else from 256 on
    Escape = 256, Tab, Backspace, Enter, Insert, Delete, Pause, Home, End, Left, Up, Right, Down, PageUp, PageDown,
    Alt, // the Alt key itself (not AltGr): pressed and released alone in fullscreen it asks for the host's menu
    F1 = 300, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    MediaPlayPause = 400, MediaStop, MediaNext, MediaPrevious, VolumeUp, VolumeDown, VolumeMute,
};

struct KeyEvent {
    Key key = Key::Unknown;
    Modifiers modifiers = Modifiers::None;
    bool autoRepeat = false;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// How the widget got the keyboard focus.
enum class FocusReason : std::uint8_t { Other, Tab, Backtab, Mouse };

// What the core wants the mouse cursor to look like. The adapter maps it to
// the native cursor.
enum class CursorShape : std::uint8_t { Arrow, OpenHand, ClosedHand, ZoomIn, Crosshair, Hidden };

// Payload of LoupeMediaBox::onMouseMove.
struct PointerInfo {
    PointF widgetPosition;
    PointF imagePosition;   // in image (content) pixels
    bool insideImage = false;
    Modifiers modifiers = Modifiers::None;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

} // namespace lmb
