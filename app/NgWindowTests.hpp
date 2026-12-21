#pragma once

// SPDX-License-Identifier: MIT
//
// Tests of the main window that need no person: the search window (Ctrl+K), the way an assistant starts a command, the
// tooltips, and the move of looks saved under the old ids. They run in the program itself (modeleta --demo --window-tests)
// on the offscreen platform, with a settings store of their own, so the person's settings stay as they are.

#include <QStringList>

class QMainWindow;

namespace cadcat {

// Runs the tests on `window` (a window with a demo part). Each failure is a line in `problems`; false when there is one. The
// last line of `problems` is a summary.
bool ng_window_tests(QMainWindow *window, QStringList *problems);

} // namespace cadcat
