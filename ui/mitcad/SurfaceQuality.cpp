// SPDX-License-Identifier: MIT
// Taken from MitCad 0.82.0 (MIT License, Copyright (c) 2026 MitCad contributors); see SurfaceQuality.hpp and
// ui/mitcad/LICENSE-MitCad. The geometry is MitCad's as it was written; only the types around it changed.
#include "SurfaceQuality.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Surface.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <TopAbs_State.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace modeleta::mitcad {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kPi = 3.14159265358979323846;

// +1 where the face's outward normal is its surface's D1U x D1V as the adaptor gives them (in the shape's placement),
// -1 where it is the reverse: a reversed face, or a mirroring placement.
double outward_sign(const TopoDS_Face &face) {
    TopLoc_Location location;
    BRep_Tool::Surface(face, location);
    const bool reversed = face.Orientation() == TopAbs_REVERSED;
    const bool mirrored = location.Transformation().IsNegative();
    return reversed != mirrored ? -1.0 : 1.0;
}

// A surface point's outward normal and principal curvatures (the larger first), from the first and second fundamental
// forms, the second taken against the inward normal so that a face bulging outwards curves positively. False where the
// surface has no normal there (a pole, an apex).
struct Principal {
    gp_Pnt point;
    gp_Vec normal;
    double k1 = 0.0;
    double k2 = 0.0;
};

bool principal_at(const BRepAdaptor_Surface &surface, double sign, double u, double v, Principal &out) {
    gp_Pnt p;
    gp_Vec du, dv, duu, dvv, duv;
    surface.D2(u, v, p, du, dv, duu, dvv, duv);
    gp_Vec n = du.Crossed(dv);
    const double length = n.Magnitude();
    const double scale = du.Magnitude() * dv.Magnitude();
    if (!(length > 1e-12 * std::max(1.0, scale))) {
        return false;
    }
    n *= sign / length;
    const double e = du.Dot(du);
    const double f = du.Dot(dv);
    const double g = dv.Dot(dv);
    const double l = -duu.Dot(n);
    const double m = -duv.Dot(n);
    const double nn = -dvv.Dot(n);
    const double det = e * g - f * f;
    if (!(det > 0.0)) {
        return false;
    }
    const double gaussian = (l * nn - m * m) / det;
    const double mean = (e * nn - 2.0 * f * m + g * l) / (2.0 * det);
    const double spread = std::sqrt(std::max(0.0, mean * mean - gaussian));
    out.point = p;
    out.normal = n;
    out.k1 = mean + spread;
    out.k2 = mean - spread;
    return std::isfinite(out.k1) && std::isfinite(out.k2);
}

// principal_at, or at points a little towards the middle of the face's parameter range where the surface has no normal
// at (u, v): a sphere's pole, a cone's apex.
bool principal_near(const BRepAdaptor_Surface &surface, double sign, double u, double v, const std::array<double, 4> &bounds,
                    Principal &out) {
    if (principal_at(surface, sign, u, v, out)) {
        return true;
    }
    const double mu = 0.5 * (bounds[0] + bounds[1]);
    const double mv = 0.5 * (bounds[2] + bounds[3]);
    for (const double step : {1e-6, 1e-4, 1e-2}) {
        if (principal_at(surface, sign, u + step * (mu - u), v + step * (mv - v), out)) {
            return true;
        }
    }
    return false;
}

