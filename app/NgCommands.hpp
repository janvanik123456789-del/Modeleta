#pragma once

// SPDX-License-Identifier: MIT
//
// The commands of the main window as the person sees them: every button of every toolbar, with a stable id, the
// name and the short description it has by default, and what the person has changed (Options > Look). The names are
// kept in QSettings by id, so a rename survives a restart and a new language; the id is made of the toolbar and the
// icon, not of the words, which change with the language.

#include <QIcon>
#include <QKeySequence>
#include <QString>
#include <vector>

class QAction;
class QMainWindow;

namespace cadcat {

struct NgCommand {
    QString id;            // "StandardBar/open": the toolbar's object name and the icon's key (or the words when there is none)
    QString bar_id;
    QString bar_title;
    QAction *action = nullptr;
    QString icon_key;      // the key toolbar_icon() drew it from; empty for a button with words only
    QString default_icon_key;   // the key of the icon the program gave it (the id is made of this, whatever icon it shows now)
    QKeySequence default_shortcut;   // the key the program gave it (none: empty)
    QString default_name;  // what the program calls it
    QString default_tip;   // what the program says about it (the table's description when it has one: NgCommandInfo.hpp)
    QString description;   // the table's description, translated; empty when the table has none
    QStringList keywords;  // the words the command search finds it by, besides its name
    QString kind;          // NgCommandInfo::kind; empty when the table has no entry
    QString legacy_id;     // the id made from toolbar and icon, which saved looks of earlier versions use
};

// Every command of every toolbar of `window` (the ribbon's own not counted), in the order of the bars.
std::vector<NgCommand> ng_commands(QMainWindow *window);
// Moves what the user chose under an old id (look/commands/<old>, the list of recent commands) to the stable id. It runs
// once at the first listing; a loaded look file calls it again.
void ng_migrate_command_ids();

// What the command is for, as the person reads it: their own description, else the table's, else the program's tip when it
// says more than the name; empty when there is none.
QString ng_command_description(const NgCommand &command);

// What the person has chosen for this command; empty: nothing, the default stands.
QString ng_command_name_choice(const QString &id);
QString ng_command_tip_choice(const QString &id);
// The shortcut chosen, as portable text ("Ctrl+Shift+X"); "-" says the person took the program's key away; empty: none chosen.
QString ng_command_shortcut_choice(const QString &id);
// The icon chosen: "key:<icon of the program>", "lib:<source>/<name>" or "file:<path>"; empty: the program's own.
QString ng_command_icon_choice(const QString &id);
// The icon such a choice stands for (null when the file cannot be read).
QIcon ng_icon_of_choice(const QString &choice);
// Keeps the choice (an empty text forgets it).
void ng_command_choose(const QString &id, const QString &name, const QString &tip, const QString &icon, const QString &shortcut);
// Forgets all choices.
void ng_command_forget_all();

// Writes every command (id, bar, name, description, shortcut, icon key) as JSON: the list for people and assistants, and
// the check of what still lacks a description. False when the file cannot be written.
bool ng_dump_commands(QMainWindow *window, const QString &path);

// The list of commands as a page of Markdown (docs/PRIKAZY.md): a table for each toolbar with the stable id, the name, the
// description, the key and what running the command does. It is made from the program, so it cannot drift from it; the
// text is in the language of the run (the file is made with CADCAT_LANG=cs).
QString ng_commands_markdown(QMainWindow *window);
bool ng_write_commands_markdown(QMainWindow *window, const QString &path);
// Whether the file at `path` is what ng_commands_markdown makes now; otherwise `problem` says how to make it again.
bool ng_check_commands_markdown(QMainWindow *window, const QString &path, QString *problem);

// The check behind the test commands.info: the table is sound, no entry is stale, and every command has a description unless
// the file at `baseline` (one id a line, `#` for comments) lists it; that file can only shrink. Each problem is a line in
// `problems`; false when there is one.
bool ng_check_commands(QMainWindow *window, const QString &baseline, QStringList *problems);

// Puts the chosen names and descriptions on the buttons (and the defaults back on the ones no longer chosen).
void ng_apply_command_look(QMainWindow *window);

} // namespace cadcat
