// SPDX-License-Identifier: MIT
#pragma once

#include "NgThreadDatabase.hpp"

#include <QString>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;

namespace cadcat {

// What the Hole panel says. Lengths in mm, angles in degrees.
struct NgHoleSettings {
    enum Type { Simple, Tapered, Counterbored, Countersunk, Counterdrilled };

    bool through = false;
    double diameter = 10.0;
    double depth = 10.0;
    bool flat = false;
    double tip_angle = 118.0;
    bool reverse = false;

    Type type = Simple;
    double taper = 5.0;
    double head_diameter = 20.0;   // counterbore, countersink, counterdrill
    double head_depth = 5.0;
    double head_angle = 90.0;

    bool threaded = false;
    int thread_type = -1;          // in the thread database
    int thread_size = -1;
    bool right_handed = true;
    bool modeled = false;
    double thread_length = 0.0;    // the thread's depth; 0: the whole hole

    QVector<double> positions;     // the distances that place the hole
};

// Modeleta's Hole panel, on the right like Extrude's. It only holds what is typed; the shell previews it and makes the
// feature.
class NgHolePanel : public QWidget {
    Q_OBJECT

public:
    explicit NgHolePanel(QWidget *parent = nullptr);

    // `foreign_thread`: a thread that came from a file and is kept as it is (its designation, else empty).
    void start(const NgHoleSettings &settings, const QVector<NgThreadType> &types, const QString &foreign_thread);
    NgHoleSettings settings() const;
    void show_note(const QString &text);   // why the hole cannot be made so; empty: all is well
    bool has_note() const { return has_note_; }
    void focus_position(int index);        // the distance picked in the view

signals:
    void changed();
    void accepted();
    void rejected();
    void position_sketch_wanted();

private:
    void fill_sizes();
    void take_bore();   // a threaded hole is bored to the thread's minor diameter
    void refresh();     // what is shown and enabled
    void touched();
    void offer_thread_depth();   // the hole's depth less the thread's run-out, while the person has not typed one
    const NgThreadRow *thread_row() const;

    QVector<NgThreadType> types_;
    QString foreign_thread_;
    double plain_diameter_ = 10.0;   // what the hole measures without a thread
    bool thread_depth_offered_ = true;
    bool filling_ = false;
    bool has_note_ = false;

    QComboBox *extent_ = nullptr;
    QDoubleSpinBox *diameter_ = nullptr;
    QDoubleSpinBox *depth_ = nullptr;
    QComboBox *bottom_ = nullptr;
    QDoubleSpinBox *tip_ = nullptr;
    QCheckBox *reverse_ = nullptr;

    QFormLayout *type_form_ = nullptr;
    QComboBox *type_ = nullptr;
    QDoubleSpinBox *taper_ = nullptr;
    QDoubleSpinBox *head_diameter_ = nullptr;
    QDoubleSpinBox *head_depth_ = nullptr;
    QDoubleSpinBox *head_angle_ = nullptr;

    QGroupBox *thread_group_ = nullptr;
    QComboBox *thread_type_ = nullptr;
    QComboBox *thread_size_ = nullptr;
    QCheckBox *right_ = nullptr;
    QCheckBox *modeled_ = nullptr;
    QDoubleSpinBox *thread_length_ = nullptr;
    QLabel *thread_info_ = nullptr;

    QGroupBox *position_group_ = nullptr;
    QFormLayout *position_form_ = nullptr;
    QVector<QDoubleSpinBox *> positions_;

    QLabel *note_ = nullptr;
};

}  // namespace cadcat
