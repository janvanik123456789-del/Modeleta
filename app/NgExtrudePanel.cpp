// SPDX-License-Identifier: MIT
#include "NgExtrudePanel.hpp"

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

namespace cadcat {

namespace {

using Kind = NgPadLimit::Kind;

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

QComboBox *list() {
    auto *box = new QComboBox;
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);   // a long face name does not widen the panel
    box->setMinimumContentsLength(8);
    return box;
}

QFormLayout *form_of(QGroupBox *group) {
    auto *form = new QFormLayout(group);
    form->setContentsMargins(6, 6, 6, 6);
    form->setSpacing(4);
    return form;
}

}  // namespace

NgExtrudePanel::NgExtrudePanel(QWidget *parent) : QWidget(parent) {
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

    column->addWidget(build_limit(first_, text("First Limit"), QString()));
    column->addWidget(build_limit(second_, text("Second Limit"), QStringLiteral("2")));

    auto *profile_group = new QGroupBox(text("Profile"));
    auto *profile_form = form_of(profile_group);
    profile_ = list();
    profile_form->addRow(text("Selection:"), profile_);
    column->addWidget(profile_group);

    thin_group_ = new QGroupBox(text("Thin Pad"));
    thin_group_->setObjectName(QStringLiteral("extrude_thin"));
    thin_group_->setCheckable(true);
    thin_group_->setChecked(false);
    auto *thin_form = form_of(thin_group_);
    reverse_side_ = new QCheckBox(text("Reverse Side"));
    thickness1_ = number(0.0, 100000.0, 3, QStringLiteral(" mm"), QStringLiteral("extrude_thickness1"));
    thickness2_ = number(0.0, 100000.0, 3, QStringLiteral(" mm"), QStringLiteral("extrude_thickness2"));
    neutral_ = new QCheckBox(text("Neutral Fiber"));
    thin_form->addRow(text("Thickness1:"), thickness1_);
    thin_form->addRow(text("Thickness2:"), thickness2_);
    thin_form->addRow(neutral_);
    thin_form->addRow(reverse_side_);
    column->addWidget(thin_group_);

    mirrored_ = new QCheckBox(text("Mirrored extent"));
    mirrored_->setObjectName(QStringLiteral("extrude_mirrored"));
    reverse_ = new QCheckBox(text("Reverse Direction"));
    reverse_->setObjectName(QStringLiteral("extrude_reverse"));
    column->addWidget(mirrored_);
    column->addWidget(reverse_);
    note_ = new QLabel;
    note_->setWordWrap(true);
    column->addWidget(note_);
    column->addStretch();

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(8, 0, 8, 8);
    auto *ok = new QPushButton(text("OK"));
    ok->setObjectName(QStringLiteral("extrude_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(text("Cancel"));
    cancel->setObjectName(QStringLiteral("extrude_cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    outer->addLayout(buttons);

    connect(profile_, &QComboBox::currentIndexChanged, this, [this] { touched(); });
    connect(thin_group_, &QGroupBox::toggled, this, [this] { touched(); });
    for (QCheckBox *box : {reverse_side_, neutral_, mirrored_, reverse_}) {
        connect(box, &QCheckBox::toggled, this, [this] { touched(); });
    }
    for (QDoubleSpinBox *box : {thickness1_, thickness2_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
    }
    connect(ok, &QPushButton::clicked, this, [this] {
        for (QDoubleSpinBox *box : findChildren<QDoubleSpinBox *>()) {
            box->interpretText();   // a number typed and not yet left
        }
        emit accepted();
    });
    connect(cancel, &QPushButton::clicked, this, &NgExtrudePanel::rejected);
}

QGroupBox *NgExtrudePanel::build_limit(Limit &limit, const QString &title, const QString &suffix) {
    auto *group = new QGroupBox(title);
    auto *form = form_of(group);
    limit.type = list();
    limit.type->setObjectName(QStringLiteral("extrude_type") + suffix);
    limit.type->addItems({text("Dimension"), text("Up to next"), text("Up to last"), text("Up to plane"), text("Up to surface")});
    limit.length = number(0.0, 100000.0, 3, QStringLiteral(" mm"), QStringLiteral("extrude_length") + suffix);
    limit.object = list();
    limit.offset = number(-100000.0, 100000.0, 2, QStringLiteral(" mm"), QStringLiteral("extrude_offset") + suffix);
    limit.offset->setToolTip(text("Offset: how far past the limit (+) or short of it (-) the Pad runs"));
    limit.taper = number(-89.0, 89.0, 2, QStringLiteral("\u00b0"), QStringLiteral("extrude_taper") + suffix);
    limit.taper->setToolTip(text("Taper angle (+ narrows, - widens)"));
    form->addRow(text("Type:"), limit.type);
    form->addRow(text("Length:"), limit.length);
    form->addRow(text("Limit:"), limit.object);
    form->addRow(text("Offset:"), limit.offset);
    limit.tapered = new QCheckBox(text("Taper:"));
    limit.tapered->setObjectName(QStringLiteral("extrude_taper_on") + suffix);
    form->addRow(limit.tapered, limit.taper);

    Limit *target = &limit;
    connect(limit.type, &QComboBox::currentIndexChanged, this, [this, target] {
        if (!filling_) {
            target->chosen = QJsonObject();
            target->offset->setValue(0);
            fill_objects(*target);
        }
        touched();
    });
    connect(limit.object, &QComboBox::activated, this, [this, target](int index) {
        const bool plane = target->type->currentIndex() == static_cast<int>(Kind::UpToPlane);
        const auto &offered = plane ? choices_.planes : choices_.surfaces;
        target->chosen = index <= 0 || index > offered.size() ? QJsonObject() : offered.at(index - 1).object;
        if (index <= 0) {
            target->offset->setValue(0);
        }
        touched();
    });
    connect(limit.tapered, &QCheckBox::toggled, this, [this] { touched(); });
    for (QDoubleSpinBox *box : {limit.length, limit.offset, limit.taper}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { touched(); });
    }
    return group;
}

// "No selection" and what a limit of this kind can reach; the chosen object stays chosen.
void NgExtrudePanel::fill_objects(Limit &limit) {
    const Kind kind = static_cast<Kind>(limit.type->currentIndex());
    limit.object->clear();
    limit.object->addItem(text("No selection"));
    if (kind != Kind::UpToPlane && kind != Kind::UpToSurface) {
        return;
    }
    const auto &offered = kind == Kind::UpToPlane ? choices_.planes : choices_.surfaces;
    for (int i = 0; i < offered.size(); ++i) {
        limit.object->addItem(offered.at(i).label);
        if (offered.at(i).object == limit.chosen) {
            limit.object->setCurrentIndex(i + 1);
        }
    }
}

void NgExtrudePanel::set_limit(Limit &limit, const NgPadLimit &from) {
    limit.type->setCurrentIndex(static_cast<int>(from.kind));
    limit.length->setValue(from.length);
    limit.chosen = from.object;
    fill_objects(limit);
    limit.offset->setValue(from.offset);
    limit.tapered->setChecked(from.taper != 0.0);
    limit.taper->setValue(from.taper);
}

NgPadLimit NgExtrudePanel::read_limit(const Limit &limit) const {
    NgPadLimit out;
    out.kind = static_cast<Kind>(limit.type->currentIndex());
    out.length = limit.length->value();
    out.object = limit.chosen;
    out.offset = limit.offset->value();
    out.taper = limit.tapered->isChecked() ? limit.taper->value() : 0.0;
    return out;
}

void NgExtrudePanel::start(const NgPadChoices &choices, const NgPadSettings &settings, bool cutting) {
    filling_ = true;
    choices_ = choices;
    next_body_ = settings.next_body;
    title_->setText(cutting ? text("Extruded Cut") : QCoreApplication::translate("cadcat", "Extrude", "solid"));
    profile_->clear();
    for (const NgPadChoice &choice : choices_.sketches) {
        profile_->addItem(choice.label, choice.uid);
    }
    profile_->setCurrentIndex(qMax(0, profile_->findData(settings.profile)));
    set_limit(first_, settings.first);
    if (first_.length->value() <= 0.0) {
        first_.length->setValue(20.0);
    }
    set_limit(second_, settings.mirrored ? settings.first : settings.second);
    thin_group_->setChecked(settings.thick);
    reverse_side_->setChecked(settings.reverse_side);
    thickness1_->setValue(settings.thickness1);
    thickness2_->setValue(settings.thickness2);
    neutral_->setChecked(settings.neutral_fiber);
    mirrored_->setChecked(settings.mirrored);
    reverse_->setChecked(settings.reverse);
    show_note(QString());
    refresh();
    filling_ = false;
    first_.length->setFocus();
    first_.length->selectAll();
}

NgPadSettings NgExtrudePanel::settings() const {
    NgPadSettings out;
    out.first = read_limit(first_);
    out.mirrored = mirrored_->isChecked();
    out.second = out.mirrored ? out.first : read_limit(second_);
    out.reverse = reverse_->isChecked();
    out.thick = thin_group_->isChecked();
    out.thickness1 = thickness1_->value();
    out.thickness2 = thickness2_->value();
    out.neutral_fiber = neutral_->isChecked();
    out.reverse_side = reverse_side_->isChecked();
    out.profile = profile_->currentData().toString();
    out.next_body = next_body_;
    return out;
}

void NgExtrudePanel::show_note(const QString &note) {
    has_note_ = !note.isEmpty();
    note_->setText(note);
    note_->setVisible(has_note_);
}

void NgExtrudePanel::touched() {
    if (filling_) {
        return;
    }
    filling_ = true;
    refresh();
    filling_ = false;
    emit changed();
}

void NgExtrudePanel::refresh() {
    const bool mirrored = mirrored_->isChecked();
    if (mirrored) {
        set_limit(second_, read_limit(first_));   // the second limit is the first's
        second_.tapered->setChecked(first_.tapered->isChecked());
    }
    for (Limit *limit : {&first_, &second_}) {
        const Kind kind = static_cast<Kind>(limit->type->currentIndex());
        const bool open = limit == &first_ || !mirrored;
        const bool picks = kind == Kind::UpToPlane || kind == Kind::UpToSurface;
        limit->type->setEnabled(open);
        limit->length->setEnabled(open && kind == Kind::Dimension);
        limit->object->setEnabled(open && picks);
        limit->offset->setEnabled(open && picks && limit->object->currentIndex() > 0);
        limit->tapered->setEnabled(open);
        limit->taper->setEnabled(open && limit->tapered->isChecked());
    }
    thickness2_->setEnabled(thin_group_->isChecked() && !neutral_->isChecked());
}

}  // namespace cadcat
