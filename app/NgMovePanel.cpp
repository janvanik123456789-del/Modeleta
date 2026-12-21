// SPDX-License-Identifier: MIT

#include "NgMovePanel.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>

namespace cadcat {

namespace {

constexpr double kPi = 3.14159265358979323846;

QString text(const char *source) { return QCoreApplication::translate("cadcat", source); }

gp_Trsf turned(double rx, double ry, double rz) {
    gp_Trsf x, y, z;
    x.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), rx);
    y.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)), ry);
    z.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), rz);
    return z * y * x;
}

QDoubleSpinBox *number(QWidget *parent, const QString &suffix, double limit) {
    auto *box = new QDoubleSpinBox(parent);
    box->setRange(-limit, limit);
    box->setDecimals(3);
    box->setSuffix(suffix);
    box->setKeyboardTracking(false);
    return box;
}

}  // namespace

gp_Trsf free_motion(const NgFreeMove &move, const gp_Pnt &pivot) {
    gp_Trsf motion = turned(move.rx, move.ry, move.rz);
    gp_XYZ middle = pivot.XYZ();
    motion.Transforms(middle);
    motion.SetTranslationPart(gp_Vec(pivot.XYZ() - middle + gp_XYZ(move.x, move.y, move.z)));
    return motion;
}

NgFreeMove free_move_of(const gp_Trsf &motion, const gp_Pnt &pivot) {
    NgFreeMove move;   // R = Rz Ry Rx
    move.ry = std::asin(std::clamp(-motion.Value(3, 1), -1.0, 1.0));
    move.rx = std::atan2(motion.Value(3, 2), motion.Value(3, 3));
    move.rz = std::atan2(motion.Value(2, 1), motion.Value(1, 1));
    gp_XYZ middle = pivot.XYZ();
    motion.Transforms(middle);
    const gp_XYZ moved = middle - pivot.XYZ();
    move.x = moved.X();
    move.y = moved.Y();
    move.z = moved.Z();
    return move;
}

QJsonArray matrix_rows(const gp_Trsf &motion) {
    QJsonArray rows;
    for (int r = 1; r <= 3; ++r) {
        rows.append(QJsonArray{motion.Value(r, 1), motion.Value(r, 2), motion.Value(r, 3), motion.Value(r, 4)});
    }
    return rows;
}

