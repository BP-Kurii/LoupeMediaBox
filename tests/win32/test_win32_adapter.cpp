// Tests for the Win32 adapter. Hidden windows, real window messages; the
// drawing is checked through WM_PRINTCLIENT into a DIB. Runs on Windows and
// under Wine (ctest --preset windows-cross).

#include "lmb/win32/loupe_media_box_control.h"
#include "lmbtest.h"

using lmb::win32::LoupeMediaBoxControl;

namespace {

// A hidden top-level window as parent.
struct Parent {
    HWND hwnd;
    Parent() {
        static const bool registered = [] {
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"LmbTestParent";
            return RegisterClassW(&wc) != 0;
        }();
        (void)registered;
        hwnd = CreateWindowExW(0, L"LmbTestParent", L"test", WS_OVERLAPPEDWINDOW, 0, 0, 400, 300, nullptr, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    }
    ~Parent() { DestroyWindow(hwnd); }
};

lmb::Image solid(int w, int h, lmb::Color c) {
    lmb::Image img(w, h);
    img.fill(c);
    return img;
}

LPARAM pointParam(int x, int y) { return MAKELPARAM(static_cast<WORD>(x), static_cast<WORD>(y)); }

void wheel(HWND hwnd, int x, int y, int delta, WPARAM keys = 0) {
    POINT pt{x, y};
    ClientToScreen(hwnd, &pt);
    SendMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(static_cast<WORD>(keys), static_cast<WORD>(static_cast<short>(delta))),
                 pointParam(pt.x, pt.y));
}

// Captures the control's drawing (view + messages) via WM_PRINTCLIENT.
lmb::Image capture(LoupeMediaBoxControl& c) {
    RECT rc{};
    GetClientRect(c.hwnd(), &rc);
    const int w = rc.right, h = rc.bottom;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(dc, dib);
    SendMessageW(c.hwnd(), WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    lmb::Image img(w, h);
    const auto* src = static_cast<const std::uint8_t*>(bits);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* p = src + (static_cast<std::size_t>(y) * w + x) * 4;
            img.setPixelColor(x, y, lmb::Color::fromRgb(p[2], p[1], p[0]));
        }
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(dib);
    return img;
}

struct Fixture {
    Parent parent;
    LoupeMediaBoxControl c;
    explicit Fixture(lmb::Color color = lmb::Color::fromRgb(255, 0, 0)) : c(parent.hwnd, 0, 0, 200, 100) {
        c.zoom.fitOnLoad = false;
        c.layers.add().setImage(solid(50, 40, color));
    }
};

} // namespace

TEST_CASE("win32: the control is a real child window with the core viewport") {
    Fixture f;
    REQUIRE(f.c.hwnd() != nullptr);
    wchar_t cls[64] = {};
    GetClassNameW(f.c.hwnd(), cls, 64);
    CHECK(std::wstring(cls) == LoupeMediaBoxControl::className());
    CHECK(f.c.box().viewportSize() == (lmb::Size{200, 100}));
    MoveWindow(f.c.hwnd(), 0, 0, 120, 90, FALSE);
    CHECK(f.c.box().viewportSize() == (lmb::Size{120, 90}));
}

TEST_CASE("win32: WM_MOUSEWHEEL zooms (screen coordinates, modifier from the key flags)") {
    Fixture f;
    wheel(f.c.hwnd(), 20, 20, WHEEL_DELTA);
    CHECK_NEAR(f.c.zoom.factor.get(), 1.25, 1e-12);
    f.c.zoom.wheelModifiers = lmb::Modifiers::Ctrl;
    wheel(f.c.hwnd(), 20, 20, WHEEL_DELTA);
    CHECK_NEAR(f.c.zoom.factor.get(), 1.25, 1e-12);
    wheel(f.c.hwnd(), 20, 20, -WHEEL_DELTA, MK_CONTROL);
    CHECK_NEAR(f.c.zoom.factor.get(), 1.0, 1e-12);
}

