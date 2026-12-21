#pragma once

// SPDX-License-Identifier: MIT
//
// The workbench registry. A workbench is a state of a window, not of
// the program: every document carries its workbench id (`part.solid`,
// `product.assembly`, later `part.surface`, `cam`, `fem`, ...) and the
// shell shows the menu of the workbench of the focused window. The
// registry is the one place that knows which ids exist; a new
// environment is a new row here plus its menu items in the shell's
// workbench menu - the shell itself never tests a document type.

#include <QString>

namespace cadcat {

// One workbench: the id a document carries and the title its menu
// shows, the classic "Part Design" and "Assembly Design" among them.
struct NgWorkbench {
    const char *id;
    const char *title;
};

// The workbench with this id, or nullptr when this program does not
// know it (a file from a later version, a workbench not installed).
const NgWorkbench *workbench(const QString &id);

} // namespace cadcat
