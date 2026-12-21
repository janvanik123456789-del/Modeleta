// SPDX-License-Identifier: MIT
#pragma once

// The section of the new GUI (docs/PROHLIZEC.md, step 4), worked out without a window: the plane a section stands on
// (XY, YZ or ZX moved along its normal, the side kept turned round or not), how far it can move over the model, and
// the curves it cuts out of the bodies - real edges, so that the measuring can pick them.

#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>

#include <utility>
#include <vector>

namespace modeleta {

enum class SectionPlane { XY, YZ, ZX };

struct Section {
    SectionPlane plane = SectionPlane::XY;
    double offset = 0.0;   // along the plane's normal, from the origin (mm)
    bool flip = false;     // keep the other side
    bool hatch = true;     // the cut faces hatched
};

// The normal of the plane (the side it keeps is the one it points away from, turned round by flip).
gp_Dir normal_of(SectionPlane plane);
// The plane itself, its normal pointing to the side that is cut away.
gp_Pln plane_of(const Section &section);
// How far along the normal the shapes reach: the range the offset is useful in.
std::pair<double, double> reach_along(const std::vector<TopoDS_Shape> &shapes, const gp_Dir &normal);
// The edges the plane cuts out of the shapes, as one compound (null when it cuts nothing).
TopoDS_Shape section_edges(const std::vector<TopoDS_Shape> &shapes, const gp_Pln &plane);

} // namespace modeleta
