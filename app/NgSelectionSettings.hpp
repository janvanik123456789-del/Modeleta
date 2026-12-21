#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Selection (docs/NASTAVENI.md, the classic Selection options): how the element under the cursor is
// found and lit.

#include <QSettings>

#include <algorithm>

namespace cadcat {

struct NgSelectionSettings {
    // The face, edge or vertex under the cursor lights up before the click (classic CAD: Preselect in geometry view).
    bool preselect = true;
    // How far from an element, in pixels, the cursor still finds it (a vertex or an edge is a thin target).
    int pixel_tolerance = 6;

    static NgSelectionSettings load() {
        QSettings q;
        NgSelectionSettings d;
        NgSelectionSettings s;
        s.preselect = q.value(QStringLiteral("selection/preselect"), d.preselect).toBool();
        s.pixel_tolerance = std::clamp(q.value(QStringLiteral("selection/pixel_tolerance"), d.pixel_tolerance).toInt(), 1, 20);
        return s;
    }

    void save() const {
        QSettings q;
        q.setValue(QStringLiteral("selection/preselect"), preselect);
        q.setValue(QStringLiteral("selection/pixel_tolerance"), pixel_tolerance);
    }
};

} // namespace cadcat
