// SPDX-License-Identifier: MIT
#include "NgSaveManagement.hpp"
#include "NgDocument.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace cadcat {

namespace {
// The states, actions and access rights of the entries stay English inside; the table shows them translated.
// A document's state is a participle ("Open" is not the verb of a button), hence the "state" disambiguation.
QString shown_value(const QString &value) {
    if (value == QLatin1String("Open")) return QCoreApplication::translate("cadcat", "Open", "state");
    if (value == QLatin1String("Modified")) return QCoreApplication::translate("cadcat", "Modified", "state");
    if (value == QLatin1String("New")) return QCoreApplication::translate("cadcat", "New", "state");
    if (value == QLatin1String("Save")) return QCoreApplication::translate("cadcat", "Save");
    if (value == QLatin1String("Save as new")) return QCoreApplication::translate("cadcat", "Save as new");
    if (value == QLatin1String("Read Write")) return QCoreApplication::translate("cadcat", "Read Write");
    if (value == QLatin1String("Read Only")) return QCoreApplication::translate("cadcat", "Read Only");
    return value;
}
} // namespace

QString default_save_action(const NgSaveEntry &entry) {
    if (entry.state == QLatin1String("Modified") && entry.access != QLatin1String("Read Only")) {
        return QStringLiteral("Save");
    }
    if (entry.state == QLatin1String("New")) {
        return QStringLiteral("Save as new");
    }
    return QString();
}

int unsaved_left(const QVector<NgSaveEntry> &entries) {
    int left = 0;
    for (const NgSaveEntry &entry : entries) {
        if (entry.state != QLatin1String("Open") && entry.action.isEmpty()) {
            ++left;
        }
    }
    return left;
}

namespace {

// The parts of an assembly not saved yet take its folder and its action.
void follow_assemblies(QVector<NgSaveEntry> &entries) {
    for (NgSaveEntry &entry : entries) {
        if (entry.follows >= 0 && entry.follows < entries.size()) {
            entry.location = entries.at(entry.follows).location;
            entry.action = entries.at(entry.follows).action;
        }
    }
}

class Dialog : public QDialog {
public:
    Dialog(QWidget *parent, QVector<NgSaveEntry> &entries) : QDialog(parent), entries_(entries) {
        setWindowTitle(QCoreApplication::translate("cadcat", "Save Management"));
        resize(900, 380);

        table_ = new QTableWidget(entries_.size(), 5, this);
        table_->setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "State"), QCoreApplication::translate("cadcat", "Name"),
                                           QCoreApplication::translate("cadcat", "Location"), QCoreApplication::translate("cadcat", "Action"),
                                           QCoreApplication::translate("cadcat", "Access")});
        table_->verticalHeader()->hide();
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->horizontalHeader()->setStretchLastSection(false);
        table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);

        auto *save = new QPushButton(QCoreApplication::translate("cadcat", "Save"), this);
        auto *save_as = new QPushButton(QCoreApplication::translate("cadcat", "Save As..."), this);
        auto *propagate = new QPushButton(QCoreApplication::translate("cadcat", "Propagate directory"), this);
        auto *reset = new QPushButton(QCoreApplication::translate("cadcat", "Reset"), this);
        auto *side = new QVBoxLayout;
        for (QPushButton *button : {save, save_as, propagate, reset}) {
            side->addWidget(button);
        }
        side->addStretch();

        auto *top = new QHBoxLayout;
        top->addWidget(table_, 1);
        top->addLayout(side);

        left_ = new QLabel(this);
        buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        auto *bottom = new QHBoxLayout;
        bottom->addWidget(left_, 1);
        bottom->addWidget(buttons_);

        auto *layout = new QVBoxLayout(this);
        layout->addLayout(top, 1);
        layout->addLayout(bottom);

        connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(save, &QPushButton::clicked, this, [this] {
            for (const int row : selected_rows()) {
                if (entries_[row].state == QLatin1String("Modified")) {
                    entries_[row].action = QStringLiteral("Save");
                }
            }
            refresh();
        });
        connect(save_as, &QPushButton::clicked, this, [this] {
            for (const int row : selected_rows()) {
                if (entries_[row].follows >= 0) {
                    continue;   // it goes where its assembly goes
                }
                const QString start = with_new_suffix(QDir(entries_[row].location).filePath(entries_[row].name));
                const QString path = QFileDialog::getSaveFileName(
                    this, QCoreApplication::translate("cadcat", "Save As"), start,
                    entries_[row].kind == QLatin1String("product")
                        ? QCoreApplication::translate("cadcat", "Assembly (*.mlasm)")
                        : QCoreApplication::translate("cadcat", "Part (*.mlpart)"));
                if (path.isEmpty()) {
                    continue;
                }
                entries_[row].name = QFileInfo(path).fileName();
                entries_[row].location = QFileInfo(path).absolutePath();
                entries_[row].action = QStringLiteral("Save as new");
            }
            refresh();
        });
        connect(propagate, &QPushButton::clicked, this, [this] {
            const QString folder = QFileDialog::getExistingDirectory(this, QCoreApplication::translate("cadcat", "Propagate directory"));
            if (folder.isEmpty()) {
                return;
            }
            // Every row that is going to be written goes to that folder.
            for (NgSaveEntry &entry : entries_) {
                if (!entry.action.isEmpty() || entry.state != QLatin1String("Open")) {
                    entry.location = folder;
                    if (entry.action.isEmpty()) {
                        entry.action = default_save_action(entry);
                    }
                    if (entry.state == QLatin1String("Modified")) {
                        entry.action = QStringLiteral("Save as new");   // another folder: a new file
                    }
                }
            }
            refresh();
        });
        connect(reset, &QPushButton::clicked, this, [this] {
            for (const int row : selected_rows()) {
                entries_[row].action = default_save_action(entries_[row]);
            }
            refresh();
        });
        refresh();
    }

