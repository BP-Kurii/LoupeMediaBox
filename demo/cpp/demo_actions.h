#pragma once
// Menu commands a demo core offers, so every toolkit's UI builds the same menus from them.

#include <functional>
#include <string>
#include <vector>

namespace demo {

struct Action {
    std::string menu;     // "Edit", "Select"
    std::string label;
    std::string shortcut; // "Ctrl+C" (Qt's / .NET's notation), empty: none
    std::function<void()> run;
    std::function<bool()> checked; // set: a checkable item (a mode)
    bool separatorBefore = false;
};

} // namespace demo
