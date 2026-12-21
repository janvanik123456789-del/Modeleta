// SPDX-License-Identifier: MIT
// Taken from MitCad 0.82.0 (MIT License, Copyright (c) 2026 MitCad contributors): core/cpp/bridge/surface_quality.cpp,
// core/cpp/bridge/min_radius.cpp and core/model/src/surface_analysis.rs (Zebra, Curvature Map), with the Rust and cxx
// types replaced by std ones so that Modeleta's window runs them on the bodies it shows. See ui/mitcad/LICENSE-MitCad.
#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <array>
#include <optional>
#include <vector>

namespace modeleta::mitcad {

// A shape's faces triangulated (on a copy), each vertex with the surface's outward normal and principal curvatures
// (1/mm, the larger first, positive where the face bulges outwards; NaN where there is none). Triangles counter-clockwise
// seen from outside. `deviation`: the mesh's surface deviation (mm), `angle`: between neighbouring facets (radians).
struct SurfaceSamples {
    std::vector<gp_Pnt> vertices;
    std::vector<gp_Vec> normals;
    std::vector<std::array<double, 2>> curvatures;
    std::vector<std::array<int, 3>> triangles;
};
SurfaceSamples surface_samples(const TopoDS_Shape &shape, double deviation, double angle);

// The iso curves of a shape's faces: `count` along u and `count` along v on each face, trimmed to it, within `deviation`
// mm; each point with the normal curvature along the curve (1/mm, NaN where there is none).
struct IsoCurve {
    bool along_u = true;
    std::vector<gp_Pnt> points;
    std::vector<double> curvatures;
};
std::vector<IsoCurve> face_isocurves(const TopoDS_Shape &shape, int count, double deviation);

// Each face's largest principal curvature (1/mm, 0 for a face that does not bend) and where it is.
struct FaceCurvature {
    TopoDS_Shape face;
    double curvature = 0;
    gp_Pnt at;
};
std::vector<FaceCurvature> face_curvatures(const TopoDS_Shape &shape);

// Zebra: the triangles cut along the stripes' borders, the pieces in the dark stripes and in the light ones, and their
// areas. `direction` a unit vector, `stripes` over the half turn from it to its reverse, `width` the dark share (0 to 1).
struct ZebraStripes {
    std::vector<std::array<gp_Pnt, 3>> dark, light;
    double dark_area = 0, light_area = 0;
};
ZebraStripes zebra(const SurfaceSamples &samples, const gp_Vec &direction, int stripes, double width);

// Curvature Map: the value at each vertex (none where neither it nor a neighbour has one), the smallest and the largest
// with where they are.
enum class CurvatureKind { Gaussian, Mean, Maximum, Minimum };
struct CurvatureValues {
    std::vector<std::optional<double>> values;
    std::optional<std::pair<double, gp_Pnt>> min, max;
};
CurvatureValues curvature_values(const SurfaceSamples &samples, CurvatureKind kind);

// The colour scale's reach without a limit given: the larger magnitude, so that zero stays in the middle.
double automatic_limit(std::optional<double> min, std::optional<double> max);

} // namespace modeleta::mitcad
