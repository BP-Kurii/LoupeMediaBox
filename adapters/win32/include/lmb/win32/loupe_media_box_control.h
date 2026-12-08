#pragma once

// Win32 adapter: the LoupeMediaBox core as a native child window (HWND).
// Usable from plain Win32, MFC (attach the HWND) and anything else that
// hosts native windows.
//
//   lmb::win32::LoupeMediaBoxControl box(parentHwnd, 0, 0, 800, 600);
//   box.layers.add().load("image.png");
//   box.zoom.wheelModifiers = lmb::Modifiers::Ctrl;
//   box.box().onZoomChange.connect([](double f) { ... });
//
// Coordinates are physical pixels (make the process DPI aware); the core
// runs in device pixels, so 100 % = one image pixel per screen pixel. The
// window's DPI / 96 is the device pixel ratio that scales the built-in panel.
// box().fullscreen (or the panel's button) shows the control borderless on
// its monitor; Escape or fullscreen = false puts it back into its parent.
// Keys go to the core while the control has the focus; Tab / Shift+Tab walk
// through the built-in panel and then on to the next WS_TABSTOP control
// (in dialogs through WM_GETDLGCODE).
// Dock areas (lmb/docks.h): setDockWindow(side, hwnd) makes the host's window
// a child of the control that slides in at that edge (box().docks[side]
// decides when and where); it moves along into fullscreen. The control owns
// it from then on like any child window (destroyed with the control, unless
// it is removed again with setDockWindow(side, nullptr)).

#include <memory>
#include <string>
#include <vector>

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "lmb/lmb.h"

#if defined(LMB_WIN32_SHARED)
#  if defined(LMB_WIN32_BUILDING)
#    define LMB_WIN32_API __declspec(dllexport)
#  else
#    define LMB_WIN32_API __declspec(dllimport)
#  endif
#else
#  define LMB_WIN32_API
#endif

namespace lmb::win32 {

class LMB_WIN32_API LoupeMediaBoxControl {
    // Declared first: the public references below point into it.
    std::unique_ptr<lmb::LoupeMediaBox> core_;

public:
    // Creates the child window (registers the window class on first use).
    LoupeMediaBoxControl(HWND parent, int x, int y, int width, int height, int id = 0,
                         DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP);
    ~LoupeMediaBoxControl(); // destroys the window
    LoupeMediaBoxControl(const LoupeMediaBoxControl&) = delete;
    LoupeMediaBoxControl& operator=(const LoupeMediaBoxControl&) = delete;

    static const wchar_t* className() { return L"LoupeMediaBoxControl"; }
    // The monitors as box().fullscreenScreen counts them: the primary one first, then the others.
    static std::vector<RECT> monitors();

    HWND hwnd() const { return hwnd_; }
    lmb::LoupeMediaBox& box() { return *core_; }
    const lmb::LoupeMediaBox& box() const { return *core_; }

    // Shortcuts in the spec's style: control.zoom.offsetX = 100;
    lmb::Zoom& zoom;
    lmb::Layers& layers;
    lmb::ControlPanel& controlPanel;
    lmb::Markers& markers;
    lmb::Sync& sync;
    lmb::Minimap& minimap;
    lmb::Hotkeys& hotkeys;
    lmb::Docks& docks;
    lmb::Document& document;
    lmb::Property<lmb::Color>& backgroundColor;
    lmb::Property<lmb::TransparencyBackground>& transparencyBackground;

    // Adds a layer on top and loads a file (UTF-16 path).
    bool addLayerFromFile(const std::wstring& path);

    // ---- dock areas (lmb/docks.h) ----
    // The window becomes a WS_CHILD of the control at that edge; its width
    // (left/right) or height (top/bottom) is the area's size, docks[side].size
    // can change it. nullptr removes it (hidden, back to its old parent).
    void setDockWindow(lmb::DockSide side, HWND window);
    HWND dockWindow(lmb::DockSide side) const { return docks_[static_cast<int>(side)].hwnd; }
    // The host's own control panel: the bottom area with the ControlPanel role
    // (shown and hidden like the built-in panel, which steps back).
    void setCustomControlPanel(HWND panel);
    // Tests: the cursor position (screen coordinates) the hover check uses
    // instead of the real one (nullptr: the real one again).
    static void setCursorPosForTests(const POINT* pos);

    // Draws the client area (view + messages) into `hdc`. Used by WM_PAINT
    // and WM_PRINTCLIENT, so PrintWindow and screenshots work too.
    void paintTo(HDC hdc);

    static std::string toUtf8(const std::wstring& s);
    static std::wstring toWide(const std::string& s);

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    lmb::Modifiers modifiers(WPARAM mouseKeys) const;
    static lmb::Key toKey(WPARAM virtualKey);
    static lmb::Modifiers keyModifiers(); // from the keyboard state
    void syncViewport();
    void syncImeCursor(); // the IME's composition and candidate windows at the host's caret
    void ensureBuffer(int w, int h);
    void drawMessages(HDC dc, int w, int h);
    void applyCursor();
    void applyFullscreen(bool on); // borderless window on the control's monitor, and back
    void showHostMenu();           // Alt tapped in fullscreen: the host's menu bar as a popup
    RECT fullscreenRect() const;   // box().fullscreenScreen's monitor, else the control's
    void placeDock(lmb::DockSide side);
    void pollDocks(); // pointer / keyboard focus in the dock content (its messages don't come here)
    int dockOf(HWND w) const;

    HWND hwnd_ = nullptr;
    HBITMAP dib_ = nullptr;
    void* bits_ = nullptr;
    int dibW_ = 0;
    int dibH_ = 0;
    bool trackingLeave_ = false;
    RECT imeCursor_{}; // the caret given to the IME last
    int buttonsDown_ = 0;
    struct Fullscreen {
        bool active = false;
        HWND parent = nullptr;
        LONG_PTR style = 0, exStyle = 0, id = 0;
        RECT rect{}; // in the parent's client coordinates
    } fs_;
    struct DockSlot {
        HWND hwnd = nullptr;
        HWND oldParent = nullptr;
        LONG_PTR oldStyle = 0;
        bool hover = false;
    } docks_[4];
    int focusDock_ = -1;
    wchar_t highSurrogate_ = 0; // WM_CHAR: the first half of a character beyond the BMP
    bool polling_ = false;
    std::vector<lmb::ScopedConnection> connections_;
};

} // namespace lmb::win32
