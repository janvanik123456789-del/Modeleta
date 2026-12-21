// SPDX-License-Identifier: MIT
//
// CADCAT's stand-ins for the parts of Mitcad's framework the drawing environment calls: plain Qt dialogs, no test
// synchronisation, no translation of the kernel's messages.

#include <QColorDialog>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QResizeEvent>
#include <QTimer>

#include "../OcctViewer.hpp"
#include "../browser/DocumentHost.hpp"
#include "Dialogs.hpp"
#include "ModelMessages.hpp"
#include "TestSync.hpp"

namespace mitcad {

void DocumentHost::whenIdle(QObject* context, std::function<void()> call) {
  QTimer::singleShot(0, context, std::move(call));
}

// The sheet fills the view it lies over.
void OcctViewer::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  for (QWidget* child : findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
    if (!child->isWindow()) {
      child->setGeometry(rect());
    }
  }
}

void prepareModal(QDialog*) {}
int execDialog(QDialog* dialog) { return dialog->exec(); }
void prepareFileDialog(QFileDialog*) {}
void showDialog(QWidget* widget) { widget->show(); }
void openDialog(QDialog* dialog) { dialog->open(); }
void waitDialogUntil(const std::function<bool()>& completed) {
  while (!completed()) {
    QEventLoop loop;
    loop.processEvents(QEventLoop::WaitForMoreEvents);
  }
}
void prepareProgressDialog(QProgressDialog*) {}
QAction* execMenu(QMenu* menu, const QPoint& position) { return menu->exec(position); }
QString dialogText(QWidget* parent, const QString& title, const QString& label, const QString& initial, bool* accepted) {
  return QInputDialog::getText(parent, title, label, QLineEdit::Normal, initial, accepted);
}
QString dialogItem(QWidget* parent, const QString& title, const QString& label, const QStringList& items, int current,
                   bool* accepted) {
  return QInputDialog::getItem(parent, title, label, items, current, false, accepted);
}
QString dialogOpenFileName(QWidget* parent, const QString& title, const QString& directory, const QString& filter,
                           QString* selectedFilter) {
  return QFileDialog::getOpenFileName(parent, title, directory, filter, selectedFilter);
}
QStringList dialogOpenFileNames(QWidget* parent, const QString& title, const QString& directory, const QString& filter,
                                QString* selectedFilter) {
  return QFileDialog::getOpenFileNames(parent, title, directory, filter, selectedFilter);
}
QString dialogSaveFileName(QWidget* parent, const QString& title, const QString& directory, const QString& filter,
                           QString* selectedFilter) {
  return QFileDialog::getSaveFileName(parent, title, directory, filter, selectedFilter);
}
QString dialogDirectory(QWidget* parent, const QString& title, const QString& directory) {
  return QFileDialog::getExistingDirectory(parent, title, directory);
}
QStringList dxfUnits(const QString& first) {
  QStringList units{first, QStringLiteral("mm"), QStringLiteral("cm"), QStringLiteral("m"), QStringLiteral("in"),
                    QStringLiteral("ft")};
  units.removeDuplicates();
  return units;
}
QString dxfUnitFilter(const QString& unit) { return QStringLiteral("DXF drawing in %1 (*.dxf)").arg(unit); }
QString dialogSaveDxf(QWidget* parent, const QString& title, const QString& suggested, QString& unit) {
  QStringList filters;
  const QStringList units = dxfUnits(unit);
  for (const QString& each : units) {
    filters.append(dxfUnitFilter(each));
  }
  QString chosen = filters.first();
  const QString path = QFileDialog::getSaveFileName(parent, title, suggested, filters.join(QStringLiteral(";;")), &chosen);
  if (!path.isEmpty()) {
    unit = units.value(filters.indexOf(chosen), unit);
  }
  return path;
}
QString dialogChooseFile(QWidget* parent, const QString& title, const QString& directory, const QString& filter,
                         const QString&, const QString&) {
  return QFileDialog::getOpenFileName(parent, title, directory, filter);
}
QColor dialogColor(const QColor& initial, QWidget* parent, const QString& title, QColorDialog::ColorDialogOptions options) {
  return QColorDialog::getColor(initial, parent, title, options);
}
QMessageBox::StandardButton sheetWarning(QWidget* parent, const QString& title, const QString& text,
                                         QMessageBox::StandardButtons buttons, QMessageBox::StandardButton defaultButton) {
  return QMessageBox::warning(parent, title, text, buttons, defaultButton);
}
QMessageBox::StandardButton sheetInformation(QWidget* parent, const QString& title, const QString& text,
                                             QMessageBox::StandardButtons buttons, QMessageBox::StandardButton defaultButton) {
  return QMessageBox::information(parent, title, text, buttons, defaultButton);
}
QMessageBox::StandardButton sheetCritical(QWidget* parent, const QString& title, const QString& text,
                                          QMessageBox::StandardButtons buttons, QMessageBox::StandardButton defaultButton) {
  return QMessageBox::critical(parent, title, text, buttons, defaultButton);
}
QMessageBox::StandardButton sheetQuestion(QWidget* parent, const QString& title, const QString& text,
                                          QMessageBox::StandardButtons buttons, QMessageBox::StandardButton defaultButton) {
  return QMessageBox::question(parent, title, text, buttons, defaultButton);
}

QString modelMessage(const QString& english) { return english; }
QString modelMessage(const char* english) { return QString::fromUtf8(english); }
QStringList modelMessages(const QStringList& english) { return english; }

void TestSync::watch(QTimer*) {}
bool TestSync::settling() { return false; }
void TestSync::installIfRequested() {}

} // namespace mitcad
