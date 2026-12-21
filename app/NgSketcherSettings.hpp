#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Sketcher (docs/NASTAVENI.md, the classic Sketcher options): what a new sketch starts with and how
// the clicks are helped. The sketcher reads them when a sketch is entered and when Options is closed with OK.

#include <QSettings>

#include <algorithm>
#include <cmath>

namespace cadcat {

struct NgSketcherSettings {
    // Snap to grid: the clicks go to the points of a grid. "auto" is a round step a dozen pixels wide at the zoom of
    // the moment; "fixed" is `grid_step` mm whatever the zoom.
    bool snap_to_grid = false;
    bool grid_automatic = true;
    double grid_step = 10.0;

    // New curves are construction elements (dashed, no part of a profile).
    bool construction = false;

    // A line drawn within `axis_angle` degrees of horizontal or vertical is made so (the classic SmartPick).
    bool auto_horizontal_vertical = true;
    double axis_angle = 3.0;

    // Entering a sketch turns the view square to the sketch plane (classic CAD: "Position sketch plane parallel to screen").
    bool parallel_to_screen = true;

    double axis_tolerance() const { return std::tan(axis_angle * 3.14159265358979323846 / 180.0); }

    static NgSketcherSettings load() {
        QSettings q;
        NgSketcherSettings d;
        NgSketcherSettings s;
        s.snap_to_grid = q.value(QStringLiteral("sketcher/snap_to_grid"), d.snap_to_grid).toBool();
        s.grid_automatic = q.value(QStringLiteral("sketcher/grid_automatic"), d.grid_automatic).toBool();
        s.grid_step = std::clamp(q.value(QStringLiteral("sketcher/grid_step"), d.grid_step).toDouble(), 0.001, 1000.0);
        s.construction = q.value(QStringLiteral("sketcher/construction"), d.construction).toBool();
        s.auto_horizontal_vertical = q.value(QStringLiteral("sketcher/auto_horizontal_vertical"), d.auto_horizontal_vertical).toBool();
        s.axis_angle = std::clamp(q.value(QStringLiteral("sketcher/axis_angle"), d.axis_angle).toDouble(), 0.5, 15.0);
        s.parallel_to_screen = q.value(QStringLiteral("sketcher/parallel_to_screen"), d.parallel_to_screen).toBool();
        return s;
    }

    void save() const {
        QSettings q;
        q.setValue(QStringLiteral("sketcher/snap_to_grid"), snap_to_grid);
        q.setValue(QStringLiteral("sketcher/grid_automatic"), grid_automatic);
        q.setValue(QStringLiteral("sketcher/grid_step"), grid_step);
        q.setValue(QStringLiteral("sketcher/construction"), construction);
        q.setValue(QStringLiteral("sketcher/auto_horizontal_vertical"), auto_horizontal_vertical);
        q.setValue(QStringLiteral("sketcher/axis_angle"), axis_angle);
        q.setValue(QStringLiteral("sketcher/parallel_to_screen"), parallel_to_screen);
    }
};

} // namespace cadcat
