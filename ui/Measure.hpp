// SPDX-License-Identifier: MIT
#pragma once

// What the Measure tool says (docs/PROHLIZEC.md, "Měření v Modeletě"), worked out from the shapes picked, without a
// window: OpenCASCADE geometry in the model's place (millimetres, degrees). One picked shape gives its own sizes, two
// give how they stand to each other - the minimum, centre-to-centre and maximum distance, the angle, dX dY dZ.
// The view draws a result's line from `from` to `to`.

#include <QString>

#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <optional>
#include <vector>

namespace modeleta {

// What a pick may take (the panel's filter): Auto takes a point before an edge before a face.
enum class PickFilter { Auto, Face, Edge, Vertex, Body };

struct MeasureRow {
    QString name;    // "Minimum distance"
    QString value;   // "104.000 mm", formatted by QLocale's default
    std::optional<gp_Pnt> from;   // the line the view draws for it, when it has one
    std::optional<gp_Pnt> to;
    // The length of a curve: points along it. The view then draws the curve itself with the value at its middle, not the
    // straight line from `from` to `to` (which would read as the chord).
    std::vector<gp_Pnt> along = {};
};

// "Face (cylinder, D 16.000 mm)": what a picked shape is, for the chips of the panel.
QString describe(const TopoDS_Shape &shape);

// The rows for the shapes picked: one shape its own, two the relation (then nothing of their own), three points the
// angle at the second and the circle through them. `onto`: the normal of the plane the relation is also projected on
// (Projected On: XY, YZ, ZX): the distance in the plane and the one across it.
std::vector<MeasureRow> measure(const std::vector<TopoDS_Shape> &picked, std::optional<gp_Dir> onto = std::nullopt);

// How the picks are measured (the panel's choices).
struct MeasureOptions {
    std::optional<gp_Dir> onto;   // Projected On: 0 X, as the panel gives it (gp::DX, DY, DZ: the frame's own axes)
    // Measured to: the faces and edges as they are (false), or what they stand for (true) - a planar face's infinite
    // plane, a cylinder's or a cone's axis, a sphere's or a circle's centre, a straight edge's infinite line.
    bool ideal = false;
    // The axis system the coordinates, dX dY dZ, the projection planes and the box are given in; none: the absolute one.
    std::optional<gp_Ax3> frame;
};
std::vector<MeasureRow> measure(const std::vector<TopoDS_Shape> &picked, const MeasureOptions &options);

// The box around the shapes along the axes of `frame` (the absolute ones when none): its three sizes and its lowest and
// highest corner in the frame's coordinates; `corners` gets its eight corners in the model (the view draws its edges:
// 0-1, 1-3, 3-2, 2-0 the bottom, 4-5, 5-7, 7-6, 6-4 the top, i and i+4 the uprights; bit 0 X, bit 1 Y, bit 2 Z).
std::vector<MeasureRow> bounding_box(const std::vector<TopoDS_Shape> &shapes, const std::optional<gp_Ax3> &frame,
                                     std::vector<gp_Pnt> *corners = nullptr);

// A length or an angle as the rows show it: three decimals, the locale's decimal mark.
QString mm(double value);
QString degrees(double value);

} // namespace modeleta
