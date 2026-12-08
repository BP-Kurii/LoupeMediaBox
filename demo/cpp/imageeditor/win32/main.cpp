// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C++ with plain Win32.
//
// Tools on the left and the layers panel on the right live in the box's dock areas
// (pinned; Tab hides both): layers and groups, styles, masks, transforms, effects, the
// document, .lmb open/save, export, and brush / eraser / mask painting with undo
// (../editor_core.h, shared with the Qt6 version).
//
//   lmb_demo_imageeditor_win32.exe [images...]
//   lmb_demo_imageeditor_win32.exe --selftest out-dir     (hidden window; CTest runs it under Wine)

#include "lmb/win32/loupe_media_box_control.h" // includes <windows.h> first

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "../editor_core.h"
#include "../../win32_actions.h"
#include "../../win32_style_dialog.h"

using lmb::win32::LoupeMediaBoxControl;

namespace {

enum Id : WORD {
    CmdNew = 100, CmdOpenImage, CmdOpenLmb, CmdSaveLmb, CmdImport, CmdExport, CmdExportLayer, CmdQuit, CmdUndo,
    CmdDocSize, CmdTurnCw, CmdTurnCcw, CmdDocAuto, CmdFit, CmdOriginal, CmdGrid, CmdMinimap, CmdNearest, CmdPanels,
    IdToolFirst = 200, // + tool index
    IdColor = 220, IdSize, IdStrength,
    IdList = 240, IdAdd, IdGroup, IdOpenLayer, IdUp, IdDown, IdInto, IdOut, IdDelete, IdName, IdOpacity, IdBlend, IdScope,
    IdAddMask, IdRemoveMask, IdMaskOn, IdMaskInvert, IdX, IdY, IdScale, IdAngle, IdFlipH, IdFlipV, IdApply, IdResetTransform, IdEffects,
    IdVisible, IdLayerStyle,
    IdEffectFirst = 300,
};

struct Effect {
    const wchar_t* label;
    lmb::Property<double> lmb::Adjustments::*prop;
    double lo, hi;
};
const Effect kEffects[] = {
    {L"Brightness", &lmb::Adjustments::brightness, -1, 1}, {L"Contrast", &lmb::Adjustments::contrast, 0, 3},
    {L"Gamma", &lmb::Adjustments::gamma, 0.2, 3},         {L"Saturation", &lmb::Adjustments::saturation, 0, 3},
    {L"Hue", &lmb::Adjustments::hue, -180, 180},          {L"Shadows", &lmb::Adjustments::shadows, 0, 1},
    {L"Highlights", &lmb::Adjustments::highlights, 0, 1}, {L"Sharpen", &lmb::Adjustments::sharpen, 0, 3},
    {L"Denoise", &lmb::Adjustments::denoiseLumaSpatial, 0, 10},
};

std::wstring wide(const std::string& s) { return LoupeMediaBoxControl::toWide(s); }
std::string utf8(const std::wstring& s) { return LoupeMediaBoxControl::toUtf8(s); }

class Editor {
public:
    HINSTANCE instance = nullptr;
    HWND frame = nullptr, tools = nullptr, layersPanel = nullptr, list = nullptr, status = nullptr, effectsWindow = nullptr;
    HMENU menu = nullptr, editMenu = nullptr, selectMenu = nullptr, textMenu = nullptr, viewMenu = nullptr;
    std::unique_ptr<demo::Win32Actions> actions; // the core's commands (copy, paste, the selection, ...)
    std::unique_ptr<LoupeMediaBoxControl> view;
    std::unique_ptr<demo::EditorCore> core;
    std::vector<lmb::Layer*> rows; // the list's layers, top first
    bool refreshPending = false, updating = false;

    lmb::LoupeMediaBox& box() { return view->box(); }

