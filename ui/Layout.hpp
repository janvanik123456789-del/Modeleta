// SPDX-License-Identifier: MIT
#pragma once

// Where each command's icon stands (docs/PROHLIZEC.md, "Panely příkazů a rozložení lišt"): a layout is only a table
// command -> bar, side of the window and order. The commands know nothing of the bars, so a layout chosen in the
// settings moves the icons without touching the commands. Long-time users keep the mouse paths they learnt.
//
// "classic" (the default) stands the icons where classic CAD has them: Standard, View and Measure at the bottom.

#include <QHash>
#include <QString>
#include <qnamespace.h>

#include <vector>

namespace modeleta {

struct Placement {
    QString bar;          // the bar's id (bar_title gives its name)
    Qt::ToolBarArea area = Qt::BottomToolBarArea;
    int order = 0;        // the bars of one side, and the icons of one bar, go in this order
};

// The ribbon of a layout (Microsoft's pas karet): tabs, each with groups of commands under a caption. The commands are
// the list's (Commands.hpp), by id.
struct RibbonGroup {
    QString title;
    std::vector<QString> commands;
};
struct RibbonTab {
    QString title;
    std::vector<RibbonGroup> groups;
};

struct Layout {
    QString id;
    QString name;         // as the settings list it
    QString note;         // what it is like
    QHash<QString, Placement> places;   // by the command's id; a command not listed has no icon
    std::vector<RibbonTab> ribbon;      // a layout with tabs shows a ribbon instead of the bars `places` gives

    bool is_ribbon() const { return !ribbon.empty(); }
};

// The layouts there are, the default first.
const std::vector<Layout> &layouts();
// The layout of this id, else the default.
const Layout &layout(const QString &id);
// The name a bar shows (its window title, as in the bars' menu).
QString bar_title(const QString &bar);

} // namespace modeleta
