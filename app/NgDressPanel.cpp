// SPDX-License-Identifier: MIT
#include "NgDressPanel.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QTableWidget>
#include <QVBoxLayout>

namespace cadcat {

namespace {

QString text(const char *source) { return QCoreApplication::translate("cadcat", source); }

QDoubleSpinBox *number(double least, double most, int decimals, const QString &suffix, const char *name) {
    auto *box = new QDoubleSpinBox;
    box->setRange(least, most);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setObjectName(QString::fromLatin1(name));
    box->setKeyboardTracking(false);   // a preview for a finished number, not for every key
    return box;
}

QDoubleSpinBox *length(const char *name, double least = 0.001) { return number(least, 100000.0, 3, QStringLiteral(" mm"), name); }

QComboBox *list(const char *name, const QStringList &items) {
    auto *box = new QComboBox;
    box->setObjectName(QString::fromLatin1(name));
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(8);
    box->addItems(items);
    return box;
}

QPushButton *button(const QString &label, const char *name) {
    auto *out = new QPushButton(label);
    out->setObjectName(QString::fromLatin1(name));
    out->setAutoDefault(false);
    return out;
}

}  // namespace

NgDressPanel::NgDressPanel(QWidget *parent) : QWidget(parent) {
    setFixedWidth(280);
    // The groups scroll when the window is low; the buttons stay.
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(4);
    auto *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget;
    auto *column = new QVBoxLayout(body);
    column->setContentsMargins(8, 6, 8, 4);
    column->setSpacing(4);
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);

    title_ = new QLabel;
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    column->addWidget(title_);