// One face's triangulation into `mesh`, with its vertices' normals and curvatures; a face without a surface faceted,
// without curvatures.
void sample_face(const TopoDS_Face &face, SurfaceSamples &mesh) {
    TopLoc_Location location;
    const Handle(Poly_Triangulation) triangulation = BRep_Tool::Triangulation(face, location);
    if (triangulation.IsNull()) {
        return;
    }
    const gp_Trsf placement = location.Transformation();
    const bool reversed = face.Orientation() == TopAbs_REVERSED;
    // The triangles follow the surface's normal: turned round where the face is reversed, or mirrored by its placement.
    const bool turned = reversed != placement.IsNegative();
    const int nodes = triangulation->NbNodes();
    const int count = triangulation->NbTriangles();
    std::vector<gp_Pnt> points(static_cast<std::size_t>(nodes));
    for (int n = 1; n <= nodes; ++n) {
        points[static_cast<std::size_t>(n - 1)] = triangulation->Node(n).Transformed(placement);
    }
    std::vector<std::array<int, 3>> corners;
    corners.reserve(static_cast<std::size_t>(count));
    for (int t = 1; t <= count; ++t) {
        int a = 0, b = 0, c = 0;
        triangulation->Triangle(t).Get(a, b, c);
        if (turned) {
            std::swap(b, c);
        }
        corners.push_back({a - 1, b - 1, c - 1});
    }
    const auto facet = [&points](const std::array<int, 3> &t) {
        const gp_Pnt &pa = points[static_cast<std::size_t>(t[0])];
        return gp_Vec(pa, points[static_cast<std::size_t>(t[1])]).Crossed(gp_Vec(pa, points[static_cast<std::size_t>(t[2])]));
    };
    TopLoc_Location surface_location;
    const Handle(Geom_Surface) geometry = BRep_Tool::Surface(face, surface_location);
    const int first = int(mesh.vertices.size());
    if (geometry.IsNull() || !triangulation->HasUVNodes()) {
        // Faceted: each triangle with its own vertices and normal.
        for (const std::array<int, 3> &t : corners) {
            gp_Vec normal = facet(t);
            const double length = normal.Magnitude();
            if (length > 0.0) {
                normal /= length;
            }
            const int start = int(mesh.vertices.size());
            for (const int node : t) {
                mesh.vertices.push_back(points[static_cast<std::size_t>(node)]);
                mesh.normals.push_back(normal);
                mesh.curvatures.push_back({kNaN, kNaN});
            }
            mesh.triangles.push_back({start, start + 1, start + 2});
        }
        return;
    }
    // The normals of the face's triangles around each vertex, for a point where the surface has none.
    std::vector<gp_Vec> around(static_cast<std::size_t>(nodes), gp_Vec(0.0, 0.0, 0.0));
    for (const std::array<int, 3> &t : corners) {
        const gp_Vec normal = facet(t);
        for (const int node : t) {
            around[static_cast<std::size_t>(node)] += normal;
        }
    }
    const BRepAdaptor_Surface surface(face, false);
    const double sign = outward_sign(face);
    std::array<double, 4> bounds{};
    BRepTools::UVBounds(face, bounds[0], bounds[1], bounds[2], bounds[3]);
    for (int n = 1; n <= nodes; ++n) {
        const gp_Pnt2d uv = triangulation->UVNode(n);
        Principal found;
        gp_Vec normal = around[static_cast<std::size_t>(n - 1)];
        double k1 = kNaN;
        double k2 = kNaN;
        if (principal_near(surface, sign, uv.X(), uv.Y(), bounds, found)) {
            normal = found.normal;
            k1 = found.k1;
            k2 = found.k2;
        }
        const double length = normal.Magnitude();
        if (length > 0.0) {
            normal /= length;
        }
        mesh.vertices.push_back(points[static_cast<std::size_t>(n - 1)]);
        mesh.normals.push_back(normal);
        mesh.curvatures.push_back({k1, k2});
    }
    for (const std::array<int, 3> &t : corners) {
        mesh.triangles.push_back({first + t[0], first + t[1], first + t[2]});
    }
}

// A point of an iso curve: where it is and the normal curvature along the curve (NaN where the surface has no normal).
struct IsoPoint {
    gp_Pnt point;
    double curvature = kNaN;
};

// The iso curves of one face: the parameter `fixed` held (u for curves along v, v for curves along u), the other free.
class FaceIsos {
public:
    FaceIsos(const TopoDS_Face &face, double deviation)
        : m_surface(face, false), m_classifier(face, Precision::PConfusion()), m_sign(outward_sign(face)), m_deviation(deviation) {
        BRepTools::UVBounds(face, m_bounds[0], m_bounds[1], m_bounds[2], m_bounds[3]);
    }

    bool usable() const {
        return m_bounds[1] > m_bounds[0] && m_bounds[3] > m_bounds[2] && std::isfinite(m_bounds[0]) && std::isfinite(m_bounds[1])
               && std::isfinite(m_bounds[2]) && std::isfinite(m_bounds[3]);
    }

    double low(int which) const { return m_bounds[static_cast<std::size_t>(2 * which)]; }
    double high(int which) const { return m_bounds[static_cast<std::size_t>(2 * which + 1)]; }