TEST_CASE("win32: dragging with the left button pans") {
    Fixture f;
    SendMessageW(f.c.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pointParam(10, 10));
    CHECK(f.c.box().cursor() == lmb::CursorShape::ClosedHand);
    SendMessageW(f.c.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, pointParam(25, 4));
    SendMessageW(f.c.hwnd(), WM_LBUTTONUP, 0, pointParam(25, 4));
    CHECK_EQ(f.c.zoom.offsetX.get(), 15.0);
    CHECK_EQ(f.c.zoom.offsetY.get(), -6.0);
    CHECK(f.c.box().cursor() == lmb::CursorShape::Arrow);
}

TEST_CASE("win32: WM_PRINTCLIENT draws the view") {
    Fixture f;
    f.c.backgroundColor = lmb::Color::fromHex(0x0000FF);
    const lmb::Image shot = capture(f.c);
    REQUIRE(shot.size() == (lmb::Size{200, 100}));
    CHECK(shot.pixelColor(10, 10) == lmb::Color::fromRgb(255, 0, 0));
    CHECK(shot.pixelColor(150, 80) == lmb::Color::fromRgb(0, 0, 255));
}

TEST_CASE("win32: load errors are drawn as a message (UTF-16 path)") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 300, 120);
    c.backgroundColor = lmb::Color::fromHex(0x0000FF);
    CHECK(!c.addLayerFromFile(L"C:\\nicht\\da\\Gr\u00fc\u00dfe.png"));
    CHECK(c.layers[0].errorMessage().find("Gr\xC3\xBC\xC3\x9F" "e.png") != std::string::npos); // converted to UTF-8
    const lmb::Image shot = capture(c);
    int other = 0;
    for (int x = 0; x < 300; ++x)
        if (!(shot.pixelColor(x, 60) == lmb::Color::fromRgb(0, 0, 255)))
            ++other;
    CHECK(other > 50);
    CHECK(shot.pixelColor(2, 2) == lmb::Color::fromRgb(0, 0, 255));
}

TEST_CASE("win32: UTF-8 <-> UTF-16 helpers") {
    const std::wstring w = L"Gr\u00fc\u00dfe \u65e5\u672c";
    CHECK(LoupeMediaBoxControl::toWide(LoupeMediaBoxControl::toUtf8(w)) == w);
}

TEST_CASE("win32: destroying the control destroys the window") {
    Parent parent;
    HWND hwnd = nullptr;
    {
        LoupeMediaBoxControl c(parent.hwnd, 0, 0, 50, 50);
        hwnd = c.hwnd();
        CHECK(IsWindow(hwnd));
    }
    CHECK(!IsWindow(hwnd));
}

int main(int argc, char** argv) { return lmbtest::runAll(argc, argv); }

TEST_CASE("win32: playback runs on a window timer (WM_TIMER)") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 200, 100);
    lmb::Layer& l = c.layers.add();
    REQUIRE(l.load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    int ends = 0;
    lmb::ScopedConnection conn = c.box().onMediaEnd.connect([&] { ++ends; });
    c.controlPanel.play();
    const DWORD start = GetTickCount();
    MSG msg;
    while (GetTickCount() - start < 2000 && c.controlPanel.isPlaying()) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
    CHECK(!c.controlPanel.isPlaying());
    CHECK_EQ(ends, 1);
    CHECK(c.controlPanel.currentTime > 0.59);
}

