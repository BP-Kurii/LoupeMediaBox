#pragma once
// The image editor's "Layer Style" dialog for Win32, built from the library's schema
// (lmb::layerStyleSchema): the effects in a list on the left ("[x]" = on), the chosen
// effect's settings on the right; every change goes straight to the layer (the core's
// setStyleValue), OK keeps it (one undo step), Cancel puts the old style back. Modal.

#include <windows.h>
#include <commdlg.h>

#include <cstdio>
#include <string>
#include <vector>

#include "lmb/layer_style.h"

namespace demo {

template <typename Core>
class Win32StyleDialog {
public:
    // shows it for the core's current layer; true: kept. `hidden`: not shown (self tests)
    static bool run(Core& core, HWND owner, HINSTANCE instance, bool hidden = false,
                    const std::function<void(Win32StyleDialog&)>& test = nullptr) {
        if (!core.styleBegin())
            return false;
        Win32StyleDialog d(core, owner, instance, hidden);
        if (test) {
            test(d);
            d.finish(false);
        } else {
            d.loop();
        }
        if (d.accepted_)
            core.styleCommit();
        else
            core.styleCancel();
        return d.accepted_;
    }

    // ---- for self tests ----
    bool selectSection(const std::string& label) {
        for (std::size_t i = 0; i < entries_.size(); ++i)
            if (entries_[i].label == label) {
                SendMessageW(list_, LB_SETCURSEL, i, 0);
                showSection(static_cast<int>(i));
                return true;
            }
        return false;
    }
    bool clickField(const std::string& key) { // a checkbox of the shown section
        for (const Row& r : rows_)
            if (r.field.key == key && r.field.type == "bool") {
                SendMessageW(r.control, BM_CLICK, 0, 0);
                return true;
            }
        return false;
    }
    bool clickAddAnother() { // the shown section's "Add another"
        if (!IsWindowEnabled(add_))
            return false;
        SendMessageW(add_, BM_CLICK, 0, 0);
        return true;
    }
    std::size_t entryCount() const { return entries_.size(); }

private:
    enum : int { IdList = 1, IdOk, IdCancel, IdAdd, IdRemove, IdField = 100 };
    struct Row {
        lmb::LayerStyleField field;
        std::string path;
        HWND label = nullptr, control = nullptr;
        std::vector<std::string> values; // combo entries as JSON text
    };

