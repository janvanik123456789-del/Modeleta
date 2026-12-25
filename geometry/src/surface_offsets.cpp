// SPDX-License-Identifier: MIT
#include "mitcad/geometry/surface_offsets.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include "mitcad/geometry/surface_sweeps.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include <BRepAdaptor_Curve.hxx>
#include <TopoDS_Solid.hxx>
#include <Geom_SphericalSurface.hxx>
#include <BRepPrimAPI_MakeHalfSpace.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <gp_Ax2d.hxx>
#include <gp_Trsf2d.hxx>
#include <NCollection_HSequence.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <Geom2dConvert.hxx>
#include <ShapeFix_Face.hxx>
#include <Geom2d_BezierCurve.hxx>
#include <GCE2d_MakeSegment.hxx>
#include <BRepLib.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <Poly_Triangulation.hxx>
#include <Bnd_Box.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepBndLib.hxx>
#include <NCollection_Array2.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Geom_BezierSurface.hxx>
#include <GeomFill.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFill.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <GeomConvert_ApproxSurface.hxx>
#include <BOPAlgo_Builder.hxx>
#include <BOPTools_AlgoTools3D.hxx>
#include <IntTools_Context.hxx>
#include <BRepTools.hxx>
#include <BRepTools_History.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomConvert.hxx>
#include <GeomLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_BoundedSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_Surface.hxx>
#include <Geom2d_Curve.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_List.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax1.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>
#include <gp_Vec2d.hxx>

// Extend past trimmed boundaries of curved faces (mitcad#2525).
#include <BRepLib.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom_BezierSurface.hxx>
#include <Geom_OffsetSurface.hxx>
#include <NCollection_Array2.hxx>
#include <Precision.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Trsf.hxx>

// A negative Extend distance and Extend up to an object (mitcad#3666).
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepOffsetAPI_NormalProjection.hxx>
#include <Bnd_Box.hxx>
#include <ElSLib.hxx>
#include <Standard_Failure.hxx>

#include "face_select.hpp"
#include "free_loops.hpp"
#include "spine.hpp"
#include "history.hpp"
#include "mitcad/geometry/surfaces.hpp"
#include "offset_checks.hpp"
#include "sheet_edges.hpp"
#include "util.hpp"

namespace mitcad::geometry {
namespace {

constexpr double kTolerance = 1.0e-6;
// Faces sewn after a ruled strip or an extension: their edges meet within
// this.
constexpr double kSewing = 1.0e-4;

// The faces' images in an operation's history.
std::vector<TopoDS_Shape> faces_from(const NCollection_List<TopoDS_Shape>& shapes) {
  std::vector<TopoDS_Shape> faces;
  for (const TopoDS_Shape& s : shapes) {
    if (s.ShapeType() == TopAbs_FACE) {
      faces.push_back(s);
    }
  }
  return faces;
}

// A point in the middle of the face's parameters and the unit normal
// there, the face's orientation applied; false where there is none.
bool middle_normal(const TopoDS_Face& face, gp_Pnt& point, gp_Vec& normal) {
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  BRepGProp_Face props(face);
  props.Normal((u1 + u2) / 2, (v1 + v2) / 2, point, normal);
  if (normal.Magnitude() < 1.0e-12) {
    return false;
  }
  normal.Normalize();
  return true;
}

// Whether `image` lies `distance` along the normal of `original` (the
// point that far from its middle is on the image's surface).
bool along_normal(const TopoDS_Face& original, const TopoDS_Shape& image, double distance, double tolerance) {
  gp_Pnt p;
  gp_Vec n;
  if (!middle_normal(original, p, n)) {
    return true;
  }
  const occ::handle<Geom_Surface> target = BRep_Tool::Surface(TopoDS::Face(image));
  if (target.IsNull()) {
    return true;
  }
  GeomAPI_ProjectPointOnSurf projection(p.Translated(n * distance), target);
  return projection.NbPoints() > 0 && projection.LowerDistance() <= tolerance;
}

// --- Ruled Surface

// An edge of the chain and the face it leaves.
struct ChainEdge {
  int edge = -1;
  int face = -1;
};

// The edge indices in chains (each in order; a closed loop from any edge),
// with the vertex each one ends at as its chain runs. Throws where they
// branch.
std::vector<std::vector<std::pair<int, TopoDS_Vertex>>> chained(const Shape& body, const std::vector<int>& edges) {
  ShapeMap vertices;
  std::map<int, std::vector<int>> at; // vertex -> edges there
  std::map<int, std::array<int, 2>> ends;
  for (const int e : edges) {
    TopoDS_Vertex a;
    TopoDS_Vertex b;
    TopExp::Vertices(body.edge(e), a, b);
    if (a.IsNull() || b.IsNull()) {
      throw std::invalid_argument("ruled surface: an edge has no ends");
    }
    const int ia = vertices.Add(a);
    const int ib = vertices.Add(b);
    ends[e] = {ia, ib};
    at[ia].push_back(e);
    if (ib != ia) {
      at[ib].push_back(e);
    }
  }
  for (const auto& [vertex, list] : at) {
    if (list.size() > 2) {
      throw std::invalid_argument("ruled surface: the edges branch; they must join into chains");
    }
  }
  std::vector<std::vector<std::pair<int, TopoDS_Vertex>>> chains;
  std::set<int> used;
  while (used.size() < edges.size()) {
    // Start at an end of an open chain, else anywhere.
    int start = -1;
    int from = -1;
    for (const auto& [vertex, list] : at) {
      if (list.size() == 1 && !used.count(list.front())) {
        start = list.front();
        from = vertex;
        break;
      }
    }
    if (start < 0) {
      for (const int e : edges) {
        if (!used.count(e)) {
          start = e;
          from = ends[e][0];
          break;
        }
      }
    }
    std::vector<std::pair<int, TopoDS_Vertex>> order;
    int current = start;
    int vertex = from;
    while (current >= 0 && !used.count(current)) {
      used.insert(current);
      const std::array<int, 2> e = ends[current];
      vertex = e[0] == vertex ? e[1] : e[0];
      order.emplace_back(current, TopoDS::Vertex(vertices.FindKey(vertex)));
      int next = -1;
      for (const int candidate : at[vertex]) {
        if (!used.count(candidate)) {
          next = candidate;
        }
      }
      current = next;
    }
    chains.push_back(std::move(order));
  }
  return chains;
}

// The direction a strip leaves the edge at curve parameter t.
gp_Dir strip_direction(const RuledSpec& spec, const TopoDS_Edge& edge, const TopoDS_Face& face, double t) {
  const BRepAdaptor_Curve curve(edge);
  gp_Pnt p;
  gp_Vec tangent;
  curve.D1(t, p, tangent);
  if (tangent.Magnitude() < 1.0e-12) {
    throw std::runtime_error("ruled surface: an edge has no tangent");
  }
  tangent.Normalize();
  // The face's continuation away from it: across the edge in the face's
  // parameters, to the side where the face is not.
  double first = 0.0;
  double last = 0.0;
  const occ::handle<Geom2d_Curve> pcurve = BRep_Tool::CurveOnSurface(edge, face, first, last);
  if (pcurve.IsNull()) {
    throw std::runtime_error("ruled surface: an edge has no curve on its face");
  }
  gp_Pnt2d uv;
  gp_Vec2d duv;
  pcurve->D1(t, uv, duv);
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  const double step = 1.0e-4 * std::max(u2 - u1, v2 - v1);
  gp_Vec2d across(-duv.Y(), duv.X());
  if (across.Magnitude() < 1.0e-15) {
    throw std::runtime_error("ruled surface: an edge has no direction on its face");
  }
  across.Normalize();
  // Which side the face is on, found in the middle of the edge (at an end
  // a step across can land on the next edge).
  gp_Pnt2d mid;
  gp_Vec2d dmid;
  pcurve->D1((first + last) / 2, mid, dmid);
  gp_Vec2d side(-dmid.Y(), dmid.X());
  if (side.Magnitude() > 1.0e-15) {
    side.Normalize();
    const gp_Pnt2d left(mid.X() + side.X() * step, mid.Y() + side.Y() * step);
    if (BRepClass_FaceClassifier(face, left, kTolerance).State() == TopAbs_IN) {
      across.Reverse();
    }
  }
  const BRepAdaptor_Surface surface(face);
  gp_Pnt on;
  gp_Vec du;
  gp_Vec dv;
  surface.D1(uv.X(), uv.Y(), on, du, dv);
  gp_Vec outward = du * across.X() + dv * across.Y();
  outward -= tangent * outward.Dot(tangent);
  if (outward.Magnitude() < 1.0e-12) {
    throw std::runtime_error("ruled surface: the face has no direction across the edge");
  }
  outward.Normalize();
  gp_Vec normal = du.Crossed(dv);
  if (face.Orientation() == TopAbs_REVERSED) {
    normal.Reverse();
  }
  normal.Normalize();
  gp_Vec d;
  switch (spec.mode) {
  case RuledMode::Normal:
    d = normal;
    break;
  case RuledMode::Tangent:
    d = outward;
    break;
  case RuledMode::Direction:
    d = gp_Vec(*spec.direction);
    break;
  case RuledMode::Angle: {
    gp_Vec reference = spec.direction ? gp_Vec(*spec.direction) : normal;
    reference -= tangent * reference.Dot(tangent);
    if (reference.Magnitude() < 1.0e-12) {
      throw std::invalid_argument("ruled surface: the angle's reference runs along an edge");
    }
    reference.Normalize();
    gp_Vec turned = tangent.Crossed(reference);
    if (turned.Dot(outward) < 0.0) {
      turned.Reverse();
    }
    d = reference * std::cos(spec.angle) + turned * std::sin(spec.angle);
    break;
  }
  }
  if (spec.flip) {
    d.Reverse();
  }
  return gp_Dir(d);
}

// The strip off an edge: its points moved by `distance` along the
// directions, the ends' directions `start` and `end` (their lengths
// scale the distance there).
TopoDS_Face strip_face(const RuledSpec& spec, const TopoDS_Edge& edge, const TopoDS_Face& face, const gp_Vec& start,
                       const gp_Vec& end) {
  const BRepAdaptor_Curve curve(edge);
  const double first = curve.FirstParameter();
  const double last = curve.LastParameter();
  const bool straight = curve.GetType() == GeomAbs_Line;
  const int samples = straight ? 1 : 24;
  occ::handle<NCollection_HArray1<gp_Pnt>> points = new NCollection_HArray1<gp_Pnt>(1, samples + 1);
  for (int i = 0; i <= samples; ++i) {
    const double t = first + (last - first) * i / samples;
    gp_Vec d;
    if (i == 0) {
      d = start;
    } else if (i == samples) {
      d = end;
    } else {
      d = gp_Vec(strip_direction(spec, edge, face, t));
    }
    points->SetValue(i + 1, curve.Value(t).Translated(d * spec.distance));
  }
  TopoDS_Edge far_edge;
  if (straight) {
    far_edge = BRepBuilderAPI_MakeEdge(points->Value(1), points->Value(2)).Edge();
  } else {
    GeomAPI_Interpolate interpolate(points, false, kTolerance);
    interpolate.Perform();
    if (!interpolate.IsDone()) {
      throw std::runtime_error("ruled surface: the strip's far edge could not be fitted");
    }
    far_edge = BRepBuilderAPI_MakeEdge(interpolate.Curve()).Edge();
  }
  // The near edge as the curve runs, without its orientation in a wire.
  TopoDS_Edge near_edge = TopoDS::Edge(edge.Oriented(TopAbs_FORWARD));
  const TopoDS_Face strip = BRepFill::Face(near_edge, far_edge);
  if (strip.IsNull()) {
    throw std::runtime_error("ruled surface: a strip could not be built");
  }
  return strip;
}

// --- Extend

// The free edges of openings, as edge indices of the body.
std::vector<int> opening_edges(const Shape& body, const std::vector<OpeningEdges>& openings) {
  std::vector<int> edges;
  if (openings.empty()) {
    return edges;
  }
  const std::vector<std::vector<int>> loops = detail::free_edge_loops(body);
  const detail::EdgeFaces edge_faces(body);
  for (const OpeningEdges& opening : openings) {
    if (opening.index < 0 || static_cast<std::size_t>(opening.index) >= loops.size()) {
      throw std::invalid_argument("the body has no opening " + std::to_string(opening.index) + " (it has " +
                                  std::to_string(loops.size()) + ")");
    }
    std::vector<int> wanted;
    for (const int e : loops[static_cast<std::size_t>(opening.index)]) {
      const std::vector<int> faces = edge_faces.at(e);
      if (opening.faces.empty() ||
          std::any_of(faces.begin(), faces.end(), [&](int f) {
            return std::find(opening.faces.begin(), opening.faces.end(), detail::primary_name(body, f)) !=
                   opening.faces.end();
          })) {
        wanted.push_back(e);
      }
    }
    if (!opening.at.empty()) {
      // The edge nearest each point.
      std::vector<int> nearest;
      for (const gp_Pnt& point : opening.at) {
        const TopoDS_Vertex vertex = BRepBuilderAPI_MakeVertex(point).Vertex();
        int best = -1;
        double distance = 0.0;
        for (const int e : wanted) {
          BRepExtrema_DistShapeShape measure(vertex, body.edge(e));
          if (measure.IsDone() && (best < 0 || measure.Value() < distance)) {
            best = e;
            distance = measure.Value();
          }
        }
        if (best >= 0 && std::find(nearest.begin(), nearest.end(), best) == nearest.end()) {
          nearest.push_back(best);
        }
      }
      wanted = nearest;
    }
    for (const int e : wanted) {
      if (std::find(edges.begin(), edges.end(), e) == edges.end()) {
        edges.push_back(e);
      }
    }
  }
  return edges;
}

// The named edges and the edges of the openings, each once.
std::vector<int> picked_edges(const Shape& body, const std::vector<std::string>& names,
                              const std::vector<OpeningEdges>& openings) {
  std::vector<int> edges;
  if (!names.empty()) {
    edges = detail::resolve_edges(body, names);
  }
  for (const int e : opening_edges(body, openings)) {
    if (std::find(edges.begin(), edges.end(), e) == edges.end()) {
      edges.push_back(e);
    }
  }
  if (edges.empty()) {
    throw std::invalid_argument("no edges selected");
  }
  return edges;
}

enum Side { UMin = 0, UMax = 1, VMin = 2, VMax = 3 };

// The side of the face's parameter range the edge runs along, or -1.
int side_of(const TopoDS_Edge& edge, const TopoDS_Face& face) {
  double first = 0.0;
  double last = 0.0;
  const occ::handle<Geom2d_Curve> pcurve = BRep_Tool::CurveOnSurface(edge, face, first, last);
  if (pcurve.IsNull()) {
    return -1;
  }
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  const double tu = 1.0e-7 * std::max(1.0, u2 - u1);
  const double tv = 1.0e-7 * std::max(1.0, v2 - v1);
  std::array<bool, 4> on{true, true, true, true};
  for (int i = 0; i <= 4; ++i) {
    const gp_Pnt2d uv = pcurve->Value(first + (last - first) * i / 4);
    on[UMin] = on[UMin] && std::abs(uv.X() - u1) <= tu;
    on[UMax] = on[UMax] && std::abs(uv.X() - u2) <= tu;
    on[VMin] = on[VMin] && std::abs(uv.Y() - v1) <= tv;
    on[VMax] = on[VMax] && std::abs(uv.Y() - v2) <= tv;
  }
  for (int s = 0; s < 4; ++s) {
    if (on[static_cast<std::size_t>(s)]) {
      return s;
    }
  }
  return -1;
}

double face_area(const TopoDS_Shape& face) {
  GProp_GProps props;
  BRepGProp::SurfaceProperties(face, props);
  return props.Mass();
}

// Whether the face is bounded by its surface's parameter range only (one
// wire, the whole range's area): what lies outside the trims of another
// face would come back when its range is widened.
bool untrimmed(const TopoDS_Face& face) {
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  TopLoc_Location location;
  const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face, location);
  if (surface.IsNull()) {
    return false;
  }
  int wires = 0;
  for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next()) {
    ++wires;
  }
  const BRepBuilderAPI_MakeFace whole(surface, u1, u2, v1, v2, kTolerance);
  return wires == 1 && whole.IsDone() &&
         std::abs(face_area(whole.Face()) - face_area(face)) <= 1.0e-6 * std::max(1.0, face_area(face));
}

// Whether the face lies in a plane.
bool planar(const TopoDS_Face& face) {
  return BRepAdaptor_Surface(face, false).GetType() == GeomAbs_Plane;
}

// The smallest angle, in degrees, at which a side of a planar face's
// extension may meet the extension's end line (mitcad#2056): a neighbouring
// edge continued, or the mitre of two picked edges, that meets it more
// flatly would make a long sliver, and the side is square to the edge
// instead.
constexpr double kMinEndAngleDegrees = 15.0;

// One end of a picked straight edge of a planar face, and where the side of
// its extension reaches the end line.
struct PlanarEnd {
  TopoDS_Vertex vertex;
  gp_Pnt at;  // the vertex's point
  gp_Pnt far; // on the end line
  // How `far` was found: square to the edge, along the neighbouring
  // edge continued, or at the mitre with the picked neighbour `partner`.
  enum Kind { Square, Continued, Mitre } kind = Square;
  int partner = -1; // with Mitre: the neighbour's index among the picked edges
};

// A picked straight edge of a planar face: its two ends (curve parameters
// first and last) and the unit direction square to it, in the plane, away
// from the face.
struct PlanarStrip {
  TopoDS_Edge edge;
  gp_Vec out;
  std::array<PlanarEnd, 2> ends;
};

// The face's one other edge at `vertex` besides `edge`; null when there is
// none or more than one.
TopoDS_Edge neighbour_at(const TopoDS_Face& face, const TopoDS_Edge& edge, const TopoDS_Vertex& vertex) {
  TopoDS_Edge found;
  for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& other = TopoDS::Edge(e.Current());
    if (other.IsSame(edge) || (!found.IsNull() && other.IsSame(found))) {
      continue;
    }
    TopoDS_Vertex a;
    TopoDS_Vertex b;
    TopExp::Vertices(other, a, b);
    if (!a.IsSame(vertex) && !b.IsSame(vertex)) {
      continue;
    }
    if (!found.IsNull()) {
      return TopoDS_Edge();
    }
    found = other;
  }
  return found;
}

// The direction in which the edge `neighbour` runs on past its end at
// `vertex` (its tangent there, leaving the edge), put into the plane of
// `normal`; false for a closed edge or a tangent of no length.
bool continuation(const TopoDS_Edge& neighbour, const TopoDS_Vertex& vertex, const gp_Dir& normal, gp_Vec& along) {
  TopoDS_Vertex first;
  TopoDS_Vertex last;
  TopExp::Vertices(TopoDS::Edge(neighbour.Oriented(TopAbs_FORWARD)), first, last);
  if (first.IsSame(last)) {
    return false;
  }
  const BRepAdaptor_Curve curve(neighbour);
  gp_Pnt p;
  gp_Vec tangent;
  if (last.IsSame(vertex)) {
    curve.D1(curve.LastParameter(), p, tangent);
  } else if (first.IsSame(vertex)) {
    curve.D1(curve.FirstParameter(), p, tangent);
    tangent.Reverse();
  } else {
    return false;
  }
  tangent -= gp_Vec(normal) * tangent.Dot(gp_Vec(normal));
  if (tangent.Magnitude() < 1.0e-12) {
    return false;
  }
  along = tangent.Normalized();
  return true;
}

