#pragma once

// SPDX-License-Identifier: MIT
//
// Every command's form opens at the lower right of the program's window, out of the way of the model. One filter on the
// application does it for all of them; message boxes and file dialogs stay where the system puts them.

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFileDialog>
#include <QMessageBox>
#include <QObject>
#include <QResizeEvent>
#include <QScreen>
#include <QWidget>

#include <algorithm>

namespace cadcat {

class NgDialogPlace : public QObject {
public:
    explicit NgDialogPlace(QWidget *shell) : QObject(shell), shell_(shell) { qApp->installEventFilter(this); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() != QEvent::Show && event->type() != QEvent::Resize) {
            return false;
        }
        QDialog *dialog = qobject_cast<QDialog *>(watched);
        if (dialog == nullptr || !dialog->isWindow() || qobject_cast<QMessageBox *>(dialog) != nullptr || qobject_cast<QFileDialog *>(dialog) != nullptr) {
            return false;
        }
        if (event->type() == QEvent::Show) {
            if (!event->spontaneous()) {   // not when a minimised window comes back: it stays where the person left it
                place(dialog);
            }
        } else if (dialog->isVisible()) {
            // A form that grows or shrinks (Show parameters >>) keeps its lower and right edges.
            const auto *resize = static_cast<QResizeEvent *>(event);
            if (resize->oldSize().isValid()) {
                dialog->move(std::max(screen_of(dialog).left(), dialog->x() + resize->oldSize().width() - resize->size().width()),
                             std::max(top_of(dialog), dialog->y() + resize->oldSize().height() - resize->size().height()));
            }
        }
        return false;
    }

private:
    static constexpr int kRight = 130;   // from the window's right edge: the toolbars on that side stay free
    static constexpr int kBottom = 90;   // above its lower edge: the bottom toolbar stays free

    QRect screen_of(const QDialog *dialog) const {
        const QScreen *screen = shell_->screen() != nullptr ? shell_->screen() : dialog->screen();
        return screen->availableGeometry();
    }
    int top_of(const QDialog *dialog) const { return screen_of(dialog).top(); }

    void place(QDialog *dialog) {
        const QRect screen = screen_of(dialog);
        const QPoint corner = shell_->mapToGlobal(QPoint(shell_->width(), shell_->height()));
        const int x = std::clamp(corner.x() - kRight - dialog->width(), screen.left(), std::max(screen.left(), screen.right() - dialog->width()));
        const int y = std::max(screen.top(), std::min(corner.y(), screen.bottom()) - dialog->height() - kBottom);
        dialog->move(x, y);
    }

    QWidget *shell_;
};

} // namespace cadcat
