// SPDX-License-Identifier: MIT
#include "bridge/surface_sweeps.hpp"

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include "bridge/sweeps.hpp"
#include "mitcad/geometry/surface_sweeps.hpp"
#include "mitcad_bridge/kernel/surface_sweeps.h"

namespace mitcad::bridge {
namespace {

std::vector<geometry::Path> chains_of(rust::Slice<const SweepCurve> curves, rust::Slice<const std::size_t> chains) {
  std::vector<geometry::Path> result;
  std::size_t next = 0;
  for (const std::size_t count : chains) {
    if (count > curves.size() - next) {
      throw std::invalid_argument("a chain of curves runs past the curves given");
    }
    geometry::Path chain;
    for (std::size_t i = 0; i < count; ++i, ++next) {
      chain.push_back(path_curve_of(curves[next]));
    }
    result.push_back(std::move(chain));
  }
  return result;
}

geometry::Path path_of(rust::Slice<const SweepCurve> curves) {
  geometry::Path path;
  for (const SweepCurve& curve : curves) {
    path.push_back(path_curve_of(curve));
  }
  return path;
}

// Throws unless there are `count` values.
void need(rust::Slice<const double> values, std::size_t count, const char* what) {
  if (values.size() < count) {
    throw std::invalid_argument(std::string(what) + " needs " + std::to_string(count) + " values");
  }
}

gp_Pnt point(rust::Slice<const double> v, std::size_t at = 0) { return gp_Pnt(v[at], v[at + 1], v[at + 2]); }

gp_Dir direction(rust::Slice<const double> v, std::size_t at, const char* what) {
  const gp_Vec vector(v[at], v[at + 1], v[at + 2]);
  if (vector.Magnitude() < 1.0e-12) {
    throw std::invalid_argument(std::string(what) + " has no length");
  }
  return gp_Dir(vector);
}

} // namespace

std::shared_ptr<geometry::Shape> open_faces(const geometry::Shape& shape, rust::Str feature,
                                            rust::Slice<const rust::String> roles) {
  std::vector<std::string> names;
  for (const rust::String& role : roles) {
    names.emplace_back(role);
  }
  return geometry::open_faces(shape, std::string(feature), names);
}

std::shared_ptr<geometry::Shape> extrude_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                               rust::Slice<const std::size_t> chains,
                                               rust::Slice<const double> shift,
                                               rust::Slice<const double> direction_, double one, double two,
                                               double taper1, double taper2) {
  need(shift, 3, "the shift");
  need(direction_, 3, "the direction");
  return geometry::extrude_sheet(std::string(feature), chains_of(curves, chains),
                                 gp_Vec(shift[0], shift[1], shift[2]), direction(direction_, 0, "the direction"),
                                 one, two, taper1, taper2);
}

std::shared_ptr<geometry::Shape> revolve_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                               rust::Slice<const std::size_t> chains,
                                               rust::Slice<const double> origin,
                                               rust::Slice<const double> direction_, double angle1,
                                               double angle2) {
  need(origin, 3, "the axis");
  need(direction_, 3, "the axis");
  return geometry::revolve_sheet(std::string(feature), chains_of(curves, chains),
                                 gp_Ax1(point(origin), direction(direction_, 0, "the axis")), angle1, angle2);
}

std::shared_ptr<geometry::Shape> sweep_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                             rust::Slice<const std::size_t> chains,
                                             rust::Slice<const SweepCurve> path, rust::Slice<const double> plane,
                                             rust::Slice<const double> extents, bool parallel) {
  need(plane, 6, "the profile plane");
  need(extents, 2, "the extents");
  return geometry::sweep_sheet(std::string(feature), chains_of(curves, chains), path_of(path),
                               gp_Pln(point(plane), direction(plane, 3, "the profile plane")), extents[0],
                               extents[1],
                               parallel ? geometry::SweepOrientation::Parallel
                                        : geometry::SweepOrientation::Perpendicular);
}

std::shared_ptr<geometry::Shape> curve_sweep_sheet(rust::Str feature, rust::Slice<const SweepCurve> profile,
                                                   rust::Slice<const SweepCurve> guide, std::uint32_t turn,
                                                   rust::Slice<const double> direction_xyz,
                                                   const ShapeList& surface) {
  need(direction_xyz, 3, "the reference direction");
  const geometry::CurveSweepTurn how = turn == 1   ? geometry::CurveSweepTurn::Direction
                                       : turn == 2 ? geometry::CurveSweepTurn::Surface
                                                   : geometry::CurveSweepTurn::Least;
  return geometry::curve_sweep_sheet(std::string(feature), path_of(profile), path_of(guide), how,
                                     gp_Vec(direction_xyz[0], direction_xyz[1], direction_xyz[2]),
                                     surface.size() > 0 ? surface.at(0).get() : nullptr);
}

