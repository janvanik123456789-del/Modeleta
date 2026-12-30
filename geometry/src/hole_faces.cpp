// SPDX-License-Identifier: MIT
#include "mitcad/geometry/hole_faces.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <stdexcept>

#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <gp_Ax1.hxx>
#include <gp_Lin.hxx>

#include "util.hpp"

namespace mitcad::geometry {
namespace {

constexpr double kAlong = 1.0e-4;   // radians, and mm off the axis: faces of one hole

// The axis of a surface of revolution.
std::optional<gp_Ax1> axis_of(const BRepAdaptor_Surface& surface) {
  switch (surface.GetType()) {
    case GeomAbs_Cylinder:
      return surface.Cylinder().Axis();
    case GeomAbs_Cone:
      return surface.Cone().Axis();
    case GeomAbs_Torus:
      return surface.Torus().Axis();
    default:
      return std::nullopt;
  }
}

bool on_axis(const gp_Pnt& point, const gp_Ax1& axis) { return gp_Lin(axis).Distance(point) < kAlong * 10.0; }

bool same_line(const gp_Ax1& a, const gp_Ax1& b) {
  return a.Direction().IsParallel(b.Direction(), kAlong) && on_axis(a.Location(), b);
}

// Whether the material lies away from the axis: the face's outward normal
// points towards it, at the middle of the face.
bool is_concave(const TopoDS_Face& face, const gp_Ax1& axis) {
  double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
  BRepTools::UVBounds(face, u0, u1, v0, v1);
  const BRepAdaptor_Surface surface(face);
  gp_Pnt point;
  gp_Vec du, dv;
  surface.D1(0.5 * (u0 + u1), 0.5 * (v0 + v1), point, du, dv);
  gp_Vec normal = du.Crossed(dv);
  if (face.Orientation() == TopAbs_REVERSED) {
    normal.Reverse();
  }
  const gp_Vec from_axis(axis.Location(), point);
  const gp_Vec along(axis.Direction());
  const gp_Vec radial = from_axis - along * from_axis.Dot(along);
  return normal.Dot(radial) < 0.0;
}

} // namespace

HoleFaces hole_faces(const Shape& body, int seed, const std::vector<int>& stop) {
  return detail::run("hole faces", [&] {
    if (seed < 0 || seed >= body.face_count()) {
      throw std::invalid_argument("the body has no such face");
    }
    // The faces next to each face (seams and degenerate edges join none).
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> of_edge;
    TopExp::MapShapesAndUniqueAncestors(body.occt(), TopAbs_EDGE, TopAbs_FACE, of_edge);
    const auto neighbours = [&](int f) {
      std::set<int> next;
      for (TopExp_Explorer e(body.face(f), TopAbs_EDGE); e.More(); e.Next()) {
        if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current())) || !of_edge.Contains(e.Current())) {
          continue;
        }
        for (const TopoDS_Shape& other : of_edge.FindFromKey(e.Current())) {
          const int index = body.face_index(TopoDS::Face(other));
          if (index >= 0 && index != f) {
            next.insert(index);
          }
        }
      }
      return next;
    };
    // A wall of a hole, and the axis it goes round.
    const auto wall = [&](int f) -> std::optional<gp_Ax1> {
      const std::optional<gp_Ax1> axis = axis_of(BRepAdaptor_Surface(body.face(f)));
      return axis && is_concave(body.face(f), *axis) ? axis : std::nullopt;
    };
    const std::set<int> stopped(stop.begin(), stop.end());

    // The axis: the seed's, or for a flat bottom or step the wall's round it.
    std::optional<gp_Ax1> axis = wall(seed);
    if (!axis && BRepAdaptor_Surface(body.face(seed)).GetType() == GeomAbs_Plane) {
      const gp_Dir normal = BRepAdaptor_Surface(body.face(seed)).Plane().Axis().Direction();
      std::optional<gp_Ax1> first;
      bool all = true;
      for (const int n : neighbours(seed)) {
        const std::optional<gp_Ax1> round = wall(n);
        all = all && round && round->Direction().IsParallel(normal, kAlong) && (!first || same_line(*first, *round));
        if (round && !first) {
          first = round;
        }
      }
      if (all) {
        axis = first;
      }
    }

    std::set<int> taken{seed};
    if (axis) {
      const auto coaxial_wall = [&](int f) {
        const std::optional<gp_Ax1> own = wall(f);
        return own && same_line(*own, *axis);
      };
      // A step or a bottom: a plane square to the axis with nothing round it
      // but walls of this hole.
      const auto floor = [&](int f) {
        const BRepAdaptor_Surface surface(body.face(f));
        if (surface.GetType() != GeomAbs_Plane ||
            !surface.Plane().Axis().Direction().IsParallel(axis->Direction(), kAlong)) {
          return false;
        }
        const std::set<int> round = neighbours(f);
        return !round.empty() && std::all_of(round.begin(), round.end(), coaxial_wall);
      };
      std::vector<int> queue{seed};
      for (std::size_t i = 0; i < queue.size(); ++i) {
        for (const int n : neighbours(queue[i])) {
          if (taken.count(n) == 0 && stopped.count(n) == 0 && (coaxial_wall(n) || floor(n))) {
            taken.insert(n);
            queue.push_back(n);
          }
        }
      }
    }

    HoleFaces found;
    found.faces.assign(taken.begin(), taken.end());
    std::set<int> round;
    for (const int f : taken) {
      for (const int n : neighbours(f)) {
        if (taken.count(n) == 0) {
          round.insert(n);
        }
      }
    }
    found.into.assign(round.begin(), round.end());
    return found;
  });
}

} // namespace mitcad::geometry
