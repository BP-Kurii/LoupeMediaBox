// LoupeMediaBoxControl: the Win32 adapter, a child window. Renders into a DIB section,
// forwards mouse, keyboard and focus messages to the core, draws the core's messages with
// GDI, and handles fullscreen, dock windows, the menu on Alt and the IME windows.

#include "lmb/win32/loupe_media_box_control.h"

#include <algorithm>
#include <cmath>

#include <windowsx.h>
#include <imm.h>

namespace lmb::win32 {

namespace {
constexpr UINT_PTR kTickTimer = 0x4C4D; // "LM"
constexpr UINT_PTR kDockTimer = 0x4C4E;  // hover / focus of the dock content
bool g_cursorOverride = false;
POINT g_cursorForTests{};
} // namespace

namespace {

constexpr UINT kSubclassMsgDestroy = WM_NCDESTROY;

// Windows has no magnifier cursor; build one (same look as the Qt adapters).
HCURSOR zoomCursor() {
    static HCURSOR cursor = [] {
        constexpr int S = 32;
        BITMAPV5HEADER bi{};
        bi.bV5Size = sizeof(bi);
        bi.bV5Width = S;
        bi.bV5Height = -S;
        bi.bV5Planes = 1;
        bi.bV5BitCount = 32;
        bi.bV5Compression = BI_BITFIELDS;
        bi.bV5RedMask = 0x00FF0000;
        bi.bV5GreenMask = 0x0000FF00;
        bi.bV5BlueMask = 0x000000FF;
        bi.bV5AlphaMask = 0xFF000000;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!color || !bits)
            return LoadCursorW(nullptr, IDC_CROSS);
        auto* px = static_cast<std::uint32_t*>(bits);
        auto segDist = [](double x, double y, double ax, double ay, double bx, double by) {
            const double dx = bx - ax, dy = by - ay;
            const double t = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
            return std::hypot(x - (ax + t * dx), y - (ay + t * dy));
        };
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x) {
                const double cx = x + 0.5, cy = y + 0.5;
                const double ring = std::fabs(std::hypot(cx - 11.5, cy - 11.5) - 8.5);
                const double handle = segDist(cx, cy, 18, 18, 28, 28);
                const double plus = std::min(segDist(cx, cy, 8, 11.5, 15, 11.5), segDist(cx, cy, 11.5, 8, 11.5, 15));
                const double d = std::min({ring, handle, plus});
                std::uint32_t v = 0;
                if (d < 1.0 || plus < 1.0)
                    v = 0xFF000000; // black
                else if (std::min(ring, handle) < 2.0)
                    v = 0xFFFFFFFF; // white outline
                px[y * S + x] = v;
            }
        HBITMAP mask = CreateBitmap(S, S, 1, 1, nullptr);
        ICONINFO ii{};
        ii.fIcon = FALSE;
        ii.xHotspot = 11;
        ii.yHotspot = 11;
        ii.hbmMask = mask;
        ii.hbmColor = color;
        HCURSOR c = CreateIconIndirect(&ii);
        DeleteObject(mask);
        DeleteObject(color);
        return c ? c : LoadCursorW(nullptr, IDC_CROSS);
    }();
    return cursor;
}

HCURSOR toHCursor(lmb::CursorShape s) {
    switch (s) {
    case lmb::CursorShape::OpenHand: return LoadCursorW(nullptr, IDC_HAND);
    case lmb::CursorShape::ClosedHand: return LoadCursorW(nullptr, IDC_SIZEALL);
    case lmb::CursorShape::ZoomIn: return zoomCursor();
    case lmb::CursorShape::Crosshair: return LoadCursorW(nullptr, IDC_CROSS);
    case lmb::CursorShape::Hidden: return nullptr; // (SetCursor(nullptr) hides it)
    case lmb::CursorShape::Arrow: break;
    }
    return LoadCursorW(nullptr, IDC_ARROW);
}

void registerClassOnce() {
    static const bool done = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = DefWindowProcW; // replaced per instance below
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = nullptr;            // WM_SETCURSOR decides
        wc.lpszClassName = LoupeMediaBoxControl::className();
        return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }();
    (void)done;
}

