// SPDX-License-Identifier: MIT
#include "NgRibbon.hpp"

#include "NgCommands.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QMainWindow>
#include <QMenu>
#include <QScrollArea>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWidgetAction>

namespace cadcat {

namespace {

constexpr const char *kTookRoom = "ng_ribbon_took_room";

bool is_retired(const QToolBar *bar) {   // a bar the program keeps out of sight for good (maximum size 0)
    return bar->maximumWidth() == 0 && bar->maximumHeight() == 0 && !bar->property(kTookRoom).toBool();
}

} // namespace

NgRibbon::NgRibbon(QMainWindow *window) : QObject(window), window_(window) {
    window_->installEventFilter(this);   // a toolbar made later (the sketcher's) is heard here
}

void NgRibbon::apply() {
    const bool want = QSettings().value(QStringLiteral("look/layout"), QStringLiteral("bars")).toString() == QLatin1String("ribbon");
    ng_apply_command_look(window_);
    if (want == on_) {
        if (on_) {
            signature_.clear();   // the names may have changed
            rebuild();
        }
        return;
    }
    on_ = want;
    if (on_) {
        rebuild();
        take_room(true);
        bar_->show();
    } else {
        take_room(false);
        if (bar_ != nullptr) {
            bar_->hide();
        }
    }
}

void NgRibbon::take_room(bool take) {
    const QList<QToolBar *> bars = window_->findChildren<QToolBar *>(QString(), Qt::FindDirectChildrenOnly);
    for (QToolBar *bar : bars) {
        if (bar == bar_) {
            continue;
        }
        if (take) {
            if (is_retired(bar)) {
                continue;
            }
            bar->setProperty(kTookRoom, true);
            bar->setMaximumSize(0, 0);
        } else if (bar->property(kTookRoom).toBool()) {
            bar->setProperty(kTookRoom, false);
            bar->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        }
    }
}

bool NgRibbon::eventFilter(QObject *watched, QEvent *event) {
    if (watched == window_ && event->type() == QEvent::ChildAdded) {
        schedule();   // the child is not finished yet: look at it a moment later
    } else if (event->type() == QEvent::Show || event->type() == QEvent::Hide) {
        if (on_ && qobject_cast<QToolBar *>(watched) != nullptr) {
            QTimer::singleShot(0, this, [this] { refresh_tabs(); });
        }
    }
    return false;
}

void NgRibbon::schedule() {
    if (scheduled_) {
        return;
    }
    scheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        scheduled_ = false;
        ng_apply_command_look(window_);
        if (on_) {
            rebuild();
            take_room(true);
        }
    });
}

void NgRibbon::rebuild() {
    // Which bars and how many buttons: nothing is rebuilt while it is the same.
    QString signature;
    std::vector<QToolBar *> bars;
    const QList<QToolBar *> all = window_->findChildren<QToolBar *>(QString(), Qt::FindDirectChildrenOnly);
    for (QToolBar *bar : all) {
        if (bar == bar_ || bar->objectName() == QLatin1String("RibbonBar") || (is_retired(bar))) {
            continue;
        }
        int buttons = 0;
        for (QAction *action : bar->actions()) {
            buttons += action->isSeparator() ? 0 : 1;
        }
        if (buttons == 0) {
            continue;
        }
        bars.push_back(bar);
        signature += QStringLiteral("%1:%2;").arg(reinterpret_cast<quintptr>(bar)).arg(buttons);
        bar->installEventFilter(this);   // its Show and Hide move the tab
    }
    if (bar_ == nullptr) {
        bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Ribbon"), window_);
        bar_->setObjectName(QStringLiteral("RibbonBar"));
        bar_->setMovable(false);
        bar_->setFloatable(false);
        tabs_ = new QTabWidget;
        tabs_->setDocumentMode(true);
        tabs_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        bar_->addWidget(tabs_);
        window_->addToolBarBreak(Qt::TopToolBarArea);
        window_->addToolBar(Qt::TopToolBarArea, bar_);
        bar_->hide();
    }
    if (signature == signature_) {
        refresh_tabs();
        return;
    }
    signature_ = signature;
    const int current = tabs_->currentIndex();
    while (tabs_->count() > 0) {
        QWidget *page = tabs_->widget(0);
        tabs_->removeTab(0);
        delete page;
    }
    shown_ = bars;
    static constexpr int kRibbonIcon[3] = {24, 32, 40};   // small, medium, large: the same three steps as the bars
    const int icon_px = kRibbonIcon[qBound(0, QSettings().value(QStringLiteral("window/iconSize"), 1).toInt(), 2)];
    for (QToolBar *bar : bars) {
        auto *strip = new QWidget;
        auto *row = new QHBoxLayout(strip);
        row->setContentsMargins(6, 4, 6, 4);
        row->setSpacing(2);
        bool pending_line = false;
        bool any = false;
        for (QAction *action : bar->actions()) {
            if (action->isSeparator()) {
                pending_line = any;
                continue;
            }
            if (qobject_cast<QWidgetAction *>(action) != nullptr) {
                continue;
            }
            if (pending_line) {
                auto *line = new QFrame;
                line->setFrameShape(QFrame::VLine);
                line->setFrameShadow(QFrame::Sunken);
                row->addWidget(line);
                pending_line = false;
            }
            any = true;
            auto *button = new QToolButton;
            button->setDefaultAction(action);
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            button->setIconSize(QSize(icon_px, icon_px));   // follows View > Icon Size
            button->setAutoRaise(true);
            button->setMinimumWidth(56 * icon_px / 32);
            button->setMaximumWidth(84 * icon_px / 32);
            if (action->menu() != nullptr) {
                button->setPopupMode(QToolButton::MenuButtonPopup);
            }
            row->addWidget(button);
        }
        row->addStretch(1);
        auto *scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setFixedHeight(84);
        scroll->setWidget(strip);
        tabs_->addTab(scroll, bar->windowTitle());
    }
    if (current >= 0 && current < tabs_->count()) {
        tabs_->setCurrentIndex(current);
    }
    refresh_tabs();
}

void NgRibbon::refresh_tabs() {
    if (tabs_ == nullptr) {
        return;
    }
    int first = -1;
    for (int i = 0; i < tabs_->count() && i < int(shown_.size()); ++i) {
        const bool shown = shown_[i]->isVisibleTo(window_);
        tabs_->setTabVisible(i, shown);
        if (shown && first < 0) {
            first = i;
        }
    }
    if (first >= 0 && !tabs_->isTabVisible(tabs_->currentIndex())) {
        tabs_->setCurrentIndex(first);
    }
}

} // namespace cadcat
