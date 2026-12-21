// SPDX-License-Identifier: MIT
#pragma once

// Surface modelling, surface sweeps (mitcad#455): surface bodies swept from
// chains of sketch curves (straight, about an axis, along a path, through
// sections) and a sweep's walls without its caps. None changes its inputs.
// Lengths are millimetres, angles radians.

#include <string>
#include <vector>

#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Vec.hxx>

#include "mitcad/geometry/path_sweep.hpp"
#include "mitcad/geometry/shape.hpp"

namespace mitcad::geometry {

// The shape's faces but those of `feature` in one of the `roles` (a face
// named "<feature>:<role>", with a key or split pieces), as a surface body:
// one shell per shell of the shape (a compound of several), faces oriented
// as they were. The faces keep their names. Throws when no face is left.
ShapePtr open_faces(const Shape& shape, const std::string& feature, const std::vector<std::string>& roles);

// The chains (each one or more curves end to end in order, open or closed)
// moved by `shift` and swept straight from `-two` to `one` along
// `direction` (one + two > 0). Faces "<feature>:side(<curve>)".
// `taper1` and `taper2` (radians, CADCAT's draft) lean the walls of each side from the direction, a positive one
// outwards; with `taper2` = -`taper1` the second side carries the first one straight on.
ShapePtr extrude_sheet(const std::string& feature, const std::vector<Path>& chains, const gp_Vec& shift,
                       const gp_Dir& direction, double one, double two, double taper1 = 0.0, double taper2 = 0.0);

// The chains turned about `axis` by `angle1` (right hand about the axis
// direction) and `angle2` the other way; at most a full turn together.
// Faces "<feature>:side(<curve>)".
ShapePtr revolve_sheet(const std::string& feature, const std::vector<Path>& chains, const gp_Ax1& axis,
                       double angle1, double angle2);

// The chains swept along the path from where it crosses `plane` (the
// sketch's): `extent1` of the path after that point and `extent2` of the
// path before it (fractions; of the whole length on a closed path). The
// perpendicular orientation keeps the chains' angle to the path, the
// parallel one their direction. Faces "<feature>:side(<curve>)" (#k pieces
// along the path's curves).
ShapePtr sweep_sheet(const std::string& feature, const std::vector<Path>& chains, const Path& path,
                     const gp_Pln& plane, double extent1, double extent2, SweepOrientation orientation);

// How a curve sweep (CADCAT, the classic Swept Surface with an explicit
// profile) turns its profile along the guide: with the least rotation, keeping
// its angles to a direction, or keeping them to the normal of a surface.
enum class CurveSweepTurn { Least, Direction, Surface };

// The profile chain, placed as it is at the guide's start, carried along the
// guide. `direction` is read by Direction, `surface` (its faces) by Surface.
// Faces "<feature>:side(<curve>)".
ShapePtr curve_sweep_sheet(const std::string& feature, const Path& profile, const Path& guide, CurveSweepTurn turn,
                           const gp_Vec& direction, const Shape* surface);

// Split (CADCAT, the classic Split): the element - a solid, a surface or a wire - cut by one tool after another, keeping what
// lies on one side of each. A tool is a plane (its normal's side is kept), the faces of a shape (their normals' side), a
// curve (lying on the surface that is cut: the side normal x tangent; crossing a wire: what comes before) or a point on a
// wire (what comes before it). `other` keeps the opposite side.
struct SplitTool {
  enum class Kind { Plane, Faces, Curve, Point };
  Kind kind = Kind::Plane;
  gp_Pln plane;
  const Shape* shape = nullptr;
  Path curve;
  gp_Pnt point;
  bool other = false;
};
// `element` is a solid or a surface body; or null, then `wire` is the curve. Faces "<feature>:split".
// With `rest` the pieces that would be removed are given instead.
ShapePtr split_element(const std::string& feature, const Shape* element, const Path& wire,
                       const std::vector<SplitTool>& tools, bool rest = false);

// Join (CADCAT, the classic Join): faces, or curves, made one surface or one curve. Boundaries closer than `merge` mm are
// the same. The checks refuse a result in several pieces (`connex`), a boundary shared by more than two faces or a point
// by more than two curves (`manifold`), and a join that bends more than `angle` radians (`tangent`).
struct JoinOptions {
  double merge = 0.001;
  bool connex = true;
  bool manifold = true;
  bool tangent = false;
  double angle = 0.008726646;  // 0.5 degrees
  bool simplify = false;
};
// `parts[i]`: the face named `names[i]` of a body, or all its faces when the name is empty. Faces "<feature>:join".
ShapePtr join_faces(const std::string& feature, const std::vector<const Shape*>& parts, const std::vector<std::string>& names,
                    const JoinOptions& options);
// The curves of `wire` joined: a wire, or several in one compound.
ShapePtr join_curves(const std::string& feature, const Path& wire, const JoinOptions& options);

// Extrapolate (CADCAT, the classic Extrapolate): the surface continued `distance` past one edge of its open boundary (named, or
// the one nearest `near`). Tangent: the surface stays and a strip joins it at that edge; `curvature`: the face itself is longer
// and the old edge is gone. Without `assemble` the strip alone. Faces "<feature>:extrapolate".
ShapePtr extrapolate_surface(const std::string& feature, const Shape& body, const std::string& edge, const gp_Pnt& near,
                             double distance, bool curvature, bool assemble);

// The classic Extract (CADCAT): the faces named of `body` as a surface of their own. `propagation`: 0 every face joined to
// them, 1 those that go on from them tangentially, 2 only them; `complementary` takes all the other faces instead.
ShapePtr extract_faces(const std::string& feature, const Shape& body, const std::vector<std::string>& names, int propagation,
                       bool complementary);

// Healing (CADCAT, the classic Healing): the faces (as of join_faces) with gaps up to `merge` closed into one surface. A face whose
// new edges lie on its surface is trimmed (or let out) to them exactly; one whose edges are off it by more than `objective`
// is refitted through them. Faces "<feature>:heal".
ShapePtr heal_faces(const std::string& feature, const std::vector<const Shape*>& parts, const std::vector<std::string>& names,
                    double merge, double objective);

// Blend (CADCAT, the classic Blend): a ruled surface joining two edges. At both ends of the edges a curve goes from one edge to the
// other - straight (continuity 0), tangent (1) or with the curvature (2) of the surface beside the edge - and the surface is
// ruled between those two curves.
struct BlendEdge {
  const Shape* body = nullptr;
  std::string name;  // the edge, else the one nearest `near`
  gp_Pnt near;
  std::string face;  // the support, when the edge has two faces
  int continuity = 0;
  double tension = 1.0;
};
// Faces "<feature>:blend".
ShapePtr ruled_blend(const std::string& feature, const BlendEdge& first, const BlendEdge& second);

// The classic Intersection (CADCAT) of two elements, each a body of `bodies` or a plane. `data`: per element 7 numbers (0 and
// zeros for the next body, or 1, the plane's origin and normal), then 1 to carry the curve on across the first element.
ShapePtr surface_intersection(const std::vector<const Shape*>& bodies, const std::vector<double>& data);

// The classic Projection along a direction (CADCAT): `curves`, or the edge named of a body, onto a surface or a plane.
// `data`: the direction; 0 and six zeros for a support body, or 1, a plane's origin and normal; 1 when an edge is
// projected. `bodies`: the support body, then the edge's.
ShapePtr curve_projection(const Path& curves, const std::vector<const Shape*>& bodies, const std::vector<std::string>& names,
                          const std::vector<double>& data);

// The classic Multi-sections Surface (CADCAT). `curves`: the sections' then the guides' curves; `data`: the number of
// sections, of guides, then per element four numbers: how many of `curves` are its own, or 0 and the point near its edge,
// whose body is the next of `bodies` and whose name the next of `names`.
ShapePtr multi_loft(const std::string& feature, const Path& curves, const std::vector<const Shape*>& bodies,
                    const std::vector<std::string>& names, const std::vector<double>& data);

// Boundary (CADCAT, the classic Boundary): the free edges of a surface as a curve, a compound of edges. `edge` (or the edge
// nearest `near`) says where; `propagation` 0: the whole boundary of the surface, 1: all that hangs together with the edge,
// 2: what goes on from it without a kink, 3: the edge alone. `limits` (up to two points) end the way at the vertices there.
ShapePtr surface_boundary(const Shape& body, const std::string& edge, const gp_Pnt& near, bool picked, int propagation,
                          const std::vector<gp_Pnt>& limits);

// Fill (CADCAT, the classic Fill): a surface in a closed boundary of edges of bodies and curves.
struct FillEdge {
  const Shape* body = nullptr;   // the edge: of this body, named `name`, or (no name) the one nearest `near`
  std::string name;
  gp_Pnt near;
  bool tangent = false;          // tangent to the face of the body beside the edge
  std::string face;              // which one, when the edge has two (else the first)
  Path curve;                    // or, without a body, these curves
};
// Flat boundaries without tangency or points give a plane. Faces "<feature>:fill".
ShapePtr fill_surface(const std::string& feature, const std::vector<FillEdge>& boundary, const std::vector<gp_Pnt>& through);

// A surface through the sections in order (each one chain; all open or all
// closed), smooth or `ruled`; `closed` runs on from the last section back
// to the first. Faces "<feature>:side(<curve>)" after the first section's
// curves. `merge_tangent` (Tangent Edges: Merge, mitcad#2162): each
// section's runs of tangent curves joined first, as a loft's (loft.hpp),
// a face per run named after its first curve.
ShapePtr loft_sheet(const std::string& feature, const std::vector<Path>& sections, bool ruled, bool closed,
                    bool merge_tangent = false);

// A surface helix's growth and flat ends (mitcad#1797), as the solid
// helix's (HelixSweepSpec): `growth` moves the chains out per turn along
// the direction from the axis towards their middle (a line from the axis
// gives a conical helicoid). Over a `*_transition` (radians) the pitch
// changes linearly between zero at the outer end and the full pitch, over
// a `*_flat` the chains turn without rising: the start's flat comes first,
// then its transition, the `revolutions` at the full pitch, the end's
// transition and flat. With ends the growth follows the rise.
struct HelixSheetOptions {
  double growth = 0.0;
  double start_flat = 0.0;
  double start_transition = 0.0;
  double end_transition = 0.0;
  double end_flat = 0.0;
};

// The chains (each open or closed) moved by the screw motion about `axis`
// that turns `revolutions` times right-handed about the axis direction
// (left-handed with `left_handed`) while it rises `pitch` per turn along
// it (mitcad#1777: a line gives a helicoid), with `options`' growth and
// ends (mitcad#1797: then by the solid helix's motion). Faces
// "<feature>:side(<curve>)".
ShapePtr helix_sheet(const std::string& feature, const std::vector<Path>& chains, const gp_Ax1& axis, double pitch,
                     double revolutions, bool left_handed, const HelixSheetOptions& options = HelixSheetOptions());

} // namespace mitcad::geometry
