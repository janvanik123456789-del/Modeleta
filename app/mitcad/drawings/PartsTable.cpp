#include "PartsTable.hpp"

#include <algorithm>
#include <cstdlib>

#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QDir>
#include <QFontDatabase>
#include <QLineEdit>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QHeaderView>
#include <QJsonArray>
#include <QKeyEvent>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "../browser/DocumentHost.hpp"
#include "../view/AnnotationDialogs.hpp"
#include "../view/TextFonts.hpp"

namespace mitcad::drawings {
namespace {

struct Text {
  Q_DECLARE_TR_FUNCTIONS(PartsTable)
};

constexpr double kRowHeight = 6.0;
constexpr double kHeaderHeight = 9.0;
constexpr int kEmptyRows = 5;
constexpr double kFreeColumnWidth = 30.0;

struct Column {
  QString header;
  double width;
  const char* align;
};

// The shop's parts list, 180 mm wide as its title block.
QList<Column> columns() {
  return {{Text::tr("Qty"), 13, "center"},
          {Text::tr("Name"), 46, "left"},
          {Text::tr("Size/Supplier"), 34, "left"},
          {Text::tr("Standard - material - catalogue number"), 50, "left"},
          {Text::tr("Drawing no."), 27, "center"},
          {Text::tr("Item"), 10, "center"}};
}

// The headers are written smaller, so that two lines fit their row.
constexpr double kHeaderText = 2.5;

// A header too long for its column, broken at the space nearest its middle.
QString headerIn(const Column& column) {
  const QString& text = column.header;
  if (text.size() * 0.7 * kHeaderText <= column.width - 2.0) {
    return text;
  }
  int best = -1;
  for (int at = text.indexOf(QLatin1Char(' ')); at >= 0; at = text.indexOf(QLatin1Char(' '), at + 1)) {
    if (best < 0 || std::abs(2 * at - text.size()) < std::abs(2 * best - text.size())) {
      best = at;
    }
  }
  return best < 0 ? text : text.left(best) + QLatin1Char('\n') + text.mid(best + 1);
}

// A cell's look, kept with its item: "font", "height", "bold", "italic",
// "underline", "color", "fill" and "align"; what is left out is the table's.
constexpr int kLook = Qt::UserRole + 1;

// The look a cell of the drawing query has.
QVariantMap lookOf(const QJsonObject& cell) {
  QVariantMap look;
  for (const char* key : {"font", "height", "color", "fill", "align"}) {
    const QJsonValue value = cell.value(QLatin1String(key));
    if (!value.isUndefined() && !value.isNull()) {
      look.insert(QLatin1String(key), value.toVariant());
    }
  }
  const QJsonObject style = cell.value(QStringLiteral("style")).toObject();
  for (const char* key : {"bold", "italic", "underline"}) {
    if (style.value(QLatin1String(key)).toBool()) {
      look.insert(QLatin1String(key), true);
    }
  }
  return look;
}

// The cell of the window shown as it will look.
void showLook(QTableWidgetItem* item, const QFont& base, double usual) {
  const QVariantMap look = item->data(kLook).toMap();
  QFont font(textFontFamily(look.value(QStringLiteral("font")).toString()));
  font.setBold(look.value(QStringLiteral("bold")).toBool());
  font.setItalic(look.value(QStringLiteral("italic")).toBool());
  font.setUnderline(look.value(QStringLiteral("underline")).toBool());
  const double own = look.value(QStringLiteral("height")).toDouble();
  const double height = own > 0.0 ? own : usual;
  const double points = base.pointSizeF() > 0.0 ? base.pointSizeF() : 9.0;
  font.setPointSizeF(points * std::clamp(height / 3.5, 0.6, 3.0));
  item->setFont(font);
  const QString color = look.value(QStringLiteral("color")).toString();
  const QString fill = look.value(QStringLiteral("fill")).toString();
  item->setData(Qt::ForegroundRole, color.isEmpty() ? QVariant() : QVariant(QBrush(QColor(color))));
  item->setData(Qt::BackgroundRole, fill.isEmpty() ? QVariant() : QVariant(QBrush(QColor(fill))));
  const QString align = look.value(QStringLiteral("align")).toString();
  item->setTextAlignment(Qt::AlignVCenter | (align == QStringLiteral("center")  ? Qt::AlignHCenter
                                             : align == QStringLiteral("right") ? Qt::AlignRight
                                                                                : Qt::AlignLeft));
}

// The cells: Ctrl+C, Ctrl+V and Delete work as in a spreadsheet, blocks
// of cells going to and from one as tabbed lines.
class Cells : public QTableWidget {
public:
  using QTableWidget::QTableWidget;

