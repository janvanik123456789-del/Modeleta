// SPDX-License-Identifier: MIT
#pragma once

// The section's panel on the right (docs/PROHLIZEC.md, step 4): the plane (XY, YZ, ZX), how far along its normal
// (a slider over the model's reach and a value to type), the side kept, the hatching.

#include "Section.hpp"

#include <QWidget>

#include <functional>

class QButtonGroup;
class QCheckBox;
class QDoubleSpinBox;
class QSlider;

namespace modeleta {

class SectionPanel : public QWidget {
    Q_OBJECT
public:
    // `reach` says how far the model reaches along a plane's normal (the slider's range).
    explicit SectionPanel(std::function<std::pair<double, double>(SectionPlane)> reach, QWidget *parent = nullptr);

    Section section() const;
    // The plane through the middle of the model, as a new section starts.
    void start();
    void set_plane(SectionPlane plane);
    void set_offset(double offset);

signals:
    void changed(const Section &section);
    void closed();

private:
    void plane_chosen();
    void emit_changed();

    std::function<std::pair<double, double>(SectionPlane)> reach_;
    QButtonGroup *planes_ = nullptr;
    QSlider *slider_ = nullptr;
    QDoubleSpinBox *offset_ = nullptr;
    QCheckBox *flip_ = nullptr;
    QCheckBox *hatch_ = nullptr;
    double low_ = 0.0, high_ = 1.0;
    bool quiet_ = false;
};

} // namespace modeleta