    // The pieces of the curve at `fixed` inside the face, along u when `along_u`: each a list of the free parameter.
    std::vector<std::vector<double>> pieces(bool along_u, double fixed) const {
        constexpr int kSteps = 160;
        const int moving = along_u ? 0 : 1;
        const double lo = low(moving);
        const double hi = high(moving);
        std::vector<double> at(kSteps + 1);
        std::vector<bool> in(kSteps + 1);
        for (int i = 0; i <= kSteps; ++i) {
            at[static_cast<std::size_t>(i)] = lo + (hi - lo) * i / kSteps;
            in[static_cast<std::size_t>(i)] = inside(along_u, fixed, at[static_cast<std::size_t>(i)]);
        }
        std::vector<std::vector<double>> result;
        std::size_t i = 0;
        while (i < at.size()) {
            if (!in[i]) {
                ++i;
                continue;
            }
            std::size_t j = i;
            while (j + 1 < at.size() && in[j + 1]) {
                ++j;
            }
            std::vector<double> piece;
            // The ends on the face's boundary, found between a sample in and one out.
            piece.push_back(i > 0 ? boundary(along_u, fixed, at[i - 1], at[i]) : at[i]);
            for (std::size_t k = i; k <= j; ++k) {
                if (at[k] > piece.back()) {
                    piece.push_back(at[k]);
                }
            }
            const double end = j + 1 < at.size() ? boundary(along_u, fixed, at[j + 1], at[j]) : at[j];
            if (end > piece.back()) {
                piece.push_back(end);
            }
            if (piece.size() >= 2) {
                result.push_back(refined(along_u, fixed, piece));
            }
            i = j + 1;
        }
        return result;
    }

    IsoPoint point(bool along_u, double fixed, double param) const {
        const double u = along_u ? param : fixed;
        const double v = along_u ? fixed : param;
        IsoPoint result;
        gp_Pnt p;
        gp_Vec du, dv, duu, dvv, duv;
        m_surface.D2(u, v, p, du, dv, duu, dvv, duv);
        result.point = p;
        gp_Vec n = du.Crossed(dv);
        const double length = n.Magnitude();
        if (length > 1e-12 * std::max(1.0, du.Magnitude() * dv.Magnitude())) {
            n *= m_sign / length;
            const gp_Vec &tangent = along_u ? du : dv;
            const gp_Vec &second = along_u ? duu : dvv;
            const double speed = tangent.Dot(tangent);
            if (speed > 1e-24) {
                result.curvature = -second.Dot(n) / speed;
            }
        }
        return result;
    }

private:
    bool inside(bool along_u, double fixed, double param) const {
        const gp_Pnt2d uv = along_u ? gp_Pnt2d(param, fixed) : gp_Pnt2d(fixed, param);
        const TopAbs_State state = m_classifier.Perform(uv);
        return state == TopAbs_IN || state == TopAbs_ON;
    }

    // The parameter between `out` (outside the face) and `in` (inside) where the curve crosses the boundary, by halving.
    double boundary(bool along_u, double fixed, double out, double in) const {
        for (int k = 0; k < 30; ++k) {
            const double middle = 0.5 * (out + in);
            if (inside(along_u, fixed, middle)) {
                in = middle;
            } else {
                out = middle;
            }
        }
        return in;
    }

    // The parameters with points added where the chord between two strays more than the deviation from the curve.
    std::vector<double> refined(bool along_u, double fixed, const std::vector<double> &coarse) const {
        std::vector<double> result{coarse.front()};
        for (std::size_t k = 1; k < coarse.size(); ++k) {
            split(along_u, fixed, coarse[k - 1], coarse[k], 0, result);
        }
        return result;
    }

    void split(bool along_u, double fixed, double a, double b, int depth, std::vector<double> &out) const {
        const double middle = 0.5 * (a + b);
        if (depth < 8) {
            const gp_Pnt pa = point(along_u, fixed, a).point;
            const gp_Pnt pb = point(along_u, fixed, b).point;
            const gp_Pnt pm = point(along_u, fixed, middle).point;
            const gp_Pnt chord((pa.XYZ() + pb.XYZ()) * 0.5);
            if (pm.Distance(chord) > m_deviation) {
                split(along_u, fixed, a, middle, depth + 1, out);
                split(along_u, fixed, middle, b, depth + 1, out);
                return;
            }
        }
        out.push_back(b);
    }

    BRepAdaptor_Surface m_surface;
    mutable BRepTopAdaptor_FClass2d m_classifier;   // classifying caches nothing, but OCCT does not promise it is const
    double m_sign;
    double m_deviation;
    std::array<double, 4> m_bounds{};
};