// The ends of the strips past the picked straight edges of a planar face
// (mitcad#2056): each side of a strip continues the face's neighbouring
// edge where that one is not picked, meets the neighbouring strip at the
// mitre of their end lines where it is, and is square to the edge where
// neither can be used: the continuation turns back into the face (a reflex
// corner) or meets the end line more flatly than kMinEndAngleDegrees, or
// the strip's two sides would cross before the end line.
std::vector<PlanarStrip> planar_strips(const TopoDS_Face& face, const std::vector<TopoDS_Edge>& edges,
                                       const gp_Dir& normal, double distance) {
  std::vector<PlanarStrip> strips;
  for (const TopoDS_Edge& edge : edges) {
    const BRepAdaptor_Curve curve(edge);
    if (curve.GetType() != GeomAbs_Line) {
      throw std::invalid_argument("unsupported: extend of a curved edge of a face trimmed inside its plane");
    }
    PlanarStrip strip;
    strip.edge = edge;
    strip.out = gp_Vec(detail::across_edge(edge, face, (curve.FirstParameter() + curve.LastParameter()) / 2));
    TopExp::Vertices(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)), strip.ends[0].vertex, strip.ends[1].vertex);
    if (strip.ends[0].vertex.IsNull() || strip.ends[1].vertex.IsNull() ||
        strip.ends[0].vertex.IsSame(strip.ends[1].vertex)) {
      throw std::runtime_error("extend: the face's extension past an edge could not be built");
    }
    for (PlanarEnd& end : strip.ends) {
      end.at = BRep_Tool::Pnt(end.vertex);
      end.far = end.at.Translated(strip.out * distance);
    }
    strips.push_back(strip);
  }
  const double flattest = std::sin(kMinEndAngleDegrees * std::acos(-1.0) / 180.0);
  for (std::size_t i = 0; i < strips.size(); ++i) {
    PlanarStrip& strip = strips[i];
    for (PlanarEnd& end : strip.ends) {
      const TopoDS_Edge neighbour = neighbour_at(face, strip.edge, end.vertex);
      if (neighbour.IsNull()) {
        continue;
      }
      int picked = -1;
      for (std::size_t k = 0; k < strips.size(); ++k) {
        if (k != i && strips[k].edge.IsSame(neighbour)) {
          picked = static_cast<int>(k);
        }
      }
      if (picked >= 0) {
        // Both end lines, `distance` from their edges, meet at the mitre:
        // the point m with m.out = m.other = distance.
        const gp_Vec& other = strips[static_cast<std::size_t>(picked)].out;
        const double cosine = strip.out.Dot(other);
        if (1.0 + cosine <= 1.0e-12) {
          continue;
        }
        const gp_Vec mitre = (strip.out + other) * (distance / (1.0 + cosine));
        if (mitre.Normalized().Dot(strip.out) >= flattest) {
          end.far = end.at.Translated(mitre);
          end.kind = PlanarEnd::Mitre;
          end.partner = picked;
        }
        continue;
      }
      gp_Vec along;
      if (!continuation(neighbour, end.vertex, normal, along)) {
        continue;
      }
      const double rise = along.Dot(strip.out);
      if (rise >= flattest) {
        end.far = end.at.Translated(along * (distance / rise));
        end.kind = PlanarEnd::Continued;
      }
    }
  }
  // A strip whose sides would cross before its end line (both turned in,
  // the edge short) is square at both ends, and so is the picked neighbour
  // at a mitre it gives up; until no strip crosses (square sides never do).
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t i = 0; i < strips.size(); ++i) {
      PlanarStrip& strip = strips[i];
      const gp_Vec along_edge(strip.ends[0].at, strip.ends[1].at);
      const gp_Vec along_end(strip.ends[0].far, strip.ends[1].far);
      if (along_end.Dot(along_edge) > kSewing * along_edge.Magnitude()) {
        continue;
      }
      for (PlanarEnd& end : strip.ends) {
        if (end.kind == PlanarEnd::Mitre) {
          for (PlanarEnd& other : strips[static_cast<std::size_t>(end.partner)].ends) {
            if (other.kind == PlanarEnd::Mitre && other.partner == static_cast<int>(i) &&
                other.vertex.IsSame(end.vertex)) {
              other.kind = PlanarEnd::Square;
              other.far = other.at.Translated(strips[static_cast<std::size_t>(end.partner)].out * distance);
            }
          }
        }
        if (end.kind != PlanarEnd::Square) {
          end.kind = PlanarEnd::Square;
          end.far = end.at.Translated(strip.out * distance);
          changed = true;
        }
      }
    }
  }
  return strips;
}

// A planar face trimmed inside its plane (mitcad#1955, GitHub
// mitcad/Mitcad#407: a wall cut at a slant): the plane continued past each
// straight edge up to the line `distance` from it, along the face's
// neighbouring edges continued and mitred where two picked edges meet
// (mitcad#2056, GitHub mitcad/Mitcad#462; see planar_strips), joined to
// the face as one face. Every mode continues a plane alike.
TopoDS_Face extended_planar_face(const TopoDS_Face& face, const std::vector<TopoDS_Edge>& edges, double distance) {
  const BRepAdaptor_Surface surface(face, true);
  const gp_Pln plane = surface.Plane();
  gp_Dir normal = plane.Axis().Direction();
  if (face.Orientation() == TopAbs_REVERSED) {
    normal.Reverse();
  }
  // The strips on a plane facing as the face does.
  const gp_Pln facing(plane.Location(), normal);
  // The fuse puts p-curves on the strips' surfaces onto the edges it shares
  // with them, and the unify rebuilds what it merges: a copy of the face,
  // never the input's own (MITCAD_CHECK_INPUTS). The input face is only
  // read, for the directions across its edges and its neighbouring edges.
  TopoDS_Shape joined = BRepBuilderAPI_Copy(face, true, false).Shape();
  for (const PlanarStrip& strip : planar_strips(face, edges, normal, distance)) {
    const PlanarEnd& a = strip.ends[0];
    const PlanarEnd& b = strip.ends[1];
    BRepBuilderAPI_MakePolygon outline(a.at, b.at, b.far, a.far, true);
    if (!outline.IsDone()) {
      throw std::runtime_error("extend: the face's extension past an edge could not be built");
    }
    const BRepBuilderAPI_MakeFace piece(facing, outline.Wire(), true);
    if (!piece.IsDone()) {
      throw std::runtime_error("extend: the face's extension past an edge could not be built");
    }
    BRepAlgoAPI_Fuse fuse(joined, piece.Face());
    if (!fuse.IsDone() || fuse.HasErrors()) {
      throw std::runtime_error("extend: the extension could not be joined to the face");
    }
    joined = fuse.Shape();
  }
  // The face and its strips, all in one plane, as one face.
  ShapeUpgrade_UnifySameDomain unify(joined, true, true, false);
  unify.Build();
  TopoDS_Face result;
  int count = 0;
  for (TopExp_Explorer f(unify.Shape(), TopAbs_FACE); f.More(); f.Next()) {
    result = TopoDS::Face(f.Current());
    ++count;
  }
  if (count != 1) {
    throw std::runtime_error("extend: the face and its extension did not join into one face");
  }
  gp_Dir made = BRepAdaptor_Surface(result, true).Plane().Axis().Direction();
  if (result.Orientation() == TopAbs_REVERSED) {
    made.Reverse();
  }
  if (made.Dot(normal) < 0.0) {
    result.Reverse();
  }
  return result;
}

// The face extended past the sides by `distance` along its surface.
TopoDS_Face extended_face(const TopoDS_Face& face, const std::array<bool, 4>& sides, double distance,
                          ExtendMode mode) {
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  TopLoc_Location location;
  const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face, location);
  if (surface.IsNull()) {
    throw std::invalid_argument("extend: a face has no surface");
  }
  // Only a face bounded by its parameter range: what lies outside its
  // trims would come back.
  if (!untrimmed(face)) {
    throw std::invalid_argument("unsupported: extend of a face that is trimmed inside its surface's "
                                "parameter range");
  }
  TopoDS_Face result;
  if (mode == ExtendMode::Natural && !surface->IsKind(STANDARD_TYPE(Geom_BSplineSurface))) {
    // The surface continued: the parameter range widened by the distance
    // over the speed of the parameter at each side's middle.
    const BRepAdaptor_Surface adaptor(face, false);
    std::array<double, 4> range{u1, u2, v1, v2};
    for (int s = 0; s < 4; ++s) {
      if (!sides[static_cast<std::size_t>(s)]) {
        continue;
      }
      const bool inU = s == UMin || s == UMax;
      const double u = s == UMin ? u1 : s == UMax ? u2 : (u1 + u2) / 2;
      const double v = s == VMin ? v1 : s == VMax ? v2 : (v1 + v2) / 2;
      gp_Pnt p;
      gp_Vec du;
      gp_Vec dv;
      adaptor.D1(u, v, p, du, dv);
      const double speed = (inU ? du : dv).Magnitude();
      if (speed < 1.0e-12) {
        throw std::invalid_argument("extend: the surface does not move across a side");
      }
      const double delta = distance / speed;
      range[static_cast<std::size_t>(s)] += (s == UMin || s == VMin) ? -delta : delta;
    }
    if ((surface->IsUPeriodic() && range[UMax] - range[UMin] > surface->UPeriod() + 1.0e-9) ||
        (surface->IsVPeriodic() && range[VMax] - range[VMin] > surface->VPeriod() + 1.0e-9)) {
      throw std::invalid_argument("extend: the extension would run round the surface onto itself");
    }
    const BRepBuilderAPI_MakeFace extended(surface, range[UMin], range[UMax], range[VMin], range[VMax], kTolerance);
    if (!extended.IsDone()) {
      throw std::runtime_error("extend: the surface could not be continued");
    }
    result = extended.Face();
  } else {
    // A B-spline of the face, extended by GeomLib (natural: the
    // polynomials continued, of the most derivatives GeomLib keeps).
    occ::handle<Geom_BoundedSurface> bounded =
        GeomConvert::SurfaceToBSplineSurface(new Geom_RectangularTrimmedSurface(surface, u1, u2, v1, v2));
    const int continuity = mode == ExtendMode::Tangent ? 1 : mode == ExtendMode::Curvature ? 2 : 3;
    for (int s = 0; s < 4; ++s) {
      if (sides[static_cast<std::size_t>(s)]) {
        GeomLib::ExtendSurfByLength(bounded, distance, continuity, s == UMin || s == UMax, s == UMax || s == VMax);
      }
    }
    const BRepBuilderAPI_MakeFace extended(bounded, kTolerance);
    if (!extended.IsDone()) {
      throw std::runtime_error("extend: the surface could not be extended");
    }
    result = extended.Face();
  }
  result.Location(location);
  if (face.Orientation() == TopAbs_REVERSED) {
    result.Reverse();
  }
  return result;
}

// The tangent continuation (the classic, CADCAT): a ruled strip from the edge, every ruling `distance` long in the tangent plane.
// At the ends it goes on along the neighbouring edges; between, its angle across the edge turns evenly from one to the other.
TopoDS_Face tangent_strip(const TopoDS_Face& face, const TopoDS_Edge& edge, double distance) {
  double first = 0, last = 0;
  const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(edge, first, last);
  if (curve.IsNull()) {
    throw std::invalid_argument("extrapolate: the boundary has no curve");
  }
  const auto along_at = [&](double t) {
    gp_Pnt p;
    gp_Vec d;
    curve->D1(t, p, d);
    return gp_Dir(d);
  };
  // The angle (from straight across, towards along) of the neighbouring edge that ends at the edge's end `t`.
  const auto side_angle = [&](double t) {
    const gp_Pnt corner = curve->Value(t);
    const gp_Dir along = along_at(t);
    const gp_Dir across = detail::across_edge(edge, face, t);
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
      const TopoDS_Edge other = TopoDS::Edge(it.Current());
      if (other.IsSame(edge) || BRep_Tool::Degenerated(other)) {
        continue;
      }
      const BRepAdaptor_Curve side(other);
      for (int end = 0; end < 2; ++end) {
        gp_Pnt p;
        gp_Vec d;
        side.D1(end == 0 ? side.FirstParameter() : side.LastParameter(), p, d);
        if (p.Distance(corner) > 1.0e-4 || d.Magnitude() < 1.0e-12) {
          continue;
        }
        const gp_Dir on(end == 0 ? -d : d);  // past the corner
        const double out = on.Dot(across);
        if (out > 0.15) {
          return std::atan2(on.Dot(along), out);
        }
      }
    }
    return 0.0;
  };
  const double at_first = side_angle(first);
  const double at_last = side_angle(last);
  constexpr int kSamples = 200;
  const occ::handle<NCollection_HArray1<gp_Pnt>> points = new NCollection_HArray1<gp_Pnt>(1, kSamples + 1);
  const occ::handle<NCollection_HArray1<double>> parameters = new NCollection_HArray1<double>(1, kSamples + 1);
  for (int i = 0; i <= kSamples; ++i) {
    const double w = static_cast<double>(i) / kSamples;
    const double t = first + (last - first) * w;
    const gp_Dir along = along_at(t);
    gp_Vec across(detail::across_edge(edge, face, t));
    across -= gp_Vec(along) * across.Dot(gp_Vec(along));
    across.Normalize();
    const double angle = at_first + (at_last - at_first) * w;
    const gp_Vec way = across * std::cos(angle) + gp_Vec(along) * std::sin(angle);
    points->SetValue(i + 1, curve->Value(t).Translated(way * distance));
    parameters->SetValue(i + 1, t);
  }
  // through every sample: an approximation swings between them where the edge bends hard
  GeomAPI_Interpolate far(points, parameters, false, 1.0e-7);
  far.Perform();
  if (!far.IsDone()) {
    throw std::runtime_error("extrapolate: the new boundary could not be made");
  }
  const occ::handle<Geom_BSplineCurve> near =
      GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(curve, first, last));
  const occ::handle<Geom_Surface> ruled = GeomFill::Surface(near, far.Curve());
  if (ruled.IsNull()) {
    throw std::runtime_error("extrapolate: the surface could not be continued");
  }
  const BRepBuilderAPI_MakeFace made(ruled, 1.0e-6);
  if (!made.IsDone()) {
    throw std::runtime_error("extrapolate: the surface could not be continued");
  }
  return made.Face();
}