std::shared_ptr<geometry::Shape> split_element(rust::Str feature, bool solid_element, const ShapeList& shapes,
                                               rust::Slice<const SweepCurve> curves, std::size_t wire_count,
                                               rust::Slice<const std::size_t> counts, rust::Slice<const double> data,
                                               bool rest) {
  std::size_t at_curve = 0;
  const auto next_curves = [&](std::size_t count) {
    geometry::Path path;
    for (std::size_t i = 0; i < count && at_curve < curves.size(); ++i, ++at_curve) {
      path.push_back(path_curve_of(curves[at_curve]));
    }
    return path;
  };
  const geometry::Path wire = next_curves(wire_count);
  std::size_t at_shape = 0;
  const std::shared_ptr<geometry::Shape> element = solid_element ? shapes.at(at_shape++) : nullptr;
  std::vector<geometry::SplitTool> tools;
  for (std::size_t t = 0; t < counts.size() && 8 * (t + 1) <= data.size(); ++t) {
    const double* d = data.data() + 8 * t;
    geometry::SplitTool tool;
    const int kind = static_cast<int>(d[0]);
    tool.other = d[1] != 0.0;
    if (kind == 0) {
      tool.kind = geometry::SplitTool::Kind::Plane;
      tool.plane = gp_Pln(gp_Pnt(d[2], d[3], d[4]), gp_Dir(d[5], d[6], d[7]));
    } else if (kind == 1) {
      tool.kind = geometry::SplitTool::Kind::Faces;
      tool.shape = shapes.at(at_shape++).get();
    } else if (kind == 2) {
      tool.kind = geometry::SplitTool::Kind::Curve;
      tool.curve = next_curves(counts[t]);
    } else {
      tool.kind = geometry::SplitTool::Kind::Point;
      tool.point = gp_Pnt(d[2], d[3], d[4]);
    }
    tools.push_back(std::move(tool));
  }
  return geometry::split_element(std::string(feature), element.get(), wire, tools, rest);
}

namespace {

geometry::JoinOptions join_options(rust::Slice<const double> d) {
  need(d, 6, "the join's options");
  geometry::JoinOptions options;
  options.merge = d[0];
  options.connex = d[1] != 0.0;
  options.manifold = d[2] != 0.0;
  options.tangent = d[3] != 0.0;
  options.angle = d[4];
  options.simplify = d[5] != 0.0;
  return options;
}

}  // namespace

std::shared_ptr<geometry::Shape> join_faces(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                            rust::Slice<const double> options) {
  std::vector<const geometry::Shape*> parts;
  std::vector<std::string> faces;
  for (std::size_t i = 0; i < shapes.size() && i < names.size(); ++i) {
    parts.push_back(shapes.at(i).get());
    faces.emplace_back(std::string(names[i]));
  }
  return geometry::join_faces(std::string(feature), parts, faces, join_options(options));
}

std::shared_ptr<geometry::Shape> join_curves(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                             rust::Slice<const double> options) {
  return geometry::join_curves(std::string(feature), path_of(curves), join_options(options));
}

std::shared_ptr<geometry::Shape> fill_surface(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                              rust::Slice<const double> data, rust::Slice<const SweepCurve> curves,
                                              rust::Slice<const std::size_t> counts, rust::Slice<const double> through) {
  std::vector<geometry::FillEdge> boundary;
  std::size_t at_shape = 0;
  std::size_t at_curve = 0;
  for (std::size_t i = 0; i < counts.size() && 2 * (i + 1) <= names.size() && 5 * (i + 1) <= data.size(); ++i) {
    const double* d = data.data() + 5 * i;
    geometry::FillEdge item;
    item.name = std::string(names[2 * i]);
    item.face = std::string(names[2 * i + 1]);
    item.tangent = d[1] != 0.0;
    item.near = gp_Pnt(d[2], d[3], d[4]);
    if (d[0] != 0.0) {
      item.body = shapes.at(at_shape++).get();
    } else {
      for (std::size_t k = 0; k < counts[i] && at_curve < curves.size(); ++k, ++at_curve) {
        item.curve.push_back(path_curve_of(curves[at_curve]));
      }
    }
    boundary.push_back(std::move(item));
  }
  std::vector<gp_Pnt> points;
  for (std::size_t i = 0; i + 2 < through.size(); i += 3) {
    points.emplace_back(through[i], through[i + 1], through[i + 2]);
  }
  return geometry::fill_surface(std::string(feature), boundary, points);
}

std::shared_ptr<geometry::Shape> extrapolate_surface(rust::Str feature, const geometry::Shape& body, rust::Str edge,
                                                     rust::Slice<const double> data) {
  if (data.size() < 6) {
    throw std::invalid_argument("extrapolate: bad input");
  }
  return geometry::extrapolate_surface(std::string(feature), body, std::string(edge), gp_Pnt(data[0], data[1], data[2]), data[3],
                                       data[4] != 0.0, data[5] != 0.0);
}

std::shared_ptr<geometry::Shape> extract_faces(rust::Str feature, const geometry::Shape& body, rust::Slice<const rust::String> names,
                                               rust::Slice<const double> data) {
  std::vector<std::string> faces;
  for (std::size_t i = 0; i < names.size(); ++i) {
    faces.emplace_back(std::string(names[i]));
  }
  if (data.size() < 2) {
    throw std::invalid_argument("extract: bad input");
  }
  return geometry::extract_faces(std::string(feature), body, faces, static_cast<int>(data[0]), data[1] != 0.0);
}

