#pragma once

// SPDX-License-Identifier: MIT
//
// What the older command forms need to stand as the panel on the right (NgShell::dock_form).

#include "NgViewer.hpp"

#include <QDialog>
#include <QFormLayout>
#include <QString>
#include <QTimer>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace cadcat {

// A part of a form that does nothing yet carries this property; the panel does not show it.
inline constexpr const char *kUnmadeProperty = "unmade";

// Takes the unmade parts out of sight (a row of a form layout goes with its label) and gives the form the panel's small type.
inline void fit_panel(QDialog *form) {
    const auto rows = form->findChildren<QFormLayout *>();
    for (QWidget *widget : form->findChildren<QWidget *>()) {
        if (!widget->property(kUnmadeProperty).toBool()) {
            continue;
        }
        widget->hide();
        for (QFormLayout *layout : rows) {
            int row = -1;
            QFormLayout::ItemRole role;
            layout->getWidgetPosition(widget, &row, &role);
            if (row >= 0) {
                layout->setRowVisible(row, false);
            }
        }
    }
    form->setStyleSheet(form->styleSheet()
                        + QStringLiteral("QLabel, QComboBox, QLineEdit, QCheckBox, QRadioButton, QGroupBox, QPushButton, QDoubleSpinBox, QTableWidget { font-size: 8pt; }"
                                         "QPushButton { padding: 2px 6px; min-width: 40px; }"));
}

// Marks the point of a list's marked row in the view: new places blink, so that the eye finds them among many, and then
// stay. Call with nothing to take the mark away (before the form goes).
inline std::function<void(std::vector<std::array<double, 3>>)> point_marker(QDialog *form, NgViewer *viewer) {
    struct Blink {
        std::vector<std::array<double, 3>> places;
        int ticks = 0;
    };
    const auto blink = std::make_shared<Blink>();
    auto *timer = new QTimer(form);
    timer->setInterval(160);
    QObject::connect(timer, &QTimer::timeout, form, [viewer, blink, timer] {
        --blink->ticks;
        viewer->set_end_marks(blink->ticks % 2 != 0 ? std::vector<std::array<double, 3>>{} : blink->places);
        if (blink->ticks <= 0) {
            timer->stop();
        }
    });
    return [viewer, blink, timer](std::vector<std::array<double, 3>> places) {
        if (places == blink->places) {
            return;   // the same points: no new blinking
        }
        blink->places = places;
        blink->ticks = places.empty() ? 0 : 6;   // three times off and on
        places.empty() ? timer->stop() : timer->start();
        viewer->set_end_marks(std::move(places));
    };
}

} // namespace cadcat