  // The table's usual letters' height, mm: what a cell without its own has.
  double usual = 3.5;

  QString text(int row, int column) const {
    const QTableWidgetItem* cell = item(row, column);
    return cell == nullptr ? QString() : cell->text();
  }
  void put(int row, int column, const QString& value) {
    if (item(row, column) == nullptr) {
      setItem(row, column, new QTableWidgetItem);
      showLook(item(row, column), font(), usual);
    }
    item(row, column)->setText(value);
  }
  QVariantMap look(int row, int column) const {
    const QTableWidgetItem* cell = item(row, column);
    return cell == nullptr ? QVariantMap() : cell->data(kLook).toMap();
  }
  void putLook(int row, int column, const QVariantMap& look) {
    item(row, column)->setData(kLook, look);
    showLook(item(row, column), font(), usual);
    const double height = look.value(QStringLiteral("height")).toDouble();
    if (height > 3.5) {
      setRowHeight(row, std::max(rowHeight(row), static_cast<int>(height * 9.0)));
    }
  }
  // One property of the chosen cells set; an empty value takes it away.
  void setLook(const QString& key, const QVariant& value) {
    for (QTableWidgetItem* cell : selectedItems()) {
      QVariantMap now = cell->data(kLook).toMap();
      if (!value.isValid()) {
        now.remove(key);
      } else {
        now.insert(key, value);
      }
      putLook(cell->row(), cell->column(), now);
    }
  }
  // A new empty row above `row`, remembered as new.
  void addRow(int row, int source = -1) {
    insertRow(row);
    auto* mark = new QTableWidgetItem;
    mark->setData(Qt::UserRole, source);
    setVerticalHeaderItem(row, mark);
    mark->setText(QStringLiteral(" "));
    for (int column = 0; column < columnCount(); ++column) {
      put(row, column, QString());
    }
  }
  // The row of the table it was, -1 for a new one.
  int source(int row) const { return verticalHeaderItem(row)->data(Qt::UserRole).toInt(); }
  // A new empty column left of `column`; its source as a row's.
  void addColumn(int column, int source = -1) {
    insertColumn(column);
    auto* mark = new QTableWidgetItem;
    mark->setData(Qt::UserRole, source);
    setHorizontalHeaderItem(column, mark);
    for (int row = 0; row < rowCount(); ++row) {
      put(row, column, QString());
    }
  }
  int sourceColumn(int column) const { return horizontalHeaderItem(column)->data(Qt::UserRole).toInt(); }
  // A free table's columns named as a spreadsheet's: A, B, ... AA.
  void letterColumns() {
    for (int column = 0; column < columnCount(); ++column) {
      QString name;
      for (int n = column + 1; n > 0; n = (n - 1) / 26) {
        name.prepend(QChar(u'A' + (n - 1) % 26));
      }
      horizontalHeaderItem(column)->setText(name);
    }
  }

protected:
  void keyPressEvent(QKeyEvent* event) override {
    const QList<QTableWidgetSelectionRange> picked = selectedRanges();
    if (event->matches(QKeySequence::Copy) && !picked.isEmpty()) {
      const QTableWidgetSelectionRange& range = picked.first();
      QStringList lines;
      for (int row = range.topRow(); row <= range.bottomRow(); ++row) {
        QStringList fields;
        for (int column = range.leftColumn(); column <= range.rightColumn(); ++column) {
          fields << text(row, column);
        }
        lines << fields.join(QLatin1Char('\t'));
      }
      QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    } else if (event->matches(QKeySequence::Paste)) {
      QString pasted = QApplication::clipboard()->text();
      pasted.remove(QLatin1Char('\r'));
      if (pasted.endsWith(QLatin1Char('\n'))) {
        pasted.chop(1);
      }
      const QStringList lines = pasted.split(QLatin1Char('\n'));
      const int top = std::max(0, currentRow());
      const int left = std::max(0, currentColumn());
      for (int i = 0; i < lines.size(); ++i) {
        if (top + i >= rowCount()) {
          addRow(rowCount());
        }
        const QStringList fields = lines.at(i).split(QLatin1Char('\t'));
        for (int j = 0; j < fields.size() && left + j < columnCount(); ++j) {
          put(top + i, left + j, fields.at(j));
        }
      }
    } else if (event->key() == Qt::Key_Delete) {
      for (QTableWidgetItem* cell : selectedItems()) {
        cell->setText(QString());
      }
    } else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
      // Enter goes on to the cell below, and does not close the window.
      setCurrentCell(std::min(rowCount() - 1, currentRow() + 1), currentColumn());
    } else {
      QTableWidget::keyPressEvent(event);
    }
  }
};

// A button of the colours: the basic ones, any other and none.
QToolButton* colourButton(const QString& name, const QString& key, Cells* cells) {
  auto* button = new QToolButton;
  button->setText(name);
  button->setFocusPolicy(Qt::NoFocus);
  button->setPopupMode(QToolButton::InstantPopup);
  auto* menu = new QMenu(button);
  const auto square = [](const QColor& colour) {
    QPixmap pixmap(14, 14);
    pixmap.fill(colour);
    return QIcon(pixmap);
  };
  const QList<std::pair<QString, const char*>> basic{
      {Text::tr("Black"), "#000000"},  {Text::tr("White"), "#ffffff"},   {Text::tr("Red"), "#ff0000"},
      {Text::tr("Green"), "#00ff00"},  {Text::tr("Blue"), "#0000ff"},    {Text::tr("Yellow"), "#ffff00"},
      {Text::tr("Cyan"), "#00ffff"},   {Text::tr("Magenta"), "#ff00ff"}, {Text::tr("Orange"), "#ff8000"},
      {Text::tr("Gray"), "#c0c0c0"}};
  for (const auto& [label, code] : basic) {
    const QString colour = QString::fromLatin1(code);
    menu->addAction(square(QColor(colour)), label, cells, [cells, key, colour] { cells->setLook(key, colour); });
  }
  menu->addSeparator();
  menu->addAction(Text::tr("Other…"), cells, [cells, key] {
    const QColor colour = QColorDialog::getColor(Qt::black, cells->window());
    if (colour.isValid()) {
      cells->setLook(key, colour.name());
    }
  });
  menu->addAction(Text::tr("None"), cells, [cells, key] { cells->setLook(key, QVariant()); });
  button->setMenu(menu);
  return button;
}

// The row of the letters' font, size, style, alignment, colours and signs,
// as the Text window has it, all of them for the chosen cells.
QHBoxLayout* lookBar(Cells* cells) {
  // The fonts beside the program, which the sheet shows in too.
  const QDir files(QCoreApplication::applicationDirPath() + QStringLiteral("/fonts"));
  for (const QString& file : files.entryList({QStringLiteral("*.ttf")}, QDir::Files)) {
    QFontDatabase::addApplicationFont(files.filePath(file));
  }
  auto* bar = new QHBoxLayout;
  auto* font = new QComboBox;
  font->setFocusPolicy(Qt::NoFocus);
  for (const TextFontDef& def : kTextFonts) {
    font->addItem(QObject::tr(def.label), QString::fromLatin1(def.id));
  }
  QObject::connect(font, qOverload<int>(&QComboBox::activated), cells, [cells, font](int i) {
    const QString family = font->itemData(i).toString();
    cells->setLook(QStringLiteral("font"), family == QStringLiteral("sans") ? QVariant() : QVariant(family));
  });
  auto* size = new QDoubleSpinBox;
  size->setRange(0.5, 50.0);
  size->setSingleStep(0.5);
  size->setDecimals(1);
  size->setSuffix(QStringLiteral(" mm"));
  size->setValue(cells->usual);
  size->setKeyboardTracking(false);
  QObject::connect(size, qOverload<double>(&QDoubleSpinBox::valueChanged), cells, [cells](double value) {
    cells->setLook(QStringLiteral("height"), std::abs(value - cells->usual) > 1e-6 ? QVariant(value) : QVariant());
  });
  bar->addWidget(font);
  bar->addWidget(size);
  const auto button = [bar](const QString& text, const QString& tip) {
    auto* made = new QToolButton;
    made->setText(text);
    made->setToolTip(tip);
    made->setAutoRaise(true);
    made->setMinimumWidth(28);
    made->setFocusPolicy(Qt::NoFocus);
    bar->addWidget(made);
    return made;
  };
  QList<std::pair<QToolButton*, QString>> styles;
  const auto style = [&](const QString& text, const QString& tip, const QString& key) {
    QToolButton* made = button(text, tip);
    made->setCheckable(true);
    QFont face = made->font();
    face.setBold(key == QStringLiteral("bold"));
    face.setItalic(key == QStringLiteral("italic"));
    face.setUnderline(key == QStringLiteral("underline"));
    made->setFont(face);
    // On for all the chosen cells, or off for all.
    QObject::connect(made, &QToolButton::clicked, cells,
                     [cells, key](bool on) { cells->setLook(key, on ? QVariant(true) : QVariant()); });
    styles.append({made, key});
  };
  style(QStringLiteral("B"), Text::tr("Bold"), QStringLiteral("bold"));
  style(QStringLiteral("I"), Text::tr("Italic"), QStringLiteral("italic"));
  style(QStringLiteral("U"), Text::tr("Underline"), QStringLiteral("underline"));
  QToolButton* letters = colourButton(QStringLiteral("A"), QStringLiteral("color"), cells);
  letters->setToolTip(Text::tr("Text Colour"));
  letters->setAutoRaise(true);
  bar->addWidget(letters);
  QList<std::pair<QToolButton*, QString>> aligns;
  const auto align = [&](int kind, const QString& tip, const char* value) {
    QToolButton* made = button(QString(), tip);
    made->setCheckable(true);
    made->setIcon(textAlignIcon(kind, cells->palette().buttonText().color()));
    const QString code = QString::fromLatin1(value);
    QObject::connect(made, &QToolButton::clicked, cells,
                     [cells, code] { cells->setLook(QStringLiteral("align"), code); });
    aligns.append({made, code});
  };
  align(0, Text::tr("Left"), "left");
  align(1, Text::tr("Center"), "center");
  align(2, Text::tr("Right"), "right");
  QToolButton* signs = button(QStringLiteral("Ø ±"), Text::tr("Insert a sign"));
  signs->setPopupMode(QToolButton::InstantPopup);
  auto* signMenu = new QMenu(signs);
  signs->setMenu(signMenu);
  // Into the cell being written, or at the end of the current one.
  fillSignMenu(signMenu, cells, [cells](const QString& sign) {
    if (auto* editor = cells->findChild<QLineEdit*>(); editor != nullptr && editor->isVisible()) {
      editor->insert(sign);
    } else if (QTableWidgetItem* cell = cells->currentItem()) {
      cell->setText(cell->text() + sign);
    }
  });
  QToolButton* fill = colourButton(Text::tr("Cell Colour"), QStringLiteral("fill"), cells);
  bar->addWidget(fill);
  bar->addStretch();
  // What the bar shows follows the current cell.
  const auto show = [cells, font, size, styles, aligns, letters] {
    const QVariantMap look = cells->look(cells->currentRow(), cells->currentColumn());
    const QString family = look.value(QStringLiteral("font")).toString();
    font->setCurrentIndex(std::max(0, font->findData(family.isEmpty() ? QStringLiteral("sans") : family)));
    const QSignalBlocker quiet(size);
    const double height = look.value(QStringLiteral("height")).toDouble();
    size->setValue(height > 0.0 ? height : cells->usual);
    for (const auto& [made, key] : styles) {
      made->setChecked(look.value(key).toBool());
    }
    const QString at = look.value(QStringLiteral("align")).toString();
    for (const auto& [made, code] : aligns) {
      made->setChecked(code == (at.isEmpty() ? QStringLiteral("left") : at));
    }
    const QString color = look.value(QStringLiteral("color")).toString();
    letters->setStyleSheet(QStringLiteral("QToolButton { color: %1; font-weight: bold; }")
                               .arg(color.isEmpty() ? QStringLiteral("#000000") : color));
  };
  QObject::connect(cells, &QTableWidget::currentCellChanged, font, show);
  QObject::connect(cells, &QTableWidget::itemChanged, font, show);
  return bar;
}

QJsonObject change(const QString& drawing, int id, const QString& key, const QJsonValue& value) {
  return {{QStringLiteral("cmd"), QStringLiteral("edit_drawing_annotation")},
          {QStringLiteral("drawing"), drawing},
          {QStringLiteral("annotation"), id},
          {key, value}};
}

} // namespace