    auto *picked = new QGroupBox(text("Edges and faces"));
    picked->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);   // no taller than the list
    auto *picked_column = new QVBoxLayout(picked);
    picked_column->setContentsMargins(6, 6, 6, 6);
    elements_ = new QListWidget;
    elements_->setObjectName(QStringLiteral("dress_elements"));
    elements_->setFixedHeight(90);
    elements_->setToolTip(text("Click edges or faces in the view to add them; Delete takes the chosen one out"));
    picked_column->addWidget(elements_);
    auto *picked_buttons = new QHBoxLayout;
    auto *remove = button(text("Remove"), "dress_remove");
    auto *clear = button(text("Clear"), "dress_clear");
    picked_buttons->addWidget(remove);
    picked_buttons->addWidget(clear);
    picked_column->addLayout(picked_buttons);
    column->addWidget(picked);

    auto *values = new QGroupBox(text("Size"));
    form_ = new QFormLayout(values);
    form_->setContentsMargins(6, 6, 6, 6);
    form_->setSpacing(4);
    type_ = list("dress_type", {text("Constant radius"), text("Variable radius"), text("Chordal")});
    form_->addRow(text("Type:"), type_);
    radius_ = length("dress_radius");
    form_->addRow(text("Radius:"), radius_);
    start_ = length("dress_start", 0.0);
    form_->addRow(text("Start radius:"), start_);
    end_ = length("dress_end", 0.0);
    form_->addRow(text("End radius:"), end_);
    variation_ = list("dress_variation", {text("Linear"), text("Cubic")});
    form_->addRow(text("Variation:"), variation_);
    mode_ = list("dress_mode", {text("Length1/Angle"), text("Length1/Length2")});
    form_->addRow(text("Mode:"), mode_);
    length1_ = length("dress_length1");
    form_->addRow(text("Length 1:"), length1_);
    length2_ = length("dress_length2");
    form_->addRow(text("Length 2:"), length2_);
    angle_ = number(0.1, 89.9, 2, QStringLiteral("\u00b0"), "dress_angle");
    form_->addRow(text("Angle:"), angle_);
    reverse_ = new QCheckBox(text("Reverse"));
    reverse_->setObjectName(QStringLiteral("dress_reverse"));
    reverse_->setToolTip(text("Measure Length 1 on the other face of the edge"));
    form_->addRow(reverse_);
    propagation_ = list("dress_propagation", {text("Tangency"), text("Minimal")});
    form_->addRow(text("Propagation:"), propagation_);
    column->addWidget(values);

    points_group_ = new QGroupBox(text("Points between"));
    auto *points_column = new QVBoxLayout(points_group_);
    points_column->setContentsMargins(6, 6, 6, 6);
    points_ = new QTableWidget(0, 2);
    points_->setObjectName(QStringLiteral("dress_points"));
    points_->setHorizontalHeaderLabels({text("Position 0-1"), text("Radius")});
    points_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    points_->setFixedHeight(120);
    points_column->addWidget(points_);
    auto *point_buttons = new QHBoxLayout;
    auto *add = button(text("Add point"), "dress_add_point");
    auto *drop = button(text("Remove point"), "dress_remove_point");
    point_buttons->addWidget(add);
    point_buttons->addWidget(drop);
    points_column->addLayout(point_buttons);
    auto *swap = button(text("Swap"), "dress_swap");
    swap->setToolTip(text("The start and the end of the edge change places"));
    points_column->addWidget(swap);
    column->addWidget(points_group_);

    note_ = new QLabel;
    note_->setObjectName(QStringLiteral("dress_note"));
    note_->setWordWrap(true);
    column->addWidget(note_);
    column->addStretch();

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(8, 0, 8, 8);
    auto *ok = button(text("OK"), "dress_ok");
    ok->setDefault(true);
    auto *cancel = button(text("Cancel"), "dress_cancel");
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    outer->addLayout(buttons);

    for (QComboBox *box : {type_, variation_, mode_, propagation_}) {
        connect(box, &QComboBox::currentIndexChanged, this, [this] { touched(); });
    }
    for (QDoubleSpinBox *box : {radius_, start_, end_, length1_, length2_, angle_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
    }
    connect(reverse_, &QCheckBox::toggled, this, [this] { touched(); });
    const auto take_out = [this] {
        if (elements_->currentRow() >= 0) {
            emit remove_wanted(elements_->currentRow());
        }
    };
    connect(remove, &QPushButton::clicked, this, take_out);
    auto *del = new QShortcut(QKeySequence(Qt::Key_Delete), elements_);
    del->setContext(Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, take_out);
    connect(clear, &QPushButton::clicked, this, &NgDressPanel::clear_wanted);
    connect(add, &QPushButton::clicked, this, [this] {
        add_point(0.5, (start_->value() + end_->value()) / 2.0);
        touched();
    });
    connect(drop, &QPushButton::clicked, this, [this] {
        const int row = points_->currentRow() >= 0 ? points_->currentRow() : points_->rowCount() - 1;
        if (row >= 0) {
            points_->removeRow(row);
            touched();
        }
    });
    connect(swap, &QPushButton::clicked, this, &NgDressPanel::swap_wanted);
    connect(ok, &QPushButton::clicked, this, [this] {
        for (QDoubleSpinBox *box : findChildren<QDoubleSpinBox *>()) {
            box->interpretText();   // a number typed and not yet left
        }
        emit accepted();
    });
    connect(cancel, &QPushButton::clicked, this, &NgDressPanel::rejected);
}

void NgDressPanel::add_point(double position, double radius) {
    const int row = points_->rowCount();
    points_->insertRow(row);
    auto *at = number(0.001, 0.999, 3, QString(), "dress_point_at");
    at->setSingleStep(0.05);
    at->setValue(position);
    auto *size = length("dress_point_radius", 0.0);
    size->setValue(radius);
    points_->setCellWidget(row, 0, at);
    points_->setCellWidget(row, 1, size);
    for (QDoubleSpinBox *box : {at, size}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
    }
}

