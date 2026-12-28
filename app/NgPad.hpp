#pragma once

// SPDX-License-Identifier: MIT
//
// What a Pad Definition says (the classic dialog: first and second limit, profile, thick, mirrored extent,
// reverse direction) and how the kernel's extrude is asked for it, and back: the settings an existing
// Pad's definition stands for (double-click on the Pad in the tree edits it). Pure: the dialog (NgPadDialog)
// fills the settings, this turns them into the `extent`, `flip` and `thin` of the kernel's extrude definition.

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

namespace cadcat {

// One limit of the Pad: a length, up to the next body, up to the last one, or up to a plane or a surface
// (a face), the last two with an offset (+ past it, - short of it).
struct NgPadLimit {
    enum class Kind { Dimension, UpToNext, UpToLast, UpToPlane, UpToSurface };

    Kind kind = Kind::Dimension;
    double length = 0.0;     // mm, for Dimension
    QJsonObject object;      // the kernel's <object> a plane or a surface limit refers to
    double offset = 0.0;     // mm, for a plane or a surface
    double taper = 0.0;      // degrees: a positive one narrows the profile as it goes, a negative one widens it
};

struct NgPadSettings {
    NgPadSettings() { first.length = 20.0; }

    NgPadLimit first;
    NgPadLimit second;               // length 0: no second limit
    bool mirrored = false;           // the second limit is the first's: the same on the other side
    bool reverse = false;            // Reverse Direction
    bool thick = false;              // Thin Pad: walls along the profile instead of the region
    double thickness1 = 1.0;
    double thickness2 = 0.0;
    bool neutral_fiber = false;      // the wall centred on the profile, Thickness1 in all
    bool reverse_side = false;       // Reverse Side: the wall on the other side of the profile
    QString profile;                 // the sketch (its uid)
    QString next_body;               // the body "Up to next" reaches (the one the Pad joins), "" when there is none
};

// The kernel's `extent` of the extrude.
QJsonObject pad_extent(const NgPadSettings &settings);

// The kernel's `thin` of the extrude; empty when the Pad is not thick.
QJsonObject pad_thin(const NgPadSettings &settings);

// The regions of a sketch the Pad raises, from the kernel's `regions` (each with its `key` and `loops`: the outer
// boundary first, then its holes). A closed profile inside another is a hole, as in classic CAD: regions are filled and
// emptied by turns, going inwards (a plate, the hole in it, the island in the hole ...). A region the kernel gives
// as a bare key has no loops to judge by and is taken.
// `entities` (the sketch's own, when known) lets a region that touches the face's edges but lies inside a drawn closed curve count as drawn.
QStringList pad_region_keys(const QJsonArray &regions, const QJsonArray &entities = QJsonArray());

// Whether a sketch (the kernel's `sketch` answer) draws only open lines: curves that enclose nothing, of their own or
// with the edges of the face the sketch stands on. Such a profile gives a Pad only as a wall (Thick).
bool pad_profile_open(const QJsonObject &sketch);

// The ends of a sketch's curves that meet no other curve's end (its 2D places): where an open profile is open.
QVector<QPointF> pad_open_ends(const QJsonObject &sketch);

// The settings an extrude's definition stands for; `parameters` are the model's numbers by name (the kernel
// keeps a Pad's length as a parameter, `"distance": "d3"`).
NgPadSettings pad_settings_of(const QJsonObject &definition, const QHash<QString, double> &parameters);

} // namespace cadcat
