// LoupeMediaBox demo: a media player like VLC, in C++ with plain Win32 (MSVC or MinGW).
//
// Playlist (list on the right, drag & drop from Explorer, double click), more files at once
// as layers with a start delay each (below the playlist), the built-in control panel or an
// own one made of Win32 controls, time ranges, speed, volume,
// fullscreen, the enhanced still frame and the layer effects. Everything goes through the
// public API of lmb::LoupeMediaBox (control.box()).
//
//   lmb_demo_mediaplayer_win32.exe [files...]
//   lmb_demo_mediaplayer_win32.exe --selftest file     (hidden window; CTest runs it under Wine)

#include "lmb/win32/loupe_media_box_control.h" // includes <windows.h> first

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using lmb::win32::LoupeMediaBoxControl;

namespace {

enum Id : WORD {
    // menu
    CmdOpen = 100, CmdAdd, CmdSaveFrame, CmdQuit, CmdAddLayer,
    CmdPlayPause, CmdStop, CmdNextFrame, CmdPrevFrame, CmdNextItem, CmdPrevItem, CmdRepeat, CmdAutoPlay,
    CmdSpeedFirst, // + index into kSpeeds
    CmdMarkStart = 140, CmdMarkEnd, CmdRangeNext, CmdRangePrev, CmdRangeDelete, CmdRangeClear, CmdRangeSolo, CmdRangesOn,
    CmdMute = 160, CmdVolUp, CmdVolDown,
    CmdStill = 170, CmdEffects, CmdRotate, CmdHwOff, CmdHwAuto,
    CmdFullscreen = 180, CmdFit, CmdOriginal, CmdBuiltinPanel, CmdOwnPanel, CmdPreview, CmdMinimap,
    // controls
    IdList = 200, IdAddButton, IdRemoveButton, IdClearButton, IdLoopCheck,
    IdLayerList = 240, IdLayerAdd, IdLayerRemove, IdLayerDelay, IdLayerOpacity, IdLayerVisible, IdLayerDelayLabel, IdLayerOpacityLabel,
    IdPanelPlay = 220, IdPanelStop, IdPanelPrev, IdPanelNext, IdPanelTime, IdPanelLabel, IdPanelRepeat, IdPanelVolume, IdPanelFull,
    IdEffectFirst = 300,
};
constexpr double kSpeeds[] = {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0};
constexpr int kListWidth = 260, kStatusHeight = 22, kPanelHeight = 40, kLayersHeight = 250;

struct Effect {
    const wchar_t* label;
    double lmb::AdjustmentSettings::*member;
    double lo, hi;
};
const Effect kEffects[] = {
    {L"Brightness", &lmb::AdjustmentSettings::brightness, -1, 1},
    {L"Contrast", &lmb::AdjustmentSettings::contrast, 0, 3},
    {L"Gamma", &lmb::AdjustmentSettings::gamma, 0.2, 3},
    {L"Saturation", &lmb::AdjustmentSettings::saturation, 0, 3},
    {L"Hue", &lmb::AdjustmentSettings::hue, -180, 180},
    {L"Shadows", &lmb::AdjustmentSettings::shadows, 0, 1},
    {L"Highlights", &lmb::AdjustmentSettings::highlights, 0, 1},
    {L"Sharpen", &lmb::AdjustmentSettings::sharpen, 0, 3},
    {L"Denoise (spatial)", &lmb::AdjustmentSettings::denoiseLumaSpatial, 0, 10},
    {L"Denoise (over time)", &lmb::AdjustmentSettings::denoiseLumaTemporal, 0, 10},
    {L"Anti-flicker (frames)", &lmb::AdjustmentSettings::antiFlicker, 0, 50},
    {L"Deblock", &lmb::AdjustmentSettings::deblock, 0, 1},
    {L"Deband", &lmb::AdjustmentSettings::deband, 0, 1},
    {L"Deblur (paused)", &lmb::AdjustmentSettings::deblur, 0, 1},
};

std::wstring formatTime(double s) {
    if (!(s >= 0))
        s = 0;
    const int total = static_cast<int>(s);
    wchar_t buf[32];
    swprintf(buf, 32, L"%d:%02d:%02d.%d", total / 3600, total / 60 % 60, total % 60, static_cast<int>((s - total) * 10));
    return buf;
}

std::wstring fileName(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

class Player {
public:
    HINSTANCE instance = nullptr;
    HWND frame = nullptr, list = nullptr, status = nullptr, panel = nullptr, effectsWindow = nullptr;
    HMENU menu = nullptr;
    std::unique_ptr<LoupeMediaBoxControl> view;
    std::vector<std::wstring> files;
    int current = -1;
    bool loopList = false;
    lmb::AdjustmentSettings effects;
    HWND panelPlay = nullptr, panelTime = nullptr, panelLabel = nullptr, panelRepeat = nullptr, panelVolume = nullptr;
    HWND layerList = nullptr, layerDelay = nullptr, layerOpacity = nullptr, layerVisible = nullptr, layerRemove = nullptr;
    bool refreshing = false;

    lmb::LoupeMediaBox& box() { return view->box(); }

    void create(HINSTANCE inst, bool visible) {
        instance = inst;
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = frameProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        wc.lpszClassName = L"LmbDemoMediaPlayer";
        RegisterClassExW(&wc);
        wc.lpfnWndProc = panelProc;
        wc.hbrBackground = CreateSolidBrush(RGB(30, 32, 36));
        wc.lpszClassName = L"LmbDemoMediaPlayerPanel";
        RegisterClassExW(&wc);
        wc.lpfnWndProc = effectsProc;
        wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        wc.lpszClassName = L"LmbDemoMediaPlayerEffects";
        RegisterClassExW(&wc);
        buildMenu();
        frame = CreateWindowExW(WS_EX_ACCEPTFILES, L"LmbDemoMediaPlayer", L"LoupeMediaBox Media Player", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                CW_USEDEFAULT, 1200, 760, nullptr, menu, inst, this);
        RECT rc{};
        GetClientRect(frame, &rc);
        view = std::make_unique<LoupeMediaBoxControl>(frame, 0, 0, rc.right - kListWidth, rc.bottom - kStatusHeight);
        list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr, WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 0, 0,
                               10, 10, frame, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdList)), inst, nullptr);
        const struct {
            const wchar_t* text;
            WORD id;
            DWORD style;
        } buttons[] = {{L"Add...", IdAddButton, BS_PUSHBUTTON},
                       {L"Remove", IdRemoveButton, BS_PUSHBUTTON},
                       {L"Clear", IdClearButton, BS_PUSHBUTTON},
                       {L"Loop the playlist", IdLoopCheck, BS_AUTOCHECKBOX}};
        for (const auto& b : buttons)
            CreateWindowExW(0, L"BUTTON", b.text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | b.style, 0, 0, 10, 10, frame,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(b.id)), inst, nullptr);
        status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP, 0, 0, 10, 10, frame, nullptr, inst, nullptr);
        auto control = [&](const wchar_t* cls, const wchar_t* text, DWORD style, WORD id, DWORD ex = 0) {
            return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, frame, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   inst, nullptr);
        };
        layerList = control(L"LISTBOX", nullptr, WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, IdLayerList, WS_EX_CLIENTEDGE);
        control(L"STATIC", L"Starts after (s):", 0, IdLayerDelayLabel);
        layerDelay = control(L"EDIT", L"0", WS_TABSTOP | ES_AUTOHSCROLL, IdLayerDelay, WS_EX_CLIENTEDGE);
        control(L"STATIC", L"Opacity:", 0, IdLayerOpacityLabel);
        layerOpacity = control(TRACKBAR_CLASSW, nullptr, WS_TABSTOP | TBS_NOTICKS, IdLayerOpacity);
        SendMessageW(layerOpacity, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        layerVisible = control(L"BUTTON", L"Visible", WS_TABSTOP | BS_AUTOCHECKBOX, IdLayerVisible);
        control(L"BUTTON", L"Add as layer...", WS_TABSTOP | BS_PUSHBUTTON, IdLayerAdd);
        layerRemove = control(L"BUTTON", L"Remove layer", WS_TABSTOP | BS_PUSHBUTTON, IdLayerRemove);
        layout();
        showLayer();
        auto& b = box();
        b.zoom.autoFit = true;
        b.controlPanel.hoverPreview = true;
        b.doubleClickAction = lmb::DoubleClickAction::Fullscreen;
        b.fullscreenHideCursor = true;
        b.onMediaEnd.connect([this] { PostMessageW(frame, WM_APP, 0, 0); }); // (next entry after the event)
        b.onMediaLoaded.connect([this](lmb::Layer&) { refresh(); });
        b.onMediaError.connect([this](lmb::Layer&, const std::string& m) { SetWindowTextW(status, LoupeMediaBoxControl::toWide(m).c_str()); });
        b.onTimeUpdate.connect([this](double) { refresh(); });
        b.onPlay.connect([this] { refresh(); });
        b.onPause.connect([this] { refresh(); });
        if (visible) {
            ShowWindow(frame, SW_SHOW);
            SetFocus(view->hwnd());
        }
    }

    void buildMenu() {
        menu = CreateMenu();
        auto sub = [&](const wchar_t* title) {
            HMENU m = CreatePopupMenu();
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(m), title);
            return m;
        };
        auto item = [](HMENU m, WORD id, const wchar_t* text, bool checked = false) {
            AppendMenuW(m, MF_STRING | (checked ? MF_CHECKED : 0u), id, text);
        };
        HMENU media = sub(L"&Media");
        item(media, CmdOpen, L"&Open...\tCtrl+O");
        item(media, CmdAdd, L"&Add to playlist...");
        item(media, CmdAddLayer, L"Add as &layer...\tCtrl+L");
        item(media, CmdSaveFrame, L"Save &frame as...\tCtrl+S");
        AppendMenuW(media, MF_SEPARATOR, 0, nullptr);
        item(media, CmdQuit, L"&Quit");
        HMENU play = sub(L"&Playback");
        item(play, CmdPlayPause, L"Play / pause");
        item(play, CmdStop, L"Stop");
        item(play, CmdNextFrame, L"Next frame");
        item(play, CmdPrevFrame, L"Previous frame");
        AppendMenuW(play, MF_SEPARATOR, 0, nullptr);
        item(play, CmdNextItem, L"Next in playlist\tCtrl+PgDn");
        item(play, CmdPrevItem, L"Previous in playlist\tCtrl+PgUp");
        HMENU speed = CreatePopupMenu();
        for (std::size_t i = 0; i < std::size(kSpeeds); ++i) {
            wchar_t t[16];
            swprintf(t, 16, L"%gx", kSpeeds[i]);
            item(speed, static_cast<WORD>(CmdSpeedFirst + i), t, kSpeeds[i] == 1.0);
        }
        AppendMenuW(play, MF_POPUP, reinterpret_cast<UINT_PTR>(speed), L"&Speed");
        item(play, CmdRepeat, L"&Repeat");
        item(play, CmdAutoPlay, L"Start playing when loaded", true);
        HMENU ranges = sub(L"&Time ranges");
        item(ranges, CmdMarkStart, L"Mark start (I)");
        item(ranges, CmdMarkEnd, L"Mark end (O)");
        item(ranges, CmdRangeNext, L"Select next (PgDn)");
        item(ranges, CmdRangePrev, L"Select previous (PgUp)");
        item(ranges, CmdRangeDelete, L"Delete selected (Del)");
        item(ranges, CmdRangeClear, L"Clear all");
        AppendMenuW(ranges, MF_SEPARATOR, 0, nullptr);
        item(ranges, CmdRangeSolo, L"Play the selected range only");
        item(ranges, CmdRangesOn, L"Time ranges enabled", true);
        HMENU audio = sub(L"&Audio");
        item(audio, CmdMute, L"&Mute");
        item(audio, CmdVolUp, L"Volume up");
        item(audio, CmdVolDown, L"Volume down");
        HMENU video = sub(L"&Video");
        item(video, CmdStill, L"Enhanced &still frame (paused)", true);
        item(video, CmdEffects, L"&Effects...\tCtrl+E");
        item(video, CmdRotate, L"Rotate 90°\tCtrl+R");
        AppendMenuW(video, MF_SEPARATOR, 0, nullptr);
        item(video, CmdHwOff, L"Hardware decoding: off (CPU)", true);
        item(video, CmdHwAuto, L"Hardware decoding: automatic (GPU)");
        HMENU viewMenu = sub(L"V&iew");
        item(viewMenu, CmdFullscreen, L"&Fullscreen\tF11");
        item(viewMenu, CmdFit, L"Fit\tCtrl+0");
        item(viewMenu, CmdOriginal, L"Original size\tCtrl+1");
        AppendMenuW(viewMenu, MF_SEPARATOR, 0, nullptr);
        item(viewMenu, CmdBuiltinPanel, L"Built-in control panel", true);
        item(viewMenu, CmdOwnPanel, L"Own control panel (Win32 controls)");
        item(viewMenu, CmdPreview, L"Timeline preview on hover", true);
        item(viewMenu, CmdMinimap, L"Minimap");
    }

    bool checked(WORD id) const { return (GetMenuState(menu, id, MF_BYCOMMAND) & MF_CHECKED) != 0; }
    void check(WORD id, bool on) { CheckMenuItem(menu, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED)); }
    bool flip(WORD id) {
        check(id, !checked(id));
        return checked(id);
    }

    void layout() {
        RECT rc{};
        GetClientRect(frame, &rc);
        const int w = rc.right, h = rc.bottom;
        const int viewW = std::max(10, w - kListWidth);
        MoveWindow(view->hwnd(), 0, 0, viewW, h - kStatusHeight, TRUE);
        const int listBottom = h - kStatusHeight - kLayersHeight;
        MoveWindow(list, viewW + 4, 4, kListWidth - 8, listBottom - 72, TRUE);
        const int by = listBottom - 64;
        const int bw = (kListWidth - 16) / 3;
        MoveWindow(GetDlgItem(frame, IdAddButton), viewW + 4, by, bw, 26, TRUE);
        MoveWindow(GetDlgItem(frame, IdRemoveButton), viewW + 8 + bw, by, bw, 26, TRUE);
        MoveWindow(GetDlgItem(frame, IdClearButton), viewW + 12 + 2 * bw, by, bw, 26, TRUE);
        MoveWindow(GetDlgItem(frame, IdLoopCheck), viewW + 4, by + 32, kListWidth - 8, 24, TRUE);
        // the layers below the playlist
        const int x = viewW + 4, lw = kListWidth - 8;
        int y = listBottom;
        MoveWindow(layerList, x, y, lw, 100, TRUE);
        y += 104;
        MoveWindow(GetDlgItem(frame, IdLayerDelayLabel), x, y + 3, 110, 20, TRUE);
        MoveWindow(layerDelay, x + 114, y, lw - 114, 24, TRUE);
        y += 28;
        MoveWindow(GetDlgItem(frame, IdLayerOpacityLabel), x, y + 3, 110, 20, TRUE);
        MoveWindow(layerOpacity, x + 110, y, lw - 110, 26, TRUE);
        y += 28;
        MoveWindow(layerVisible, x, y, lw, 24, TRUE);
        y += 28;
        MoveWindow(GetDlgItem(frame, IdLayerAdd), x, y, (lw - 4) / 2, 26, TRUE);
        MoveWindow(layerRemove, x + (lw - 4) / 2 + 4, y, (lw - 4) / 2, 26, TRUE);
        MoveWindow(status, 6, h - kStatusHeight + 3, w - 12, kStatusHeight - 4, TRUE);
    }

    // ---- playlist ----
    void addFiles(const std::vector<std::wstring>& add, bool playFirst) {
        const int first = static_cast<int>(files.size());
        for (const std::wstring& f : add) {
            files.push_back(f);
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(fileName(f).c_str()));
        }
        if (playFirst && static_cast<int>(files.size()) > first)
            playItem(first);
    }

    bool playItem(int row) {
        if (row < 0 || row >= static_cast<int>(files.size()))
            return false;
        current = row;
        SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
        auto& b = box();
        b.layers.clear();
        b.controlPanel.clearTimeRanges();
        lmb::Layer& l = b.layers.add();
        l.name = LoupeMediaBoxControl::toUtf8(fileName(files[static_cast<std::size_t>(row)]));
        const bool loaded = l.load(LoupeMediaBoxControl::toUtf8(files[static_cast<std::size_t>(row)]));
        refreshLayers();
        if (!loaded)
            return false; // (the box shows the error)
        l.adjustments.setSettings(effects);
        b.zoom.zoomFit();
        b.controlPanel.play();
        SetWindowTextW(frame, (fileName(files[static_cast<std::size_t>(row)]) + L" - LoupeMediaBox Media Player").c_str());
        refresh();
        return true;
    }

    void playlistStep(int step, bool atEnd) {
        if ((atEnd && box().controlPanel.repeat.get()) || files.empty())
            return;
        int next = current + step;
        if (next >= static_cast<int>(files.size())) {
            if (atEnd && !loopList)
                return;
            next = 0;
        }
        if (next < 0)
            next = static_cast<int>(files.size()) - 1;
        playItem(next);
    }

    void removeSelected() {
        const int r = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
        if (r < 0)
            return;
        SendMessageW(list, LB_DELETESTRING, static_cast<WPARAM>(r), 0);
        files.erase(files.begin() + r);
        if (r == current) {
            current = -1;
            box().layers.clear();
            refreshLayers();
        } else if (r < current) {
            --current;
        }
    }

    void clearPlaylist() {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        files.clear();
        current = -1;
        box().layers.clear();
        refreshLayers();
    }

    // ---- layers: more files at once, each with a start delay ----
    // (the timeline is as long as the latest end: delay + duration of each layer; the list
    // shows the top layer first)
    void addLayers(const std::vector<std::wstring>& add) {
        auto& b = box();
        for (const std::wstring& f : add) {
            lmb::Layer& l = b.layers.add();
            l.name = LoupeMediaBoxControl::toUtf8(fileName(f));
            if (l.load(LoupeMediaBoxControl::toUtf8(f)))
                l.adjustments.setSettings(effects);
        }
        refreshLayers();
        selectLayer(0); // (the new top one)
        refresh();
    }

    int selectedLayerRow() const { return static_cast<int>(SendMessageW(layerList, LB_GETCURSEL, 0, 0)); }

    lmb::Layer* selectedLayer() {
        const int row = selectedLayerRow();
        auto& layers = box().layers;
        if (row < 0 || row >= static_cast<int>(layers.count()))
            return nullptr;
        return &layers[layers.count() - 1 - static_cast<std::size_t>(row)];
    }

    void selectLayer(int row) {
        SendMessageW(layerList, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
        showLayer();
    }

    void refreshLayers() {
        const int row = selectedLayerRow();
        SendMessageW(layerList, LB_RESETCONTENT, 0, 0);
        auto& layers = box().layers;
        for (std::size_t i = layers.count(); i-- > 0;) {
            const lmb::Layer& l = layers[i];
            std::wstring text = LoupeMediaBoxControl::toWide(l.name.get());
            if (l.delay.get() > 0) {
                wchar_t d[32];
                swprintf(d, 32, L"  (+%.1f s)", l.delay.get());
                text += d;
            }
            if (!l.visible.get())
                text += L"  [hidden]";
            SendMessageW(layerList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
        const int count = static_cast<int>(layers.count());
        selectLayer(std::min(row < 0 && count > 0 ? 0 : row, count - 1));
    }

    void showLayer() { // the selected layer's settings into the controls
        const lmb::Layer* l = selectedLayer();
        for (HWND w : {layerDelay, layerOpacity, layerVisible, layerRemove})
            EnableWindow(w, l != nullptr);
        if (!l)
            return;
        refreshing = true;
        wchar_t d[32];
        swprintf(d, 32, L"%g", l->delay.get());
        SetWindowTextW(layerDelay, d);
        SendMessageW(layerOpacity, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(l->opacity.get() * 100)));
        SendMessageW(layerVisible, BM_SETCHECK, l->visible.get() ? BST_CHECKED : BST_UNCHECKED, 0);
        refreshing = false;
    }

    void layerDelayEdited() { // EN_CHANGE: every valid number goes to the layer
        lmb::Layer* l = selectedLayer();
        if (!l || refreshing)
            return;
        wchar_t text[64];
        GetWindowTextW(layerDelay, text, 64);
        wchar_t* end = nullptr;
        const double d = wcstod(text, &end);
        if (end == text || *end != L'\0' || !(d >= 0))
            return;
        l->delay = d;
        const int row = selectedLayerRow();
        // (the list text only: refreshLayers would set the edit's text while typing)
        std::wstring item = LoupeMediaBoxControl::toWide(l->name.get());
        if (d > 0) {
            wchar_t t[32];
            swprintf(t, 32, L"  (+%.1f s)", d);
            item += t;
        }
        if (!l->visible.get())
            item += L"  [hidden]";
        SendMessageW(layerList, LB_DELETESTRING, static_cast<WPARAM>(row), 0);
        SendMessageW(layerList, LB_INSERTSTRING, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(item.c_str()));
        SendMessageW(layerList, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
        refresh();
    }

    void removeSelectedLayer() {
        const int row = selectedLayerRow();
        auto& layers = box().layers;
        if (row < 0 || row >= static_cast<int>(layers.count()))
            return;
        layers.remove(layers.count() - 1 - static_cast<std::size_t>(row));
        refreshLayers();
        refresh();
    }

    std::vector<std::wstring> openDialog(const wchar_t* title) {
        std::vector<wchar_t> buf(65536, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = frame;
        ofn.lpstrTitle = title;
        ofn.lpstrFilter = L"Media\0*.mp4;*.mkv;*.webm;*.avi;*.mov;*.mpg;*.mpeg;*.m4v;*.wmv;*.mp3;*.wav;*.ogg;*.flac;*.m4a;*.gif;*.webp;*.png;"
                          L"*.apng;*.jpg;*.jpeg;*.heic;*.avif;*.tif;*.tiff;*.bmp;*.svg\0All files\0*.*\0";
        ofn.lpstrFile = buf.data();
        ofn.nMaxFile = static_cast<DWORD>(buf.size());
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
        std::vector<std::wstring> out;
        if (!GetOpenFileNameW(&ofn))
            return out;
        const std::wstring first = buf.data();
        const wchar_t* p = buf.data() + first.size() + 1;
        if (*p == L'\0')
            return {first};
        for (; *p; p += wcslen(p) + 1)
            out.push_back(first + L"\\" + p);
        return out;
    }

    void saveFrame() {
        wchar_t path[MAX_PATH] = L"frame.png";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = frame;
        ofn.lpstrFilter = L"Images\0*.png;*.jpg;*.webp;*.tif;*.bmp\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameW(&ofn) && !box().save(LoupeMediaBoxControl::toUtf8(path)))
            SetWindowTextW(status, L"Saving failed");
    }

    // ---- own control panel ----
    void setOwnPanel(bool own) {
        check(CmdBuiltinPanel, !own);
        check(CmdOwnPanel, own);
        if (!own) {
            view->setCustomControlPanel(nullptr);
            if (panel)
                DestroyWindow(panel);
            panel = nullptr;
            return;
        }
        panel = CreateWindowExW(0, L"LmbDemoMediaPlayerPanel", nullptr, WS_POPUP, 0, 0, 800, kPanelHeight, frame, nullptr, instance, this);
        auto button = [&](const wchar_t* text, WORD id, int x, int w) {
            return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, x, 6, w, 28, panel,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        };
        panelPlay = button(L"Play", IdPanelPlay, 6, 56);
        button(L"Stop", IdPanelStop, 66, 48);
        button(L"|<", IdPanelPrev, 118, 30);
        button(L">|", IdPanelNext, 152, 30);
        panelTime = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr, WS_CHILD | WS_VISIBLE | TBS_NOTICKS, 190, 8, 300, 26, panel,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdPanelTime)), instance, nullptr);
        SendMessageW(panelTime, TBM_SETRANGE, TRUE, MAKELPARAM(0, 10000));
        panelLabel = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 496, 12, 150, 20, panel,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdPanelLabel)), instance, nullptr);
        panelRepeat = CreateWindowExW(0, L"BUTTON", L"Repeat", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 650, 10, 70, 22, panel,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdPanelRepeat)), instance, nullptr);
        panelVolume = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr, WS_CHILD | WS_VISIBLE | TBS_NOTICKS, 724, 8, 100, 26, panel,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdPanelVolume)), instance, nullptr);
        SendMessageW(panelVolume, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        button(L"Full", IdPanelFull, 830, 44);
        view->setCustomControlPanel(panel);
        refresh();
    }

    void refresh() {
        refreshing = true;
        auto& b = box();
        auto& cp = b.controlPanel;
        if (panel) {
            SetWindowTextW(panelPlay, cp.isPlaying() ? L"Pause" : L"Play");
            const double d = cp.duration();
            if (GetCapture() != panelTime)
                SendMessageW(panelTime, TBM_SETPOS, TRUE, d > 0 ? static_cast<LPARAM>(cp.currentTime.get() / d * 10000) : 0);
            SetWindowTextW(panelLabel, (formatTime(cp.currentTime) + L" / " + formatTime(d)).c_str());
            SendMessageW(panelRepeat, BM_SETCHECK, cp.repeat.get() ? BST_CHECKED : BST_UNCHECKED, 0);
            SendMessageW(panelVolume, TBM_SETPOS, TRUE, static_cast<LPARAM>(cp.volume.get()));
            ShowWindow(panelVolume, cp.hasAudio() ? SW_SHOW : SW_HIDE);
        }
        if (b.layers.count() > 0) {
            const lmb::Layer& l = b.layers[0];
            wchar_t text[256];
            swprintf(text, 256, L"%d x %d   %ls / %ls   %gx%ls%ls", l.size().width, l.size().height, formatTime(cp.currentTime).c_str(),
                     formatTime(cp.duration()).c_str(), cp.speed.get(), l.isHardwareDecoded() ? L"   GPU" : L"",
                     l.isStillEnhanced() ? L"   enhanced still" : L"");
            SetWindowTextW(status, text);
        }
        refreshing = false;
    }

    // ---- effects ----
    void applyEffects() {
        auto& layers = box().layers;
        for (std::size_t i = 0; i < layers.count(); ++i)
            layers[i].adjustments.setSettings(effects);
    }

    void showEffects() {
        if (effectsWindow) {
            SetForegroundWindow(effectsWindow);
            return;
        }
        const int rows = static_cast<int>(std::size(kEffects));
        effectsWindow = CreateWindowExW(WS_EX_TOOLWINDOW, L"LmbDemoMediaPlayerEffects", L"Effects", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                                        CW_USEDEFAULT, CW_USEDEFAULT, 460, 40 + rows * 30 + 50, frame, nullptr, instance, this);
        for (int i = 0; i < rows; ++i) {
            const Effect& e = kEffects[i];
            CreateWindowExW(0, L"STATIC", e.label, WS_CHILD | WS_VISIBLE, 10, 12 + i * 30, 150, 20, effectsWindow, nullptr, instance, nullptr);
            HWND t = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr, WS_CHILD | WS_VISIBLE | TBS_NOTICKS, 160, 8 + i * 30, 270, 26, effectsWindow,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdEffectFirst + i)), instance, nullptr);
            SendMessageW(t, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
            SendMessageW(t, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround((effects.*e.member - e.lo) / (e.hi - e.lo) * 1000)));
        }
        CreateWindowExW(0, L"BUTTON", L"Reset", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 10, 12 + rows * 30, 80, 28, effectsWindow,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdEffectFirst + 99)), instance, nullptr);
        ShowWindow(effectsWindow, SW_SHOW);
    }

    void effectMoved(HWND trackbar) {
        const int i = GetDlgCtrlID(trackbar) - IdEffectFirst;
        if (i < 0 || i >= static_cast<int>(std::size(kEffects)))
            return;
        const Effect& e = kEffects[i];
        const double v = e.lo + (e.hi - e.lo) * static_cast<double>(SendMessageW(trackbar, TBM_GETPOS, 0, 0)) / 1000.0;
        effects.*e.member = v;
        applyEffects();
    }

    void resetEffects() {
        effects = lmb::AdjustmentSettings{};
        applyEffects();
        for (int i = 0; i < static_cast<int>(std::size(kEffects)); ++i) {
            const Effect& e = kEffects[i];
            SendMessageW(GetDlgItem(effectsWindow, IdEffectFirst + i), TBM_SETPOS, TRUE,
                         static_cast<LPARAM>(std::lround((effects.*e.member - e.lo) / (e.hi - e.lo) * 1000)));
        }
    }

    // ---- commands ----
    void command(WORD id) {
        auto& b = box();
        auto& cp = b.controlPanel;
        if (id >= CmdSpeedFirst && id < CmdSpeedFirst + std::size(kSpeeds)) {
            for (std::size_t i = 0; i < std::size(kSpeeds); ++i)
                check(static_cast<WORD>(CmdSpeedFirst + i), CmdSpeedFirst + i == id);
            cp.speed = kSpeeds[id - CmdSpeedFirst];
            return;
        }
        switch (id) {
        case CmdOpen: {
            const auto f = openDialog(L"Open");
            if (!f.empty()) {
                clearPlaylist();
                addFiles(f, true);
            }
            break;
        }
        case CmdAdd:
        case IdAddButton: addFiles(openDialog(L"Add to playlist"), false); break;
        case CmdAddLayer:
        case IdLayerAdd: addLayers(openDialog(L"Add as layer")); break;
        case IdLayerRemove: removeSelectedLayer(); break;
        case IdLayerVisible:
            if (lmb::Layer* l = selectedLayer()) {
                l->visible = SendMessageW(layerVisible, BM_GETCHECK, 0, 0) == BST_CHECKED;
                refreshLayers();
            }
            break;
        case CmdSaveFrame: saveFrame(); break;
        case CmdQuit: DestroyWindow(frame); break;
        case CmdPlayPause:
        case IdPanelPlay: cp.togglePlay(); break;
        case CmdStop:
        case IdPanelStop: cp.stop(); break;
        case CmdNextFrame:
        case IdPanelNext: cp.nextFrame(); break;
        case CmdPrevFrame:
        case IdPanelPrev: cp.prevFrame(); break;
        case CmdNextItem: playlistStep(+1, false); break;
        case CmdPrevItem: playlistStep(-1, false); break;
        case CmdRepeat: cp.repeat = flip(id); break;
        case IdPanelRepeat: cp.repeat = SendMessageW(panelRepeat, BM_GETCHECK, 0, 0) == BST_CHECKED; break;
        case CmdAutoPlay: cp.autoPlay = flip(id); break;
        case CmdMarkStart: cp.markTimeRangeStart(); break;
        case CmdMarkEnd: cp.markTimeRangeEnd(); break;
        case CmdRangeNext: cp.selectNextTimeRange(); break;
        case CmdRangePrev: cp.selectPrevTimeRange(); break;
        case CmdRangeDelete: cp.removeSelectedTimeRange(); break;
        case CmdRangeClear: cp.clearTimeRanges(); break;
        case CmdRangeSolo: cp.playSelectedTimeRangeOnly = flip(id); break;
        case CmdRangesOn: cp.timeRangesEnabled = flip(id); break;
        case CmdMute: cp.muted = flip(id); break;
        case CmdVolUp: cp.volume = std::min(100.0, cp.volume + 10); break;
        case CmdVolDown: cp.volume = std::max(0.0, cp.volume - 10); break;
        case CmdStill: cp.stillEnhancement = flip(id); break;
        case CmdEffects: showEffects(); break;
        case CmdRotate:
            for (std::size_t i = 0; i < b.layers.count(); ++i)
                b.layers[i].rotation = static_cast<lmb::Rotation>((static_cast<int>(b.layers[i].rotation.get()) + 1) % 4);
            break;
        case CmdHwOff:
        case CmdHwAuto:
            check(CmdHwOff, id == CmdHwOff);
            check(CmdHwAuto, id == CmdHwAuto);
            b.hardwareDecoding = id == CmdHwOff ? lmb::HardwareDecoding::Off : lmb::HardwareDecoding::Auto;
            break;
        case CmdFullscreen:
        case IdPanelFull: b.fullscreen = !b.fullscreen.get(); break;
        case CmdFit: b.zoom.zoomFit(); break;
        case CmdOriginal: b.zoom.zoomOriginal(); break;
        case CmdBuiltinPanel: setOwnPanel(false); break;
        case CmdOwnPanel: setOwnPanel(true); break;
        case CmdPreview: cp.hoverPreview = flip(id); break;
        case CmdMinimap: b.minimap.visible = flip(id); break;
        case IdRemoveButton: removeSelected(); break;
        case IdClearButton: clearPlaylist(); break;
        case IdLoopCheck: loopList = SendMessageW(GetDlgItem(frame, IdLoopCheck), BM_GETCHECK, 0, 0) == BST_CHECKED; break;
        default: break;
        }
    }

    static Player* from(HWND hwnd, UINT msg, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* p = static_cast<Player*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
            return p;
        }
        return reinterpret_cast<Player*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    static LRESULT CALLBACK frameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Player* p = from(hwnd, msg, lp);
        if (!p || !p->view)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_SIZE: p->layout(); return 0;
        case WM_SETFOCUS: SetFocus(p->view->hwnd()); return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == IdList && HIWORD(wp) == LBN_DBLCLK) {
                p->playItem(static_cast<int>(SendMessageW(p->list, LB_GETCURSEL, 0, 0)));
                return 0;
            }
            if (LOWORD(wp) == IdLayerList) {
                if (HIWORD(wp) == LBN_SELCHANGE)
                    p->showLayer();
                return 0;
            }
            if (LOWORD(wp) == IdLayerDelay) {
                if (HIWORD(wp) == EN_CHANGE)
                    p->layerDelayEdited();
                return 0;
            }
            if (LOWORD(wp) != IdList)
                p->command(LOWORD(wp));
            return 0;
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lp) == p->layerOpacity && !p->refreshing)
                if (lmb::Layer* l = p->selectedLayer())
                    l->opacity = static_cast<double>(SendMessageW(p->layerOpacity, TBM_GETPOS, 0, 0)) / 100.0;
            return 0;
        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(wp);
            std::vector<std::wstring> dropped;
            const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < n; ++i) {
                wchar_t path[MAX_PATH];
                if (DragQueryFileW(drop, i, path, MAX_PATH))
                    dropped.emplace_back(path);
            }
            DragFinish(drop);
            p->addFiles(dropped, p->box().layers.count() == 0);
            return 0;
        }
        case WM_APP: p->playlistStep(+1, true); return 0; // onMediaEnd
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK panelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Player* p = from(hwnd, msg, lp);
        if (!p)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_COMMAND: p->command(LOWORD(wp)); SetFocus(p->view->hwnd()); return 0;
        case WM_HSCROLL: {
            auto* bar = reinterpret_cast<HWND>(lp);
            if (p->refreshing)
                return 0;
            auto& cp = p->box().controlPanel;
            if (bar == p->panelTime)
                cp.currentTime = static_cast<double>(SendMessageW(bar, TBM_GETPOS, 0, 0)) / 10000.0 * cp.duration();
            else if (bar == p->panelVolume)
                cp.volume = static_cast<double>(SendMessageW(bar, TBM_GETPOS, 0, 0));
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, RGB(255, 255, 255));
            SetBkColor(dc, RGB(30, 32, 36));
            static HBRUSH brush = CreateSolidBrush(RGB(30, 32, 36));
            return reinterpret_cast<LRESULT>(brush);
        }
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK effectsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Player* p = from(hwnd, msg, lp);
        if (!p)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
        case WM_HSCROLL: p->effectMoved(reinterpret_cast<HWND>(lp)); return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == IdEffectFirst + 99)
                p->resetEffects();
            return 0;
        case WM_DESTROY: p->effectsWindow = nullptr; return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

