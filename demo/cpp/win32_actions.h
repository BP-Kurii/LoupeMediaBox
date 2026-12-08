#pragma once
// Win32 demos: a core's commands (demo::Action) into menus (ids from `firstId`), their
// accelerators, and the check marks of the modes (call update() on WM_INITMENUPOPUP).

#include <windows.h>

#include <map>
#include <string>
#include <vector>

#include "demo_actions.h"

namespace demo {

class Win32Actions {
public:
    Win32Actions(std::vector<Action> actions, WORD firstId) : actions_(std::move(actions)), first_(firstId) {}

    void addToMenus(const std::map<std::string, HMENU>& menus) {
        for (std::size_t i = 0; i < actions_.size(); ++i) {
            const Action& a = actions_[i];
            const auto it = menus.find(a.menu);
            if (it == menus.end())
                continue;
            if (a.separatorBefore)
                AppendMenuW(it->second, MF_SEPARATOR, 0, nullptr);
            std::string text = a.label + (a.shortcut.empty() ? "" : "\t" + a.shortcut);
            AppendMenuW(it->second, MF_STRING, first_ + i, std::wstring(text.begin(), text.end()).c_str());
            menuOf_[i] = it->second;
        }
    }

    // WM_COMMAND: true when it was one of these
    bool run(WORD id) {
        if (id < first_ || id >= first_ + actions_.size())
            return false;
        actions_[id - first_].run();
        return true;
    }

    void update() { // the check marks of the modes
        for (std::size_t i = 0; i < actions_.size(); ++i)
            if (actions_[i].checked && menuOf_.count(i))
                CheckMenuItem(menuOf_[i], first_ + static_cast<UINT>(i), MF_BYCOMMAND | (actions_[i].checked() ? MF_CHECKED : MF_UNCHECKED));
    }

    // accelerators for the shortcuts ("Ctrl+Shift+A", "Del", "Shift+F5")
    void addAccelerators(std::vector<ACCEL>& out) const {
        for (std::size_t i = 0; i < actions_.size(); ++i) {
            std::string s = actions_[i].shortcut;
            if (s.empty())
                continue;
            BYTE flags = FVIRTKEY;
            auto eat = [&](const char* p, BYTE f) {
                if (s.rfind(p, 0) == 0) {
                    s = s.substr(std::char_traits<char>::length(p));
                    flags |= f;
                    return true;
                }
                return false;
            };
            while (eat("Ctrl+", FCONTROL) || eat("Shift+", FSHIFT) || eat("Alt+", FALT)) {
            }
            WORD key = 0;
            if (s == "Del")
                key = VK_DELETE;
            else if (s.size() >= 2 && s[0] == 'F')
                key = static_cast<WORD>(VK_F1 + std::stoi(s.substr(1)) - 1);
            else if (s.size() == 1)
                key = static_cast<WORD>(static_cast<unsigned char>(s[0]));
            if (key)
                out.push_back({flags, key, static_cast<WORD>(first_ + i)});
        }
    }

private:
    std::vector<Action> actions_;
    WORD first_;
    std::map<std::size_t, HMENU> menuOf_;
};

} // namespace demo