void NgDressPanel::start(const NgDressSettings &settings) {
    filling_ = true;
    const bool chamfer = settings.kind == NgDressSettings::Chamfer;
    title_->setText(chamfer ? text("Chamfer") : text("Edge Fillet"));
    type_->setCurrentIndex(chamfer ? 0 : settings.kind);
    form_->setRowVisible(type_, !chamfer);
    radius_->setValue(settings.radius);
    variation_->setCurrentIndex(settings.cubic ? 1 : 0);
    mode_->setCurrentIndex(settings.two_lengths ? 1 : 0);
    length1_->setValue(settings.length1);
    length2_->setValue(settings.length2);
    angle_->setValue(settings.angle);
    reverse_->setChecked(settings.reverse);
    propagation_->setCurrentIndex(settings.tangency ? 0 : 1);
    set_points(settings);
    // A chamfer is told by the kind it was opened as, a fillet by its Type list.
    setProperty("chamfer", chamfer);
    show_note(QString(), false);
    refresh();
    filling_ = false;
    QDoubleSpinBox *first = chamfer ? length1_ : settings.kind == NgDressSettings::Variable ? start_ : radius_;
    first->setFocus();
    first->selectAll();
}

void NgDressPanel::set_points(const NgDressSettings &settings) {
    const bool was = filling_;
    filling_ = true;
    start_->setValue(settings.start_radius);
    end_->setValue(settings.end_radius);
    points_->setRowCount(0);
    for (const QPair<double, double> &point : settings.points) {
        add_point(point.first, point.second);
    }
    filling_ = was;
}

NgDressSettings NgDressPanel::settings() const {
    NgDressSettings out;
    out.kind = property("chamfer").toBool() ? NgDressSettings::Chamfer : static_cast<NgDressSettings::Kind>(type_->currentIndex());
    out.radius = radius_->value();
    out.start_radius = start_->value();
    out.end_radius = end_->value();
    for (int row = 0; row < points_->rowCount(); ++row) {
        out.points.append({qobject_cast<QDoubleSpinBox *>(points_->cellWidget(row, 0))->value(),
                           qobject_cast<QDoubleSpinBox *>(points_->cellWidget(row, 1))->value()});
    }
    out.cubic = variation_->currentIndex() == 1;
    out.tangency = propagation_->currentIndex() == 0;
    out.two_lengths = mode_->currentIndex() == 1;
    out.length1 = length1_->value();
    out.length2 = length2_->value();
    out.angle = angle_->value();
    out.reverse = reverse_->isChecked();
    return out;
}

void NgDressPanel::show_elements(const QStringList &labels) {
    const int row = elements_->currentRow();
    elements_->clear();
    elements_->addItems(labels);
    elements_->setCurrentRow(row >= 0 && row < labels.size() ? row : static_cast<int>(labels.size()) - 1);
}

void NgDressPanel::show_note(const QString &note, bool fault) {
    has_fault_ = fault;
    note_->setStyleSheet(fault ? QStringLiteral("color: #b00020;") : QString());
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
}

void NgDressPanel::touched() {
    if (filling_) {
        return;
    }
    refresh();
    emit changed();
}

void NgDressPanel::refresh() {
    const NgDressSettings::Kind kind = property("chamfer").toBool() ? NgDressSettings::Chamfer : static_cast<NgDressSettings::Kind>(type_->currentIndex());
    const bool chamfer = kind == NgDressSettings::Chamfer;
    const bool variable = kind == NgDressSettings::Variable;
    form_->setRowVisible(radius_, !chamfer && !variable);
    if (auto *label = qobject_cast<QLabel *>(form_->labelForField(radius_))) {
        label->setText(kind == NgDressSettings::Chordal ? text("Chordal length:") : text("Radius:"));
    }
    for (QWidget *field : {static_cast<QWidget *>(start_), static_cast<QWidget *>(end_), static_cast<QWidget *>(variation_)}) {
        form_->setRowVisible(field, variable);
    }
    points_group_->setVisible(variable);
    form_->setRowVisible(mode_, chamfer);
    form_->setRowVisible(length1_, chamfer);
    form_->setRowVisible(length2_, chamfer && mode_->currentIndex() == 1);
    form_->setRowVisible(angle_, chamfer && mode_->currentIndex() == 0);
    form_->setRowVisible(reverse_, chamfer);
}

}  // namespace cadcat