lmb::MouseButton buttonOf(UINT msg, WPARAM wp) {
    switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: return lmb::MouseButton::Left;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: return lmb::MouseButton::Right;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: return lmb::MouseButton::Middle;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK:
        return GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? lmb::MouseButton::X1 : lmb::MouseButton::X2;
    default: return lmb::MouseButton::None;
    }
}

} // namespace

LoupeMediaBoxControl::LoupeMediaBoxControl(HWND parent, int x, int y, int width, int height, int id, DWORD style)
    : core_(std::make_unique<lmb::LoupeMediaBox>()),
      zoom(core_->zoom),
      layers(core_->layers),
      controlPanel(core_->controlPanel),
      markers(core_->markers),
      sync(core_->sync),
      minimap(core_->minimap),
      hotkeys(core_->hotkeys),
      docks(core_->docks),
      document(core_->document),
      backgroundColor(core_->backgroundColor),
      transparencyBackground(core_->transparencyBackground) {
    registerClassOnce();
    style |= WS_CLIPCHILDREN; // the view isn't painted over the dock windows
    hwnd_ = CreateWindowExW(0, className(), L"", style, x, y, width, height, parent,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&LoupeMediaBoxControl::wndProc));
        syncViewport();
    }

    lmb::LoupeMediaBox& b = *core_;
    connections_.emplace_back(b.onUpdateRequest.connect([this] {
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    }));
    connections_.emplace_back(b.onCursorChange.connect([this](lmb::CursorShape) { applyCursor(); }));
    connections_.emplace_back(b.onFullscreenChange.connect([this](bool on) { applyFullscreen(on); }));
    connections_.emplace_back(b.onFullscreenMenuRequest.connect([this] { showHostMenu(); }));
    connections_.emplace_back(b.onFullscreenScreenChange.connect([this](int) {
        if (!hwnd_ || !fs_.active)
            return;
        const RECT r = fullscreenRect(); // already fullscreen: over to the new monitor
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_SHOWWINDOW);
        syncViewport();
    }));
    connections_.emplace_back(b.onDockGeometryChange.connect([this](lmb::DockSide s) { placeDock(s); }));
    // playback: a window timer calls tick() while the core needs it
    connections_.emplace_back(b.onTickRequest.connect([this] {
        if (hwnd_)
            SetTimer(hwnd_, kTickTimer, 10, nullptr);
    }));
}

LoupeMediaBoxControl::~LoupeMediaBoxControl() {
    connections_.clear();
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
    if (dib_)
        DeleteObject(dib_);
}