// The curvature continuation of a B-spline face, as classic CAD builds it (CADCAT, read from its exports): past one side of the
// parameter range every row of poles goes on with the same point, first and second derivative; over a run of half the last
// knot span the second derivative dies out as (1 - t)^3; then straight lines. This shape does not depend on the length: the
// length only says where it is cut off - `distance` along the continuation from both corners of the edge, a smooth line in
// the parameters between them. A trimmed face keeps its cuts; those meeting the edge go on straight in the parameters.
TopoDS_Face curvature_longer(const TopoDS_Face& face, int side, double distance, const TopoDS_Edge& boundary) {
  TopLoc_Location location;
  const occ::handle<Geom_Surface> support = BRep_Tool::Surface(face, location);
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  // the whole surface under the face: its parameters are the face's
  occ::handle<Geom_BSplineSurface> surface = GeomConvert::SurfaceToBSplineSurface(support);
  double s1 = 0, s2 = 0, t1 = 0, t2 = 0;
  surface->Bounds(s1, s2, t1, t2);
  const double at_side = side == UMin ? u1 : side == UMax ? u2 : side == VMin ? v1 : v2;
  const double surface_end = side == UMin ? s1 : side == UMax ? s2 : side == VMin ? t1 : t2;
  if (std::abs(at_side - surface_end) > 1.0e-4 * std::max(1.0, std::abs(surface_end))) {
    throw std::invalid_argument(
        "extrapolate: curvature continuity is not made yet past a cut inside the surface; use Tangent");
  }
  if (surface->IsURational() || surface->IsVRational()) {
    throw std::invalid_argument("extrapolate: curvature continuity is not made yet for this surface; use Tangent");
  }
  // the side to continue becomes the end in u; the face's curves in the parameters turn with it
  std::vector<gp_Trsf2d> turns;
  if (side == VMin || side == VMax) {
    surface->ExchangeUV();
    gp_Trsf2d swap;
    swap.SetMirror(gp_Ax2d(gp_Pnt2d(0.0, 0.0), gp_Dir2d(1.0, 1.0)));
    turns.push_back(swap);
  }
  if (side == UMin || side == VMin) {
    const double middle = (surface->UKnot(1) + surface->UKnot(surface->NbUKnots())) / 2.0;
    surface->UReverse();
    gp_Trsf2d back;
    back.SetMirror(gp_Ax2d(gp_Pnt2d(middle, 0.0), gp_Dir2d(0.0, 1.0)));
    turns.push_back(back);
  }
  if (surface->UDegree() < 5) {
    surface->IncreaseDegree(5, surface->VDegree());
  }
  const double begin = surface->UKnot(1);
  const double end = surface->UKnot(surface->NbUKnots());

  // ---- the face's boundary in the turned parameters: the picked edge at the end, the others kept
  struct Curve {
    occ::handle<Geom2d_Curve> line;
    double first = 0, last = 0;
  };
  int wires = 0;
  for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next()) {
    ++wires;
  }
  if (wires != 1) {
    throw std::invalid_argument("extrapolate: curvature continuity is not made yet for a surface with holes; use Tangent");
  }
  const auto curve_of = [&](const TopoDS_Edge& edge) {
    Curve made;
    const occ::handle<Geom2d_Curve> own = BRep_Tool::CurveOnSurface(edge, face, made.first, made.last);
    if (own.IsNull()) {
      throw std::runtime_error("extrapolate: an edge of the surface has no curve in its parameters");
    }
    occ::handle<Geom2d_Curve> turned = occ::down_cast<Geom2d_Curve>(own->Copy());
    occ::handle<Geom2d_Curve> trimmed = new Geom2d_TrimmedCurve(turned, made.first, made.last);
    made.line = Geom2dConvert::CurveToBSplineCurve(trimmed);
    for (const gp_Trsf2d& turn : turns) {
      made.line->Transform(turn);
    }
    made.first = made.line->FirstParameter();
    made.last = made.line->LastParameter();
    return made;
  };
  const Curve picked = curve_of(boundary);
  const gp_Pnt2d one_end = picked.line->Value(picked.first);
  const gp_Pnt2d other_end = picked.line->Value(picked.last);
  const double c1 = std::min(one_end.Y(), other_end.Y());
  const double c2 = std::max(one_end.Y(), other_end.Y());
  std::vector<Curve> kept;
  for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge edge = TopoDS::Edge(e.Current());
    if (!edge.IsSame(boundary) && !BRep_Tool::Degenerated(edge)) {
      kept.push_back(curve_of(edge));
    }
  }
  // how a cut that meets the corner at `c` goes on: change of v per u
  const auto slope_at = [&](double c) {
    const gp_Pnt2d corner(end, c);
    const double near = 1.0e-3 * std::max(1.0, c2 - c1);
    for (const Curve& other : kept) {
      for (int at_last = 0; at_last < 2; ++at_last) {
        const double t = at_last != 0 ? other.last : other.first;
        gp_Pnt2d p;
        gp_Vec2d d;
        other.line->D1(t, p, d);
        if (p.Distance(corner) > near) {
          continue;
        }
        if (at_last == 0) {
          d.Reverse();  // past the corner
        }
        if (d.X() > 0.2 * d.Magnitude()) {
          return d.Y() / d.X();
        }
      }
    }
    return 0.0;
  };
  const double slope1 = slope_at(c1);
  const double slope2 = slope_at(c2);

  // ---- the continuation, `reach` of the parameter past the end
  const auto continued = [&](const occ::handle<Geom_BSplineSurface>& from, double reach) {
    const int p = from->UDegree();
    const int rows = from->NbUPoles();
    const int columns = from->NbVPoles();
    const int knots = from->NbUKnots();
    const double span = end - from->UKnot(knots - 1);
    const double run = span / 2.0;
    NCollection_Array2<gp_Pnt> poles(1, rows + 2 * p, 1, columns);
    for (int j = 1; j <= columns; ++j) {
      for (int i = 1; i <= rows; ++i) {
        poles.SetValue(i, j, from->Pole(i, j));
      }
      // derivatives of the row at its end (a clamped B-spline)
      const gp_XYZ P0 = from->Pole(rows, j).XYZ();
      const gp_XYZ one = from->Pole(rows - 1, j).XYZ();
      const gp_XYZ two = from->Pole(rows - 2, j).XYZ();
      const double h2 = knots < 3 || from->UMultiplicity(knots - 1) >= p - 1 ? span : end - from->UKnot(knots - 2);
      const gp_XYZ D0 = (P0 - one) * (p / span);
      const gp_XYZ bend = (D0 - (one - two) * (p / h2)) * ((p - 1) / span);
      const gp_XYZ P1 = P0 + D0 * run + bend * (run * run / 5.0);
      const gp_XYZ D1 = D0 + bend * (run / 4.0);
      // the run is a quintic in the parameter, raised to the degree of the surface
      std::vector<gp_XYZ> quintic{P0,
                                  P0 + D0 * (run / 5.0),
                                  P0 + D0 * (2.0 * run / 5.0) + bend * (run * run / 20.0),
                                  P1 - D1 * (2.0 * run / 5.0),
                                  P1 - D1 * (run / 5.0),
                                  P1};
      while (static_cast<int>(quintic.size()) < p + 1) {
        const int n = static_cast<int>(quintic.size()) - 1;
        std::vector<gp_XYZ> raised{quintic.front()};
        for (int i = 1; i <= n; ++i) {
          const double w = static_cast<double>(i) / (n + 1);
          raised.push_back(quintic[i - 1] * w + quintic[i] * (1.0 - w));
        }
        raised.push_back(quintic.back());
        quintic = raised;
      }
      for (int k = 1; k <= p; ++k) {
        poles.SetValue(rows + k, j, gp_Pnt(quintic[static_cast<std::size_t>(k)]));
        poles.SetValue(rows + p + k, j, gp_Pnt(P1 + D1 * ((reach - run) * k / p)));  // then straight
      }
    }
    NCollection_Array1<double> u_knots(1, knots + 2);
    NCollection_Array1<int> u_mults(1, knots + 2);
    for (int i = 1; i <= knots; ++i) {
      u_knots.SetValue(i, from->UKnot(i));
      u_mults.SetValue(i, from->UMultiplicity(i));
    }
    u_mults.SetValue(knots, p);
    u_knots.SetValue(knots + 1, end + run);
    u_mults.SetValue(knots + 1, p);
    u_knots.SetValue(knots + 2, end + reach);
    u_mults.SetValue(knots + 2, p + 1);
    NCollection_Array1<double> v_knots(1, from->NbVKnots());
    NCollection_Array1<int> v_mults(1, from->NbVKnots());
    for (int i = 1; i <= from->NbVKnots(); ++i) {
      v_knots.SetValue(i, from->VKnot(i));
      v_mults.SetValue(i, from->VMultiplicity(i));
    }
    return occ::handle<Geom_BSplineSurface>(
        new Geom_BSplineSurface(poles, u_knots, v_knots, u_mults, v_mults, p, from->VDegree()));
  };

  // how far each corner of the edge must go: `distance` along the continuation
  const double span = end - surface->UKnot(surface->NbUKnots() - 1);
  const auto reach_at = [&](double c) {
    for (double reach = std::max(span, distance); reach < 1.0e7; reach *= 2.0) {
      const occ::handle<Geom_BSplineSurface> trial = continued(surface, reach);
      const int steps = 600;
      double length = 0.0;
      gp_Pnt before = trial->Value(end, c);
      for (int i = 1; i <= steps; ++i) {
        // finer over the run, then even
        const double w = static_cast<double>(i) / steps;
        const double t = w < 0.5 ? std::min(span, reach) * 2.0 * w
                                 : std::min(span, reach) + (reach - std::min(span, reach)) * (w - 0.5) * 2.0;
        const gp_Pnt here = trial->Value(end + t, c);
        const double piece = here.Distance(before);
        if (length + piece >= distance) {
          const double w0 = static_cast<double>(i - 1) / steps;
          const double t0 = w0 < 0.5 ? std::min(span, reach) * 2.0 * w0
                                     : std::min(span, reach) + (reach - std::min(span, reach)) * (w0 - 0.5) * 2.0;
          return t0 + (t - t0) * (distance - length) / piece;
        }
        length += piece;
        before = here;
      }
    }
    throw std::invalid_argument("extrapolate: the surface cannot be continued that far");
  };
  double reach_first = reach_at(c1);
  double reach_last = reach_at(c2);
  // slanted sides: made wide and long enough first, the true ends are looked for on it below
  const bool slanted = std::abs(slope1) > 1.0e-6 || std::abs(slope2) > 1.0e-6;
  const double generous = slanted ? 1.6 * std::max(reach_first, reach_last) + span : std::max(reach_first, reach_last);
  occ::handle<Geom_BSplineSurface> longer = continued(surface, generous + span);

  // ---- where the new sides leave the surface it is widened, as classic CAD does (read from its export): along the continuation
  // the ruling it has at the end of the run goes on sideways, reached smoothly over half the old width
  const double side_first = c1 + slope1 * (slanted ? generous : reach_first);
  const double side_last = c2 + slope2 * (slanted ? generous : reach_last);
  const double low = std::min({side_first, side_last, c1});
  const double high = std::max({side_first, side_last, c2});
  const double from = longer->VKnot(1);
  const double to = longer->VKnot(longer->NbVKnots());
  const bool below = low < from - 1.0e-9;
  const bool above = high > to + 1.0e-9;
  if (below || above) {
    if (longer->VDegree() != 1 || longer->NbVPoles() != 2) {
      throw std::invalid_argument(
          "extrapolate: the cut sides would leave the surface; curvature continuity is not made yet for that, use Tangent");
    }
    const int rows = longer->NbUPoles();
    const int old_rows = surface->NbUPoles();
    const int level = old_rows + surface->UDegree();  // the end of the run
    const double width = to - from;
    const double smooth = width / 2.0;
    const double lower = below ? std::min(low, from - smooth) - 0.01 * width : from;
    const double upper = above ? std::max(high, to + smooth) + 0.01 * width : to;
    const auto ruling = [&](int i) { return (longer->Pole(i, 2).XYZ() - longer->Pole(i, 1).XYZ()) / width; };
    // columns of degree 2: [straight, smooth] below, the old surface, [smooth, straight] above
    const int columns = 3 + (below ? 4 : 0) + (above ? 4 : 0);
    NCollection_Array2<gp_Pnt> wider(1, rows, 1, columns);
    for (int i = 1; i <= rows; ++i) {
      const gp_XYZ A = longer->Pole(i, 1).XYZ();
      const gp_XYZ B = longer->Pole(i, 2).XYZ();
      const gp_XYZ own = ruling(i);
      const gp_XYZ goes = i <= old_rows ? own : ruling(level);
      std::vector<gp_XYZ> row;
      if (below) {
        const gp_XYZ start = A - (own + goes) * (smooth / 2.0);
        const gp_XYZ end_of_straight = start - goes * (from - smooth - lower);
        row = {end_of_straight, (end_of_straight + start) / 2.0, start, start + goes * (smooth / 2.0)};
      }
      row.push_back(A);
      row.push_back((A + B) / 2.0);
      row.push_back(B);
      if (above) {
        const gp_XYZ start = B + (own + goes) * (smooth / 2.0);
        row.push_back(start - goes * (smooth / 2.0));
        row.push_back(start);
        const gp_XYZ end_of_straight = start + goes * (upper - to - smooth);
        row.push_back((start + end_of_straight) / 2.0);
        row.push_back(end_of_straight);
      }
      for (int j = 1; j <= columns; ++j) {
        wider.SetValue(i, j, gp_Pnt(row[static_cast<std::size_t>(j - 1)]));
      }
    }
    std::vector<double> across{from, to};
    if (below) {
      across.insert(across.begin(), {lower, from - smooth});
    }
    if (above) {
      across.push_back(to + smooth);
      across.push_back(upper);
    }
    const int count = static_cast<int>(across.size());
    NCollection_Array1<double> v_knots(1, count);
    NCollection_Array1<int> v_mults(1, count);
    for (int i = 1; i <= count; ++i) {
      v_knots.SetValue(i, across[static_cast<std::size_t>(i - 1)]);
      v_mults.SetValue(i, i == 1 || i == count ? 3 : 2);
    }
    NCollection_Array1<double> u_knots(1, longer->NbUKnots());
    NCollection_Array1<int> u_mults(1, longer->NbUKnots());
    for (int i = 1; i <= longer->NbUKnots(); ++i) {
      u_knots.SetValue(i, longer->UKnot(i));
      u_mults.SetValue(i, longer->UMultiplicity(i));
    }
    longer = new Geom_BSplineSurface(wider, u_knots, v_knots, u_mults, v_mults, longer->UDegree(), 2);
  }

  // ---- where the sides end: `distance` along the surface's cut line through that end (the classic measure, read from its export)
  if (slanted) {
    const auto length_to = [&](double t, double v) {
      constexpr int steps = 300;
      const double over = std::min(span, t);
      gp_Pnt before = longer->Value(end, v);
      double length = 0.0;
      for (int i = 1; i <= steps; ++i) {
        const double w = static_cast<double>(i) / steps;
        const double at = w < 0.5 ? over * 2.0 * w : over + (t - over) * (w - 0.5) * 2.0;
        const gp_Pnt here = longer->Value(end + at, v);
        length += here.Distance(before);
        before = here;
      }
      return length;
    };
    const auto solve = [&](double c, double slope) {
      double short_of = 0.0;
      double past = generous;
      if (length_to(past, c + slope * past) < distance) {
        throw std::invalid_argument("extrapolate: the surface cannot be continued that far; decrease the length");
      }
      for (int i = 0; i < 40; ++i) {
        const double middle = (short_of + past) / 2.0;
        (length_to(middle, c + slope * middle) < distance ? short_of : past) = middle;
      }
      return past;
    };
    reach_first = solve(c1, slope1);
    reach_last = solve(c2, slope2);
  }
  const double far_first = end + reach_first;
  const double far_last = end + reach_last;
  const double w1 = c1 + slope1 * reach_first;
  const double w2 = c2 + slope2 * reach_last;
  if (w2 - w1 < 1.0e-6 * std::max(1.0, c2 - c1)) {
    throw std::invalid_argument("extrapolate: the sides run into each other; make the length shorter");
  }

  // ---- the face: its kept edges, the two new sides, and across, level at both ends
  NCollection_Array1<gp_Pnt2d> cut(1, 4);
  cut.SetValue(1, gp_Pnt2d(far_first, w1));
  cut.SetValue(2, gp_Pnt2d(far_first, w1 + (w2 - w1) / 3.0));
  cut.SetValue(3, gp_Pnt2d(far_last, w1 + 2.0 * (w2 - w1) / 3.0));
  cut.SetValue(4, gp_Pnt2d(far_last, w2));
  occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
  const auto add_curve = [&](const occ::handle<Geom2d_Curve>& line, double first, double last) {
    BRepBuilderAPI_MakeEdge made(line, longer, first, last);
    if (!made.IsDone()) {
      throw std::runtime_error("extrapolate: the new boundary could not be made");
    }
    const TopoDS_Edge edge = made.Edge();
    BRepLib::BuildCurves3d(edge);
    edges->Append(edge);
  };
  for (const Curve& other : kept) {
    add_curve(other.line, other.first, other.last);
  }
  const auto segment = [&](const gp_Pnt2d& from, const gp_Pnt2d& to) {
    const occ::handle<Geom2d_TrimmedCurve> line = GCE2d_MakeSegment(from, to).Value();
    add_curve(line, line->FirstParameter(), line->LastParameter());
  };
  segment(gp_Pnt2d(end, c1), gp_Pnt2d(far_first, w1));
  segment(gp_Pnt2d(far_last, w2), gp_Pnt2d(end, c2));
  add_curve(new Geom2d_BezierCurve(cut), 0.0, 1.0);
  occ::handle<NCollection_HSequence<TopoDS_Shape>> closed;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-3, false, closed);
  if (closed.IsNull() || closed->Length() != 1 || !BRep_Tool::IsClosed(closed->Value(1))) {
    throw std::runtime_error("extrapolate: the new boundary does not close up");
  }
  BRepBuilderAPI_MakeFace made(longer, TopoDS::Wire(closed->Value(1)), true);
  if (!made.IsDone()) {
    throw std::runtime_error("extrapolate: the surface could not be continued");
  }
  TopoDS_Face result = made.Face();
  ShapeFix_Face fix(result);
  fix.FixOrientation();
  result = fix.Face();
  result.Location(location);
  (void)begin;
  // the same side outward as before
  const BRepAdaptor_Surface old_surface(face);
  gp_Pnt at;
  gp_Vec du, dv;
  old_surface.D1((u1 + u2) / 2, (v1 + v2) / 2, at, du, dv);
  gp_Vec normal = du.Crossed(dv);
  if (face.Orientation() == TopAbs_REVERSED) {
    normal.Reverse();
  }
  const occ::handle<Geom_Surface> placed = BRep_Tool::Surface(result);
  GeomAPI_ProjectPointOnSurf near(at, placed);
  if (near.NbPoints() > 0) {
    double u = 0, v = 0;
    near.LowerDistanceParameters(u, v);
    gp_Pnt q;
    gp_Vec nu, nv;
    placed->D1(u, v, q, nu, nv);
    if (nu.Crossed(nv).Dot(normal) < 0) {
      result.Reverse();
    }
  }
  return result;
}

// A face folds over where its normal turns right round between neighbouring places (rulings that cross, CADCAT).
bool folds_over(const TopoDS_Face& face) {
  const BRepAdaptor_Surface surface(face);
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  constexpr int n = 60;
  std::vector<gp_Vec> normals((n + 1) * (n + 1));
  for (int i = 0; i <= n; ++i) {
    for (int j = 0; j <= n; ++j) {
      gp_Pnt p;
      gp_Vec du, dv;
      const gp_Pnt2d at(u1 + (u2 - u1) * (i + 0.01) / (n + 0.02), v1 + (v2 - v1) * (j + 0.01) / (n + 0.02));
      surface.D1(at.X(), at.Y(), p, du, dv);
      gp_Vec normal = du.Crossed(dv);
      // only the face itself: what lies outside a cut may do as it likes
      if (normal.Magnitude() > 1.0e-9 && BRepClass_FaceClassifier(face, at, 1.0e-7).State() == TopAbs_IN) {
        normal.Normalize();
      } else {
        normal = gp_Vec(0, 0, 0);
      }
      normals[i * (n + 1) + j] = normal;
    }
  }
  for (int i = 0; i <= n; ++i) {
    for (int j = 0; j <= n; ++j) {
      const gp_Vec& here = normals[i * (n + 1) + j];
      if ((i < n && here.Dot(normals[(i + 1) * (n + 1) + j]) < -0.5) || (j < n && here.Dot(normals[i * (n + 1) + j + 1]) < -0.5)) {
        return true;
      }
    }
  }
  return false;
}

// Whether two parts of the shape that are no neighbours cross each other, told from a fine mesh of it (CADCAT).
bool crosses_itself(const TopoDS_Shape& shape) {
  const TopoDS_Shape copy = BRepBuilderAPI_Copy(shape).Shape();
  Bnd_Box box;
  BRepBndLib::Add(copy, box);
  if (box.IsVoid()) {
    return false;
  }
  const double size = std::sqrt(box.SquareExtent());
  BRepMesh_IncrementalMesh(copy, size / 400.0, false, 0.25);
  struct Triangle {
    std::array<gp_XYZ, 3> p;
    gp_XYZ low, high;
  };
  std::vector<Triangle> triangles;
  for (TopExp_Explorer f(copy, TopAbs_FACE); f.More(); f.Next()) {
    TopLoc_Location location;
    const occ::handle<Poly_Triangulation> mesh = BRep_Tool::Triangulation(TopoDS::Face(f.Current()), location);
    if (mesh.IsNull()) {
      continue;
    }
    for (int t = 1; t <= mesh->NbTriangles(); ++t) {
      int a = 0, b = 0, c = 0;
      mesh->Triangle(t).Get(a, b, c);
      Triangle triangle;
      const std::array<int, 3> nodes{a, b, c};
      for (int k = 0; k < 3; ++k) {
        triangle.p[k] = mesh->Node(nodes[k]).Transformed(location.Transformation()).XYZ();
      }
      triangle.low = triangle.high = triangle.p[0];
      for (const gp_XYZ& q : triangle.p) {
        for (int axis = 1; axis <= 3; ++axis) {
          triangle.low.SetCoord(axis, std::min(triangle.low.Coord(axis), q.Coord(axis)));
          triangle.high.SetCoord(axis, std::max(triangle.high.Coord(axis), q.Coord(axis)));
        }
      }
      triangles.push_back(triangle);
    }
  }
  std::sort(triangles.begin(), triangles.end(), [](const Triangle& a, const Triangle& b) { return a.low.X() < b.low.X(); });
  // does the segment p-q pass through the inside of the triangle
  const auto pierces = [](const gp_XYZ& p, const gp_XYZ& q, const Triangle& t) {
    const gp_XYZ d = q - p;
    const gp_XYZ e1 = t.p[1] - t.p[0];
    const gp_XYZ e2 = t.p[2] - t.p[0];
    const gp_XYZ h = d.Crossed(e2);
    const double det = e1.Dot(h);
    if (std::abs(det) < 1.0e-9 * d.Modulus() * e1.Modulus() * e2.Modulus()) {
      return false;  // alongside
    }
    const gp_XYZ from = p - t.p[0];
    const double u = from.Dot(h) / det;
    const gp_XYZ k = from.Crossed(e1);
    const double v = d.Dot(k) / det;
    const double along = e2.Dot(k) / det;
    constexpr double in = 1.0e-3;
    return u > in && v > in && u + v < 1.0 - in && along > in && along < 1.0 - in;
  };
  const double touch = size * 1.0e-5;
  for (std::size_t i = 0; i < triangles.size(); ++i) {
    const Triangle& a = triangles[i];
    for (std::size_t j = i + 1; j < triangles.size() && triangles[j].low.X() <= a.high.X(); ++j) {
      const Triangle& b = triangles[j];
      if (b.low.Y() > a.high.Y() || b.high.Y() < a.low.Y() || b.low.Z() > a.high.Z() || b.high.Z() < a.low.Z()) {
        continue;
      }
      bool neighbours = false;
      for (const gp_XYZ& p : a.p) {
        for (const gp_XYZ& q : b.p) {
          neighbours = neighbours || (p - q).Modulus() < touch;
        }
      }
      if (neighbours) {
        continue;
      }
      for (int k = 0; k < 3; ++k) {
        if (pierces(a.p[k], a.p[(k + 1) % 3], b) || pierces(b.p[k], b.p[(k + 1) % 3], a)) {
          return true;
        }
      }
    }
  }
  return false;
}

