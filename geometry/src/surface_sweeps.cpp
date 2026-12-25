// SPDX-License-Identifier: MIT
#include "mitcad/geometry/surface_sweeps.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepLib.hxx>
#include <Geom_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <GeomFill.hxx>
#include <Geom_BezierCurve.hxx>
#include <BRepFill.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <BSplCLib.hxx>
#include <Standard_Failure.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <GeomConvert.hxx>
#include <ShapeBuild_Edge.hxx>
#include <ShapeFix_ShapeTolerance.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <TopoDS_Vertex.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <NCollection_HSequence.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopoDS_Solid.hxx>
#include <BRepExtrema_SupportType.hxx>
#include <gp_Pln.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopExp.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepAlgoAPI_Check.hxx>
#include <TopoDS_Face.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <BRepOffsetAPI_MakeDraft.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <Approx_ParametrizationType.hxx>
#include <gp_Quaternion.hxx>
#include <GeomAPI_PointsToBSplineSurface.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <NCollection_Array2.hxx>
#include <math_Vector.hxx>
#include <math_Matrix.hxx>
#include <math_Gauss.hxx>
#include <BRepAdaptor_CompCurve.hxx>
#include <Approx_Curve3d.hxx>
#include <BRepProj_Projection.hxx>
#include <ElSLib.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Geom2d_Line.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Curve.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_Surface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Wire.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gp_Vec2d.hxx>

#include "history.hpp"
#include "loft_merge.hpp"
#include "sheet_edges.hpp"
#include "spine.hpp"
#include "sweep.hpp"
#include "util.hpp"

namespace mitcad::geometry {
namespace {

constexpr double kFullTurn = 6.28318530717958647692;

// A chain's wire and the curve each of its edges comes from.
struct ChainWire {
  TopoDS_Wire wire;
  std::vector<std::pair<TopoDS_Edge, std::string>> edges;
};

gp_Pnt middle_of(const TopoDS_Edge& edge) {
  const BRepAdaptor_Curve curve(edge);
  return curve.Value((curve.FirstParameter() + curve.LastParameter()) / 2.0);
}

// The chain's curves joined into a wire. The wire maker may copy an edge
// to join it: each edge of the wire is the curve whose middle is nearest
// to its own.
ChainWire chain_wire(const Path& chain) {
  if (chain.empty()) {
    throw std::invalid_argument("a chain has no curves");
  }
  BRepBuilderAPI_MakeWire make;
  std::vector<std::pair<gp_Pnt, std::string>> middles;
  for (const PathCurve& piece : chain) {
    const TopoDS_Edge edge = detail::model_edge(piece.curve);
    make.Add(edge);
    if (!make.IsDone()) {
      throw std::invalid_argument(placed_error("a curve does not join the curve before it",
                                               "curve " + piece.name + " does not join the curve before it"));
    }
    middles.emplace_back(middle_of(edge), piece.name);
  }
  ChainWire result;
  result.wire = make.Wire();
  for (TopExp_Explorer it(result.wire, TopAbs_EDGE); it.More(); it.Next()) {
    const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
    const gp_Pnt middle = middle_of(edge);
    double best = std::numeric_limits<double>::infinity();
    std::string name;
    for (const auto& [point, curve] : middles) {
      const double d = point.Distance(middle);
      if (d < best) {
        best = d;
        name = curve;
      }
    }
    result.edges.emplace_back(edge, name);
  }
  return result;
}

// An end of an edge of an open chain: the edge's place in the wire's
// order, whether it is the edge's end along the wire (else its start),
// whether that is its last parameter, and its point.
struct ChainEnd {
  std::size_t edge = 0;
  bool wire_end = false;
  bool at_last = false;
  gp_Pnt point;
  bool exact = false; // the end of a line: a sketch's own point
};

// The edges of a wire in its order.
std::vector<TopoDS_Edge> ordered_edges(const TopoDS_Wire& wire) {
  std::vector<TopoDS_Edge> ordered;
  for (BRepTools_WireExplorer it(wire); it.More(); it.Next()) {
    ordered.push_back(it.Current());
  }
  return ordered;
}

// Both ends of each edge of an open chain's wire, in the wire's order:
// the chain's start first, its end last, and between them the ends that
// meet at its inner joints (mitcad#2600).
std::vector<ChainEnd> chain_ends(const TopoDS_Wire& wire) {
  const std::vector<TopoDS_Edge> ordered = ordered_edges(wire);
  if (ordered.empty()) {
    throw std::invalid_argument("a chain has no curves");
  }
  const auto end = [](const TopoDS_Edge& edge, std::size_t index, bool start) {
    ChainEnd result;
    result.edge = index;
    result.wire_end = !start;
    double first = 0.0;
    double last = 0.0;
    const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(edge, first, last);
    // Along the wire a reversed edge starts at its last parameter.
    result.at_last = (edge.Orientation() == TopAbs_REVERSED) == start;
    result.point = curve->Value(result.at_last ? last : first);
    occ::handle<Geom_Curve> basis = curve;
    if (const occ::handle<Geom_TrimmedCurve> trimmed = occ::down_cast<Geom_TrimmedCurve>(basis)) {
      basis = trimmed->BasisCurve();
    }
    result.exact = !occ::down_cast<Geom_Line>(basis).IsNull();
    return result;
  };
  std::vector<ChainEnd> ends;
  for (std::size_t k = 0; k < ordered.size(); ++k) {
    ends.push_back(end(ordered[k], k, true));
    ends.push_back(end(ordered[k], k, false));
  }
  return ends;
}

// The edge with the end at its last parameter (else its first) moved
// exactly onto `target`, the rest of it as it was: a B-spline whose pole
// there is the point (a line's own straight edge to it).
TopoDS_Edge edge_ending_at(const TopoDS_Edge& edge, bool at_last, const gp_Pnt& target) {
  double first = 0.0;
  double last = 0.0;
  const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(edge, first, last);
  occ::handle<Geom_BSplineCurve> spline =
      GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(curve, first, last));
  spline->SetPole(at_last ? spline->NbPoles() : 1, target);
  BRepBuilderAPI_MakeEdge maker(spline);
  if (!maker.IsDone()) {
    throw std::runtime_error("the sections could not be lofted");
  }
  TopoDS_Edge result = maker.Edge();
  result.Orientation(edge.Orientation());
  return result;
}

// Open sections whose ends meet (within the loft's tolerance) made to meet
// exactly (mitcad#2584): a fan's sections from one point. A sketch arc's
// end is its circle's point at an angle, a rounding off the sketch's point
// (7e-15 mm on Windows), and the loft then joins the ends by a side edge
// that long on a surface that does not quite collapse there. Each meeting
// is moved onto one point (a line's end where one ends there, those being
// the sketch's own points), so the loft's side there has no length at all
// and its surface collapses to the point (made a degenerated edge by
// with_meeting_points). Sections that meet at an inner joint of each
// (rails meeting between the strip's ends, mitcad#2600: two arcs through
// a point and two lines through one above it, the loft's two faces fans
// meeting there) are joined the same way at that joint, the ends of both
// edges there moved, and the loft's side between the faces is the edge
// of no length made degenerated. Whether any ends meet.
bool join_meeting_ends(std::vector<ChainWire>& wires, double tolerance) {
  // Every edge end of every wire, and the wire it is in.
  std::vector<ChainEnd> ends;
  std::vector<std::size_t> wire_of;
  for (std::size_t i = 0; i < wires.size(); ++i) {
    for (const ChainEnd& end : chain_ends(wires[i].wire)) {
      ends.push_back(end);
      wire_of.push_back(i);
    }
  }
  // The ends of each wire's edges to move, and where to.
  std::vector<std::vector<std::pair<std::size_t, std::pair<bool, gp_Pnt>>>> moves(wires.size());
  std::vector<bool> taken(ends.size(), false);
  bool any = false;
  bool met = false;
  for (std::size_t k = 0; k < ends.size(); ++k) {
    if (taken[k]) {
      continue;
    }
    // The ends at this point: those of other wires, and the end of the
    // edge beside it in its own wire at an inner joint.
    std::vector<std::size_t> meeting{k};
    bool across = false;
    for (std::size_t m = k + 1; m < ends.size(); ++m) {
      if (!taken[m] && ends[k].point.Distance(ends[m].point) <= tolerance) {
        meeting.push_back(m);
        across = across || wire_of[m] != wire_of[k];
      }
    }
    if (!across) {
      continue;
    }
    met = true;
    gp_Pnt target = ends[meeting.front()].point;
    for (const std::size_t m : meeting) {
      taken[m] = true;
    }
    for (const std::size_t m : meeting) {
      if (ends[m].exact) {
        target = ends[m].point;
        break;
      }
    }
    for (const std::size_t m : meeting) {
      ChainEnd& end = ends[m];
      if (end.point.X() == target.X() && end.point.Y() == target.Y() && end.point.Z() == target.Z()) {
        continue;
      }
      end.point = target;
      moves[wire_of[m]].push_back({end.edge, {end.wire_end, target}});
      any = true;
    }
  }
  if (!any) {
    return met;
  }
  for (std::size_t i = 0; i < wires.size(); ++i) {
    if (moves[i].empty()) {
      continue;
    }
    // The edges in the wire's order, those at a moved end replaced.
    std::vector<TopoDS_Edge> ordered = ordered_edges(wires[i].wire);
    for (const auto& [index, move] : moves[i]) {
      const auto& [at_wire_end, target] = move;
      TopoDS_Edge& edge = ordered[index];
      const bool reversed = edge.Orientation() == TopAbs_REVERSED;
      // An edge's start along the wire is its first parameter unless
      // reversed.
      edge = edge_ending_at(edge, at_wire_end != reversed, target);
    }
    std::vector<std::pair<gp_Pnt, std::string>> middles;
    for (const auto& [edge, name] : wires[i].edges) {
      middles.emplace_back(middle_of(edge), name);
    }
    BRepBuilderAPI_MakeWire make;
    for (const TopoDS_Edge& edge : ordered) {
      make.Add(edge);
      if (!make.IsDone()) {
        throw std::runtime_error("the sections could not be lofted");
      }
    }
    ChainWire joined;
    joined.wire = make.Wire();
    for (TopExp_Explorer it(joined.wire, TopAbs_EDGE); it.More(); it.Next()) {
      const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
      const gp_Pnt middle = middle_of(edge);
      double best = std::numeric_limits<double>::infinity();
      std::string name;
      for (const auto& [point, curve] : middles) {
        const double d = point.Distance(middle);
        if (d < best) {
          best = d;
          name = curve;
        }
      }
      joined.edges.emplace_back(edge, name);
    }
    wires[i] = std::move(joined);
  }
  return met;
}

// The loft's side where open sections meet, an edge of no length on a
// surface that collapses to the point there, made the degenerated edge of
// one vertex that the point is (mitcad#2584): the offset of a thicken
// leaves out a degenerated edge's point where it checks the surface's
// normals, which the collapsed side has none of, and builds the offset
// face's apex from it. The faces are those of the loft, repaired.
TopoDS_Shape with_meeting_points(const TopoDS_Shape& loft, std::vector<std::pair<TopoDS_Shape, std::string>>& named) {
  ShapeFix_Shape fix(loft);
  fix.SetPrecision(Precision::Confusion());
  fix.SetMaxTolerance(1.0e-5);
  fix.FixWireTool()->ModifyTopologyMode() = true;
  fix.Perform();
  const TopoDS_Shape result = fix.Shape();
  if (result.IsNull()) {
    return loft;
  }
  std::vector<std::pair<TopoDS_Shape, std::string>> renamed;
  for (const auto& [face, name] : named) {
    for (TopExp_Explorer it(fix.Context()->Apply(face), TopAbs_FACE); it.More(); it.Next()) {
      renamed.emplace_back(it.Current(), name);
    }
  }
  named = std::move(renamed);
  return result;
}

// The wire moved by `trsf`, with the curves of its edges.
ChainWire moved(const ChainWire& chain, const gp_Trsf& trsf) {
  BRepBuilderAPI_Transform transform(chain.wire, trsf, true);
  ChainWire result;
  result.wire = TopoDS::Wire(transform.Shape());
  for (const auto& [edge, name] : chain.edges) {
    result.edges.emplace_back(TopoDS::Edge(transform.ModifiedShape(edge)), name);
  }
  return result;
}

// Faces of swept parts and their names, gathered into one surface body.
class SheetParts {
public:
  void add(const TopoDS_Shape& part) { m_parts.push_back(part); }
  // The faces `operation` generated from the chain's edges are named after
  // their curves.
  void name(BRepBuilderAPI_MakeShape& operation, const std::string& feature, const ChainWire& chain) {
    for (const auto& [edge, curve] : chain.edges) {
      for (const TopoDS_Shape& face : operation.Generated(edge)) {
        if (face.ShapeType() == TopAbs_FACE) {
          m_names.emplace_back(face, face_name(feature, "side", curve));
        }
      }
    }
  }
  void name(const TopoDS_Shape& face, const std::string& name) { m_names.emplace_back(face, name); }

  ShapePtr shape(const char* what) const {
    if (m_parts.empty()) {
      throw std::invalid_argument(std::string(what) + ": nothing to sweep");
    }
    TopoDS_Shape result = m_parts.front();
    if (m_parts.size() > 1) {
      BRep_Builder builder;
      TopoDS_Compound all;
      builder.MakeCompound(all);
      for (const TopoDS_Shape& part : m_parts) {
        builder.Add(all, part);
      }
      result = all;
    }
    detail::FaceNamer namer(result);
    for (const auto& [face, name] : m_names) {
      if (namer.contains(face)) {
        namer.add(face, name);
      }
    }
    namer.finish();
    ShapePtr sheet = namer.shape();
    detail::require_valid(sheet->occt(), what);
    return sheet;
  }

private:
  std::vector<TopoDS_Shape> m_parts;
  std::vector<std::pair<TopoDS_Shape, std::string>> m_names;
};

// Whether a face name is "<feature>:<role>" with a key or pieces.
bool has_role(const std::string& name, const std::string& feature, const std::vector<std::string>& roles) {
  for (const std::string& role : roles) {
    const std::string prefix = feature + ":" + role;
    if (name.compare(0, prefix.size(), prefix) == 0 &&
        (name.size() == prefix.size() || name[prefix.size()] == '(' || name[prefix.size()] == '#')) {
      return true;
    }
  }
  return false;
}

// The pipe shell of a chain along a spine starting at its section, in the
// orientation's mode.
TopoDS_Shape pipe_of(const ChainWire& chain, const TopoDS_Wire& spine, const Path& path,
                     SweepOrientation orientation, SheetParts& parts, const std::string& feature) {
  BRepOffsetAPI_MakePipeShell pipe(spine);
  pipe.SetTolerance(1.0e-4, 1.0e-4, 1.0e-2);
  if (orientation == SweepOrientation::Parallel) {
    pipe.SetMode(gp_Ax2(gp::Origin(), gp::DZ(), gp::DX()));
  } else {
    const detail::Spine measured(spine);
    const detail::PipeMode mode = detail::perpendicular_mode(measured, path);
    if (mode.kind == detail::PipeMode::Kind::Binormal) {
      pipe.SetMode(mode.binormal);
    } else if (const std::optional<detail::PipeMode> carried = detail::carried_mode(measured)) {
      // (mitcad#3489) Along a smooth open path in no plane that runs
      // straight at a point, the frames carried along it, as a solid
      // sweep's.
      detail::set_mode(pipe, *carried);
    } else {
      pipe.SetMode(false);
    }
  }
  // Mitred from a turn of 1e-4 rad on, as the pipes' mitres (port patch 1662).
  pipe.SetTransitionMode(BRepBuilderAPI_RightCorner, 1.0e-4);
  pipe.Add(chain.wire, false, false);
  detail::build(pipe);
  if (!pipe.IsDone()) {
    throw std::runtime_error("the curves could not be swept along the path");
  }
  parts.name(pipe, feature, chain);
  return pipe.Shape();
}

} // namespace

ShapePtr open_faces(const Shape& shape, const std::string& feature, const std::vector<std::string>& roles) {
  return detail::run("surface walls", [&] {
    const auto kept = [&](const TopoDS_Shape& face) {
      const NameList& names = shape.names_of_face(face);
      return std::none_of(names.begin(), names.end(),
                          [&](const std::string& name) { return has_role(name, feature, roles); });
    };
    BRep_Builder builder;
    std::vector<TopoDS_Shape> parts;
    std::vector<Shape::NamedFace> named;
    ShapeMap placed;
    for (TopExp_Explorer s(shape.occt(), TopAbs_SHELL); s.More(); s.Next()) {
      TopoDS_Shell shell;
      builder.MakeShell(shell);
      int count = 0;
      for (TopExp_Explorer f(s.Current(), TopAbs_FACE); f.More(); f.Next()) {
        placed.Add(f.Current());
        if (!kept(f.Current())) {
          continue;
        }
        builder.Add(shell, f.Current());
        named.push_back({f.Current(), shape.names_of_face(f.Current())});
        ++count;
      }
      if (count > 0) {
        shell.Closed(BRep_Tool::IsClosed(shell));
        parts.push_back(shell);
      }
    }
    // Faces outside shells stay as they are.
    for (TopExp_Explorer f(shape.occt(), TopAbs_FACE); f.More(); f.Next()) {
      if (!placed.Contains(f.Current()) && kept(f.Current())) {
        parts.push_back(f.Current());
        named.push_back({f.Current(), shape.names_of_face(f.Current())});
      }
    }
    if (parts.empty()) {
      throw std::invalid_argument("surface walls: no faces are left");
    }
    TopoDS_Shape result = parts.front();
    if (parts.size() > 1) {
      TopoDS_Compound all;
      builder.MakeCompound(all);
      for (const TopoDS_Shape& part : parts) {
        builder.Add(all, part);
      }
      result = all;
    }
    return std::make_shared<Shape>(result, named);
  });
}

