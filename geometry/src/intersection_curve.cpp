// SPDX-License-Identifier: MIT
#include "mitcad/geometry/intersection_curve.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Lin.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gp_Vec2d.hxx>

#include "mitcad/geometry/user_error.hpp"
#include "spine.hpp"
#include "util.hpp"

namespace mitcad::geometry {
namespace {

constexpr double kTwoPi = 6.28318530717958647692;

// The chain's wire swept along `direction` from `reach` before it to
// `reach` beyond it: a shell whose faces meet along the lines the chain's
// joints sweep.
TopoDS_Shape swept(const TopoDS_Wire& wire, const gp_Dir& direction, double reach) {
  gp_Trsf back;
  back.SetTranslation(gp_Vec(direction) * -reach);
  const TopoDS_Shape start = wire.Moved(TopLoc_Location(back));
  BRepPrimAPI_MakePrism prism(start, gp_Vec(direction) * (2.0 * reach), true);
  if (!prism.IsDone()) {
    throw std::runtime_error("a chain of curves could not be swept along its sketch's normal");
  }
  return prism.Shape();
}

} // namespace

std::vector<ModelCurve> intersection_curves(const Path& first, const gp_Dir& first_direction, const Path& second,
                                            const gp_Dir& second_direction) {
  return detail::run("intersection curve", [&] {
    if (first_direction.IsParallel(second_direction, 1e-9)) {
      throw std::invalid_argument("the sketches' normals are parallel: the swept curves do not cross in a curve");
    }
    const TopoDS_Wire a = detail::path_wire(first);
    const TopoDS_Wire b = detail::path_wire(second);
    // Far enough that each surface passes through the other chain: beyond
    // the box of both.
    Bnd_Box box;
    BRepBndLib::Add(a, box);
    BRepBndLib::Add(b, box);
    if (box.IsVoid()) {
      throw std::invalid_argument("an intersection curve needs curves of both sketches");
    }
    const double reach = box.CornerMin().Distance(box.CornerMax()) + 1.0;
    BRepAlgoAPI_Section section(swept(a, first_direction, reach), swept(b, second_direction, reach), false);
    section.Approximation(true);
    section.ComputePCurveOn1(false);
    section.ComputePCurveOn2(false);
    section.Build();
    if (!section.IsDone() || section.HasErrors()) {
      throw std::runtime_error("the swept curves' surfaces could not be intersected");
    }
    std::vector<ModelCurve> out;
    for (TopExp_Explorer it(section.Shape(), TopAbs_EDGE); it.More(); it.Next()) {
      const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
      if (BRep_Tool::Degenerated(edge)) {
        continue;
      }
      BRepAdaptor_Curve curve(edge);
      if (GCPnts_AbscissaPoint::Length(curve) <= 1e-7) {
        continue;
      }
      out.push_back(edge_curve(edge));
    }
    return out;
  });
}

namespace {

// A helix with no rise (CADCAT's Spiral): the radius moves by `growth` in a
// turn, in the plane square to the direction. Interpolated through 64 points
// a turn with the true end tangents, within 1e-4 mm at a radius of 100.
std::vector<ModelCurve> flat_spiral(const HelixCurve& helix) {
  detail::require_positive("spiral revolutions", helix.revolutions);
  detail::require_finite("spiral growth", helix.growth);
  detail::require_finite("spiral radius", helix.radius);
  return detail::run("spiral", [&] {
    const gp_Ax3 axes(helix.origin, helix.direction, helix.x_axis);
    const gp_Vec x(axes.XDirection());
    gp_Vec y(axes.YDirection());
    if (helix.left_handed) {
      y.Reverse();
    }
    const double total = kTwoPi * helix.revolutions;
    const double step = helix.growth / kTwoPi;
    const int count = std::max(16, static_cast<int>(std::ceil(helix.revolutions * 64.0)));
    occ::handle<NCollection_HArray1<gp_Pnt>> points = new NCollection_HArray1<gp_Pnt>(1, count + 1);
    occ::handle<NCollection_HArray1<double>> parameters = new NCollection_HArray1<double>(1, count + 1);
    for (int i = 0; i <= count; ++i) {
      const double angle = total * i / count;
      const double r = helix.radius + step * angle;
      points->SetValue(i + 1, helix.origin.Translated(x * (r * std::cos(angle)) + y * (r * std::sin(angle))));
      parameters->SetValue(i + 1, angle);
    }
    const auto tangent = [&](double angle) {
      const double r = helix.radius + step * angle;
      return x * (step * std::cos(angle) - r * std::sin(angle)) + y * (step * std::sin(angle) + r * std::cos(angle));
    };
    GeomAPI_Interpolate make(points, parameters, false, 1.0e-9);
    make.Load(tangent(0.0), tangent(total), false);
    make.Perform();
    if (!make.IsDone()) {
      throw std::runtime_error("the spiral could not be built");
    }
    return std::vector<ModelCurve>{edge_curve(BRepBuilderAPI_MakeEdge(make.Curve()).Edge())};
  });
}

} // namespace

std::vector<ModelCurve> helix_curve(const HelixCurve& helix) {
  if (helix.pitch == 0.0) {
    return flat_spiral(helix);
  }
  detail::require_positive("helix radius", helix.radius);
  detail::require_positive("helix pitch", helix.pitch);
  detail::require_positive("helix revolutions", helix.revolutions);
  detail::require_finite("helix growth", helix.growth);
  // (A narrowing helix goes on through the apex to the cone's other half: an hourglass.)
  return detail::run("helix curve", [&] {
    // The helix is a line on the surface its turns lie on: on a cylinder
    // a turn rises a pitch; on the cone whose half angle has the growth
    // per pitch as its tangent a turn runs pitch / cos(angle) along it.
    gp_Ax3 axes(helix.origin, helix.direction, helix.x_axis);
    if (helix.left_handed) {
      axes.YReverse();
    }
    occ::handle<Geom_Surface> surface;
    double along = helix.pitch;
    if (helix.growth == 0.0) {
      surface = new Geom_CylindricalSurface(axes, helix.radius);
    } else {
      const double angle = std::atan2(helix.growth, helix.pitch);
      surface = new Geom_ConicalSurface(axes, angle, helix.radius);
      along = helix.pitch / std::cos(angle);
    }
    const gp_Vec2d step(kTwoPi, along);
    const occ::handle<Geom2d_Line> line = new Geom2d_Line(gp_Pnt2d(0.0, 0.0), gp_Dir2d(step));
    BRepBuilderAPI_MakeEdge make(line, surface, 0.0, helix.revolutions * step.Magnitude());
    if (!make.IsDone()) {
      throw std::runtime_error("the helix could not be built");
    }
    TopoDS_Edge edge = make.Edge();
    const int samples = std::max(32, static_cast<int>(std::ceil(helix.revolutions * 32.0)));
    BRepLib::BuildCurves3d(edge, 1.0e-7, GeomAbs_C1, 14, samples);
    return std::vector<ModelCurve>{edge_curve(edge)};
  });
}

namespace {

// The shapes of one side of a section as one compound: whole shapes, or
// the faces their names find.
TopoDS_Compound section_side(const std::vector<SectionPart>& side, const char* which) {
  if (side.empty()) {
    throw std::invalid_argument(std::string("the ") + which + " side of the section has no faces or bodies");
  }
  BRep_Builder builder;
  TopoDS_Compound all;
  builder.MakeCompound(all);
  for (const SectionPart& part : side) {
    if (!part.shape) {
      throw std::invalid_argument(std::string("a body of the ") + which + " side has no shape");
    }
    if (part.faces.empty()) {
      builder.Add(all, part.shape->occt());
      continue;
    }
    for (const std::string& name : part.faces) {
      const std::vector<int> found = part.shape->find_faces(name);
      if (found.empty()) {
        throw std::invalid_argument(placed_error(std::string("a face of the ") + which + " side is not on its body",
                                                 std::string("face ") + name + " of the " + which +
                                                     " side is not on its body"));
      }
      for (const int f : found) {
        builder.Add(all, part.shape->face(f));
      }
    }
  }
  return all;
}

} // namespace

std::vector<ModelCurve> shape_section(const std::vector<SectionPart>& first, const std::vector<SectionPart>& second) {
  return detail::run("intersection curve", [&] {
    const TopoDS_Compound a = section_side(first, "first");
    const TopoDS_Compound b = section_side(second, "second");
    BRepAlgoAPI_Section section(a, b, false);
    section.Approximation(true);
    section.ComputePCurveOn1(false);
    section.ComputePCurveOn2(false);
    section.Build();
    if (!section.IsDone() || section.HasErrors()) {
      throw std::runtime_error("the faces or bodies could not be intersected");
    }
    std::vector<ModelCurve> out;
    for (TopExp_Explorer it(section.Shape(), TopAbs_EDGE); it.More(); it.Next()) {
      const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
      if (BRep_Tool::Degenerated(edge)) {
        continue;
      }
      BRepAdaptor_Curve curve(edge);
      if (GCPnts_AbscissaPoint::Length(curve) <= 1e-7) {
        continue;
      }
      out.push_back(edge_curve(edge));
    }
    return out;
  });
}

namespace {

// One edge of a section walked from the axis outwards: from `from` to `to` of
// its parameter, `before` mm along the walk.
struct ProfilePiece {
  TopoDS_Edge edge;
  double from = 0.0;
  double to = 0.0;
  double before = 0.0;
  double length = 0.0;
};

// Where the surface runs from the pole in the half plane through the axis
// along `out`: the section's edges chained end to end.
std::vector<ProfilePiece> half_profile(const TopoDS_Compound& surface, const gp_Pnt& pole, const gp_Vec& axis,
                                       const gp_Vec& out, double reach) {
  const gp_Pnt low = pole.Translated(axis * -reach);
  const gp_Pnt high = pole.Translated(axis * reach);
  BRepBuilderAPI_MakePolygon outline(low, high, high.Translated(out * reach), low.Translated(out * reach), true);
  const TopoDS_Face half = BRepBuilderAPI_MakeFace(outline.Wire(), true).Face();
  BRepAlgoAPI_Section section(surface, half, false);
  section.Approximation(true);
  section.ComputePCurveOn1(false);
  section.ComputePCurveOn2(false);
  section.Build();
  if (!section.IsDone() || section.HasErrors()) {
    throw std::runtime_error("the surface could not be cut through the spiral's axis");
  }
  std::vector<TopoDS_Edge> edges;
  for (TopExp_Explorer it(section.Shape(), TopAbs_EDGE); it.More(); it.Next()) {
    const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
    if (!BRep_Tool::Degenerated(edge)) {
      edges.push_back(edge);
    }
  }
  std::vector<ProfilePiece> chain;
  std::vector<bool> used(edges.size(), false);
  gp_Pnt at = pole;
  double walked = 0.0;
  for (;;) {
    int best = -1;
    bool reversed = false;
    double gap = 1.0e-3;
    for (std::size_t i = 0; i < edges.size(); ++i) {
      if (used[i]) {
        continue;
      }
      const BRepAdaptor_Curve curve(edges[i]);
      const double first = curve.Value(curve.FirstParameter()).Distance(at);
      const double last = curve.Value(curve.LastParameter()).Distance(at);
      if (std::min(first, last) < gap) {
        gap = std::min(first, last);
        best = static_cast<int>(i);
        reversed = last < first;
      }
    }
    if (best < 0) {
      return chain;
    }
    used[best] = true;
    const BRepAdaptor_Curve curve(edges[best]);
    ProfilePiece piece;
    piece.edge = edges[best];
    piece.from = reversed ? curve.LastParameter() : curve.FirstParameter();
    piece.to = reversed ? curve.FirstParameter() : curve.LastParameter();
    piece.before = walked;
    piece.length = GCPnts_AbscissaPoint::Length(curve, 1.0e-9);
    walked += piece.length;
    at = curve.Value(piece.to);
    chain.push_back(piece);
  }
}

// The point `along` mm out on a half profile.
gp_Pnt on_profile(const std::vector<ProfilePiece>& chain, const gp_Pnt& pole, double along) {
  if (along <= 1.0e-9) {
    return pole;
  }
  for (const ProfilePiece& piece : chain) {
    if (along <= piece.before + piece.length + 1.0e-6) {
      const BRepAdaptor_Curve curve(piece.edge);
      const double rest = std::min(along - piece.before, piece.length);
      const double sign = piece.to >= piece.from ? 1.0 : -1.0;
      GCPnts_AbscissaPoint find(1.0e-9, curve, sign * rest, piece.from);
      if (!find.IsDone()) {
        throw std::runtime_error("a length along the surface could not be measured");
      }
      return curve.Value(find.Parameter());
    }
  }
  const double reached = chain.empty() ? 0.0 : chain.back().before + chain.back().length;
  throw std::runtime_error(placed_error("the spiral runs off the surface: make it smaller",
                                        "the spiral needs " + std::to_string(along) + " mm along the surface, it has " +
                                            std::to_string(reached)));
}

} // namespace

std::vector<ModelCurve> spiral_on_surface(const HelixCurve& spiral, const std::vector<SectionPart>& surface) {
  detail::require_positive("spiral revolutions", spiral.revolutions);
  detail::require_finite("spiral growth", spiral.growth);
  detail::require_finite("spiral radius", spiral.radius);
  return detail::run("spiral on a surface", [&] {
    const TopoDS_Compound faces = section_side(surface, "surface");
    // The pole: where the axis meets the surface, nearest to the centre.
    IntCurvesFace_ShapeIntersector hit;
    hit.Load(faces, 1.0e-7);
    hit.Perform(gp_Lin(spiral.origin, spiral.direction), -1.0e9, 1.0e9);
    if (!hit.IsDone() || hit.NbPnt() == 0) {
      throw std::runtime_error("the spiral's axis (the support's normal through the centre) misses the surface");
    }
    int nearest = 1;
    for (int i = 2; i <= hit.NbPnt(); ++i) {
      // (Two as near, a ball about the centre: the one on the side the normal points to.)
      const double closer = std::abs(hit.WParameter(nearest)) - std::abs(hit.WParameter(i));
      if (closer > 1.0e-6 || (closer > -1.0e-6 && hit.WParameter(i) > hit.WParameter(nearest))) {
        nearest = i;
      }
    }
    const gp_Pnt pole = hit.Pnt(nearest);
    Bnd_Box box;
    BRepBndLib::Add(faces, box);
    const double reach = 2.0 * std::sqrt(box.SquareExtent()) + 1.0;

    const gp_Ax3 axes(spiral.origin, spiral.direction, spiral.x_axis);
    const gp_Vec axis(spiral.direction);
    const gp_Vec x(axes.XDirection());
    gp_Vec y(axes.YDirection());
    if (spiral.left_handed) {
      y.Reverse();
    }
    // The same half planes serve every turn.
    constexpr int kPerTurn = 72;
    std::vector<std::vector<ProfilePiece>> profiles(kPerTurn);
    std::vector<bool> made(kPerTurn, false);
    const double turns = spiral.revolutions * kPerTurn;
    const int whole = static_cast<int>(std::floor(turns + 1.0e-9));
    std::vector<double> steps;
    for (int k = 0; k <= whole; ++k) {
      steps.push_back(k);
    }
    if (turns - whole > 1.0e-6) {
      steps.push_back(turns);
    }
    const int count = static_cast<int>(steps.size());
    if (count < 3) {
      throw std::runtime_error("the spiral is too short to be wound on a surface");
    }
    occ::handle<NCollection_HArray1<gp_Pnt>> points = new NCollection_HArray1<gp_Pnt>(1, count);
    occ::handle<NCollection_HArray1<double>> parameters = new NCollection_HArray1<double>(1, count);
    for (int i = 0; i < count; ++i) {
      const double step = steps[i];
      const double angle = kTwoPi * step / kPerTurn;
      const double along = std::max(0.0, spiral.radius + spiral.growth * step / kPerTurn);
      const gp_Vec out = x * std::cos(angle) + y * std::sin(angle);
      const bool shared = std::abs(step - std::round(step)) < 1.0e-9;
      std::vector<ProfilePiece> own;
      const std::vector<ProfilePiece>* profile = &own;
      if (shared) {
        const int index = static_cast<int>(std::llround(step)) % kPerTurn;
        if (!made[index]) {
          profiles[index] = half_profile(faces, pole, axis, out, reach);
          made[index] = true;
        }
        profile = &profiles[index];
      } else {
        own = half_profile(faces, pole, axis, out, reach);
      }
      points->SetValue(i + 1, on_profile(*profile, pole, along));
      parameters->SetValue(i + 1, angle);
    }
    GeomAPI_Interpolate fit(points, parameters, false, 1.0e-9);
    fit.Perform();
    if (!fit.IsDone()) {
      throw std::runtime_error("the spiral could not be built on the surface");
    }
    return std::vector<ModelCurve>{edge_curve(BRepBuilderAPI_MakeEdge(fit.Curve()).Edge())};
  });
}

} // namespace mitcad::geometry