// Minimum Radius: points across each parameter of the face, its bounds included; rounds of a finer grid about the
// largest found; below kFlat (a radius of 1000 km) a face does not bend.
constexpr int kGrid = 16;
constexpr int kRefinements = 5;
constexpr double kFlat = 1e-9;

struct Largest {
    double curvature = -1.0;   // none yet
    double u = 0.0;
    double v = 0.0;
};

class FaceSampler {
public:
    explicit FaceSampler(const TopoDS_Face &face)
        : m_surface(face), m_props(m_surface, 2, 1.0e-9), m_inside(face, BRep_Tool::Tolerance(face)) {
        BRepTools::UVBounds(face, m_u0, m_u1, m_v0, m_v1);
    }

    GeomAbs_SurfaceType type() const { return m_surface.GetType(); }
    bool bounded() const { return std::isfinite(m_u0) && std::isfinite(m_u1) && std::isfinite(m_v0) && std::isfinite(m_v1); }
    double u(double value) const { return std::clamp(value, m_u0, m_u1); }
    double v(double value) const { return std::clamp(value, m_v0, m_v1); }
    double uSpan() const { return m_u1 - m_u0; }
    double vSpan() const { return m_v1 - m_v0; }
    double u0() const { return m_u0; }
    double v0() const { return m_v0; }

    bool inside(double u, double v) const {
        const TopAbs_State state = m_inside.Perform(gp_Pnt2d(u, v));
        return state == TopAbs_IN || state == TopAbs_ON;
    }

    // The largest magnitude of the principal curvatures there; negative where it is not defined.
    double curvature(double u, double v) {
        m_props.SetParameters(u, v);
        if (!m_props.IsCurvatureDefined()) {
            return -1.0;
        }
        const double k = std::max(std::abs(m_props.MaxCurvature()), std::abs(m_props.MinCurvature()));
        return std::isfinite(k) ? k : -1.0;
    }

    void sample(double u, double v, Largest &largest) {
        if (!inside(u, v)) {
            return;
        }
        const double k = curvature(u, v);
        if (k > largest.curvature) {
            largest = Largest{k, u, v};
        }
    }

    gp_Pnt point(double u, double v) const { return m_surface.Value(u, v); }

private:
    BRepAdaptor_Surface m_surface;
    BRepLProp_SLProps m_props;
    mutable BRepTopAdaptor_FClass2d m_inside;
    double m_u0 = 0.0, m_u1 = 0.0, m_v0 = 0.0, m_v1 = 0.0;
};

FaceCurvature measure_face(const TopoDS_Face &face) {
    FaceCurvature result;
    result.face = face;
    if (BRep_Tool::Surface(face).IsNull()) {
        for (TopExp_Explorer it(face, TopAbs_VERTEX); it.More(); it.Next()) {
            result.at = BRep_Tool::Pnt(TopoDS::Vertex(it.Current()));
            break;
        }
        return result;
    }
    FaceSampler sampler(face);
    if (!sampler.bounded()) {
        return result;
    }
    const double uMiddle = sampler.u0() + sampler.uSpan() / 2.0;
    const double vMiddle = sampler.v0() + sampler.vSpan() / 2.0;
    if (sampler.type() == GeomAbs_Plane) {
        result.at = sampler.point(uMiddle, vMiddle);
        return result;
    }
    Largest largest;
    for (int i = 0; i < kGrid; ++i) {
        for (int j = 0; j < kGrid; ++j) {
            sampler.sample(sampler.u0() + sampler.uSpan() * i / (kGrid - 1), sampler.v0() + sampler.vSpan() * j / (kGrid - 1), largest);
        }
    }
    if (largest.curvature < 0.0) {
        largest = Largest{std::max(0.0, sampler.curvature(uMiddle, vMiddle)), uMiddle, vMiddle};
    }
    const GeomAbs_SurfaceType type = sampler.type();
    if (type != GeomAbs_Cylinder && type != GeomAbs_Sphere) {
        double du = sampler.uSpan() / (kGrid - 1);
        double dv = sampler.vSpan() / (kGrid - 1);
        for (int round = 0; round < kRefinements; ++round) {
            du /= 2.0;
            dv /= 2.0;
            const Largest centre = largest;
            for (int i = -2; i <= 2; ++i) {
                for (int j = -2; j <= 2; ++j) {
                    if (i != 0 || j != 0) {
                        sampler.sample(sampler.u(centre.u + i * du), sampler.v(centre.v + j * dv), largest);
                    }
                }
            }
        }
    }
    result.curvature = largest.curvature < kFlat ? 0.0 : largest.curvature;
    result.at = sampler.point(largest.u, largest.v);
    return result;
}