TEST_CASE("win32: the built-in panel works with window messages") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 640, 400);
    REQUIRE(c.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    CHECK(c.box().devicePixelRatio() > 0.0);
    int plays = 0;
    lmb::ScopedConnection conn = c.box().onPlay.connect([&] { ++plays; });
    const DWORD start = GetTickCount();
    MSG msg;
    while (GetTickCount() - start < 2000 && c.box().needsTick()) { // the fade runs on WM_TIMER
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
    CHECK(c.controlPanel.isShown());
    if (c.box().devicePixelRatio() == 1.0) { // the play button at 96 dpi
        const LPARAM at = MAKELPARAM(320, 400 - 8 - 68 + 45);
        SendMessageW(c.hwnd(), WM_MOUSEMOVE, 0, at);
        SendMessageW(c.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, at);
        SendMessageW(c.hwnd(), WM_LBUTTONUP, 0, at);
        CHECK_EQ(plays, 1);
        c.controlPanel.pause();
    }
}

TEST_CASE("win32: editing.textInput: WM_CHAR (surrogate pairs too) as text, keys to onEditKey, all keys wanted") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 200, 100, 7);
    std::string typed;
    std::vector<lmb::Key> keys;
    c.box().onEditText.connect([&](const std::string& t) { typed += t; });
    c.box().onEditKey.connect([&](const lmb::KeyEvent& e) { keys.push_back(e.key); });
    SendMessageW(c.hwnd(), WM_CHAR, L'a', 0);
    CHECK(typed.empty()); // (off)
    c.box().editing.textInput = true;
    SendMessageW(c.hwnd(), WM_CHAR, L'a', 0);
    SendMessageW(c.hwnd(), WM_CHAR, 0x00E4, 0);       // ä
    SendMessageW(c.hwnd(), WM_CHAR, 0xD83D, 0);       // 😀 as a surrogate pair
    SendMessageW(c.hwnd(), WM_CHAR, 0xDE00, 0);
    SendMessageW(c.hwnd(), WM_CHAR, 0x03, 0);         // Ctrl+C's control character: not text
    CHECK(typed == "a\xc3\xa4\xf0\x9f\x98\x80");
    SendMessageW(c.hwnd(), WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(c.hwnd(), WM_KEYDOWN, VK_BACK, 0);
    CHECK((keys == std::vector<lmb::Key>{lmb::Key::Left, lmb::Key::Backspace}));
    MSG m{};
    m.hwnd = c.hwnd();
    m.message = WM_KEYDOWN;
    m.wParam = VK_RETURN; // (in a dialog Enter would press the default button)
    CHECK((SendMessageW(c.hwnd(), WM_GETDLGCODE, VK_RETURN, reinterpret_cast<LPARAM>(&m)) & DLGC_WANTMESSAGE) != 0);
}

TEST_CASE("win32: fullscreen turns the child into a popup and puts it back") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 10, 20, 200, 100, 42);
    c.box().enterFullscreen();
    CHECK(GetParent(c.hwnd()) == nullptr);
    CHECK((GetWindowLongPtrW(c.hwnd(), GWL_STYLE) & WS_POPUP) != 0);
    RECT rc{};
    GetWindowRect(c.hwnd(), &rc);
    CHECK(rc.right - rc.left > 200);
    SendMessageW(c.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(!c.box().fullscreen);
    CHECK(GetParent(c.hwnd()) == parent.hwnd);
    CHECK((GetWindowLongPtrW(c.hwnd(), GWL_STYLE) & WS_CHILD) != 0);
    CHECK_EQ(GetDlgCtrlID(c.hwnd()), 42);
    GetWindowRect(c.hwnd(), &rc);
    MapWindowPoints(nullptr, parent.hwnd, reinterpret_cast<POINT*>(&rc), 2);
    CHECK_EQ(rc.left, 10);
    CHECK_EQ(rc.top, 20);
    CHECK_EQ(rc.right - rc.left, 200);
}

TEST_CASE("win32: fullscreen on the chosen monitor (primary first)") {
    const std::vector<RECT> mons = LoupeMediaBoxControl::monitors();
    REQUIRE(!mons.empty());
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 10, 20, 200, 100, 42);
    c.box().fullscreenScreen = static_cast<int>(mons.size()) - 1; // the last monitor
    c.box().enterFullscreen();
    RECT rc{};
    GetWindowRect(c.hwnd(), &rc);
    const RECT& want = mons.back();
    CHECK(rc.left == want.left && rc.top == want.top && rc.right == want.right && rc.bottom == want.bottom);
    c.box().fullscreenScreen = 99; // no such monitor: the control's own, applied right away
    GetWindowRect(c.hwnd(), &rc);
    CHECK(rc.right - rc.left > 200);
    c.box().exitFullscreen();
    CHECK(GetParent(c.hwnd()) == parent.hwnd);
}

