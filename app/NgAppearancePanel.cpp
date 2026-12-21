// SPDX-License-Identifier: MIT

#include "NgAppearancePanel.hpp"

#include <QColorDialog>
#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

namespace cadcat {

namespace {

QString text(const char *source) { return QCoreApplication::translate("cadcat", source); }

QIcon chip(const QColor &color, int side = 18) {
    QPixmap pixmap(side, side);
    pixmap.fill(Qt::transparent);
    QPainter paint(&pixmap);
    paint.setRenderHint(QPainter::Antialiasing);
    paint.setPen(QColor(90, 90, 100));
    paint.setBrush(color.isValid() ? color : QColor(Qt::white));
    paint.drawRoundedRect(QRectF(0.5, 0.5, side - 1, side - 1), 3, 3);
    if (!color.isValid()) {
        paint.drawLine(QPointF(3, side - 3), QPointF(side - 3, 3));   // no colour of its own
    }
    return QIcon(pixmap);
}

QLabel *heading(const char *source, QWidget *parent) {
    auto *label = new QLabel(text(source), parent);
    label->setStyleSheet(QStringLiteral("color: palette(dark); margin-top: 6px;"));
    return label;
}

}  // namespace

NgAppearancePanel::NgAppearancePanel(QWidget *parent) : QWidget(parent) {
    setFixedWidth(250);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(8, 6, 8, 8);
    column->setSpacing(4);

    auto *top = new QHBoxLayout;
    auto *title = new QLabel(text("Appearance"), this);
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    auto *close = new QToolButton(this);
    close->setText(QStringLiteral("✕"));
    close->setAutoRaise(true);
    close->setToolTip(text("Close"));
    connect(close, &QToolButton::clicked, this, &NgAppearancePanel::closed);
    top->addWidget(title, 1);
    top->addWidget(close);
    column->addLayout(top);

    what_ = new QLabel(this);
    what_->setWordWrap(true);
    column->addWidget(what_);

    column->addWidget(heading("Applies to", this));
    auto *scope_row = new QHBoxLayout;
    scope_row->setSpacing(2);
    const char *names[3] = {QT_TRANSLATE_NOOP("cadcat", "Face"), QT_TRANSLATE_NOOP("cadcat", "Body"), QT_TRANSLATE_NOOP("cadcat", "Whole part")};
    for (int i = 0; i < 3; ++i) {
        scopes_[i] = new QToolButton(this);
        scopes_[i]->setText(text(names[i]));
        scopes_[i]->setCheckable(true);
        scopes_[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(scopes_[i], &QToolButton::clicked, this, [this, i] { pick_scope(static_cast<Scope>(i)); });
        scope_row->addWidget(scopes_[i]);
    }
    column->addLayout(scope_row);
    set_scope(Scope::Body);

    auto *opacity_row = new QHBoxLayout;
    opacity_row->addWidget(heading("Opacity", this), 1);
    percent_ = new QLabel(this);
    opacity_row->addWidget(percent_, 0, Qt::AlignBottom);
    column->addLayout(opacity_row);
    opacity_ = new QSlider(Qt::Horizontal, this);
    opacity_->setRange(0, 100);
    opacity_->setSingleStep(5);
    opacity_->setPageStep(10);
    connect(opacity_, &QSlider::valueChanged, this, [this](int value) {
        percent_->setText(QStringLiteral("%1 %").arg(value));
        emit opacity_chosen(value);
    });
    column->addWidget(opacity_);

    column->addWidget(heading("Color", this));
    auto *colors = new QGridLayout;
    colors->setSpacing(3);
    const QColor palette[] = {QColor(), QColor(200, 200, 204), QColor(120, 120, 128), QColor(220, 60, 50), QColor(240, 140, 40),
                              QColor(245, 215, 70), QColor(110, 180, 80), QColor(70, 140, 230), QColor(150, 90, 200), QColor(150, 110, 70)};
    int at = 0;
    for (const QColor &color : palette) {
        auto *button = new QToolButton(this);
        button->setIcon(chip(color));
        button->setAutoRaise(true);
        button->setToolTip(color.isValid() ? color.name() : text("The color it came with"));
        connect(button, &QToolButton::clicked, this, [this, color] { emit color_chosen(color); });
        chips_ << button;
        colors->addWidget(button, at / 6, at % 6);
        ++at;
    }
    auto *more = new QToolButton(this);
    more->setText(QStringLiteral("…"));
    more->setAutoRaise(true);
    more->setToolTip(text("More Colors..."));
    connect(more, &QToolButton::clicked, this, [this] {
        const QColor chosen = QColorDialog::getColor(Qt::lightGray, this, text("Color"));
        if (chosen.isValid()) {
            emit color_chosen(chosen);
        }
    });
    chips_ << more;
    colors->addWidget(more, at / 6, at % 6);
    column->addLayout(colors);

    see_through_ = new QPushButton(text("See through the rest"), this);
    see_through_->setCheckable(true);
    see_through_->setToolTip(text("What is selected stays solid, everything else turns glassy (not saved)"));
    connect(see_through_, &QPushButton::toggled, this, &NgAppearancePanel::see_through_toggled);
    column->addWidget(see_through_);

    auto *hint = new QLabel(text("Ctrl + wheel over a face changes its opacity"), this);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: palette(dark); font-size: 11px;"));
    column->addWidget(hint);

    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    column->addWidget(line);
    changed_title_ = heading("Changed", this);
    column->addWidget(changed_title_);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *list = new QWidget(scroll);
    changes_ = new QVBoxLayout(list);
    changes_->setContentsMargins(0, 0, 0, 0);
    changes_->setSpacing(0);
    changes_->addStretch(1);
    scroll->setWidget(list);
    column->addWidget(scroll, 1);
    drop_all_ = new QPushButton(text("Take all back"), this);
    connect(drop_all_, &QPushButton::clicked, this, &NgAppearancePanel::all_dropped);
    column->addWidget(drop_all_);

    show_selection(QString(), false, false, 100, QColor());
    show_changes({});
}

void NgAppearancePanel::set_scope(Scope scope) {
    scope_ = scope;
    for (int i = 0; i < 3; ++i) {
        if (scopes_[i] != nullptr) {
            scopes_[i]->setChecked(i == static_cast<int>(scope));
        }
    }
}

void NgAppearancePanel::pick_scope(Scope scope) {
    set_scope(scope);
    emit scope_changed();
}

void NgAppearancePanel::show_selection(const QString &what, bool any, bool faces, int opacity, const QColor &color) {
    what_->setText(any ? what : text("Pick a face or a body in the picture or in the tree"));
    scopes_[0]->setEnabled(faces);
    opacity_->setEnabled(any);
    for (QToolButton *button : chips_) {
        button->setEnabled(any);
    }
    const QSignalBlocker quiet(opacity_);
    opacity_->setValue(opacity);
    percent_->setText(any ? QStringLiteral("%1 %").arg(opacity) : QString());
    Q_UNUSED(color);
}

void NgAppearancePanel::show_changes(const QVector<Change> &changes) {
    while (changes_->count() > 1) {   // the stretch stays
        QLayoutItem *item = changes_->takeAt(0);
        if (item->widget() != nullptr) {
            item->widget()->hide();
            item->widget()->deleteLater();
        }
        delete item;
    }
    changed_title_->setText(text("Changed") + QStringLiteral(" (%1)").arg(changes.size()));
    drop_all_->setEnabled(!changes.isEmpty());
    int at = 0;
    for (const Change &change : changes) {
        if (at >= 200) {
            break;   // a list, not a second tree
        }
        auto *row = new QWidget;
        auto *across = new QHBoxLayout(row);
        across->setContentsMargins(0, 0, 0, 0);
        auto *name = new QToolButton(row);
        name->setText(name->fontMetrics().elidedText(change.label, Qt::ElideRight, 130));
        name->setToolTip(change.label);
        name->setAutoRaise(true);
        if (change.color.isValid()) {
            name->setIcon(chip(change.color, 12));
            name->setIconSize(QSize(12, 12));
            name->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        connect(name, &QToolButton::clicked, this, [this, key = change.key] { emit change_picked(key); });
        auto *value = new QLabel(change.value, row);
        auto *drop = new QToolButton(row);
        drop->setText(QStringLiteral("↶"));
        drop->setAutoRaise(true);
        drop->setToolTip(text("Take back"));
        connect(drop, &QToolButton::clicked, this, [this, key = change.key] { emit change_dropped(key); });
        across->addWidget(name, 1, Qt::AlignLeft);
        across->addWidget(value);
        across->addWidget(drop);
        changes_->insertWidget(at++, row);
    }
}

void NgAppearancePanel::set_see_through(bool on) {
    const QSignalBlocker quiet(see_through_);
    see_through_->setChecked(on);
}

}  // namespace cadcat
