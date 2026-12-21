#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Constraints and Measure (the classic Measure Tools: colour, line width, text): how the line of
// Measure Between and the kept measures is drawn. The measure picked in the tree stays heavier and red.

#include <QColor>
#include <QSettings>

#include <algorithm>

namespace cadcat {

struct NgMeasureSettings {
    QColor line = QColor::fromRgbF(0.10, 0.75, 0.15);
    QColor text = QColor::fromRgbF(0.05, 0.45, 0.10);
    double line_width = 2.5;    // pixels
    double text_height = 15.0;

    static NgMeasureSettings load() {
        QSettings q;
        NgMeasureSettings d;
        NgMeasureSettings s;
        s.line = QColor(q.value(QStringLiteral("measure/line"), d.line.name()).toString());
        s.text = QColor(q.value(QStringLiteral("measure/text"), d.text.name()).toString());
        if (!s.line.isValid()) {
            s.line = d.line;
        }
        if (!s.text.isValid()) {
            s.text = d.text;
        }
        s.line_width = std::clamp(q.value(QStringLiteral("measure/line_width"), d.line_width).toDouble(), 1.0, 10.0);
        s.text_height = std::clamp(q.value(QStringLiteral("measure/text_height"), d.text_height).toDouble(), 6.0, 60.0);
        return s;
    }

    void save() const {
        QSettings q;
        q.setValue(QStringLiteral("measure/line"), line.name());
        q.setValue(QStringLiteral("measure/text"), text.name());
        q.setValue(QStringLiteral("measure/line_width"), line_width);
        q.setValue(QStringLiteral("measure/text_height"), text_height);
    }
};

} // namespace cadcat
