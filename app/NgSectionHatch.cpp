// SPDX-License-Identifier: MIT
// The hatch over a section's cut faces, taken from Mitcad (app/view/SectionHatch.cpp, MIT, (c) 2026 MitCad contributors).
#include "NgSectionHatch.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <utility>
#include <vector>

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

namespace cadcat {

namespace {

TopoDS_Shape mitcad_hatch(const TopoDS_Shape& caps, const gp_Ax3& plane, bool mirrored, double spacing) {
  if (caps.IsNull()) {
    return TopoDS_Shape();
  }
  Bnd_Box box;
  BRepBndLib::Add(caps, box, false);
  if (box.IsVoid()) {
    return TopoDS_Shape();
  }
  const double size = std::sqrt(box.SquareExtent());
  if (!(size > 0.0) || !std::isfinite(size)) {
    return TopoDS_Shape();
  }
  // One spacing for every face (mitcad#5023): the section's, else the
  // caps' own; never so fine that the lines could not be counted.
  if (!(spacing > 0.0) || !std::isfinite(spacing)) {
    spacing = size / 150.0;
  }
  spacing = std::max(spacing, size / 2000.0);
  const gp_Vec x(plane.XDirection());
  const gp_Vec y(plane.YDirection());
  const gp_Vec along = mirrored ? (x - y) / std::sqrt(2.0) : (x + y) / std::sqrt(2.0);
  const gp_Vec across = mirrored ? (x + y) / std::sqrt(2.0) : (x - y) / std::sqrt(2.0);
  const gp_Pnt origin = plane.Location();
  TopoDS_Compound lines;
  BRep_Builder builder;
  builder.MakeCompound(lines);
  bool any = false;
  // Caps of meshed clips (mitcad#4530): a face without a triangulation
  // among them is one the view's mesher failed on or gave up on, which the
  // view does not draw; it gets no lines and is not meshed here (that
  // could take without end, on the UI thread when the view hatches).
  bool meshedCaps = false;
  for (TopExp_Explorer faces(caps, TopAbs_FACE); faces.More() && !meshedCaps; faces.Next()) {
    TopLoc_Location location;
    meshedCaps = !BRep_Tool::Triangulation(TopoDS::Face(faces.Current()), location).IsNull();
  }
  for (TopExp_Explorer faces(caps, TopAbs_FACE); faces.More(); faces.Next()) {
    const TopoDS_Face& face = TopoDS::Face(faces.Current());
    // Per line k at (k + 0.5) * spacing across: its pieces along, from every
    // triangle of the face it crosses. The triangles' nodes are read in the
    // plane's own coordinates (across, along); their distance from the
    // plane is left out, so that the lines lie in the plane whatever the
    // mesh's rounding.
    std::map<long, std::vector<std::pair<double, double>>> pieces;
    TopLoc_Location location;
    occ::handle<Poly_Triangulation> mesh = BRep_Tool::Triangulation(face, location);
    if (mesh.IsNull()) {
      if (meshedCaps) {
        continue;
      }
      BRepMesh_IncrementalMesh(face, size * 1e-3, false, 0.5);
      mesh = BRep_Tool::Triangulation(face, location);
      if (mesh.IsNull()) {
        continue;
      }
    }
    const gp_Trsf toModel = location.Transformation();
    for (int t = 1; t <= mesh->NbTriangles(); ++t) {
      int nodes[3];
      mesh->Triangle(t).Get(nodes[0], nodes[1], nodes[2]);
      double s[3];
      double u[3];
      for (int i = 0; i < 3; ++i) {
        const gp_Vec p(origin, mesh->Node(nodes[i]).Transformed(toModel));
        s[i] = p.Dot(across) / spacing - 0.5;
        u[i] = p.Dot(along);
      }
      const auto first = static_cast<long>(std::ceil(std::min({s[0], s[1], s[2]})));
      const auto last = static_cast<long>(std::floor(std::max({s[0], s[1], s[2]})));
      for (long k = first; k <= last; ++k) {
        double low = std::numeric_limits<double>::max();
        double high = -low;
        for (int i = 0; i < 3; ++i) {
          const int j = (i + 1) % 3;
          const double a = s[i] - static_cast<double>(k);
          const double b = s[j] - static_cast<double>(k);
          if ((a < 0.0 && b < 0.0) || (a > 0.0 && b > 0.0) || a == b) {
            continue;
          }
          const double at = u[i] + (u[j] - u[i]) * a / (a - b);
          low = std::min(low, at);
          high = std::max(high, at);
        }
        if (high > low) {
          pieces[k].emplace_back(low, high);
        }
      }
    }
    // Each line's pieces joined where they meet (neighbouring triangles).
    for (auto& [k, spans] : pieces) {
      std::sort(spans.begin(), spans.end());
      const gp_Pnt base = origin.Translated(across * ((static_cast<double>(k) + 0.5) * spacing));
      const double gap = size * 1e-9;
      for (std::size_t i = 0; i < spans.size();) {
        double end = spans[i].second;
        std::size_t next = i + 1;
        while (next < spans.size() && spans[next].first <= end + gap) {
          end = std::max(end, spans[next].second);
          ++next;
        }
        if (end - spans[i].first > gap) {
          builder.Add(lines, BRepBuilderAPI_MakeEdge(base.Translated(along * spans[i].first),
                                                     base.Translated(along * end))
                                 .Edge());
          any = true;
        }
        i = next;
      }
    }
  }
  return any ? TopoDS_Shape(lines) : TopoDS_Shape();
}

}   // namespace

TopoDS_Shape section_hatch(const TopoDS_Shape &caps, const gp_Ax3 &plane, double spacing) {
    return mitcad_hatch(caps, plane, false, spacing);
}

}   // namespace cadcat