    Win32StyleDialog(Core& core, HWND owner, HINSTANCE instance, bool hidden) : core_(core), owner_(owner), instance_(instance) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc{sizeof wc};
            wc.lpfnWndProc = proc;
            wc.hInstance = instance;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = L"LmbDemoStyleDialog";
            RegisterClassExW(&wc);
            registered = true;
        }
        entries_ = core_.styleEntries();
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, L"LmbDemoStyleDialog", L"Layer Style", WS_CAPTION | WS_SYSMENU | WS_POPUP, CW_USEDEFAULT,
                                CW_USEDEFAULT, 700, 690, owner, nullptr, instance, this);
        font_ = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        list_ = make(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 8, 8, 170, 600, IdList);
        make(L"BUTTON", L"OK", BS_DEFPUSHBUTTON, 500, 620, 85, 26, IdOk);
        make(L"BUTTON", L"Cancel", BS_PUSHBUTTON, 592, 620, 85, 26, IdCancel);
        add_ = make(L"BUTTON", L"Add another", BS_PUSHBUTTON, 8, 620, 100, 26, IdAdd); // (more of the shown kind)
        remove_ = make(L"BUTTON", L"Remove", BS_PUSHBUTTON, 114, 620, 80, 26, IdRemove);
        fillList();
        SendMessageW(list_, LB_SETCURSEL, 0, 0);
        showSection(0);
        if (!hidden) {
            EnableWindow(owner_, FALSE);
            ShowWindow(hwnd_, SW_SHOW);
        }
    }

    ~Win32StyleDialog() {
        if (IsWindow(hwnd_))
            DestroyWindow(hwnd_);
    }

    static std::wstring wide(const std::string& s) {
        std::wstring w;
        for (char c : s)
            w += static_cast<wchar_t>(static_cast<unsigned char>(c));
        return w;
    }
    static std::string quoted(const std::string& s) { return "\"" + s + "\""; }
    static std::string unquoted(const std::string& s) { return s.size() >= 2 && s.front() == '"' ? s.substr(1, s.size() - 2) : s; }

    HWND make(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, x, y, w, h, hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return c;
    }

    void fillList() {
        const LRESULT sel = SendMessageW(list_, LB_GETCURSEL, 0, 0);
        SendMessageW(list_, LB_RESETCONTENT, 0, 0);
        for (const auto& e : entries_) {
            std::string text = e.label;
            if (!e.prefix.empty())
                text = (core_.styleValue(e.prefix + ".enabled") == "true" ? "[x] " : "[  ] ") + text;
            SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(text).c_str()));
        }
        SendMessageW(list_, LB_SETCURSEL, sel < 0 ? 0 : sel, 0);
    }

    void showSection(int index) {
        for (Row& r : rows_) {
            DestroyWindow(r.label);
            DestroyWindow(r.control);
        }
        rows_.clear();
        if (index < 0 || static_cast<std::size_t>(index) >= entries_.size())
            return;
        shown_ = index;
        const auto& entry = entries_[static_cast<std::size_t>(index)];
        EnableWindow(add_, !entry.section->more.empty());
        EnableWindow(remove_, entry.index >= 0);
        int y = 8;
        for (const lmb::LayerStyleField& f : entry.section->fields) {
            Row r{f, entry.prefix.empty() ? f.key : entry.prefix + "." + f.key};
            r.label = make(L"STATIC", wide(f.label).c_str(), 0, 190, y + 3, 170, 20, 0);
            const int id = IdField + static_cast<int>(rows_.size());
            if (f.type == "bool") {
                r.control = make(L"BUTTON", L"", BS_AUTOCHECKBOX, 365, y, 200, 22, id);
            } else if (f.type == "number" || f.type == "color") {
                r.control = f.type == "number" ? make(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 365, y, 120, 22, id)
                                               : make(L"BUTTON", L"", BS_PUSHBUTTON, 365, y, 160, 22, id);
            } else {
                r.control = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 365, y, 200, 300, id);
                if (f.type == "pattern") // the built-in patterns by name, or none
                    r.values.emplace_back("null");
                if (f.type == "enum" || f.type == "pattern")
                    for (const std::string& o : f.options)
                        r.values.push_back(quoted(o));
                else if (f.type == "contour")
                    for (const auto& [name, c] : lmb::contourPresets())
                        r.values.push_back(Core::contourJson(c));
                else
                    for (const auto& [name, g] : lmb::gradientPresets())
                        r.values.push_back(Core::gradientJson(g));
                std::vector<std::string> names = f.options;
                if (f.type == "pattern") { // plus "Own image" (a picture of the host) and "Load image..."
                    names.insert(names.begin(), "None");
                    names.emplace_back("Own image");
                    names.emplace_back("Load image...");
                }
                if (f.type == "contour")
                    for (const auto& p : lmb::contourPresets())
                        names.push_back(p.first);
                if (f.type == "gradient")
                    for (const auto& p : lmb::gradientPresets())
                        names.push_back(p.first);
                for (const std::string& n : names)
                    SendMessageW(r.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(n).c_str()));
            }
            rows_.push_back(std::move(r));
            y += 25;
        }
        refresh();
    }

    void refresh() {
        updating_ = true;
        for (Row& r : rows_) {
            const std::string v = core_.styleValue(r.path);
            if (r.field.type == "bool") {
                SendMessageW(r.control, BM_SETCHECK, v == "true" ? BST_CHECKED : BST_UNCHECKED, 0);
            } else if (r.field.type == "number") {
                SetWindowTextW(r.control, wide(v).c_str());
            } else if (r.field.type == "color") {
                SetWindowTextW(r.control, wide(unquoted(v)).c_str());
            } else {
                int found = -1;
                for (std::size_t i = 0; i < r.values.size(); ++i)
                    if (r.values[i] == v)
                        found = static_cast<int>(i);
                if (found < 0 && r.field.type == "pattern" && !v.empty() && v != "null")
                    found = static_cast<int>(r.values.size()); // a number: "Own image"
                SendMessageW(r.control, CB_SETCURSEL, static_cast<WPARAM>(found), 0);
            }
        }
        updating_ = false;
    }

    void changed(int id, int code) {
        if (updating_ || id < IdField || id - IdField >= static_cast<int>(rows_.size()))
            return;
        Row& r = rows_[static_cast<std::size_t>(id - IdField)];
        std::string json;
        if (r.field.type == "bool" && code == BN_CLICKED) {
            json = SendMessageW(r.control, BM_GETCHECK, 0, 0) == BST_CHECKED ? "true" : "false";
        } else if (r.field.type == "number" && code == EN_KILLFOCUS) {
            wchar_t buf[64] = {};
            GetWindowTextW(r.control, buf, 64);
            double v = 0;
            if (std::swscanf(buf, L"%lf", &v) != 1)
                return refresh();
            char out[64];
            std::snprintf(out, sizeof out, "%.10g", std::clamp(v, r.field.min, r.field.max));
            json = out;
        } else if (r.field.type == "color" && code == BN_CLICKED) {
            unsigned cr = 0, cg = 0, cb = 0, ca = 255;
            std::sscanf(unquoted(core_.styleValue(r.path)).c_str(), "#%2x%2x%2x%2x", &cr, &cg, &cb, &ca);
            static COLORREF custom[16] = {};
            CHOOSECOLORW cc{sizeof cc};
            cc.hwndOwner = hwnd_;
            cc.rgbResult = RGB(cr, cg, cb);
            cc.lpCustColors = custom;
            cc.Flags = CC_RGBINIT | CC_FULLOPEN;
            if (!ChooseColorW(&cc))
                return;
            char out[16];
            std::snprintf(out, sizeof out, "#%02x%02x%02x%02x", GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult), ca);
            json = quoted(out);
        } else if ((r.field.type == "enum" || r.field.type == "contour" || r.field.type == "gradient" || r.field.type == "pattern") && code == CBN_SELCHANGE) {
            const LRESULT i = SendMessageW(r.control, CB_GETCURSEL, 0, 0);
            if (r.field.type == "pattern" && static_cast<std::size_t>(i) == r.values.size() + 1) // "Load image..."
                loadPattern(r.path);
            if (i < 0 || static_cast<std::size_t>(i) >= r.values.size())
                return refresh();
            json = r.values[static_cast<std::size_t>(i)];
        } else {
            return;
        }
        core_.setStyleValue(r.path, json);
        refresh();
        if (r.field.key == "enabled")
            fillList();
    }

    void loadPattern(const std::string& path) {
        wchar_t file[MAX_PATH] = {};
        OPENFILENAMEW ofn{sizeof ofn};
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.psd\0All files\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (!GetOpenFileNameW(&ofn))
            return;
        const int n = WideCharToMultiByte(CP_UTF8, 0, file, -1, nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<std::size_t>(n > 0 ? n - 1 : 0), '\0');
        WideCharToMultiByte(CP_UTF8, 0, file, -1, utf8.data(), n, nullptr, nullptr);
        core_.styleLoadPattern(path, utf8);
    }

    // "Add another" / "Remove": the list again, the new (or the one before the removed) entry shown
    void more(bool add) {
        if (shown_ < 0)
            return;
        const auto entry = entries_[static_cast<std::size_t>(shown_)];
        const std::string kind = entry.section->key;
        if (add ? !core_.styleAddMore(kind) : !core_.styleRemoveMore(kind, entry.index))
            return;
        entries_ = core_.styleEntries();
        int row = shown_ - 1;
        if (add) { // the last of this kind
            for (std::size_t i = 0; i < entries_.size(); ++i)
                if (entries_[i].section->key == kind)
                    row = static_cast<int>(i);
        }
        SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
        fillList();
        SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
        showSection(row);
    }

    void finish(bool ok) {
        accepted_ = ok;
        done_ = true;
        EnableWindow(owner_, TRUE);
        if (IsWindow(hwnd_))
            DestroyWindow(hwnd_);
        if (owner_)
            SetForegroundWindow(owner_);
    }

    void loop() {
        MSG msg;
        while (!done_ && GetMessageW(&msg, nullptr, 0, 0) > 0)
            if (!IsDialogMessageW(hwnd_, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE)
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        auto* d = reinterpret_cast<Win32StyleDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (d && msg == WM_COMMAND) {
            const int id = LOWORD(wp), code = HIWORD(wp);
            if (id == IdOk)
                d->finish(true);
            else if (id == IdCancel)
                d->finish(false);
            else if (id == IdAdd || id == IdRemove)
                d->more(id == IdAdd);
            else if (id == IdList && code == LBN_SELCHANGE)
                d->showSection(static_cast<int>(SendMessageW(d->list_, LB_GETCURSEL, 0, 0)));
            else
                d->changed(id, code);
            return 0;
        }
        if (d && msg == WM_CLOSE) {
            d->finish(false);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    Core& core_;
    HWND owner_, hwnd_ = nullptr, list_ = nullptr;
    HINSTANCE instance_;
    HFONT font_ = nullptr;
    std::vector<typename Core::StyleEntry> entries_;
    std::vector<Row> rows_;
    HWND add_ = nullptr, remove_ = nullptr;
    int shown_ = -1;
    bool updating_ = false, done_ = false, accepted_ = false;
};

} // namespace demo
