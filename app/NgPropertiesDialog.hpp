#pragma once

// SPDX-License-Identifier: MIT
//
// The Properties window as classic CAD lays it out: "Current selection", then tabs by the kind of element -
// the plain list tabs (Document, Feature Properties: the name can be changed), **Mass** (Density, Volume,
// Mass, Surface, Center of Gravity, Inertia Matrix, Only main body) and **Graphic** (Fill, Edges, Lines and
// Curves, Points, Global Properties; only the Transparency is the kernel's, the rest stands greyed). OK and Apply hand the changes to the callbacks, Close leaves.
// The Mechanical, Colors and Product tabs are left out (docs/VLASTNOSTI.md): the name is changed in the tree.

#include "NgPropertiesTabs.hpp"

#include <QColor>
#include <QString>
#include <QVector>

#include <functional>

class QPixmap;
class QWidget;

namespace cadcat {

// What the Graphic tab shows and edits. A colour that is not valid, and 0 in the other fields, is "automatic" - the look the view gives
// the element by itself. `kind` says which groups of the tab apply: body (Fill and Edges), face (Fill), plane (Fill and the lines
// of its border), axis (Lines and Curves), point (Points).
struct NgGraphicData {
    bool available = false;
    QString kind = QStringLiteral("body");
    int transparency = 0;     // 0 (opaque) to 100
    QColor fill;              // the fill of a body, face or plane; the colour of an axis or a point
    QColor edge_color;        // the lines of the edges of a body
    int line_type = 0;        // 1 to 7
    int width = 0;            // 1 to 8
    int symbol = 0;           // a point's mark, 1 to 6
};

struct NgPropertiesView {
    QString selection;                  // "Current selection"
    QVector<NgPropertyTab> tabs;        // the plain tabs, first
    bool has_mass = false;
    NgMassData mass;                    // the Mass tab (only the main body when `mass_all` is there and the box is ticked)
    bool main_body_choice = false;      // "Only main body" is offered (the part's root)
    NgMassData mass_all;                // ... and unticked
    NgGraphicData graphic;              // the Graphic tab when `available`
};

struct NgPropertiesActions {
    std::function<bool(const QString &)> rename;          // a new name from the tab with `editable_name`
    std::function<bool(const NgGraphicData &)> graphic;   // the Graphic tab as set (Apply, OK)
};

// Shows the window and returns when it is closed.
void run_properties_dialog(QWidget *parent, const NgPropertiesView &view, const NgPropertiesActions &actions);

// The window's picture, without showing it (the verification: cadcat-properties-shot <file.png> [tab]).
QPixmap render_properties_dialog(const NgPropertiesView &view, int tab);

} // namespace cadcat
