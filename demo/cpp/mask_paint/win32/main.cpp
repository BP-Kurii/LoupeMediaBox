// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C++ with plain Win32.
//
// A label map over the image (class colors with an opacity), a pixel-exact brush with the
// library's brush cursor, an eraser, a fill by color, undo/redo, the mask as a gray PNG.
// The logic is in ../mask_core.h (shared with the Qt6 version).
//
//   lmb_demo_maskpaint_win32.exe [image [mask.png]]
//   lmb_demo_maskpaint_win32.exe --selftest out-dir     (hidden window; CTest runs it under Wine)

#include "lmb/win32/loupe_media_box_control.h" // includes <windows.h> first

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <memory>
#include <string>
#include <vector>

#include "../mask_core.h"
#include "../../win32_actions.h"

using lmb::win32::LoupeMediaBoxControl;

namespace {

enum Id : WORD {
    CmdOpen = 100, CmdLoadMask, CmdSaveMask, CmdSaveOverlay, CmdQuit, CmdUndo, CmdRedo, CmdSmaller, CmdLarger, CmdFit, CmdOriginal, CmdGrid,
    IdToolFirst = 200, IdClasses = 220, IdRadius, IdTolerance, IdOpacity, IdShow,
};

std::wstring wide(const std::string& s) { return LoupeMediaBoxControl::toWide(s); }
std::string utf8(const std::wstring& s) { return LoupeMediaBoxControl::toUtf8(s); }

class MaskPaint {
public:
    HINSTANCE instance = nullptr;
    HWND frame = nullptr, panel = nullptr, status = nullptr;
    HMENU menu = nullptr, editMenu = nullptr, selectMenu = nullptr;
    std::unique_ptr<demo::Win32Actions> actions; // the core's commands (copy, paste, the selection, ...)
    std::unique_ptr<LoupeMediaBoxControl> view;
    std::unique_ptr<demo::MaskCore> core;
    bool updating = false;

    void create(HINSTANCE inst, bool visible) {
        instance = inst;
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        wc.lpfnWndProc = frameProc;
        wc.lpszClassName = L"LmbDemoMaskPaint";
        RegisterClassExW(&wc);
        wc.lpfnWndProc = panelProc;
        wc.lpszClassName = L"LmbDemoMaskPaintPanel";
        RegisterClassExW(&wc);
        buildMenu();
        frame = CreateWindowExW(0, L"LmbDemoMaskPaint", L"LoupeMediaBox Mask Paint", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1200, 800, nullptr,
                                menu, inst, this);
        RECT rc{};
        GetClientRect(frame, &rc);
        view = std::make_unique<LoupeMediaBoxControl>(frame, 0, 0, rc.right, rc.bottom - 22);
        status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP, 6, rc.bottom - 20, rc.right - 12, 18, frame, nullptr, inst, nullptr);
        core = std::make_unique<demo::MaskCore>(view->box(), [this] { refresh(); },
                                                [this](const std::string& m) { SetWindowTextW(status, wide(m).c_str()); });
        view->box().onEditHover.connect([this](const lmb::EditEvent& e) { showPixel(e.x, e.y); });
        view->box().onEditMove.connect([this](const lmb::EditEvent& e) { showPixel(e.x, e.y); });
        actions = std::make_unique<demo::Win32Actions>(core->actions(), WORD{600});
        actions->addToMenus({{"Edit", editMenu}, {"Select", selectMenu}});
        DrawMenuBar(frame);
        buildPanel();
        refresh();
        if (visible) {
            ShowWindow(frame, SW_SHOW);
            SetFocus(view->hwnd());
        }
    }

    HWND child(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, WORD id) {
        return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, panel, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    }

