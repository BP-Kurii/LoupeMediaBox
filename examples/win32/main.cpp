// lmb_win32_example: the LoupeMediaBox as a native Win32 control.
//
//   lmb_win32_example.exe [--docks] [--screenshot out.png] [image ...]   (default: example.jpg if present)
//
// --docks: a tool window at the left edge (slides in when the cursor touches it).
//
// Keys: Ctrl+O open, F fit, G fill, 1 100 %, + / - zoom, P pan mode.
// Mouse: wheel zooms to the cursor, drag pans.

#include "lmb/win32/loupe_media_box_control.h" // includes <windows.h> first

#include <commdlg.h>
#include <shellapi.h>

#include <cstdio>
#include <string>
#include <vector>

using lmb::win32::LoupeMediaBoxControl;

namespace {

enum Command : WORD { CmdOpen = 1, CmdFit, CmdFill, CmdOriginal, CmdZoomIn, CmdZoomOut, CmdPanMode, CmdPinTools, CmdMinimap };

LoupeMediaBoxControl* g_box = nullptr;
HWND g_frame = nullptr;

void updateTitle() {
    wchar_t title[200];
    swprintf(title, 200, L"LoupeMediaBox – Win32 example (core %hs)   %.1f %%", LMB_VERSION_STRING,
             g_box ? g_box->zoom.factor.get() * 100.0 : 100.0);
    SetWindowTextW(g_frame, title);
}

void openDialog() {
    std::vector<wchar_t> buf(32768, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_frame;
    ofn.lpstrFilter = L"Images (*.jpg;*.jpeg;*.png;*.bmp)\0*.jpg;*.jpeg;*.png;*.bmp\0All files\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = static_cast<DWORD>(buf.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn))
        return;
    // single file: full path; several: folder, then names (NUL separated)
    std::wstring first = buf.data();
    const wchar_t* p = buf.data() + first.size() + 1;
    if (*p == L'\0') {
        g_box->addLayerFromFile(first);
        return;
    }
    while (*p) {
        const std::wstring name = p;
        g_box->addLayerFromFile(first + L"\\" + name);
        p += name.size() + 1;
    }
}

LRESULT CALLBACK frameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE:
        if (g_box)
            MoveWindow(g_box->hwnd(), 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_SETFOCUS:
        if (g_box)
            SetFocus(g_box->hwnd());
        return 0;
    case WM_COMMAND:
        if (!g_box)
            break;
        switch (LOWORD(wp)) {
        case CmdOpen: openDialog(); break;
        case CmdFit: g_box->zoom.zoomFit(); break;
        case CmdFill: g_box->zoom.zoomFill(); break;
        case CmdOriginal: g_box->zoom.zoomOriginal(); break;
        case CmdZoomIn: g_box->zoom.zoomIn(); break;
        case CmdZoomOut: g_box->zoom.zoomOut(); break;
        case CmdPinTools: {
            lmb::Dock& d = g_box->docks.left;
            d.mode = d.mode == lmb::DockMode::Pinned ? lmb::DockMode::AutoReveal : lmb::DockMode::Pinned;
            break;
        }
        case CmdMinimap: g_box->box().toggleMinimap(); break;
        case CmdPanMode:
            g_box->zoom.panModeActive() ? g_box->zoom.exitPanMode() : g_box->zoom.enterPanMode();
            break;
        default: break;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// The tool window for --docks: buttons whose WM_COMMAND goes to the frame.
LRESULT CALLBACK toolsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND:
        if (HIWORD(wp) == BN_CLICKED) {
            SendMessageW(g_frame, WM_COMMAND, MAKEWPARAM(LOWORD(wp), 0), 0);
            SetFocus(g_box->hwnd()); // keys go to the view again
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND createTools(HINSTANCE instance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = toolsProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"LmbWin32ExampleTools";
    RegisterClassExW(&wc);
    const int w = 170;
    HWND tools = CreateWindowExW(0, wc.lpszClassName, L"Tools", WS_POPUP, 0, 0, w, 400, g_frame, nullptr, instance, nullptr);
    const struct {
        const wchar_t* text;
        WORD id;
    } buttons[] = {{L"Open...", CmdOpen}, {L"Fit", CmdFit}, {L"100 %", CmdOriginal}, {L"Minimap", CmdMinimap}, {L"Pin this bar", CmdPinTools}};
    int y = 10;
    for (const auto& b : buttons) {
        CreateWindowExW(0, L"BUTTON", b.text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 10, y, w - 20, 30, tools,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(b.id)), instance, nullptr);
        y += 38;
    }
    return tools;
}

bool saveScreenshot(const std::wstring& path) {
    RECT rc{};
    GetClientRect(g_box->hwnd(), &rc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = rc.right;
    bi.bmiHeader.biHeight = -rc.bottom;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(dc, dib);
    SendMessageW(g_box->hwnd(), WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    lmb::Image img(rc.right, rc.bottom);
    const auto* src = static_cast<const std::uint8_t*>(bits);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const std::uint8_t* p = src + (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width()) + static_cast<std::size_t>(x)) * 4u;
            img.setPixelColor(x, y, lmb::Color::fromRgb(p[2], p[1], p[0]));
        }
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(dib);
    std::string error;
    return lmb::PngSaveOptions().save(img, LoupeMediaBoxControl::toUtf8(path), &error);
}

} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show) {
    // Physical pixels: 100 % zoom = one image pixel per screen pixel.
    SetProcessDPIAware();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> files;
    std::wstring screenshot;
    bool docks = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--screenshot" && i + 1 < argc)
            screenshot = argv[++i];
        else if (a == L"--docks")
            docks = true;
        else
            files.push_back(a);
    }
    LocalFree(argv);
    if (files.empty() && GetFileAttributesW(L"example.jpg") != INVALID_FILE_ATTRIBUTES)
        files.push_back(L"example.jpg");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = frameProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LmbWin32Example";
    RegisterClassExW(&wc);
    g_frame = CreateWindowExW(0, wc.lpszClassName, L"LoupeMediaBox", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                              1280, 800, nullptr, nullptr, instance, nullptr);

    RECT rc{};
    GetClientRect(g_frame, &rc);
    LoupeMediaBoxControl box(g_frame, 0, 0, rc.right, rc.bottom);
    g_box = &box;
    box.box().onZoomChange.connect([](double) { updateTitle(); });
    if (docks)
        box.setDockWindow(lmb::DockSide::Left, createTools(instance));
    for (const std::wstring& f : files)
        box.addLayerFromFile(f);
    updateTitle();

    if (!screenshot.empty()) { // headless check: render the hidden window and quit
        const bool ok = saveScreenshot(screenshot);
        g_box = nullptr;
        return ok ? 0 : 1;
    }

    ShowWindow(g_frame, show);
    SetFocus(box.hwnd());

    ACCEL keys[] = {
        {FVIRTKEY | FCONTROL, 'O', CmdOpen}, {FVIRTKEY, 'F', CmdFit},          {FVIRTKEY, 'G', CmdFill},
        {FVIRTKEY, '1', CmdOriginal},       {FVIRTKEY, VK_ADD, CmdZoomIn},     {FVIRTKEY, VK_OEM_PLUS, CmdZoomIn},
        {FVIRTKEY, VK_SUBTRACT, CmdZoomOut}, {FVIRTKEY, VK_OEM_MINUS, CmdZoomOut}, {FVIRTKEY, 'P', CmdPanMode},
    };
    HACCEL accel = CreateAcceleratorTableW(keys, static_cast<int>(sizeof(keys) / sizeof(keys[0])));
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(g_frame, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DestroyAcceleratorTable(accel);
    g_box = nullptr;
    return 0;
}
