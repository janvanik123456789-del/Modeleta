// SPDX-License-Identifier: MIT
#include "NgCommandSearch.hpp"

#include "NgCommandIndex.hpp"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace cadcat {

namespace {

class SearchWindow : public QDialog {
public:
    explicit SearchWindow(QMainWindow *window) : QDialog(window, Qt::Popup), index_(window) {
        setAttribute(Qt::WA_DeleteOnClose);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);
        edit_ = new QLineEdit;
        edit_->setPlaceholderText(QCoreApplication::translate("cadcat", "Type the name of a command"));
        edit_->setClearButtonEnabled(true);
        edit_->installEventFilter(this);
        layout->addWidget(edit_);
        list_ = new QTreeWidget;
        list_->setHeaderHidden(true);
        list_->setRootIsDecorated(false);
        list_->setColumnCount(3);
        list_->setUniformRowHeights(true);
        list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        list_->setFocusPolicy(Qt::NoFocus);
        list_->header()->setStretchLastSection(false);
        list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        layout->addWidget(list_, 1);
        tip_ = new QLabel;
        tip_->setWordWrap(true);
        tip_->setMinimumHeight(tip_->fontMetrics().height() * 2 + 4);
        tip_->setStyleSheet(QStringLiteral("color: palette(mid);"));
        layout->addWidget(tip_);
        resize(520, 380);

        connect(edit_, &QLineEdit::textChanged, this, [this] { refill(); });
        connect(list_, &QTreeWidget::itemDoubleClicked, this, [this] { run_current(); });
        connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
            tip_->setText(item != nullptr ? item->data(0, Qt::UserRole + 1).toString() : QString());
        });
        refill();
        // Over the upper middle of the main window.
        const QRect frame = window->geometry();
        move(frame.center().x() - width() / 2, frame.top() + 60);
        edit_->setFocus();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == edit_ && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            switch (key->key()) {
            case Qt::Key_Down:
            case Qt::Key_Up:
            case Qt::Key_PageDown:
            case Qt::Key_PageUp:
                QApplication::sendEvent(list_, key);
                return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:
                run_current();
                return true;
            default:
                break;
            }
        }
        return QDialog::eventFilter(watched, event);
    }

private:
    void refill() {
        list_->clear();
        for (const NgCommandEntry *entry : index_.find(edit_->text())) {
            auto *item = new QTreeWidgetItem(list_);
            item->setIcon(0, entry->action->icon());
            item->setText(0, entry->name);
            item->setText(1, entry->bar);
            item->setText(2, entry->action->shortcut().toString(QKeySequence::NativeText));
            item->setData(0, Qt::UserRole, entry->id);
            item->setData(0, Qt::UserRole + 1, entry->tip);
            if (!entry->action->isEnabled()) {
                item->setFlags(item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
            }
        }
        for (int i = 0; i < list_->topLevelItemCount(); ++i) {   // the first one that can run is the current one
            if (list_->topLevelItem(i)->flags() & Qt::ItemIsEnabled) {
                list_->setCurrentItem(list_->topLevelItem(i));
                break;
            }
        }
    }

    void run_current() {
        QTreeWidgetItem *item = list_->currentItem();
        if (item == nullptr || !(item->flags() & Qt::ItemIsEnabled)) {
            return;
        }
        const NgCommandEntry *entry = index_.by_id(item->data(0, Qt::UserRole).toString());
        if (entry == nullptr) {
            return;
        }
        QAction *action = entry->action;
        NgCommandIndex::remember(entry->id);   // the commands run last come first among equal fits
        close();
        QTimer::singleShot(0, action, [action] {   // once the search window is gone, so the command's form gets the focus
            if (action->isEnabled()) {
                action->trigger();
            }
        });
    }

    NgCommandIndex index_;
    QLineEdit *edit_ = nullptr;
    QTreeWidget *list_ = nullptr;
    QLabel *tip_ = nullptr;
};

} // namespace

void ng_open_command_search(QMainWindow *window) {
    if (window == nullptr) {
        return;
    }
    auto *search = new SearchWindow(window);
    search->show();
    search->raise();
    search->activateWindow();
}

} // namespace cadcat
