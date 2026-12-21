// SPDX-License-Identifier: MIT
#include "Section.hpp"

#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp.hxx>

#include <algorithm>
#include <limits>

namespace modeleta {

gp_Dir normal_of(SectionPlane plane) {
    switch (plane) {
    case SectionPlane::YZ: return gp::DX();
    case SectionPlane::ZX: return gp::DY();
    case SectionPlane::XY:
    default: return gp::DZ();
    }
}

gp_Pln plane_of(const Section &section) {
    gp_Dir normal = normal_of(section.plane);
    const gp_Pnt at(gp_Vec(normal).XYZ() * section.offset);
    if (section.flip) {
        normal.Reverse();
    }
    return gp_Pln(at, normal);
}

std::pair<double, double> reach_along(const std::vector<TopoDS_Shape> &shapes, const gp_Dir &normal) {
    double low = std::numeric_limits<double>::max(), high = std::numeric_limits<double>::lowest();
    for (const TopoDS_Shape &shape : shapes) {
        Bnd_Box box;
        BRepBndLib::Add(shape, box);
        if (box.IsVoid()) {
            continue;
        }
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        for (const double x : {x0, x1}) {
            for (const double y : {y0, y1}) {
                for (const double z : {z0, z1}) {
                    const double along = gp_Vec(normal).Dot(gp_Vec(x, y, z));
                    low = std::min(low, along);
                    high = std::max(high, along);
                }
            }
        }
    }
    if (low > high) {
        return {-100.0, 100.0};   // nothing shown: a range to move in all the same
    }
    return {low, high};
}

TopoDS_Shape section_edges(const std::vector<TopoDS_Shape> &shapes, const gp_Pln &plane) {
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    bool any = false;
    for (const TopoDS_Shape &shape : shapes) {
        BRepAlgoAPI_Section cut(shape, plane, true);
        if (!cut.IsDone()) {
            continue;
        }
        for (TopExp_Explorer edges(cut.Shape(), TopAbs_EDGE); edges.More(); edges.Next()) {
            builder.Add(all, edges.Current());
            any = true;
        }
    }
    return any ? TopoDS_Shape(all) : TopoDS_Shape();
}

} // namespace modeleta
