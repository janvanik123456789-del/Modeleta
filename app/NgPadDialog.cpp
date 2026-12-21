// SPDX-License-Identifier: MIT
#include "NgPadDialog.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace cadcat {
namespace {

using Kind = NgPadLimit::Kind;

QDoubleSpinBox *length_box(double value) {
    auto *box = new QDoubleSpinBox;
    box->setRange(0.0, 100000.0);
    box->setDecimals(3);
    box->setSuffix(QStringLiteral(" mm"));
    box->setValue(value);
    return box;
}

// The widgets of one limit.
struct LimitWidgets {
    QGroupBox *group = nullptr;
    QComboBox *type = nullptr;
    QDoubleSpinBox *length = nullptr;
    QComboBox *object = nullptr;   // "No selection" and the planes or the faces
    QDoubleSpinBox *offset_box = nullptr;   // how far past the limit (+) or short of it (-) the Pad runs
    NgPadLimit limit;              // what is chosen now (the object and its offset)
};

class PadDialog : public QDialog {
public:
    PadDialog(QWidget *parent, const NgPadChoices &choices, const NgPadSettings &start, const QString &title)
        : QDialog(parent), choices_(choices), profile_(start.profile), next_body_(start.next_body) {
        setWindowTitle(title);

        build_limit(first_, QCoreApplication::translate("cadcat", "First Limit"), start.first);
        build_limit(second_, QCoreApplication::translate("cadcat", "Second Limit"), start.second);
        auto *limits = new QHBoxLayout;
        limits->addWidget(first_.group);
        limits->addWidget(second_.group);

        // The profile: the sketch to raise, picked from the part's sketches.
        auto *profile_group = new QGroupBox(QCoreApplication::translate("cadcat", "Profile"));
        auto *profile_layout = new QVBoxLayout(profile_group);
        sketch_ = new QComboBox;
        for (const NgPadChoice &choice : choices_.sketches) {
            sketch_->addItem(choice.label, choice.uid);
        }
        const int at = sketch_->findData(start.profile);
        sketch_->setCurrentIndex(at < 0 ? 0 : at);
        auto *selection_row = new QFormLayout;
        selection_row->addRow(QCoreApplication::translate("cadcat", "Selection:"), sketch_);
        profile_layout->addLayout(selection_row);
        thick_ = new QCheckBox(QCoreApplication::translate("cadcat", "Thick"));
        thick_->setChecked(start.thick);
        reverse_side_ = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Side"));
        reverse_side_->setCheckable(true);
        reverse_side_->setChecked(start.reverse_side);
        profile_layout->addWidget(thick_);
        profile_layout->addWidget(reverse_side_);

        auto *thin_group = new QGroupBox(QCoreApplication::translate("cadcat", "Thin Pad"));
        auto *thin_form = new QFormLayout(thin_group);
        thickness1_ = length_box(start.thickness1);
        thickness2_ = length_box(start.thickness2);
        neutral_ = new QCheckBox(QCoreApplication::translate("cadcat", "Neutral Fiber"));
        neutral_->setChecked(start.neutral_fiber);
        auto *merge = new QCheckBox(QCoreApplication::translate("cadcat", "Merge Ends"));
        merge->setEnabled(false);   // the kernel's walls have no merged ends yet
        thin_form->addRow(QCoreApplication::translate("cadcat", "Thickness1:"), thickness1_);
        thin_form->addRow(QCoreApplication::translate("cadcat", "Thickness2:"), thickness2_);
        auto *flags = new QHBoxLayout;
        flags->addWidget(neutral_);
        flags->addWidget(merge);
        thin_form->addRow(flags);

        auto *middle = new QHBoxLayout;
        middle->addWidget(profile_group, 1);
        middle->addWidget(thin_group, 1);

        mirrored_ = new QCheckBox(QCoreApplication::translate("cadcat", "Mirrored extent"));
        mirrored_->setChecked(start.mirrored);
        reverse_ = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"));
        reverse_->setCheckable(true);
        reverse_->setChecked(start.reverse);

        auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"));
        ok->setDefault(true);
        auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"));
        auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"));
        preview->setEnabled(false);   // a preview of the feature before it is made: later
        auto *bottom = new QHBoxLayout;
        bottom->addStretch();
        bottom->addWidget(ok);
        bottom->addWidget(cancel);
        bottom->addWidget(preview);

        auto *layout = new QVBoxLayout(this);
        layout->addLayout(limits);
        layout->addLayout(middle);
        layout->addWidget(mirrored_);
        layout->addWidget(reverse_, 0, Qt::AlignLeft);
        layout->addLayout(bottom);

        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        for (QCheckBox *box : {thick_, mirrored_, neutral_}) {
            connect(box, &QCheckBox::toggled, this, [this] { refresh(); });
        }
        refresh();
    }

