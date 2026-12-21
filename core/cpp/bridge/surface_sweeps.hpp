// SPDX-License-Identifier: MIT
#pragma once

// C++ half of core/ffi/src/kernel/surface_sweeps.rs. The curve type is the
// one the sweeps bridge generates.

#include <cstddef>
#include <memory>

#include "bridge/shape.hpp"
#include "mitcad/geometry/shape.hpp"
#include "mitcad_bridge/kernel/sweeps.h"
#include "rust/cxx.h"

namespace mitcad::bridge {

// geometry::open_faces.
std::shared_ptr<geometry::Shape> open_faces(const geometry::Shape& shape, rust::Str feature,
                                            rust::Slice<const rust::String> roles);
// geometry::extrude_sheet of the chains (`chains[i]` curves each).
std::shared_ptr<geometry::Shape> extrude_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                               rust::Slice<const std::size_t> chains,
                                               rust::Slice<const double> shift,
                                               rust::Slice<const double> direction, double one, double two,
                                               double taper1, double taper2);
// geometry::revolve_sheet.
std::shared_ptr<geometry::Shape> revolve_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                               rust::Slice<const std::size_t> chains,
                                               rust::Slice<const double> origin,
                                               rust::Slice<const double> direction, double angle1,
                                               double angle2);
// geometry::sweep_sheet.
std::shared_ptr<geometry::Shape> sweep_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                             rust::Slice<const std::size_t> chains,
                                             rust::Slice<const SweepCurve> path, rust::Slice<const double> plane,
                                             rust::Slice<const double> extents, bool parallel);
// geometry::curve_sweep_sheet (CADCAT): `turn` 0 the least rotation, 1 `direction` (x, y, z), 2 the faces of the one
// shape in `surface`.
std::shared_ptr<geometry::Shape> curve_sweep_sheet(rust::Str feature, rust::Slice<const SweepCurve> profile,
                                                   rust::Slice<const SweepCurve> guide, std::uint32_t turn,
                                                   rust::Slice<const double> direction,
                                                   const ShapeList& surface);
// geometry::split_element (CADCAT). `shapes`: the element first (when `solid_element`), then the shapes of the face tools in
// their order. `curves`: the element's wire (`wire_count` curves), then each curve tool's (`counts[t]`). `data`: per tool its
// kind (0 plane, 1 faces, 2 curve, 3 point), the other side, an origin or point and a normal (eight numbers).
std::shared_ptr<geometry::Shape> split_element(rust::Str feature, bool solid_element, const ShapeList& shapes,
                                               rust::Slice<const SweepCurve> curves, std::size_t wire_count,
                                               rust::Slice<const std::size_t> counts, rust::Slice<const double> data,
                                               bool rest);
// geometry::join_faces: `names[i]` is the face of `shapes[i]` (empty: all). `options`: merge, connex, manifold, tangent,
// angle, simplify.
std::shared_ptr<geometry::Shape> join_faces(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                            rust::Slice<const double> options);
// geometry::join_curves.
std::shared_ptr<geometry::Shape> join_curves(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                             rust::Slice<const double> options);
// geometry::fill_surface. Per boundary item: two names (the edge's, the support face's), `data` five numbers (has a body, tangent, the point
// near the edge), `counts[i]` the curves it takes from `curves` when it has no body; the bodies follow in `shapes`.
std::shared_ptr<geometry::Shape> fill_surface(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                              rust::Slice<const double> data, rust::Slice<const SweepCurve> curves,
                                              rust::Slice<const std::size_t> counts, rust::Slice<const double> through);
// geometry::extrapolate_surface. `data`: the point near the edge, the length, curvature, assemble.
std::shared_ptr<geometry::Shape> extrapolate_surface(rust::Str feature, const geometry::Shape& body, rust::Str edge,
                                                     rust::Slice<const double> data);
// Extract (CADCAT): the faces named of `body`; `data`: propagation, complementary.
std::shared_ptr<geometry::Shape> extract_faces(rust::Str feature, const geometry::Shape& body, rust::Slice<const rust::String> names,
                                               rust::Slice<const double> data);

// geometry::heal_faces. `data`: the merging distance and the distance objective.
std::shared_ptr<geometry::Shape> heal_faces(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                            rust::Slice<const double> data);
// geometry::ruled_blend. `names`: edge and face of each side; `data`: per side the point near the edge, the continuity and
// the tension; the two bodies in `shapes`.
std::shared_ptr<geometry::Shape> ruled_blend(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                               rust::Slice<const double> data);
// Intersection (CADCAT): see geometry's surface_intersection.
std::shared_ptr<geometry::Shape> surface_intersection(const ShapeList& shapes, rust::Slice<const double> data);

// Projection (CADCAT): see geometry's curve_projection.
std::shared_ptr<geometry::Shape> curve_projection(rust::Slice<const SweepCurve> curves, const ShapeList& shapes,
                                                  rust::Slice<const rust::String> names, rust::Slice<const double> data);

// Multi-sections Surface (CADCAT): see geometry's multi_loft.
std::shared_ptr<geometry::Shape> multi_loft(rust::Str feature, rust::Slice<const SweepCurve> curves, const ShapeList& shapes,
                                            rust::Slice<const rust::String> names, rust::Slice<const double> data);

// geometry::surface_boundary. `data`: picked, the point near the edge, the propagation, then the limit points.
std::shared_ptr<geometry::Shape> surface_boundary(const geometry::Shape& body, rust::Str edge, rust::Slice<const double> data);
// geometry::loft_sheet; `merge_tangent`: Tangent Edges Merge (mitcad#2162).
std::shared_ptr<geometry::Shape> loft_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                            rust::Slice<const std::size_t> chains, bool ruled, bool closed,
                                            bool merge_tangent);
// geometry::helix_sheet (mitcad#1777): the axis as x, y, z, dx, dy, dz;
// the ends (mitcad#1797) as start flat, start transition, end transition,
// end flat.
std::shared_ptr<geometry::Shape> helix_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                             rust::Slice<const std::size_t> chains, rust::Slice<const double> axis,
                                             double pitch, double revolutions, bool left_handed, double growth,
                                             rust::Slice<const double> ends);

} // namespace mitcad::bridge