    void create(HINSTANCE inst, bool visible) {
        instance = inst;
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        const struct {
            const wchar_t* name;
            WNDPROC proc;
        } classes[] = {{L"LmbDemoEditor", frameProc}, {L"LmbDemoEditorPanel", panelProc}, {L"LmbDemoEditorEffects", effectsProc}};
        for (const auto& c : classes) {
            wc.lpfnWndProc = c.proc;
            wc.lpszClassName = c.name;
            RegisterClassExW(&wc);
        }
        buildMenu();
        frame = CreateWindowExW(0, L"LmbDemoEditor", L"LoupeMediaBox Image Editor", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1300, 820,
                                nullptr, menu, inst, this);
        RECT rc{};
        GetClientRect(frame, &rc);
        view = std::make_unique<LoupeMediaBoxControl>(frame, 0, 0, rc.right, rc.bottom - 22);
        status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP, 6, rc.bottom - 20, rc.right - 12, 18, frame, nullptr, inst, nullptr);
        core = std::make_unique<demo::EditorCore>(view->box(), [this] { scheduleRefresh(); },
                                                  [this](const std::string& m) { SetWindowTextW(status, wide(m).c_str()); });
        actions = std::make_unique<demo::Win32Actions>(core->actions(), WORD{600});
        actions->addToMenus({{"Edit", editMenu}, {"Select", selectMenu}, {"Text", textMenu}, {"View", viewMenu}});
        DrawMenuBar(frame);
        buildTools();
        buildLayers();
        refresh();
        if (visible) {
            ShowWindow(frame, SW_SHOW);
            SetFocus(view->hwnd());
        }
    }