// A sphere continued past a meridian by curvature, as classic CAD does it (CADCAT, read from its export): the new boundary is
// where the plane `distance` from the meridian's plane cuts the sphere; the sides go on along their circles, 90 degrees at
// most, and a plane they cannot reach by more than a tenth is refused.
TopoDS_Face sphere_longer(const TopoDS_Face& face, int side, double distance) {
  TopLoc_Location location;
  const occ::handle<Geom_Surface> support = BRep_Tool::Surface(face, location);
  const occ::handle<Geom_SphericalSurface> sphere = occ::down_cast<Geom_SphericalSurface>(support);
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  const double radius = sphere->Radius();
  const double reach = radius * std::min(std::cos(v1), std::cos(v2));
  if (distance > 1.1 * reach) {
    char text[200];
    std::snprintf(text, sizeof(text),
                  "extrapolate: the sides of the sphere no longer reach the new boundary; decrease the length (to %.2f mm at most)",
                  1.1 * reach);
    throw std::invalid_argument(text);
  }
  const bool forward = side == UMax;
  const double end = forward ? u2 : u1;
  const double room = 2.0 * M_PI - (u2 - u1);
  const double turn = std::min(M_PI / 2.0, room);
  if (turn < 1.0e-6) {
    throw std::invalid_argument("extrapolate: the sphere is closed already");
  }
  const BRepBuilderAPI_MakeFace wide(support, forward ? u1 : u1 - turn, forward ? u2 + turn : u2, v1, v2, 1.0e-6);
  if (!wide.IsDone()) {
    throw std::runtime_error("extrapolate: the surface could not be continued");
  }
  // keep what lies on the near side of the plane
  gp_Pnt at;
  gp_Vec du, dv;
  sphere->D1(end, 0.0, at, du, dv);
  const gp_Dir outward(forward ? du : -du);
  const gp_Pnt centre = sphere->Location();
  const gp_Pnt on_plane = centre.Translated(gp_Vec(outward) * distance);
  TopoDS_Shape kept = wide.Face();
  if (distance < radius) {
    const TopoDS_Face plane = BRepBuilderAPI_MakeFace(gp_Pln(on_plane, outward)).Face();
    const TopoDS_Solid half = BRepPrimAPI_MakeHalfSpace(plane, centre).Solid();
    kept = BRepAlgoAPI_Common(wide.Face(), half).Shape();
  }
  TopExp_Explorer first(kept, TopAbs_FACE);
  if (!first.More()) {
    throw std::runtime_error("extrapolate: the surface could not be continued");
  }
  TopoDS_Face result = TopoDS::Face(first.Current());
  first.Next();
  if (first.More()) {
    throw std::invalid_argument("extrapolate: the continuation of the sphere falls apart; decrease the length");
  }
  result.Location(location);
  result.Orientation(face.Orientation());
  return result;
}

// --- Extend past trimmed boundaries (mitcad#2525, GitHub mitcad/Mitcad#689)
//
// A face whose picked edges do not run along the sides of its surface's
// parameter range, or whose surface reaches past its trims (a rounded
// corner of an offset shell, a curved edge of a plane), is extended
// Natural along its surface: the surface continued as it runs (an analytic
// surface is itself, a B-spline its end spans' polynomials carried on, an
// offset surface the offset of its continued basis), and on it, from each
// point of the edge, a geodesic square to the edge `distance` long. The
// face keeps its other edges (its trims elsewhere); the picked edges give
// way to the far curve through the geodesics' ends and two sides, one at
// each end of a run of picked edges, that continue the face's neighbouring
// edges as the planar path's sides do.

// Far corners of the extensions of neighbouring faces closer than this are
// sewn together: the import's geometric tolerance (mitcad#224). Two
// surfaces tangent along their shared edge, each continued its own way,
// part a little past the edge's end.
constexpr double kJoin = 0.01;

// The tolerance of the edges built on a continued surface.
constexpr double kEdgeTolerance = 1.0e-6;

// The length of a geodesic's steps (fourth order: 0.05 mm keeps a path on
// a 1 mm radius within a nanometre).
constexpr double kWalkStep = 0.05;

// A control point in homogeneous coordinates: x w, y w, z w, w.
using Homogeneous = std::array<double, 4>;

// The control points of the Bezier polynomial `points` over [0, t] (`left`)
// or over [t, 1]: its de Casteljau triangle at t. A t outside [0, 1]
// carries the polynomial on past that end.
std::vector<Homogeneous> subdivided(std::vector<Homogeneous> points, double t, bool left) {
  const std::size_t n = points.size();
  std::vector<Homogeneous> result(n);
  for (std::size_t level = 0; level < n; ++level) {
    if (left) {
      result[level] = points.front();
    } else {
      result[n - 1 - level] = points[n - 1 - level];
    }
    for (std::size_t i = 0; i + 1 < n - level; ++i) {
      for (std::size_t k = 0; k < 4; ++k) {
        points[i][k] = (1.0 - t) * points[i][k] + t * points[i + 1][k];
      }
    }
  }
  return result;
}

// The B-spline continued `delta` (in its parameter) past the start or the
// end (`after`) of its U or V range, not periodic that way: its end span's
// polynomial carried on. Over its own range it is the same surface of the
// same parameters.
occ::handle<Geom_BSplineSurface> continued(const occ::handle<Geom_BSplineSurface>& spline, bool in_u, bool after,
                                           double delta) {
  const occ::handle<Geom_BSplineSurface> s = occ::down_cast<Geom_BSplineSurface>(spline->Copy());
  const int degree = in_u ? s->UDegree() : s->VDegree();
  const int knots = in_u ? s->NbUKnots() : s->NbVKnots();
  // The end span's inner knot raised to the degree: the span's own poles
  // are then its polynomial's (a Bezier piece).
  const int inner = after ? knots - 1 : 2;
  int inner_multiplicity = degree;
  if (knots > 2) {
    inner_multiplicity = in_u ? s->UMultiplicity(inner) : s->VMultiplicity(inner);
  }
  if (inner_multiplicity < degree) {
    if (in_u) {
      s->IncreaseUMultiplicity(inner, degree);
    } else {
      s->IncreaseVMultiplicity(inner, degree);
    }
  }
  const int nu = s->NbUPoles();
  const int nv = s->NbVPoles();
  NCollection_Array2<gp_Pnt> poles(1, nu, 1, nv);
  NCollection_Array2<double> weights(1, nu, 1, nv);
  for (int i = 1; i <= nu; ++i) {
    for (int j = 1; j <= nv; ++j) {
      poles(i, j) = s->Pole(i, j);
      weights(i, j) = s->Weight(i, j);
    }
  }
  NCollection_Array1<double> uknots(1, s->NbUKnots());
  NCollection_Array1<int> umults(1, s->NbUKnots());
  for (int i = 1; i <= s->NbUKnots(); ++i) {
    uknots(i) = s->UKnot(i);
    umults(i) = s->UMultiplicity(i);
  }
  NCollection_Array1<double> vknots(1, s->NbVKnots());
  NCollection_Array1<int> vmults(1, s->NbVKnots());
  for (int i = 1; i <= s->NbVKnots(); ++i) {
    vknots(i) = s->VKnot(i);
    vmults(i) = s->VMultiplicity(i);
  }
  NCollection_Array1<double>& along = in_u ? uknots : vknots;
  const double lo = along(after ? knots - 1 : 1);
  const double hi = along(after ? knots : 2);
  // The span [lo, hi] as [0, 1]: the polynomial over [lo, hi + delta] is
  // its left part at t > 1, over [lo - delta, hi] its right part at t < 0.
  const double t = after ? (hi + delta - lo) / (hi - lo) : -delta / (hi - lo);
  const int count = in_u ? nu : nv;
  const int across = in_u ? nv : nu;
  const int first = after ? count - degree : 1;
  for (int j = 1; j <= across; ++j) {
    std::vector<Homogeneous> bezier;
    for (int i = first; i <= first + degree; ++i) {
      const gp_Pnt& p = in_u ? poles(i, j) : poles(j, i);
      const double w = in_u ? weights(i, j) : weights(j, i);
      bezier.push_back({p.X() * w, p.Y() * w, p.Z() * w, w});
    }
    const std::vector<Homogeneous> part = subdivided(bezier, t, after);
    for (int k = 0; k <= degree; ++k) {
      const Homogeneous& h = part[static_cast<std::size_t>(k)];
      if (!(h[3] > 0.0)) {
        throw std::runtime_error("extend: the surface could not be continued (its weights turn negative)");
      }
      const gp_Pnt p(h[0] / h[3], h[1] / h[3], h[2] / h[3]);
      if (in_u) {
        poles(first + k, j) = p;
        weights(first + k, j) = h[3];
      } else {
        poles(j, first + k) = p;
        weights(j, first + k) = h[3];
      }
    }
  }
  along(after ? knots : 1) = after ? hi + delta : lo - delta;
  occ::handle<Geom_BSplineSurface> result;
  if (s->IsURational() || s->IsVRational()) {
    result = new Geom_BSplineSurface(poles, weights, uknots, vknots, umults, vmults, s->UDegree(), s->VDegree(),
                                     s->IsUPeriodic(), s->IsVPeriodic());
  } else {
    result = new Geom_BSplineSurface(poles, uknots, vknots, umults, vmults, s->UDegree(), s->VDegree(),
                                     s->IsUPeriodic(), s->IsVPeriodic());
  }
  // The inner knot back to its own multiplicity: the surface did not
  // change there (left as it is where the removal finds it would).
  if (knots > 2 && inner_multiplicity < degree) {
    if (in_u) {
      result->RemoveUKnot(inner, inner_multiplicity, Precision::Confusion());
    } else {
      result->RemoveVKnot(inner, inner_multiplicity, Precision::Confusion());
    }
  }
  return result;
}

// How far past the start or the end of its U or V parameters the B-spline
// must be continued to run `reach` on along the surface: by the slowest
// speed of the parameter across that end, no more than 19 times the end
// span (the continued span's control points grow as that ratio to the
// power of the degree).
double parameter_reach(const Geom_BSplineSurface& spline, bool in_u, bool after, double reach) {
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  spline.Bounds(u1, u2, v1, v2);
  double slowest = std::numeric_limits<double>::max();
  double fastest = 0.0;
  for (int i = 0; i <= 8; ++i) {
    const double s = i / 8.0;
    const double u = in_u ? (after ? u2 : u1) : u1 + (u2 - u1) * s;
    const double v = in_u ? v1 + (v2 - v1) * s : (after ? v2 : v1);
    gp_Pnt p;
    gp_Vec du;
    gp_Vec dv;
    spline.D1(u, v, p, du, dv);
    const double speed = (in_u ? du : dv).Magnitude();
    slowest = std::min(slowest, speed);
    fastest = std::max(fastest, speed);
  }
  const int knots = in_u ? spline.NbUKnots() : spline.NbVKnots();
  const auto knot = [&](int i) { return in_u ? spline.UKnot(i) : spline.VKnot(i); };
  const double span = after ? knot(knots) - knot(knots - 1) : knot(2) - knot(1);
  const double speed = std::max(slowest, 1.0e-3 * fastest);
  if (!(speed > 1.0e-12)) {
    return span;
  }
  return std::min(1.5 * reach / speed, 19.0 * span);
}

// The surface continued past its bounds as it runs (Natural), at least
// `reach` along it where it is bounded: an analytic surface is itself
// (unbounded or periodic, a sphere stops at its poles), a B-spline or a
// Bezier its end spans' polynomials carried on, an offset surface the
// offset of its basis continued. Of the same parameters over its own
// range, so that a face's curves on it stay.
occ::handle<Geom_Surface> natural_surface(const occ::handle<Geom_Surface>& surface, double reach) {
  const occ::handle<Geom_RectangularTrimmedSurface> trimmed = occ::down_cast<Geom_RectangularTrimmedSurface>(surface);
  if (!trimmed.IsNull()) {
    return natural_surface(trimmed->BasisSurface(), reach);
  }
  const occ::handle<Geom_OffsetSurface> offset = occ::down_cast<Geom_OffsetSurface>(surface);
  if (!offset.IsNull()) {
    const occ::handle<Geom_Surface> basis = natural_surface(offset->BasisSurface(), reach);
    if (basis == offset->BasisSurface()) {
      return surface;
    }
    return new Geom_OffsetSurface(basis, offset->Offset(), true);
  }
  occ::handle<Geom_BSplineSurface> spline = occ::down_cast<Geom_BSplineSurface>(surface);
  if (spline.IsNull()) {
    const occ::handle<Geom_BezierSurface> bezier = occ::down_cast<Geom_BezierSurface>(surface);
    if (bezier.IsNull()) {
      return surface;
    }
    spline = GeomConvert::SurfaceToBSplineSurface(bezier);
  }
  const occ::handle<Geom_BSplineSurface> own = spline;
  for (const bool in_u : {true, false}) {
    if (in_u ? spline->IsUPeriodic() : spline->IsVPeriodic()) {
      continue;
    }
    for (const bool after : {false, true}) {
      spline = continued(spline, in_u, after, parameter_reach(*spline, in_u, after, reach));
    }
  }
  // The same surface over its own range.
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  own->Bounds(u1, u2, v1, v2);
  for (int i = 0; i <= 4; ++i) {
    for (int j = 0; j <= 4; ++j) {
      const double u = u1 + (u2 - u1) * i / 4.0;
      const double v = v1 + (v2 - v1) * j / 4.0;
      const gp_Pnt was = own->Value(u, v);
      if (was.Distance(spline->Value(u, v)) > 1.0e-6 + 1.0e-12 * gp_Vec(was.XYZ()).Magnitude()) {
        throw std::runtime_error("extend: the surface could not be continued");
      }
    }
  }
  return spline;
}

// Geodesics on a surface: paths that run straight on along it, in its
// parameters (the geodesic equations, fourth-order Runge-Kutta by arc
// length).
class Walk {
public:
  explicit Walk(occ::handle<Geom_Surface> surface) : m_surface(std::move(surface)) {
    m_surface->Bounds(m_u1, m_u2, m_v1, m_v2);
  }

  gp_Pnt point(const gp_Pnt2d& uv) const { return m_surface->Value(uv.X(), uv.Y()); }

  // The unit normal at uv, of the surface's parameters.
  gp_Vec normal(const gp_Pnt2d& uv) const {
    gp_Pnt p;
    gp_Vec du;
    gp_Vec dv;
    m_surface->D1(uv.X(), uv.Y(), p, du, dv);
    const gp_Vec n = du.Crossed(dv);
    if (n.Magnitude() < 1.0e-12) {
      throw std::runtime_error("extend: the surface has no normal where the extension starts");
    }
    return n.Normalized();
  }

  // The geodesic leaving uv along `direction` (put into the tangent
  // plane), `length` long: its points in the parameters, uv first.
  std::vector<gp_Pnt2d> path(const gp_Pnt2d& uv, const gp_Vec& direction, double length) const {
    gp_Pnt p;
    gp_Vec su;
    gp_Vec sv;
    m_surface->D1(uv.X(), uv.Y(), p, su, sv);
    const gp_Vec n = normal(uv);
    gp_Vec d = direction - n * direction.Dot(n);
    if (d.Magnitude() < 1.0e-12) {
      throw std::runtime_error("extend: a direction across an edge leaves the surface");
    }
    d.Normalize();
    const double e = su.Dot(su);
    const double f = su.Dot(sv);
    const double g = sv.Dot(sv);
    const double det = e * g - f * f;
    const double a = d.Dot(su);
    const double b = d.Dot(sv);
    State y{uv.X(), uv.Y(), (g * a - f * b) / det, (e * b - f * a) / det};
    const int steps = std::clamp(static_cast<int>(std::ceil(length / kWalkStep)), 16, 512);
    const double h = length / steps;
    std::vector<gp_Pnt2d> points{uv};
    for (int i = 0; i < steps; ++i) {
      const State k1 = rate(y);
      const State k2 = rate(moved(y, k1, h / 2));
      const State k3 = rate(moved(y, k2, h / 2));
      const State k4 = rate(moved(y, k3, h));
      for (std::size_t k = 0; k < 4; ++k) {
        y[k] += h / 6.0 * (k1[k] + 2.0 * k2[k] + 2.0 * k3[k] + k4[k]);
      }
      inside(y[0], y[1]);
      points.emplace_back(y[0], y[1]);
    }
    return points;
  }

private:
  // u, v and their rates by arc length.
  using State = std::array<double, 4>;

  static State moved(const State& y, const State& rate, double h) {
    return {y[0] + rate[0] * h, y[1] + rate[1] * h, y[2] + rate[2] * h, y[3] + rate[3] * h};
  }

  // The geodesic's rates: the surface's acceleration along the path has
  // no part in its tangent plane.
  State rate(const State& y) const {
    inside(y[0], y[1]);
    gp_Pnt p;
    gp_Vec su;
    gp_Vec sv;
    gp_Vec suu;
    gp_Vec svv;
    gp_Vec suv;
    m_surface->D2(y[0], y[1], p, su, sv, suu, svv, suv);
    const double e = su.Dot(su);
    const double f = su.Dot(sv);
    const double g = sv.Dot(sv);
    const double det = e * g - f * f;
    if (!(det > 1.0e-18 * std::max(1.0, e * g))) {
      throw std::runtime_error("extend: the surface has no direction where the extension reaches");
    }
    const gp_Vec acceleration = suu * (y[2] * y[2]) + suv * (2.0 * y[2] * y[3]) + svv * (y[3] * y[3]);
    const double ru = -acceleration.Dot(su);
    const double rv = -acceleration.Dot(sv);
    return {y[2], y[3], (g * ru - f * rv) / det, (e * rv - f * ru) / det};
  }

  void inside(double u, double v) const {
    const double tu = 1.0e-9 * std::max(1.0, std::abs(u));
    const double tv = 1.0e-9 * std::max(1.0, std::abs(v));
    if ((!m_surface->IsUPeriodic() && (u < m_u1 - tu || u > m_u2 + tu)) ||
        (!m_surface->IsVPeriodic() && (v < m_v1 - tv || v > m_v2 + tv))) {
      throw std::invalid_argument("unsupported: extend past where the face's surface ends");
    }
  }

  occ::handle<Geom_Surface> m_surface;
  double m_u1 = 0.0;
  double m_u2 = 0.0;
  double m_v1 = 0.0;
  double m_v2 = 0.0;
};

// The tangent of the edge, as its wire runs, where the wire enters it or
// leaves it (`at_end`).
gp_Vec running(const TopoDS_Edge& edge, bool at_end) {
  const BRepAdaptor_Curve curve(edge);
  const bool reversed = edge.Orientation() == TopAbs_REVERSED;
  gp_Pnt p;
  gp_Vec d;
  curve.D1(at_end != reversed ? curve.LastParameter() : curve.FirstParameter(), p, d);
  if (reversed) {
    d.Reverse();
  }
  return d;
}

// A picked edge of a curved face's wire and its extension.
struct Reach {
  TopoDS_Edge edge; // as the wire runs
  occ::handle<Geom2d_Curve> pcurve;
  double from = 0.0; // its parameters where the wire enters it
  double to = 0.0;   // and leaves it
  std::vector<gp_Pnt2d> far; // `distance` across it, as the wire runs
  gp_Vec out_from;           // across it, away from the face, at its ends
  gp_Vec out_to;
};

// `sense` -1 walks into the face instead (a setback, mitcad#3666); `out_from`
// and `out_to` point away from the face either way.
Reach reach_of(const TopoDS_Edge& edge, const TopoDS_Face& face, const Walk& walk, double distance,
               double sense = 1.0) {
  Reach reach;
  reach.edge = edge;
  double first = 0.0;
  double last = 0.0;
  reach.pcurve = BRep_Tool::CurveOnSurface(edge, face, first, last);
  if (reach.pcurve.IsNull()) {
    throw std::runtime_error("extend: an edge has no curve on its face");
  }
  const bool reversed = edge.Orientation() == TopAbs_REVERSED;
  reach.from = reversed ? last : first;
  reach.to = reversed ? first : last;
  constexpr int samples = 32;
  for (int i = 0; i <= samples; ++i) {
    const double t = reach.from + (reach.to - reach.from) * i / samples;
    const gp_Vec out(detail::across_edge(edge, face, t));
    reach.far.push_back(walk.path(reach.pcurve->Value(t), out * sense, distance).back());
    if (i == 0) {
      reach.out_from = out;
    }
    if (i == samples) {
      reach.out_to = out;
    }
  }
  return reach;
}

// sin(kMinEndAngleDegrees): a side continues a neighbouring edge, and two
// picked edges meet in a mitre, only as steep as this to the end line.
double flattest() { return std::sin(kMinEndAngleDegrees * std::acos(-1.0) / 180.0); }