// Runs the message loop (and the box's timer) for `ms` milliseconds.
void pump(int ms) {
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(ms);
    while (GetTickCount64() < end) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
}

// Headless check (CTest under Wine): plays the file, uses the panels, ranges, speed and effects.
// Times are relative to the duration, so short animations (no FFmpeg under Wine) work too.
int selfTest(Player& p, const std::wstring& file) {
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            std::printf("FAILED: %s\n", what);
            ++failures;
        }
    };
    auto& b = p.box();
    auto& cp = b.controlPanel;
    p.addFiles({file, file}, true);
    check(b.layers.count() == 1 && b.layers[0].isMedia(), "the file loads as media");
    pump(200);
    const double d = cp.duration();
    check(d > 0, "duration known");
    cp.pause();
    cp.currentTime = 0.3 * d;
    pump(50);
    cp.markTimeRangeStart();
    cp.currentTime = 0.6 * d;
    pump(50);
    cp.markTimeRangeEnd();
    check(cp.selectedTimeRange.get() == 0, "a time range was made and selected");
    p.command(static_cast<WORD>(CmdSpeedFirst + 6)); // 2x
    check(cp.speed.get() == 2.0, "the speed menu works");
    p.command(CmdOwnPanel);
    pump(50);
    check(p.panel != nullptr, "the own panel was made");
    p.command(CmdBuiltinPanel);
    p.effects.brightness = 0.1;
    p.effects.shadows = 0.3;
    p.applyEffects();
    check(b.layers[0].adjustments.brightness.get() == 0.1, "effects reach the layer");
    p.showEffects();
    p.resetEffects();
    check(b.layers[0].adjustments.brightness.get() == 0.0, "the effects dialog resets them");
    p.effects.shadows = 0.3;
    cp.clearTimeRanges();
    cp.currentTime = 0.0;
    cp.play();
    pump(100);
    const int before = p.current;
    p.playlistStep(+1, false);
    check(b.layers.count() == 1 && p.current == (before + 1) % 2, "the next playlist entry plays");
    check(b.layers[0].adjustments.shadows.get() == 0.3, "effects stay for the next entry");
    // a second file as a layer that starts later: the timeline gets longer by that
    cp.pause();
    const double alone = cp.duration();
    p.addLayers({file});
    check(b.layers.count() == 2 && SendMessageW(p.layerList, LB_GETCOUNT, 0, 0) == 2 && p.selectedLayerRow() == 0, "added as the top layer");
    SetWindowTextW(p.layerDelay, L"0.5"); // (EN_CHANGE)
    check(std::abs(b.layers[1].delay.get() - 0.5) < 1e-9, "the delay edit reaches the layer");
    check(std::abs(cp.duration() - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end");
    SendMessageW(p.layerOpacity, TBM_SETPOS, TRUE, 50);
    SendMessageW(p.frame, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(p.layerOpacity));
    check(std::abs(b.layers[1].opacity.get() - 0.5) < 1e-9, "the opacity reaches the layer");
    pump(50);
    p.command(IdLayerRemove);
    check(b.layers.count() == 1 && std::abs(cp.duration() - alone) < 0.05, "removed again");
    std::printf(failures ? "media player self test: %d failure(s)\n" : "media player self test: OK\n", failures);
    return failures ? 1 : 0;
}

} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    SetProcessDPIAware(); // physical pixels: 100 % zoom = one image pixel per screen pixel
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args(argv + 1, argv + argc);
    LocalFree(argv);
    const bool test = args.size() == 2 && args[0] == L"--selftest";
    Player player;
    player.create(instance, !test);
    if (test) {
        const int rc = selfTest(player, args[1]);
        DestroyWindow(player.frame);
        return rc;
    }
    player.addFiles(args, true);
    ACCEL keys[] = {
        {FVIRTKEY | FCONTROL, 'L', CmdAddLayer},   {FVIRTKEY | FCONTROL, 'O', CmdOpen},       {FVIRTKEY | FCONTROL, 'S', CmdSaveFrame},  {FVIRTKEY | FCONTROL, 'E', CmdEffects},
        {FVIRTKEY | FCONTROL, 'R', CmdRotate},     {FVIRTKEY | FCONTROL, VK_NEXT, CmdNextItem}, {FVIRTKEY | FCONTROL, VK_PRIOR, CmdPrevItem},
        {FVIRTKEY, VK_F11, CmdFullscreen},         {FVIRTKEY | FCONTROL, '0', CmdFit},       {FVIRTKEY | FCONTROL, '1', CmdOriginal},
    };
    HACCEL accel = CreateAcceleratorTableW(keys, static_cast<int>(std::size(keys)));
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(player.frame, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DestroyAcceleratorTable(accel);
    return 0;
}
