// SPDX-License-Identifier: MIT
#pragma once

#include <QPair>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QListWidget;
class QTableWidget;

namespace cadcat {

// What the Fillet and Chamfer panel says.
struct NgDressSettings {
    enum Kind { Constant, Variable, Chordal, Chamfer };
    Kind kind = Constant;
    double radius = 5.0;                     // or the chordal length
    double start_radius = 5.0, end_radius = 5.0;
    QVector<QPair<double, double>> points;   // a variable fillet's radii between the ends: position 0..1 and radius
    bool cubic = false;                      // else the radius changes evenly between the points
    bool tangency = true;                    // the picked edge carries on over the tangent ones
    bool two_lengths = false;                // a chamfer: else one length and an angle
    double length1 = 1.0, length2 = 1.0, angle = 45.0;
    bool reverse = false;
};

// Modeleta's Fillet and Chamfer panel, on the right like Hole's. It only holds what is typed; the shell previews it and
// makes the feature.
class NgDressPanel : public QWidget {
    Q_OBJECT

public:
    explicit NgDressPanel(QWidget *parent = nullptr);

    void start(const NgDressSettings &settings);
    NgDressSettings settings() const;
    void show_elements(const QStringList &labels);
    void set_points(const NgDressSettings &settings);   // the ends change places: the values that go with it
    void show_note(const QString &note, bool fault);    // empty: none
    bool has_fault() const { return has_fault_; }

signals:
    void changed();
    void accepted();
    void rejected();
    void remove_wanted(int row);
    void clear_wanted();
    void swap_wanted();

private:
    void add_point(double position, double radius);
    void refresh();   // what is shown and enabled
    void touched();

    bool filling_ = false;
    bool has_fault_ = false;

    QLabel *title_ = nullptr;
    QListWidget *elements_ = nullptr;
    QFormLayout *form_ = nullptr;
    QComboBox *type_ = nullptr;
    QDoubleSpinBox *radius_ = nullptr;
    QDoubleSpinBox *start_ = nullptr;
    QDoubleSpinBox *end_ = nullptr;
    QComboBox *variation_ = nullptr;
    QComboBox *mode_ = nullptr;
    QDoubleSpinBox *length1_ = nullptr;
    QDoubleSpinBox *length2_ = nullptr;
    QDoubleSpinBox *angle_ = nullptr;
    QCheckBox *reverse_ = nullptr;
    QComboBox *propagation_ = nullptr;
    QGroupBox *points_group_ = nullptr;
    QTableWidget *points_ = nullptr;
    QLabel *note_ = nullptr;
};

}  // namespace cadcat
