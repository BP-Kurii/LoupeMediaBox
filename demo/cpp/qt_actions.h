#pragma once
// Qt6 demos: a core's commands (demo::Action) into the menus, by their menu name.

#include <QAction>
#include <QMenu>
#include <QString>

#include <map>
#include <string>
#include <vector>

#include "demo_actions.h"

namespace demo {

inline void addActionsToMenus(const std::vector<Action>& actions, const std::map<std::string, QMenu*>& menus) {
    for (const Action& a : actions) {
        const auto it = menus.find(a.menu);
        if (it == menus.end() || !it->second)
            continue;
        QMenu* m = it->second;
        if (a.separatorBefore)
            m->addSeparator();
        QAction* q = m->addAction(QString::fromStdString(a.label));
        if (!a.shortcut.empty())
            q->setShortcut(QKeySequence(QString::fromStdString(a.shortcut)));
        QObject::connect(q, &QAction::triggered, q, [run = a.run] { run(); });
        if (a.checked) {
            q->setCheckable(true);
            QObject::connect(m, &QMenu::aboutToShow, q, [q, checked = a.checked] { q->setChecked(checked()); });
        }
    }
}

} // namespace demo
