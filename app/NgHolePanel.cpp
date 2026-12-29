// SPDX-License-Identifier: MIT
#include "NgHolePanel.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <cmath>

namespace cadcat {

namespace {

QString text(const char *source) { return QCoreApplication::translate("cadcat", source); }

QDoubleSpinBox *number(double least, double most, int decimals, const QString &suffix, const QString &name) {
    auto *box = new QDoubleSpinBox;
    box->setRange(least, most);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setObjectName(name);
    box->setKeyboardTracking(false);   // a preview for a finished number, not for every key
    return box;
}

QDoubleSpinBox *length(const char *name) { return number(0.001, 100000.0, 3, QStringLiteral(" mm"), QString::fromLatin1(name)); }

QDoubleSpinBox *angle(double least, double most, const char *name) {
    return number(least, most, 2, QStringLiteral("\u00b0"), QString::fromLatin1(name));
}

QComboBox *list(const char *name) {
    auto *box = new QComboBox;
    box->setObjectName(QString::fromLatin1(name));
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(8);
    return box;
}

// How much deeper than its thread a blind hole is drilled: the run-out e1 of DIN 76-1 for an internal metric thread, by the
// pitch (docs/DIRY.md: taken from memory, to be checked against the standard), rounded up to a whole millimetre. A pitch
// between two takes the coarser one's.
double thread_runout(double pitch) {
    static constexpr struct { double pitch, runout; } kRunout[] = {
        {0.25, 1.5}, {0.3, 1.8}, {0.35, 2.1}, {0.4, 2.3}, {0.45, 2.6}, {0.5, 2.8}, {0.6, 3.4}, {0.7, 3.8}, {0.75, 4.0},
        {0.8, 4.2}, {1.0, 5.1}, {1.25, 6.2}, {1.5, 7.3}, {1.75, 8.3}, {2.0, 9.3}, {2.5, 11.2}, {3.0, 13.1}, {3.5, 15.2},
        {4.0, 16.8}, {4.5, 18.4}, {5.0, 20.8}, {5.5, 22.4}, {6.0, 24.0}};
    for (const auto &row : kRunout) {
        if (pitch <= row.pitch + 1e-9) {
            return std::ceil(row.runout);
        }
    }
    return std::ceil(pitch * 4.0);
}

QFormLayout *form_of(QGroupBox *group) {
    auto *form = new QFormLayout(group);
    form->setContentsMargins(6, 6, 6, 6);
    form->setSpacing(4);
    return form;
}

}  // namespace

NgHolePanel::NgHolePanel(QWidget *parent) : QWidget(parent) {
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

    auto *title = new QLabel(text("Hole"));
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    column->addWidget(title);

    auto *type_group = new QGroupBox(text("Type"));
    type_form_ = form_of(type_group);
    type_ = list("hole_type");
    type_->addItems({text("Simple"), text("Tapered"), text("Counterbored"), text("Countersunk"), text("Counterdrilled")});
    type_form_->addRow(text("Type:"), type_);
    taper_ = angle(0.001, 89.0, "hole_taper");
    type_form_->addRow(text("Taper angle:"), taper_);
    head_diameter_ = length("hole_head_diameter");
    type_form_->addRow(text("Head diameter:"), head_diameter_);
    head_depth_ = length("hole_head_depth");
    type_form_->addRow(text("Head depth:"), head_depth_);
    head_angle_ = angle(1.0, 179.0, "hole_head_angle");
    type_form_->addRow(text("Head angle:"), head_angle_);
    column->addWidget(type_group);

    auto *size_group = new QGroupBox(text("Size"));
    auto *size = form_of(size_group);
    diameter_ = length("hole_diameter");
    size->addRow(text("Diameter:"), diameter_);
    extent_ = list("hole_extent");
    extent_->addItems({text("Dimension"), text("Through all")});
    size->addRow(text("Extension:"), extent_);
    depth_ = length("hole_depth");
    size->addRow(text("Depth:"), depth_);
    bottom_ = list("hole_bottom");
    bottom_->addItems({text("Flat"), text("V-Bottom")});
    size->addRow(text("Bottom:"), bottom_);
    tip_ = angle(1.0, 179.0, "hole_tip");
    size->addRow(text("Angle:"), tip_);
    reverse_ = new QCheckBox(text("Reverse Direction"));
    reverse_->setObjectName(QStringLiteral("hole_reverse"));
    size->addRow(reverse_);
    column->addWidget(size_group);

    thread_group_ = new QGroupBox(text("Thread"));
    thread_group_->setObjectName(QStringLiteral("hole_thread"));
    thread_group_->setCheckable(true);
    thread_group_->setChecked(false);
    auto *thread = form_of(thread_group_);
    thread_type_ = list("hole_thread_type");
    thread->addRow(text("Thread type:"), thread_type_);
    thread_size_ = list("hole_thread_size");
    thread->addRow(text("Thread size:"), thread_size_);
    right_ = new QCheckBox(text("Right-Threaded"));
    right_->setObjectName(QStringLiteral("hole_right"));
    thread->addRow(right_);
    modeled_ = new QCheckBox(text("Model the thread"));
    modeled_->setObjectName(QStringLiteral("hole_modeled"));
    modeled_->setToolTip(text("The thread is cut into the wall; else it is only marked, as on a drawing"));
    thread->addRow(modeled_);
    thread_length_ = number(0.0, 100000.0, 3, QStringLiteral(" mm"), QStringLiteral("hole_thread_length"));
    thread_length_->setSpecialValueText(text("Whole depth"));   // shown at 0
    thread->addRow(text("Thread depth:"), thread_length_);
    thread_info_ = new QLabel;
    thread_info_->setWordWrap(true);
    thread->addRow(thread_info_);
    column->addWidget(thread_group_);

    position_group_ = new QGroupBox(text("Position"));
    position_form_ = form_of(position_group_);
    auto *sketch = new QPushButton(text("Positioning Sketch..."));
    sketch->setObjectName(QStringLiteral("hole_sketch"));
    position_form_->addRow(sketch);
    column->addWidget(position_group_);

    note_ = new QLabel;
    note_->setObjectName(QStringLiteral("hole_note"));
    note_->setWordWrap(true);
    column->addWidget(note_);
    column->addStretch();

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(8, 0, 8, 8);
    auto *ok = new QPushButton(text("OK"));
    ok->setObjectName(QStringLiteral("hole_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(text("Cancel"));
    cancel->setObjectName(QStringLiteral("hole_cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    outer->addLayout(buttons);

    connect(thread_type_, &QComboBox::currentIndexChanged, this, [this] {
        if (!filling_) {
            fill_sizes();
            take_bore();
            offer_thread_depth();
            touched();
        }
    });
    connect(thread_size_, &QComboBox::currentIndexChanged, this, [this] {
        if (!filling_) {
            take_bore();
            offer_thread_depth();
            touched();
        }
    });
    connect(thread_group_, &QGroupBox::toggled, this, [this] {
        if (!filling_) {
            take_bore();
            offer_thread_depth();
            touched();
        }
    });
    connect(thread_length_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!filling_) {
            thread_depth_offered_ = false;   // typed: it stays as it is
        }
    });
    connect(depth_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!filling_) {
            offer_thread_depth();
            touched();
        }
    });
    connect(extent_, &QComboBox::currentIndexChanged, this, [this] {
        if (!filling_) {
            offer_thread_depth();
        }
    });
    for (QCheckBox *box : {reverse_, right_, modeled_}) {
        connect(box, &QCheckBox::toggled, this, [this] { touched(); });
    }
    for (QDoubleSpinBox *box : {diameter_, tip_, taper_, head_diameter_, head_depth_, head_angle_, thread_length_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
    }
    // Last, so that what follows a value (the thread's depth) is set before the change is told.
    for (QComboBox *box : {type_, extent_, bottom_}) {
        connect(box, &QComboBox::currentIndexChanged, this, [this] { touched(); });
    }
    connect(sketch, &QPushButton::clicked, this, &NgHolePanel::position_sketch_wanted);
    connect(ok, &QPushButton::clicked, this, [this] {
        for (QDoubleSpinBox *box : findChildren<QDoubleSpinBox *>()) {
            box->interpretText();   // a number typed and not yet left
        }
        emit accepted();
    });
    connect(cancel, &QPushButton::clicked, this, &NgHolePanel::rejected);
}

void NgHolePanel::start(const NgHoleSettings &settings, const QVector<NgThreadType> &types, const QString &foreign_thread) {
    filling_ = true;
    types_ = types;
    foreign_thread_ = foreign_thread;
    type_->setCurrentIndex(settings.type);
    taper_->setValue(settings.taper);
    head_diameter_->setValue(settings.head_diameter);
    head_depth_->setValue(settings.head_depth);
    head_angle_->setValue(settings.head_angle);
    diameter_->setValue(settings.diameter);
    extent_->setCurrentIndex(settings.through ? 1 : 0);
    depth_->setValue(settings.depth);
    bottom_->setCurrentIndex(settings.flat ? 0 : 1);
    tip_->setValue(settings.tip_angle);
    reverse_->setChecked(settings.reverse);

    thread_type_->clear();
    for (const NgThreadType &type : types_) {
        thread_type_->addItem(type.name);
    }
    thread_type_->setCurrentIndex(qMax(0, settings.thread_type));
    fill_sizes();
    if (settings.thread_size >= 0) {
        thread_size_->setCurrentIndex(settings.thread_size);
    }
    thread_group_->setChecked(settings.threaded && foreign_thread_.isEmpty());
    thread_group_->setEnabled(foreign_thread_.isEmpty() && !types_.isEmpty());
    right_->setChecked(settings.right_handed);
    modeled_->setChecked(settings.modeled);
    thread_length_->setValue(settings.thread_length);
    plain_diameter_ = settings.diameter;
    thread_depth_offered_ = true;
    if (thread_group_->isChecked()) {
        take_bore();
        // A thread that stands keeps its own depth; it follows the hole's only where it is the one that would be offered.
        offer_thread_depth();
        thread_depth_offered_ = std::abs(thread_length_->value() - settings.thread_length) < 1e-9;
        thread_length_->setValue(settings.thread_length);
    }

    for (QDoubleSpinBox *box : positions_) {
        position_form_->removeRow(box);
    }
    positions_.clear();
    for (qsizetype i = 0; i < settings.positions.size(); ++i) {
        QDoubleSpinBox *box = number(0.0, 100000.0, 3, QStringLiteral(" mm"), QStringLiteral("hole_position%1").arg(i + 1));
        box->setValue(settings.positions.at(i));
        position_form_->insertRow(static_cast<int>(i), text("Position %1:").arg(i + 1), box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
        positions_.append(box);
    }
    show_note(QString());
    refresh();
    filling_ = false;
    QDoubleSpinBox *first = positions_.isEmpty() ? diameter_ : positions_.first();
    first->setFocus();
    first->selectAll();
}

NgHoleSettings NgHolePanel::settings() const {
    NgHoleSettings out;
    out.type = static_cast<NgHoleSettings::Type>(type_->currentIndex());
    out.taper = taper_->value();
    out.head_diameter = head_diameter_->value();
    out.head_depth = head_depth_->value();
    out.head_angle = head_angle_->value();
    out.diameter = diameter_->value();
    out.through = extent_->currentIndex() == 1;
    out.depth = depth_->value();
    out.flat = bottom_->currentIndex() == 0;
    out.tip_angle = tip_->value();
    out.reverse = reverse_->isChecked();
    out.threaded = foreign_thread_.isEmpty() && thread_group_->isChecked() && thread_row() != nullptr;
    out.thread_type = thread_type_->currentIndex();
    out.thread_size = thread_size_->currentIndex();
    out.right_handed = right_->isChecked();
    out.modeled = modeled_->isChecked();
    out.thread_length = thread_length_->value();
    for (const QDoubleSpinBox *box : positions_) {
        out.positions.append(box->value());
    }
    return out;
}

void NgHolePanel::show_note(const QString &note) {
    has_note_ = !note.isEmpty();
    note_->setText(note);
    note_->setVisible(has_note_);
}

void NgHolePanel::focus_position(int index) {
    if (index >= 0 && index < positions_.size()) {
        positions_.at(index)->setFocus();
        positions_.at(index)->selectAll();
    }
}

const NgThreadRow *NgHolePanel::thread_row() const {
    const int type = thread_type_->currentIndex();
    const int size = thread_size_->currentIndex();
    if (type < 0 || type >= types_.size() || size < 0 || size >= types_.at(type).rows.size()) {
        return nullptr;
    }
    return &types_.at(type).rows.at(size);
}

void NgHolePanel::fill_sizes() {
    const bool was = filling_;
    filling_ = true;
    thread_size_->clear();
    const int type = thread_type_->currentIndex();
    if (type >= 0 && type < types_.size()) {
        for (const NgThreadRow &row : types_.at(type).rows) {
            thread_size_->addItem(row.designation);
        }
        thread_size_->setCurrentIndex(qMax(0, thread_size_->findText(QStringLiteral("M6"))));   // a common size to start from
    }
    filling_ = was;
}

void NgHolePanel::take_bore() {
    const NgThreadRow *row = thread_row();
    if (row == nullptr || !foreign_thread_.isEmpty()) {
        return;
    }
    const bool was = filling_;
    filling_ = true;
    diameter_->setValue(thread_group_->isChecked() ? row->minor : plain_diameter_);
    filling_ = was;
}

void NgHolePanel::offer_thread_depth() {
    const NgThreadRow *row = thread_row();
    if (!thread_depth_offered_ || row == nullptr || !thread_group_->isChecked()) {
        return;
    }
    const bool was = filling_;
    filling_ = true;
    const double reach = depth_->value() - thread_runout(row->pitch);
    // Through all, or a hole too short for the run-out: the whole depth (0).
    thread_length_->setValue(extent_->currentIndex() == 0 && reach > 0 ? reach : 0.0);
    filling_ = was;
}

void NgHolePanel::touched() {
    if (filling_) {
        return;
    }
    refresh();
    emit changed();
}

void NgHolePanel::refresh() {
    const auto type = static_cast<NgHoleSettings::Type>(type_->currentIndex());
    type_form_->setRowVisible(taper_, type == NgHoleSettings::Tapered);
    type_form_->setRowVisible(head_diameter_, type >= NgHoleSettings::Counterbored);
    type_form_->setRowVisible(head_depth_, type == NgHoleSettings::Counterbored || type == NgHoleSettings::Counterdrilled);
    type_form_->setRowVisible(head_angle_, type == NgHoleSettings::Countersunk || type == NgHoleSettings::Counterdrilled);
    const bool blind = extent_->currentIndex() == 0;
    depth_->setEnabled(blind);
    bottom_->setEnabled(blind);
    tip_->setEnabled(blind && bottom_->currentIndex() == 1);
    diameter_->setEnabled(!thread_group_->isChecked());   // a thread gives its own bore
    if (!thread_group_->isChecked() && foreign_thread_.isEmpty()) {
        plain_diameter_ = diameter_->value();
    }
    const NgThreadRow *row = thread_row();
    if (!foreign_thread_.isEmpty()) {
        thread_info_->setText(text("The thread of this hole (%1) comes from a file and is kept as it is.").arg(foreign_thread_));
    } else if (thread_group_->isChecked() && row != nullptr) {
        thread_info_->setText(text("%1: major %2 mm, pitch %3 mm, bore %4 mm (tap drill %5 mm)")
                                  .arg(row->designation).arg(row->major).arg(row->pitch).arg(row->minor).arg(row->tap_drill));
    } else {
        thread_info_->clear();
    }
    thread_info_->setVisible(!thread_info_->text().isEmpty());
}

}  // namespace cadcat
