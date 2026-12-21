#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options (docs/NASTAVENI.md): a list of pages on the left, the page on the right. Every page keeps
// its values in QSettings and applies them on OK; the shell then tells the views to read them again.

#include <QDialog>

#include <vector>

class QTreeWidget;
class QTreeWidgetItem;
class QStackedWidget;
class QLineEdit;

namespace cadcat {

class NgOptionsPage;

class NgOptionsDialog : public QDialog {
    Q_OBJECT
public:
    explicit NgOptionsDialog(QWidget *parent = nullptr);

private:
    // A heading that holds pages (Look); selecting it shows its first page.
    QTreeWidgetItem *add_group(const QString &title);
    void add_page(NgOptionsPage *page, bool live = true, QTreeWidgetItem *group = nullptr);
    void filter(const QString &text);
    void accept() override;

    QLineEdit *search_ = nullptr;
    bool skip_save_ = false;   // a look was loaded from a file: the pages are not saved over it
    QTreeWidget *list_ = nullptr;
    std::vector<QTreeWidgetItem *> page_items_;   // the entry of each page of the stack
    QStackedWidget *stack_ = nullptr;
};

} // namespace cadcat
