// SPDX-License-Identifier: MIT
#include "SectionPanel.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace modeleta {

namespace {

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

constexpr int kSteps = 1000;   // the slider's resolution over the model's reach

} // namespace

SectionPanel::SectionPanel(std::function<std::pair<double, double>(SectionPlane)> reach, QWidget *parent)
    : QWidget(parent), reach_(std::move(reach)) {
    auto *top = new QVBoxLayout(this);
    top->setContentsMargins(8, 8, 8, 8);
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr_ui("Section"));
    QFont bold = title->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.1);
    title->setFont(bold);
    head->addWidget(title);
    head->addStretch();
    auto *close = new QToolButton;
    close->setText(QStringLiteral("✕"));
    close->setAutoRaise(true);
    close->setToolTip(tr_ui("Close (the model is whole again)"));
    connect(close, &QToolButton::clicked, this, &SectionPanel::closed);
    head->addWidget(close);
    top->addLayout(head);

    auto *plane_row = new QHBoxLayout;
    planes_ = new QButtonGroup(this);
    planes_->setExclusive(true);
    const struct {
        const char *name;
        SectionPlane plane;
    } names[] = {{"XY", SectionPlane::XY}, {"YZ", SectionPlane::YZ}, {"ZX", SectionPlane::ZX}};
    for (const auto &each : names) {
        auto *button = new QPushButton(QString::fromLatin1(each.name));
        button->setCheckable(true);
        planes_->addButton(button, int(each.plane));
        plane_row->addWidget(button);
    }
    planes_->button(int(SectionPlane::XY))->setChecked(true);
    connect(planes_, &QButtonGroup::idClicked, this, [this] { plane_chosen(); });
    top->addLayout(plane_row);

    auto *offset_row = new QHBoxLayout;
    offset_row->addWidget(new QLabel(tr_ui("Offset:")));
    offset_ = new QDoubleSpinBox;
    offset_->setDecimals(3);
    offset_->setRange(-1e6, 1e6);
    offset_->setSuffix(QStringLiteral(" mm"));
    offset_row->addWidget(offset_, 1);
    top->addLayout(offset_row);
    slider_ = new QSlider(Qt::Horizontal);
    slider_->setRange(0, kSteps);
    slider_->setToolTip(tr_ui("Drag to move the plane across the model"));
    top->addWidget(slider_);
    connect(slider_, &QSlider::valueChanged, this, [this](int step) {
        if (quiet_) {
            return;
        }
        quiet_ = true;
        offset_->setValue(low_ + (high_ - low_) * step / kSteps);
        quiet_ = false;
        emit_changed();
    });
    connect(offset_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (quiet_) {
            return;
        }
        quiet_ = true;
        slider_->setValue(high_ > low_ ? int(std::lround((value - low_) / (high_ - low_) * kSteps)) : 0);
        quiet_ = false;
        emit_changed();
    });

    flip_ = new QCheckBox(tr_ui("Keep the other side"));
    hatch_ = new QCheckBox(tr_ui("Hatch the cut"));
    hatch_->setChecked(true);
    connect(flip_, &QCheckBox::toggled, this, &SectionPanel::emit_changed);
    connect(hatch_, &QCheckBox::toggled, this, &SectionPanel::emit_changed);
    top->addWidget(flip_);
    top->addWidget(hatch_);
    auto *hint = new QLabel(tr_ui("The curves of the cut can be measured: open Measure and click them."));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: palette(mid);"));
    top->addWidget(hint);
    top->addStretch();
    setMinimumWidth(240);
}

Section SectionPanel::section() const {
    Section section;
    section.plane = SectionPlane(planes_->checkedId());
    section.offset = offset_->value();
    section.flip = flip_->isChecked();
    section.hatch = hatch_->isChecked();
    return section;
}

void SectionPanel::start() {
    plane_chosen();
}

void SectionPanel::set_plane(SectionPlane plane) {
    planes_->button(int(plane))->setChecked(true);
    plane_chosen();
}

void SectionPanel::set_offset(double offset) {
    offset_->setValue(offset);
}

void SectionPanel::plane_chosen() {
    // A plane chosen: the slider spans the model along its normal, the plane through the middle.
    const auto [low, high] = reach_(SectionPlane(planes_->checkedId()));
    low_ = low;
    high_ = high;
    quiet_ = true;
    offset_->setValue((low + high) / 2);
    slider_->setValue(kSteps / 2);
    quiet_ = false;
    emit_changed();
}

void SectionPanel::emit_changed() {
    emit changed(section());
}

} // namespace modeleta