namespace {

const char* const kWallsCross = "surface extrusion: with this draft angle the walls would cross each other; ";

// A wall leaning towards a curve's centre of curvature meets itself once it has moved in by the radius (a circle closes
// into the tip of a cone there): further than that is refused, with the longest length that still works. `walls` is the
// draft as built, which tells the side each point of the chain leans to.
void check_curvature(const ChainWire& chain, const gp_Dir& direction, double length, double taper,
                     const TopoDS_Shape& walls) {
  const double slope = std::tan(std::abs(taper));
  const double probe = length * 1.0e-3;
  for (const auto& [edge, name] : chain.edges) {
    const BRepAdaptor_Curve along(edge);
    for (int k = 1; k < 24; ++k) {
      const double at = along.FirstParameter() + (along.LastParameter() - along.FirstParameter()) * k / 24.0;
      gp_Pnt point;
      gp_Vec first, second;
      along.D2(at, point, first, second);
      const double speed = first.Magnitude();
      if (speed < 1.0e-9) {
        continue;
      }
      // The curvature, towards the centre, seen along the direction.
      const gp_Vec tangent = first / speed;
      gp_Vec bend = (second - tangent * second.Dot(tangent)) / (speed * speed);
      bend -= gp_Vec(direction) * bend.Dot(gp_Vec(direction));
      const double curvature = bend.Magnitude();
      const gp_Vec side = tangent.Crossed(gp_Vec(direction));
      if (curvature < 1.0e-9 || side.Magnitude() < 1.0e-6) {
        continue;
      }
      const gp_Vec across = side.Normalized() * (probe * slope);
      const auto off = [&](const gp_Vec& lean) {
        const gp_Pnt there = point.Translated(gp_Vec(direction) * probe + lean);
        BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(there).Vertex(), walls);
        return apart.IsDone() ? apart.Value() : std::numeric_limits<double>::max();
      };
      const gp_Vec lean = off(across) <= off(across.Reversed()) ? across : across.Reversed();
      if (lean.Dot(bend) <= 0.0) {
        continue;  // leaning away from the centre: it only grows
      }
      const double reach = 1.0 / curvature / slope;
      if (length > reach * (1.0 + 1.0e-6)) {
        char text[64];
        std::snprintf(text, sizeof(text), "the longest length at this angle is %.3f mm", std::floor(reach * 1000.0) / 1000.0);
        throw std::invalid_argument(std::string(kWallsCross) + text);
      }
    }
  }
}

// One side of a drafted extrusion: the chain carried `length` along `direction`, its walls leaning `taper` from it.
TopoDS_Shape draft_side(const ChainWire& chain, const gp_Dir& direction, double length, double taper) {
  if (std::abs(taper) < 1.0e-9) {
    BRepPrimAPI_MakePrism prism(chain.wire, gp_Vec(direction) * length);
    detail::build(prism);
    if (!prism.IsDone()) {
      throw std::runtime_error("the curves could not be extruded");
    }
    return prism.Shape();
  }
  BRepOffsetAPI_MakeDraft draft(chain.wire, direction, std::abs(taper));
  draft.SetDraft(taper < 0.0);
  // the length is run along the leaning wall: the height is what was asked for
  draft.Perform(length / std::cos(taper));
  if (!draft.IsDone()) {
    throw std::invalid_argument(std::string(kWallsCross) + "make the angle smaller or the length shorter");
  }
  const TopoDS_Shape walls = draft.Shape();
  check_curvature(chain, direction, length, taper, walls);
  // Walls that run into each other elsewhere (the sides of a narrow polyline).
  BRepAlgoAPI_Check crossing(walls, false, true);
  if (!crossing.IsValid() || !BRepCheck_Analyzer(walls).IsValid()) {
    throw std::invalid_argument(std::string(kWallsCross) + "make the angle smaller or the length shorter");
  }
  return walls;
}

// The faces of a drafted wall named after the chain's curve each one starts from.
void name_walls(SheetParts& parts, const TopoDS_Shape& walls, const std::string& feature, const ChainWire& chain) {
  for (TopExp_Explorer f(walls, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    double nearest = std::numeric_limits<double>::max();
    std::string curve;
    for (const auto& [edge, name] : chain.edges) {
      const BRepAdaptor_Curve along(edge);
      const gp_Pnt middle = along.Value(0.5 * (along.FirstParameter() + along.LastParameter()));
      BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(middle).Vertex(), face);
      if (apart.IsDone() && apart.Value() < nearest) {
        nearest = apart.Value();
        curve = name;
      }
    }
    parts.name(face, face_name(feature, "side", curve));
  }
}

} // namespace

ShapePtr extrude_sheet(const std::string& feature, const std::vector<Path>& chains, const gp_Vec& shift,
                       const gp_Dir& direction, double one, double two, double taper1, double taper2) {
  detail::require_finite("the distance", one);
  detail::require_finite("the second distance", two);
  if (!(one + two > 0.0) || one < 0.0 || two < 0.0) {
    throw std::invalid_argument("surface extrusion: the distances must not be negative and add up to more than zero");
  }
  if (std::abs(taper1) > 1.0e-9 || std::abs(taper2) > 1.0e-9) {
    const double most = 89.0 * M_PI / 180.0;
    if (std::abs(taper1) > most || std::abs(taper2) > most) {
      throw std::invalid_argument("surface extrusion: a draft angle stays below 89 degrees");
    }
    return detail::run("drafted surface extrusion", [&] {
      SheetParts parts;
      gp_Trsf start;
      start.SetTranslation(shift);
      for (const Path& chain : chains) {
        const ChainWire wire = moved(chain_wire(chain), start);
        // A second side that carries the first straight on: one wall from its far end to the other.
        const bool through = one > 0.0 && two > 0.0 && std::abs(taper1 + taper2) < 1.0e-12;
        std::vector<TopoDS_Shape> sides;
        if (one > 0.0) {
          sides.push_back(draft_side(wire, direction, one, taper1));
        }
        if (two > 0.0) {
          sides.push_back(draft_side(wire, direction.Reversed(), two, taper2));
        }
        if (through) {
          BRep_Builder builder;
          TopoDS_Shell shell;
          builder.MakeShell(shell);
          for (const TopoDS_Shape& side : sides) {
            for (TopExp_Explorer f(side, TopAbs_FACE); f.More(); f.Next()) {
              builder.Add(shell, f.Current());
            }
          }
          BRepBuilderAPI_Sewing sewing(1.0e-6);
          sewing.Add(shell);
          sewing.Perform();
          ShapeUpgrade_UnifySameDomain unify(sewing.SewedShape(), true, true, false);
          unify.Build();
          sides.assign(1, unify.Shape());
        }
        for (const TopoDS_Shape& side : sides) {
          parts.add(side);
          name_walls(parts, side, feature, wire);
        }
      }
      return parts.shape("drafted surface extrusion");
    });
  }
  return detail::run("surface extrusion", [&] {
    SheetParts parts;
    gp_Trsf start;
    start.SetTranslation(shift - gp_Vec(direction) * two);
    for (const Path& chain : chains) {
      const ChainWire wire = moved(chain_wire(chain), start);
      BRepPrimAPI_MakePrism prism(wire.wire, gp_Vec(direction) * (one + two));
      detail::build(prism);
      if (!prism.IsDone()) {
        throw std::runtime_error("the curves could not be extruded");
      }
      parts.add(prism.Shape());
      parts.name(prism, feature, wire);
    }
    return parts.shape("surface extrusion");
  });
}

namespace {

// How far a guide may be from the reference surface and still count as lying on it, mm.
constexpr double kOnReference = 1.0e-4;

// Whether the spine runs through without corners.
bool smooth_spine(const detail::Spine& spine) {
  for (int i = 0; i + 1 < spine.edge_count(); ++i) {
    if (spine.edge_tangent(i, spine.edge_length(i)).Angle(spine.edge_tangent(i + 1, 0.0)) > 1.0e-6) {
      return false;
    }
  }
  return true;
}

// The least rotation along lines and arcs is exact: on a line the profile only moves (a prism), on an arc it turns
// about the arc's axis (a surface of revolution).
bool sweep_lines_and_arcs(const ChainWire& profile, const detail::Spine& spine, const std::string& feature,
                          SheetParts& parts) {
  for (int i = 0; i < spine.edge_count(); ++i) {
    if (!spine.edge_straight(i) && !spine.edge_circle(i)) {
      return false;
    }
  }
  if (!smooth_spine(spine)) {
    return false;
  }
  gp_Trsf placed;
  for (int i = 0; i < spine.edge_count(); ++i) {
    const ChainWire here = moved(profile, placed);
    const gp_Pnt from = spine.edge_point(i, 0.0);
    const gp_Pnt to = spine.edge_point(i, spine.edge_length(i));
    gp_Trsf step;
    if (spine.edge_straight(i)) {
      BRepPrimAPI_MakePrism prism(here.wire, gp_Vec(from, to));
      detail::build(prism);
      if (!prism.IsDone()) {
        throw std::runtime_error("the profile could not be carried along the guide");
      }
      parts.add(prism.Shape());
      parts.name(prism, feature, here);
      step.SetTranslation(from, to);
    } else {
      const gp_Circ circle = *spine.edge_circle(i);
      const double angle = spine.edge_length(i) / circle.Radius();
      BRepPrimAPI_MakeRevol revol(here.wire, circle.Axis(), angle);
      detail::build(revol);
      if (!revol.IsDone()) {
        throw std::runtime_error("the profile could not be turned along an arc of the guide");
      }
      parts.add(revol.Shape());
      parts.name(revol, feature, here);
      step.SetRotation(circle.Axis(), angle);
    }
    placed.PreMultiply(step);
  }
  return true;
}

// Along a surface, piece by piece of the guide, each on the face (or faces) it lies on: the profile keeps its place in
// the frame of the guide's tangent and the surface's normal. (One pipe along the whole guide on a reference of many
// faces gave an invalid shape.) A face turned the other way than the one before has its normal turned back.
void sweep_on_surface(const ChainWire& profile, const detail::Spine& spine, const std::vector<TopoDS_Face>& faces,
                      const std::string& feature, SheetParts& parts) {
  const auto compound_of = [](const std::vector<TopoDS_Face>& list) {
    BRep_Builder builder;
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    for (const TopoDS_Face& face : list) {
      builder.Add(compound, face);
    }
    return compound;
  };
  gp_Ax3 start;
  gp_Dir last;
  for (int i = 0; i < spine.edge_count(); ++i) {
    const double from = spine.edge_start(i);
    const TopoDS_Wire piece = spine.part(from, from + spine.edge_length(i));
    std::vector<TopoDS_Face> own;
    for (const TopoDS_Face& face : faces) {
      if (detail::lies_on_faces(piece, {face}, kOnReference)) {
        own.push_back(face);
        break;
      }
    }
    const bool on = !own.empty() || detail::lies_on_faces(piece, faces, kOnReference);
    const std::vector<TopoDS_Face>& support = own.empty() ? faces : own;
    const TopoDS_Compound compound = compound_of(support);
    // The frame at `local` along the piece: its x the surface's normal made square to the tangent, as the faces are turned.
    const auto frame = [&](double local) {
      const gp_Pnt p = spine.edge_point(i, local);
      const gp_Dir t = spine.edge_tangent(i, local);
      const std::optional<gp_Dir> normal = detail::guide_normal(compound, p);
      if (!normal) {
        throw std::invalid_argument("the reference surface's normal is not found at the guide");
      }
      gp_Vec across = gp_Vec(*normal) - gp_Vec(t) * normal->Dot(t);
      if (across.Magnitude() <= 1.0e-6) {
        throw std::invalid_argument("the guide runs along the reference surface's normal");
      }
      return gp_Ax3(p, t, gp_Dir(across));
    };
    gp_Ax3 here = frame(0.0);
    // Turned back where the faces' orientation jumps from the piece before.
    const bool back = i > 0 && here.XDirection().Dot(last) < 0.0;
    if (back) {
      here = gp_Ax3(here.Location(), here.Direction(), here.XDirection().Reversed());
    }
    if (i == 0) {
      start = here;
    }
    gp_Trsf place;
    place.SetDisplacement(start, here);
    const ChainWire section = moved(profile, place);
    TopoDS_Wire along = piece;
    detail::PipeMode mode;
    if (on) {
      along = detail::on_faces(piece, support, kOnReference);
      mode.kind = detail::PipeMode::Kind::Support;
      mode.support = compound;
    } else {
      mode.kind = detail::PipeMode::Kind::Auxiliary;
      mode.auxiliary = detail::normal_spine(piece, support, 1.0);
    }
    BRepOffsetAPI_MakePipeShell pipe(along);
    pipe.SetTolerance(1.0e-6, 1.0e-6, 1.0e-4);
    detail::set_mode(pipe, mode);
    pipe.Add(section.wire, false, false);
    detail::build(pipe);
    if (!pipe.IsDone()) {
      throw std::runtime_error("the profile could not be swept along the guide on the reference surface");
    }
    parts.add(pipe.Shape());
    parts.name(pipe, feature, section);
    const gp_Dir end = frame(spine.edge_length(i)).XDirection();
    last = back ? end.Reversed() : end;
  }
}

} // namespace

ShapePtr curve_sweep_sheet(const std::string& feature, const Path& profile, const Path& guide, CurveSweepTurn turn,
                           const gp_Vec& direction, const Shape* surface) {
  return detail::run("swept surface", [&] {
    const ChainWire wire = chain_wire(profile);
    const TopoDS_Wire path = detail::path_wire(guide);
    const detail::Spine spine(path);
    SheetParts parts;
    if (turn == CurveSweepTurn::Least && sweep_lines_and_arcs(wire, spine, feature, parts)) {
      return parts.shape("swept surface");
    }
    detail::PipeMode mode;
    if (turn == CurveSweepTurn::Direction) {
      if (direction.Magnitude() < 1.0e-12) {
        throw std::invalid_argument("the reference direction has no length");
      }
      const gp_Dir up(direction);
      for (int i = 0; i < spine.edge_count(); ++i) {
        for (int k = 0; k <= 8; ++k) {
          if (spine.edge_tangent(i, spine.edge_length(i) * k / 8.0).IsParallel(up, 1.0e-3)) {
            throw std::invalid_argument("the guide runs along the reference direction: pick another one");
          }
        }
      }
      mode.kind = detail::PipeMode::Kind::Binormal;
      mode.binormal = up;
    } else if (turn == CurveSweepTurn::Surface) {
      if (surface == nullptr) {
        throw std::invalid_argument("the reference surface is missing");
      }
      std::vector<TopoDS_Face> faces;
      for (TopExp_Explorer f(surface->occt(), TopAbs_FACE); f.More(); f.Next()) {
        faces.push_back(TopoDS::Face(f.Current()));
      }
      if (faces.empty()) {
        throw std::invalid_argument("the reference surface has no faces");
      }
      sweep_on_surface(wire, spine, faces, feature, parts);
      return parts.shape("swept surface");
    }
    BRepOffsetAPI_MakePipeShell pipe(path);
    pipe.SetTolerance(1.0e-6, 1.0e-6, 1.0e-4);
    detail::set_mode(pipe, mode);
    pipe.SetTransitionMode(BRepBuilderAPI_RightCorner, 1.0e-4);
    pipe.Add(wire.wire, false, false);
    detail::build(pipe);
    if (!pipe.IsDone()) {
      throw std::runtime_error("the profile could not be swept along the guide");
    }
    parts.add(pipe.Shape());
    parts.name(pipe, feature, wire);
    return parts.shape("swept surface");
  });
}

namespace {

// What a split cuts: its solids, else its faces, else its edges.
TopAbs_ShapeEnum piece_kind(const TopoDS_Shape& shape) {
  if (TopExp_Explorer(shape, TopAbs_SOLID).More()) {
    return TopAbs_SOLID;
  }
  return TopExp_Explorer(shape, TopAbs_FACE).More() ? TopAbs_FACE : TopAbs_EDGE;
}

std::vector<TopoDS_Shape> pieces_of(const TopoDS_Shape& shape, TopAbs_ShapeEnum kind) {
  TopTools_IndexedMapOfShape found;
  TopExp::MapShapes(shape, kind, found);
  std::vector<TopoDS_Shape> pieces;
  for (int i = 1; i <= found.Extent(); ++i) {
    if (kind == TopAbs_EDGE && BRep_Tool::Degenerated(TopoDS::Edge(found(i)))) {
      continue;
    }
    pieces.push_back(found(i));
  }
  return pieces;
}

// A point well inside a piece.
gp_Pnt inside_of(const TopoDS_Shape& piece) {
  if (piece.ShapeType() == TopAbs_EDGE) {
    const BRepAdaptor_Curve curve(TopoDS::Edge(piece));
    return curve.Value(curve.FirstParameter() + 0.4871 * (curve.LastParameter() - curve.FirstParameter()));
  }
  if (piece.ShapeType() == TopAbs_FACE) {
    const TopoDS_Face face = TopoDS::Face(piece);
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face);
    // the first point of ever finer grids that lies within the face's boundary
    for (int n = 2; n <= 64; n *= 2) {
      for (int i = 1; i < n; i += 2) {
        for (int j = 1; j < n; j += 2) {
          const gp_Pnt2d uv(u0 + (u1 - u0) * (i + 0.013) / n, v0 + (v1 - v0) * (j + 0.017) / n);
          BRepClass_FaceClassifier where(face, uv, 1.0e-7);
          if (where.State() == TopAbs_IN) {
            return surface->Value(uv.X(), uv.Y());
          }
        }
      }
    }
    throw std::runtime_error("split: a piece of the surface cannot be told apart");
  }
  Bnd_Box box;
  BRepBndLib::Add(piece, box);
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  const TopoDS_Solid solid = TopoDS::Solid(piece);
  for (int n = 2; n <= 32; n *= 2) {
    for (int i = 1; i < n; i += 2) {
      for (int j = 1; j < n; j += 2) {
        for (int k = 1; k < n; k += 2) {
          const gp_Pnt p(x0 + (x1 - x0) * (i + 0.013) / n, y0 + (y1 - y0) * (j + 0.017) / n, z0 + (z1 - z0) * (k + 0.011) / n);
          BRepClass3d_SolidClassifier where(solid, p, 1.0e-7);
          if (where.State() == TopAbs_IN) {
            return p;
          }
        }
      }
    }
  }
  throw std::runtime_error("split: a piece of the body cannot be told apart");
}

// The normal of the faces (as they are turned) at their point nearest to `p`, and that point.
bool nearest_on_faces(const TopoDS_Shape& faces, const gp_Pnt& p, gp_Pnt& on, gp_Vec& normal) {
  double best = std::numeric_limits<double>::max();
  for (TopExp_Explorer it(faces, TopAbs_FACE); it.More(); it.Next()) {
    const TopoDS_Face face = TopoDS::Face(it.Current());
    const std::optional<gp_Dir> n = detail::guide_normal(face, p);
    BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(p).Vertex(), face);
    if (n && apart.IsDone() && apart.Value() < best) {
      best = apart.Value();
      on = apart.PointOnShape2(1);
      normal = gp_Vec(*n);
    }
  }
  return best < std::numeric_limits<double>::max();
}

// How far along the wire its point nearest to `p` is.
double along_wire(const detail::Spine& spine, const gp_Pnt& p) { return spine.nearest(p); }

} // namespace

