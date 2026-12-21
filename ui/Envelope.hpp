// SPDX-License-Identifier: MIT
#pragma once

// The envelope of parts however they lie in space, for a blank: the smallest box around them, or the smallest round
// bar (cylinder). Worked out from the triangles of the shapes (a mesh's own, a solid's as the view meshed it).
//
// The smallest box with a face square to a direction n: the points projected along n, the smallest rectangle around
// their 2D convex hull (rotating calipers). The directions tried are those of the largest flat areas, the principal
// axes and the model's axes; the best of them is then turned in small steps while the box gets smaller.

#include "Measure.hpp"

#include <gp_Vec.hxx>

#include <array>

namespace modeleta {

enum class EnvelopeKind { Best, Cylinder, Axes };

struct Envelope {
    bool cylinder = false;
    gp_Pnt center;
    std::array<gp_Dir, 3> axes{gp::DX(), gp::DY(), gp::DZ()};   // a box's edges, longest first; a cylinder's axis is [0]
    std::array<double, 3> size{0, 0, 0};                        // a box's edges along them; a cylinder: length, diameter
};

// The points and triangles the envelope is worked out from.
struct EnvelopeMesh {
    std::vector<gp_Pnt> points;
    std::vector<std::array<int, 3>> triangles;
};

EnvelopeMesh envelope_mesh(const std::vector<TopoDS_Shape> &shapes);

// The smallest box (cylinder false) or cylinder; all sizes 0 when there are no points.
Envelope best_envelope(const EnvelopeMesh &mesh, bool cylinder);

// The cylinder coaxial with the part's outer arc (a segment of a ring: turned as a disc, then cut). Its axis stands as
// the smallest cylinder's, its centre is that of the circle fitted to the curved outline; the smallest cylinder when
// the outline has too little of an arc.
Envelope arc_envelope(const EnvelopeMesh &mesh);

// The rows of the Measure panel: the sizes and the volume of the envelope.
std::vector<MeasureRow> envelope_rows(const Envelope &envelope);

// The lines that draw it: pairs of ends.
std::vector<std::array<gp_Pnt, 2>> envelope_lines(const Envelope &envelope);

// The envelope as a solid (the view shows it see-through); a null shape when a size is nothing.
TopoDS_Shape envelope_solid(const Envelope &envelope);

// The envelope written as a binary STL (millimetres, normals outwards); false when it is nothing or cannot be written.
bool write_envelope_stl(const Envelope &envelope, const QString &path);

// A plane put through points picked (the vertices of a mesh, which has no flat face to pick): it leans as the least
// squares through them, and lies in the middle of the band they fill, so that they stand at most half its flatness from
// it. That half is the tolerance of a distance to it. From five points on, one that stands far from the plane of the
// others (a click that missed) is left out.
struct FittedPlane {
    gp_Pnt centre;
    gp_Dir normal;
    double flatness = 0;           // the width of the band the points fill
    std::vector<gp_Pnt> points;    // those the plane lies through
    std::vector<gp_Pnt> left_out;  // those too far from the others
    double left_out_by = 0;        // how far the farthest of them stands
    bool parallel = false;         // held parallel to another plane: only its height was fitted
};

// False with fewer than three points, or with all of them on one line. `towards`: the side the normal looks to.
bool fit_plane(const std::vector<gp_Pnt> &points, const gp_Vec &towards, FittedPlane &plane);

// A plane parallel to `base` through points: in the middle of the band they fill along its normal. One point will do;
// from three on, one standing far from the others (farther than a scan's noise) is left out.
bool fit_parallel_plane(const FittedPlane &base, const std::vector<gp_Pnt> &points, FittedPlane &plane);

std::vector<MeasureRow> plane_rows(const FittedPlane &plane);
// A point to the plane: how far above or below it stands, with the tolerance the plane's flatness gives.
std::vector<MeasureRow> plane_point_rows(const FittedPlane &plane, const gp_Pnt &point);
// Two planes: the distance of a parallel one with its tolerance; else their angle, and the distance when they run
// alongside (within a degree).
std::vector<MeasureRow> plane_plane_rows(const FittedPlane &first, const FittedPlane &second);

// The plane as a rectangle a little wider than its points.
// `also`: points of another plane the rectangle is to span too (the two of a parallel pair then match).
TopoDS_Shape plane_face(const FittedPlane &plane, const std::vector<gp_Pnt> &also = {});

} // namespace modeleta