NgMovePanel::NgMovePanel(QWidget *parent) : QWidget(parent) {
    setFixedWidth(260);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(8, 6, 8, 8);
    column->setSpacing(4);
    auto *title = new QLabel(text("Move"), this);
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    column->addWidget(title);

    column->addWidget(new QLabel(text("Objects"), this));
    objects_ = new QListWidget(this);
    objects_->setSelectionMode(QAbstractItemView::NoSelection);
    objects_->setFixedHeight(80);
    column->addWidget(objects_);
    note_ = new QLabel(this);
    note_->setWordWrap(true);
    column->addWidget(note_);

    column->addWidget(new QLabel(text("Move type"), this));
    type_ = new QComboBox(this);
    type_->addItems({text("Free move"), text("Move along axis"), text("Rotate about axis"), text("Point to point"), text("Point to position")});
    column->addWidget(type_);

    free_rows_ = new QWidget(this);
    auto *free_form = new QFormLayout(free_rows_);
    free_form->setContentsMargins(0, 0, 0, 0);
    const char *labels[6] = {QT_TRANSLATE_NOOP("cadcat", "Distance X"), QT_TRANSLATE_NOOP("cadcat", "Distance Y"),
                             QT_TRANSLATE_NOOP("cadcat", "Distance Z"), QT_TRANSLATE_NOOP("cadcat", "Angle X"),
                             QT_TRANSLATE_NOOP("cadcat", "Angle Y"), QT_TRANSLATE_NOOP("cadcat", "Angle Z")};
    for (int i = 0; i < 6; ++i) {
        free_[i] = number(free_rows_, i < 3 ? QStringLiteral(" mm") : QStringLiteral(" °"), i < 3 ? 1e6 : 360.0);
        free_form->addRow(text(labels[i]), free_[i]);
        connect(free_[i], QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &NgMovePanel::changed);
    }
    column->addWidget(free_rows_);

    point_rows_ = new QWidget(this);
    auto *points = new QVBoxLayout(point_rows_);
    points->setContentsMargins(0, 0, 0, 0);
    from_button_ = new QPushButton(point_rows_);
    to_button_ = new QPushButton(point_rows_);
    from_button_->setCheckable(true);
    to_button_->setCheckable(true);
    points->addWidget(from_button_);
    points->addWidget(to_button_);
    to_row_ = to_button_;
    column->addWidget(point_rows_);

    target_rows_ = new QWidget(this);
    auto *target_form = new QFormLayout(target_rows_);
    target_form->setContentsMargins(0, 0, 0, 0);
    const char *axes[3] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        target_[i] = number(target_rows_, QStringLiteral(" mm"), 1e6);
        target_form->addRow(QString::fromLatin1(axes[i]), target_[i]);
        connect(target_[i], QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &NgMovePanel::changed);
    }
    column->addWidget(target_rows_);

    rotate_rows_ = new QWidget(this);
    auto *rotate = new QVBoxLayout(rotate_rows_);
    rotate->setContentsMargins(0, 0, 0, 0);
    axis_button_ = new QPushButton(rotate_rows_);
    axis_button_->setCheckable(true);
    rotate->addWidget(axis_button_);
    const auto row = [this, rotate](const char *name, QDoubleSpinBox *&box, const QString &suffix, double limit) {
        auto *holder = new QWidget(rotate_rows_);
        auto *form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        box = number(holder, suffix, limit);
        form->addRow(text(name), box);
        rotate->addWidget(holder);
        connect(box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &NgMovePanel::changed);
        return holder;
    };
    angle_row_ = row(QT_TRANSLATE_NOOP("cadcat", "Angle"), angle_, QStringLiteral(" °"), 360.0);
    distance_row_ = row(QT_TRANSLATE_NOOP("cadcat", "Distance"), distance_, QStringLiteral(" mm"), 1e6);
    column->addWidget(rotate_rows_);

    connect(from_button_, &QPushButton::clicked, this, [this] { arm(Pick::From); });
    connect(to_button_, &QPushButton::clicked, this, [this] { arm(Pick::To); });
    connect(axis_button_, &QPushButton::clicked, this, [this] { arm(Pick::Axis); });

    column->addStretch(1);
    auto *buttons = new QHBoxLayout;
    ok_ = new QPushButton(QStringLiteral("OK"), this);
    auto *cancel = new QPushButton(text("Cancel"), this);
    buttons->addWidget(ok_);
    buttons->addWidget(cancel);
    column->addLayout(buttons);
    connect(ok_, &QPushButton::clicked, this, &NgMovePanel::accepted);
    connect(cancel, &QPushButton::clicked, this, &NgMovePanel::rejected);
    connect(type_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        armed_ = type() == Type::Free ? Pick::None : type() == Type::Rotate || type() == Type::Along ? Pick::Axis : Pick::From;
        show_rows();
        show_picks();
        emit type_changed();
    });
    show_rows();
    show_picks();
}

void NgMovePanel::reset(const gp_Pnt &pivot) {
    pivot_ = pivot;
    from_.reset();
    to_.reset();
    axis_.reset();
    from_text_.clear();
    to_text_.clear();
    axis_text_.clear();
    {
        const QSignalBlocker type(type_), angle(angle_), distance(distance_);
        type_->setCurrentIndex(0);
        angle_->setValue(0);
        distance_->setValue(0);
    }
    for (QDoubleSpinBox *box : free_) {
        const QSignalBlocker quiet(box);
        box->setValue(0);
    }
    for (QDoubleSpinBox *box : target_) {
        const QSignalBlocker quiet(box);
        box->setValue(0);
    }
    armed_ = Pick::None;
    show_rows();
    show_picks();
}

void NgMovePanel::show_objects(const QStringList &names, const QString &note) {
    objects_->clear();
    for (int i = 0; i < names.size(); ++i) {
        objects_->addItem(QStringLiteral("%1. %2").arg(i + 1).arg(names[i]));
    }
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    ok_->setEnabled(!names.isEmpty());
}