// Where the extensions of two picked edges of a face that follow each
// other in a wire meet, `a` entering their vertex and `b` leaving it: the
// mitre, along the geodesic between their directions across them. Smooth
// there, `distance` across both.
gp_Pnt2d joint(const Reach& a, const Reach& b, const Walk& walk, double distance) {
  const gp_Pnt2d uv = a.pcurve->Value(a.to);
  const double cosine = std::clamp(a.out_to.Dot(b.out_from), -1.0, 1.0);
  if (cosine < 1.0 - 1.0e-6) {
    if (running(b.edge, false).Dot(a.out_to) > 0.0) {
      throw std::invalid_argument("unsupported: extend round an inner corner between picked edges of a curved face");
    }
    // The mitre meets the end lines at half the turn.
    if (std::sqrt((1.0 + cosine) / 2.0) < flattest()) {
      throw std::invalid_argument("unsupported: extend round a sharp corner between picked edges of a curved face");
    }
  }
  return walk.path(uv, a.out_to + b.out_from, distance * std::sqrt(2.0 / (1.0 + cosine))).back();
}

// The side of a run of picked edges at its end `vertex` (at uv), where the
// face's unpicked edge `neighbour` meets it: the geodesic that continues
// the neighbour up to the end line (as far as `distance` across the
// edge), or square to the edge (`out`, away from the face) where the
// neighbour turns back into the face or meets the end line more flatly
// than kMinEndAngleDegrees.
std::vector<gp_Pnt2d> side(const TopoDS_Edge& neighbour, const TopoDS_Vertex& vertex, const gp_Pnt2d& uv,
                           const gp_Vec& out, const Walk& walk, double distance) {
  gp_Vec along;
  if (!neighbour.IsNull() && !BRep_Tool::Degenerated(neighbour) &&
      continuation(neighbour, vertex, gp_Dir(walk.normal(uv)), along)) {
    const double rise = along.Dot(out);
    if (rise >= flattest()) {
      return walk.path(uv, along, distance / rise);
    }
  }
  return walk.path(uv, out, distance);
}

TopoDS_Vertex vertex_at(const gp_Pnt& point) {
  TopoDS_Vertex vertex;
  BRep_Builder().MakeVertex(vertex, point, kEdgeTolerance);
  return vertex;
}

// An edge of the face (built on its continued surface) from `from` to `to`
// through the points in its parameters.
TopoDS_Edge edge_through(const std::vector<gp_Pnt2d>& points, const TopoDS_Vertex& from, const TopoDS_Vertex& to,
                         const TopoDS_Face& face) {
  std::vector<gp_Pnt2d> kept;
  for (const gp_Pnt2d& p : points) {
    if (kept.empty() || kept.back().Distance(p) > 1.0e-12) {
      kept.push_back(p);
    }
  }
  if (kept.size() < 2) {
    throw std::runtime_error("extend: an edge of the extension has no length");
  }
  occ::handle<NCollection_HArray1<gp_Pnt2d>> array =
      new NCollection_HArray1<gp_Pnt2d>(1, static_cast<int>(kept.size()));
  for (std::size_t i = 0; i < kept.size(); ++i) {
    array->SetValue(static_cast<int>(i) + 1, kept[i]);
  }
  Geom2dAPI_Interpolate interpolate(array, false, 1.0e-12);
  interpolate.Perform();
  if (!interpolate.IsDone()) {
    throw std::runtime_error("extend: an edge of the extension could not be fitted");
  }
  const occ::handle<Geom2d_BSplineCurve> curve = interpolate.Curve();
  BRep_Builder builder;
  TopoDS_Edge edge;
  builder.MakeEdge(edge);
  builder.UpdateEdge(edge, curve, face, kEdgeTolerance);
  builder.Add(edge, from.Oriented(TopAbs_FORWARD));
  builder.Add(edge, to.Oriented(TopAbs_REVERSED));
  builder.Range(edge, curve->FirstParameter(), curve->LastParameter());
  if (!BRepLib::BuildCurve3d(edge, kEdgeTolerance)) {
    throw std::runtime_error("extend: an edge of the extension could not be built");
  }
  return edge;
}

bool among(const std::vector<TopoDS_Shape>& shapes, const TopoDS_Shape& shape) {
  return std::any_of(shapes.begin(), shapes.end(), [&](const TopoDS_Shape& s) { return s.IsSame(shape); });
}

// A wire of the face (`forward`: the face's own orientation) for `result`
// (the face on its continued surface): each run of picked edges replaced
// by a side from its first vertex, the far curves and a side back to its
// last vertex; a wire of picked edges only by its far curves.
TopoDS_Wire extended_wire(const TopoDS_Wire& wire, const TopoDS_Face& forward, const TopoDS_Face& result,
                          const std::vector<TopoDS_Shape>& picked, const Walk& walk, double distance) {
  std::vector<TopoDS_Edge> order;
  for (BRepTools_WireExplorer x(wire, forward); x.More(); x.Next()) {
    order.push_back(x.Current());
  }
  const std::size_t n = order.size();
  std::vector<bool> marks;
  for (const TopoDS_Edge& edge : order) {
    marks.push_back(among(picked, edge));
  }
  const bool all = std::all_of(marks.begin(), marks.end(), [](bool m) { return m; });
  if (n == 0 || std::none_of(marks.begin(), marks.end(), [](bool m) { return m; })) {
    return wire;
  }
  // From an unpicked edge, so that no run wraps round the start.
  std::size_t start = 0;
  while (!all && marks[start]) {
    ++start;
  }
  BRep_Builder builder;
  TopoDS_Wire made;
  builder.MakeWire(made);
  std::size_t i = 0;
  while (i < n) {
    const std::size_t at = (start + i) % n;
    if (!marks[at]) {
      builder.Add(made, order[at]);
      ++i;
      continue;
    }
    std::vector<Reach> run;
    while (i < n && marks[(start + i) % n]) {
      run.push_back(reach_of(order[(start + i) % n], forward, walk, distance));
      ++i;
    }
    // The far vertices where the run's edges meet (a closed run: also its
    // last and first).
    std::vector<TopoDS_Vertex> joints;
    const std::size_t m = run.size();
    for (std::size_t k = 0; k + 1 < m || (all && k < m); ++k) {
      Reach& a = run[k];
      Reach& b = run[(k + 1) % m];
      const gp_Pnt2d uv = joint(a, b, walk, distance);
      a.far.back() = uv;
      b.far.front() = uv;
      joints.push_back(vertex_at(walk.point(uv)));
    }
    if (all) {
      for (std::size_t k = 0; k < m; ++k) {
        builder.Add(made, edge_through(run[k].far, joints[(k + m - 1) % m], joints[k], result));
      }
      continue;
    }
    const TopoDS_Edge& before = order[(at + n - 1) % n];
    const TopoDS_Edge& after = order[(start + i) % n];
    const TopoDS_Vertex first = TopExp::FirstVertex(run.front().edge, true);
    const TopoDS_Vertex last = TopExp::LastVertex(run.back().edge, true);
    const std::vector<gp_Pnt2d> rise = side(before, first, run.front().pcurve->Value(run.front().from),
                                            run.front().out_from, walk, distance);
    std::vector<gp_Pnt2d> fall =
        side(after, last, run.back().pcurve->Value(run.back().to), run.back().out_to, walk, distance);
    run.front().far.front() = rise.back();
    run.back().far.back() = fall.back();
    const TopoDS_Vertex rise_end = vertex_at(walk.point(rise.back()));
    const TopoDS_Vertex fall_end = vertex_at(walk.point(fall.back()));
    builder.Add(made, edge_through(rise, first, rise_end, result));
    for (std::size_t k = 0; k < m; ++k) {
      builder.Add(made, edge_through(run[k].far, k == 0 ? rise_end : joints[k - 1],
                                     k + 1 == m ? fall_end : joints[k], result));
    }
    std::reverse(fall.begin(), fall.end());
    builder.Add(made, edge_through(fall, fall_end, last, result));
  }
  return made;
}

// The face extended Natural `distance` along its surface past the picked
// edges (see above), its other edges kept. Built on a copy: the input face
// is only read.
TopoDS_Face extended_past_trims(const TopoDS_Face& face, const std::vector<TopoDS_Edge>& edges, double distance) {
  BRepBuilderAPI_Copy copier(face, true, false);
  const TopoDS_Face copy = TopoDS::Face(copier.Shape());
  std::vector<TopoDS_Shape> picked;
  for (const TopoDS_Edge& edge : edges) {
    picked.push_back(copier.ModifiedShape(edge));
  }
  TopLoc_Location location;
  const occ::handle<Geom_Surface> own = BRep_Tool::Surface(copy, location);
  if (own.IsNull()) {
    throw std::invalid_argument("extend: a face has no surface");
  }
  // Long enough for a side that continues a neighbour at the flattest.
  const occ::handle<Geom_Surface> surface = natural_surface(own, 4.0 * distance);
  const Walk walk(location.IsIdentity()
                      ? surface
                      : occ::handle<Geom_Surface>(
                            occ::down_cast<Geom_Surface>(surface->Transformed(location.Transformation()))));
  BRep_Builder builder;
  TopoDS_Face result;
  builder.MakeFace(result, surface, location, BRep_Tool::Tolerance(copy));
  const TopoDS_Face forward = TopoDS::Face(copy.Oriented(TopAbs_FORWARD));
  // The kept edges on the continued surface, with their curves on the
  // face's own (of the same parameters).
  for (TopExp_Explorer x(forward, TopAbs_EDGE); x.More(); x.Next()) {
    const TopoDS_Edge& edge = TopoDS::Edge(x.Current());
    if (among(picked, edge)) {
      continue;
    }
    const double tolerance = BRep_Tool::Tolerance(edge);
    double a = 0.0;
    double b = 0.0;
    if (BRep_Tool::IsClosed(edge, forward)) {
      const occ::handle<Geom2d_Curve> c1 =
          BRep_Tool::CurveOnSurface(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)), forward, a, b);
      const occ::handle<Geom2d_Curve> c2 =
          BRep_Tool::CurveOnSurface(TopoDS::Edge(edge.Oriented(TopAbs_REVERSED)), forward, a, b);
      builder.UpdateEdge(edge, c1, c2, result, tolerance);
    } else {
      builder.UpdateEdge(edge, BRep_Tool::CurveOnSurface(edge, forward, a, b), result, tolerance);
    }
    builder.Range(edge, result, a, b);
  }
  for (TopoDS_Iterator w(forward); w.More(); w.Next()) {
    if (w.Value().ShapeType() == TopAbs_WIRE) {
      builder.Add(result, extended_wire(TopoDS::Wire(w.Value()), forward, result, picked, walk, distance));
    }
  }
  BRepLib::UpdateTolerances(result);
  result.Orientation(face.Orientation());
  return result;
}

// The tolerance the faces are sewn with after an extension: kSewing, or,
// where far corners of the extensions of different faces lie a little
// apart (two surfaces tangent along their shared edge, each continued its
// own way), up to kJoin, as far apart as they lie.
double joining_tolerance(const Shape& body, const std::vector<TopoDS_Shape>& extended) {
  std::vector<gp_Pnt> old;
  for (int i = 0; i < body.vertex_count(); ++i) {
    old.push_back(BRep_Tool::Pnt(body.vertex(i)));
  }
  std::vector<std::pair<std::size_t, gp_Pnt>> fresh;
  for (std::size_t k = 0; k < extended.size(); ++k) {
    for (TopExp_Explorer v(extended[k], TopAbs_VERTEX); v.More(); v.Next()) {
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
      if (std::none_of(old.begin(), old.end(), [&](const gp_Pnt& q) { return q.Distance(p) <= kSewing; })) {
        fresh.emplace_back(k, p);
      }
    }
  }
  double gap = 0.0;
  for (std::size_t i = 0; i < fresh.size(); ++i) {
    for (std::size_t j = i + 1; j < fresh.size(); ++j) {
      const double d = fresh[i].second.Distance(fresh[j].second);
      if (fresh[i].first != fresh[j].first && d > kSewing && d <= kJoin) {
        gap = std::max(gap, d);
      }
    }
  }
  return gap > 0.0 ? std::min(kJoin, 1.5 * gap) : kSewing;
}

// The picked edges by face, in the order picked; each must be a free edge
// of the surface's open boundary.
std::map<int, std::vector<int>> picked_by_face(const Shape& body, const std::vector<std::string>& edges,
                                               const std::vector<OpeningEdges>& openings) {
  const detail::EdgeFaces edge_faces(body);
  std::map<int, std::vector<int>> by_face;
  for (const int e : picked_edges(body, edges, openings)) {
    const std::vector<int> faces = edge_faces.at(e);
    if (faces.size() != 1 || BRep_Tool::IsClosed(body.edge(e), body.face(faces.front()))) {
      const std::string why = " is not on the surface's open boundary";
      throw std::invalid_argument(
          edge_error(body.edge_name(e), "extend: an edge" + why, "extend: edge " + body.edge_name(e) + why));
    }
    by_face[faces.front()].push_back(e);
  }
  return by_face;
}

// Each face of the body (by index), those of `by_face` extended `distance`
// past their picked edges (see extend_surface in the header), the others
// as they are.
std::vector<TopoDS_Shape> extended_faces(const Shape& body, const std::map<int, std::vector<int>>& by_face,
                                         double distance, ExtendMode mode) {
  std::map<int, std::array<bool, 4>> sides; // face -> sides to extend
  // Planar faces trimmed inside their planes -> their edges to extend
  // past (mitcad#1955).
  std::map<int, std::vector<TopoDS_Edge>> planes;
  // Faces extended Natural past edges that need not run along their
  // parameter range's sides -> those edges (mitcad#2525): curved faces
  // trimmed inside their surfaces, and planes past curved edges.
  std::map<int, std::vector<TopoDS_Edge>> trims;
  for (const auto& [f, picked] : by_face) {
    const TopoDS_Face& face = body.face(f);
    std::vector<TopoDS_Edge> list;
    for (const int e : picked) {
      list.push_back(body.edge(e));
    }
    if (planar(face) && !untrimmed(face)) {
      // Straight edges as the planar path takes them; past a curved one
      // the plane continues as itself in every mode.
      const bool straight = std::all_of(list.begin(), list.end(), [](const TopoDS_Edge& edge) {
        return BRepAdaptor_Curve(edge).GetType() == GeomAbs_Line;
      });
      (straight ? planes : trims)[f] = list;
      continue;
    }
    std::vector<int> along;
    for (const int e : picked) {
      along.push_back(side_of(body.edge(e), face));
    }
    if (mode == ExtendMode::Natural &&
        (!untrimmed(face) || std::any_of(along.begin(), along.end(), [](int side) { return side < 0; }))) {
      trims[f] = list;
      continue;
    }
    for (std::size_t i = 0; i < picked.size(); ++i) {
      const int e = picked[i];
      if (along[i] < 0) {
        const std::string why = ", which does not run along a side of its face's parameter range";
        throw std::invalid_argument(edge_error(body.edge_name(e), "unsupported: extend of an edge" + why,
                                               "unsupported: extend of edge " + body.edge_name(e) + why));
      }
      sides[f][static_cast<std::size_t>(along[i])] = true;
    }
  }
  std::vector<TopoDS_Shape> parts;
  for (int f = 0; f < body.face_count(); ++f) {
    const auto found = sides.find(f);
    const auto plane = planes.find(f);
    const auto trim = trims.find(f);
    parts.push_back(plane != planes.end()  ? TopoDS_Shape(extended_planar_face(body.face(f), plane->second, distance))
                    : trim != trims.end()  ? TopoDS_Shape(extended_past_trims(body.face(f), trim->second, distance))
                    : found == sides.end() ? TopoDS_Shape(body.face(f))
                                           : TopoDS_Shape(extended_face(body.face(f), found->second, distance, mode)));
  }
  return parts;
}

// The faces sewn into the body again, with their names; `changed` the
// faces that are new (their far corners joined as joining_tolerance says).
ShapePtr sewn_faces(const Shape& body, const std::vector<TopoDS_Shape>& parts, const std::vector<TopoDS_Shape>& changed) {
  std::vector<Shape::NamedFace> named;
  for (int f = 0; f < body.face_count(); ++f) {
    named.push_back({parts[static_cast<std::size_t>(f)], body.face_names(f)});
  }
  const Shape faces(detail::compound_or_single(parts), named);
  return stitch({&faces}, joining_tolerance(body, changed));
}

// The faces of `by_face` among the parts.
std::vector<TopoDS_Shape> changed_parts(const std::vector<TopoDS_Shape>& parts,
                                        const std::map<int, std::vector<int>>& by_face) {
  std::vector<TopoDS_Shape> changed;
  for (const auto& entry : by_face) {
    changed.push_back(parts[static_cast<std::size_t>(entry.first)]);
  }
  return changed;
}

// The pieces an operation made of `shapes` (they themselves when it left
// them as they were), from its history.
std::vector<TopoDS_Shape> images_of(BRepAlgoAPI_Splitter& splitter, const std::vector<TopoDS_Shape>& shapes) {
  std::vector<TopoDS_Shape> images;
  for (const TopoDS_Shape& shape : shapes) {
    const NCollection_List<TopoDS_Shape>& modified = splitter.Modified(shape);
    if (!modified.IsEmpty()) {
      for (const TopoDS_Shape& image : modified) {
        images.push_back(image);
      }
    } else if (!splitter.IsDeleted(shape)) {
      images.push_back(shape);
    }
  }
  return images;
}

// Whether any edge of the face is among the edges.
bool has_edge_among(const TopoDS_Shape& face, const std::vector<TopoDS_Shape>& edges) {
  for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
    if (among(edges, e.Current())) {
      return true;
    }
  }
  return false;
}

// The face split by the tools (edges on it, or shapes that cross it): its
// pieces, and the splitter for their history. Throws when the split fails.
std::vector<TopoDS_Shape> split_face(const TopoDS_Face& face, const NCollection_List<TopoDS_Shape>& tools,
                                     BRepAlgoAPI_Splitter& splitter, const char* failure) {
  NCollection_List<TopoDS_Shape> arguments;
  arguments.Append(face);
  splitter.SetArguments(arguments);
  splitter.SetTools(tools);
  splitter.SetNonDestructive(true);
  splitter.Build();
  if (!splitter.IsDone() || splitter.HasErrors()) {
    throw std::runtime_error(failure);
  }
  std::vector<TopoDS_Shape> pieces;
  for (TopExp_Explorer f(splitter.Shape(), TopAbs_FACE); f.More(); f.Next()) {
    pieces.push_back(f.Current());
  }
  return pieces;
}

// --- Setback: a negative Extend distance (mitcad#3666, GitHub
// mitcad/Mitcad#1236)
//
// A strip `setback` wide is taken off a face along each run of its picked
// edges (picked edges that follow each other in a wire), measured along the
// face's own surface: from each point of the run a geodesic square to the
// edge, into the face and `setback` long, ends on the strip's inner
// boundary (on the surface continued as Natural continues it, so that the
// boundary may run a little past the face). Where two picked edges of a run
// meet, their inner boundaries meet at the mitre (cut back where they cross,
// carried on to meet where they part); a corner sharper than
// kMinEndAngleDegrees allows is refused. At an end of a run, where the
// face's neighbouring edge comes into the strip at kMinEndAngleDegrees or
// more, the inner boundary runs on until it has left the face (the strip
// ends along the neighbour); where the neighbour runs on beside the edge's
// line or turns away from the strip, it turns square back to the run's
// end. The face is split along those curves and the pieces that border
// picked edges are left out: one piece must remain.

// Whether a strip set back from a run of picked edges ends along the face's
// neighbouring edge at the run's end `vertex` (at uv): the neighbour comes
// into the strip at least as steeply as kMinEndAngleDegrees (`out` points
// away from the face, square to the run's edge there).
bool ends_along(const TopoDS_Edge& neighbour, const TopoDS_Vertex& vertex, const gp_Pnt2d& uv, const gp_Vec& out,
                const Walk& walk) {
  gp_Vec along;
  if (neighbour.IsNull() || BRep_Tool::Degenerated(neighbour) ||
      !continuation(neighbour, vertex, gp_Dir(walk.normal(uv)), along)) {
    return true;
  }
  return along.Dot(out) >= flattest();
}