    HWND child(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, WORD id) {
        return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                               instance, nullptr);
    }

    void buildTools() {
        tools = CreateWindowExW(0, L"LmbDemoEditorPanel", nullptr, WS_POPUP, 0, 0, 150, 560, frame, nullptr, instance, this);
        int y = 8;
        for (std::size_t i = 0; i < std::size(demo::kTools); ++i, y += 30)
            child(tools, L"BUTTON", wide(demo::toolLabel(demo::kTools[i])).c_str(), BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP : 0u), 8, y, 134, 26,
                  static_cast<WORD>(IdToolFirst + i));
        child(tools, L"BUTTON", L"Color...", BS_PUSHBUTTON, 8, y + 4, 134, 26, IdColor);
        child(tools, L"STATIC", L"Size", 0, 8, y + 40, 134, 18, 0);
        HWND size = child(tools, TRACKBAR_CLASSW, nullptr, TBS_NOTICKS, 8, y + 58, 134, 26, IdSize);
        SendMessageW(size, TBM_SETRANGE, TRUE, MAKELPARAM(0, 200));
        SendMessageW(size, TBM_SETPOS, TRUE, 8);
        child(tools, L"STATIC", L"Strength", 0, 8, y + 90, 134, 18, 0);
        HWND strength = child(tools, TRACKBAR_CLASSW, nullptr, TBS_NOTICKS, 8, y + 108, 134, 26, IdStrength);
        SendMessageW(strength, TBM_SETRANGE, TRUE, MAKELPARAM(1, 100));
        SendMessageW(strength, TBM_SETPOS, TRUE, 100);
        view->setDockWindow(lmb::DockSide::Left, tools);
        box().docks.left.mode = lmb::DockMode::Pinned;
        box().docks.left.size = 150;
    }

    void buildLayers() {
        layersPanel = CreateWindowExW(0, L"LmbDemoEditorPanel", nullptr, WS_POPUP, 0, 0, 340, 760, frame, nullptr, instance, this);
        HWND p = layersPanel;
        list = child(p, L"LISTBOX", nullptr, WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 8, 8, 324, 230, IdList);
        const struct {
            const wchar_t* text;
            WORD id;
        } buttons[] = {{L"+", IdAdd}, {L"G", IdGroup}, {L"Open", IdOpenLayer}, {L"Up", IdUp},     {L"Dn", IdDown},
                       {L">G", IdInto}, {L"G<", IdOut}, {L"Del", IdDelete},   {L"Vis", IdVisible}};
        int x = 8;
        for (const auto& b : buttons) {
            child(p, L"BUTTON", b.text, BS_PUSHBUTTON, x, 244, 34, 24, b.id);
            x += 36;
        }
        int y = 278;
        auto label = [&](const wchar_t* t) { child(p, L"STATIC", t, 0, 8, y + 3, 70, 20, 0); };
        label(L"Name");
        child(p, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 80, y, 252, 22, IdName);
        y += 28;
        label(L"Opacity");
        HWND op = child(p, TRACKBAR_CLASSW, nullptr, TBS_NOTICKS, 80, y, 252, 24, IdOpacity);
        SendMessageW(op, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        y += 28;
        label(L"Blend");
        HWND blend = child(p, L"COMBOBOX", nullptr, CBS_DROPDOWNLIST | WS_VSCROLL, 80, y, 252, 300, IdBlend);
        for (int i = 0; i < lmb::kBlendModeCount; ++i)
            SendMessageW(blend, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(lmb::blendModeName(static_cast<lmb::BlendMode>(i))).c_str()));
        y += 28;
        label(L"Scope");
        HWND scope = child(p, L"COMBOBOX", nullptr, CBS_DROPDOWNLIST, 80, y, 252, 200, IdScope);
        for (const wchar_t* s : {L"Global", L"Within group", L"Layer below only"})
            SendMessageW(scope, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
        y += 30;
        label(L"Mask");
        child(p, L"BUTTON", L"Add", BS_PUSHBUTTON, 80, y, 50, 24, IdAddMask);
        child(p, L"BUTTON", L"Remove", BS_PUSHBUTTON, 134, y, 62, 24, IdRemoveMask);
        child(p, L"BUTTON", L"on", BS_AUTOCHECKBOX, 200, y, 44, 24, IdMaskOn);
        child(p, L"BUTTON", L"inverted", BS_AUTOCHECKBOX, 246, y, 86, 24, IdMaskInvert);
        y += 32;
        label(L"x / y");
        child(p, L"EDIT", L"0", WS_BORDER, 80, y, 80, 22, IdX);
        child(p, L"EDIT", L"0", WS_BORDER, 166, y, 80, 22, IdY);
        y += 28;
        label(L"Scale %");
        child(p, L"EDIT", L"100", WS_BORDER, 80, y, 80, 22, IdScale);
        child(p, L"STATIC", L"Angle", 0, 170, y + 3, 50, 20, 0);
        child(p, L"EDIT", L"0", WS_BORDER, 222, y, 60, 22, IdAngle);
        y += 28;
        child(p, L"BUTTON", L"mirror <->", BS_AUTOCHECKBOX, 80, y, 100, 24, IdFlipH);
        child(p, L"BUTTON", L"mirror ^v", BS_AUTOCHECKBOX, 184, y, 100, 24, IdFlipV);
        y += 30;
        child(p, L"BUTTON", L"Apply", BS_PUSHBUTTON, 80, y, 70, 26, IdApply);
        child(p, L"BUTTON", L"Reset", BS_PUSHBUTTON, 154, y, 70, 26, IdResetTransform);
        child(p, L"BUTTON", L"Effects...", BS_PUSHBUTTON, 228, y, 90, 26, IdEffects);
        y += 30;
        child(p, L"BUTTON", L"Layer Style...", BS_PUSHBUTTON, 80, y, 110, 26, IdLayerStyle);
        view->setDockWindow(lmb::DockSide::Right, layersPanel);
        box().docks.right.mode = lmb::DockMode::Pinned;
        box().docks.right.size = 340;
    }

    void buildMenu() {
        menu = CreateMenu();
        auto sub = [&](const wchar_t* title) {
            HMENU m = CreatePopupMenu();
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(m), title);
            return m;
        };
        HMENU f = sub(L"&File");
        AppendMenuW(f, MF_STRING, CmdNew, L"&New (1920 x 1080)");
        AppendMenuW(f, MF_STRING, CmdOpenImage, L"&Open image...\tCtrl+O");
        AppendMenuW(f, MF_STRING, CmdOpenLmb, L"Open .&lmb...");
        AppendMenuW(f, MF_STRING, CmdSaveLmb, L"&Save .lmb...\tCtrl+S");
        AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(f, MF_STRING, CmdImport, L"Import as layer...");
        AppendMenuW(f, MF_STRING, CmdExport, L"&Export picture...");
        AppendMenuW(f, MF_STRING, CmdExportLayer, L"Export &layer...");
        AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(f, MF_STRING, CmdQuit, L"&Quit");
        HMENU e = sub(L"&Edit");
        editMenu = e;
        AppendMenuW(e, MF_STRING, CmdUndo, L"&Undo\tCtrl+Z");
        HMENU d = sub(L"&Document");
        AppendMenuW(d, MF_STRING, CmdDocSize, L"Grow by 100 px");
        AppendMenuW(d, MF_STRING, CmdTurnCw, L"Turn 90° clockwise");
        AppendMenuW(d, MF_STRING, CmdTurnCcw, L"Turn 90° counter-clockwise");
        AppendMenuW(d, MF_STRING, CmdDocAuto, L"Automatic size");
        selectMenu = sub(L"&Select");
        textMenu = sub(L"&Text");
        HMENU v = sub(L"&View");
        viewMenu = v;
        AppendMenuW(v, MF_STRING, CmdFit, L"Fit\tCtrl+0");
        AppendMenuW(v, MF_STRING, CmdOriginal, L"100 %\tCtrl+1");
        AppendMenuW(v, MF_STRING | MF_CHECKED, CmdGrid, L"Pixel grid (from 800 %)");
        AppendMenuW(v, MF_STRING, CmdMinimap, L"Minimap");
        AppendMenuW(v, MF_STRING, CmdNearest, L"Pixel-exact zoom (nearest)");
        AppendMenuW(v, MF_STRING, CmdPanels, L"Hide / show the panels (Tab)");
    }

    bool flip(WORD id) {
        const bool on = (GetMenuState(menu, id, MF_BYCOMMAND) & MF_CHECKED) == 0;
        CheckMenuItem(menu, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
        return on;
    }

    // ---- refresh ----
    void scheduleRefresh() {
        if (!refreshPending && frame) {
            refreshPending = true;
            PostMessageW(frame, WM_APP, 0, 0);
        }
    }

    void refresh() {
        refreshPending = false;
        updating = true;
        for (std::size_t i = 0; i < std::size(demo::kTools); ++i)
            SendMessageW(GetDlgItem(tools, IdToolFirst + static_cast<int>(i)), BM_SETCHECK, demo::kTools[i] == core->tool() ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        rows.clear();
        int selected = -1;
        core->walk([&](lmb::Layer& l, int depth) {
            std::string text(static_cast<std::size_t>(depth) * 4, ' ');
            text += l.isGroup() ? "[G] " : "";
            text += l.name.get().empty() ? "(layer)" : l.name.get();
            text += std::string("   ") + lmb::blendModeName(l.blendMode) + " " + std::to_string(static_cast<int>(std::lround(l.opacity * 100))) + " %";
            if (l.hasMask())
                text += "  mask";
            if (!l.visible)
                text += "  (hidden)";
            if (&l == core->current())
                selected = static_cast<int>(rows.size());
            rows.push_back(&l);
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(text).c_str()));
        });
        SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(selected), 0);
        if (lmb::Layer* l = core->current()) {
            SetDlgItemTextW(layersPanel, IdName, wide(l->name).c_str());
            SendDlgItemMessageW(layersPanel, IdOpacity, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(l->opacity * 100)));
            SendDlgItemMessageW(layersPanel, IdBlend, CB_SETCURSEL, static_cast<WPARAM>(l->blendMode.get()), 0);
            SendDlgItemMessageW(layersPanel, IdScope, CB_SETCURSEL, static_cast<WPARAM>(l->blendScope.get()), 0);
            CheckDlgButton(layersPanel, IdMaskOn, l->maskEnabled ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(layersPanel, IdMaskInvert, l->maskInverted ? BST_CHECKED : BST_UNCHECKED);
            const lmb::TransformSettings t = l->transform.settings();
            auto num = [&](WORD id, double v) { SetDlgItemTextW(layersPanel, id, std::to_wstring(std::lround(v * 10) / 10.0).substr(0, 8).c_str()); };
            num(IdX, t.x);
            num(IdY, t.y);
            num(IdScale, t.scaleX * 100);
            num(IdAngle, t.angle);
            CheckDlgButton(layersPanel, IdFlipH, t.flipHorizontal ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(layersPanel, IdFlipV, t.flipVertical ? BST_CHECKED : BST_UNCHECKED);
        }
        updating = false;
    }

    double number(WORD id) {
        wchar_t buf[64] = {};
        GetDlgItemTextW(layersPanel, id, buf, 64);
        return wcstod(buf, nullptr);
    }

    void applyTransform() {
        lmb::Layer* l = core->current();
        if (!l || l->isGroup())
            return;
        lmb::TransformSettings t;
        t.x = number(IdX);
        t.y = number(IdY);
        t.scaleX = t.scaleY = std::max(0.01, number(IdScale)) / 100.0;
        t.angle = number(IdAngle);
        t.flipHorizontal = IsDlgButtonChecked(layersPanel, IdFlipH) == BST_CHECKED;
        t.flipVertical = IsDlgButtonChecked(layersPanel, IdFlipV) == BST_CHECKED;
        l->transform.setSettings(t);
    }

    // ---- dialogs ----
    std::wstring fileDialog(bool save, const wchar_t* title, const wchar_t* filter, const wchar_t* name = L"") {
        wchar_t path[MAX_PATH] = {};
        wcsncpy(path, name, MAX_PATH - 1);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = frame;
        ofn.lpstrTitle = title;
        ofn.lpstrFilter = filter;
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST;
        return (save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn)) ? std::wstring(path) : std::wstring();
    }

    void showEffects() {
        lmb::Layer* l = core->current();
        if (!l)
            return;
        if (effectsWindow)
            DestroyWindow(effectsWindow);
        const int n = static_cast<int>(std::size(kEffects));
        effectsWindow = CreateWindowExW(WS_EX_TOOLWINDOW, L"LmbDemoEditorEffects", (L"Effects: " + wide(l->name)).c_str(),
                                        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 440, 50 + n * 30, frame, nullptr, instance, this);
        for (int i = 0; i < n; ++i) {
            const Effect& e = kEffects[i];
            child(effectsWindow, L"STATIC", e.label, 0, 10, 12 + i * 30, 120, 20, 0);
            HWND t = child(effectsWindow, TRACKBAR_CLASSW, nullptr, TBS_NOTICKS, 130, 8 + i * 30, 280, 26, static_cast<WORD>(IdEffectFirst + i));
            SendMessageW(t, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
            SendMessageW(t, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(((l->adjustments.*e.prop).get() - e.lo) / (e.hi - e.lo) * 1000)));
        }
        ShowWindow(effectsWindow, SW_SHOW);
    }

    void effectMoved(HWND bar) {
        const int i = GetDlgCtrlID(bar) - IdEffectFirst;
        lmb::Layer* l = core->current();
        if (!l || i < 0 || i >= static_cast<int>(std::size(kEffects)))
            return;
        const Effect& e = kEffects[i];
        l->adjustments.*e.prop = e.lo + (e.hi - e.lo) * static_cast<double>(SendMessageW(bar, TBM_GETPOS, 0, 0)) / 1000.0;
    }

    // (plain Win32 has no input dialog: a new document is 1920 x 1080, "Size" grows the canvas by 100 px)
    void askSize(bool fresh) {
        if (fresh) {
            core->newDocument(1920, 1080);
            return;
        }
        const lmb::Size s = box().document.size();
        box().document.setSize({s.width + 100, s.height + 100});
    }

    // ---- commands ----
    void command(WORD id, WORD code) {
        if (actions && actions->run(id))
            return;
        auto& b = box();
        lmb::Layer* l = core->current();
        if (id >= IdToolFirst && id < IdToolFirst + std::size(demo::kTools)) {
            core->setTool(demo::kTools[id - IdToolFirst]);
            return;
        }
        switch (id) {
        case CmdNew: askSize(true); break;
        case CmdOpenImage:
            if (auto f = fileDialog(false, L"Open image", L"Images\0*.*\0"); !f.empty())
                core->openImage(utf8(f));
            break;
        case CmdOpenLmb:
            if (auto f = fileDialog(false, L"Open document", L"LoupeMediaBox\0*.lmb\0"); !f.empty())
                core->openLmb(utf8(f));
            break;
        case CmdSaveLmb:
            if (auto f = fileDialog(true, L"Save document", L"LoupeMediaBox\0*.lmb\0", L"picture.lmb"); !f.empty())
                core->saveLmb(utf8(f));
            break;
        case CmdImport:
        case IdOpenLayer:
            if (auto f = fileDialog(false, L"Import as layer", L"Images\0*.*\0"); !f.empty())
                core->importLayer(utf8(f), utf8(f.substr(f.find_last_of(L"\\/") + 1)));
            break;
        case CmdExport:
            if (auto f = fileDialog(true, L"Export", L"Images\0*.png;*.jpg;*.webp;*.tif;*.bmp\0", L"picture.png"); !f.empty())
                core->exportPicture(utf8(f));
            break;
        case CmdExportLayer:
            if (l)
                if (auto f = fileDialog(true, L"Export layer", L"Images\0*.png;*.jpg;*.webp;*.tif\0", L"layer.png"); !f.empty())
                    l->save(utf8(f));
            break;
        case CmdQuit: DestroyWindow(frame); break;
        case CmdUndo: core->undo(); break;
        case CmdDocSize: askSize(false); break;
        case CmdTurnCw: b.document.turn(1); break;
        case CmdTurnCcw: b.document.turn(-1); break;
        case CmdDocAuto: b.document.reset(); break;
        case CmdFit: b.zoom.zoomFit(); break;
        case CmdOriginal: b.zoom.zoomOriginal(); break;
        case CmdGrid: b.editing.pixelGrid = flip(id); break;
        case CmdMinimap: b.minimap.visible = flip(id); break;
        case CmdNearest: b.zoom.interpolation = flip(id) ? lmb::Interpolation::Nearest : lmb::Interpolation::Auto; break;
        case CmdPanels: b.docks.toggleAll(); break;
        case IdColor: {
            static COLORREF custom[16] = {};
            CHOOSECOLORW cc{};
            cc.lStructSize = sizeof(cc);
            cc.hwndOwner = frame;
            cc.rgbResult = RGB(core->color.r, core->color.g, core->color.b);
            cc.lpCustColors = custom;
            cc.Flags = CC_RGBINIT | CC_FULLOPEN;
            if (ChooseColorW(&cc))
                core->color = lmb::Color::fromRgb(GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult));
            break;
        }
        case IdList:
            if (code == LBN_SELCHANGE) {
                const auto r = SendMessageW(list, LB_GETCURSEL, 0, 0);
                if (r >= 0 && static_cast<std::size_t>(r) < rows.size() && rows[static_cast<std::size_t>(r)] != l)
                    core->select(rows[static_cast<std::size_t>(r)]);
            }
            break;
        case IdAdd: core->addEmptyLayer(); break;
        case IdGroup: core->addGroup(); break;
        case IdUp: core->moveCurrent(+1); break;
        case IdDown: core->moveCurrent(-1); break;
        case IdInto: core->intoGroupBelow(); break;
        case IdOut: core->outOfGroup(); break;
        case IdDelete: core->removeCurrent(); break;
        case IdVisible:
            if (l)
                l->visible = !l->visible.get();
            break;
        case IdName:
            if (code == EN_KILLFOCUS && l && !updating) {
                wchar_t buf[256] = {};
                GetDlgItemTextW(layersPanel, IdName, buf, 256);
                l->name = utf8(buf);
                scheduleRefresh();
            }
            break;
        case IdBlend:
            if (code == CBN_SELCHANGE && l)
                l->blendMode = static_cast<lmb::BlendMode>(SendDlgItemMessageW(layersPanel, IdBlend, CB_GETCURSEL, 0, 0)), scheduleRefresh();
            break;
        case IdScope:
            if (code == CBN_SELCHANGE && l)
                l->blendScope = static_cast<lmb::BlendScope>(SendDlgItemMessageW(layersPanel, IdScope, CB_GETCURSEL, 0, 0));
            break;
        case IdAddMask: core->addMask(l); break;
        case IdRemoveMask:
            if (l)
                l->clearMask(), scheduleRefresh();
            break;
        case IdMaskOn:
            if (l)
                l->maskEnabled = IsDlgButtonChecked(layersPanel, IdMaskOn) == BST_CHECKED;
            break;
        case IdMaskInvert:
            if (l)
                l->maskInverted = IsDlgButtonChecked(layersPanel, IdMaskInvert) == BST_CHECKED;
            break;
        case IdApply:
        case IdFlipH:
        case IdFlipV: applyTransform(); break;
        case IdResetTransform:
            if (l)
                l->transform.reset(), scheduleRefresh();
            break;
        case IdEffects: showEffects(); break;
        case IdLayerStyle: demo::Win32StyleDialog<demo::EditorCore>::run(*core, frame, instance); break;
        default: break;
        }
    }

    void scroll(HWND bar) {
        if (updating)
            return;
        const int id = GetDlgCtrlID(bar);
        const int pos = static_cast<int>(SendMessageW(bar, TBM_GETPOS, 0, 0));
        if (id == IdSize)
            box().editing.brushRadius = pos;
        else if (id == IdStrength)
            core->strength = pos / 100.0;
        else if (id == IdOpacity && core->current())
            core->current()->opacity = pos / 100.0;
    }

    static Editor* from(HWND hwnd, UINT msg, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* p = static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
            return p;
        }
        return reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    static LRESULT CALLBACK frameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Editor* e = from(hwnd, msg, lp);
        if (!e || !e->view)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_SIZE:
            MoveWindow(e->view->hwnd(), 0, 0, LOWORD(lp), HIWORD(lp) - 22, TRUE);
            MoveWindow(e->status, 6, HIWORD(lp) - 20, LOWORD(lp) - 12, 18, TRUE);
            return 0;
        case WM_SETFOCUS: SetFocus(e->view->hwnd()); return 0;
        case WM_INITMENUPOPUP:
            if (auto* self = from(hwnd, msg, lp); self && self->actions)
                self->actions->update();
            break;
        case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_APP: e->refresh(); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK panelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Editor* e = from(hwnd, msg, lp);
        if (!e)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_HSCROLL: e->scroll(reinterpret_cast<HWND>(lp)); return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK effectsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Editor* e = from(hwnd, msg, lp);
        if (!e)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_HSCROLL: e->effectMoved(reinterpret_cast<HWND>(lp)); return 0;
        case WM_DESTROY: e->effectsWindow = nullptr; return 0;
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
    Editor editor;
    editor.create(instance, !test);
    if (test) {
        CreateDirectoryW(args[1].c_str(), nullptr);
        const int rc = editor.core->selfTest(utf8(args[1]), [] { pump(); });
        // the list follows the layers (the UI side)
        pump();
        int layers = 0;
        editor.core->walk([&](lmb::Layer&, int) { ++layers; });
        const bool listed = SendMessageW(editor.list, LB_GETCOUNT, 0, 0) == layers;
        if (!listed)
            std::printf("FAILED: the layers list\n");
        // the Layer Style dialog (hidden): its "On" checkbox switches an effect live, Cancel undoes it
        editor.core->addEmptyLayer();
        bool live = false;
        demo::Win32StyleDialog<demo::EditorCore>::run(*editor.core, editor.frame, instance, true, [&](auto& d) {
            live = d.selectSection("Stroke") && d.clickField("enabled") && editor.core->current()->style().stroke.enabled;
            const std::size_t before = d.entryCount(); // "Add another": a second stroke with its own entry, shown
            live = live && d.clickAddAnother() && d.entryCount() == before + 1 && editor.core->current()->style().moreStrokes.size() == 1 &&
                   d.clickField("enabled") && !editor.core->current()->style().moreStrokes[0].enabled;
        });
        const bool styled = live && !editor.core->current()->style().stroke.enabled;
        if (!styled)
            std::printf("FAILED: the Layer Style dialog\n");
        DestroyWindow(editor.frame);
        return rc != 0 || !listed || !styled ? 1 : 0;
    }
    if (args.empty())
        editor.core->newDocument(1600, 1000);
    else if (editor.core->openImage(utf8(args[0])))
        for (std::size_t i = 1; i < args.size(); ++i)
            editor.core->importLayer(utf8(args[i]), utf8(args[i]));
    std::vector<ACCEL> keys = {{FVIRTKEY | FCONTROL, 'O', CmdOpenImage}, {FVIRTKEY | FCONTROL, 'S', CmdSaveLmb}, {FVIRTKEY | FCONTROL, 'Z', CmdUndo},
                    {FVIRTKEY | FCONTROL, '0', CmdFit},       {FVIRTKEY | FCONTROL, '1', CmdOriginal}};
    editor.actions->addAccelerators(keys);
    HACCEL accel = CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()));
    MSG msg;
    // (while typing in an edit field or in a text layer, Del / Ctrl+C / Ctrl+A ... belong to it)
    auto typing = [&editor] {
        wchar_t cls[16] = {};
        return editor.core->box().editing.textInput.get() || (GetClassNameW(GetFocus(), cls, 16) && lstrcmpiW(cls, L"Edit") == 0);
    };
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        if (typing() || !TranslateAcceleratorW(editor.frame, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    DestroyAcceleratorTable(accel);
    return 0;
}