ShapePtr split_element(const std::string& feature, const Shape* element, const Path& wire,
                       const std::vector<SplitTool>& tools, bool rest) {
  if (tools.empty()) {
    throw std::invalid_argument("split: no cutting element");
  }
  return detail::run("split", [&] {
    TopoDS_Shape current = element != nullptr ? element->occt() : TopoDS_Shape(detail::path_wire(wire));
    const TopAbs_ShapeEnum kind = piece_kind(current);
    std::vector<TopoDS_Shape> removed;
    for (std::size_t t = 0; t < tools.size(); ++t) {
      const SplitTool& tool = tools[t];
      const std::string which = "split: cutting element " + std::to_string(t + 1);
      Bnd_Box box;
      BRepBndLib::Add(current, box);
      const double size = std::sqrt(box.SquareExtent()) + 1.0;
      TopoDS_Shape knife;
      if (tool.kind == SplitTool::Kind::Plane) {
        // a face wide enough round the element, on the plane
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        const gp_Vec to(tool.plane.Location(), gp_Pnt((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2));
        const double u = to.Dot(gp_Vec(tool.plane.Position().XDirection()));
        const double v = to.Dot(gp_Vec(tool.plane.Position().YDirection()));
        knife = BRepBuilderAPI_MakeFace(tool.plane, u - 4 * size, u + 4 * size, v - 4 * size, v + 4 * size).Shape();
      } else if (tool.kind == SplitTool::Kind::Faces) {
        if (tool.shape == nullptr || !TopExp_Explorer(tool.shape->occt(), TopAbs_FACE).More()) {
          throw std::invalid_argument(which + " has no faces");
        }
        knife = tool.shape->occt();
      } else if (tool.kind == SplitTool::Kind::Curve) {
        BRep_Builder builder;
        TopoDS_Compound edges;
        builder.MakeCompound(edges);
        for (TopExp_Explorer it(detail::path_wire(tool.curve), TopAbs_EDGE); it.More(); it.Next()) {
          builder.Add(edges, it.Current());
        }
        knife = edges;
      } else {
        if (kind != TopAbs_EDGE) {
          throw std::invalid_argument(which + ": a point cuts a curve only");
        }
        knife = BRepBuilderAPI_MakeVertex(tool.point).Shape();
      }

      BRepAlgoAPI_Splitter splitter;
      TopTools_ListOfShape arguments, knives;
      arguments.Append(current);
      knives.Append(knife);
      splitter.SetArguments(arguments);
      splitter.SetTools(knives);
      splitter.SetFuzzyValue(1.0e-6);
      splitter.Build();
      if (!splitter.IsDone()) {
        throw std::runtime_error(which + " could not cut the element");
      }
      const std::vector<TopoDS_Shape> pieces = pieces_of(splitter.Shape(), kind);

      // Where a wire is cut by a curve or a point: the places along it.
      std::optional<detail::Spine> spine;
      std::vector<double> cuts;
      if (kind == TopAbs_EDGE && (tool.kind == SplitTool::Kind::Curve || tool.kind == SplitTool::Kind::Point)) {
        TopoDS_Wire whole = detail::path_wire(wire);
        spine.emplace(whole);
        if (tool.kind == SplitTool::Kind::Point) {
          cuts.push_back(along_wire(*spine, tool.point));
        } else {
          BRepExtrema_DistShapeShape meet(whole, knife);
          for (int i = 1; meet.IsDone() && i <= meet.NbSolution(); ++i) {
            if (meet.Value() < 1.0e-5) {
              cuts.push_back(along_wire(*spine, meet.PointOnShape1(i)));
            }
          }
          std::sort(cuts.begin(), cuts.end());
          cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return std::abs(a - b) < 1.0e-5; }), cuts.end());
        }
        if (cuts.empty()) {
          throw std::invalid_argument(which + " does not cut the curve");
        }
      }

      std::vector<TopoDS_Shape> kept;
      for (const TopoDS_Shape& piece : pieces) {
        const gp_Pnt p = inside_of(piece);
        bool first_side = true;
        if (spine) {
          const double at = along_wire(*spine, p);
          const auto passed = std::count_if(cuts.begin(), cuts.end(), [at](double cut) { return cut < at; });
          first_side = passed % 2 == 0;
        } else if (tool.kind == SplitTool::Kind::Plane) {
          first_side = gp_Vec(tool.plane.Location(), p).Dot(gp_Vec(tool.plane.Axis().Direction())) > 0.0;
        } else if (tool.kind == SplitTool::Kind::Faces) {
          gp_Pnt on;
          gp_Vec normal;
          if (!nearest_on_faces(knife, p, on, normal)) {
            throw std::runtime_error(which + ": the side of a piece cannot be told");
          }
          first_side = gp_Vec(on, p).Dot(normal) > 0.0;
        } else {
          // a curve on the surface: to the side normal x tangent
          BRepExtrema_DistShapeShape near(BRepBuilderAPI_MakeVertex(p).Vertex(), knife);
          if (!near.IsDone() || near.NbSolution() < 1) {
            throw std::runtime_error(which + ": the side of a piece cannot be told");
          }
          const gp_Pnt on = near.PointOnShape2(1);
          gp_Vec tangent;
          double best = std::numeric_limits<double>::max();
          for (TopExp_Explorer it(knife, TopAbs_EDGE); it.More(); it.Next()) {
            BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(on).Vertex(), it.Current());
            if (apart.IsDone() && apart.Value() < best) {
              best = apart.Value();
              const BRepAdaptor_Curve curve(TopoDS::Edge(it.Current()));
              double parameter = curve.FirstParameter();
              if (apart.SupportTypeShape2(1) == BRepExtrema_IsOnEdge) {
                apart.ParOnEdgeS2(1, parameter);
              }
              gp_Pnt at;
              curve.D1(parameter, at, tangent);
            }
          }
          gp_Pnt support;
          gp_Vec normal;
          if (!nearest_on_faces(current, on, support, normal)) {
            throw std::runtime_error(which + ": the surface has no normal at the cutting curve");
          }
          first_side = gp_Vec(on, p).Dot(normal.Crossed(tangent)) > 0.0;
        }
        if (first_side != tool.other) {
          kept.push_back(piece);
        } else {
          removed.push_back(piece);
        }
      }
      if (kept.size() == pieces.size() || kept.empty()) {
        throw std::invalid_argument(which + (pieces.size() < 2 ? " does not cut the element apart"
                                                              : " leaves nothing to remove or to keep: try Other side"));
      }
      BRep_Builder builder;
      TopoDS_Compound stayed;
      builder.MakeCompound(stayed);
      for (const TopoDS_Shape& piece : kept) {
        builder.Add(stayed, piece);
      }
      current = stayed;
    }
    if (rest) {
      BRep_Builder builder;
      TopoDS_Compound gone;
      builder.MakeCompound(gone);
      for (const TopoDS_Shape& piece : removed) {
        builder.Add(gone, piece);
      }
      current = gone;
    }

    // The pieces that stayed: faces sewn into shells, a lone solid or shell as itself.
    if (kind == TopAbs_FACE) {
      BRepBuilderAPI_Sewing sewing(1.0e-6);
      for (const TopoDS_Shape& face : pieces_of(current, TopAbs_FACE)) {
        sewing.Add(face);
      }
      sewing.Perform();
      current = sewing.SewedShape();
    } else if (kind == TopAbs_EDGE) {
      // the pieces that stayed, joined end to end where they meet, in the order of the wire
      TopTools_ListOfShape edges;
      for (const TopoDS_Shape& edge : pieces_of(current, TopAbs_EDGE)) {
        edges.Append(edge);
      }
      BRepBuilderAPI_MakeWire join;
      join.Add(edges);
      if (join.IsDone()) {
        current = join.Wire();
      }
    } else if (kind == TopAbs_SOLID && pieces_of(current, TopAbs_SOLID).size() == 1) {
      current = pieces_of(current, TopAbs_SOLID).front();
    }
    detail::FaceNamer namer(current);
    for (TopExp_Explorer f(current, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "split", std::string()));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

ShapePtr join_faces(const std::string& feature, const std::vector<const Shape*>& parts, const std::vector<std::string>& names,
                    const JoinOptions& options) {
  return detail::run("join", [&] {
    BRepBuilderAPI_Sewing sewing(std::max(options.merge, 1.0e-6), true, true, true, !options.manifold);
    TopTools_IndexedMapOfShape taken;
    for (std::size_t i = 0; i < parts.size() && i < names.size(); ++i) {
      if (parts[i] == nullptr) {
        continue;
      }
      std::vector<TopoDS_Shape> faces;
      if (names[i].empty()) {
        for (TopExp_Explorer f(parts[i]->occt(), TopAbs_FACE); f.More(); f.Next()) {
          faces.push_back(f.Current());
        }
      } else {
        for (const int index : parts[i]->find_faces(names[i])) {
          faces.push_back(parts[i]->face(index));
        }
      }
      if (faces.empty()) {
        throw std::invalid_argument("join: element " + std::to_string(i + 1) + " has no face");
      }
      for (const TopoDS_Shape& face : faces) {
        if (!taken.Contains(face)) {
          taken.Add(face);
          sewing.Add(face);
        }
      }
    }
    if (taken.Extent() == 0) {
      throw std::invalid_argument("join: nothing to join");
    }
    sewing.Perform();
    TopoDS_Shape result = sewing.SewedShape();
    if (options.manifold && sewing.NbMultipleEdges() > 0) {
      throw std::invalid_argument("join: more than two faces meet in one edge (Check manifold)");
    }
    // The pieces that hang together through shared edges: shells and lone faces.
    TopTools_IndexedMapOfShape shells;
    TopExp::MapShapes(result, TopAbs_SHELL, shells);
    int lone = 0;
    for (TopExp_Explorer f(result, TopAbs_FACE, TopAbs_SHELL); f.More(); f.Next()) {
      ++lone;
    }
    const int pieces = shells.Extent() + lone;
    if (options.connex && pieces > 1) {
      throw std::invalid_argument("join: the result is in " + std::to_string(pieces)
                                  + " separate pieces (Check connexity)");
    }
    if (options.tangent) {
      TopTools_IndexedDataMapOfShapeListOfShape around;
      TopExp::MapShapesAndAncestors(result, TopAbs_EDGE, TopAbs_FACE, around);
      for (int i = 1; i <= around.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(around.FindKey(i));
        if (around(i).Extent() != 2 || BRep_Tool::Degenerated(edge)) {
          continue;
        }
        const BRepAdaptor_Curve curve(edge);
        const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
        const std::optional<gp_Dir> one = detail::guide_normal(around(i).First(), middle);
        const std::optional<gp_Dir> two = detail::guide_normal(around(i).Last(), middle);
        if (one && two) {
          const double bend = std::min(one->Angle(*two), M_PI - one->Angle(*two));
          if (bend > options.angle) {
            char text[64];
            std::snprintf(text, sizeof(text), "%.2f degrees", bend * 180.0 / M_PI);
            throw std::invalid_argument(std::string("join: the faces meet at an angle of ") + text + " (Check tangency)");
          }
        }
      }
    }
    if (options.simplify) {
      ShapeUpgrade_UnifySameDomain unify(result, true, true, false);
      unify.Build();
      result = unify.Shape();
    }
    detail::FaceNamer namer(result);
    for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "join", std::string()));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

namespace {

// The face deformed so that its sides lie on the edges it shares with its neighbours (CADCAT's Healing): the poles of such a
// side become those of the edge's curve and the move dies out evenly towards the opposite side. For a face bounded by its
// surface's parameter range.
TopoDS_Face led_to_edges(const TopoDS_Face& face, const TopoDS_Shape& whole, double merge) {
  TopLoc_Location location;
  const occ::handle<Geom_Surface> support = BRep_Tool::Surface(face, location);
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  occ::handle<Geom_BSplineSurface> surface =
      GeomConvert::SurfaceToBSplineSurface(new Geom_RectangularTrimmedSurface(support, u1, u2, v1, v2));
  if (surface->IsURational() || surface->IsVRational()) {
    throw std::invalid_argument("healing: this kind of surface cannot be deformed yet; raise the distance objective");
  }
  TopTools_IndexedDataMapOfShapeListOfShape sides;
  TopExp::MapShapesAndAncestors(whole, TopAbs_EDGE, TopAbs_FACE, sides);
  int led = 0;
  for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge edge = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(edge) || !sides.Contains(edge) || sides.FindFromKey(edge).Extent() < 2) {
      continue;
    }
    double first = 0, last = 0;
    const occ::handle<Geom_Curve> own = BRep_Tool::Curve(edge, first, last);
    occ::handle<Geom_BSplineCurve> master = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(own, first, last));
    master->Transform(location.Transformation().Inverted());
    if (master->IsRational()) {
      throw std::invalid_argument("healing: a surface cannot be led to an arc yet; raise the distance objective");
    }
    // which side of the surface the edge runs along
    double a1 = 0, a2 = 0, b1 = 0, b2 = 0;
    surface->Bounds(a1, a2, b1, b2);
    int side = -1;
    double nearest = merge * 2.0;
    for (int k = 0; k < 4; ++k) {
      double worst = 0.0;
      for (int i = 0; i <= 8; ++i) {
        const double t = i / 8.0;
        const gp_Pnt on = k < 2 ? surface->Value(k == 0 ? a1 : a2, b1 + (b2 - b1) * t)
                                : surface->Value(a1 + (a2 - a1) * t, k == 2 ? b1 : b2);
        const GeomAPI_ProjectPointOnCurve to(on, master);
        worst = std::max(worst, to.NbPoints() > 0 ? to.LowerDistance()
                                                  : std::min(on.Distance(master->StartPoint()), on.Distance(master->EndPoint())));
      }
      if (worst < nearest) {
        nearest = worst;
        side = k;
      }
    }
    if (side < 0) {
      throw std::invalid_argument("healing: a gap along a cut across a surface cannot be closed yet; raise the distance objective");
    }
    // turn the surface so that the side is its first one in u
    if (side >= 2) {
      surface->ExchangeUV();
    }
    if (side == 1 || side == 3) {
      surface->UReverse();
    }
    surface->Bounds(a1, a2, b1, b2);
    if (master->StartPoint().Distance(surface->Value(a1, b1)) > master->EndPoint().Distance(surface->Value(a1, b1))) {
      master->Reverse();
    }
    NCollection_Array1<double> knots(1, master->NbKnots());
    for (int i = 1; i <= master->NbKnots(); ++i) {
      knots.SetValue(i, master->Knot(i));
    }
    BSplCLib::Reparametrize(b1, b2, knots);
    master->SetKnots(knots);
    // the same degree and knots across, so that the poles answer one another
    const int degree = std::max(surface->VDegree(), master->Degree());
    surface->IncreaseDegree(surface->UDegree(), degree);
    master->IncreaseDegree(degree);
    const double same = 1.0e-9 * std::max(1.0, b2 - b1);
    for (int i = 2; i < master->NbKnots(); ++i) {
      surface->InsertVKnot(master->Knot(i), master->Multiplicity(i), same, false);
    }
    for (int i = 2; i < surface->NbVKnots(); ++i) {
      master->InsertKnot(surface->VKnot(i), surface->VMultiplicity(i), same, false);
    }
    if (surface->NbVPoles() != master->NbPoles()) {
      throw std::runtime_error("healing: the side and the edge could not be matched");
    }
    const int rows = surface->NbUPoles();
    for (int j = 1; j <= surface->NbVPoles(); ++j) {
      const gp_XYZ move = master->Pole(j).XYZ() - surface->Pole(1, j).XYZ();
      for (int i = 1; i <= rows; ++i) {
        const double share = rows > 1 ? 1.0 - (i - 1.0) / (rows - 1.0) : 1.0;
        surface->SetPole(i, j, gp_Pnt(surface->Pole(i, j).XYZ() + move * share));
      }
    }
    ++led;
  }
  if (led == 0) {
    throw std::invalid_argument("healing: a gap stays that cannot be closed; raise the distance objective");
  }
  const BRepBuilderAPI_MakeFace made(surface, 1.0e-6);
  if (!made.IsDone()) {
    throw std::runtime_error("healing: the deformed surface could not be made");
  }
  TopoDS_Face result = made.Face();
  result.Location(location);
  return result;
}

} // namespace

namespace {

// Whether two faces go on into each other along their shared edge without a kink (0.5 degrees).
bool tangent_across(const TopoDS_Edge& edge, const TopoDS_Face& first, const TopoDS_Face& second) {
  if (BRep_Tool::Degenerated(edge)) {
    return false;
  }
  const BRepAdaptor_Curve curve(edge);
  for (const double share : {0.25, 0.5, 0.75}) {
    const gp_Pnt at = curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * share);
    gp_Dir normals[2];
    int k = 0;
    for (const TopoDS_Face& face : {first, second}) {
      const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face);
      const GeomAPI_ProjectPointOnSurf nearest(at, surface);
      if (nearest.NbPoints() == 0) {
        return false;
      }
      double u = 0, v = 0;
      nearest.LowerDistanceParameters(u, v);
      gp_Pnt on;
      gp_Vec du, dv;
      surface->D1(u, v, on, du, dv);
      const gp_Vec normal = du.Crossed(dv);
      if (normal.Magnitude() < 1.0e-12) {
        return false;
      }
      normals[k++] = gp_Dir(normal);
    }
    // either way round: the faces of a surface need not be turned alike
    if (std::abs(normals[0].Dot(normals[1])) < std::cos(0.0087)) {
      return false;
    }
  }
  return true;
}

}  // namespace