// The points of the geodesic from uv along `direction` until it has left
// the face, one step past where it left (uv not among them); none when uv
// lies outside the face already. Throws when it does not leave the face
// within eight setbacks (a neighbour at kMinEndAngleDegrees is crossed
// within 1 / tan(15 degrees), 3.7 setbacks).
std::vector<gp_Pnt2d> run_off(gp_Pnt2d uv, gp_Vec direction, const Walk& walk, const TopoDS_Face& face,
                              double setback) {
  const auto outside = [&](const gp_Pnt2d& p) {
    const BRepClass_FaceClassifier classifier(face, p, 1.0e-7);
    return classifier.State() == TopAbs_OUT;
  };
  std::vector<gp_Pnt2d> points;
  if (outside(uv)) {
    return points;
  }
  constexpr int chunks = 16;
  for (int c = 0; c < chunks; ++c) {
    const std::vector<gp_Pnt2d> path = walk.path(uv, direction, setback / 2.0);
    for (std::size_t i = 1; i < path.size(); ++i) {
      points.push_back(path[i]);
      if (outside(path[i])) {
        const gp_Vec step(walk.point(path[i - 1]), walk.point(path[i]));
        if (step.Magnitude() > 1.0e-12) {
          points.push_back(walk.path(path[i], step, step.Magnitude()).back());
        }
        return points;
      }
    }
    direction = gp_Vec(walk.point(path[path.size() - 2]), walk.point(path.back()));
    uv = path.back();
  }
  throw std::invalid_argument("extend: the setback's inner boundary does not reach the face's boundary beside "
                              "the picked edges");
}

// Where the inner boundaries of two picked edges that follow each other in
// a wire meet, `a` entering their vertex and `b` leaving it: the mitre,
// along the geodesic between their directions into the face.
gp_Pnt2d inner_joint(const Reach& a, const Reach& b, const Walk& walk, double setback) {
  const double cosine = std::clamp(a.out_to.Dot(b.out_from), -1.0, 1.0);
  if (cosine < 1.0 - 1.0e-6 && std::sqrt((1.0 + cosine) / 2.0) < flattest()) {
    throw std::invalid_argument("unsupported: a setback round a sharp corner between picked edges");
  }
  return walk.path(a.pcurve->Value(a.to), -(a.out_to + b.out_from), setback * std::sqrt(2.0 / (1.0 + cosine)))
      .back();
}

// An inner boundary (points in the walk's parameters, as its edge runs)
// ending at the mitre `corner`: its point at the edge's end and those at or
// past the mitre (along `along`, the edge's direction there) left out.
void end_at(std::vector<gp_Pnt2d>& path, const gp_Pnt2d& corner, const gp_Vec& along, const Walk& walk) {
  const gp_Pnt mitre = walk.point(corner);
  path.pop_back();
  while (path.size() > 1 && gp_Vec(mitre, walk.point(path.back())).Dot(along) >= 0.0) {
    path.pop_back();
  }
  path.push_back(corner);
}

// The same at the start: starting at the mitre, the points before it left
// out.
void start_at(std::vector<gp_Pnt2d>& path, const gp_Pnt2d& corner, const gp_Vec& along, const Walk& walk) {
  const gp_Pnt mitre = walk.point(corner);
  path.erase(path.begin());
  while (path.size() > 1 && gp_Vec(mitre, walk.point(path.front())).Dot(along) <= 0.0) {
    path.erase(path.begin());
  }
  path.insert(path.begin(), corner);
}

// Throws when the inner boundary of the edge (as `reach` walked it, before
// its ends were changed) turns back against the edge: the setback is wider
// than the edge's curve allows (the boundary would fold over itself).
void require_unfolded(const Reach& reach, const Walk& walk) {
  const BRepAdaptor_Curve curve(reach.edge);
  const bool reversed = reach.edge.Orientation() == TopAbs_REVERSED;
  const std::size_t n = reach.far.size();
  for (std::size_t i = 0; i + 1 < n; ++i) {
    const double t = reach.from + (reach.to - reach.from) * static_cast<double>(i) / static_cast<double>(n - 1);
    gp_Pnt p;
    gp_Vec along;
    curve.D1(t, p, along);
    if (reversed) {
      along.Reverse();
    }
    const gp_Vec step(walk.point(reach.far[i]), walk.point(reach.far[i + 1]));
    if (step.Magnitude() > 1.0e-9 && step.Dot(along) <= 0.0) {
      throw std::invalid_argument("extend: the setback is wider than the curve of a picked edge allows: the strip's "
                                  "inner boundary would fold over itself");
    }
  }
}

// The cuts along the inner boundaries of the runs of picked edges of the
// wire (`forward`: the face's own orientation), built on `host` (a face on
// the continued surface), appended to `cuts`.
void inner_cuts(const TopoDS_Wire& wire, const TopoDS_Face& forward, const TopoDS_Face& host,
                const std::vector<TopoDS_Shape>& picked, const Walk& walk, double setback,
                NCollection_List<TopoDS_Shape>& cuts) {
  std::vector<TopoDS_Edge> order;
  for (BRepTools_WireExplorer x(wire, forward); x.More(); x.Next()) {
    order.push_back(x.Current());
  }
  const std::size_t n = order.size();
  std::vector<bool> marks;
  for (const TopoDS_Edge& edge : order) {
    marks.push_back(among(picked, edge));
  }
  const bool all = std::all_of(marks.begin(), marks.end(), [](bool m) { return m; });
  if (n == 0 || std::none_of(marks.begin(), marks.end(), [](bool m) { return m; })) {
    return;
  }
  // From an unpicked edge, so that no run wraps round the start.
  std::size_t start = 0;
  while (!all && marks[start]) {
    ++start;
  }
  std::size_t i = 0;
  while (i < n) {
    const std::size_t at = (start + i) % n;
    if (!marks[at]) {
      ++i;
      continue;
    }
    std::vector<Reach> run;
    while (i < n && marks[(start + i) % n]) {
      run.push_back(reach_of(order[(start + i) % n], forward, walk, setback, -1.0));
      require_unfolded(run.back(), walk);
      ++i;
    }
    const std::size_t m = run.size();
    std::vector<std::vector<gp_Pnt2d>> paths;
    for (const Reach& reach : run) {
      paths.push_back(reach.far);
    }
    // The mitres where the run's edges meet (a closed run: also its last
    // and first).
    std::vector<TopoDS_Vertex> joints;
    for (std::size_t k = 0; k + 1 < m || (all && k < m); ++k) {
      const Reach& a = run[k];
      const Reach& b = run[(k + 1) % m];
      const gp_Pnt2d corner = inner_joint(a, b, walk, setback);
      end_at(paths[k], corner, running(a.edge, true), walk);
      start_at(paths[(k + 1) % m], corner, running(b.edge, false), walk);
      joints.push_back(vertex_at(walk.point(corner)));
    }
    // Strips along neighbouring picked edges that overlap past one of them
    // leave its inner boundary running backwards.
    for (std::size_t k = 0; k < m; ++k) {
      const gp_Vec chord(BRep_Tool::Pnt(TopExp::FirstVertex(run[k].edge, true)),
                         BRep_Tool::Pnt(TopExp::LastVertex(run[k].edge, true)));
      const gp_Vec inner(walk.point(paths[k].front()), walk.point(paths[k].back()));
      if (chord.Magnitude() > 1.0e-9 && inner.Dot(chord) <= 0.0) {
        throw std::invalid_argument("extend: the setback is too wide for the picked edges: the strips along "
                                    "neighbouring edges would overlap past one of them");
      }
    }
    if (all) {
      for (std::size_t k = 0; k < m; ++k) {
        cuts.Append(edge_through(paths[k], joints[(k + m - 1) % m], joints[k], host));
      }
      continue;
    }
    const TopoDS_Edge& before = order[(at + n - 1) % n];
    const TopoDS_Edge& after = order[(start + i) % n];
    const TopoDS_Vertex first = TopExp::FirstVertex(run.front().edge, true);
    const TopoDS_Vertex last = TopExp::LastVertex(run.back().edge, true);
    const gp_Pnt2d first_uv = run.front().pcurve->Value(run.front().from);
    const gp_Pnt2d last_uv = run.back().pcurve->Value(run.back().to);
    std::vector<gp_Pnt2d>& head = paths.front();
    std::vector<gp_Pnt2d>& tail = paths.back();
    // The run's start: on backwards until off the face, or square back to
    // its first vertex.
    TopoDS_Vertex head_end;
    if (ends_along(before, first, first_uv, run.front().out_from, walk)) {
      const std::vector<gp_Pnt2d> off =
          run_off(head.front(), gp_Vec(walk.point(head[1]), walk.point(head[0])), walk, forward, setback);
      head.insert(head.begin(), off.rbegin(), off.rend());
      head_end = vertex_at(walk.point(head.front()));
    } else {
      head_end = vertex_at(walk.point(head.front()));
      std::vector<gp_Pnt2d> square = walk.path(first_uv, -run.front().out_from, setback);
      square.back() = head.front();
      cuts.Append(edge_through(square, vertex_at(BRep_Tool::Pnt(first)), head_end, host));
    }
    // Its end alike, on forwards or square back to its last vertex.
    TopoDS_Vertex tail_end;
    if (ends_along(after, last, last_uv, run.back().out_to, walk)) {
      const std::size_t z = tail.size();
      const std::vector<gp_Pnt2d> off =
          run_off(tail.back(), gp_Vec(walk.point(tail[z - 2]), walk.point(tail[z - 1])), walk, forward, setback);
      tail.insert(tail.end(), off.begin(), off.end());
      tail_end = vertex_at(walk.point(tail.back()));
    } else {
      tail_end = vertex_at(walk.point(tail.back()));
      std::vector<gp_Pnt2d> square = walk.path(last_uv, -run.back().out_to, setback);
      square.back() = tail.back();
      std::reverse(square.begin(), square.end());
      cuts.Append(edge_through(square, tail_end, vertex_at(BRep_Tool::Pnt(last)), host));
    }
    for (std::size_t k = 0; k < m; ++k) {
      cuts.Append(edge_through(paths[k], k == 0 ? head_end : joints[k - 1], k + 1 == m ? tail_end : joints[k], host));
    }
  }
}

// The face with a strip `setback` wide taken off along the picked edges
// (see above). Built on a copy: the input face is only read.
TopoDS_Face setback_face(const TopoDS_Face& face, const std::vector<TopoDS_Edge>& edges, double setback) {
  BRepBuilderAPI_Copy copier(face, true, false);
  const TopoDS_Face copy = TopoDS::Face(copier.Shape());
  std::vector<TopoDS_Shape> picked;
  for (const TopoDS_Edge& edge : edges) {
    picked.push_back(copier.ModifiedShape(edge));
  }
  TopLoc_Location location;
  const occ::handle<Geom_Surface> own = BRep_Tool::Surface(copy, location);
  if (own.IsNull()) {
    throw std::invalid_argument("extend: a face has no surface");
  }
  // Long enough for the inner boundary to run off the face (run_off).
  const occ::handle<Geom_Surface> surface = natural_surface(own, 10.0 * setback);
  const Walk walk(location.IsIdentity()
                      ? surface
                      : occ::handle<Geom_Surface>(
                            occ::down_cast<Geom_Surface>(surface->Transformed(location.Transformation()))));
  BRep_Builder builder;
  TopoDS_Face host;
  builder.MakeFace(host, surface, location, BRep_Tool::Tolerance(copy));
  const TopoDS_Face forward = TopoDS::Face(copy.Oriented(TopAbs_FORWARD));
  NCollection_List<TopoDS_Shape> cuts;
  for (TopoDS_Iterator w(forward); w.More(); w.Next()) {
    if (w.Value().ShapeType() == TopAbs_WIRE) {
      inner_cuts(TopoDS::Wire(w.Value()), forward, host, picked, walk, setback, cuts);
    }
  }
  // The cuts' vertices within reach of their curves.
  BRep_Builder together;
  TopoDS_Compound all;
  together.MakeCompound(all);
  for (const TopoDS_Shape& cut : cuts) {
    together.Add(all, cut);
  }
  BRepLib::UpdateTolerances(all);
  BRepAlgoAPI_Splitter splitter;
  const std::vector<TopoDS_Shape> pieces =
      split_face(copy, cuts, splitter, "extend: the face could not be cut along the setback");
  const std::vector<TopoDS_Shape> borders = images_of(splitter, picked);
  std::vector<TopoDS_Shape> kept;
  for (const TopoDS_Shape& piece : pieces) {
    if (!has_edge_among(piece, borders)) {
      kept.push_back(piece);
    }
  }
  if (kept.empty()) {
    throw std::invalid_argument("extend: the setback is as wide as the face or wider: nothing of the face would be "
                                "left");
  }
  if (kept.size() > 1) {
    throw std::invalid_argument("extend: the setback would cut the face into separate pieces");
  }
  if (!BRepCheck_Analyzer(kept.front()).IsValid()) {
    throw std::runtime_error("extend: the setback would leave the face with an invalid boundary");
  }
  return TopoDS::Face(kept.front());
}

// --- Extend up to an object (mitcad#3666)
//
// Each face is extended (as a positive distance extends it) far enough to
// pass the target, then split where the target meets the extended face
// (curves fall onto it along its normals; faces and planes cut it) and the
// piece that holds the face kept. Far enough: the farthest any point of
// the picked edges lies from the target, a quarter more and 1 mm, doubled
// while the target does not bound every face's continuation (at most three
// times: a target along a curved surface lies farther along it than in
// space).

// How a target bounds a face's continuation.
enum class Bound {
  Reached, // the face's continuation stops at the target all across
  Unmet,   // the target does not meet the continuation
  Partly,  // the continuation runs on past the target beside it
  Crosses, // the target crosses the face itself
};

// The target as one shape: the curves' edges, or the faces; null for a
// plane.
TopoDS_Shape target_shape(const ExtendTarget& target) {
  const int kinds = static_cast<int>(!target.curves.empty()) + static_cast<int>(target.body != nullptr) +
                    static_cast<int>(target.plane.has_value());
  if (kinds != 1) {
    throw std::invalid_argument("extend: give one object to extend up to: curves, faces or a plane");
  }
  std::vector<TopoDS_Shape> shapes;
  if (!target.curves.empty()) {
    for (const ModelCurve& curve : target.curves) {
      if (curve.kind != ModelCurveKind::Point) {
        shapes.push_back(detail::model_edge(curve));
      }
    }
    if (shapes.empty()) {
      throw std::invalid_argument("extend: the curves to extend up to have no length");
    }
  } else if (target.body != nullptr) {
    detail::require_surfaces(target.body->occt(), "extend");
    if (target.faces.empty()) {
      for (int f = 0; f < target.body->face_count(); ++f) {
        shapes.push_back(target.body->face(f));
      }
    } else {
      for (const int f : detail::resolve_faces(*target.body, target.faces, "faces to extend up to")) {
        shapes.push_back(target.body->face(f));
      }
    }
    if (shapes.empty()) {
      throw std::invalid_argument("extend: the body to extend up to has no faces");
    }
  } else {
    return TopoDS_Shape();
  }
  return detail::compound_or_single(shapes);
}

// The farthest any point along the picked edges lies from the target.
double target_distance(const Shape& body, const std::map<int, std::vector<int>>& by_face, const ExtendTarget& target,
                       const TopoDS_Shape& shape) {
  double farthest = 0.0;
  for (const auto& entry : by_face) {
    for (const int e : entry.second) {
      const BRepAdaptor_Curve curve(body.edge(e));
      for (int i = 0; i <= 8; ++i) {
        const gp_Pnt p = curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / 8);
        double distance = 0.0;
        if (target.plane) {
          distance = target.plane->Distance(p);
        } else {
          BRepExtrema_DistShapeShape measure(BRepBuilderAPI_MakeVertex(p).Vertex(), shape);
          if (!measure.IsDone()) {
            throw std::runtime_error("extend: the distance to the object to extend up to could not be measured");
          }
          distance = measure.Value();
        }
        farthest = std::max(farthest, distance);
      }
    }
  }
  return farthest;
}

double distance_between(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  BRepExtrema_DistShapeShape measure(a, b);
  return measure.IsDone() ? measure.Value() : std::numeric_limits<double>::max();
}

// Points inside the face: those of a 7 x 7 grid over its parameters that
// lie in it.
std::vector<gp_Pnt> inside_points(const TopoDS_Face& face) {
  double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
  BRepTools::UVBounds(face, u1, u2, v1, v2);
  const BRepAdaptor_Surface surface(face, false);
  std::vector<gp_Pnt> points;
  for (int i = 1; i <= 7; ++i) {
    for (int j = 1; j <= 7; ++j) {
      const gp_Pnt2d uv(u1 + (u2 - u1) * i / 8.0, v1 + (v2 - v1) * j / 8.0);
      const BRepClass_FaceClassifier classifier(face, uv, 1.0e-7);
      if (classifier.State() == TopAbs_IN) {
        points.push_back(surface.Value(uv.X(), uv.Y()));
      }
    }
  }
  return points;
}

// Whether every point of the edge (33 along it) lies within `tolerance` of
// the surface (its untrimmed basis: a curve running on past the face is
// still on it).
bool lies_on(const TopoDS_Edge& edge, occ::handle<Geom_Surface> surface, double tolerance) {
  if (surface.IsNull() || BRep_Tool::Degenerated(edge)) {
    return false;
  }
  for (occ::handle<Geom_RectangularTrimmedSurface> trimmed = occ::down_cast<Geom_RectangularTrimmedSurface>(surface);
       !trimmed.IsNull(); trimmed = occ::down_cast<Geom_RectangularTrimmedSurface>(surface)) {
    surface = trimmed->BasisSurface();
  }
  const BRepAdaptor_Curve curve(edge);
  for (int i = 0; i <= 32; ++i) {
    const gp_Pnt p = curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / 32);
    GeomAPI_ProjectPointOnSurf foot(p, surface);
    if (foot.NbPoints() == 0 || foot.LowerDistance() > tolerance) {
      return false;
    }
  }
  return true;
}

