// SPDX-License-Identifier: MIT

#pragma once

#include <QJsonArray>
#include <QStringList>
#include <QWidget>

#include <gp_Ax1.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;

namespace cadcat {

// A free move as the panel holds it: distances, and angles about X, then Y, then Z (radians), about a pivot:
// p -> R (p - c) + c + t. After Mitcad's app/commands/MoveDragMotion (MIT, Copyright (c) 2026 MitCad contributors).
struct NgFreeMove {
    double x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0;
};
gp_Trsf free_motion(const NgFreeMove &move, const gp_Pnt &pivot);
NgFreeMove free_move_of(const gp_Trsf &motion, const gp_Pnt &pivot);
QJsonArray matrix_rows(const gp_Trsf &motion);   // [[r00, r01, r02, tx], ...]

// Modeleta's Move panel, on the right like the Measure panel. It holds what is typed and picked and gives the
// motion that stands for it; the shell knows the selection, the picture and the document.
class NgMovePanel : public QWidget {
    Q_OBJECT

public:
    enum class Type { Free, Along, Rotate, PointToPoint, PointToPosition };
    enum class Pick { None, From, To, Axis };

    explicit NgMovePanel(QWidget *parent = nullptr);

    // A new move: nothing typed or picked, about `pivot`.
    void reset(const gp_Pnt &pivot);
    void show_objects(const QStringList &names, const QString &note);
    // Constrained: the objects move only by dragging, within what their constraints leave free.
    void set_constrained(bool constrained);
    Type type() const;
    Pick armed() const { return armed_; }
    void take_point(const gp_Pnt &point, const QString &what);
    void take_axis(const gp_Ax1 &axis, const QString &what);
    // The motion of what is typed and picked; none while something is missing.
    std::optional<gp_Trsf> motion() const;
    void show_motion(const gp_Trsf &motion);   // a drag in the view writes the fields

signals:
    void changed();
    void type_changed();
    void asking(bool point_or_axis);
    void accepted();
    void rejected();

private:
    void arm(Pick pick);
    void show_picks();
    void show_rows();

    gp_Pnt pivot_{0, 0, 0};
    std::optional<gp_Pnt> from_, to_;
    std::optional<gp_Ax1> axis_;
    QString from_text_, to_text_, axis_text_;
    Pick armed_ = Pick::None;
    bool constrained_ = false;

    QListWidget *objects_ = nullptr;
    QLabel *note_ = nullptr;
    QComboBox *type_ = nullptr;
    QWidget *free_rows_ = nullptr;
    QWidget *point_rows_ = nullptr;
    QWidget *target_rows_ = nullptr;
    QWidget *rotate_rows_ = nullptr;
    QDoubleSpinBox *free_[6] = {};
    QDoubleSpinBox *target_[3] = {};
    QDoubleSpinBox *angle_ = nullptr;
    QDoubleSpinBox *distance_ = nullptr;
    QWidget *angle_row_ = nullptr;
    QWidget *distance_row_ = nullptr;
    QPushButton *from_button_ = nullptr;
    QPushButton *to_button_ = nullptr;
    QPushButton *axis_button_ = nullptr;
    QWidget *to_row_ = nullptr;
    QPushButton *ok_ = nullptr;
};

}  // namespace cadcat
