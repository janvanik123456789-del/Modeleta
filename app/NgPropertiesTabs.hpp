#pragma once

// SPDX-License-Identifier: MIT
//
// The data of the Properties window (docs/VLASTNOSTI.md): what the kernel answers, as rows and numbers a window
// can show. Pure (no widgets): the Document tab from the file and the kernel's `design_properties`, the Mass tab
// from the kernel's `properties`.

#include <QJsonObject>
#include <QString>
#include <QVector>

namespace cadcat {

struct NgPropertyRow {
    QString label;
    QString value;
};

struct NgPropertyTab {
    QString title;
    QVector<NgPropertyRow> rows;
    bool editable_name = false;   // the first row is the element's name and can be changed
};

// The classic Document tab: Name, Path, Size, Last Change, Attributes, and what the kernel records of the saves
// (`design_properties`: created, last saved, saved by, saved with) and the file's summary. `path` is empty
// for a document that was never saved; `kind` is "part" or "product".
NgPropertyTab document_tab(const QString &path, const QString &kind, const QJsonObject &design_properties);

// The classic Feature Properties tab: Feature Name (the first row, the one that can be changed), Creation Date and
// Last Modification. The kernel keeps no date per feature: the design's own (`design_properties` statistics,
// null until the file is saved) stand in, and "-" where there are none.
NgPropertyTab feature_tab(const QString &name, bool editable, const QJsonObject &design_properties);

// The classic Mass tab, in its units: Density kg/m³, Volume cm³, Mass kg, Surface mm², Center of gravity mm, the
// inertia matrix kg·m². All zero without a material, as in classic CAD (only the volume and surface are there).
struct NgMassData {
    bool valid = false;
    double density = 0;       // kg/m³
    double volume = 0;        // cm³
    double mass = 0;          // kg
    double surface = 0;       // mm²
    double center[3] = {0, 0, 0};
    double inertia[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
};

// From one body's (or the total's) answer of the kernel's `properties` (its density is g/cm³, its inertia kg·mm²).
NgMassData mass_data(const QJsonObject &properties);

// A size in bytes as people read it ("4.0 kB").
QString size_text(qint64 bytes);

// A number with its unit as classic CAD writes it in the Mass tab ("6cm3", "0.0471kg").
QString quantity_text(double value, const char *unit);

} // namespace cadcat
