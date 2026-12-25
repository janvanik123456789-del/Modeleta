// SPDX-License-Identifier: MIT
#pragma once

// Geometric analyses of the Measure panel, worked out without a window (OpenCASCADE objects ready for a view):
// - Draft: the model's faces coloured by the angle of their normal to the pull direction, as draft analyses of CAD
//   programs and mould makers show it - green where the face leans along the pull by the angle asked or more, red where
//   it leans against it by as much (it belongs to the other half of the mould, or it is an undercut), yellow where it
//   leans less either way (walls standing straight: not enough draft).
// - Curvature: a comb on curves - at points along each edge a spine across it as long as the curvature there, and the
//   line through the spines' tips; a straight piece has none, a tighter bend a longer spine.

#include "Measure.hpp"

#include <AIS_InteractiveObject.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>

#include <vector>

namespace modeleta {

struct DraftResult {
    std::vector<Handle(AIS_InteractiveObject)> objects;   // the coloured meshes, in the model's place
    double area_along = 0;     // mm² leaning along the pull by the angle or more (green)
    double area_short = 0;     // mm² leaning less than the angle either way (yellow)
    double area_against = 0;   // mm² leaning against the pull by the angle or more (red)
};

// `shapes`: the bodies in their place; `pull`: the direction the part leaves the mould; `angle`: the draft asked, degrees.
DraftResult draft_analysis(const std::vector<TopoDS_Shape> &shapes, const gp_Dir &pull, double angle);

struct CurvatureResult {
    std::vector<Handle(AIS_InteractiveObject)> objects;   // the spines and the line through their tips
    std::vector<MeasureRow> rows;                         // the tightest radius (with its place), the curvature there
};

// The comb on the edges among `shapes` (faces give their edges). `scale`: millimetres of spine for a curvature of 1/mm
// (0: chosen so the longest spine is a fifth of the edges' extent).
CurvatureResult curvature_comb(const std::vector<TopoDS_Shape> &shapes, double scale = 0);

// Analyses taken from MitCad 0.82 (ui/mitcad/SurfaceQuality, MIT): each gives what the view draws and the rows of figures.
struct AnalysisResult {
    std::vector<Handle(AIS_InteractiveObject)> objects;
    std::vector<MeasureRow> rows;
};

// Zebra: stripes of equal light from `direction` (`stripes` over the half turn, dark half of each), the surface between
// them polished to a mirror's gloss; they jump where faces meet at an angle, kink where they are only tangent and run on
// smoothly where the curvature continues.
AnalysisResult zebra_analysis(const std::vector<TopoDS_Shape> &shapes, const gp_Dir &direction, int stripes);

// Curvature Map: the faces coloured by their curvature, blue hollow, grey flat, magenta bulging, out to `limit`
// (0: the largest magnitude found). `kind`: 0 Gaussian, 1 mean, 2 largest, 3 smallest.
AnalysisResult curvature_map(const std::vector<TopoDS_Shape> &shapes, int kind, double limit);

// Isocurves: `count` u and v curves on every face, coloured by the normal curvature along them.
AnalysisResult isocurve_analysis(const std::vector<TopoDS_Shape> &shapes, int count);

// Minimum Radius: the smallest radius of the faces and where it is; with `limit` (mm, 0: none) the faces bending
// tighter than it in red and their area.
AnalysisResult min_radius_analysis(const std::vector<TopoDS_Shape> &shapes, double limit);

} // namespace modeleta