int partsTableOn(const QJsonObject& sheet) {
  // Its bottom row holds the shop's headers.
  const QList<Column> shop = columns();
  for (const QJsonValue& value : sheet.value(QStringLiteral("annotations")).toArray()) {
    const QJsonObject note = value.toObject();
    const QJsonObject table = note.value(QStringLiteral("custom")).toObject();
    const QJsonArray cells =
        table.value(QStringLiteral("rows")).toArray().last().toObject().value(QStringLiteral("cells")).toArray();
    if (cells.size() >= shop.size() && cells.first().toObject().value(QStringLiteral("text")).toString() == shop.first().header &&
        cells.last().toObject().value(QStringLiteral("text")).toString() == shop.last().header) {
      return note.value(QStringLiteral("id")).toInt();
    }
  }
  return 0;
}

int insertPartsTable(DocumentHost& host, const QString& drawing, int index, const QJsonObject& sheet,
                     QString* error) {
  const QList<Column> shop = columns();
  QJsonArray widths;
  double total = 0.0;
  for (const Column& column : shop) {
    widths.append(QJsonObject{{QStringLiteral("width"), column.width},
                              {QStringLiteral("align"), QString::fromLatin1(column.align)}});
    total += column.width;
  }
  QJsonArray rows;
  const auto row = [&rows](double height, const QStringList& texts) {
    QJsonArray cells;
    for (const QString& text : texts) {
      cells.append(text.isEmpty() ? QJsonObject() : QJsonObject{{QStringLiteral("text"), text}});
    }
    rows.append(QJsonObject{{QStringLiteral("height"), height}, {QStringLiteral("cells"), cells}});
  };
  for (int item = kEmptyRows; item >= 1; --item) {
    row(kRowHeight, {QString(), QString(), QString(), QString(), QString(), QString::number(item)});
  }
  QStringList headers;
  for (const Column& column : shop) {
    headers << headerIn(column);
  }
  row(kHeaderHeight, headers);
  QJsonObject header = rows.last().toObject();
  QJsonArray cells = header.value(QStringLiteral("cells")).toArray();
  for (int i = 0; i < cells.size(); ++i) {
    QJsonObject cell = cells.at(i).toObject();
    cell.insert(QStringLiteral("height"), kHeaderText);
    cells.replace(i, cell);
  }
  header.insert(QStringLiteral("cells"), cells);
  rows.replace(rows.size() - 1, header);

  // On the title block, right edges together; a sheet without one, at the
  // lower right of the sheet inside 10 mm.
  double right = sheet.value(QStringLiteral("width")).toDouble() - 10.0;
  double bottom = 10.0;
  const QJsonArray box = sheet.value(QStringLiteral("title_box")).toArray();
  if (box.size() == 2) {
    right = std::max(box.at(0).toArray().at(0).toDouble(), box.at(1).toArray().at(0).toDouble());
    bottom = std::max(box.at(0).toArray().at(1).toDouble(), box.at(1).toArray().at(1).toDouble());
  }
  const double height = kEmptyRows * kRowHeight + kHeaderHeight;
  const QJsonObject command{
      {QStringLiteral("cmd"), QStringLiteral("add_drawing_annotation")},
      {QStringLiteral("drawing"), drawing},
      {QStringLiteral("sheet"), index},
      {QStringLiteral("type"), QStringLiteral("custom_table")},
      {QStringLiteral("at"), QJsonArray{right - total, bottom + height}},
      {QStringLiteral("custom_table"),
       QJsonObject{{QStringLiteral("columns"), widths}, {QStringLiteral("rows"), rows}}}};
  QJsonObject result;
  if (!host.runModelCommand(command, &result)) {
    *error = host.lastError();
    return 0;
  }
  return result.value(QStringLiteral("annotation")).toInt();
}