private:
    QVector<int> selected_rows() const {
        QVector<int> rows;
        for (const QModelIndex &index : table_->selectionModel()->selectedRows()) {
            rows.append(index.row());
        }
        return rows;
    }

    void refresh() {
        follow_assemblies(entries_);
        for (int row = 0; row < entries_.size(); ++row) {
            const NgSaveEntry &entry = entries_.at(row);
            const QString cells[5] = {shown_value(entry.state), entry.name, QDir::toNativeSeparators(entry.location),
                                      shown_value(entry.action), shown_value(entry.access)};
            for (int column = 0; column < 5; ++column) {
                auto *item = new QTableWidgetItem(cells[column]);
                if (entry.follows >= 0) {
                    item->setToolTip(QCoreApplication::translate("cadcat", "Saved together with %1").arg(entries_.at(entry.follows).name));
                }
                table_->setItem(row, column, item);
            }
        }
        table_->resizeColumnsToContents();
        table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        const int left = unsaved_left(entries_);
        left_->setText(QCoreApplication::translate("cadcat", "%1 Unsaved File(s) Left").arg(left));
        buttons_->button(QDialogButtonBox::Ok)->setEnabled(left == 0);
    }

    QVector<NgSaveEntry> &entries_;
    QTableWidget *table_ = nullptr;
    QLabel *left_ = nullptr;
    QDialogButtonBox *buttons_ = nullptr;
};

} // namespace

QPixmap render_save_management(QVector<NgSaveEntry> &entries) {
    for (NgSaveEntry &entry : entries) {
        if (entry.action.isEmpty()) {
            entry.action = default_save_action(entry);
        }
    }
    Dialog dialog(nullptr, entries);
    dialog.show();
    return dialog.grab();
}

bool run_save_management(QWidget *parent, QVector<NgSaveEntry> &entries) {
    for (NgSaveEntry &entry : entries) {
        if (entry.action.isEmpty()) {
            entry.action = default_save_action(entry);
        }
    }
    Dialog dialog(parent, entries);
    return dialog.exec() == QDialog::Accepted;
}

} // namespace cadcat