// Zebra (surface_analysis.rs): the stripe coordinate of a normal, the angle to the direction in stripes; within 1e-9 of
// a stripe's start it is that start.
double stripe_coordinate(const gp_Vec &normal, const gp_Vec &direction, int stripes) {
    const double cosine = std::clamp(normal.Dot(direction), -1.0, 1.0);
    const double coordinate = std::acos(cosine) / kPi * stripes;
    const double start = std::round(coordinate);
    return std::abs(coordinate - start) < 1e-9 ? start : coordinate;
}

bool is_dark(double coordinate, double width) {
    return coordinate - std::floor(coordinate) < width;
}

using Corner = std::pair<gp_Pnt, double>;

// Sutherland-Hodgman: the part of a convex polygon where `side` of the coordinate is not negative.
template <typename Side>
std::vector<Corner> clip(const std::vector<Corner> &polygon, Side side) {
    std::vector<Corner> out;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Corner &current = polygon[i];
        const Corner &next = polygon[(i + 1) % polygon.size()];
        const double a = side(current.second), b = side(next.second);
        if (a >= 0.0) {
            out.push_back(current);
        }
        if ((a >= 0.0) != (b >= 0.0)) {
            const double t = a / (a - b);
            out.push_back({gp_Pnt(current.first.XYZ() + (next.first.XYZ() - current.first.XYZ()) * t),
                           current.second + t * (next.second - current.second)});
        }
    }
    return out;
}

double triangle_area(const std::array<gp_Pnt, 3> &t) {
    return 0.5 * gp_Vec(t[0], t[1]).Crossed(gp_Vec(t[0], t[2])).Magnitude();
}

} // namespace

SurfaceSamples surface_samples(const TopoDS_Shape &shape, double deviation, double angle) {
    SurfaceSamples mesh;
    // A triangulated copy: the shape keeps its own triangulations.
    const TopoDS_Shape meshed = BRepBuilderAPI_Copy(shape, true, false).Shape();
    BRepMesh_IncrementalMesh(meshed, deviation, false, angle, true);
    for (TopExp_Explorer faces(meshed, TopAbs_FACE); faces.More(); faces.Next()) {
        sample_face(TopoDS::Face(faces.Current()), mesh);
    }
    return mesh;
}

std::vector<IsoCurve> face_isocurves(const TopoDS_Shape &shape, int count, double deviation) {
    std::vector<IsoCurve> curves;
    for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next()) {
        const TopoDS_Face face = TopoDS::Face(faces.Current());
        TopLoc_Location location;
        if (BRep_Tool::Surface(face, location).IsNull()) {
            continue;
        }
        const FaceIsos isos(face, deviation);
        if (!isos.usable()) {
            continue;
        }
        for (const bool along_u : {true, false}) {
            const int held = along_u ? 1 : 0;   // curves along u hold v, and the other way round
            for (int i = 0; i < count; ++i) {
                const double at = static_cast<double>(i + 1) / static_cast<double>(count + 1);
                const double fixed = isos.low(held) + at * (isos.high(held) - isos.low(held));
                for (const std::vector<double> &piece : isos.pieces(along_u, fixed)) {
                    IsoCurve curve;
                    curve.along_u = along_u;
                    for (const double param : piece) {
                        const IsoPoint p = isos.point(along_u, fixed, param);
                        curve.points.push_back(p.point);
                        curve.curvatures.push_back(p.curvature);
                    }
                    curves.push_back(std::move(curve));
                }
            }
        }
    }
    return curves;
}

std::vector<FaceCurvature> face_curvatures(const TopoDS_Shape &shape) {
    std::vector<FaceCurvature> result;
    for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next()) {
        result.push_back(measure_face(TopoDS::Face(faces.Current())));
    }
    return result;
}