void NgMovePanel::set_constrained(bool constrained) {
    constrained_ = constrained;
    type_->setEnabled(!constrained);
    for (QDoubleSpinBox *box : free_) {
        box->setEnabled(!constrained);
    }
}

NgMovePanel::Type NgMovePanel::type() const { return static_cast<Type>(type_->currentIndex()); }


void NgMovePanel::arm(Pick pick) {
    armed_ = pick;
    show_picks();
}

void NgMovePanel::take_point(const gp_Pnt &point, const QString &what) {
    if (armed_ == Pick::From) {
        from_ = point;
        from_text_ = what;
        armed_ = type() == Type::PointToPoint && !to_ ? Pick::To : Pick::None;
        if (type() == Type::PointToPosition) {
            const double at[3] = {point.X(), point.Y(), point.Z()};
            for (int i = 0; i < 3; ++i) {
                const QSignalBlocker quiet(target_[i]);
                target_[i]->setValue(at[i]);
            }
        }
    } else if (armed_ == Pick::To) {
        to_ = point;
        to_text_ = what;
        armed_ = Pick::None;
    }
    show_picks();
    emit changed();
}

void NgMovePanel::take_axis(const gp_Ax1 &axis, const QString &what) {
    if (armed_ != Pick::Axis) {
        return;
    }
    axis_ = axis;
    axis_text_ = what;
    armed_ = Pick::None;
    show_picks();
    emit changed();
}

std::optional<gp_Trsf> NgMovePanel::motion() const {
    gp_Trsf out;
    switch (type()) {
    case Type::Free: {
        const double turn = kPi / 180.0;
        return free_motion({free_[0]->value(), free_[1]->value(), free_[2]->value(), free_[3]->value() * turn,
                            free_[4]->value() * turn, free_[5]->value() * turn}, pivot_);
    }
    case Type::PointToPoint:
        if (!from_ || !to_) {
            return std::nullopt;
        }
        out.SetTranslation(*from_, *to_);
        return out;
    case Type::PointToPosition:
        if (!from_) {
            return std::nullopt;
        }
        out.SetTranslation(*from_, gp_Pnt(target_[0]->value(), target_[1]->value(), target_[2]->value()));
        return out;
    case Type::Along:
        if (!axis_) {
            return std::nullopt;
        }
        out.SetTranslation(gp_Vec(axis_->Direction()) * distance_->value());
        return out;
    case Type::Rotate:
        if (!axis_) {
            return std::nullopt;
        }
        out.SetRotation(*axis_, angle_->value() * kPi / 180.0);
        return out;
    }
    return std::nullopt;
}

void NgMovePanel::show_motion(const gp_Trsf &motion) {
    const NgFreeMove move = free_move_of(motion, pivot_);
    const double values[6] = {move.x, move.y, move.z, move.rx * 180.0 / kPi, move.ry * 180.0 / kPi, move.rz * 180.0 / kPi};
    for (int i = 0; i < 6; ++i) {
        const QSignalBlocker quiet(free_[i]);
        free_[i]->setValue(std::abs(values[i]) < 5e-7 ? 0.0 : values[i]);
    }
}

void NgMovePanel::show_picks() {
    const auto face = [this](QPushButton *button, Pick pick, const char *name, const QString &picked) {
        button->setText(text(name) + QStringLiteral(": ") + (picked.isEmpty() ? text("pick in the view") : picked));
        button->setChecked(armed_ == pick);
    };
    face(from_button_, Pick::From, "Origin point", from_text_);
    face(to_button_, Pick::To, "Target point", to_text_);
    face(axis_button_, Pick::Axis, "Axis", axis_text_);
    emit asking(armed_ != Pick::None);
}

void NgMovePanel::show_rows() {
    const Type now = type();
    free_rows_->setVisible(now == Type::Free);
    point_rows_->setVisible(now == Type::PointToPoint || now == Type::PointToPosition);
    to_row_->setVisible(now == Type::PointToPoint);
    target_rows_->setVisible(now == Type::PointToPosition);
    rotate_rows_->setVisible(now == Type::Rotate || now == Type::Along);
    angle_row_->setVisible(now == Type::Rotate);
    distance_row_->setVisible(now == Type::Along);
}

}  // namespace cadcat
