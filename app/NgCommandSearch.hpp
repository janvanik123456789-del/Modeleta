#pragma once

// SPDX-License-Identifier: MIT
//
// Command search (Ctrl+K): a small window over the main window with a line to type in and the commands that fit
// it, every button of every toolbar under the name the person sees (the renames of Options > Look count). Enter, or a
// double click, runs the command; Esc closes it. A command that cannot run now is listed greyed out.

class QMainWindow;

namespace cadcat {

void ng_open_command_search(QMainWindow *window);

} // namespace cadcat
