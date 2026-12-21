#pragma once

// SPDX-License-Identifier: MIT
//
// The ribbon (Options > Look > Layout): one row of tabs over the main window, a tab for every toolbar, its buttons
// the same actions the toolbar holds, so a command is one thing whichever way it is shown. While the ribbon is on the
// toolbars are given no room (they stay what they are, and come back when it is turned off). A tab shows only while
// its toolbar would show: the Part Design tab with a part, the Constraints one with an assembly.

#include <QObject>
#include <QString>

#include <vector>

class QMainWindow;
class QTabWidget;
class QToolBar;

namespace cadcat {

class NgRibbon : public QObject {
    Q_OBJECT
public:
    explicit NgRibbon(QMainWindow *window);

    // Reads the choice (QSettings look/layout: "bars" or "ribbon") and the names the person gave, and shows it.
    void apply();
    bool on() const { return on_; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuild();
    void schedule();
    void refresh_tabs();
    void take_room(bool take);

    QMainWindow *window_ = nullptr;
    QToolBar *bar_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    std::vector<QToolBar *> shown_;   // the toolbar behind each tab
    QString signature_;
    bool on_ = false;
    bool scheduled_ = false;
};

} // namespace cadcat
