#pragma once

// SPDX-License-Identifier: MIT
//
// The classic Save Management, lean: one table of every file a session stands on - the open documents and
// the components of their products - with its state (Open, Modified, New), where it will go and what
// will be done to it. The dialog only edits the entries (the action and the place); the shell does the
// saving (NgShell::save_management), so the dialog knows nothing of the kernel.

#include <QString>
#include <QVector>

class QPixmap;
class QWidget;

namespace cadcat {

struct NgSaveEntry {
    QString state;      // "Open" (nothing to save), "Modified" or "New" (no file yet)
    QString name;       // the file's name, with its extension
    QString location;   // the folder
    QString action;     // "" (nothing), "Save" or "Save as new"
    QString access;     // "Read Write" or "Read Only"
    QString kind;       // "part" or "product"
    int doc = -1;       // the open document this row is, -1 for a component without a window
    int owner = -1;     // for a component row: the open document whose product holds it
    QString component;  // for a component row: its uid in that product
    int depth = 0;      // for a component row: how deep it stands in the product (0: directly under it)
    int follows = -1;   // a part of an assembly not saved yet: the row of that assembly, whose place and action it takes
};

// The action a row starts with: a changed file is saved where it is, a new one is saved as new.
QString default_save_action(const NgSaveEntry &entry);

// How many rows still need an action (changed or new, and no action chosen).
int unsaved_left(const QVector<NgSaveEntry> &entries);

// The dialog's picture, without showing it (the verification: cadcat-save-tests <file.png>).
QPixmap render_save_management(QVector<NgSaveEntry> &entries);

// Shows the dialog; true when the user pressed OK (the entries then carry the chosen actions).
bool run_save_management(QWidget *parent, QVector<NgSaveEntry> &entries);

} // namespace cadcat
