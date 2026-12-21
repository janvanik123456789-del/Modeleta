// SPDX-License-Identifier: MIT
//
// The rules of Save Management that need no window (app/NgSaveManagement.hpp): which action a row starts
// with and when the dialog may be left. Runs as ctest `save.rules`.

#include "NgSaveManagement.hpp"

#include <QApplication>
#include <QPixmap>

#include <cstdio>

namespace {

int failures = 0;

void expect(bool value, const char *what) {
    if (!value) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

using cadcat::NgSaveEntry;

NgSaveEntry entry(const char *state, const char *access = "Read Write") {
    NgSaveEntry e;
    e.state = QString::fromLatin1(state);
    e.access = QString::fromLatin1(access);
    return e;
}

} // namespace

int main(int argc, char **argv) {
    if (argc > 1) {
        // The picture of the dialog over sample rows: the verification without a click.
        QApplication application(argc, argv);
        QVector<NgSaveEntry> rows = {entry("Modified"), entry("New"), entry("Open"), entry("Open", "Read Only")};
        rows[0].name = QStringLiteral("SESTAVA.mitproduct");  rows[0].location = QStringLiteral("C:/work/test");
        rows[1].name = QStringLiteral("Valec.mitpart");       rows[1].location = QStringLiteral("C:/work/test");
        rows[2].name = QStringLiteral("Koule.mitpart");       rows[2].location = QStringLiteral("C:/work/test/Parts");
        rows[3].name = QStringLiteral("Kvadr_s_dirou.mitpart"); rows[3].location = QStringLiteral("C:/work/test/Parts");
        return cadcat::render_save_management(rows).save(QString::fromLocal8Bit(argv[1])) ? 0 : 1;
    }
    expect(cadcat::default_save_action(entry("Open")).isEmpty(), "an unchanged file needs no action");
    expect(cadcat::default_save_action(entry("Modified")) == QLatin1String("Save"), "a changed file is saved");
    expect(cadcat::default_save_action(entry("Modified", "Read Only")).isEmpty(),
           "a read-only file is not saved where it is: the user must choose Save As");
    expect(cadcat::default_save_action(entry("New")) == QLatin1String("Save as new"), "a new file is saved as new");

    QVector<NgSaveEntry> entries = {entry("Open"), entry("Modified"), entry("New")};
    expect(cadcat::unsaved_left(entries) == 2, "two rows still wait for an action");
    entries[1].action = QStringLiteral("Save");
    entries[2].action = QStringLiteral("Save as new");
    expect(cadcat::unsaved_left(entries) == 0, "none left once every changed and new row has one");

    if (failures == 0) {
        std::printf("save.rules: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