    void buildPanel() {
        panel = CreateWindowExW(0, L"LmbDemoMaskPaintPanel", nullptr, WS_POPUP, 0, 0, 220, 700, frame, nullptr, instance, this);
        int y = 8;
        for (std::size_t i = 0; i < std::size(demo::kMaskTools); ++i, y += 26)
            child(L"BUTTON", wide(demo::maskToolLabel(demo::kMaskTools[i])).c_str(), BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP : 0u), 8, y, 200, 24,
                  static_cast<WORD>(IdToolFirst + i));
        child(L"STATIC", L"Classes", 0, 8, y + 4, 200, 18, 0);
        HWND list = child(L"LISTBOX", nullptr, WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 8, y + 24, 200, 170, IdClasses);
        const auto& cls = demo::maskClasses();
        for (std::size_t i = 0; i < cls.size(); ++i)
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>((std::to_wstring(i) + L"  " + wide(cls[i].name)).c_str()));
        y += 204;
        auto slider = [&](const wchar_t* label, WORD id, int lo, int hi, int value) {
            child(L"STATIC", label, 0, 8, y, 200, 18, 0);
            HWND t = child(TRACKBAR_CLASSW, nullptr, TBS_NOTICKS, 8, y + 18, 200, 26, id);
            SendMessageW(t, TBM_SETRANGE, TRUE, MAKELPARAM(lo, hi));
            SendMessageW(t, TBM_SETPOS, TRUE, value);
            y += 50;
        };
        slider(L"Brush radius (px)", IdRadius, 0, 100, core->radius());
        slider(L"Fill tolerance", IdTolerance, 0, 255, core->tolerance);
        slider(L"Mask opacity %", IdOpacity, 0, 100, 60);
        HWND show = child(L"BUTTON", L"Show the mask", BS_AUTOCHECKBOX, 8, y, 200, 24, IdShow);
        SendMessageW(show, BM_SETCHECK, BST_CHECKED, 0);
        view->setDockWindow(lmb::DockSide::Right, panel);
        view->box().docks.right.mode = lmb::DockMode::Pinned;
        view->box().docks.right.size = 220;
    }

    void buildMenu() {
        menu = CreateMenu();
        auto sub = [&](const wchar_t* title) {
            HMENU m = CreatePopupMenu();
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(m), title);
            return m;
        };
        HMENU f = sub(L"&File");
        AppendMenuW(f, MF_STRING, CmdOpen, L"&Open image...\tCtrl+O");
        AppendMenuW(f, MF_STRING, CmdLoadMask, L"&Load mask...\tCtrl+L");
        AppendMenuW(f, MF_STRING, CmdSaveMask, L"&Save mask...\tCtrl+S");
        AppendMenuW(f, MF_STRING, CmdSaveOverlay, L"Save the colored &overlay...");
        AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(f, MF_STRING, CmdQuit, L"&Quit");
        HMENU e = sub(L"&Edit");
        editMenu = e;
        AppendMenuW(e, MF_STRING, CmdUndo, L"&Undo\tCtrl+Z");
        AppendMenuW(e, MF_STRING, CmdRedo, L"&Redo\tCtrl+Y");
        AppendMenuW(e, MF_STRING, CmdSmaller, L"Smaller brush\t[");
        AppendMenuW(e, MF_STRING, CmdLarger, L"Larger brush\t]");
        selectMenu = sub(L"&Select");
        HMENU v = sub(L"&View");
        AppendMenuW(v, MF_STRING, CmdFit, L"Fit\tCtrl+0");
        AppendMenuW(v, MF_STRING, CmdOriginal, L"100 %\tCtrl+1");
        AppendMenuW(v, MF_STRING | MF_CHECKED, CmdGrid, L"Pixel grid");
    }

    void showPixel(int x, int y) {
        const int c = core->labelAt(x, y);
        if (c < 0)
            return;
        wchar_t t[128];
        swprintf(t, 128, L"x %d  y %d   class %d (%ls)", x, y, c, wide(demo::maskClasses()[static_cast<std::size_t>(c)].name).c_str());
        SetWindowTextW(status, t);
    }

    void refresh() {
        if (!core || !panel)
            return;
        updating = true;
        for (std::size_t i = 0; i < std::size(demo::kMaskTools); ++i)
            SendDlgItemMessageW(panel, IdToolFirst + static_cast<int>(i), BM_SETCHECK, demo::kMaskTools[i] == core->tool() ? BST_CHECKED : BST_UNCHECKED, 0);
        SendDlgItemMessageW(panel, IdClasses, LB_SETCURSEL, static_cast<WPARAM>(core->activeClass), 0);
        updating = false;
    }

    std::wstring fileDialog(bool save, const wchar_t* title, const wchar_t* name = L"") {
        wchar_t path[MAX_PATH] = {};
        wcsncpy(path, name, MAX_PATH - 1);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = frame;
        ofn.lpstrTitle = title;
        ofn.lpstrFilter = save ? L"PNG\0*.png\0" : L"Images\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST;
        return (save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn)) ? std::wstring(path) : std::wstring();
    }

    void setRadius(int r) {
        core->setRadius(r);
        SendDlgItemMessageW(panel, IdRadius, TBM_SETPOS, TRUE, core->radius());
    }

    void command(WORD id, WORD code) {
        if (actions && actions->run(id))
            return;
        if (id >= IdToolFirst && id < IdToolFirst + std::size(demo::kMaskTools)) {
            if (!updating)
                core->setTool(demo::kMaskTools[id - IdToolFirst]);
            return;
        }
        auto& b = view->box();
        switch (id) {
        case CmdOpen:
            if (auto f = fileDialog(false, L"Open image"); !f.empty())
                core->openImage(utf8(f));
            break;
        case CmdLoadMask:
            if (auto f = fileDialog(false, L"Load mask"); !f.empty())
                core->loadMask(utf8(f));
            break;
        case CmdSaveMask:
            if (auto f = fileDialog(true, L"Save mask", L"mask.png"); !f.empty())
                core->saveMask(utf8(f));
            break;
        case CmdSaveOverlay:
            if (auto f = fileDialog(true, L"Save overlay", L"overlay.png"); !f.empty())
                core->saveOverlay(utf8(f));
            break;
        case CmdQuit: DestroyWindow(frame); break;
        case CmdUndo: core->undo(); break;
        case CmdRedo: core->redo(); break;
        case CmdSmaller: setRadius(core->radius() - 1); break;
        case CmdLarger: setRadius(core->radius() + 1); break;
        case CmdFit: b.zoom.zoomFit(); break;
        case CmdOriginal: b.zoom.zoomOriginal(); break;
        case CmdGrid: {
            const bool on = (GetMenuState(menu, CmdGrid, MF_BYCOMMAND) & MF_CHECKED) == 0;
            CheckMenuItem(menu, CmdGrid, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
            b.editing.pixelGrid = on;
            break;
        }
        case IdClasses:
            if (code == LBN_SELCHANGE && !updating)
                core->activeClass = static_cast<int>(SendDlgItemMessageW(panel, IdClasses, LB_GETCURSEL, 0, 0));
            break;
        case IdShow: core->setOverlayVisible(IsDlgButtonChecked(panel, IdShow) == BST_CHECKED); break;
        default: break;
        }
    }

    void scroll(HWND bar) {
        const int pos = static_cast<int>(SendMessageW(bar, TBM_GETPOS, 0, 0));
        switch (GetDlgCtrlID(bar)) {
        case IdRadius: core->setRadius(pos); break;
        case IdTolerance: core->tolerance = pos; break;
        case IdOpacity: core->setOverlayOpacity(pos / 100.0); break;
        default: break;
        }
    }

    static MaskPaint* from(HWND hwnd, UINT msg, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* p = static_cast<MaskPaint*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
            return p;
        }
        return reinterpret_cast<MaskPaint*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    static LRESULT CALLBACK frameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        MaskPaint* m = from(hwnd, msg, lp);
        if (!m || !m->view)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_SIZE:
            MoveWindow(m->view->hwnd(), 0, 0, LOWORD(lp), HIWORD(lp) - 22, TRUE);
            MoveWindow(m->status, 6, HIWORD(lp) - 20, LOWORD(lp) - 12, 18, TRUE);
            return 0;
        case WM_SETFOCUS: SetFocus(m->view->hwnd()); return 0;
        case WM_INITMENUPOPUP:
            if (auto* self = from(hwnd, msg, lp); self && self->actions)
                self->actions->update();
            break;
        case WM_COMMAND: m->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK panelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        MaskPaint* m = from(hwnd, msg, lp);
        if (!m)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_COMMAND: m->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_HSCROLL: m->scroll(reinterpret_cast<HWND>(lp)); return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    SetProcessDPIAware();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args(argv + 1, argv + argc);
    LocalFree(argv);
    const bool test = args.size() == 2 && args[0] == L"--selftest";
    MaskPaint app;
    app.create(instance, !test);
    if (test) {
        CreateDirectoryW(args[1].c_str(), nullptr);
        const int rc = app.core->selfTest(utf8(args[1]), [] { pump(); });
        DestroyWindow(app.frame);
        return rc;
    }
    if (!args.empty() && app.core->openImage(utf8(args[0])) && args.size() > 1)
        app.core->loadMask(utf8(args[1]));
    std::vector<ACCEL> keys = {{FVIRTKEY | FCONTROL, 'O', CmdOpen},      {FVIRTKEY | FCONTROL, 'L', CmdLoadMask}, {FVIRTKEY | FCONTROL, 'S', CmdSaveMask},
                    {FVIRTKEY | FCONTROL, 'Z', CmdUndo},      {FVIRTKEY | FCONTROL, 'Y', CmdRedo},     {FVIRTKEY, VK_OEM_4, CmdSmaller},
                    {FVIRTKEY, VK_OEM_6, CmdLarger},           {FVIRTKEY | FCONTROL, '0', CmdFit},      {FVIRTKEY | FCONTROL, '1', CmdOriginal}};
    app.actions->addAccelerators(keys);
    HACCEL accel = CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()));
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        if (!TranslateAcceleratorW(app.frame, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    DestroyAcceleratorTable(accel);
    return 0;
}