std::string LoupeMediaBoxControl::toUtf8(const std::wstring& s) {
    if (s.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring LoupeMediaBoxControl::toWide(const std::string& s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

// ---- dock areas -------------------------------------------------------------------

void LoupeMediaBoxControl::setCursorPosForTests(const POINT* pos) {
    g_cursorOverride = pos != nullptr;
    if (pos)
        g_cursorForTests = *pos;
}

void LoupeMediaBoxControl::setDockWindow(lmb::DockSide side, HWND window) {
    const int i = static_cast<int>(side);
    DockSlot& slot = docks_[i];
    if (slot.hwnd == window || !hwnd_)
        return;
    if (slot.hwnd && IsWindow(slot.hwnd)) { // the old one: hidden, back where it came from
        HWND old = slot.hwnd;
        if (focusDock_ == i) {
            core_->processDockFocus(side, false);
            focusDock_ = -1;
        }
        if (slot.hover)
            core_->processDockHover(side, false);
        ShowWindow(old, SW_HIDE);
        SetParent(old, slot.oldParent);
        SetWindowLongPtrW(old, GWL_STYLE, slot.oldStyle & ~static_cast<LONG_PTR>(WS_VISIBLE));
    }
    slot = DockSlot{};
    lmb::Dock& d = core_->docks[side];
    if (!window || !IsWindow(window)) {
        d.enabled = false;
        return;
    }
    slot.hwnd = window;
    slot.oldParent = GetParent(window);
    slot.oldStyle = GetWindowLongPtrW(window, GWL_STYLE);
    RECT wr{};
    GetWindowRect(window, &wr);
    ShowWindow(window, SW_HIDE);
    // a child of the control (style first, then the parent: a popup can't become one otherwise)
    SetWindowLongPtrW(window, GWL_STYLE,
                      (slot.oldStyle & ~static_cast<LONG_PTR>(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_VISIBLE)) | WS_CHILD | WS_CLIPSIBLINGS);
    SetParent(window, hwnd_);
    SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    const bool horizontal = side == lmb::DockSide::Left || side == lmb::DockSide::Right;
    const LONG extent = horizontal ? wr.right - wr.left : wr.bottom - wr.top; // physical pixels
    if (extent > 0)
        d.size = extent / core_->devicePixelRatio();
    d.enabled = true;
    placeDock(side);
}

void LoupeMediaBoxControl::setCustomControlPanel(HWND panel) {
    core_->docks.bottom.role = lmb::DockRole::ControlPanel;
    setDockWindow(lmb::DockSide::Bottom, panel);
}

void LoupeMediaBoxControl::placeDock(lmb::DockSide side) {
    DockSlot& slot = docks_[static_cast<int>(side)];
    if (!slot.hwnd || !hwnd_)
        return;
    if (!IsWindow(slot.hwnd)) { // the host destroyed it
        slot = DockSlot{};
        core_->docks[side].enabled = false;
        return;
    }
    const lmb::RectF g = core_->docks[side].geometry(); // device = physical pixels
    if (g.isEmpty()) {
        if (GetWindowLongPtrW(slot.hwnd, GWL_STYLE) & WS_VISIBLE) {
            const HWND f = GetFocus();
            if (f == slot.hwnd || IsChild(slot.hwnd, f))
                SetFocus(hwnd_); // the focus doesn't stay in a hidden area
            ShowWindow(slot.hwnd, SW_HIDE);
        }
        return;
    }
    const int x = static_cast<int>(std::lround(g.x)), y = static_cast<int>(std::lround(g.y));
    const int w = static_cast<int>(std::lround(g.width)), h = static_cast<int>(std::lround(g.height));
    SetWindowPos(slot.hwnd, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (!polling_) {
        polling_ = true;
        SetTimer(hwnd_, kDockTimer, 50, nullptr);
    }
}

int LoupeMediaBoxControl::dockOf(HWND w) const {
    if (!w)
        return -1;
    for (int i = 0; i < 4; ++i)
        if (docks_[i].hwnd && (w == docks_[i].hwnd || IsChild(docks_[i].hwnd, w)))
            return i;
    return -1;
}

void LoupeMediaBoxControl::pollDocks() {
    POINT pt{};
    bool any = false;
    if (g_cursorOverride)
        pt = g_cursorForTests;
    else
        GetCursorPos(&pt);
    // the window under the cursor (a rectangle test for the test cursor: hidden test windows aren't found)
    const HWND under = g_cursorOverride ? nullptr : WindowFromPoint(pt);
    for (int i = 0; i < 4; ++i) {
        DockSlot& slot = docks_[i];
        const auto side = static_cast<lmb::DockSide>(i);
        bool inside = false;
        if (slot.hwnd && IsWindow(slot.hwnd) && (GetWindowLongPtrW(slot.hwnd, GWL_STYLE) & WS_VISIBLE)) {
            any = true;
            if (g_cursorOverride) {
                RECT r{};
                GetWindowRect(slot.hwnd, &r);
                inside = PtInRect(&r, pt) != FALSE;
            } else {
                inside = dockOf(under) == i;
            }
        }
        if (inside != slot.hover) {
            slot.hover = inside;
            core_->processDockHover(side, inside);
        }
    }
    const int now = dockOf(GetFocus());
    if (now != focusDock_) {
        if (focusDock_ >= 0)
            core_->processDockFocus(static_cast<lmb::DockSide>(focusDock_), false);
        if (now >= 0)
            core_->processDockFocus(static_cast<lmb::DockSide>(now), true);
        focusDock_ = now;
    }
    if (!any && focusDock_ < 0) {
        polling_ = false;
        KillTimer(hwnd_, kDockTimer);
    }
}

bool LoupeMediaBoxControl::addLayerFromFile(const std::wstring& path) {
    lmb::Layer& layer = core_->layers.add();
    const std::string utf8 = toUtf8(path);
    layer.name = utf8;
    return layer.load(utf8);
}

lmb::Modifiers LoupeMediaBoxControl::modifiers(WPARAM keys) const {
    // Shift/Ctrl come with mouse messages; Alt and AltGr only from the key state.
    bool ctrl = (keys & MK_CONTROL) != 0;
    bool alt = GetKeyState(VK_MENU) < 0;
    bool altGr = false;
    if (GetKeyState(VK_RMENU) < 0 && ctrl) { // AltGr = right Alt + a synthetic left Ctrl
        altGr = true;
        ctrl = alt = false;
    }
    lmb::Modifiers m = lmb::Modifiers::None;
    if (keys & MK_SHIFT) m |= lmb::Modifiers::Shift;
    if (ctrl) m |= lmb::Modifiers::Ctrl;
    if (alt) m |= lmb::Modifiers::Alt;
    if (altGr) m |= lmb::Modifiers::AltGr;
    return m;
}

namespace {
// GetDpiForWindow exists from Windows 10 1607 on; older systems use the screen DPI.
UINT windowDpi(HWND hwnd) {
    using Fn = UINT(WINAPI*)(HWND);
    static const Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (fn) {
        const UINT dpi = fn(hwnd);
        if (dpi > 0)
            return dpi;
    }
    HDC dc = GetDC(nullptr);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc)
        ReleaseDC(nullptr, dc);
    return dpi > 0 ? static_cast<UINT>(dpi) : 96u;
}
} // namespace

lmb::Key LoupeMediaBoxControl::toKey(WPARAM vk) {
    using K = lmb::Key;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        return static_cast<K>(vk); // same ASCII codes
    if (vk >= VK_F1 && vk <= VK_F12)
        return static_cast<K>(static_cast<int>(K::F1) + static_cast<int>(vk - VK_F1));
    switch (vk) {
    case VK_SPACE: return K::Space;
    case VK_ADD:
    case VK_OEM_PLUS: return K::Plus;
    case VK_SUBTRACT:
    case VK_OEM_MINUS: return K::Minus;
    case VK_OEM_COMMA: return K::Comma;
    case VK_DECIMAL:
    case VK_OEM_PERIOD: return K::Period;
    case VK_ESCAPE: return K::Escape;
    case VK_TAB: return K::Tab;
    case VK_BACK: return K::Backspace;
    case VK_RETURN: return K::Enter;
    case VK_INSERT: return K::Insert;
    case VK_DELETE: return K::Delete;
    case VK_PAUSE: return K::Pause;
    case VK_HOME: return K::Home;
    case VK_END: return K::End;
    case VK_LEFT: return K::Left;
    case VK_UP: return K::Up;
    case VK_RIGHT: return K::Right;
    case VK_DOWN: return K::Down;
    case VK_PRIOR: return K::PageUp;
    case VK_NEXT: return K::PageDown;
    case VK_MEDIA_PLAY_PAUSE: return K::MediaPlayPause;
    case VK_MEDIA_STOP: return K::MediaStop;
    case VK_MEDIA_NEXT_TRACK: return K::MediaNext;
    case VK_MEDIA_PREV_TRACK: return K::MediaPrevious;
    case VK_VOLUME_UP: return K::VolumeUp;
    case VK_VOLUME_DOWN: return K::VolumeDown;
    case VK_VOLUME_MUTE: return K::VolumeMute;
    default: return K::Unknown;
    }
}

lmb::Modifiers LoupeMediaBoxControl::keyModifiers() {
    WPARAM keys = 0;
    if (GetKeyState(VK_SHIFT) < 0)
        keys |= MK_SHIFT;
    if (GetKeyState(VK_CONTROL) < 0)
        keys |= MK_CONTROL;
    lmb::Modifiers m = lmb::Modifiers::None;
    // the same Alt/AltGr logic as for mouse messages
    bool ctrl = (keys & MK_CONTROL) != 0;
    bool alt = GetKeyState(VK_MENU) < 0;
    if (GetKeyState(VK_RMENU) < 0 && ctrl) {
        m |= lmb::Modifiers::AltGr;
        ctrl = alt = false;
    }
    if (keys & MK_SHIFT) m |= lmb::Modifiers::Shift;
    if (ctrl) m |= lmb::Modifiers::Ctrl;
    if (alt) m |= lmb::Modifiers::Alt;
    return m;
}

void LoupeMediaBoxControl::syncViewport() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    core_->setDevicePixelRatio(windowDpi(hwnd_) / 96.0);
    core_->setViewportSize({rc.right - rc.left, rc.bottom - rc.top});
}

std::vector<RECT> LoupeMediaBoxControl::monitors() {
    struct Found {
        std::vector<RECT> primary, others;
    } found;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFO mi{};
            mi.cbSize = sizeof mi;
            if (GetMonitorInfoW(m, &mi)) {
                auto& f = *reinterpret_cast<Found*>(data);
                ((mi.dwFlags & MONITORINFOF_PRIMARY) ? f.primary : f.others).push_back(mi.rcMonitor);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&found));
    found.primary.insert(found.primary.end(), found.others.begin(), found.others.end());
    return found.primary;
}

RECT LoupeMediaBoxControl::fullscreenRect() const {
    const int i = core_->fullscreenScreen;
    if (i >= 0) {
        const std::vector<RECT> all = monitors();
        if (static_cast<std::size_t>(i) < all.size())
            return all[static_cast<std::size_t>(i)];
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

// Alt tapped in fullscreen: the host window's menu bar as a popup; the command goes to the host
void LoupeMediaBoxControl::showHostMenu() {
    if (!hwnd_ || !fs_.active || !fs_.parent)
        return;
    HWND root = GetAncestor(fs_.parent, GA_ROOT);
    HMENU bar = root ? GetMenu(root) : nullptr;
    const int n = bar ? GetMenuItemCount(bar) : 0;
    if (n <= 0)
        return;
    HMENU popup = CreatePopupMenu();
    for (int i = 0; i < n; ++i) { // the same submenus (shared, removed again below, not destroyed)
        wchar_t text[256] = {};
        MENUITEMINFOW mi{};
        mi.cbSize = sizeof mi;
        mi.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID | MIIM_STATE;
        mi.dwTypeData = text;
        mi.cch = 255;
        if (!GetMenuItemInfoW(bar, static_cast<UINT>(i), TRUE, &mi))
            continue;
        if (mi.hSubMenu)
            AppendMenuW(popup, MF_POPUP | MF_STRING | (mi.fState & MFS_DISABLED ? MF_GRAYED : 0u), reinterpret_cast<UINT_PTR>(mi.hSubMenu), text);
        else
            AppendMenuW(popup, MF_STRING | (mi.fState & MFS_DISABLED ? MF_GRAYED : 0u), mi.wID, text);
    }
    RECT r{};
    GetWindowRect(hwnd_, &r);
    const UINT cmd = static_cast<UINT>(TrackPopupMenu(popup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, r.left + 4, r.top + 4, 0, hwnd_, nullptr));
    while (GetMenuItemCount(popup) > 0)
        RemoveMenu(popup, 0, MF_BYPOSITION); // (the host's submenus stay intact)
    DestroyMenu(popup);
    if (cmd != 0)
        PostMessageW(root, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
}

void LoupeMediaBoxControl::applyFullscreen(bool on) {
    if (!hwnd_ || on == fs_.active)
        return;
    fs_.active = on;
    if (on) {
        fs_.parent = GetParent(hwnd_);
        fs_.style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        fs_.exStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
        fs_.id = GetWindowLongPtrW(hwnd_, GWLP_ID);
        GetWindowRect(hwnd_, &fs_.rect);
        if (fs_.parent)
            MapWindowPoints(nullptr, fs_.parent, reinterpret_cast<POINT*>(&fs_.rect), 2);
        const RECT r = fullscreenRect();
        // a child becomes a borderless top-level window (style first, then the parent)
        SetWindowLongPtrW(hwnd_, GWL_STYLE, (fs_.style & ~static_cast<LONG_PTR>(WS_CHILD | WS_CAPTION | WS_THICKFRAME)) | WS_POPUP);
        SetWindowLongPtrW(hwnd_, GWLP_ID, 0); // for a top-level window this would be a menu handle
        SetParent(hwnd_, nullptr);
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
        SetFocus(hwnd_);
    } else {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, fs_.style);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, fs_.exStyle);
        SetParent(hwnd_, fs_.parent);
        SetWindowLongPtrW(hwnd_, GWLP_ID, fs_.id);
        SetWindowPos(hwnd_, nullptr, fs_.rect.left, fs_.rect.top, fs_.rect.right - fs_.rect.left, fs_.rect.bottom - fs_.rect.top,
                     SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        if (fs_.parent)
            SetFocus(hwnd_);
    }
    syncViewport();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void LoupeMediaBoxControl::ensureBuffer(int w, int h) {
    if (dib_ && dibW_ == w && dibH_ == h)
        return;
    if (dib_)
        DeleteObject(dib_);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h; // top-down: same row order as lmb::Image
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32; // BGRA, the core's pixel format
    bi.bmiHeader.biCompression = BI_RGB;
    dib_ = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0);
    dibW_ = dib_ ? w : 0;
    dibH_ = dib_ ? h : 0;
}

void LoupeMediaBoxControl::syncImeCursor() {
    if (GetFocus() != hwnd_)
        return;
    const lmb::RectF c = core_->editing.textCursorInWidget(); // (device pixels = client pixels: DPI aware)
    if (c.isEmpty())
        return;
    const RECT r{static_cast<LONG>(std::floor(c.x)), static_cast<LONG>(std::floor(c.y)), static_cast<LONG>(std::ceil(c.right())),
                 static_cast<LONG>(std::ceil(c.bottom()))};
    if (EqualRect(&r, &imeCursor_))
        return;
    imeCursor_ = r;
    HIMC imc = ImmGetContext(hwnd_);
    if (!imc)
        return;
    COMPOSITIONFORM comp{};
    comp.dwStyle = CFS_POINT; // the composition string starts at the caret
    comp.ptCurrentPos = {r.left, r.top};
    ImmSetCompositionWindow(imc, &comp);
    CANDIDATEFORM cand{};
    cand.dwIndex = 0;
    cand.dwStyle = CFS_EXCLUDE; // the candidate list next to it, never over the caret
    cand.ptCurrentPos = {r.left, r.bottom};
    cand.rcArea = r;
    ImmSetCandidateWindow(imc, &cand);
    ImmReleaseContext(hwnd_, imc);
}

void LoupeMediaBoxControl::paintTo(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;
    syncViewport();
    ensureBuffer(w, h);
    if (!dib_)
        return;
    core_->render({static_cast<std::uint8_t*>(bits_), w, h, w * 4});
    syncImeCursor();
    HDC mem = CreateCompatibleDC(hdc);
    HGDIOBJ old = SelectObject(mem, dib_);
    drawMessages(mem, w, h);
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
}

// Same layout as the Qt adapters: dark rounded boxes, white text,
// centered, stacked around the vertical center.
void LoupeMediaBoxControl::drawMessages(HDC dc, int w, int h) {
    const std::vector<lmb::StatusMessage> msgs = core_->messages();
    if (msgs.empty())
        return;
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    HFONT font = CreateFontIndirectW(&ncm.lfMessageFont);
    HGDIOBJ oldFont = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    const int pad = 8, gap = 6, radius = 6;
    const int lineH = static_cast<int>(tm.tmHeight) + 2 * pad;
    const int n = static_cast<int>(msgs.size());
    int y = (h - (n * lineH + (n - 1) * gap)) / 2;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    GdiFlush();
    auto* px = static_cast<std::uint8_t*>(bits_);
    for (const lmb::StatusMessage& m : msgs) {
        std::wstring text = toWide(m.text);
        RECT measure{0, 0, std::max(40, w - 40), lineH};
        DrawTextW(dc, text.c_str(), -1, &measure, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        const int boxW = std::min(static_cast<int>(measure.right) + 2 * pad, std::max(40, w - 20));
        const int x0 = (w - boxW) / 2;
        // darken the box (black, alpha 190) directly in the DIB, rounded corners
        for (int yy = std::max(0, y); yy < std::min(h, y + lineH); ++yy)
            for (int xx = std::max(0, x0); xx < std::min(w, x0 + boxW); ++xx) {
                const int dx = std::max({x0 + radius - xx - 1, xx - (x0 + boxW - radius), 0});
                const int dy = std::max({y + radius - yy - 1, yy - (y + lineH - radius), 0});
                if (dx * dx + dy * dy > radius * radius)
                    continue;
                std::uint8_t* p = px + (static_cast<std::size_t>(yy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(xx)) * 4u;
                for (int k = 0; k < 3; ++k)
                    p[k] = static_cast<std::uint8_t>((p[k] * 65u + 127u) / 255u);
            }
        RECT r{x0 + pad, y, x0 + boxW - pad, y + lineH};
        DrawTextW(dc, text.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_PATH_ELLIPSIS);
        y += lineH + gap;
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
}

void LoupeMediaBoxControl::applyCursor() {
    if (!hwnd_)
        return;
    POINT pt{};
    GetCursorPos(&pt);
    if (WindowFromPoint(pt) == hwnd_ || GetCapture() == hwnd_)
        SetCursor(toHCursor(core_->cursor()));
}

LRESULT CALLBACK LoupeMediaBoxControl::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<LoupeMediaBoxControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == kSubclassMsgDestroy) {
        self->hwnd_ = nullptr;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return self->handle(msg, wp, lp);
}

LRESULT LoupeMediaBoxControl::handle(UINT msg, WPARAM wp, LPARAM lp) {
    lmb::LoupeMediaBox& b = *core_;
    switch (msg) {
    case WM_SIZE:
        syncViewport();
        return 0;
    case 0x02E0: // WM_DPICHANGED (top level, e.g. while fullscreen)
    case 0x02E3: // WM_DPICHANGED_AFTERPARENT
        syncViewport();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case WM_KEYDOWN: {
        const lmb::KeyEvent k{toKey(wp), keyModifiers(), (lp & (1 << 30)) != 0};
        if (k.key != lmb::Key::Unknown && b.processKeyPress(k))
            return 0;
        if (k.key == lmb::Key::Tab && !fs_.active && GetParent(hwnd_)) {
            // outside a dialog nobody moves the focus on Tab: do it like the dialog manager
            if (HWND next = GetNextDlgTabItem(GetParent(hwnd_), hwnd_, lmb::hasModifier(k.modifiers, lmb::Modifiers::Shift)))
                if (next != hwnd_) {
                    SetFocus(next);
                    return 0;
                }
        }
        break;
    }
    case WM_CHAR: { // editing.textInput: typed characters (IME results come here too, from DefWindowProc)
        const auto c = static_cast<wchar_t>(wp);
        if (c >= 0xD800 && c < 0xDC00) {
            highSurrogate_ = c;
            return 0;
        }
        std::wstring s;
        if (c >= 0xDC00 && c < 0xE000) {
            if (!highSurrogate_)
                return 0;
            s = {highSurrogate_, c};
        } else {
            s = {c};
        }
        highSurrogate_ = 0;
        if (b.processTextInput(toUtf8(s)))
            return 0;
        break;
    }
    case WM_KEYUP: {
        const lmb::KeyEvent k{toKey(wp), keyModifiers(), false};
        if (k.key != lmb::Key::Unknown && b.processKeyRelease(k))
            return 0;
        break;
    }
    // Alt and Alt combinations come as system keys: Alt alone (left Alt; the right one with the
    // extended bit is AltGr) asks for the host's menu in fullscreen; Alt+key reaches the hotkeys.
    // Unused ones go on to DefWindowProc (Alt+F4, the window menu).
    case WM_SYSKEYDOWN: {
        const bool rightAlt = wp == VK_MENU && (lp & (1 << 24)) != 0;
        const lmb::Key key = wp == VK_MENU ? (rightAlt ? lmb::Key::Unknown : lmb::Key::Alt) : toKey(wp);
        const lmb::KeyEvent k{key, keyModifiers(), (lp & (1 << 30)) != 0};
        if (k.key != lmb::Key::Unknown && b.processKeyPress(k))
            return 0;
        break;
    }
    case WM_SYSKEYUP: {
        if (wp == VK_MENU && (lp & (1 << 24)) == 0 && b.processKeyRelease({lmb::Key::Alt, keyModifiers(), false}))
            return 0; // (no menu mode of DefWindowProc)
        break;
    }
    case WM_SETFOCUS: {
        imeCursor_ = RECT{}; // (the next paint tells the IME the caret again)
        lmb::FocusReason reason = lmb::FocusReason::Other;
        if (GetKeyState(VK_TAB) < 0)
            reason = GetKeyState(VK_SHIFT) < 0 ? lmb::FocusReason::Backtab : lmb::FocusReason::Tab;
        else if (GetKeyState(VK_LBUTTON) < 0 || GetKeyState(VK_RBUTTON) < 0 || GetKeyState(VK_MBUTTON) < 0)
            reason = lmb::FocusReason::Mouse;
        b.processFocusIn(reason);
        return 0;
    }
    case WM_KILLFOCUS:
        b.processFocusOut();
        return 0;
    case WM_ERASEBKGND:
        return 1; // paintTo covers every pixel
    case WM_TIMER:
        if (wp == kTickTimer) {
            b.tick();
            if (!b.needsTick())
                KillTimer(hwnd_, kTickTimer);
            return 0;
        }
        if (wp == kDockTimer) {
            pollDocks();
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd_, &ps);
        paintTo(hdc);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        paintTo(reinterpret_cast<HDC>(wp));
        return 0;
    case WM_GETDLGCODE: { // Tab inside the panel and Escape in fullscreen are ours, not the dialog's
        LRESULT code = DLGC_WANTARROWS | DLGC_WANTCHARS;
        if (const auto* m = reinterpret_cast<const MSG*>(lp); m && m->message == WM_KEYDOWN)
            if (b.wantsKey({toKey(m->wParam), keyModifiers(), false}))
                code |= DLGC_WANTMESSAGE;
        return code;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(toHCursor(b.cursor()));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
    case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_XBUTTONDBLCLK: {
        SetFocus(hwnd_);
        if (buttonsDown_++ == 0)
            SetCapture(hwnd_);
        const lmb::MouseEvent me{{static_cast<double>(GET_X_LPARAM(lp)), static_cast<double>(GET_Y_LPARAM(lp))}, buttonOf(msg, wp),
                                 modifiers(GET_KEYSTATE_WPARAM(wp))};
        if (msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDBLCLK || msg == WM_MBUTTONDBLCLK || msg == WM_XBUTTONDBLCLK)
            b.processMouseDoubleClick(me); // (CS_DBLCLKS: instead of the second press)
        else
            b.processMousePress(me);
        return msg == WM_XBUTTONDOWN || msg == WM_XBUTTONDBLCLK ? TRUE : 0;
    }
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP: {
        b.processMouseRelease({{static_cast<double>(GET_X_LPARAM(lp)), static_cast<double>(GET_Y_LPARAM(lp))},
                               buttonOf(msg, wp), modifiers(GET_KEYSTATE_WPARAM(wp))});
        if (buttonsDown_ > 0 && --buttonsDown_ == 0 && GetCapture() == hwnd_)
            ReleaseCapture();
        return msg == WM_XBUTTONUP ? TRUE : 0;
    }
    case WM_CAPTURECHANGED:
        buttonsDown_ = 0;
        return 0;
    case WM_MOUSEMOVE: {
        if (!trackingLeave_) {
            TRACKMOUSEEVENT tme{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0};
            trackingLeave_ = TrackMouseEvent(&tme) != FALSE;
        }
        b.processMouseMove({{static_cast<double>(GET_X_LPARAM(lp)), static_cast<double>(GET_Y_LPARAM(lp))},
                            lmb::MouseButton::None, modifiers(wp)});
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingLeave_ = false;
        b.processMouseLeave();
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; // screen coordinates
        ScreenToClient(hwnd_, &pt);
        const double notches = GET_WHEEL_DELTA_WPARAM(wp) / static_cast<double>(WHEEL_DELTA);
        if (b.processWheel({{static_cast<double>(pt.x), static_cast<double>(pt.y)}, notches, modifiers(GET_KEYSTATE_WPARAM(wp))}))
            return 0;
        break; // let the parent scroll
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace lmb::win32
