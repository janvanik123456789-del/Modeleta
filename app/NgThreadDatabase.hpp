// SPDX-License-Identifier: MIT
// The thread database of the Hole Definition (docs/DIRY.md): every *.csv file in the thread directory is one type of thread, its name
// the type's name, its rows the sizes. Columns (the first line names them, ';' or ',' between them, a decimal point, millimetres):
//   designation; major; pitch; minor; tap_drill
// `designation`, `major` and `pitch` are required; `minor` (the bore of a tapped hole) is D - 1.082532 P and `tap_drill` is `minor`
// when a file leaves them out. The directory is made, with a few tables written into it, when there is none.
#pragma once

#include <QPair>
#include <QString>
#include <QVector>

namespace cadcat {

struct NgThreadRow {
    QString designation;
    double major = 0;
    double pitch = 0;
    double minor = 0;
    double tap_drill = 0;
};

struct NgThreadType {
    QString name;                 // the file's name without .csv
    QVector<NgThreadRow> rows;
};

// One file's text; `error` says what was wrong with a line that was left out (empty when all were read).
QVector<NgThreadRow> parse_thread_csv(const QString &text, QString *error = nullptr);

// %LOCALAPPDATA%\CADCAT\threads (CADCAT_THREADS names another directory).
QString thread_directory();

// The tables written into an empty directory.
QVector<QPair<QString, QString>> default_thread_files();

// Reads the directory (and writes the default tables into it first when it holds no .csv file), the types sorted by name.
QVector<NgThreadType> load_thread_types();

} // namespace cadcat
