// The parts list of a drawing: a plain table of the shop's columns, the
// header at the bottom on the title block, filled in by hand as in a
// spreadsheet.
#pragma once

#include <QJsonObject>
#include <QString>

class QWidget;

namespace mitcad {
class DocumentHost;
}

namespace mitcad::drawings {

// The number of the parts list already on `sheet` (the table under the
// shop's headers), 0 when there is none.
int partsTableOn(const QJsonObject& sheet);

// The empty table put on `sheet` (an entry of the drawing query's sheets);
// the number of its note, 0 when the program refused it (`error` says why).
int insertPartsTable(DocumentHost& host, const QString& drawing, int index, const QJsonObject& sheet, QString* error);

// Asks a new free table's size; false when cancelled.
bool askTableSize(QWidget* parent, int* across, int* down);

// The window that edits the cells of a custom table (`note`: its entry of
// the drawing query). False when the program refused the change.
bool editTableCells(QWidget* parent, DocumentHost& host, const QString& drawing, const QJsonObject& note,
                    double usualHeight, QString* error);

} // namespace mitcad::drawings