TEST_CASE("win32: keys reach the core; Tab walks the panel, then the next control") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 640, 400, 1);
    HWND button = CreateWindowExW(0, L"BUTTON", L"next", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 410, 80, 24, parent.hwnd, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    REQUIRE(c.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    SetFocus(c.hwnd());
    c.box().processFocusIn(lmb::FocusReason::Tab); // as if tabbed in
    // a dialog asks before the key: the panel wants Tab while it has a next control
    MSG m{};
    m.hwnd = c.hwnd();
    m.message = WM_KEYDOWN;
    m.wParam = VK_TAB;
    CHECK((SendMessageW(c.hwnd(), WM_GETDLGCODE, VK_TAB, reinterpret_cast<LPARAM>(&m)) & DLGC_WANTMESSAGE) != 0);
    int tabs = 0;
    while (GetFocus() == c.hwnd() && tabs < 20) {
        SendMessageW(c.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        ++tabs;
    }
    CHECK_EQ(tabs, 10); // 10 controls without audio (incl. the time range buttons [ ]); the 10th Tab moves on
    CHECK(GetFocus() == button);
    // Escape leaves fullscreen through the core
    SetFocus(c.hwnd());
    c.box().enterFullscreen();
    SendMessageW(c.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(!c.box().fullscreen);
    // after a fullscreen round trip Tab still moves on
    c.box().processFocusIn(lmb::FocusReason::Backtab); // the last control
    SetFocus(c.hwnd());
    c.box().processFocusIn(lmb::FocusReason::Backtab);
    SendMessageW(c.hwnd(), WM_KEYDOWN, VK_TAB, 0);
    CHECK(GetFocus() == button);
    DestroyWindow(button);
}

namespace {
HWND makeToolWindow(HWND owner, int w, int h) { // a host window: here a plain top-level popup
    return CreateWindowExW(0, L"STATIC", L"tools", WS_POPUP, 0, 0, w, h, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
}
RECT childRect(HWND child) {
    RECT r{};
    GetWindowRect(child, &r);
    MapWindowPoints(nullptr, GetParent(child), reinterpret_cast<POINT*>(&r), 2);
    return r;
}
bool visible(HWND w) { return (GetWindowLongPtrW(w, GWL_STYLE) & WS_VISIBLE) != 0; }
void timers(LoupeMediaBoxControl& c, int ms) { // the window timers, run by hand (time goes on meanwhile)
    for (int t = 0; t < ms; t += 10) {
        Sleep(10);
        SendMessageW(c.hwnd(), WM_TIMER, 0x4C4D, 0); // tick
        SendMessageW(c.hwnd(), WM_TIMER, 0x4C4E, 0); // dock hover / focus
    }
}
} // namespace

TEST_CASE("win32: a dock window becomes a child that slides in at the edge") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 400, 300);
    CHECK((GetWindowLongPtrW(c.hwnd(), GWL_STYLE) & WS_CLIPCHILDREN) != 0);
    HWND tools = makeToolWindow(parent.hwnd, 120, 50);
    c.setDockWindow(lmb::DockSide::Left, tools);
    CHECK(c.dockWindow(lmb::DockSide::Left) == tools);
    CHECK(GetParent(tools) == c.hwnd());
    CHECK((GetWindowLongPtrW(tools, GWL_STYLE) & WS_CHILD) != 0);
    CHECK(c.docks.left.enabled);
    CHECK_EQ(c.docks.left.size.get(), 120.0 / c.box().devicePixelRatio()); // from the window's width
    CHECK(!visible(tools));
    c.docks.left.slideTime = 0;
    c.docks.left.show();
    CHECK(visible(tools));
    RECT r = childRect(tools);
    CHECK(r.left == 0 && r.top == 0 && r.right == 120 && r.bottom == 300);
    c.docks.left.hide();
    CHECK(!visible(tools));
    // pinned: the view gets the rest
    c.docks.left.mode = lmb::DockMode::Pinned;
    CHECK(visible(tools));
    const lmb::RectF free = c.docks.freeArea();
    CHECK(free.x == 120 && free.width == 280);
    // removed: hidden, back to its old parent and style
    c.setDockWindow(lmb::DockSide::Left, nullptr);
    CHECK(!c.docks.left.enabled);
    CHECK(GetParent(tools) == nullptr || GetParent(tools) == parent.hwnd); // a popup's "parent" is its owner
    CHECK((GetWindowLongPtrW(tools, GWL_STYLE) & WS_POPUP) != 0);
    CHECK(!visible(tools));
    DestroyWindow(tools);
}

TEST_CASE("win32: the pointer and the keyboard focus in the dock window keep it open") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 400, 300);
    HWND tools = makeToolWindow(parent.hwnd, 100, 50);
    c.setDockWindow(lmb::DockSide::Right, tools);
    lmb::Dock& d = c.docks.right;
    d.hideDelay = 0.05;
    // the cursor at the right edge reveals it
    SendMessageW(c.hwnd(), WM_MOUSEMOVE, 0, pointParam(398, 150));
    timers(c, 250);
    REQUIRE(d.progress() == 1.0);
    // the cursor moves into the dock window: the control gets a leave, the poll sees the cursor there
    POINT in{350, 150};
    ClientToScreen(c.hwnd(), &in);
    LoupeMediaBoxControl::setCursorPosForTests(&in);
    SendMessageW(c.hwnd(), WM_MOUSELEAVE, 0, 0);
    timers(c, 300);
    CHECK_EQ(d.progress(), 1.0);
    // out of everything
    POINT out{-500, -500};
    LoupeMediaBoxControl::setCursorPosForTests(&out);
    timers(c, 400);
    CHECK(!d.isShown());
    CHECK(!visible(tools));
    // keyboard focus in a control inside the dock window
    HWND edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 5, 5, 80, 20, tools, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    d.show();
    timers(c, 250);
    d.hide(); // AutoReveal again; only the focus keeps it
    SetFocus(edit);
    timers(c, 300);
    CHECK_EQ(d.progress(), 1.0);
    SetFocus(c.hwnd());
    timers(c, 400);
    CHECK(!d.isShown());
    LoupeMediaBoxControl::setCursorPosForTests(nullptr);
}