bool askTableSize(QWidget* parent, int* across, int* down) {
  QDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("tableSizeDialog"));
  dialog.setWindowTitle(Text::tr("Table"));
  auto* form = new QFormLayout(&dialog);
  const auto spin = [](int value, int most) {
    auto* box = new QSpinBox;
    box->setRange(1, most);
    box->setValue(value);
    return box;
  };
  auto* columnsBox = spin(3, 30);
  auto* rowsBox = spin(4, 100);
  form->addRow(Text::tr("Columns"), columnsBox);
  form->addRow(Text::tr("Rows"), rowsBox);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  form->addRow(buttons);
  if (dialog.exec() != QDialog::Accepted) {
    return false;
  }
  *across = columnsBox->value();
  *down = rowsBox->value();
  return true;
}

bool editTableCells(QWidget* parent, DocumentHost& host, const QString& drawing, const QJsonObject& note,
                    double usualHeight, QString* error) {
  const QJsonObject custom = note.value(QStringLiteral("custom")).toObject();
  const QJsonArray widths = custom.value(QStringLiteral("columns")).toArray();
  const QJsonArray rows = custom.value(QStringLiteral("rows")).toArray();
  if (widths.isEmpty() || rows.isEmpty()) {
    return true;
  }
  const int id = note.value(QStringLiteral("id")).toInt();
  const auto was = [&rows](int row, int column) {
    return rows.at(row).toObject().value(QStringLiteral("cells")).toArray().at(column).toObject();
  };
  const auto written = [&was](int row, int column) {
    return was(row, column).value(QStringLiteral("text")).toString();
  };
  // A parts list is known by its header at the bottom, which names the
  // window's columns; any other table is edited whole.
  const int last = static_cast<int>(rows.size()) - 1;
  const QList<Column> shop = columns();
  const bool list = widths.size() == shop.size() &&
                    (written(last, 0) == shop.first().header || written(last, 0) == QStringLiteral("Qty")) &&
                    (written(last, 5) == shop.last().header || written(last, 5) == QStringLiteral("Item"));
  const int body = static_cast<int>(rows.size()) - (list ? 1 : 0);

  QDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("tableCellsDialog"));
  dialog.setWindowTitle(list ? Text::tr("Parts List") : Text::tr("Table"));
  auto* layout = new QVBoxLayout(&dialog);
  auto* cells = new Cells(0, 0, &dialog);
  const double own = note.value(QStringLiteral("height")).toDouble();
  cells->usual = own > 0.0 ? own : usualHeight > 0.0 ? usualHeight : 3.5;
  int across = 60;
  for (int column = 0; column < widths.size(); ++column) {
    cells->addColumn(column, column);
    const int pixels = static_cast<int>(widths.at(column).toObject().value(QStringLiteral("width")).toDouble() * 5.0);
    cells->setColumnWidth(column, pixels);
    across += pixels;
    if (list) {
      cells->horizontalHeaderItem(column)->setText(written(last, column));
    }
  }
  if (!list) {
    cells->letterColumns();
  }
  for (int row = 0; row < body; ++row) {
    cells->addRow(row, row);
    for (int column = 0; column < widths.size(); ++column) {
      cells->put(row, column, written(row, column));
      cells->putLook(row, column, lookOf(was(row, column)));
    }
  }
  layout->addLayout(lookBar(cells));
  layout->addWidget(cells);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  auto* add = buttons->addButton(Text::tr("Add Row"), QDialogButtonBox::ActionRole);
  auto* remove = buttons->addButton(Text::tr("Delete Rows"), QDialogButtonBox::ActionRole);
  // A parts list keeps the shop's columns.
  if (!list) {
    auto* addColumn = buttons->addButton(Text::tr("Add Column"), QDialogButtonBox::ActionRole);
    auto* removeColumn = buttons->addButton(Text::tr("Delete Columns"), QDialogButtonBox::ActionRole);
    QObject::connect(addColumn, &QPushButton::clicked, &dialog, [cells] {
      const int at = cells->currentColumn() + 1;
      cells->addColumn(at);
      cells->setColumnWidth(at, static_cast<int>(kFreeColumnWidth * 5.0));
      cells->letterColumns();
      cells->setCurrentCell(std::max(0, cells->currentRow()), at);
    });
    QObject::connect(removeColumn, &QPushButton::clicked, &dialog, [cells] {
      QList<int> picked;
      for (const QTableWidgetSelectionRange& range : cells->selectedRanges()) {
        for (int column = range.leftColumn(); column <= range.rightColumn(); ++column) {
          if (!picked.contains(column)) {
            picked << column;
          }
        }
      }
      std::sort(picked.begin(), picked.end(), std::greater<int>());
      // A table keeps one column at least.
      for (const int column : std::as_const(picked)) {
        if (cells->columnCount() > 1) {
          cells->removeColumn(column);
        }
      }
      cells->letterColumns();
    });
  }
  for (QAbstractButton* button : buttons->buttons()) {
    qobject_cast<QPushButton*>(button)->setAutoDefault(false);
  }
  QObject::connect(add, &QPushButton::clicked, &dialog, [cells, list] {
    // A parts list grows upward: above the current row, at the top with
    // the next item number. A free table grows downward.
    const int at = list ? std::max(0, cells->currentRow()) : cells->currentRow() + 1;
    const int item = cells->columnCount() - 1;
    int next = 1;
    for (int row = 0; list && row < cells->rowCount(); ++row) {
      next = std::max(next, cells->text(row, item).toInt() + 1);
    }
    cells->addRow(at);
    if (list && at == 0) {
      cells->put(0, item, QString::number(next));
    }
    cells->setCurrentCell(at, std::max(0, cells->currentColumn()));
  });
  QObject::connect(remove, &QPushButton::clicked, &dialog, [cells, list] {
    QList<int> picked;
    for (const QTableWidgetSelectionRange& range : cells->selectedRanges()) {
      for (int row = range.topRow(); row <= range.bottomRow(); ++row) {
        if (!picked.contains(row)) {
          picked << row;
        }
      }
    }
    std::sort(picked.begin(), picked.end(), std::greater<int>());
    for (const int row : std::as_const(picked)) {
      // A free table keeps one row at least; a parts list has its header.
      if (list || cells->rowCount() > 1) {
        cells->removeRow(row);
      }
    }
  });
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);
  dialog.resize(std::min(across, 1300), 460);
  cells->setCurrentCell(list ? std::max(0, cells->rowCount() - 1) : 0, 0);
  cells->setFocus();
  if (dialog.exec() != QDialog::Accepted) {
    return true;
  }

  QJsonArray commands;
  const auto rowsChange = [&](const QJsonObject& edit) {
    commands.append(change(drawing, id, QStringLiteral("custom_table_edit"), edit));
  };
  QList<bool> kept(body, false);
  for (int row = 0; row < cells->rowCount(); ++row) {
    if (cells->source(row) >= 0) {
      kept[cells->source(row)] = true;
    }
  }
  // The columns first: gone from the last, then the new ones in place.
  QList<bool> keptColumns(widths.size(), false);
  for (int column = 0; column < cells->columnCount(); ++column) {
    if (cells->sourceColumn(column) >= 0) {
      keptColumns[cells->sourceColumn(column)] = true;
    }
  }
  for (int column = static_cast<int>(widths.size()) - 1; column >= 0; --column) {
    if (!keptColumns.at(column)) {
      rowsChange({{QStringLiteral("remove_column"), column}});
    }
  }
  for (int column = 0; column < cells->columnCount(); ++column) {
    if (cells->sourceColumn(column) < 0) {
      rowsChange({{QStringLiteral("insert_column"), column}});
      rowsChange({{QStringLiteral("columns"), QJsonArray{QJsonObject{{QStringLiteral("index"), column},
                                                                     {QStringLiteral("width"), kFreeColumnWidth}}}}});
    }
  }
  // Rows gone, from the last; then the new ones where they stand.
  double grown = 0.0;
  for (int row = body - 1; row >= 0; --row) {
    if (!kept.at(row)) {
      rowsChange({{QStringLiteral("remove_row"), row}});
      grown -= rows.at(row).toObject().value(QStringLiteral("height")).toDouble();
    }
  }
  QJsonArray texts;
  QJsonArray heights;
  for (int row = 0; row < cells->rowCount(); ++row) {
    const int source = cells->source(row);
    if (source < 0) {
      rowsChange({{QStringLiteral("insert_row"), row}});
      rowsChange({{QStringLiteral("rows"), QJsonArray{QJsonObject{{QStringLiteral("index"), row},
                                                                  {QStringLiteral("height"), kRowHeight}}}}});
      grown += kRowHeight;
    }
    for (int column = 0; column < cells->columnCount(); ++column) {
      const QString now = cells->text(row, column);
      const int from = cells->sourceColumn(column);
      const bool fresh = source < 0 || from < 0;
      QJsonObject cell;
      if (now != (fresh ? QString() : written(source, from))) {
        cell.insert(QStringLiteral("text"), now);
      }
      const QVariantMap look = cells->look(row, column);
      const QVariantMap before = fresh ? QVariantMap() : lookOf(was(source, from));
      const auto differs = [&](const char* key) {
        return look.value(QLatin1String(key)) != before.value(QLatin1String(key));
      };
      if (differs("font")) {
        const QString family = look.value(QStringLiteral("font")).toString();
        cell.insert(QStringLiteral("font"), family.isEmpty() ? QStringLiteral("sans") : family);
      }
      if (differs("height")) {
        cell.insert(QStringLiteral("height"), look.value(QStringLiteral("height")).toDouble());
      }
      for (const char* key : {"color", "fill"}) {
        if (differs(key)) {
          cell.insert(QLatin1String(key), look.value(QLatin1String(key)).toString());
        }
      }
      if (differs("align") && look.contains(QStringLiteral("align"))) {
        cell.insert(QStringLiteral("align"), look.value(QStringLiteral("align")).toString());
      }
      if (differs("bold") || differs("italic") || differs("underline")) {
        QJsonObject style;
        for (const char* key : {"bold", "italic", "underline"}) {
          if (look.value(QLatin1String(key)).toBool()) {
            style.insert(QLatin1String(key), true);
          }
        }
        cell.insert(QStringLiteral("style"), style.isEmpty() ? QJsonValue() : QJsonValue(style));
      }
      if (!cell.isEmpty()) {
        cell.insert(QStringLiteral("row"), row);
        cell.insert(QStringLiteral("column"), column);
        texts.append(cell);
      }
    }
    // Letters made larger get a row they fit in.
    double tallest = 0.0;
    bool larger = false;
    for (int column = 0; column < cells->columnCount(); ++column) {
      const double height = cells->look(row, column).value(QStringLiteral("height")).toDouble();
      const int from = cells->sourceColumn(column);
      const double before =
          source < 0 || from < 0 ? 0.0 : was(source, from).value(QStringLiteral("height")).toDouble();
      tallest = std::max(tallest, height);
      larger = larger || height != before;
    }
    const double old = source < 0 ? kRowHeight : rows.at(source).toObject().value(QStringLiteral("height")).toDouble();
    if (larger && tallest * 1.8 > old) {
      heights.append(QJsonObject{{QStringLiteral("index"), row}, {QStringLiteral("height"), tallest * 1.8}});
      grown += tallest * 1.8 - old;
    }
  }
  if (!heights.isEmpty()) {
    rowsChange({{QStringLiteral("rows"), heights}});
  }
  if (!texts.isEmpty()) {
    rowsChange({{QStringLiteral("cells"), texts}});
  }
  // The bottom stays where it is: the table grows upward.
  const QJsonArray top = note.value(QStringLiteral("grid")).toObject().value(QStringLiteral("x")).toArray();
  const QJsonValue upper = note.value(QStringLiteral("grid")).toObject().value(QStringLiteral("top"));
  if (list && grown != 0.0 && !top.isEmpty() && upper.isDouble()) {
    commands.append(change(drawing, id, QStringLiteral("at"),
                           QJsonArray{top.at(0).toDouble(), upper.toDouble() + grown}));
  }
  if (commands.isEmpty() ||
      host.runModelCommands(commands, list ? Text::tr("Parts List") : Text::tr("Table"))) {
    return true;
  }
  *error = host.lastError();
  return false;
}

} // namespace mitcad::drawings