    NgPadSettings settings() const {
        NgPadSettings s;
        s.first = read_limit(first_);
        s.second = mirrored_->isChecked() ? s.first : read_limit(second_);
        s.mirrored = mirrored_->isChecked();
        s.reverse = reverse_->isChecked();
        s.thick = thick_->isChecked();
        s.thickness1 = thickness1_->value();
        s.thickness2 = thickness2_->value();
        s.neutral_fiber = neutral_->isChecked();
        s.reverse_side = reverse_side_->isChecked();
        s.profile = sketch_->currentData().toString();
        s.next_body = next_body_;
        return s;
    }

private:
    void build_limit(LimitWidgets &w, const QString &title, const NgPadLimit &start) {
        w.limit = start;
        w.group = new QGroupBox(title);
        auto *form = new QFormLayout(w.group);
        w.type = new QComboBox;
        w.type->addItems({QCoreApplication::translate("cadcat", "Dimension"), QCoreApplication::translate("cadcat", "Up to next"), QCoreApplication::translate("cadcat", "Up to last"),
                          QCoreApplication::translate("cadcat", "Up to plane"), QCoreApplication::translate("cadcat", "Up to surface")});
        w.type->setCurrentIndex(static_cast<int>(start.kind));
        w.length = length_box(start.length);
        w.object = new QComboBox;
        w.offset_box = new QDoubleSpinBox;
        w.offset_box->setRange(-100000.0, 100000.0);
        w.offset_box->setDecimals(2);
        w.offset_box->setSuffix(QStringLiteral(" mm"));
        w.offset_box->setToolTip(QCoreApplication::translate("cadcat", "Offset: how far past the limit (+) or short of it (-) the Pad runs"));
        w.offset_box->setValue(start.offset);
        auto *limit_row = new QHBoxLayout;
        limit_row->addWidget(w.object, 1);
        limit_row->addWidget(w.offset_box);
        form->addRow(QCoreApplication::translate("cadcat", "Type:"), w.type);
        form->addRow(QCoreApplication::translate("cadcat", "Length:"), w.length);
        form->addRow(QCoreApplication::translate("cadcat", "Limit:"), limit_row);
        fill_objects(w, true);
        LimitWidgets *target = &w;
        connect(w.type, &QComboBox::currentIndexChanged, this, [this, target] {
            target->limit.kind = static_cast<Kind>(target->type->currentIndex());
            fill_objects(*target, false);
            refresh();
        });
        connect(w.length, &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
        connect(w.object, &QComboBox::activated, this, [this, target](int index) {
            if (index <= 0) {
                target->limit.object = QJsonObject();
                target->limit.offset = 0;
                const QSignalBlocker block(target->offset_box);
                target->offset_box->setValue(0);
            } else {
                const auto &list = target->limit.kind == Kind::UpToPlane ? choices_.planes : choices_.surfaces;
                target->limit.object = list.at(index - 1).object;
            }
            refresh();
        });
        connect(w.offset_box, &QDoubleSpinBox::valueChanged, this, [this, target](double value) {
            target->limit.offset = value;
            refresh();
        });
    }

    // "No selection" and what a limit of this kind can reach; the chosen object stays chosen.
    void fill_objects(LimitWidgets &w, bool keep) {
        const QSignalBlocker block(w.object);
        w.object->clear();
        w.object->addItem(QCoreApplication::translate("cadcat", "No selection"));
        const bool plane = w.limit.kind == Kind::UpToPlane;
        const bool surface = w.limit.kind == Kind::UpToSurface;
        const QVector<NgPadChoice> &list = plane ? choices_.planes : choices_.surfaces;
        int chosen = 0;
        if (plane || surface) {
            for (int i = 0; i < list.size(); ++i) {
                w.object->addItem(list.at(i).label);
                if (keep && list.at(i).object == w.limit.object) {
                    chosen = i + 1;
                }
            }
        }
        if (!keep || chosen == 0) {
            if (!keep) {
                w.limit.object = QJsonObject();
                w.limit.offset = 0;
                const QSignalBlocker block(w.offset_box);
                w.offset_box->setValue(0);
            }
        }
        w.object->setCurrentIndex(chosen);
    }

    NgPadLimit read_limit(const LimitWidgets &w) const {
        NgPadLimit limit = w.limit;
        limit.kind = static_cast<Kind>(w.type->currentIndex());
        limit.length = w.length->value();
        return limit;
    }

    void refresh() {
        const bool thick = thick_->isChecked();
        const bool mirrored = mirrored_->isChecked();
        if (mirrored) {
            // The second limit is the first's.
            const QSignalBlocker a(second_.type);
            const QSignalBlocker b(second_.length);
            second_.limit = first_.limit;
            second_.limit.kind = static_cast<Kind>(first_.type->currentIndex());
            second_.type->setCurrentIndex(first_.type->currentIndex());
            second_.length->setValue(first_.length->value());
            fill_objects(second_, true);
        }
        for (LimitWidgets *w : {&first_, &second_}) {
            const Kind kind = static_cast<Kind>(w->type->currentIndex());
            const bool open = w == &first_ || !mirrored;
            w->type->setEnabled(open);
            w->length->setEnabled(open && kind == Kind::Dimension);
            w->object->setEnabled(open && (kind == Kind::UpToPlane || kind == Kind::UpToSurface));
            {
                const QSignalBlocker block(w->offset_box);
                w->offset_box->setValue(w->limit.offset);
            }
            w->offset_box->setEnabled(open && (kind == Kind::UpToPlane || kind == Kind::UpToSurface) && w->object->currentIndex() > 0);
        }
        thickness1_->setEnabled(thick);
        thickness2_->setEnabled(thick && !neutral_->isChecked());
        neutral_->setEnabled(thick);
        reverse_side_->setEnabled(thick);
    }

    NgPadChoices choices_;
    QString profile_;
    QString next_body_;
    LimitWidgets first_;
    LimitWidgets second_;
    QComboBox *sketch_ = nullptr;
    QCheckBox *thick_ = nullptr;
    QPushButton *reverse_side_ = nullptr;
    QDoubleSpinBox *thickness1_ = nullptr;
    QDoubleSpinBox *thickness2_ = nullptr;
    QCheckBox *neutral_ = nullptr;
    QCheckBox *mirrored_ = nullptr;
    QPushButton *reverse_ = nullptr;
};

} // namespace

bool run_pad_dialog(QWidget *parent, const NgPadChoices &choices, NgPadSettings &settings, const QString &title) {
    PadDialog dialog(parent, choices, settings, title);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    settings = dialog.settings();
    return true;
}

QPixmap render_pad_dialog(const NgPadChoices &choices, NgPadSettings &settings) {
    PadDialog dialog(nullptr, choices, settings, QCoreApplication::translate("cadcat", "Pad Definition"));
    dialog.show();
    return dialog.grab();
}

} // namespace cadcat
