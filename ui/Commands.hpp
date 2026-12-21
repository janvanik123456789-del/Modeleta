// SPDX-License-Identifier: MIT
#pragma once

// The commands of the new GUI, one list (docs/PROHLIZEC.md): what each is called, what it does in one sentence, which
// icon it has and which key it answers to by default. The menus, the bars, the tips and the status line read it, so a
// name or a description is written once. The id never changes: layouts, saved keys and the AI know a command by it,
// whatever it is called on the screen.
//
// The texts are English sources, translated when asked (the context "ui" of ui_cs.ts).

#include <QKeySequence>
#include <QString>

#include <vector>

namespace modeleta {

struct Command {
    QString id;            // stable: "fit_all", "view_front"
    const char *name;      // as a menu and a tip show it; & marks the mnemonic of a menu entry
    const char *description;   // what it does, one sentence
    QString icon;          // the icon's key (cadcat::toolbar_icon); empty: no icon
    QKeySequence shortcut; // the default; empty: none
    const char *group;     // where the settings list it: "File", "View", "Tools" or "Tree"
};

// All of them, in the order the settings list them.
const std::vector<Command> &commands();
// The command of this id; null when there is none.
const Command *find_command(const QString &id);

// The name as the screen shows it (translated, with its mnemonic &).
QString command_name(const Command &command);
// The name without the mnemonic, as a tip or a table shows it.
QString command_plain_name(const Command &command);
// What it does, translated.
QString command_description(const Command &command);
// The tip: "Name (key)" and the description under it.
QString command_tip(const Command &command);

} // namespace modeleta