// How the target bounds the continuation of `face`, `extended` (the face
// extended past its picked edges); when it reaches it, `result` the piece of
// `extended` on the face's side.
Bound bounded_face(const TopoDS_Face& face, const TopoDS_Face& extended, const ExtendTarget& target,
                   const TopoDS_Shape& shape, TopoDS_Face& result) {
  constexpr double kOn = 1.0e-5;
  NCollection_List<TopoDS_Shape> tools;
  if (target.plane) {
    // The plane as a face reaching well past the extended face.
    Bnd_Box box;
    BRepBndLib::Add(extended, box);
    const gp_Pnt low = box.CornerMin();
    const gp_Pnt high = box.CornerMax();
    const double size = 2.0 * low.Distance(high) + 1.0;
    double u = 0.0;
    double v = 0.0;
    ElSLib::Parameters(*target.plane, gp_Pnt((low.XYZ() + high.XYZ()) / 2.0), u, v);
    tools.Append(BRepBuilderAPI_MakeFace(*target.plane, u - size, u + size, v - size, v + size).Face());
  } else if (!target.curves.empty()) {
    // The curves as they fall onto the extended face along its normals,
    // within its boundary. A curve that lies on the face's surface already
    // (mitcad#3735) is its own fall onto it and goes to the splitter as it
    // is, which cuts the face with its parts within it: the projection
    // follows a curve within the face's parameters only from where it
    // finds it and does not carry it across a periodic surface's seam, so
    // that a closed circle or ellipse on a cylinder that ran across the
    // seam lost its part on the face past it, the cut then not reaching
    // across.
    const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(extended);
    BRepOffsetAPI_NormalProjection projection(extended);
    projection.SetLimit(true);
    bool projecting = false;
    for (TopExp_Explorer e(shape, TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
      if (lies_on(edge, surface, BRep_Tool::Tolerance(edge) + BRep_Tool::Tolerance(extended))) {
        tools.Append(edge);
      } else {
        projection.Add(edge);
        projecting = true;
      }
    }
    if (projecting) {
      try {
        projection.Build();
      } catch (const Standard_Failure&) {
        return Bound::Unmet;
      }
      if (!projection.IsDone()) {
        return Bound::Unmet;
      }
      for (TopExp_Explorer e(projection.Projection(), TopAbs_EDGE); e.More(); e.Next()) {
        tools.Append(e.Current());
      }
    }
  } else {
    tools.Append(shape);
  }
  if (tools.IsEmpty()) {
    return Bound::Unmet;
  }
  BRepAlgoAPI_Splitter splitter;
  const std::vector<TopoDS_Shape> pieces =
      split_face(extended, tools, splitter, "extend: the continuation could not be cut where it meets the object");
  const std::vector<gp_Pnt> inside = inside_points(face);
  if (inside.empty() || pieces.empty()) {
    throw std::runtime_error("extend: the face's side of the object could not be found");
  }
  // The piece that holds the face: every point inside the face on it, and
  // as large as the face at least.
  const TopoDS_Vertex probe = BRepBuilderAPI_MakeVertex(inside.front()).Vertex();
  const auto holding = std::find_if(pieces.begin(), pieces.end(),
                                    [&](const TopoDS_Shape& piece) { return distance_between(probe, piece) <= kOn; });
  if (holding == pieces.end()) {
    throw std::runtime_error("extend: the face's side of the object could not be found");
  }
  const TopoDS_Shape& source = *holding;
  for (const gp_Pnt& point : inside) {
    if (distance_between(BRepBuilderAPI_MakeVertex(point).Vertex(), source) > kOn) {
      return Bound::Crosses;
    }
  }
  const double area = face_area(face);
  if (face_area(source) < area - 1.0e-6 * std::max(1.0, area)) {
    return Bound::Crosses;
  }
  // The far edges of the extended face (neither end nor middle on the
  // face) must be cut off.
  std::vector<TopoDS_Shape> far;
  for (TopExp_Explorer e(extended, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(edge) || among(far, edge)) {
      continue;
    }
    TopoDS_Vertex a;
    TopoDS_Vertex b;
    TopExp::Vertices(edge, a, b);
    const BRepAdaptor_Curve curve(edge);
    const gp_Pnt middle = curve.Value((curve.FirstParameter() + curve.LastParameter()) / 2.0);
    if (!a.IsNull() && !b.IsNull() && distance_between(a, face) > kSewing && distance_between(b, face) > kSewing &&
        distance_between(BRepBuilderAPI_MakeVertex(middle).Vertex(), face) > kSewing) {
      far.push_back(edge);
    }
  }
  if (has_edge_among(source, images_of(splitter, far))) {
    // Met but not cut across (a target too short, ending inside the
    // continuation), or not met at all.
    std::vector<TopoDS_Shape> list;
    for (const TopoDS_Shape& tool : tools) {
      list.push_back(tool);
    }
    const bool met = distance_between(extended, detail::compound_or_single(list)) <= kOn;
    return met ? Bound::Partly : Bound::Unmet;
  }
  result = TopoDS::Face(source);
  return Bound::Reached;
}

} // namespace

// --- Offset Surface's checks of OCCT's result (mitcad#5408), also
// Thicken's (mitcad#5488, offset_checks.hpp)

namespace detail {

double planar_face_width(const TopoDS_Face& face) {
  const BRepAdaptor_Surface surface(face, false);
  if (surface.GetType() != GeomAbs_Plane) {
    return -1.0;
  }
  const gp_Pln plane = surface.Plane();
  constexpr int kSamples = 16;
  std::vector<gp_Pnt2d> points;
  for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
    const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
    if (BRep_Tool::Degenerated(edge)) {
      continue;
    }
    const BRepAdaptor_Curve curve(edge);
    const double t0 = curve.FirstParameter();
    const double t1 = curve.LastParameter();
    if (Precision::IsInfinite(t0) || Precision::IsInfinite(t1)) {
      return -1.0;
    }
    for (int k = 0; k <= kSamples; ++k) {
      double u = 0.0;
      double v = 0.0;
      ElSLib::Parameters(plane, curve.Value(t0 + (t1 - t0) * k / kSamples), u, v);
      points.emplace_back(u, v);
    }
  }
  // The convex hull (monotone chain), counterclockwise.
  std::sort(points.begin(), points.end(), [](const gp_Pnt2d& a, const gp_Pnt2d& b) {
    return a.X() < b.X() || (a.X() == b.X() && a.Y() < b.Y());
  });
  const auto turn = [](const gp_Pnt2d& o, const gp_Pnt2d& a, const gp_Pnt2d& b) {
    return (a.X() - o.X()) * (b.Y() - o.Y()) - (a.Y() - o.Y()) * (b.X() - o.X());
  };
  std::vector<gp_Pnt2d> hull;
  for (int pass = 0; pass < 2; ++pass) {
    const std::size_t start = hull.size();
    for (const gp_Pnt2d& p : points) {
      while (hull.size() >= start + 2 && turn(hull[hull.size() - 2], hull.back(), p) <= 0.0) {
        hull.pop_back();
      }
      hull.push_back(p);
    }
    if (!hull.empty()) {
      hull.pop_back();
    }
    std::reverse(points.begin(), points.end());
  }
  if (hull.size() < 3) {
    return -1.0;
  }
  // Across each side of the hull its farthest point; the least of those.
  double width = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < hull.size(); ++i) {
    const gp_Pnt2d& a = hull[i];
    const gp_Pnt2d& b = hull[(i + 1) % hull.size()];
    const double length = a.Distance(b);
    if (length < Precision::Confusion()) {
      continue;
    }
    double farthest = 0.0;
    for (const gp_Pnt2d& p : hull) {
      farthest = std::max(farthest, std::abs(turn(a, b, p)) / length);
    }
    width = std::min(width, farthest);
  }
  return std::isfinite(width) ? width : -1.0;
}

std::string offset_length_text(double length) {
  char text[64];
  std::snprintf(text, sizeof text, "%.3g mm", length);
  return text;
}

Bnd_Box exact_box(const TopoDS_Shape& shape) {
  Bnd_Box box;
  BRepBndLib::AddOptimal(shape, box, false, false);
  return box;
}

bool box_inside(const Bnd_Box& inner, const Bnd_Box& outer) {
  if (inner.IsVoid()) {
    return true;
  }
  if (outer.IsVoid()) {
    return false;
  }
  double a[6] = {};
  double b[6] = {};
  inner.Get(a[0], a[1], a[2], a[3], a[4], a[5]);
  outer.Get(b[0], b[1], b[2], b[3], b[4], b[5]);
  return a[0] >= b[0] && a[1] >= b[1] && a[2] >= b[2] && a[3] <= b[3] && a[4] <= b[4] && a[5] <= b[5];
}

} // namespace detail

namespace {

using detail::box_inside;
using detail::exact_box;
using detail::kOffsetReach;
using detail::offset_length_text;
using detail::planar_face_width;

// Refuses an offset that leaves nothing of the picked face `index` of
// `body`: OCCT drops a face the distance closes (a strip between two walls
// the offset brings together) and leaves its neighbours' offsets
// untrimmed. The width is said where it can be measured (a planar face).
[[noreturn]] void refuse_closed_face(const Shape& body, int index, double distance) {
  const std::string face = detail::primary_name(body, index);
  const double width = planar_face_width(body.face(index));
  const std::string wide = width > 0.0 ? offset_length_text(width) + " wide" : std::string();
  const std::string said = std::string("offset surface: the distance closes a face") +
                           (width > 0.0 ? " " + wide : std::string()) + ": nothing of it is left in the offset";
  const std::string why =
      (width > 0.0 ? ": it is " + wide + ", and its neighbours' offsets meet across it" : std::string()) +
      " (it has no image in the offset)";
  std::vector<ErrorPlace> places;
  if (!face.empty()) {
    places.push_back(face_place(face));
  }
  throw std::runtime_error(placed_error(said,
                                        "offset surface: the distance " + offset_length_text(std::abs(distance)) +
                                            " closes " + (face.empty() ? std::string("a face") : "face " + face) +
                                            why,
                                        places));
}

// Refuses OCCT's offset `result` of the picked faces of `body` (their
// images `kept`, picked face and image) when an image reaches past the
// faces' box grown by kOffsetReach |distance| (a face left untrimmed), or
// when the result is not a sound shape.
void require_bounded(const Shape& body, const std::vector<int>& picked,
                     const std::vector<std::pair<int, TopoDS_Shape>>& kept, const TopoDS_Shape& result,
                     double distance, double tolerance) {
  Bnd_Box reach;
  for (const int i : picked) {
    reach.Add(exact_box(body.face(i)));
  }
  reach.Enlarge(kOffsetReach * std::abs(distance) + tolerance);
  for (const auto& [i, image] : kept) {
    if (box_inside(exact_box(image), reach)) {
      continue;
    }
    const std::string face = detail::primary_name(body, i);
    std::vector<ErrorPlace> places;
    if (!face.empty()) {
      places.push_back(face_place(face));
    }
    const std::string said = "offset surface: the offset of a face is left untrimmed, far larger than the "
                             "face: the offsets of its neighbours do not meet it at this distance";
    throw std::runtime_error(placed_error(
        said, "offset surface: the offset of face " + (face.empty() ? std::string("of the body") : face) +
                  " by " + offset_length_text(std::abs(distance)) +
                  " is left untrimmed, far past the picked faces' box",
        places));
  }
  if (!box_inside(exact_box(result), reach)) {
    const std::string said = "offset surface: the offset is left untrimmed, far larger than the faces: their "
                             "offsets do not meet at this distance";
    throw std::runtime_error(placed_error(said, said));
  }
  if (!BRepCheck_Analyzer(result).IsValid()) {
    const std::string said = "offset surface: the offset faces do not make a sound surface at this distance "
                             "(they cross or overlap)";
    throw std::runtime_error(placed_error(said, said + " (the checker finds the result not valid)"));
  }
}

} // namespace

namespace {

// A point inside a face, and whether one could be found.
bool inside_point(const TopoDS_Face& face, const occ::handle<IntTools_Context>& context, gp_Pnt& at) {
  gp_Pnt2d uv;
  return BOPTools_AlgoTools3D::PointInFace(face, at, uv, context) == 0;
}

// Past this many distances a point is no part of an offset: the corner of two faces meeting at 38 degrees lies that far.
constexpr double kFarthest = 3.0;

// How far a point is from the faces offset.
double away_from(const gp_Pnt& at, const TopoDS_Shape& source) {
  const BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(at), source);
  return apart.IsDone() ? apart.Value() : 0.0;
}

// Whether a face keeps the distance everywhere: no point of it nearer to the source than asked (a rounding tighter than
// the distance turns inside out and comes nearer), and it is no thread of no width left where a rounding closed up.
bool face_keeps(const TopoDS_Face& face, const TopoDS_Shape& source, double distance, double slack,
                const occ::handle<IntTools_Context>& context) {
  GProp_GProps area, length;
  BRepGProp::SurfaceProperties(face, area);
  BRepGProp::LinearProperties(face, length);
  if (length.Mass() > 0.0 && 2.0 * area.Mass() / length.Mass() < 0.01) {
    return false;
  }
  const auto wrong = [&](const gp_Pnt& point) {
    const double apart = away_from(point, source);
    return apart < distance - slack || apart > kFarthest * distance + slack;
  };
  gp_Pnt at;
  if (inside_point(face, context, at) && wrong(at)) {
    return false;
  }
  double u0, u1, v0, v1;
  BRepTools::UVBounds(face, u0, u1, v0, v1);
  const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face);
  BRepClass_FaceClassifier within;
  for (int i = 0; i <= 5; ++i) {
    for (int j = 0; j <= 5; ++j) {
      const gp_Pnt2d uv(u0 + (u1 - u0) * (0.005 + 0.198 * i), v0 + (v1 - v0) * (0.005 + 0.198 * j));
      within.Perform(face, uv, 1.0e-7);
      if (within.State() == TopAbs_IN && wrong(surface->Value(uv.X(), uv.Y()))) {
        return false;
      }
    }
  }
  return true;
}

bool keeps_distance(const TopoDS_Shape& offset, const TopoDS_Shape& source, double distance, double slack) {
  const occ::handle<IntTools_Context> context = new IntTools_Context();
  for (TopExp_Explorer f(offset, TopAbs_FACE); f.More(); f.Next()) {
    if (!face_keeps(TopoDS::Face(f.Current()), source, distance, slack, context)) {
      return false;
    }
  }
  return true;
}

// The surface of an offset face carried on past its sides by `length`, to cut with: where one face ends short of the
// other face's side, the cut between them would not go through. Null when it cannot be made.
TopoDS_Face carried_on(const TopoDS_Face& face, double length) {
  try {
    double u0, u1, v0, v1;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const occ::handle<Geom_Surface> trimmed = new Geom_RectangularTrimmedSurface(BRep_Tool::Surface(face), u0, u1, v0, v1);
    GeomConvert_ApproxSurface approximate(trimmed, 1.0e-5, GeomAbs_C1, GeomAbs_C1, 8, 8, 60, 1);
    if (!approximate.HasResult()) {
      return TopoDS_Face();
    }
    occ::handle<Geom_BoundedSurface> surface = approximate.Surface();
    for (const bool in_u : {true, false}) {
      if (in_u ? surface->IsUClosed() : surface->IsVClosed()) {
        continue;
      }
      for (const bool after : {true, false}) {
        GeomLib::ExtendSurfByLength(surface, length, 1, in_u, after);
      }
    }
    return BRepBuilderAPI_MakeFace(surface, 1.0e-6).Face();
  } catch (const Standard_Failure&) {
    return TopoDS_Face();
  }
}

// The offset where faces vanish on the way (the classic offset past a rounding): every face offset by itself, the results cut
// along each other, and of the pieces only those kept that lie the whole distance from the source; then sewn.
ShapePtr trimmed_offset(const std::string& feature, const Shape& body, const std::vector<int>& picked, double distance) {
  BRep_Builder builder;
  TopoDS_Compound source;
  builder.MakeCompound(source);
  const ShapePtr original = detail::working_copy(body);
  for (const int i : picked) {
    builder.Add(source, original->face(i));
  }
  const double far = std::abs(distance);
  const double slack = std::max(5.0e-3, 1.0e-3 * far);
  const double tolerance = 1.0e-3 + 1.0e-3 * far;
  std::vector<std::pair<TopoDS_Shape, std::string>> offsets;
  for (const int i : picked) {
    const std::string name = detail::primary_name(body, i);
    for (const double d : {distance, -distance}) {
      const ShapePtr copy = detail::working_copy(body);
      TopoDS_Shell shell;
      builder.MakeShell(shell);
      builder.Add(shell, copy->face(i));
      bool placed = false;
      try {
        BRepOffset_MakeOffset maker;
        maker.Initialize(shell, d, kTolerance, BRepOffset_Skin, false, false, GeomAbs_Intersection, false);
        detail::interruptible([&](const Message_ProgressRange& range) { maker.MakeOffsetShape(range); });
        if (maker.IsDone()) {
          for (TopExp_Explorer f(maker.Shape(), TopAbs_FACE); f.More(); f.Next()) {
            if (!along_normal(copy->face(i), f.Current(), distance, tolerance)) {
              break;
            }
            offsets.emplace_back(f.Current(), name);
            placed = true;
          }
        }
      } catch (const Standard_Failure&) {
        // a face tighter than the distance has no offset of its own
      }
      if (placed) {
        break;
      }
    }
  }
  if (offsets.empty()) {
    throw std::runtime_error("offset surface: nothing of the surface is left at this distance");
  }
  BOPAlgo_Builder fuse;
  for (const auto& offset : offsets) {
    fuse.AddArgument(offset.first);
  }
  if (offsets.size() > 1) {
    fuse.Perform();
    if (fuse.HasErrors()) {
      throw std::runtime_error("offset surface: the offset faces could not be cut along each other");
    }
  }
  const occ::handle<IntTools_Context> context = new IntTools_Context();
  BRepBuilderAPI_Sewing sewing(std::max(0.01, tolerance), true, true, true, false);
  std::vector<std::pair<TopoDS_Shape, std::string>> kept;
  NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> seen;
  for (const auto& offset : offsets) {
    std::vector<TopoDS_Shape> pieces;
    if (offsets.size() > 1) {
      for (const TopoDS_Shape& piece : fuse.Modified(offset.first)) {
        pieces.push_back(piece);
      }
    }
    if (pieces.empty()) {
      pieces.push_back(offset.first);
    }
    // A piece that comes too near in part was not cut through: it is cut again with the other faces carried on.
    std::vector<TopoDS_Shape> whole;
    for (const TopoDS_Shape& piece : pieces) {
      if (face_keeps(TopoDS::Face(piece), source, far, slack, context)) {
        whole.push_back(piece);
        continue;
      }
      NCollection_List<TopoDS_Shape> objects, tools;
      objects.Append(piece);
      for (const auto& other : offsets) {
        if (!other.first.IsSame(offset.first)) {
          const TopoDS_Face tool = carried_on(TopoDS::Face(other.first), far);
          if (!tool.IsNull()) {
            tools.Append(tool);
          }
        }
      }
      if (tools.IsEmpty()) {
        continue;
      }
      BRepAlgoAPI_Splitter splitter;
      splitter.SetArguments(objects);
      splitter.SetTools(tools);
      detail::build(splitter);
      if (!splitter.IsDone()) {
        continue;
      }
      for (TopExp_Explorer f(splitter.Shape(), TopAbs_FACE); f.More(); f.Next()) {
        if (face_keeps(TopoDS::Face(f.Current()), source, far, slack, context)) {
          whole.push_back(f.Current());
        }
      }
    }
    for (const TopoDS_Shape& face : whole) {
      if (seen.Contains(face)) {
        continue;
      }
      seen.Add(face);
      sewing.Add(face);
      kept.emplace_back(face, offset.second);
    }
  }
  if (kept.empty()) {
    throw std::runtime_error("offset surface: nothing of the surface is left at this distance");
  }
  sewing.Perform();
  const TopoDS_Shape result = sewing.SewedShape();
  // Pieces that do not hang together as the source does are no offset: better to say so than to hand them out.
  const auto pieces_of = [](const TopoDS_Shape& shape) {
    int count = 0;
    for (TopExp_Explorer shell(shape, TopAbs_SHELL); shell.More(); shell.Next()) {
      ++count;
    }
    for (TopExp_Explorer face(shape, TopAbs_FACE, TopAbs_SHELL); face.More(); face.Next()) {
      ++count;
    }
    return count;
  };
  BRepBuilderAPI_Sewing as_given(1.0e-3, true, true, true, false);
  for (TopExp_Explorer f(source, TopAbs_FACE); f.More(); f.Next()) {
    as_given.Add(f.Current());
  }
  as_given.Perform();
  if (pieces_of(result) > pieces_of(as_given.SewedShape())) {
    throw std::runtime_error("offset surface: the faces cannot be brought together at this distance to this side");
  }
  detail::FaceNamer namer(result);
  for (const auto& face : kept) {
    const TopoDS_Shape sewn = sewing.IsModifiedSubShape(face.first) ? sewing.ModifiedSubShape(face.first)
                              : sewing.IsModified(face.first)       ? sewing.Modified(face.first)
                                                                    : face.first;
    if (!face.second.empty() && namer.contains(sewn) && !namer.named(sewn)) {
      namer.add(sewn, face_name(feature, "offset", face.second));
    }
  }
  namer.finish();
  return namer.shape();
}

}  // namespace

