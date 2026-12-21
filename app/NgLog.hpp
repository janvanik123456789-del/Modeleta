#pragma once

// SPDX-License-Identifier: MIT
//
// The running log: what was done in the program, so that a fault can be traced back to the steps before it. One file per run
// in %LOCALAPPDATA%\CADCAT\logs (CADCAT_LOG_DIR names another folder), the last twenty kept. It stays on this computer.
// Written: files opened and saved, buttons, menu items and keys, windows opened and closed, picks, the commands sent to the
// kernel and what it refused, errors shown or caught, Qt's warnings, and the stack of a crash.

#include <QString>

class QApplication;

namespace cadcat {

// Opens this run's file and drops the oldest ones. Nothing is logged before it (the tests).
void log_start(const QString &version);

// One line with the time; a long one is cut. Safe from any thread, nothing happens without a log.
void log_line(const QString &line);

QString log_path();     // this run's file, empty without a log
QString log_folder();

// What the person does, taken from the application's events; and Qt's warnings.
void log_watch(QApplication &application);

// A crash writes its stack into the log (into CADCAT_CRASH_LOG when that is set) and then goes on to Windows as before.
void log_crashes();

} // namespace cadcat