std::shared_ptr<geometry::Shape> heal_faces(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                            rust::Slice<const double> data) {
  std::vector<const geometry::Shape*> parts;
  std::vector<std::string> faces;
  for (std::size_t i = 0; i < shapes.size() && i < names.size(); ++i) {
    parts.push_back(shapes.at(i).get());
    faces.emplace_back(std::string(names[i]));
  }
  if (data.size() < 2) {
    throw std::invalid_argument("healing: bad input");
  }
  return geometry::heal_faces(std::string(feature), parts, faces, data[0], data[1]);
}

std::shared_ptr<geometry::Shape> ruled_blend(rust::Str feature, const ShapeList& shapes, rust::Slice<const rust::String> names,
                                               rust::Slice<const double> data) {
  if (shapes.size() < 2 || names.size() < 4 || data.size() < 10) {
    throw std::invalid_argument("blend: bad input");
  }
  std::array<geometry::BlendEdge, 2> sides;
  for (std::size_t i = 0; i < 2; ++i) {
    const double* d = data.data() + 5 * i;
    sides[i].body = shapes.at(i).get();
    sides[i].name = std::string(names[2 * i]);
    sides[i].face = std::string(names[2 * i + 1]);
    sides[i].near = gp_Pnt(d[0], d[1], d[2]);
    sides[i].continuity = static_cast<int>(d[3]);
    sides[i].tension = d[4];
  }
  return geometry::ruled_blend(std::string(feature), sides[0], sides[1]);
}

std::shared_ptr<geometry::Shape> surface_intersection(const ShapeList& shapes, rust::Slice<const double> data) {
  std::vector<const geometry::Shape*> parts;
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    parts.push_back(shapes.at(i).get());
  }
  return geometry::surface_intersection(parts, std::vector<double>(data.begin(), data.end()));
}

std::shared_ptr<geometry::Shape> curve_projection(rust::Slice<const SweepCurve> curves, const ShapeList& shapes,
                                                  rust::Slice<const rust::String> names, rust::Slice<const double> data) {
  std::vector<const geometry::Shape*> parts;
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    parts.push_back(shapes.at(i).get());
  }
  std::vector<std::string> edges;
  for (std::size_t i = 0; i < names.size(); ++i) {
    edges.emplace_back(std::string(names[i]));
  }
  return geometry::curve_projection(path_of(curves), parts, edges, std::vector<double>(data.begin(), data.end()));
}

std::shared_ptr<geometry::Shape> multi_loft(rust::Str feature, rust::Slice<const SweepCurve> curves, const ShapeList& shapes,
                                            rust::Slice<const rust::String> names, rust::Slice<const double> data) {
  std::vector<const geometry::Shape*> parts;
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    parts.push_back(shapes.at(i).get());
  }
  std::vector<std::string> edges;
  for (std::size_t i = 0; i < names.size(); ++i) {
    edges.emplace_back(std::string(names[i]));
  }
  return geometry::multi_loft(std::string(feature), path_of(curves), parts, edges, std::vector<double>(data.begin(), data.end()));
}

std::shared_ptr<geometry::Shape> surface_boundary(const geometry::Shape& body, rust::Str edge, rust::Slice<const double> data) {
  if (data.size() < 5) {
    throw std::invalid_argument("boundary: bad input");
  }
  std::vector<gp_Pnt> limits;
  for (std::size_t i = 5; i + 2 < data.size(); i += 3) {
    limits.emplace_back(data[i], data[i + 1], data[i + 2]);
  }
  return geometry::surface_boundary(body, std::string(edge), gp_Pnt(data[1], data[2], data[3]), data[0] != 0.0,
                                    static_cast<int>(data[4]), limits);
}

std::shared_ptr<geometry::Shape> loft_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                            rust::Slice<const std::size_t> chains, bool ruled, bool closed,
                                            bool merge_tangent) {
  return geometry::loft_sheet(std::string(feature), chains_of(curves, chains), ruled, closed, merge_tangent);
}

std::shared_ptr<geometry::Shape> helix_sheet(rust::Str feature, rust::Slice<const SweepCurve> curves,
                                             rust::Slice<const std::size_t> chains, rust::Slice<const double> axis,
                                             double pitch, double revolutions, bool left_handed, double growth,
                                             rust::Slice<const double> ends) {
  need(axis, 6, "the axis");
  need(ends, 4, "the ends");
  geometry::HelixSheetOptions options;
  options.growth = growth;
  options.start_flat = ends[0];
  options.start_transition = ends[1];
  options.end_transition = ends[2];
  options.end_flat = ends[3];
  return geometry::helix_sheet(std::string(feature), chains_of(curves, chains),
                               gp_Ax1(point(axis), direction(axis, 3, "the axis")), pitch, revolutions, left_handed,
                               options);
}

} // namespace mitcad::bridge
