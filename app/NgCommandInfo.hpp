#pragma once

// SPDX-License-Identifier: MIT
//
// What a command is for, in one place: the sentence the tooltip shows, the words the command search finds it by, and
// what an assistant reads about it. The rest of a command (its name, icon, key) is the toolbar's; this is the part
// written by hand. A command without an entry is allowed only while it stands in docs/prikazy-bez-popisu.txt, which
// can only shrink (the test commands.info).
//
// The table follows MitCad's command definitions (one short line a command, keywords for the search) and SolidCraft's
// rule that a command without its help fails a test.

#include <QString>
#include <QStringList>

namespace cadcat {

constexpr int kCommandDescriptionLimit = 80;   // characters of the English source: one line in a tooltip

struct NgCommandInfo {
    QString id;            // the stable id: area.name (solid.fillet); what saved looks, the search and the assistant call it by
    QString legacy;        // the id the program made before from toolbar and icon; still understood everywhere
    QString description;   // translated: what it does, in one line
    QStringList keywords;  // other words it is found by, translated and English together
    // What running it does, which says who may start it (an assistant): view (only what is shown: always), form (opens a form
    // or takes a sketch tool, the person goes on: needs "edit"), edit (changes the design at once: "edit"), save (writes a
    // file: "save"), dialog (asks the person something in a window of the system: never started by an assistant).
    QString kind;
};

// The entry of a command by its stable id or by its old one (an empty id when there is none).
NgCommandInfo ng_command_info(const QString &id);
// The stable id of a command given by either id; an id nobody knows comes back empty.
QString ng_command_stable_id(const QString &id);
// The old ids of the table, in its order.
QStringList ng_command_info_legacy_ids();
// The stable ids the table holds, in its order.
QStringList ng_command_info_ids();
// Problems of the table itself (a duplicate id, an empty or a too long description), each as a line of text.
QStringList ng_command_info_problems();

} // namespace cadcat