ZebraStripes zebra(const SurfaceSamples &samples, const gp_Vec &direction_in, int stripes, double width) {
    const gp_Vec direction = direction_in.Magnitude() > 0 ? direction_in.Normalized() : gp_Vec(0, 0, 1);
    std::vector<double> coordinate;
    coordinate.reserve(samples.normals.size());
    for (const gp_Vec &n : samples.normals) {
        coordinate.push_back(stripe_coordinate(n, direction, stripes));
    }
    ZebraStripes out;
    const auto keep = [&out](const std::array<gp_Pnt, 3> &triangle, bool dark) {
        const double area = triangle_area(triangle);
        if (area <= 0.0) {
            return;
        }
        (dark ? out.dark : out.light).push_back(triangle);
        (dark ? out.dark_area : out.light_area) += area;
    };
    for (const std::array<int, 3> &corners : samples.triangles) {
        bool usable = true;
        for (const int i : corners) {
            usable = usable && i >= 0 && i < int(samples.vertices.size()) && i < int(coordinate.size()) && std::isfinite(coordinate[i]);
        }
        if (!usable) {
            continue;
        }
        std::vector<Corner> polygon;
        for (const int i : corners) {
            polygon.push_back({samples.vertices[i], coordinate[i]});
        }
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (const Corner &c : polygon) {
            low = std::min(low, c.second);
            high = std::max(high, c.second);
        }
        if (low == high) {
            // One coordinate over the whole triangle (a plane): whole in its stripe.
            keep({polygon[0].first, polygon[1].first, polygon[2].first}, is_dark(low, width));
            continue;
        }
        // Each stripe the triangle reaches, its dark band then its light one.
        for (double k = std::floor(low); k < high; k += 1.0) {
            const std::array<std::tuple<double, double, bool>, 2> bands = {std::make_tuple(k, k + width, true),
                                                                           std::make_tuple(k + width, k + 1.0, false)};
            for (const auto &[from, to, dark] : bands) {
                if (to <= low || from >= high) {
                    continue;
                }
                const std::vector<Corner> above = clip(polygon, [from = from](double s) { return s - from; });
                const std::vector<Corner> piece = clip(above, [to = to](double s) { return to - s; });
                for (std::size_t i = 1; i + 1 < piece.size(); ++i) {
                    keep({piece[0].first, piece[i].first, piece[i + 1].first}, dark);
                }
            }
        }
    }
    return out;
}

CurvatureValues curvature_values(const SurfaceSamples &samples, CurvatureKind kind) {
    const auto value_of = [kind](const std::array<double, 2> &k) -> std::optional<double> {
        if (!(std::isfinite(k[0]) && std::isfinite(k[1]))) {
            return std::nullopt;
        }
        double value = 0;
        switch (kind) {
        case CurvatureKind::Gaussian: value = k[0] * k[1]; break;
        case CurvatureKind::Mean: value = 0.5 * (k[0] + k[1]); break;
        case CurvatureKind::Maximum: value = std::max(k[0], k[1]); break;
        case CurvatureKind::Minimum: value = std::min(k[0], k[1]); break;
        }
        return value == 0.0 ? 0.0 : value;
    };
    std::vector<std::optional<double>> own;
    own.reserve(samples.curvatures.size());
    for (const auto &k : samples.curvatures) {
        own.push_back(value_of(k));
    }
    // A vertex without curvature (a cone's apex) takes the mean of its triangles' vertices that have one.
    std::vector<std::pair<double, int>> sums(own.size(), {0.0, 0});
    for (const std::array<int, 3> &triangle : samples.triangles) {
        for (const int i : triangle) {
            if (i < 0 || i >= int(own.size()) || own[i]) {
                continue;
            }
            for (const int j : triangle) {
                if (j >= 0 && j < int(own.size()) && own[j]) {
                    sums[i].first += *own[j];
                    sums[i].second += 1;
                }
            }
        }
    }
    CurvatureValues out;
    for (std::size_t i = 0; i < own.size(); ++i) {
        std::optional<double> value = own[i];
        if (!value && sums[i].second > 0) {
            value = sums[i].first / sums[i].second;
        }
        out.values.push_back(value);
        if (value && i < samples.vertices.size()) {
            if (!out.min || *value < out.min->first) {
                out.min = std::make_pair(*value, samples.vertices[i]);
            }
            if (!out.max || *value > out.max->first) {
                out.max = std::make_pair(*value, samples.vertices[i]);
            }
        }
    }
    return out;
}

double automatic_limit(std::optional<double> min, std::optional<double> max) {
    const double reach = std::max(std::abs(min.value_or(0.0)), std::abs(max.value_or(0.0)));
    return reach > 0.0 && std::isfinite(reach) ? reach : 1e-9;
}

} // namespace modeleta::mitcad