ShapePtr extract_faces(const std::string& feature, const Shape& body, const std::vector<std::string>& names, int propagation,
                       bool complementary) {
  return detail::run("extract", [&] {
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(body.occt(), TopAbs_FACE, all);
    std::vector<bool> taken(static_cast<std::size_t>(all.Extent()) + 1, false);
    std::vector<int> queue;
    for (const std::string& name : names) {
      const std::vector<int> found = body.find_faces(name);
      if (found.empty()) {
        throw std::invalid_argument(placed_error("extract: a face to take is not on the body any more",
                                                 "extract: the face " + name + " is not there any more"));
      }
      for (const int index : found) {
        const int at = all.FindIndex(body.face(index));
        if (at > 0 && !taken[static_cast<std::size_t>(at)]) {
          taken[static_cast<std::size_t>(at)] = true;
          queue.push_back(at);
        }
      }
    }
    // From face to face: over a shared edge that is smooth (tangent), or over anything shared (point).
    TopTools_IndexedDataMapOfShapeListOfShape around;
    if (propagation == 0) {
      TopExp::MapShapesAndAncestors(body.occt(), TopAbs_VERTEX, TopAbs_FACE, around);
    } else if (propagation == 1) {
      TopExp::MapShapesAndAncestors(body.occt(), TopAbs_EDGE, TopAbs_FACE, around);
    }
    for (std::size_t next = 0; propagation != 2 && next < queue.size(); ++next) {
      const TopoDS_Face face = TopoDS::Face(all.FindKey(queue[next]));
      for (TopExp_Explorer part(face, propagation == 0 ? TopAbs_VERTEX : TopAbs_EDGE); part.More(); part.Next()) {
        if (!around.Contains(part.Current())) {
          continue;
        }
        for (const TopoDS_Shape& other : around.FindFromKey(part.Current())) {
          const int at = all.FindIndex(other);
          if (at <= 0 || taken[static_cast<std::size_t>(at)]) {
            continue;
          }
          if (propagation == 1 && !tangent_across(TopoDS::Edge(part.Current()), face, TopoDS::Face(other))) {
            continue;
          }
          taken[static_cast<std::size_t>(at)] = true;
          queue.push_back(at);
        }
      }
    }
    // Copied together, so that the faces keep the edges they share: the source stays as it is.
    BRep_Builder builder;
    TopoDS_Compound wanted;
    builder.MakeCompound(wanted);
    std::vector<int> order;
    for (int i = 1; i <= all.Extent(); ++i) {
      if (taken[static_cast<std::size_t>(i)] != complementary) {
        builder.Add(wanted, all.FindKey(i));
        order.push_back(i);
      }
    }
    if (order.empty()) {
      throw std::invalid_argument("extract: no face is left to extract");
    }
    BRepBuilderAPI_Copy copy(wanted);
    std::vector<TopoDS_Face> faces;
    for (const int i : order) {
      faces.push_back(TopoDS::Face(copy.ModifiedShape(all.FindKey(i))));
    }
    // One shell for each run of faces that hang together by their edges.
    TopTools_IndexedDataMapOfShapeListOfShape shared;
    TopExp::MapShapesAndAncestors(copy.Shape(), TopAbs_EDGE, TopAbs_FACE, shared);
    TopTools_IndexedMapOfShape placed;
    std::vector<TopoDS_Shape> shells;
    for (const TopoDS_Face& seed : faces) {
      if (placed.Contains(seed)) {
        continue;
      }
      TopoDS_Shell shell;
      builder.MakeShell(shell);
      std::vector<TopoDS_Face> run{seed};
      placed.Add(seed);
      for (std::size_t next = 0; next < run.size(); ++next) {
        builder.Add(shell, run[next]);
        for (TopExp_Explorer e(run[next], TopAbs_EDGE); e.More(); e.Next()) {
          if (!shared.Contains(e.Current())) {
            continue;
          }
          for (const TopoDS_Shape& other : shared.FindFromKey(e.Current())) {
            if (!placed.Contains(other)) {
              placed.Add(other);
              run.push_back(TopoDS::Face(other));
            }
          }
        }
      }
      shells.push_back(shell);
    }
    TopoDS_Shape result = shells.front();
    if (shells.size() > 1) {
      TopoDS_Compound together;
      builder.MakeCompound(together);
      for (const TopoDS_Shape& shell : shells) {
        builder.Add(together, shell);
      }
      result = together;
    }
    detail::FaceNamer namer(result);
    for (std::size_t i = 0; i < faces.size(); ++i) {
      if (namer.contains(faces[i])) {
        namer.add(faces[i], face_name(feature, "extract", std::to_string(order[i])));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

ShapePtr heal_faces(const std::string& feature, const std::vector<const Shape*>& parts, const std::vector<std::string>& names,
                    double merge, double objective) {
  detail::require_positive("the merging distance", merge);
  return detail::run("healing", [&] {
    BRepBuilderAPI_Sewing sewing(std::max(merge, 1.0e-6), true, true, true, false);
    TopTools_IndexedMapOfShape taken;
    for (std::size_t i = 0; i < parts.size() && i < names.size(); ++i) {
      if (parts[i] == nullptr) {
        continue;
      }
      std::vector<TopoDS_Shape> faces;
      if (names[i].empty()) {
        for (TopExp_Explorer f(parts[i]->occt(), TopAbs_FACE); f.More(); f.Next()) {
          faces.push_back(f.Current());
        }
      } else {
        for (const int index : parts[i]->find_faces(names[i])) {
          faces.push_back(parts[i]->face(index));
        }
      }
      for (const TopoDS_Shape& face : faces) {
        if (!taken.Contains(face)) {
          taken.Add(face);
          // a copy: healing changes the edges, the sources stay as they are
          sewing.Add(BRepBuilderAPI_Copy(face).Shape());
        }
      }
    }
    if (taken.Extent() == 0) {
      throw std::invalid_argument("healing: nothing to heal");
    }
    sewing.Perform();
    TopoDS_Shape result = sewing.SewedShape();
    TopTools_IndexedMapOfShape shells;
    TopExp::MapShapes(result, TopAbs_SHELL, shells);
    int pieces = shells.Extent();
    for (TopExp_Explorer f(result, TopAbs_FACE, TopAbs_SHELL); f.More(); f.Next()) {
      ++pieces;
    }
    if (pieces > 1) {
      throw std::invalid_argument("healing: the result is in " + std::to_string(pieces)
                                  + " separate pieces; the gaps are larger than the merging distance");
    }
    const double exact = 1.0e-4;
    const double allowed = std::max(objective, exact);
    occ::handle<ShapeBuild_ReShape> reshape = new ShapeBuild_ReShape();
    bool refitted = false;
    for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
      const TopoDS_Face face = TopoDS::Face(f.Current());
      TopLoc_Location location;
      const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face, location);
      // how far the face's edges are from its surface, and from where its parameter curves say they are
      double off = 0.0;
      double astray = 0.0;
      for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(e.Current());
        if (BRep_Tool::Degenerated(edge)) {
          continue;
        }
        const BRepAdaptor_Curve curve(edge);
        double first = 0, last = 0;
        const occ::handle<Geom2d_Curve> in_surface = BRep_Tool::CurveOnSurface(edge, face, first, last);
        for (int i = 0; i <= 24; ++i) {
          const double t = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / 24.0;
          const gp_Pnt at = curve.Value(t);
          const gp_Pnt local = at.Transformed(location.Transformation().Inverted());
          const GeomAPI_ProjectPointOnSurf nearest(local, surface);
          if (nearest.NbPoints() > 0) {
            off = std::max(off, nearest.LowerDistance());
          }
          if (!in_surface.IsNull() && t >= first - 1.0e-9 && t <= last + 1.0e-9) {
            const gp_Pnt2d uv = in_surface->Value(t);
            astray = std::max(astray, surface->Value(uv.X(), uv.Y()).Distance(local));
          }
        }
      }
      if (off <= exact) {
        if (astray > exact) {
          // the surface goes through the new edges: only the parameter curves are made again, which trims it (or lets it
          // out) to them
          for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(e.Current());
            ShapeFix_Edge fix;
            ShapeBuild_Edge().RemovePCurve(edge, face);
            fix.FixAddPCurve(edge, face, false, 1.0e-7);
          }
        }
        continue;
      }
      if (off <= allowed) {
        continue;
      }
      // the edges have left the surface: the side of the face is laid on each shared edge and the move spread over the face
      const TopoDS_Face fitted = led_to_edges(face, result, merge);
      reshape->Replace(face, fitted);
      refitted = true;
    }
    if (refitted) {
      BRepBuilderAPI_Sewing again(std::max({allowed, 1.0e-4, merge}), true, true, true, false);
      for (TopExp_Explorer f(reshape->Apply(result), TopAbs_FACE); f.More(); f.Next()) {
        again.Add(f.Current());
      }
      again.Perform();
      result = again.SewedShape();
    }
    // the tolerances the sewing gave for the gaps are taken back to what the edges now need
    ShapeFix_ShapeTolerance tolerance;
    tolerance.SetTolerance(result, 1.0e-7);
    BRepLib::SameParameter(result, 1.0e-5, true);
    ShapeFix_Shape fix(result);
    fix.Perform();
    result = fix.Shape();
    double remains = 0.0;
    for (TopExp_Explorer e(result, TopAbs_EDGE); e.More(); e.Next()) {
      remains = std::max(remains, BRep_Tool::Tolerance(TopoDS::Edge(e.Current())));
    }
    if (remains > allowed * 1.5 || !BRepCheck_Analyzer(result).IsValid()) {
      char text[160];
      std::snprintf(text, sizeof(text), "healing: a gap of %.4f mm stays, more than the distance objective", remains);
      throw std::invalid_argument(text);
    }
    detail::FaceNamer namer(result);
    for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "heal", std::string()));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

namespace {

// The edges of the wires as one compound, in the order of each chain and every curve running along it (CADCAT): what reads a
// curve piece by piece takes the first point of the first and the last of the last for the curve's ends.
TopoDS_Compound along_chains(const occ::handle<NCollection_HSequence<TopoDS_Shape>>& wires) {
  BRep_Builder builder;
  TopoDS_Compound all;
  builder.MakeCompound(all);
  for (int w = 1; !wires.IsNull() && w <= wires->Length(); ++w) {
    for (BRepTools_WireExplorer it(TopoDS::Wire(wires->Value(w))); it.More(); it.Next()) {
      TopoDS_Edge edge = it.Current();
      if (edge.Orientation() == TopAbs_REVERSED) {
        double first = 0, last = 0;
        const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(edge, first, last);
        if (!curve.IsNull()) {
          edge = BRepBuilderAPI_MakeEdge(curve->Reversed(), curve->ReversedParameter(last), curve->ReversedParameter(first)).Edge();
        }
      }
      builder.Add(all, edge);
    }
  }
  return all;
}

} // namespace

ShapePtr join_curves(const std::string&, const Path& curves, const JoinOptions& options) {
  return detail::run("join", [&] {
    if (curves.empty()) {
      throw std::invalid_argument("join: nothing to join");
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
    for (const PathCurve& curve : curves) {
      edges->Append(detail::model_edge(curve.curve));
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, std::max(options.merge, 1.0e-6), false, wires);
    const int pieces = wires.IsNull() ? 0 : wires->Length();
    if (pieces == 0) {
      throw std::invalid_argument("join: the curves could not be joined");
    }
    if (options.connex && pieces > 1) {
      throw std::invalid_argument("join: the result is in " + std::to_string(pieces) + " separate pieces (Check connexity)");
    }
    BRep_Builder builder;
    TopoDS_Compound all;
    builder.MakeCompound(all);
    for (int w = 1; w <= pieces; ++w) {
      const TopoDS_Wire wire = TopoDS::Wire(wires->Value(w));
      if (options.manifold) {
        TopTools_IndexedDataMapOfShapeListOfShape ends;
        TopExp::MapShapesAndAncestors(wire, TopAbs_VERTEX, TopAbs_EDGE, ends);
        for (int v = 1; v <= ends.Extent(); ++v) {
          if (ends(v).Extent() > 2) {
            throw std::invalid_argument("join: more than two curves meet in one point (Check manifold)");
          }
        }
      }
      if (options.tangent) {
        gp_Vec before;
        bool first = true;
        for (BRepTools_WireExplorer it(wire); it.More(); it.Next()) {
          const BRepAdaptor_Curve curve(it.Current());
          const bool turned = it.Current().Orientation() == TopAbs_REVERSED;
          gp_Pnt point;
          gp_Vec start, end;
          curve.D1(turned ? curve.LastParameter() : curve.FirstParameter(), point, start);
          curve.D1(turned ? curve.FirstParameter() : curve.LastParameter(), point, end);
          if (turned) {
            start.Reverse();
            end.Reverse();
          }
          if (!first && before.Angle(start) > options.angle) {
            char text[64];
            std::snprintf(text, sizeof(text), "%.2f degrees", before.Angle(start) * 180.0 / M_PI);
            throw std::invalid_argument(std::string("join: the curves meet at an angle of ") + text + " (Check tangency)");
          }
          before = end;
          first = false;
        }
      }
      builder.Add(all, wire);
    }
    return std::make_shared<Shape>(TopoDS_Shape(along_chains(wires)), std::vector<Shape::NamedFace>());
  });
}

ShapePtr fill_surface(const std::string& feature, const std::vector<FillEdge>& boundary, const std::vector<gp_Pnt>& through) {
  return detail::run("fill", [&] {
    struct Side {
      TopoDS_Edge edge;
      TopoDS_Face support;
    };
    std::vector<Side> sides;
    bool tangent = false;
    for (std::size_t n = 0; n < boundary.size(); ++n) {
      const FillEdge& item = boundary[n];
      const std::string which = "fill: boundary " + std::to_string(n + 1);
      if (item.body == nullptr) {
        for (const PathCurve& curve : item.curve) {
          sides.push_back(Side{detail::model_edge(curve.curve), TopoDS_Face()});
        }
        continue;
      }
      TopoDS_Edge edge;
      if (!item.name.empty()) {
        const std::vector<int> found = item.body->find_edges(item.name);
        if (!found.empty()) {
          edge = item.body->edge(found.front());
        }
      }
      if (edge.IsNull()) {
        // the edge of the body nearest the point
        double best = std::numeric_limits<double>::max();
        const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(item.near);
        for (TopExp_Explorer it(item.body->occt(), TopAbs_EDGE); it.More(); it.Next()) {
          if (BRep_Tool::Degenerated(TopoDS::Edge(it.Current()))) {
            continue;
          }
          BRepExtrema_DistShapeShape apart(at, it.Current());
          if (apart.IsDone() && apart.Value() < best) {
            best = apart.Value();
            edge = TopoDS::Edge(it.Current());
          }
        }
      }
      if (edge.IsNull()) {
        throw std::invalid_argument(which + ": the edge is not there any more");
      }
      Side side{edge, TopoDS_Face()};
      if (item.tangent) {
        TopTools_IndexedDataMapOfShapeListOfShape around;
        TopExp::MapShapesAndAncestors(item.body->occt(), TopAbs_EDGE, TopAbs_FACE, around);
        if (!around.Contains(edge) || around.FindFromKey(edge).IsEmpty()) {
          throw std::invalid_argument(which + ": there is no surface beside the edge to be tangent to");
        }
        side.support = TopoDS::Face(around.FindFromKey(edge).First());
        if (!item.face.empty()) {
          for (int found : item.body->find_faces(item.face)) {
            for (const TopoDS_Shape& beside : around.FindFromKey(edge)) {
              if (beside.IsSame(item.body->face(found))) {
                side.support = item.body->face(found);
              }
            }
          }
        }
        tangent = true;
      }
      sides.push_back(side);
    }
    if (sides.empty()) {
      throw std::invalid_argument("fill: no boundary");
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
    for (const Side& side : sides) {
      edges->Append(side.edge);
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-2, false, wires);
    if (wires.IsNull() || wires->Length() != 1 || !BRep_Tool::IsClosed(wires->Value(1))) {
      throw std::invalid_argument("fill: the boundaries do not close up into one contour");
    }
    TopoDS_Face made;
    if (!tangent && through.empty()) {
      BRepBuilderAPI_MakeFace flat(TopoDS::Wire(wires->Value(1)), true);
      if (flat.IsDone() && BRepCheck_Analyzer(flat.Face()).IsValid()) {
        made = flat.Face();
      }
    }
    if (made.IsNull()) {
      // degree 2 follows the classic plain fill (areas within 0.05 %), a tangent one needs degree 3
      BRepOffsetAPI_MakeFilling filling(tangent ? 3 : 2, tangent ? 10 : 15, 2, false, 1.0e-5, 1.0e-4, 1.0e-2, 1.0e-1, 8, 9);
      for (const Side& side : sides) {
        if (side.support.IsNull()) {
          filling.Add(side.edge, GeomAbs_C0);
        } else {
          filling.Add(side.edge, side.support, GeomAbs_G1);
        }
      }
      for (const gp_Pnt& point : through) {
        filling.Add(point);
      }
      detail::build(filling);
      if (!filling.IsDone()) {
        throw std::runtime_error("fill: no surface could be fitted to the boundary");
      }
      if (filling.G0Error() > 0.1) {
        throw std::runtime_error("fill: no surface could be fitted to the boundary");
      }
      if (tangent && filling.G1Error() > 0.05) {  // radians
        throw std::runtime_error("fill: the surface cannot be made tangent to the surfaces around the boundary");
      }
      made = TopoDS::Face(filling.Shape());
    }
    detail::FaceNamer namer(made);
    for (TopExp_Explorer f(made, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "fill", std::string()));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

ShapePtr ruled_blend(const std::string& feature, const BlendEdge& first, const BlendEdge& second) {
  return detail::run("blend", [&] {
    struct Side {
      TopoDS_Edge edge;
      TopoDS_Face support;
      double t0 = 0, t1 = 0;  // the edge's parameters at the two ends joined
      bool straight = true;
    };
    const auto side_of = [](const BlendEdge& given, const std::string& which) {
      if (given.body == nullptr) {
        throw std::invalid_argument("blend: the " + which + " curve is missing");
      }
      Side side;
      if (!given.name.empty()) {
        const std::vector<int> found = given.body->find_edges(given.name);
        if (!found.empty()) {
          side.edge = given.body->edge(found.front());
        }
      }
      if (side.edge.IsNull()) {
        double best = std::numeric_limits<double>::max();
        const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(given.near);
        for (TopExp_Explorer it(given.body->occt(), TopAbs_EDGE); it.More(); it.Next()) {
          if (BRep_Tool::Degenerated(TopoDS::Edge(it.Current()))) {
            continue;
          }
          BRepExtrema_DistShapeShape apart(at, it.Current());
          if (apart.IsDone() && apart.Value() < best) {
            best = apart.Value();
            side.edge = TopoDS::Edge(it.Current());
          }
        }
      }
      if (side.edge.IsNull()) {
        throw std::invalid_argument("blend: the " + which + " curve is not there any more");
      }
      if (given.continuity > 0) {
        TopTools_IndexedDataMapOfShapeListOfShape around;
        TopExp::MapShapesAndAncestors(given.body->occt(), TopAbs_EDGE, TopAbs_FACE, around);
        if (!around.Contains(side.edge) || around.FindFromKey(side.edge).IsEmpty()) {
          throw std::invalid_argument("blend: there is no surface beside the " + which + " curve to be tangent to");
        }
        side.support = TopoDS::Face(around.FindFromKey(side.edge).First());
        if (!given.face.empty()) {
          for (int found : given.body->find_faces(given.face)) {
            for (const TopoDS_Shape& beside : around.FindFromKey(side.edge)) {
              if (beside.IsSame(given.body->face(found))) {
                side.support = given.body->face(found);
              }
            }
          }
        }
      }
      const BRepAdaptor_Curve curve(side.edge);
      side.t0 = curve.FirstParameter();
      side.t1 = curve.LastParameter();
      const gp_Pnt a = curve.Value(side.t0);
      const gp_Pnt b = curve.Value(side.t1);
      for (int i = 1; i < 8; ++i) {
        const gp_Pnt p = curve.Value(side.t0 + (side.t1 - side.t0) * i / 8.0);
        const double off = a.Distance(b) > 1.0e-9 ? gp_Vec(a, p).Crossed(gp_Vec(gp_Dir(gp_Vec(a, b)))).Magnitude() : a.Distance(p);
        side.straight = side.straight && off <= 1.0e-6 * std::max(1.0, a.Distance(b));
      }
      return side;
    };
    Side one = side_of(first, "first");
    Side two = side_of(second, "second");
    const BRepAdaptor_Curve c1(one.edge);
    const BRepAdaptor_Curve c2(two.edge);
    // the ends that answer one another
    if (c1.Value(one.t0).Distance(c2.Value(two.t0)) + c1.Value(one.t1).Distance(c2.Value(two.t1)) >
        c1.Value(one.t0).Distance(c2.Value(two.t1)) + c1.Value(one.t1).Distance(c2.Value(two.t0))) {
      std::swap(two.t0, two.t1);
    }
    TopoDS_Face made;
    if (first.continuity == 0 && second.continuity == 0 && (!one.straight || !two.straight)) {
      // straight lines between curved edges: the ends that answer one another start the two
      TopoDS_Edge other = two.edge;
      const bool swapped = two.t0 > two.t1;
      if (swapped != (one.edge.Orientation() == TopAbs_REVERSED)) {
        other.Reverse();
      }
      made = BRepFill::Face(one.edge, other);
    } else {
      if (!one.straight || !two.straight) {
        throw std::invalid_argument(
            "blend: a ruled surface can be tangent only between straight edges; take the supports away");
      }
      // the second fundamental form of the support at the corner, along `way`
      const auto bend_of = [](const TopoDS_Face& face, const gp_Pnt& at, const gp_Dir& way) {
        const BRepAdaptor_Surface surface(face);
        const occ::handle<Geom_Surface> support = BRep_Tool::Surface(face);
        const GeomAPI_ProjectPointOnSurf near(at, support);
        double u = 0, v = 0;
        near.LowerDistanceParameters(u, v);
        gp_Pnt p;
        gp_Vec du, dv, duu, dvv, duv;
        surface.D2(u, v, p, du, dv, duu, dvv, duv);
        gp_Vec normal = du.Crossed(dv);
        if (normal.Magnitude() < 1.0e-12) {
          return gp_Vec(0, 0, 0);
        }
        normal.Normalize();
        const double e = du.Dot(du), f = du.Dot(dv), g = dv.Dot(dv);
        const double wu = gp_Vec(way).Dot(du), wv = gp_Vec(way).Dot(dv);
        const double det = e * g - f * f;
        const double a = (wu * g - wv * f) / det;
        const double b = (wv * e - wu * f) / det;
        const double size = a * a * e + 2.0 * a * b * f + b * b * g;
        const double curvature = (a * a * duu.Dot(normal) + 2.0 * a * b * duv.Dot(normal) + b * b * dvv.Dot(normal)) / size;
        return normal * curvature;
      };
      const bool high = first.continuity > 1 || second.continuity > 1;
      std::array<occ::handle<Geom_BezierCurve>, 2> ends;
      for (int k = 0; k < 2; ++k) {
        const double t1 = k == 0 ? one.t0 : one.t1;
        const double t2 = k == 0 ? two.t0 : two.t1;
        const gp_Pnt from = c1.Value(t1);
        const gp_Pnt to = c2.Value(t2);
        const double chord = from.Distance(to);
        if (chord < 1.0e-7) {
          throw std::invalid_argument("blend: the curves meet; there is nothing to join between them");
        }
        const gp_Dir straight(gp_Vec(from, to));
        // leaving the first surface, arriving into the second
        const gp_Dir leave = first.continuity > 0 ? detail::across_edge(one.edge, one.support, t1) : straight;
        const gp_Dir arrive = second.continuity > 0 ? detail::across_edge(two.edge, two.support, t2).Reversed() : straight;
        // the length of the handles as classic CAD takes it (read from its export)
        const double half = std::cos(leave.Angle(arrive) / 2.0);
        const double handle = chord / (3.0 * std::max(0.25, half * half));
        const double h1 = handle * first.tension;
        const double h2 = handle * second.tension;
        const gp_Pnt p1 = from.Translated(gp_Vec(leave) * h1);
        const gp_Pnt p2 = to.Translated(gp_Vec(arrive) * -h2);
        if (!high) {
          NCollection_Array1<gp_Pnt> poles(1, 4);
          poles.SetValue(1, from);
          poles.SetValue(2, p1);
          poles.SetValue(3, p2);
          poles.SetValue(4, to);
          ends[k] = new Geom_BezierCurve(poles);
          continue;
        }
        const gp_Vec d0 = gp_Vec(leave) * (3.0 * h1);
        const gp_Vec d1 = gp_Vec(arrive) * (3.0 * h2);
        gp_Vec dd0 = (gp_Vec(from, p1) * -1.0 + gp_Vec(p1, p2)) * 6.0;
        gp_Vec dd1 = (gp_Vec(p1, p2) * -1.0 + gp_Vec(p2, to)) * 6.0;
        if (first.continuity == 2) {
          dd0 = bend_of(one.support, from, leave) * d0.SquareMagnitude();
        }
        if (second.continuity == 2) {
          dd1 = bend_of(two.support, to, arrive) * d1.SquareMagnitude();
        }
        NCollection_Array1<gp_Pnt> poles(1, 6);
        const gp_Pnt q1 = from.Translated(d0 / 5.0);
        const gp_Pnt q4 = to.Translated(d1 / -5.0);
        poles.SetValue(1, from);
        poles.SetValue(2, q1);
        poles.SetValue(3, gp_Pnt(q1.XYZ() * 2.0 - from.XYZ() + dd0.XYZ() / 20.0));
        poles.SetValue(4, gp_Pnt(q4.XYZ() * 2.0 - to.XYZ() + dd1.XYZ() / 20.0));
        poles.SetValue(5, q4);
        poles.SetValue(6, to);
        ends[k] = new Geom_BezierCurve(poles);
      }
      const occ::handle<Geom_Surface> ruled = GeomFill::Surface(ends[0], ends[1]);
      if (ruled.IsNull()) {
        throw std::runtime_error("blend: the surface could not be made");
      }
      made = BRepBuilderAPI_MakeFace(ruled, 1.0e-6).Face();
    }
    if (made.IsNull() || !BRepCheck_Analyzer(made).IsValid()) {
      throw std::runtime_error("blend: the surface could not be made");
    }
    detail::FaceNamer namer(made);
    for (TopExp_Explorer f(made, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "blend", std::string()));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

namespace {

// The curve carried on from `end` along `way` across the face it ends on: the straight line of the face's parameter plane
// (the classic "Extrapolate intersection on first element"), as far as the face goes. Null when the curve ends on the side
// of the face already.
TopoDS_Edge carried_across(const TopoDS_Shape& first, const gp_Pnt& end, const gp_Vec& way) {
  for (TopExp_Explorer f(first, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face);
    const GeomAPI_ProjectPointOnSurf nearest(end, surface);
    if (nearest.NbPoints() == 0 || nearest.LowerDistance() > 1.0e-3) {
      continue;
    }
    double u = 0, v = 0;
    nearest.LowerDistanceParameters(u, v);
    BRepClass_FaceClassifier within;
    within.Perform(face, gp_Pnt2d(u, v), 1.0e-7);
    if (within.State() == TopAbs_OUT) {
      continue;
    }
    gp_Pnt at;
    gp_Vec du, dv;
    surface->D1(u, v, at, du, dv);
    // the direction of the curve, as steps of the two parameters
    const double a = du.Dot(du), b = du.Dot(dv), c = dv.Dot(dv);
    const double e = du.Dot(way), g = dv.Dot(way);
    const double det = a * c - b * b;
    if (std::abs(det) < 1.0e-18 || way.Magnitude() < 1.0e-12) {
      continue;
    }
    const gp_Vec2d step((e * c - b * g) / det, (a * g - b * e) / det);
    if (step.Magnitude() < 1.0e-12) {
      continue;
    }
    const gp_Dir2d along(step);
    double u0, u1, v0, v1;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const double most = 2.0 * std::hypot(u1 - u0, v1 - v0);
    const double stride = most / 2000.0;
    const auto inside = [&](double t) {
      BRepClass_FaceClassifier here;
      here.Perform(face, gp_Pnt2d(u + along.X() * t, v + along.Y() * t), 1.0e-9);
      return here.State() != TopAbs_OUT;
    };
    double reach = 0.0;
    while (reach + stride <= most && inside(reach + stride)) {
      reach += stride;
    }
    double beyond = reach + stride;
    for (int i = 0; i < 40; ++i) {
      const double middle = 0.5 * (reach + beyond);
      (inside(middle) ? reach : beyond) = middle;
    }
    if (surface->Value(u + along.X() * reach, v + along.Y() * reach).Distance(end) < 1.0e-3) {
      return TopoDS_Edge();
    }
    const occ::handle<Geom2d_Line> line = new Geom2d_Line(gp_Pnt2d(u, v), along);
    TopoDS_Edge made = BRepBuilderAPI_MakeEdge(line, surface, 0.0, reach);
    BRepLib::BuildCurves3d(made, 1.0e-6);
    return made;
  }
  return TopoDS_Edge();
}

}  // namespace

ShapePtr surface_intersection(const std::vector<const Shape*>& bodies, const std::vector<double>& data) {
  if (data.size() < 15) {
    throw std::invalid_argument("intersection: bad input");
  }
  return detail::run("intersection", [&] {
    // A plane is made a face large enough to reach everything of the other element.
    Bnd_Box box;
    for (const Shape* body : bodies) {
      BRepBndLib::Add(body->occt(), box);
    }
    if (box.IsVoid()) {
      throw std::invalid_argument("intersection: one of the two elements must be a surface or a solid");
    }
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    const gp_Pnt middle(0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1));
    const double size = 2.0 * std::sqrt(box.SquareExtent()) + 10.0;
    TopoDS_Shape elements[2];
    std::size_t next = 0;
    for (int i = 0; i < 2; ++i) {
      const double* d = data.data() + 7 * i;
      if (d[0] == 0.0) {
        elements[i] = bodies.at(next++)->occt();
        continue;
      }
      const gp_Pln plane(gp_Pnt(d[1], d[2], d[3]), gp_Dir(d[4], d[5], d[6]));
      double u = 0, v = 0;
      ElSLib::Parameters(plane, middle, u, v);
      elements[i] = BRepBuilderAPI_MakeFace(plane, u - size, u + size, v - size, v + size).Face();
    }
    BRepAlgoAPI_Section section(elements[0], elements[1], false);
    section.Approximation(true);
    section.ComputePCurveOn1(true);
    section.Build();
    if (!section.IsDone()) {
      throw std::runtime_error("intersection: the elements could not be intersected");
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
    for (TopExp_Explorer e(section.Shape(), TopAbs_EDGE); e.More(); e.Next()) {
      edges->Append(e.Current());
    }
    if (edges->IsEmpty()) {
      throw std::invalid_argument("intersection: the elements do not meet in a curve");
    }
    if (data[14] != 0.0 && data[0] == 0.0) {
      // The ends of the curve that no other edge goes on from.
      std::vector<std::pair<gp_Pnt, gp_Vec>> ends;
      for (int i = 1; i <= edges->Length(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges->Value(i)));
        for (const bool last : {false, true}) {
          gp_Pnt at;
          gp_Vec way;
          curve.D1(last ? curve.LastParameter() : curve.FirstParameter(), at, way);
          ends.emplace_back(at, last ? way : -way);
        }
      }
      std::vector<TopoDS_Edge> more;
      for (std::size_t i = 0; i < ends.size(); ++i) {
        bool joined = false;
        for (std::size_t k = 0; k < ends.size(); ++k) {
          joined = joined || (k != i && ends[k].first.Distance(ends[i].first) < 1.0e-4);
        }
        if (!joined) {
          const TopoDS_Edge made = carried_across(elements[0], ends[i].first, ends[i].second);
          if (!made.IsNull()) {
            more.push_back(made);
          }
        }
      }
      for (const TopoDS_Edge& edge : more) {
        edges->Append(edge);
      }
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-4, false, wires);
    return std::make_shared<Shape>(TopoDS_Shape(along_chains(wires)), std::vector<Shape::NamedFace>());
  });
}

ShapePtr curve_projection(const Path& curves, const std::vector<const Shape*>& bodies, const std::vector<std::string>& names,
                          const std::vector<double>& data) {
  if (data.size() < 11) {
    throw std::invalid_argument("projection: bad input");
  }
  return detail::run("projection", [&] {
    const gp_Dir direction(data[0], data[1], data[2]);
    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
    std::size_t next = 0;
    const Shape* support_body = data[3] == 0.0 ? bodies.at(next++) : nullptr;
    if (data[10] != 0.0) {
      const Shape* holder = bodies.at(next++);
      const std::vector<int> found = names.at(0).empty() ? std::vector<int>() : holder->find_edges(names.at(0));
      for (const int index : found) {
        edges->Append(holder->edge(index));
      }
      if (found.empty()) {
        // an edge without a name: the one nearest the point it was picked at
        if (data.size() < 14) {
          throw std::invalid_argument("projection: the edge is not there any more");
        }
        const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(gp_Pnt(data[11], data[12], data[13]));
        double best = std::numeric_limits<double>::max();
        TopoDS_Edge nearest;
        for (TopExp_Explorer e(holder->occt(), TopAbs_EDGE); e.More(); e.Next()) {
          const BRepExtrema_DistShapeShape apart(at, e.Current());
          if (apart.IsDone() && apart.Value() < best) {
            best = apart.Value();
            nearest = TopoDS::Edge(e.Current());
          }
        }
        if (nearest.IsNull()) {
          throw std::invalid_argument("projection: the edge is not there any more");
        }
        edges->Append(nearest);
      }
    }
    for (const PathCurve& curve : curves) {
      edges->Append(detail::model_edge(curve.curve));
    }
    if (edges->IsEmpty()) {
      throw std::invalid_argument("projection: nothing to project");
    }
    TopoDS_Shape support;
    if (support_body != nullptr) {
      support = support_body->occt();
    } else {
      // A face of the plane large enough to take everything projected.
      const gp_Pln plane(gp_Pnt(data[4], data[5], data[6]), gp_Dir(data[7], data[8], data[9]));
      Bnd_Box box;
      for (int i = 1; i <= edges->Length(); ++i) {
        BRepBndLib::Add(edges->Value(i), box);
      }
      double x0, y0, z0, x1, y1, z1;
      box.Get(x0, y0, z0, x1, y1, z1);
      const double slant = std::abs(plane.Axis().Direction().Dot(direction));
      if (slant < 1.0e-6) {
        throw std::invalid_argument("projection: the direction runs along the support plane");
      }
      const gp_Pnt middle(0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1));
      const double reach = (std::sqrt(box.SquareExtent()) + plane.Distance(middle) + 10.0) / slant;
      double u = 0, v = 0;
      ElSLib::Parameters(plane, middle, u, v);
      support = BRepBuilderAPI_MakeFace(plane, u - 2.0 * reach, u + 2.0 * reach, v - 2.0 * reach, v + 2.0 * reach).Face();
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-4, false, wires);
    occ::handle<NCollection_HSequence<TopoDS_Shape>> made = new NCollection_HSequence<TopoDS_Shape>();
    for (int i = 1; i <= wires->Length(); ++i) {
      BRepProj_Projection projection(wires->Value(i), support, direction);
      if (!projection.IsDone()) {
        continue;
      }
      for (TopExp_Explorer e(projection.Shape(), TopAbs_EDGE); e.More(); e.Next()) {
        made->Append(e.Current());
      }
    }
    if (made->IsEmpty()) {
      throw std::invalid_argument("projection: nothing of the element falls on the support along this direction");
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> joined;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(made, 1.0e-4, false, joined);
    return std::make_shared<Shape>(TopoDS_Shape(along_chains(joined)), std::vector<Shape::NamedFace>());
  });
}

namespace {

// A chain of edges as one polynomial B-spline over 0..1, quintic as the classic own (a rational arc made polynomial).
occ::handle<Geom_BSplineCurve> one_curve(const std::vector<TopoDS_Edge>& edges) {
  occ::handle<NCollection_HSequence<TopoDS_Shape>> loose = new NCollection_HSequence<TopoDS_Shape>();
  for (const TopoDS_Edge& edge : edges) {
    loose->Append(edge);
  }
  occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(loose, 1.0e-4, false, wires);
  if (wires->Length() != 1) {
    throw std::invalid_argument("multi-sections surface: a section or a guide is in several pieces");
  }
  const BRepAdaptor_CompCurve whole(TopoDS::Wire(wires->Value(1)), true);
  const occ::handle<Adaptor3d_Curve> adaptor = whole.ShallowCopy();
  const Approx_Curve3d approximate(adaptor, 1.0e-7, GeomAbs_C2, 40, 5);
  if (!approximate.HasResult()) {
    throw std::runtime_error("multi-sections surface: a section or a guide could not be taken");
  }
  occ::handle<Geom_BSplineCurve> curve = approximate.Curve();
  NCollection_Array1<double> knots(1, curve->NbKnots());
  curve->Knots(knots);
  const double first = knots(1), span = knots(curve->NbKnots()) - first;
  for (int i = 1; i <= curve->NbKnots(); ++i) {
    knots(i) = (knots(i) - first) / span;
  }
  curve->SetKnots(knots);
  return curve;
}

// The values of a B-spline basis (flat knots, degree) at `t`, and of its derivative of order `order`: a row over all poles.
std::vector<double> basis_row(const NCollection_Array1<double>& flat, int degree, int poles, double t, int order) {
  std::vector<double> row(static_cast<std::size_t>(poles), 0.0);
  int first = 0;
  math_Matrix values(1, order + 1, 1, degree + 1, 0.0);
  BSplCLib::EvalBsplineBasis(order, degree + 1, flat, t, first, values);
  for (int k = 1; k <= degree + 1; ++k) {
    row[static_cast<std::size_t>(first + k - 2)] = values(order + 1, k);
  }
  return row;
}

// The Greville abscissae of a knot sequence: where each pole mostly acts.
std::vector<double> greville(const NCollection_Array1<double>& flat, int degree, int poles) {
  std::vector<double> at;
  for (int i = 1; i <= poles; ++i) {
    double sum = 0.0;
    for (int k = 1; k <= degree; ++k) {
      sum += flat(i + k);
    }
    at.push_back(sum / degree);
  }
  return at;
}

// The poles of a spline of a given knot sequence from vectors it has to take at its Greville abscissae.
std::vector<gp_XYZ> fitted(const NCollection_Array1<double>& flat, int degree, int poles, const std::vector<gp_XYZ>& values) {
  const std::vector<double> at = greville(flat, degree, poles);
  math_Matrix basis(1, poles, 1, poles, 0.0);
  for (int i = 1; i <= poles; ++i) {
    const std::vector<double> row = basis_row(flat, degree, poles, at[static_cast<std::size_t>(i - 1)], 0);
    for (int k = 1; k <= poles; ++k) {
      basis(i, k) = row[static_cast<std::size_t>(k - 1)];
    }
  }
  math_Gauss solve(basis);
  if (!solve.IsDone()) {
    throw std::runtime_error("multi-sections surface: a curve could not be fitted");
  }
  std::vector<gp_XYZ> result(static_cast<std::size_t>(poles));
  for (int c = 1; c <= 3; ++c) {
    math_Vector right(1, poles), left(1, poles);
    for (int i = 1; i <= poles; ++i) {
      right(i) = values[static_cast<std::size_t>(i - 1)].Coord(c);
    }
    solve.Solve(right, left);
    for (int i = 1; i <= poles; ++i) {
      result[static_cast<std::size_t>(i - 1)].SetCoord(c, left(i));
    }
  }
  return result;
}

// The same knots and degree for all the sections, with knots enough across that a direction fitted over them follows.
void alike(std::vector<occ::handle<Geom_BSplineCurve>>& curves) {
  std::vector<double> knots;
  for (int i = 1; i < 32; ++i) {
    knots.push_back(i / 32.0);
  }
  for (const auto& curve : curves) {
    curve->IncreaseDegree(5);
    for (int i = 2; i < curve->NbKnots(); ++i) {
      knots.push_back(curve->Knot(i));
    }
  }
  std::sort(knots.begin(), knots.end());
  std::vector<double> wanted;
  for (const double knot : knots) {
    if (wanted.empty() || knot - wanted.back() > 1.0e-6) {
      wanted.push_back(knot);
    }
  }
  // every section gets every knot, with the multiplicity of the section that has it most
  std::vector<int> times(wanted.size(), 1);
  for (const auto& curve : curves) {
    for (int i = 2; i < curve->NbKnots(); ++i) {
      for (std::size_t k = 0; k < wanted.size(); ++k) {
        if (std::abs(wanted[k] - curve->Knot(i)) <= 1.0e-6) {
          times[k] = std::max(times[k], curve->Multiplicity(i));
        }
      }
    }
  }
  for (const auto& curve : curves) {
    for (std::size_t k = 0; k < wanted.size(); ++k) {
      curve->InsertKnot(wanted[k], times[k], 1.0e-6, false);
    }
  }
  for (const auto& curve : curves) {
    if (curve->NbPoles() != curves.front()->NbPoles()) {
      throw std::runtime_error("multi-sections surface: the sections could not be made alike");
    }
  }
}

// Where each guide crosses the sections, as a share of the way along them: the same on every section.
std::vector<double> guide_places(const std::vector<occ::handle<Geom_BSplineCurve>>& guides,
                                 const std::vector<occ::handle<Geom_BSplineCurve>>& sections) {
  std::vector<double> across;
  for (std::size_t g = 0; g < guides.size(); ++g) {
    double sum = 0.0, low = 1.0, high = 0.0;
    for (std::size_t i = 0; i < sections.size(); ++i) {
      // where this guide meets the section
      double best = std::numeric_limits<double>::max(), where = 0.0;
      for (int k = 0; k <= 200; ++k) {
        const double v = k / 200.0;
        const gp_Pnt point = sections[i]->Value(v);
        const GeomAPI_ProjectPointOnCurve nearest(point, guides[g]);
        double apart = std::min(point.Distance(guides[g]->StartPoint()), point.Distance(guides[g]->EndPoint()));
        if (nearest.NbPoints() > 0) {
          apart = std::min(apart, nearest.LowerDistance());
        }
        if (apart < best) {
          best = apart;
          where = v;
        }
      }
      for (double step = 1.0 / 400.0; step > 1.0e-7; step *= 0.5) {
        for (const double v : {where - step, where + step}) {
          if (v < 0.0 || v > 1.0) {
            continue;
          }
          const gp_Pnt point = sections[i]->Value(v);
          const GeomAPI_ProjectPointOnCurve nearest(point, guides[g]);
          double apart = std::min(point.Distance(guides[g]->StartPoint()), point.Distance(guides[g]->EndPoint()));
          if (nearest.NbPoints() > 0) {
            apart = std::min(apart, nearest.LowerDistance());
          }
          if (apart < best) {
            best = apart;
            where = v;
          }
        }
      }
      if (best > 1.0e-2) {
        throw std::invalid_argument("multi-sections surface: guide " + std::to_string(g + 1) + " misses section "
                                    + std::to_string(i + 1) + " by " + std::to_string(best) + " mm");
      }
      sum += where;
      low = std::min(low, where);
      high = std::max(high, where);
    }
    if (high - low > 0.02) {
      throw std::invalid_argument("multi-sections surface: guide " + std::to_string(g + 1)
                                  + " crosses the sections at very different places along them (not made yet)");
    }
    across.push_back(sum / static_cast<double>(sections.size()));
  }
  return across;
}

// The surface through the sections with the tangents of supports at its first or last one: across the sections (v) the
// sections' own splines, through them (u) a cubic spline per pole, clamped to the support's direction or left free.
occ::handle<Geom_BSplineSurface> skinned(std::vector<occ::handle<Geom_BSplineCurve>> sections,
                                         const std::array<TopTools_ListOfShape, 2>& supports,
                                         const std::vector<occ::handle<Geom_BSplineCurve>>& guides) {
  const std::vector<double> places = guides.empty() ? std::vector<double>() : guide_places(guides, sections);
  alike(sections);
  const int count = static_cast<int>(sections.size());
  const int across = sections.front()->NbPoles();
  const int degree = sections.front()->Degree();
  NCollection_Array1<double> flat(1, across + degree + 1);
  sections.front()->KnotSequence(flat);
  const std::vector<double> at = greville(flat, degree, across);
  // where the sections stand along u: by the distances between them
  std::vector<double> station(static_cast<std::size_t>(count), 0.0);
  for (int i = 1; i < count; ++i) {
    double distance = 0.0;
    for (const double v : {0.0, 0.5, 1.0}) {
      distance += sections[static_cast<std::size_t>(i - 1)]->Value(v).Distance(sections[static_cast<std::size_t>(i)]->Value(v)) / 3.0;
    }
    station[static_cast<std::size_t>(i)] = station[static_cast<std::size_t>(i - 1)] + std::max(distance, 1.0e-6);
  }
  for (double& value : station) {
    value /= station.back();
  }
  // the derivative through u at an end with a support: square to the section in the support's tangent plane, as long as
  // the way to the next section is
  std::array<std::vector<gp_XYZ>, 2> leave;
  for (int end = 0; end < 2; ++end) {
    if (supports[static_cast<std::size_t>(end)].IsEmpty()) {
      continue;
    }
    const auto& section = sections[static_cast<std::size_t>(end == 0 ? 0 : count - 1)];
    const auto& next = sections[static_cast<std::size_t>(end == 0 ? 1 : count - 2)];
    const double span = end == 0 ? station[1] - station[0] : station[static_cast<std::size_t>(count - 1)] - station[static_cast<std::size_t>(count - 2)];
    // The direction at v: square to the section in the support's tangent plane, leaning along the section as much as
    // the guides lean there (their polynomial between them), so that the surface leaves along its guides and the later
    // correction onto them does not disturb the tangency.
    const auto frame_at = [&](double v, gp_Vec& square, gp_Vec& along_section, gp_Vec& chord) {
      gp_Pnt point;
      gp_Vec tangent;
      section->D1(v, point, tangent);
      double best = std::numeric_limits<double>::max();
      gp_Vec normal;
      for (const TopoDS_Shape& shape : supports[static_cast<std::size_t>(end)]) {
        const TopoDS_Face face = TopoDS::Face(shape);
        const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face);
        const GeomAPI_ProjectPointOnSurf nearest(point, surface);
        if (nearest.NbPoints() > 0 && nearest.LowerDistance() < best) {
          best = nearest.LowerDistance();
          double s = 0, t = 0;
          nearest.LowerDistanceParameters(s, t);
          gp_Pnt on;
          gp_Vec du, dv;
          surface->D1(s, t, on, du, dv);
          normal = du.Crossed(dv);
        }
      }
      if (best > 1.0e-2 || normal.Magnitude() < 1.0e-12) {
        throw std::invalid_argument("multi-sections surface: a support does not run along its section");
      }
      gp_Vec way = normal.Crossed(tangent);
      if (way.Magnitude() < 1.0e-12) {
        throw std::runtime_error("multi-sections surface: a support gives no direction");
      }
      way.Normalize();
      chord = gp_Vec(point, next->Value(v));
      // into the surface at the first section, and arriving at the last one
      if (way.Dot(end == 0 ? chord : -chord) < 0.0) {
        way.Reverse();
      }
      square = way;
      gp_Vec unit = normal.Normalized();
      along_section = way.Crossed(unit);
      if (along_section.Dot(tangent) < 0.0) {
        along_section.Reverse();
      }
    };
    std::vector<double> lean;
    for (std::size_t g = 0; g < guides.size(); ++g) {
      gp_Vec square, along_section, chord;
      frame_at(places[g], square, along_section, chord);
      // the guide's direction where it meets the section; a guide that ends there has no foot square onto it
      const gp_Pnt met = section->Value(places[g]);
      const GeomAPI_ProjectPointOnCurve nearest(met, guides[g]);
      double parameter = met.Distance(guides[g]->StartPoint()) < met.Distance(guides[g]->EndPoint()) ? guides[g]->FirstParameter()
                                                                                                   : guides[g]->LastParameter();
      if (nearest.NbPoints() > 0 && nearest.LowerDistance() <= met.Distance(guides[g]->Value(parameter))) {
        parameter = nearest.LowerDistanceParameter();
      }
      double leaning = 0.0;
      gp_Pnt on;
      gp_Vec way;
      guides[g]->D1(parameter, on, way);
      if (way.Dot(square) < 0.0) {
        way.Reverse();
      }
      const double ahead = way.Dot(square);
      if (ahead > 1.0e-9) {
        leaning = way.Dot(along_section) / ahead;
      }
      lean.push_back(leaning);
    }
    std::vector<gp_XYZ> directions;
    for (const double v : at) {
      gp_Vec square, along_section, chord;
      frame_at(v, square, along_section, chord);
      double leaning = 0.0;
      for (std::size_t g = 0; g < guides.size(); ++g) {
        double weight = 1.0;
        for (std::size_t other = 0; other < guides.size(); ++other) {
          if (other != g) {
            weight *= (v - places[other]) / (places[g] - places[other]);
          }
        }
        leaning += weight * lean[g];
      }
      directions.push_back(((square + along_section * leaning) * (chord.Magnitude() / span)).XYZ());
    }
    leave[static_cast<std::size_t>(end)] = fitted(flat, degree, across, directions);
  }
  const int order = 3;
  const int along = count + 2;
  NCollection_Array1<double> uflat(1, along + order + 1);
  int k = 1;
  for (int i = 0; i <= order; ++i) {
    uflat(k++) = 0.0;
  }
  for (int i = 1; i < count - 1; ++i) {
    uflat(k++) = station[static_cast<std::size_t>(i)];
  }
  for (int i = 0; i <= order; ++i) {
    uflat(k++) = 1.0;
  }
  math_Matrix basis(1, along, 1, along, 0.0);
  const auto put = [&basis, along](int row, const std::vector<double>& values) {
    for (int c = 1; c <= along; ++c) {
      basis(row, c) = values[static_cast<std::size_t>(c - 1)];
    }
  };
  for (int i = 0; i < count; ++i) {
    put(i + 1, basis_row(uflat, order, along, station[static_cast<std::size_t>(i)], 0));
  }
  for (int end = 0; end < 2; ++end) {
    put(count + 1 + end, basis_row(uflat, order, along, end == 0 ? 0.0 : 1.0, supports[static_cast<std::size_t>(end)].IsEmpty() ? 2 : 1));
  }
  math_Gauss solve(basis);
  if (!solve.IsDone()) {
    throw std::runtime_error("multi-sections surface: the sections could not be surfaced");
  }
  NCollection_Array2<gp_Pnt> poles(1, along, 1, across);
  for (int j = 1; j <= across; ++j) {
    gp_XYZ column[64];
    for (int c = 1; c <= 3; ++c) {
      math_Vector right(1, along, 0.0), left(1, along);
      for (int i = 0; i < count; ++i) {
        right(i + 1) = sections[static_cast<std::size_t>(i)]->Pole(j).XYZ().Coord(c);
      }
      for (int end = 0; end < 2; ++end) {
        if (!leave[static_cast<std::size_t>(end)].empty()) {
          right(count + 1 + end) = leave[static_cast<std::size_t>(end)][static_cast<std::size_t>(j - 1)].Coord(c);
        }
      }
      solve.Solve(right, left);
      for (int i = 1; i <= along; ++i) {
        gp_Pnt pole = c == 1 ? gp_Pnt() : poles(i, j);
        pole.SetCoord(c, left(i));
        poles.SetValue(i, j, pole);
      }
    }
    (void)column;
  }
  NCollection_Array1<double> uknots(1, count), vknots(1, sections.front()->NbKnots());
  NCollection_Array1<int> umults(1, count), vmults(1, sections.front()->NbKnots());
  for (int i = 1; i <= count; ++i) {
    uknots(i) = station[static_cast<std::size_t>(i - 1)];
    umults(i) = i == 1 || i == count ? order + 1 : 1;
  }
  sections.front()->Knots(vknots);
  sections.front()->Multiplicities(vmults);
  return new Geom_BSplineSurface(poles, uknots, vknots, umults, vmults, order, degree);
}

// The surface corrected onto guides that run through its sections anywhere across them: each guide moves the line of the
// surface where it crosses the sections onto itself; between the guides the correction runs as the polynomial through them
// (one guide: the same everywhere; two: even from one to the other), and it fades to nothing at the sections.
occ::handle<Geom_BSplineSurface> onto_guides(occ::handle<Geom_BSplineSurface> surface,
                                             const std::vector<occ::handle<Geom_BSplineCurve>>& guides,
                                             const std::vector<occ::handle<Geom_BSplineCurve>>& sections) {
  // u runs through the sections, v across them
  double u0, u1, v0, v1;
  surface->Bounds(u0, u1, v0, v1);
  std::vector<double> across = guide_places(guides, sections);
  for (double& v : across) {
    v = v0 + (v1 - v0) * v;
  }
  for (std::size_t a = 0; a < across.size(); ++a) {
    for (std::size_t b = a + 1; b < across.size(); ++b) {
      if (std::abs(across[a] - across[b]) < 0.01 * (v1 - v0)) {
        throw std::invalid_argument("multi-sections surface: two guides run at the same place of the sections");
      }
    }
  }
  if (static_cast<int>(guides.size()) > surface->VDegree() + 1) {
    throw std::invalid_argument("multi-sections surface: at most six guides, so far");
  }
  const int spans = 60;
  for (int i = 1; i < spans; ++i) {
    surface->InsertUKnot(u0 + (u1 - u0) * i / spans, 1, (u1 - u0) * 1.0e-6, false);
  }
  const int nu = surface->NbUPoles(), nv = surface->NbVPoles();
  NCollection_Array1<double> uflat(1, nu + surface->UDegree() + 1), vflat(1, nv + surface->VDegree() + 1);
  surface->UKnotSequence(uflat);
  surface->VKnotSequence(vflat);
  const std::vector<double> uat = greville(uflat, surface->UDegree(), nu);
  std::vector<std::vector<gp_XYZ>> moves;
  for (std::size_t g = 0; g < guides.size(); ++g) {
    std::vector<gp_XYZ> offsets;
    for (const double u : uat) {
      const gp_Pnt point = surface->Value(u, across[g]);
      const GeomAPI_ProjectPointOnCurve nearest(point, guides[g]);
      gp_Pnt onto = point.Distance(guides[g]->StartPoint()) < point.Distance(guides[g]->EndPoint()) ? guides[g]->StartPoint() : guides[g]->EndPoint();
      if (nearest.NbPoints() > 0 && nearest.LowerDistance() <= point.Distance(onto)) {
        onto = nearest.NearestPoint();
      }
      offsets.push_back(onto.XYZ() - point.XYZ());
    }
    moves.push_back(fitted(uflat, surface->UDegree(), nu, offsets));
  }
  // the share of each guide at each row of poles: its polynomial, taken exactly by the spline across
  std::vector<std::vector<gp_XYZ>> shares;
  const std::vector<double> vat = greville(vflat, surface->VDegree(), nv);
  for (std::size_t g = 0; g < guides.size(); ++g) {
    std::vector<gp_XYZ> values;
    for (const double v : vat) {
      double weight = 1.0;
      for (std::size_t other = 0; other < guides.size(); ++other) {
        if (other != g) {
          weight *= (v - across[other]) / (across[g] - across[other]);
        }
      }
      values.emplace_back(weight, 0.0, 0.0);
    }
    shares.push_back(fitted(vflat, surface->VDegree(), nv, values));
  }
  for (int i = 1; i <= nu; ++i) {
    for (int j = 1; j <= nv; ++j) {
      gp_XYZ pole = surface->Pole(i, j).XYZ();
      for (std::size_t g = 0; g < guides.size(); ++g) {
        pole += moves[g][static_cast<std::size_t>(i - 1)] * shares[g][static_cast<std::size_t>(j - 1)].X();
      }
      surface->SetPole(i, j, gp_Pnt(pole));
    }
  }
  return surface;
}

// The open patch through sections that all run the same way, corrected onto its guides.
TopoDS_Shape open_patch(const std::vector<occ::handle<Geom_BSplineCurve>>& through,
                        const std::vector<occ::handle<Geom_BSplineCurve>>& guides) {
  BRepOffsetAPI_ThruSections loft(false, false, 1.0e-7);
  loft.SetMaxDegree(5);
  for (const auto& section : through) {
    loft.AddWire(BRepBuilderAPI_MakeWire(TopoDS_Edge(BRepBuilderAPI_MakeEdge(section))));
  }
  detail::build(loft);
  if (!loft.IsDone()) {
    throw std::runtime_error("multi-sections surface: the sections could not be surfaced");
  }
  TopExp_Explorer first(loft.Shape(), TopAbs_FACE);
  if (!first.More()) {
    throw std::runtime_error("multi-sections surface: no surface came of the sections");
  }
  if (guides.empty()) {
    return loft.Shape();
  }
  occ::handle<Geom_BSplineSurface> surface =
      GeomConvert::SurfaceToBSplineSurface(BRep_Tool::Surface(TopoDS::Face(first.Current())));
  surface = occ::handle<Geom_BSplineSurface>::DownCast(surface->Copy());
  // which way runs through the sections: u is wanted
  double u0, u1, v0, v1;
  surface->Bounds(u0, u1, v0, v1);
  const gp_Pnt middle = through.front()->Value(0.5);
  if (surface->Value(u0, 0.5 * (v0 + v1)).Distance(middle) > surface->Value(0.5 * (u0 + u1), v0).Distance(middle)) {
    surface->ExchangeUV();
  }
  // and v across them the way the first section runs
  surface->Bounds(u0, u1, v0, v1);
  if (surface->Value(u0, v0).Distance(through.front()->StartPoint()) > surface->Value(u0, v1).Distance(through.front()->StartPoint())) {
    surface->VReverse();
  }
  return BRepBuilderAPI_MakeFace(onto_guides(surface, guides, through), 1.0e-6).Face();
}

// A closed section as its edges in order, measured by length: places on it are shares 0..1 of the way round.
struct SectionLoop {
  std::vector<occ::handle<Geom_BSplineCurve>> edges;   // each running the way round
  std::vector<double> ends;                            // the share where each edge ends
  double length = 0.0;

  static SectionLoop of(const std::vector<TopoDS_Edge>& loose) {
    occ::handle<NCollection_HSequence<TopoDS_Shape>> all = new NCollection_HSequence<TopoDS_Shape>();
    for (const TopoDS_Edge& edge : loose) {
      all->Append(edge);
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(all, 1.0e-4, false, wires);
    if (wires->Length() != 1) {
      throw std::invalid_argument("multi-sections surface: a section is in several pieces");
    }
    SectionLoop loop;
    for (BRepTools_WireExplorer e(TopoDS::Wire(wires->Value(1))); e.More(); e.Next()) {
      const TopoDS_Edge edge = e.Current();
      double first = 0, last = 0;
      const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(edge, first, last);
      if (curve.IsNull()) {
        continue;
      }
      occ::handle<Geom_BSplineCurve> made = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(curve, first, last));
      if (e.Orientation() == TopAbs_REVERSED) {
        made->Reverse();
      }
      loop.edges.push_back(made);
    }
    loop.measure();
    return loop;
  }

  void measure() {
    ends.clear();
    length = 0.0;
    for (const auto& edge : edges) {
      const GeomAdaptor_Curve curve(edge);
      length += GCPnts_AbscissaPoint::Length(curve, 1.0e-8);
      ends.push_back(length);
    }
    for (double& end : ends) {
      end /= length;
    }
  }

  // The edge a share lies on and the parameter of that edge.
  std::pair<std::size_t, double> where(double share) const {
    share -= std::floor(share);
    std::size_t i = 0;
    while (i + 1 < ends.size() && share > ends[i]) {
      ++i;
    }
    const double from = i == 0 ? 0.0 : ends[i - 1];
    const GeomAdaptor_Curve curve(edges[i]);
    const double along = std::clamp((share - from) * length, 0.0, (ends[i] - from) * length);
    const GCPnts_AbscissaPoint at(1.0e-8, curve, along, curve.FirstParameter());
    return {i, at.IsDone() ? at.Parameter() : curve.FirstParameter()};
  }

  gp_Pnt value(double share) const {
    const auto [i, t] = where(share);
    return edges[i]->Value(t);
  }

  // The way round turned over.
  void reverse() {
    std::reverse(edges.begin(), edges.end());
    for (auto& edge : edges) {
      edge->Reverse();
    }
    measure();
  }

  // Which way it turns: the area's normal.
  gp_Vec turning() const {
    gp_Vec sum(0, 0, 0);
    gp_Pnt last = value(0.0);
    for (int i = 1; i <= 96; ++i) {
      const gp_Pnt next = value(i / 96.0);
      sum += gp_Vec(last.XYZ()).Crossed(gp_Vec(next.XYZ()));
      last = next;
    }
    return sum;
  }

  // The share nearest to a point, and how far.
  std::pair<double, double> nearest(const gp_Pnt& point) const {
    double best = std::numeric_limits<double>::max(), at = 0.0;
    for (int i = 0; i < 400; ++i) {
      if (const double d = value(i / 400.0).Distance(point); d < best) {
        best = d;
        at = i / 400.0;
      }
    }
    for (double step = 1.0 / 800.0; step > 1.0e-9; step *= 0.5) {
      for (const double share : {at - step, at + step}) {
        if (const double d = value(share).Distance(point); d < best) {
          best = d;
          at = share - std::floor(share);
        }
      }
    }
    return {at, best};
  }

  // The edges from one share on to another (more than 0, at most once round).
  std::vector<occ::handle<Geom_BSplineCurve>> part(double from, double to) const {
    std::vector<occ::handle<Geom_BSplineCurve>> made;
    double at = from;
    for (std::size_t guard = 0; at < to - 1.0e-7 && guard < 4 * edges.size() + 4; ++guard) {
      const double turn = std::floor(at + 1.0e-9);
      std::size_t i = 0;
      while (i + 1 < ends.size() && at - turn >= ends[i] - 1.0e-7) {
        ++i;
      }
      if (at - turn >= 1.0 - 1.0e-7) {
        i = 0;
      }
      const double base = at - turn >= 1.0 - 1.0e-7 ? turn + 1.0 : turn;
      const double begin = base + (i == 0 ? 0.0 : ends[i - 1]), end = base + ends[i];
      const double until = std::min(end, to);
      const GeomAdaptor_Curve curve(edges[i]);
      const auto parameter = [&](double share) {
        if (share <= begin + 1.0e-7) {
          return curve.FirstParameter();
        }
        if (share >= end - 1.0e-7) {
          return curve.LastParameter();
        }
        const GCPnts_AbscissaPoint place(1.0e-8, curve, (share - begin) * length, curve.FirstParameter());
        return place.Parameter();
      };
      const double a = parameter(at), b = parameter(until);
      if (b - a > 1.0e-9) {
        occ::handle<Geom_BSplineCurve> piece = occ::handle<Geom_BSplineCurve>::DownCast(edges[i]->Copy());
        piece->Segment(a, b);
        made.push_back(piece);
      }
      at = until;
    }
    return made;
  }
};

// Weights of the values at `places` for a natural cubic spline through them, taken at t (linear for two places).
std::vector<double> spline_weights(const std::vector<double>& places, double t) {
  const std::size_t n = places.size();
  std::size_t at = 0;
  while (at + 2 < n && t > places[at + 1]) {
    ++at;
  }
  std::vector<double> weights(n, 0.0);
  for (std::size_t one = 0; one < n; ++one) {
    std::vector<double> value(n, 0.0), second(n, 0.0), slope(n, 0.0);
    value[one] = 1.0;
    for (std::size_t i = 1; i + 1 < n; ++i) {
      const double sig = (places[i] - places[i - 1]) / (places[i + 1] - places[i - 1]);
      const double p = sig * second[i - 1] + 2.0;
      second[i] = (sig - 1.0) / p;
      slope[i] = (value[i + 1] - value[i]) / (places[i + 1] - places[i]) - (value[i] - value[i - 1]) / (places[i] - places[i - 1]);
      slope[i] = (6.0 * slope[i] / (places[i + 1] - places[i - 1]) - sig * slope[i - 1]) / p;
    }
    for (std::size_t i = n - 1; i-- > 1;) {
      second[i] = second[i] * second[i + 1] + slope[i];
    }
    const double h = places[at + 1] - places[at], a = (places[at + 1] - t) / h, b = (t - places[at]) / h;
    weights[one] = a * value[at] + b * value[at + 1] + ((a * a * a - a) * second[at] + (b * b * b - b) * second[at + 1]) * h * h / 6.0;
  }
  return weights;
}

// Closed sections with guides. Between two guides, at every height each section is turned and scaled until its ends lie on
// the two guides, and the sections so placed are blended - the way the classic surfaces run.
void guided_fields(BRepBuilderAPI_Sewing& sewing, const std::vector<SectionLoop>& loops,
                   const std::vector<occ::handle<Geom_BSplineCurve>>& guides, const std::vector<std::vector<double>>& crossing) {
  const std::size_t sections = loops.size(), count = guides.size();
  // how far along each guide every section lies, and the sections' heights 0..1 common to all guides
  std::vector<std::vector<double>> along(count, std::vector<double>(sections, 0.0));
  std::vector<double> heights(sections, 0.0);
  for (std::size_t g = 0; g < count; ++g) {
    const GeomAdaptor_Curve guide(guides[g]);
    for (std::size_t i = 0; i < sections; ++i) {
      const gp_Pnt point = loops[i].value(crossing[i][g]);
      const GeomAPI_ProjectPointOnCurve nearest(point, guides[g]);
      double apart = point.Distance(guides[g]->StartPoint()), t = guides[g]->FirstParameter();
      if (point.Distance(guides[g]->EndPoint()) < apart) {
        apart = point.Distance(guides[g]->EndPoint());
        t = guides[g]->LastParameter();
      }
      if (nearest.NbPoints() > 0 && nearest.LowerDistance() < apart) {
        t = nearest.LowerDistanceParameter();
      }
      along[g][i] = GCPnts_AbscissaPoint::Length(guide, guide.FirstParameter(), t, 1.0e-9);
    }
    const double whole = along[g].back() - along[g].front();
    for (std::size_t i = 0; i < sections; ++i) {
      if (std::abs(whole) < 1.0e-6 || (i > 0 && (along[g][i] - along[g][i - 1]) * whole <= 0.0)) {
        throw std::invalid_argument("multi-sections surface: guide " + std::to_string(g + 1) + " does not cross the sections in their order");
      }
      heights[i] += (along[g][i] - along[g].front()) / whole / static_cast<double>(count);
    }
  }
  const auto on_guide = [&](std::size_t g, double t) {
    std::size_t i = 0;
    while (i + 2 < sections && t > heights[i + 1]) {
      ++i;
    }
    const double length = along[g][i] + (t - heights[i]) / (heights[i + 1] - heights[i]) * (along[g][i + 1] - along[g][i]);
    const GeomAdaptor_Curve guide(guides[g]);
    const GCPnts_AbscissaPoint place(1.0e-9, guide, length, guide.FirstParameter());
    return guides[g]->Value(place.IsDone() ? place.Parameter() : guide.FirstParameter());
  };

  std::vector<std::size_t> order(count);
  for (std::size_t g = 0; g < count; ++g) {
    order[g] = g;
  }
  std::sort(order.begin(), order.end(), [&crossing](std::size_t a, std::size_t b) { return crossing[0][a] < crossing[0][b]; });

  constexpr int across = 32;
  const int up = 32 * static_cast<int>(sections - 1);
  for (std::size_t j = 0; j < order.size(); ++j) {
    const std::size_t one = order[j], two = order[(j + 1) % order.size()];
    std::vector<double> from(sections), span(sections);
    std::vector<double> splits{0.0, 1.0};
    for (std::size_t i = 0; i < sections; ++i) {
      from[i] = crossing[i][one];
      span[i] = crossing[i][two] - from[i];
      while (span[i] <= 1.0e-6) {
        span[i] += 1.0;
      }
      for (const double end : loops[i].ends) {
        double share = end - from[i];
        share = (share - std::floor(share)) / span[i];
        bool near = share > 1.0;
        for (const double other : splits) {
          near = near || std::abs(other - share) < 5.0e-3;
        }
        if (!near) {
          splits.push_back(share);
        }
      }
    }
    std::sort(splits.begin(), splits.end());
    for (std::size_t k = 0; k + 1 < splits.size(); ++k) {
      std::vector<std::vector<gp_Pnt>> curve(sections, std::vector<gp_Pnt>(across + 1));
      std::vector<gp_Pnt> first(sections), last(sections);
      for (std::size_t i = 0; i < sections; ++i) {
        for (int a = 0; a <= across; ++a) {
          const double s = splits[k] + (splits[k + 1] - splits[k]) * a / across;
          curve[i][static_cast<std::size_t>(a)] = loops[i].value(from[i] + s * span[i]);
        }
        first[i] = loops[i].value(from[i]);
        last[i] = loops[i].value(from[i] + span[i]);
      }
      NCollection_Array2<gp_Pnt> points(1, up + 1, 1, across + 1);
      for (int r = 0; r <= up; ++r) {
        const double t = r / static_cast<double>(up);
        const gp_Pnt a = on_guide(one, t), b = on_guide(two, t);
        const std::vector<double> weights = spline_weights(heights, t);
        std::vector<gp_Quaternion> turn(sections);
        std::vector<double> scale(sections);
        for (std::size_t i = 0; i < sections; ++i) {
          const gp_Vec own(first[i], last[i]), now(a, b);
          if (own.Magnitude() < 1.0e-6 || now.Magnitude() < 1.0e-6) {
            throw std::invalid_argument("multi-sections surface: two guides meet");
          }
          turn[i].SetRotation(own, now);
          scale[i] = now.Magnitude() / own.Magnitude();
        }
        for (int c = 0; c <= across; ++c) {
          gp_XYZ sum(0, 0, 0);
          for (std::size_t i = 0; i < sections; ++i) {
            const gp_Vec placed = turn[i].Multiply(gp_Vec(first[i], curve[i][static_cast<std::size_t>(c)])) * scale[i];
            sum += (a.XYZ() + placed.XYZ()) * weights[i];
          }
          points.SetValue(r + 1, c + 1, gp_Pnt(sum));
        }
      }
      GeomAPI_PointsToBSplineSurface made;
      made.Interpolate(points, Approx_IsoParametric);
      if (!made.IsDone()) {
        throw std::runtime_error("multi-sections surface: a field between the guides could not be surfaced");
      }
      sewing.Add(BRepBuilderAPI_MakeFace(made.Surface(), 1.0e-6).Face());
    }
  }
}

// Closed sections: all turn the same way round. Without guides each starts where it lies nearest to the one before it (the
// closing points set to face each other, the distances between corresponding points the smallest) unless the starts are to
// be kept; the sections are split alike at all their corners. The sections themselves are not moved. With guides each is
// split where the guides cross it, and every field between two guides is a patch of its own.
ShapePtr closed_loft(const std::string& feature, std::vector<SectionLoop> loops, const std::vector<occ::handle<Geom_BSplineCurve>>& guides,
                     bool keep_starts) {
  for (std::size_t i = 1; i < loops.size(); ++i) {
    if (loops[i].turning().Dot(loops[i - 1].turning()) < 0.0) {
      loops[i].reverse();
    }
  }
  BRepBuilderAPI_Sewing sewing(1.0e-4, true, true, true, false);
  if (guides.empty()) {
    std::vector<double> start(loops.size(), 0.0);
    constexpr int samples = 96;
    for (std::size_t i = 1; i < loops.size() && !keep_starts; ++i) {
      std::vector<gp_Pnt> before(samples);
      for (int k = 0; k < samples; ++k) {
        before[static_cast<std::size_t>(k)] = loops[i - 1].value(start[i - 1] + k / static_cast<double>(samples));
      }
      const auto cost = [&](double shift) {
        double sum = 0.0;
        for (int k = 0; k < samples; ++k) {
          sum += before[static_cast<std::size_t>(k)].SquareDistance(loops[i].value(shift + k / static_cast<double>(samples)));
        }
        return sum;
      };
      double best = std::numeric_limits<double>::max(), at = 0.0;
      for (int k = 0; k < samples; ++k) {
        if (const double c = cost(k / static_cast<double>(samples)); c < best) {
          best = c;
          at = k / static_cast<double>(samples);
        }
      }
      for (double step = 0.5 / samples; step > 1.0e-7; step *= 0.5) {
        for (const double shift : {at - step, at + step}) {
          if (const double c = cost(shift); c < best) {
            best = c;
            at = shift;
          }
        }
      }
      start[i] = at - std::floor(at);
    }
    // every corner of every section is a split of all of them
    std::vector<double> splits{0.0, 1.0};
    for (std::size_t i = 0; i < loops.size(); ++i) {
      for (const double end : loops[i].ends) {
        double share = end - start[i];
        share -= std::floor(share);
        bool near = false;
        for (const double other : splits) {
          near = near || std::abs(other - share) < 2.0e-3;
        }
        if (!near) {
          splits.push_back(share);
        }
      }
    }
    std::sort(splits.begin(), splits.end());
    for (std::size_t s = 0; s + 1 < splits.size(); ++s) {
      BRepOffsetAPI_ThruSections loft(false, false, 1.0e-7);
      loft.SetMaxDegree(5);
      for (std::size_t i = 0; i < loops.size(); ++i) {
        std::vector<TopoDS_Edge> edges;
        for (const auto& piece : loops[i].part(start[i] + splits[s], start[i] + splits[s + 1])) {
          edges.push_back(BRepBuilderAPI_MakeEdge(piece));
        }
        // a piece of a section as one edge, so that the same number of edges stands on every section
        const occ::handle<Geom_BSplineCurve> whole = one_curve(edges);
        loft.AddWire(BRepBuilderAPI_MakeWire(TopoDS_Edge(BRepBuilderAPI_MakeEdge(whole))));
      }
      detail::build(loft);
      if (!loft.IsDone()) {
        throw std::runtime_error("multi-sections surface: the sections could not be surfaced");
      }
      for (TopExp_Explorer f(loft.Shape(), TopAbs_FACE); f.More(); f.Next()) {
        sewing.Add(f.Current());
      }
    }
  } else {
    if (guides.size() < 2) {
      throw std::invalid_argument("multi-sections surface: closed sections take two guides or more, or none");
    }
    // where each guide crosses each section
    std::vector<std::vector<double>> crossing(loops.size(), std::vector<double>(guides.size(), 0.0));
    for (std::size_t i = 0; i < loops.size(); ++i) {
      for (std::size_t g = 0; g < guides.size(); ++g) {
        double best = std::numeric_limits<double>::max();
        for (int k = 0; k < 400; ++k) {
          const gp_Pnt point = loops[i].value(k / 400.0);
          const GeomAPI_ProjectPointOnCurve nearest(point, guides[g]);
          double apart = std::min(point.Distance(guides[g]->StartPoint()), point.Distance(guides[g]->EndPoint()));
          if (nearest.NbPoints() > 0) {
            apart = std::min(apart, nearest.LowerDistance());
          }
          if (apart < best) {
            best = apart;
            crossing[i][g] = k / 400.0;
          }
        }
        // the end of the guide that meets the section is nearer found than the sampling
        for (const gp_Pnt& end : {guides[g]->StartPoint(), guides[g]->EndPoint()}) {
          const auto [share, apart] = loops[i].nearest(end);
          if (apart <= best) {
            best = apart;
            crossing[i][g] = share;
          }
        }
        if (best > 1.0e-2) {
          throw std::invalid_argument("multi-sections surface: guide " + std::to_string(g + 1) + " misses section "
                                      + std::to_string(i + 1) + " by " + std::to_string(best) + " mm");
        }
      }
    }
    guided_fields(sewing, loops, guides, crossing);
  }
  sewing.Perform();
  const TopoDS_Shape result = sewing.SewedShape();
  detail::FaceNamer namer(result);
  int number = 0;
  for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
    if (namer.contains(f.Current())) {
      namer.add(f.Current(), face_name(feature, "loft", std::to_string(++number)));
    }
  }
  namer.finish();
  return namer.shape();
}

}  // namespace

ShapePtr multi_loft(const std::string& feature, const Path& curves, const std::vector<const Shape*>& bodies,
                    const std::vector<std::string>& names, const std::vector<double>& data) {
  if (data.size() < 2) {
    throw std::invalid_argument("multi-sections surface: bad input");
  }
  const int sections = static_cast<int>(data[0]), guide_count = static_cast<int>(data[1]);
  if (sections < 2 || data.size() < 3 + 5 * static_cast<std::size_t>(sections + guide_count)) {
    throw std::invalid_argument("multi-sections surface: two or more sections are needed");
  }
  return detail::run("multi-sections surface", [&] {
    std::size_t next_curve = 0, next_body = 0;
    std::vector<occ::handle<Geom_BSplineCurve>> taken;
    std::array<TopTools_ListOfShape, 2> supports;   // the faces beside the first and the last section that stay tangent
    std::vector<std::vector<TopoDS_Edge>> raw;      // the sections' edges as they came
    const bool keep_starts = data[2] != 0.0;
    for (int element = 0; element < sections + guide_count; ++element) {
      const double* d = data.data() + 3 + 5 * element;
      std::vector<TopoDS_Edge> edges;
      for (int i = 0; i < static_cast<int>(d[0]); ++i) {
        edges.push_back(detail::model_edge(curves.at(next_curve++).curve));
      }
      if (d[0] == 0.0) {
        const Shape* holder = bodies.at(next_body);
        const std::string& name = names.at(next_body++);
        const std::vector<int> found = name.empty() ? std::vector<int>() : holder->find_edges(name);
        for (const int index : found) {
          edges.push_back(holder->edge(index));
        }
        if (found.empty()) {
          const TopoDS_Vertex point = BRepBuilderAPI_MakeVertex(gp_Pnt(d[1], d[2], d[3]));
          double best = std::numeric_limits<double>::max();
          TopoDS_Edge nearest;
          for (TopExp_Explorer e(holder->occt(), TopAbs_EDGE); e.More(); e.Next()) {
            const BRepExtrema_DistShapeShape apart(point, e.Current());
            if (apart.IsDone() && apart.Value() < best) {
              best = apart.Value();
              nearest = TopoDS::Edge(e.Current());
            }
          }
          if (nearest.IsNull()) {
            throw std::invalid_argument("multi-sections surface: an edge is not there any more");
          }
          edges.push_back(nearest);
        }
        if (d[4] != 0.0 && element < sections) {
          if (element != 0 && element != sections - 1) {
            throw std::invalid_argument("multi-sections surface: tangency is held at the first and the last section only");
          }
          TopTools_IndexedDataMapOfShapeListOfShape around;
          TopExp::MapShapesAndAncestors(holder->occt(), TopAbs_EDGE, TopAbs_FACE, around);
          for (const TopoDS_Edge& edge : edges) {
            if (around.Contains(edge)) {
              for (const TopoDS_Shape& face : around.FindFromKey(edge)) {
                supports[element == 0 ? 0 : 1].Append(face);
              }
            }
          }
        }
      }
      // closed sections are not made one smooth curve: their corners have to stay
      if (element < sections) {
        raw.push_back(edges);
        double apart = 0.0;
        occ::handle<NCollection_HSequence<TopoDS_Shape>> loose = new NCollection_HSequence<TopoDS_Shape>();
        for (const TopoDS_Edge& edge : edges) {
          loose->Append(edge);
        }
        occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
        ShapeAnalysis_FreeBounds::ConnectEdgesToWires(loose, 1.0e-4, false, wires);
        if (wires->Length() == 1 && BRep_Tool::IsClosed(wires->Value(1))) {
          taken.push_back(occ::handle<Geom_BSplineCurve>());
          (void)apart;
          continue;
        }
      }
      taken.push_back(one_curve(edges));
    }
    {
      int closed_count = 0;
      for (int i = 0; i < sections; ++i) {
        closed_count += taken[static_cast<std::size_t>(i)].IsNull() ? 1 : 0;
      }
      if (closed_count != 0) {
        if (closed_count != sections) {
          throw std::invalid_argument("multi-sections surface: the sections must be all open or all closed");
        }
        if (!supports[0].IsEmpty() || !supports[1].IsEmpty()) {
          throw std::invalid_argument("multi-sections surface: tangency is taken for open sections only, so far");
        }
        std::vector<SectionLoop> loops;
        for (const auto& edges : raw) {
          loops.push_back(SectionLoop::of(edges));
        }
        return closed_loft(feature, loops, {taken.begin() + sections, taken.end()}, keep_starts);
      }
    }
    std::vector<occ::handle<Geom_BSplineCurve>> through(taken.begin(), taken.begin() + sections);
    const std::vector<occ::handle<Geom_BSplineCurve>> guides(taken.begin() + sections, taken.end());
    const bool tangent = !supports[0].IsEmpty() || !supports[1].IsEmpty();
    // Open sections all run the same way: each is turned to lie as near as it can to the one before it.
    for (std::size_t i = 1; i < through.size(); ++i) {
      const auto& last = through[i - 1];
      const auto& here = through[i];
      const double straight = last->StartPoint().Distance(here->StartPoint()) + last->EndPoint().Distance(here->EndPoint());
      const double turned = last->StartPoint().Distance(here->EndPoint()) + last->EndPoint().Distance(here->StartPoint());
      if (turned < straight) {
        here->Reverse();
      }
    }
    TopoDS_Shape result;
    if (tangent) {
      occ::handle<Geom_BSplineSurface> surface = skinned(through, supports, guides);
      if (!guides.empty()) {
        surface = onto_guides(surface, guides, through);
      }
      result = BRepBuilderAPI_MakeFace(surface, 1.0e-6).Face();
    } else {
      result = open_patch(through, guides);
    }
    detail::FaceNamer namer(result);
    int number = 0;
    for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "loft", std::to_string(++number)));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

ShapePtr surface_boundary(const Shape& body, const std::string& edge, const gp_Pnt& near, bool picked, int propagation,
                          const std::vector<gp_Pnt>& limits) {
  return detail::run("boundary", [&] {
    TopTools_IndexedDataMapOfShapeListOfShape around;
    TopExp::MapShapesAndAncestors(body.occt(), TopAbs_EDGE, TopAbs_FACE, around);
    std::vector<TopoDS_Edge> free;
    for (int i = 1; i <= around.Extent(); ++i) {
      const TopoDS_Edge candidate = TopoDS::Edge(around.FindKey(i));
      if (!BRep_Tool::Degenerated(candidate) && around(i).Extent() == 1 &&
          !BRep_Tool::IsClosed(candidate, TopoDS::Face(around(i).First()))) {
        free.push_back(candidate);
      }
    }
    if (free.empty()) {
      throw std::invalid_argument("boundary: the surface is closed, it has no boundary");
    }
    int start = -1;
    if (picked) {
      TopoDS_Edge wanted;
      if (!edge.empty()) {
        const std::vector<int> found = body.find_edges(edge);
        if (!found.empty()) {
          wanted = body.edge(found.front());
        }
      }
      double best = std::numeric_limits<double>::max();
      const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(near);
      for (std::size_t i = 0; i < free.size(); ++i) {
        if (!wanted.IsNull()) {
          if (free[i].IsSame(wanted)) {
            start = static_cast<int>(i);
          }
          continue;
        }
        BRepExtrema_DistShapeShape apart(at, free[i]);
        if (apart.IsDone() && apart.Value() < best) {
          best = apart.Value();
          start = static_cast<int>(i);
        }
      }
      if (start < 0) {
        throw std::invalid_argument("boundary: the edge picked is not on the surface's boundary");
      }
    }
    // the two ends of an edge, with the direction the edge has there (out of the edge)
    struct End {
      gp_Pnt at;
      gp_Vec out;
    };
    const auto end_of = [](const TopoDS_Edge& e, int which) {
      const BRepAdaptor_Curve curve(e);
      End end;
      gp_Vec way;
      curve.D1(which == 0 ? curve.FirstParameter() : curve.LastParameter(), end.at, way);
      end.out = which == 0 ? -way : way;
      return end;
    };
    constexpr double touch = 1.0e-4;
    const auto limit_at = [&limits](const gp_Pnt& p) {
      return std::any_of(limits.begin(), limits.end(), [&p](const gp_Pnt& limit) { return limit.Distance(p) < 1.0e-3; });
    };
    std::vector<bool> taken(free.size(), picked ? false : true);
    if (picked) {
      taken[static_cast<std::size_t>(start)] = true;
      // from both ends of the picked edge onwards, edge by edge
      for (int side = 0; side < 2 && propagation != 3; ++side) {
        std::size_t current = static_cast<std::size_t>(start);
        int through = side;  // the end of `current` the way goes out of
        for (std::size_t guard = 0; guard < free.size(); ++guard) {
          const End here = end_of(free[current], through);
          if (propagation != 0 && limit_at(here.at)) {
            break;
          }
          std::size_t next = free.size();
          int next_through = 0;
          for (std::size_t i = 0; i < free.size() && next == free.size(); ++i) {
            if (taken[i]) {
              continue;
            }
            for (int which = 0; which < 2; ++which) {
              const End there = end_of(free[i], which);
              if (there.at.Distance(here.at) > touch) {
                continue;
              }
              // without a kink: the way goes straight on into the next edge
              if (propagation == 2 && here.out.Magnitude() > 1.0e-9 && there.out.Magnitude() > 1.0e-9 &&
                  here.out.Angle(there.out.Reversed()) > 0.0087) {
                continue;
              }
              next = i;
              next_through = 1 - which;
              break;
            }
          }
          if (next == free.size()) {
            break;
          }
          taken[next] = true;
          current = next;
          through = next_through;
        }
      }
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
    for (std::size_t i = 0; i < free.size(); ++i) {
      if (taken[i]) {
        edges->Append(free[i]);
      }
    }
    occ::handle<NCollection_HSequence<TopoDS_Shape>> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-4, false, wires);
    return std::make_shared<Shape>(along_chains(wires));
  });
}

ShapePtr revolve_sheet(const std::string& feature, const std::vector<Path>& chains, const gp_Ax1& axis,
                       double angle1, double angle2) {
  detail::require_finite("the angle", angle1);
  detail::require_finite("the second angle", angle2);
  const double total = angle1 + angle2;
  if (!(total > 0.0) || angle1 < 0.0 || angle2 < 0.0 || total > kFullTurn + 1.0e-9) {
    throw std::invalid_argument("surface revolution: the angles must not be negative and add up to "
                                "more than zero and at most a full turn");
  }
  return detail::run("surface revolution", [&] {
    SheetParts parts;
    gp_Trsf back;
    back.SetRotation(axis, -angle2);
    for (const Path& chain : chains) {
      const ChainWire wire = moved(chain_wire(chain), back);
      const bool full = total >= kFullTurn - 1.0e-9;
      const auto revol = full ? std::make_unique<BRepPrimAPI_MakeRevol>(wire.wire, axis)
                              : std::make_unique<BRepPrimAPI_MakeRevol>(wire.wire, axis, total);
      detail::build(*revol);
      if (!revol->IsDone()) {
        throw std::runtime_error("the curves could not be revolved");
      }
      parts.add(revol->Shape());
      parts.name(*revol, feature, wire);
    }
    return parts.shape("surface revolution");
  });
}

ShapePtr sweep_sheet(const std::string& feature, const std::vector<Path>& chains, const Path& path,
                     const gp_Pln& plane, double extent1, double extent2, SweepOrientation orientation) {
  for (const double extent : {extent1, extent2}) {
    if (!(extent >= 0.0 && extent <= 1.0)) {
      throw std::invalid_argument("surface sweep: a fraction of the path must be between 0 and 1");
    }
  }
  if (!(extent1 + extent2 > 0.0)) {
    throw std::invalid_argument("surface sweep: the sweep covers none of the path");
  }
  return detail::run("surface sweep", [&] {
    const detail::Spine spine(detail::path_wire(path));
    const double length = spine.length();
    SheetParts parts;
    for (const Path& chain : chains) {
      const ChainWire wire = chain_wire(chain);
      // Where the path meets the curves' plane, nearest their start.
      const BRepAdaptor_Curve first(wire.edges.front().first);
      const double at = spine.locate(plane, first.Value(first.FirstParameter()));
      const double after = spine.closed() ? length : length - at;
      const double before = spine.closed() ? length : at;
      const double to = at + extent1 * after;
      const double from = at - extent2 * before;
      // The path from the curves on, and back from them reversed; each
      // pipe shell starts at the curves.
      if (to - at > 1.0e-9) {
        const TopoDS_Wire ahead = spine.part(at, to);
        parts.add(pipe_of(wire, ahead, path, orientation, parts, feature));
      }
      if (at - from > 1.0e-9) {
        const TopoDS_Wire behind = TopoDS::Wire(spine.part(from, at).Reversed());
        parts.add(pipe_of(wire, behind, path, orientation, parts, feature));
      }
    }
    return parts.shape("surface sweep");
  });
}

ShapePtr loft_sheet(const std::string& feature, const std::vector<Path>& sections, bool ruled, bool closed,
                    bool merge_tangent) {
  if (sections.size() < 2) {
    throw std::invalid_argument("surface loft: two or more sections are needed");
  }
  return detail::run("surface loft", [&] {
    std::vector<ChainWire> wires;
    for (const Path& section : sections) {
      wires.push_back(chain_wire(section));
    }
    const bool open = !BRep_Tool::IsClosed(wires.front().wire);
    for (const ChainWire& wire : wires) {
      if (BRep_Tool::IsClosed(wire.wire) == open) {
        throw std::invalid_argument("surface loft: the sections must be all open or all closed");
      }
    }
    // Tangent Edges: Merge (mitcad#2162): each chain's runs of tangent
    // curves joined; chains that each became one smooth closed edge start
    // at corresponding points and loft as they are.
    bool aligned = false;
    if (merge_tangent) {
      std::vector<detail::MergeSection> merging;
      for (const ChainWire& wire : wires) {
        detail::MergeSection one;
        one.named.wire = wire.wire;
        one.named.edges = wire.edges;
        merging.push_back(std::move(one));
      }
      aligned = detail::merge_tangent_edges(merging);
      for (std::size_t i = 0; i < wires.size(); ++i) {
        wires[i].wire = merging[i].named.wire;
        wires[i].edges = merging[i].named.edges;
      }
    }
    // Closed sections on planes at an angle (mitcad#3154): matched here,
    // the same way round about their planes' normals turned along the way
    // between them, where OCCT's matching could pair them mirrored. The
    // first wire stays as it is (its edges name the faces).
    if (!aligned && !open) {
      std::vector<TopoDS_Wire> closed_wires;
      for (const ChainWire& wire : wires) {
        closed_wires.push_back(wire.wire);
      }
      if (detail::align_closed_sections(closed_wires)) {
        aligned = true;
        for (std::size_t i = 0; i < wires.size(); ++i) {
          wires[i].wire = closed_wires[i];
        }
      }
    }
    const bool met = open && join_meeting_ends(wires, Precision::Confusion());
    BRepOffsetAPI_ThruSections loft(false, ruled, 1.0e-6);
    loft.CheckCompatibility(!aligned);
    for (const ChainWire& wire : wires) {
      loft.AddWire(wire.wire);
    }
    if (closed) {
      loft.AddWire(wires.front().wire);
    }
    detail::build(loft);
    if (!loft.IsDone()) {
      throw std::runtime_error("the sections could not be lofted");
    }
    std::vector<std::pair<TopoDS_Shape, std::string>> named;
    for (const auto& [edge, curve] : wires.front().edges) {
      const TopoDS_Shape face = loft.GeneratedFace(edge);
      if (!face.IsNull()) {
        named.emplace_back(face, face_name(feature, "side", curve));
      }
    }
    SheetParts parts;
    parts.add(met ? with_meeting_points(loft.Shape(), named) : loft.Shape());
    for (const auto& [face, name] : named) {
      parts.name(face, name);
    }
    return parts.shape("surface loft");
  });
}

ShapePtr helix_sheet(const std::string& feature, const std::vector<Path>& chains, const gp_Ax1& axis, double pitch,
                     double revolutions, bool left_handed, const HelixSheetOptions& options) {
  detail::require_positive("helix pitch", pitch);
  detail::require_positive("helix revolutions", revolutions);
  detail::require_finite("helix growth", options.growth);
  bool ends = false;
  for (const double end : {options.start_flat, options.start_transition, options.end_transition, options.end_flat}) {
    detail::require_finite("helix end angle", end);
    if (end < 0.0) {
      throw std::invalid_argument("the helix's end angles must not be negative");
    }
    ends = ends || end > 0.0;
  }
  return detail::run("surface helix", [&] {
    SheetParts parts;
    const gp_Dir up = axis.Direction();
    for (const Path& chain : chains) {
      const ChainWire wire = chain_wire(chain);
      if (options.growth != 0.0 || ends) {
        // A growth or ends: the solid helix's motion (mitcad#1797).
        HelixSweepSpec spec;
        spec.feature = feature;
        spec.axis = axis;
        spec.pitch = pitch;
        spec.revolutions = revolutions;
        spec.left_handed = left_handed;
        spec.growth = options.growth;
        spec.start_flat = options.start_flat;
        spec.start_transition = options.start_transition;
        spec.end_transition = options.end_transition;
        spec.end_flat = options.end_flat;
        const detail::ScrewedWire swept = detail::screwed_wire(wire.wire, spec);
        parts.add(swept.shape);
        for (const auto& [edge, faces] : swept.faces) {
          for (const auto& [own, curve] : wire.edges) {
            if (own.IsSame(edge)) {
              for (const TopoDS_Shape& face : faces) {
                parts.name(face, face_name(feature, "side", curve));
              }
            }
          }
        }
        continue;
      }
      // A helix through the curves' middle: with the axis as the fixed
      // binormal every helix of the axis and pitch moves the curves alike,
      // by the screw motion (as the solid helix's profiles move).
      Bnd_Box box;
      BRepBndLib::Add(wire.wire, box);
      if (box.IsVoid()) {
        throw std::invalid_argument("surface helix: a chain has no extent");
      }
      const gp_Pnt middle((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2.0);
      const gp_Vec offset(axis.Location(), middle);
      const double along = offset.Dot(gp_Vec(up));
      const gp_Vec radial = offset - gp_Vec(up) * along;
      double radius = radial.Magnitude();
      gp_Dir x = detail::any_normal(up);
      if (radius > Precision::Confusion()) {
        x = gp_Dir(radial);
      } else {
        radius = 1.0;
      }
      gp_Ax3 axes(axis.Location().Translated(gp_Vec(up) * along), up, x);
      if (left_handed) {
        axes.YReverse();
      }
      // On the unrolled cylinder the helix is a line: a turn rises a pitch.
      const occ::handle<Geom_Surface> surface = new Geom_CylindricalSurface(axes, radius);
      const gp_Vec2d step(kFullTurn, pitch);
      const occ::handle<Geom2d_Line> line = new Geom2d_Line(gp_Pnt2d(0.0, 0.0), gp_Dir2d(step));
      BRepBuilderAPI_MakeEdge helix(line, surface, 0.0, revolutions * step.Magnitude());
      if (!helix.IsDone()) {
        throw std::runtime_error("surface helix: the helix could not be built");
      }
      TopoDS_Edge edge = helix.Edge();
      const int samples = std::max(32, static_cast<int>(std::ceil(revolutions * 32.0)));
      BRepLib::BuildCurves3d(edge, 1.0e-7, GeomAbs_C1, 14, samples);
      const TopoDS_Wire spine = BRepBuilderAPI_MakeWire(edge).Wire();
      BRepOffsetAPI_MakePipeShell pipe(spine);
      pipe.SetTolerance(1.0e-6, 1.0e-6, 1.0e-2);
      pipe.SetMode(up);
      pipe.Add(wire.wire, false, false);
      detail::build(pipe);
      if (!pipe.IsDone()) {
        throw std::runtime_error("the curves could not be moved along the helix");
      }
      parts.add(pipe.Shape());
      parts.name(pipe, feature, wire);
    }
    return parts.shape("surface helix");
  });
}

} // namespace mitcad::geometry