TEST_CASE("win32: a custom control panel; dock windows go along into fullscreen") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 400, 300);
    REQUIRE(c.layers.add().load(LMB_TEST_DATA_DIR "/gif/anim_keep.gif"));
    HWND panel = makeToolWindow(parent.hwnd, 300, 40);
    c.setCustomControlPanel(panel);
    CHECK(c.docks.bottom.role == lmb::DockRole::ControlPanel);
    CHECK_EQ(c.docks.bottom.size.get(), 40.0 / c.box().devicePixelRatio());
    timers(c, 300);
    CHECK(!c.controlPanel.isShown()); // the built-in one steps back
    CHECK(visible(panel));             // paused with media: shown
    RECT r = childRect(panel);
    CHECK(r.left == 0 && r.right == 400 && r.bottom == 300 && r.top == 260);
    c.box().enterFullscreen();
    CHECK(GetParent(panel) == c.hwnd()); // still the control's child
    timers(c, 100);
    RECT cr{};
    GetClientRect(c.hwnd(), &cr);
    r = childRect(panel);
    CHECK(r.right == cr.right && r.bottom == cr.bottom); // at the bottom of the fullscreen window
    c.box().exitFullscreen();
}

TEST_CASE("win32: Alt alone (a system key) asks for the host's menu in fullscreen; AltGr doesn't") {
    Parent parent;
    LoupeMediaBoxControl c(parent.hwnd, 0, 0, 400, 300, 7);
    int requests = 0;
    lmb::ScopedConnection conn = c.box().onFullscreenMenuRequest.connect([&] { ++requests; });
    c.box().enterFullscreen();
    SendMessageW(c.hwnd(), WM_SYSKEYDOWN, VK_MENU, 1 << 29);
    SendMessageW(c.hwnd(), WM_SYSKEYUP, VK_MENU, (1 << 29) | (1u << 31) | (1 << 30));
    CHECK_EQ(requests, 1); // (no menu bar on the host: nothing pops up)
    SendMessageW(c.hwnd(), WM_SYSKEYDOWN, VK_MENU, (1 << 29) | (1 << 24)); // right Alt = AltGr
    SendMessageW(c.hwnd(), WM_SYSKEYUP, VK_MENU, (1 << 29) | (1 << 24) | (1u << 31) | (1 << 30));
    CHECK_EQ(requests, 1);
    c.box().exitFullscreen();
}