ShapePtr offset_surface(const std::string& feature, const Shape& body, const std::vector<std::string>& faces,
                        double distance, bool chain) {
  detail::require_finite("the offset distance", distance);
  detail::require_surfaces(body.occt(), "offset surface");
  return detail::run("offset surface", [&] {
    std::vector<int> picked;
    if (faces.empty()) {
      for (int i = 0; i < body.face_count(); ++i) {
        picked.push_back(i);
      }
    } else {
      picked = detail::resolve_faces(body, faces);
    }
    if (chain) {
      picked = detail::tangent_closure(body, picked);
    }
    if (picked.empty()) {
      throw std::invalid_argument("offset surface: the body has no faces");
    }
    const double tolerance = 1.0e-3 + 1.0e-3 * std::abs(distance);
    for (const double d : {distance, -distance}) {
      // A shell of copies of the faces (OCCT's offset writes into them).
      const ShapePtr copy = detail::working_copy(body);
      BRep_Builder builder;
      TopoDS_Shell shell;
      builder.MakeShell(shell);
      for (const int i : picked) {
        builder.Add(shell, copy->face(i));
      }
      if (distance == 0.0) {
        std::vector<Shape::NamedFace> named;
        for (const int i : picked) {
          const std::string face = detail::primary_name(body, i);
          if (!face.empty()) {
            named.push_back({copy->face(i), {face_name(feature, "offset", face)}});
          }
        }
        return std::make_shared<Shape>(shell, named);
      }
      BRepOffset_MakeOffset maker;
      maker.Initialize(shell, d, kTolerance, BRepOffset_Skin, false, false, GeomAbs_Intersection, false);
      detail::interruptible([&](const Message_ProgressRange& range) { maker.MakeOffsetShape(range); });
      if (!maker.IsDone()) {
        return trimmed_offset(feature, body, picked, distance);   // a face tighter than the distance: it vanishes
      }
      NCollection_List<TopoDS_Shape> arguments;
      arguments.Append(shell);
      const BRepTools_History history(arguments, maker);
      detail::FaceNamer namer(maker.Shape());
      bool checked = false;
      bool right_side = true;
      // The first picked face with no image in the result (mitcad#5408),
      // and each face's images.
      int closed = -1;
      std::vector<std::pair<int, TopoDS_Shape>> kept;
      for (const int i : picked) {
        const std::string face = detail::primary_name(body, i);
        std::vector<TopoDS_Shape> images = faces_from(history.Generated(copy->face(i)));
        for (const TopoDS_Shape& image : faces_from(history.Modified(copy->face(i)))) {
          images.push_back(image);
        }
        bool imaged = false;
        for (const TopoDS_Shape& image : images) {
          if (!namer.contains(image)) {
            continue;
          }
          imaged = true;
          kept.emplace_back(i, image);
          if (!checked) {
            checked = true;
            right_side = along_normal(copy->face(i), image, distance, tolerance);
          }
          if (!face.empty() && !namer.named(image)) {
            namer.add(image, face_name(feature, "offset", face));
          }
        }
        if (!imaged && closed < 0) {
          closed = i;
        }
      }
      if (right_side) {
        TopoDS_Compound source;
        builder.MakeCompound(source);
        const ShapePtr original = detail::working_copy(body);
        for (const int i : picked) {
          builder.Add(source, original->face(i));
        }
        if (!keeps_distance(maker.Shape(), source, std::abs(distance), std::max(5.0e-3, 1.0e-3 * std::abs(distance)))) {
          return trimmed_offset(feature, body, picked, distance);
        }
        // Every picked face has its offset, each trimmed by its
        // neighbours' offsets, and the result is sound (mitcad#5408): a
        // distance that closes a face is refused, not returned as the
        // neighbours' untrimmed planes.
        if (closed >= 0) {
          refuse_closed_face(body, closed, distance);
        }
        require_bounded(body, picked, kept, maker.Shape(), distance, tolerance);
        namer.finish();
        return namer.shape();
      }
    }
    throw std::runtime_error("offset surface: the faces could not be offset to the side asked for");
  });
}

ShapePtr ruled_surface(const Shape& body, const RuledSpec& spec) {
  detail::require_positive("the ruled surface's distance", spec.distance);
  detail::require_finite("the ruled surface's angle", spec.angle);
  if (spec.mode == RuledMode::Direction && !spec.direction) {
    throw std::invalid_argument("ruled surface: the direction mode needs a direction");
  }
  detail::require_surfaces(body.occt(), "ruled surface");
  return detail::run("ruled surface", [&] {
    // The strips are built on a copy: BRepFill gives the edges they use
    // curves on the strips.
    const ShapePtr copy = detail::working_copy(body);
    const std::vector<std::vector<std::pair<int, TopoDS_Vertex>>> chains =
        chained(*copy, picked_edges(*copy, spec.edges, spec.openings));
    const detail::EdgeFaces edge_faces(*copy);
    int beside = -1;
    if (!spec.face.empty()) {
      const std::vector<int> found = detail::resolve_faces(*copy, {spec.face}, "face");
      beside = found.front();
    }
    std::vector<std::pair<TopoDS_Shape, std::string>> named;
    // Each chain of its own: its strips and corners.
    for (const std::vector<std::pair<int, TopoDS_Vertex>>& order : chains) {
      std::vector<ChainEdge> chain;
      for (const auto& link : order) {
        const int e = link.first;
        std::vector<int> faces = edge_faces.at(e);
        faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
        ChainEdge entry{e, -1};
        if (beside >= 0 && std::find(faces.begin(), faces.end(), beside) != faces.end()) {
          entry.face = beside;
        } else if (faces.size() == 1) {
          entry.face = faces.front();
        } else {
          const std::string why = " lies between two faces; give the face beside the chain";
          throw std::invalid_argument(edge_error(copy->edge_name(e), "ruled surface: an edge" + why,
                                                 "ruled surface: edge " + copy->edge_name(e) + why));
        }
        chain.push_back(entry);
      }
      // Each edge's directions at its two ends (curve parameters first and
      // last), then mitred where neighbours meet at a sharp corner.
      struct Ends {
        gp_Vec first;
        gp_Vec last;
      };
      std::vector<Ends> ends;
      for (const ChainEdge& c : chain) {
        const TopoDS_Edge& edge = copy->edge(c.edge);
        const TopoDS_Face& face = copy->face(c.face);
        const BRepAdaptor_Curve curve(edge);
        ends.push_back({gp_Vec(strip_direction(spec, edge, face, curve.FirstParameter())),
                        gp_Vec(strip_direction(spec, edge, face, curve.LastParameter()))});
      }
      // The end of edge i at vertex v: its first parameter's or its last's.
      const auto at_vertex = [&](int i, const TopoDS_Vertex& v, bool leaving) -> gp_Vec& {
        TopoDS_Vertex a;
        TopoDS_Vertex b;
        TopExp::Vertices(TopoDS::Edge(copy->edge(chain[static_cast<std::size_t>(i)].edge).Oriented(TopAbs_FORWARD)),
                         a, b);
        Ends& e = ends[static_cast<std::size_t>(i)];
        if (a.IsSame(b)) {
          return leaving ? e.first : e.last; // a closed edge
        }
        return a.IsSame(v) ? e.first : e.last;
      };
      const int count = static_cast<int>(chain.size());
      // A closed chain ends where it starts.
      TopoDS_Vertex a0;
      TopoDS_Vertex b0;
      TopExp::Vertices(copy->edge(chain.front().edge), a0, b0);
      const TopoDS_Vertex& last_end = order.back().second;
      const TopoDS_Vertex start = a0.IsSame(order.front().second) ? b0 : a0;
      const bool closed = count > 1 && last_end.IsSame(start);
      for (int i = 0; i + 1 < count || (closed && i < count); ++i) {
        const int j = (i + 1) % count;
        // The vertex edge i ends at and edge j starts from.
        const TopoDS_Vertex& v = order[static_cast<std::size_t>(i)].second;
        gp_Vec& d1 = at_vertex(i, v, false);
        gp_Vec& d2 = at_vertex(j, v, true);
        const double cosine = std::clamp(gp_Dir(d1).Dot(gp_Dir(d2)), -1.0, 1.0);
        if (cosine > 1.0 - 1.0e-9) {
          continue;
        }
        if (cosine < -1.0 + 1.0e-6) {
          throw std::invalid_argument("ruled surface: the strips turn back on each other at a corner");
        }
        if (spec.corners == RuledCorners::Mitre) {
          const gp_Vec mitre = (d1 + d2) / (1.0 + cosine);
          d1 = mitre;
          d2 = mitre;
        } else {
          // A sector turned about the corner from one strip's end to the
          // other's.
          const gp_Pnt corner = BRep_Tool::Pnt(v);
          const gp_Vec axis = d1.Crossed(d2);
          const TopoDS_Edge radius =
              BRepBuilderAPI_MakeEdge(corner, corner.Translated(gp_Dir(d1).XYZ() * spec.distance)).Edge();
          BRepPrimAPI_MakeRevol sector(radius, gp_Ax1(corner, gp_Dir(axis)), std::acos(cosine));
          if (!sector.IsDone()) {
            throw std::runtime_error("ruled surface: a round corner could not be built");
          }
          for (TopExp_Explorer f(sector.Shape(), TopAbs_FACE); f.More(); f.Next()) {
            const std::string vertex = copy->vertex_name(copy->vertex_index(v));
            named.emplace_back(f.Current(), face_name(spec.feature, "corner", vertex));
          }
        }
      }
      for (int i = 0; i < count; ++i) {
        const ChainEdge& c = chain[static_cast<std::size_t>(i)];
        const Ends& e = ends[static_cast<std::size_t>(i)];
        const TopoDS_Face strip = strip_face(spec, copy->edge(c.edge), copy->face(c.face), e.first, e.last);
        // A free edge has no name: the strip is named after its face.
        const std::string& edge = copy->edge_name(c.edge);
        named.emplace_back(strip, face_name(spec.feature, "ruled",
                                            edge.empty() ? detail::primary_name(*copy, c.face) : edge));
      }
    }
    // One shape of the faces with their names, sewn.
    std::vector<TopoDS_Shape> parts;
    std::vector<Shape::NamedFace> faces;
    for (const auto& [face, name] : named) {
      parts.push_back(face);
      faces.push_back({face, {name}});
    }
    const Shape pieces(detail::compound_or_single(parts), faces);
    ShapePtr sewn = stitch({&pieces}, kSewing);
    return sewn;
  });
}

ShapePtr extend_surface(const Shape& body, const std::vector<std::string>& edges,
                        const std::vector<OpeningEdges>& openings, double distance, ExtendMode mode) {
  detail::require_finite("the extension", distance);
  if (distance == 0.0) {
    throw std::invalid_argument("the extension must not be zero");
  }
  detail::require_surfaces(body.occt(), "extend");
  if (TopExp_Explorer(body.occt(), TopAbs_SOLID).More()) {
    throw std::invalid_argument("extend: the body is a solid; only surface bodies are extended");
  }
  return detail::run("extend", [&] {
    const std::map<int, std::vector<int>> by_face = picked_by_face(body, edges, openings);
    std::vector<TopoDS_Shape> parts;
    if (distance > 0.0) {
      parts = extended_faces(body, by_face, distance, mode);
    } else {
      // A setback (mitcad#3666): the strips taken off.
      for (int f = 0; f < body.face_count(); ++f) {
        const auto picked = by_face.find(f);
        if (picked == by_face.end()) {
          parts.push_back(body.face(f));
          continue;
        }
        std::vector<TopoDS_Edge> list;
        for (const int e : picked->second) {
          list.push_back(body.edge(e));
        }
        parts.push_back(setback_face(body.face(f), list, -distance));
      }
    }
    return sewn_faces(body, parts, changed_parts(parts, by_face));
  });
}

// Extend up to an object (mitcad#3666).
ShapePtr extend_surface_to(const Shape& body, const std::vector<std::string>& edges,
                           const std::vector<OpeningEdges>& openings, const ExtendTarget& target,
                           ExtendMode mode) {
  detail::require_surfaces(body.occt(), "extend");
  if (TopExp_Explorer(body.occt(), TopAbs_SOLID).More()) {
    throw std::invalid_argument("extend: the body is a solid; only surface bodies are extended");
  }
  return detail::run("extend", [&] {
    const std::map<int, std::vector<int>> by_face = picked_by_face(body, edges, openings);
    const TopoDS_Shape shape = target_shape(target);
    double reach = 1.25 * target_distance(body, by_face, target, shape) + 1.0;
    Bound worst = Bound::Unmet;
    for (int attempt = 0; attempt < 4; ++attempt, reach *= 2.0) {
      std::vector<TopoDS_Shape> parts;
      try {
        parts = extended_faces(body, by_face, reach, mode);
      } catch (const Cancelled&) {
        throw;
      } catch (...) {
        // A longer continuation than the surface allows (one that would
        // run round onto itself): the last attempt's finding stands.
        if (attempt == 0) {
          throw;
        }
        break;
      }
      Bound how = Bound::Reached;
      for (const auto& entry : by_face) {
        const std::size_t f = static_cast<std::size_t>(entry.first);
        TopoDS_Face piece;
        const Bound bound = bounded_face(body.face(entry.first), TopoDS::Face(parts[f]), target, shape, piece);
        if (bound == Bound::Crosses) {
          throw std::invalid_argument("extend: the object to extend up to crosses the surface itself, not only its "
                                      "continuation past the edges");
        }
        if (bound == Bound::Reached) {
          parts[f] = piece;
        } else if (how != Bound::Partly) {
          how = bound;
        }
      }
      if (how == Bound::Reached) {
        return sewn_faces(body, parts, changed_parts(parts, by_face));
      }
      worst = how;
    }
    if (worst == Bound::Partly) {
      throw std::invalid_argument("extend: the object to extend up to does not reach across the whole continuation "
                                  "of the edges: the surface would run on past it beside it");
    }
    throw std::invalid_argument("extend: the object to extend up to does not meet the continuation of the surface "
                                "past the edges");
  });
}

ShapePtr extrapolate_surface(const std::string& feature, const Shape& body, const std::string& edge, const gp_Pnt& near,
                             double distance, bool curvature, bool assemble) {
  detail::require_positive("the length", distance);
  detail::require_surfaces(body.occt(), "extrapolate");
  return detail::run("extrapolate", [&] {
    const detail::EdgeFaces edge_faces(body);
    int picked = -1;
    if (!edge.empty()) {
      const std::vector<int> found = body.find_edges(edge);
      if (!found.empty()) {
        picked = found.front();
      }
    }
    if (picked < 0) {
      double best = std::numeric_limits<double>::max();
      const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(near);
      for (int i = 0; i < body.edge_count(); ++i) {
        if (BRep_Tool::Degenerated(body.edge(i))) {
          continue;
        }
        BRepExtrema_DistShapeShape apart(at, body.edge(i));
        if (apart.IsDone() && apart.Value() < best) {
          best = apart.Value();
          picked = i;
        }
      }
    }
    if (picked < 0) {
      throw std::invalid_argument("extrapolate: the boundary is not there any more");
    }
    const std::vector<int> faces = edge_faces.at(picked);
    if (faces.size() != 1 || BRep_Tool::IsClosed(body.edge(picked), body.face(faces.front()))) {
      throw std::invalid_argument("extrapolate: the boundary must be an edge on the surface's open side");
    }
    const TopoDS_Face face = body.face(faces.front());
    TopoDS_Shape whole;  // the face made longer (curvature continuity)
    TopoDS_Shape strip;  // what was added
    if (!curvature) {
      strip = tangent_strip(face, body.edge(picked), distance);
    } else if (planar(face) && !untrimmed(face)) {
      whole = extended_planar_face(face, {body.edge(picked)}, distance);
      strip = BRepAlgoAPI_Cut(whole, face).Shape();
    } else {
      const int side = side_of(body.edge(picked), face);
      if (side < 0) {
        throw std::invalid_argument(
            "extrapolate: curvature continuity is not made yet for an edge that cuts across its surface; use Tangent");
      }
      TopLoc_Location location;
      const occ::handle<Geom_Surface> support = BRep_Tool::Surface(face, location);
      const bool spline = support->IsKind(STANDARD_TYPE(Geom_BSplineSurface)) || support->IsKind(STANDARD_TYPE(Geom_BezierSurface));
      TopoDS_Face longer;
      if (spline) {
        longer = curvature_longer(face, side, distance, body.edge(picked));
      } else if (support->IsKind(STANDARD_TYPE(Geom_SphericalSurface)) && (side == UMin || side == UMax) && untrimmed(face)) {
        longer = sphere_longer(face, side, distance);
      } else {
        // an analytic surface goes on as itself
        std::array<bool, 4> sides{false, false, false, false};
        sides[static_cast<std::size_t>(side)] = true;
        longer = extended_face(face, sides, distance, ExtendMode::Natural);
      }
      whole = longer;
      if (!assemble) {
        strip = BRepAlgoAPI_Cut(longer, face).Shape();
      }
    }
    std::vector<TopoDS_Shape> parts;
    if (!assemble) {
      parts.push_back(strip);
    } else {
      for (int f = 0; f < body.face_count(); ++f) {
        parts.push_back(curvature && f == faces.front() ? whole : TopoDS_Shape(body.face(f)));
      }
      if (!curvature) {
        parts.push_back(strip);
      }
    }
    BRepBuilderAPI_Sewing sewing(1.0e-5);
    for (const TopoDS_Shape& part : parts) {
      for (TopExp_Explorer f(part, TopAbs_FACE); f.More(); f.Next()) {
        sewing.Add(f.Current());
      }
    }
    sewing.Perform();
    const TopoDS_Shape result = sewing.SewedShape();
    // never a continuation that folds over or runs into the surface
    bool wrong = false;
    for (TopExp_Explorer f(strip.IsNull() ? whole : strip, TopAbs_FACE); f.More(); f.Next()) {
      wrong = wrong || folds_over(TopoDS::Face(f.Current()));
    }
    if (!wrong) {
      BRep_Builder builder;
      TopoDS_Compound together;
      builder.MakeCompound(together);
      builder.Add(together, result);
      if (!assemble) {
        // the strip alone must not cut the surface it continues either
        for (int f = 0; f < body.face_count(); ++f) {
          sewing.Add(body.face(f));
        }
        sewing.Perform();
        together = TopoDS_Compound();
        builder.MakeCompound(together);
        builder.Add(together, sewing.SewedShape());
      }
      wrong = crosses_itself(together);
    }
    if (wrong) {
      throw std::invalid_argument("extrapolate: the continuation would run into itself or the surface; make the length shorter");
    }
    detail::FaceNamer namer(result);
    for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
      if (namer.contains(f.Current())) {
        namer.add(f.Current(), face_name(feature, "extrapolate", std::string()));
      }
    }
    namer.finish();
    return namer.shape();
  });
}

std::vector<int> detail::sheet_edges(const Shape& body, const std::vector<std::string>& names,
                                     const std::vector<OpeningEdges>& openings) {
  return picked_edges(body, names, openings);
}

gp_Dir detail::across_edge(const TopoDS_Edge& edge, const TopoDS_Face& face, double t) {
  RuledSpec tangent;
  tangent.mode = RuledMode::Tangent;
  return strip_direction(tangent, edge, face, t);
}

// Curves of free edges (mitcad#2395).
std::vector<FreeEdgeCurve> opening_curves(const Shape& body, const OpeningEdges& opening) {
  return detail::run("free edge curves", [&] {
    std::vector<FreeEdgeCurve> curves;
    const detail::EdgeFaces edge_faces(body);
    for (const int e : opening_edges(body, {opening})) {
      FreeEdgeCurve free;
      free.curve = edge_curve(body.edge(e));
      const std::vector<int> faces = edge_faces.at(e);
      if (!faces.empty()) {
        free.face = detail::primary_name(body, faces.front());
      }
      curves.push_back(std::move(free));
    }
    return curves;
  });
}

} // namespace mitcad::geometry
