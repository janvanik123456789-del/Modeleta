// SPDX-License-Identifier: MIT
#include "Measure.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepExtrema_ExtPC.hxx>
#include <BRepExtrema_ExtPF.hxx>
#include <BRepTools.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GCPnts_UniformAbscissa.hxx>
#include <GProp_GProps.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <gp.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gp_Torus.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>

#include <QCoreApplication>
#include <QLocale>

#include <algorithm>
#include <cmath>

namespace modeleta {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kParallel = 1e-6;   // radians: closer than this is parallel

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

// The axis system of the measure being worked out (MeasureOptions::frame): model to frame coordinates.
gp_Trsf g_to_frame;

gp_Pnt in_frame(const gp_Pnt &p) {
    return p.Transformed(g_to_frame);
}

gp_XYZ in_frame(const gp_XYZ &v) {
    gp_Vec out(v);
    out.Transform(g_to_frame);   // a vector: the rotation only
    return out.XYZ();
}

// A direction the shape points in: a straight edge's, a plane's normal, a cylinder's or a circle's axis.
// `line` says it is a line's (an edge or an axis), not a plane's normal.
struct Direction {
    gp_Dir dir;
    bool line = true;
};

std::optional<Direction> direction_of(const TopoDS_Shape &shape) {
    if (shape.ShapeType() == TopAbs_EDGE) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Line) {
            return Direction{curve.Line().Direction(), true};
        }
        if (curve.GetType() == GeomAbs_Circle) {
            return Direction{curve.Circle().Axis().Direction(), true};
        }
    } else if (shape.ShapeType() == TopAbs_FACE) {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        switch (surface.GetType()) {
        case GeomAbs_Plane: {
            gp_Dir normal = surface.Plane().Axis().Direction();
            if (shape.Orientation() == TopAbs_REVERSED) {
                normal.Reverse();
            }
            return Direction{normal, false};
        }
        case GeomAbs_Cylinder: return Direction{surface.Cylinder().Axis().Direction(), true};
        case GeomAbs_Cone: return Direction{surface.Cone().Axis().Direction(), true};
        default: break;
        }
    }
    return std::nullopt;
}

// The middle of a face or an edge by its own mass (length or area).
gp_Pnt centre_of_mass(const TopoDS_Shape &shape) {
    GProp_GProps props;
    if (shape.ShapeType() == TopAbs_FACE) {
        BRepGProp::SurfaceProperties(shape, props);
    } else {
        BRepGProp::LinearProperties(shape, props);
    }
    return props.CentreOfMass();
}

// The point a shape is centred on: a point itself, a circle's centre, a sphere's centre, the point of a cylinder's or
// a cone's axis level with the middle of the face.
std::optional<gp_Pnt> centre_of(const TopoDS_Shape &shape) {
    switch (shape.ShapeType()) {
    case TopAbs_VERTEX: return BRep_Tool::Pnt(TopoDS::Vertex(shape));
    case TopAbs_EDGE: {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Circle) {
            return curve.Circle().Location();
        }
        return std::nullopt;
    }
    case TopAbs_FACE: {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        gp_Ax1 axis;
        if (surface.GetType() == GeomAbs_Sphere) {
            return surface.Sphere().Location();
        }
        if (surface.GetType() == GeomAbs_Cylinder) {
            axis = surface.Cylinder().Axis();
        } else if (surface.GetType() == GeomAbs_Cone) {
            axis = surface.Cone().Axis();
        } else {
            return std::nullopt;
        }
        const gp_Pnt middle = centre_of_mass(shape);
        const gp_Vec along(axis.Location(), middle);
        return axis.Location().Translated(gp_Vec(axis.Direction()) * along.Dot(gp_Vec(axis.Direction())));
    }
    default: return std::nullopt;
    }
}

// Points on the shape to look for the farthest pair in: its vertices, points along its edges, the nodes of its faces'
// mesh. A few thousand at most.
std::vector<gp_Pnt> samples(const TopoDS_Shape &shape) {
    std::vector<gp_Pnt> points;
    TopTools_IndexedMapOfShape vertices;
    TopExp::MapShapes(shape, TopAbs_VERTEX, vertices);
    for (int i = 1; i <= vertices.Extent(); ++i) {
        points.push_back(BRep_Tool::Pnt(TopoDS::Vertex(vertices(i))));
    }
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(shape, TopAbs_EDGE, edges);
    const int per_edge = std::clamp(2000 / std::max(1, edges.Extent()), 8, 64);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge &edge = TopoDS::Edge(edges(i));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        GCPnts_UniformAbscissa along(curve, per_edge);
        for (int k = 1; along.IsDone() && k <= along.NbPoints(); ++k) {
            points.push_back(curve.Value(along.Parameter(k)));
        }
    }
    // A face's inside reaches farther than its edges only when curved: its mesh nodes too.
    BRepMesh_IncrementalMesh(shape, 0.5, false, 0.5);
    for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More() && points.size() < 6000; faces.Next()) {
        TopLoc_Location where;
        const Handle(Poly_Triangulation) mesh = BRep_Tool::Triangulation(TopoDS::Face(faces.Current()), where);
        if (mesh.IsNull()) {
            continue;
        }
        const int step = std::max(1, mesh->NbNodes() / 400);
        for (int n = 1; n <= mesh->NbNodes(); n += step) {
            points.push_back(mesh->Node(n).Transformed(where.Transformation()));
        }
    }
    return points;
}

// The point of the shape farthest from `from`, exactly: its vertices and the extrema of the distance to each edge and
// each face (a maximum is one of them), starting from `best` (a sample point already known).
gp_Pnt farthest_on(const TopoDS_Shape &shape, const gp_Pnt &from, gp_Pnt best) {
    double far = from.SquareDistance(best);
    const auto take = [&](const gp_Pnt &p) {
        const double d = from.SquareDistance(p);
        if (d > far) {
            far = d;
            best = p;
        }
    };
    const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(from).Vertex();
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(shape, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge &edge = TopoDS::Edge(edges(i));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        BRepExtrema_ExtPC extrema(at, edge);
        for (int k = 1; extrema.IsDone() && k <= extrema.NbExt(); ++k) {
            take(extrema.Point(k));
        }
    }
    for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next()) {
        BRepExtrema_ExtPF extrema(at, TopoDS::Face(faces.Current()), Extrema_ExtFlag_MAX);
        for (int k = 1; extrema.IsDone() && k <= extrema.NbExt(); ++k) {
            take(extrema.Point(k));
        }
    }
    return best;
}

void add(std::vector<MeasureRow> &rows, const QString &name, const QString &value,
         std::optional<gp_Pnt> from = std::nullopt, std::optional<gp_Pnt> to = std::nullopt) {
    rows.push_back({name, value, from, to});
}

// Three values as three rows: "Centre X", "Centre Y", "Centre Z" (a long "x · y · z" did not fit the narrow panel).
// `names` are the three names, already translated.
void add_three(std::vector<MeasureRow> &rows, const QString (&names)[3], double x, double y, double z, bool lengths = true) {
    const double values[3] = {x, y, z};
    for (int i = 0; i < 3; ++i) {
        add(rows, names[i], lengths ? mm(values[i]) : QLocale().toString(std::abs(values[i]) < 5e-5 ? 0.0 : values[i], 'f', 4));
    }
}

// A point in the frame's coordinates.
void add_point(std::vector<MeasureRow> &rows, const char *x, const char *y, const char *z, const gp_Pnt &p) {
    const QString names[3] = {tr_ui(x), tr_ui(y), tr_ui(z)};
    const gp_Pnt local = in_frame(p);
    add_three(rows, names, local.X(), local.Y(), local.Z());
}

// A difference of two points along the frame's axes.
void add_delta(std::vector<MeasureRow> &rows, const gp_Pnt &from, const gp_Pnt &to) {
    const QString names[3] = {tr_ui("dX"), tr_ui("dY"), tr_ui("dZ")};
    const gp_XYZ d = in_frame(to.XYZ() - from.XYZ());
    add_three(rows, names, d.X(), d.Y(), d.Z());
}

void add_direction(std::vector<MeasureRow> &rows, const char *x, const char *y, const char *z, const gp_Dir &d) {
    const QString names[3] = {tr_ui(x), tr_ui(y), tr_ui(z)};
    const gp_XYZ local = in_frame(d.XYZ());
    add_three(rows, names, local.X(), local.Y(), local.Z(), false);
}

// Points along a curve, in even steps of its parameter.
std::vector<gp_Pnt> along_curve(const BRepAdaptor_Curve &curve) {
    const int steps = curve.GetType() == GeomAbs_Line ? 2 : 64;
    std::vector<gp_Pnt> points;
    for (int i = 0; i <= steps; ++i) {
        points.push_back(curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / steps));
    }
    return points;
}

// The row of an edge's length, drawn along the edge.
void add_length(std::vector<MeasureRow> &rows, const QString &name, const BRepAdaptor_Curve &curve) {
    add(rows, name, mm(GCPnts_AbscissaPoint::Length(curve)), curve.Value(curve.FirstParameter()), curve.Value(curve.LastParameter()));
    rows.back().along = along_curve(curve);
}

// A mesh body (STL): a face with triangles and no surface under them.
bool is_mesh(const TopoDS_Shape &shape) {
    for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
        if (BRep_Tool::Surface(TopoDS::Face(face.Current())).IsNull()) {
            return true;
        }
    }
    return false;
}

// A base plane of the document, as the view hands it over: a flat face far wider than any part.
bool is_base_plane(const TopoDS_Shape &shape) {
    if (shape.ShapeType() != TopAbs_FACE || BRepAdaptor_Surface(TopoDS::Face(shape)).GetType() != GeomAbs_Plane) {
        return false;
    }
    double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    BRepTools::UVBounds(TopoDS::Face(shape), u0, u1, v0, v1);
    return u1 - u0 > 1.9e5 && v1 - v0 > 1.9e5;
}

// One picked shape: its own sizes.
void own_rows(const TopoDS_Shape &shape, std::vector<MeasureRow> &rows) {
    switch (shape.ShapeType()) {
    case TopAbs_VERTEX:
        add_point(rows, "X", "Y", "Z", BRep_Tool::Pnt(TopoDS::Vertex(shape)));
        break;
    case TopAbs_EDGE: {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        add_length(rows, tr_ui("Length"), curve);
        if (curve.GetType() == GeomAbs_Circle) {
            const gp_Circ circle = curve.Circle();
            add(rows, tr_ui("Radius"), mm(circle.Radius()));
            add(rows, tr_ui("Diameter"), mm(2 * circle.Radius()));
            add_point(rows, "Centre X", "Centre Y", "Centre Z", circle.Location());
            const double sweep = std::abs(curve.LastParameter() - curve.FirstParameter());
            if (sweep < 2 * kPi - 1e-9) {
                add(rows, tr_ui("Arc angle"), degrees(sweep * 180 / kPi));
            }
        } else if (curve.GetType() == GeomAbs_Line) {
            add_direction(rows, "Direction X", "Direction Y", "Direction Z", curve.Line().Direction());
        }
        break;
    }
    case TopAbs_FACE: {
        if (is_base_plane(shape)) {
            add_direction(rows, "Normal X", "Normal Y", "Normal Z", direction_of(shape)->dir);
            break;
        }
        GProp_GProps surface_props;
        BRepGProp::SurfaceProperties(shape, surface_props);
        add(rows, tr_ui("Area"), QStringLiteral("%1 mm²").arg(QLocale().toString(surface_props.Mass(), 'f', 3)));
        GProp_GProps edge_props;
        BRepGProp::LinearProperties(shape, edge_props);
        add(rows, tr_ui("Perimeter"), mm(edge_props.Mass()));
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        if (surface.GetType() == GeomAbs_Plane) {
            add_direction(rows, "Normal X", "Normal Y", "Normal Z", direction_of(shape)->dir);
        } else if (surface.GetType() == GeomAbs_Cylinder) {
            add(rows, tr_ui("Radius"), mm(surface.Cylinder().Radius()));
            add(rows, tr_ui("Diameter"), mm(2 * surface.Cylinder().Radius()));
            add_point(rows, "Axis point X", "Axis point Y", "Axis point Z", *centre_of(shape));
        } else if (surface.GetType() == GeomAbs_Sphere) {
            add(rows, tr_ui("Radius"), mm(surface.Sphere().Radius()));
            add_point(rows, "Centre X", "Centre Y", "Centre Z", surface.Sphere().Location());
        } else if (surface.GetType() == GeomAbs_Cone) {
            add(rows, tr_ui("Half angle"), degrees(surface.Cone().SemiAngle() * 180 / kPi));
        }
        break;
    }
    default: {
        // A body: its volume, surface and the box it fills.
        GProp_GProps volume;
        BRepGProp::VolumeProperties(shape, volume);
        GProp_GProps area;
        BRepGProp::SurfaceProperties(shape, area);
        if (volume.Mass() > 1e-12) {
            add(rows, tr_ui("Volume"), QStringLiteral("%1 mm³").arg(QLocale().toString(volume.Mass(), 'f', 3)));
            add_point(rows, "Centre of mass X", "Centre of mass Y", "Centre of mass Z", volume.CentreOfMass());
        }
        add(rows, tr_ui("Surface area"), QStringLiteral("%1 mm²").arg(QLocale().toString(area.Mass(), 'f', 3)));
        Bnd_Box box;
        BRepBndLib::AddOptimal(shape, box, is_mesh(shape), false);
        if (!box.IsVoid()) {
            const gp_Pnt low = box.CornerMin(), high = box.CornerMax();
            add_point(rows, "Size X", "Size Y", "Size Z", gp_Pnt(high.XYZ() - low.XYZ()));
        }
        break;
    }
    }
}

// Two picked shapes: how they stand to each other; an edge's own length too.
void relation_rows(const TopoDS_Shape &a, const TopoDS_Shape &b, std::vector<MeasureRow> &rows) {
    const char *own[2] = {"Length 1", "Length 2"};
    const TopoDS_Shape both[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
        if (both[i].ShapeType() == TopAbs_EDGE) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(both[i]));
            add_length(rows, tr_ui(own[i]), curve);
        }
    }
    const std::optional<gp_Pnt> ca = centre_of(a), cb = centre_of(b);
    const bool two_points = a.ShapeType() == TopAbs_VERTEX && b.ShapeType() == TopAbs_VERTEX;
    if (ca && cb && !two_points) {
        add(rows, tr_ui("Centre to centre"), mm(ca->Distance(*cb)), *ca, *cb);
    }
    BRepExtrema_DistShapeShape distance(a, b);
    if (distance.IsDone() && distance.NbSolution() > 0) {
        const gp_Pnt p = distance.PointOnShape1(1), q = distance.PointOnShape2(1);
        add(rows, two_points ? tr_ui("Distance") : tr_ui("Minimum distance"), mm(distance.Value()), p, q);
    }
    const bool plane_a = is_base_plane(a), plane_b = is_base_plane(b);
    if (!two_points && !plane_a && !plane_b) {
        // The farthest pair of the shapes' sample points.
        const std::vector<gp_Pnt> sa = samples(a), sb = samples(b);
        double best = -1;
        gp_Pnt fa, fb;
        for (const gp_Pnt &p : sa) {
            for (const gp_Pnt &q : sb) {
                const double d = p.SquareDistance(q);
                if (d > best) {
                    best = d;
                    fa = p;
                    fb = q;
                }
            }
        }
        if (best >= 0) {
            // From the best pair of samples to the exact farthest pair: each end moved in turn to the point of its
            // shape farthest from the other end (a few rounds settle it).
            for (int round = 0; round < 4; ++round) {
                fb = farthest_on(b, fa, fb);
                fa = farthest_on(a, fb, fa);
            }
            add(rows, tr_ui("Maximum distance"), mm(fa.Distance(fb)), fa, fb);
        }
    }
    const std::optional<Direction> da = direction_of(a), db = direction_of(b);
    if (da && db) {
        double angle = da->dir.Angle(db->dir);   // 0 to pi
        if (da->line && db->line) {
            angle = std::min(angle, kPi - angle);   // two lines: the smaller angle between them
        } else if (da->line != db->line) {
            angle = std::abs(kPi / 2 - angle);      // a line and a plane: the line's angle to the plane
        }
        const bool parallel = angle < kParallel || std::abs(kPi - angle) < kParallel;
        if (!parallel || (!da->line && !db->line)) {
            add(rows, tr_ui("Angle"), degrees(angle * 180 / kPi));
        }
    }
    // dX dY dZ: of the centres where both have one, else of the minimum distance.
    gp_Pnt from, to;
    if (plane_a && plane_b) {
        return;   // two planes through the origin: no pair of points stands for them
    }
    if (ca && cb) {
        from = *ca;
        to = *cb;
    } else if (distance.IsDone() && distance.NbSolution() > 0) {
        from = distance.PointOnShape1(1);
        to = distance.PointOnShape2(1);
    } else {
        return;
    }
    add_delta(rows, from, to);
}

// What a picked shape stands for when measured to its ideal: a point, an infinite line or an infinite plane.
struct Ideal {
    enum Kind { Point, Line, Plane } kind = Point;
    gp_Pnt o;
    gp_Dir d;   // a line's direction, a plane's normal
};

std::optional<Ideal> ideal_of(const TopoDS_Shape &shape) {
    switch (shape.ShapeType()) {
    case TopAbs_VERTEX: return Ideal{Ideal::Point, BRep_Tool::Pnt(TopoDS::Vertex(shape)), gp::DZ()};
    case TopAbs_EDGE: {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Line) {
            return Ideal{Ideal::Line, curve.Line().Location(), curve.Line().Direction()};
        }
        if (curve.GetType() == GeomAbs_Circle) {
            return Ideal{Ideal::Point, curve.Circle().Location(), curve.Circle().Axis().Direction()};
        }
        return std::nullopt;
    }
    case TopAbs_FACE: {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        switch (surface.GetType()) {
        case GeomAbs_Plane: return Ideal{Ideal::Plane, surface.Plane().Location(), surface.Plane().Axis().Direction()};
        case GeomAbs_Cylinder: return Ideal{Ideal::Line, surface.Cylinder().Location(), surface.Cylinder().Axis().Direction()};
        case GeomAbs_Cone: return Ideal{Ideal::Line, surface.Cone().Location(), surface.Cone().Axis().Direction()};
        case GeomAbs_Sphere: return Ideal{Ideal::Point, surface.Sphere().Location(), gp::DZ()};
        case GeomAbs_Torus: return Ideal{Ideal::Point, surface.Torus().Location(), surface.Torus().Axis().Direction()};
        default: return std::nullopt;
        }
    }
    default: return std::nullopt;
    }
}

QString ideal_name(const Ideal &ideal) {
    switch (ideal.kind) {
    case Ideal::Point: return tr_ui("centre");
    case Ideal::Line: return tr_ui("axis");
    default: return tr_ui("plane");
    }
}

// The point of a line or a plane nearest to p.
gp_Pnt foot(const Ideal &on, const gp_Pnt &p) {
    const gp_Vec v(on.o, p);
    if (on.kind == Ideal::Line) {
        return on.o.Translated(gp_Vec(on.d) * v.Dot(gp_Vec(on.d)));
    }
    return p.Translated(-gp_Vec(on.d) * v.Dot(gp_Vec(on.d)));
}

// Two ideals: their distance (with its line) and, for lines and planes, the angle between them.
void ideal_rows(const Ideal &a, const Ideal &b, std::vector<MeasureRow> &rows) {
    const QString name = tr_ui("Distance %1 - %2").arg(ideal_name(a), ideal_name(b));
    std::optional<std::pair<gp_Pnt, gp_Pnt>> line;
    std::optional<double> angle;
    const double dot = std::abs(a.d.Dot(b.d));
    if (a.kind == Ideal::Point && b.kind == Ideal::Point) {
        line = std::make_pair(a.o, b.o);
    } else if (a.kind == Ideal::Point) {
        line = std::make_pair(a.o, foot(b, a.o));
    } else if (b.kind == Ideal::Point) {
        line = std::make_pair(foot(a, b.o), b.o);
    } else if (a.kind == Ideal::Line && b.kind == Ideal::Line) {
        const gp_Vec n = gp_Vec(a.d).Crossed(gp_Vec(b.d));
        if (n.Magnitude() < kParallel) {
            line = std::make_pair(a.o, foot(b, a.o));   // parallel axes: their spacing
        } else {
            // skew or crossing axes: the common perpendicular
            const gp_Vec w(b.o, a.o);
            const double aa = 1, bb = a.d.Dot(b.d), cc = 1, dd = gp_Vec(a.d).Dot(w), ee = gp_Vec(b.d).Dot(w);
            const double den = aa * cc - bb * bb;
            const double s = (bb * ee - cc * dd) / den, t = (aa * ee - bb * dd) / den;
            line = std::make_pair(a.o.Translated(gp_Vec(a.d) * s), b.o.Translated(gp_Vec(b.d) * t));
            angle = std::min(a.d.Angle(b.d), kPi - a.d.Angle(b.d));
        }
    } else if (a.kind == Ideal::Plane && b.kind == Ideal::Plane) {
        if (dot > 1 - 1e-12) {
            line = std::make_pair(a.o, foot(b, a.o));
        } else {
            angle = std::min(a.d.Angle(b.d), kPi - a.d.Angle(b.d));
        }
    } else {
        // a line and a plane: apart when parallel, else the line's angle to the plane
        const Ideal &l = a.kind == Ideal::Line ? a : b;
        const Ideal &pl = a.kind == Ideal::Line ? b : a;
        if (std::abs(l.d.Dot(pl.d)) < kParallel) {
            line = a.kind == Ideal::Line ? std::make_pair(l.o, foot(pl, l.o)) : std::make_pair(foot(pl, l.o), l.o);
        } else {
            angle = std::abs(kPi / 2 - l.d.Angle(pl.d));
        }
    }
    if (line) {
        add(rows, name, mm(line->first.Distance(line->second)), line->first, line->second);
    }
    if (angle) {
        add(rows, tr_ui("Angle"), degrees(*angle * 180 / kPi));
    }
    if (line) {
        add_delta(rows, line->first, line->second);
    }
}

// Three points: the distances between them, the angle at the second, the circle through all three.
void three_point_rows(const std::vector<TopoDS_Shape> &picked, std::vector<MeasureRow> &rows) {
    std::vector<gp_Pnt> p;
    for (const TopoDS_Shape &shape : picked) {
        const std::optional<gp_Pnt> at = shape.ShapeType() == TopAbs_VERTEX ? std::optional<gp_Pnt>(BRep_Tool::Pnt(TopoDS::Vertex(shape))) : std::nullopt;
        if (!at) {
            return;   // three of anything but points: nothing
        }
        p.push_back(*at);
    }
    add(rows, tr_ui("Distance 1-2"), mm(p[0].Distance(p[1])), p[0], p[1]);
    add(rows, tr_ui("Distance 2-3"), mm(p[1].Distance(p[2])), p[1], p[2]);
    const gp_Vec a(p[1], p[0]), b(p[1], p[2]);
    if (a.Magnitude() > 1e-9 && b.Magnitude() > 1e-9) {
        add(rows, tr_ui("Angle at 2"), degrees(a.Angle(b) * 180 / kPi));
    }
    // The circle through the three: its centre where the perpendicular bisectors meet in their plane.
    const gp_Vec ab(p[0], p[1]), ac(p[0], p[2]);
    const gp_Vec n = ab.Crossed(ac);
    const double n2 = n.SquareMagnitude();
    if (n2 > 1e-12) {
        const gp_Vec to_centre = (n.Crossed(ab) * ac.SquareMagnitude() + ac.Crossed(n) * ab.SquareMagnitude()) / (2 * n2);
        const gp_Pnt centre = p[0].Translated(to_centre);
        add(rows, tr_ui("Radius through 3 points"), mm(to_centre.Magnitude()), centre, p[1]);
        add(rows, tr_ui("Diameter through 3 points"), mm(2 * to_centre.Magnitude()));
        add_point(rows, "Centre X", "Centre Y", "Centre Z", centre);
    }
}

} // namespace

QString mm(double value) {
    return QStringLiteral("%1 mm").arg(QLocale().toString(std::abs(value) < 5e-4 ? 0.0 : value, 'f', 3));
}

QString degrees(double value) {
    return QStringLiteral("%1°").arg(QLocale().toString(std::abs(value) < 5e-4 ? 0.0 : value, 'f', 3));
}

QString describe(const TopoDS_Shape &shape) {
    switch (shape.ShapeType()) {
    case TopAbs_VERTEX: return tr_ui("Point");
    case TopAbs_EDGE: {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Circle) {
            return tr_ui("Edge (circle, D %1)").arg(mm(2 * curve.Circle().Radius()));
        }
        if (curve.GetType() == GeomAbs_Line) {
            return tr_ui("Edge (line)");
        }
        return tr_ui("Edge (curve)");
    }
    case TopAbs_FACE: {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        switch (surface.GetType()) {
        case GeomAbs_Plane: {
            if (!is_base_plane(shape)) {
                return tr_ui("Face (plane)");
            }
            const gp_Dir n = surface.Plane().Axis().Direction();
            return tr_ui("Base plane %1").arg(std::abs(n.X()) > 0.5 ? QStringLiteral("YZ") : std::abs(n.Y()) > 0.5 ? QStringLiteral("ZX") : QStringLiteral("XY"));
        }
        case GeomAbs_Cylinder: return tr_ui("Face (cylinder, D %1)").arg(mm(2 * surface.Cylinder().Radius()));
        case GeomAbs_Sphere: return tr_ui("Face (sphere, R %1)").arg(mm(surface.Sphere().Radius()));
        case GeomAbs_Cone: return tr_ui("Face (cone)");
        default: return tr_ui("Face");
        }
    }
    default: return tr_ui("Body");
    }
}

std::vector<MeasureRow> measure(const std::vector<TopoDS_Shape> &picked, std::optional<gp_Dir> onto) {
    MeasureOptions options;
    options.onto = onto;
    return measure(picked, options);
}

std::vector<MeasureRow> measure(const std::vector<TopoDS_Shape> &picked, const MeasureOptions &options) {
    // The frame's axes stand for X, Y, Z in everything below.
    g_to_frame = gp_Trsf();
    std::optional<gp_Dir> onto = options.onto;
    if (options.frame) {
        g_to_frame.SetTransformation(*options.frame);
        if (onto) {
            onto = onto->IsParallel(gp::DX(), 1e-9) ? options.frame->XDirection()
                   : onto->IsParallel(gp::DY(), 1e-9) ? options.frame->YDirection() : options.frame->Direction();
        }
    }
    std::vector<MeasureRow> rows;
    if (picked.size() == 1) {
        own_rows(picked[0], rows);
    } else if (picked.size() == 2) {
        const std::optional<Ideal> a = options.ideal ? ideal_of(picked[0]) : std::nullopt;
        const std::optional<Ideal> b = options.ideal ? ideal_of(picked[1]) : std::nullopt;
        if (a && b) {
            ideal_rows(*a, *b, rows);
        } else {
            relation_rows(picked[0], picked[1], rows);
        }
        if (onto) {
            // The relation's line (the centres', else the minimum's) seen in the plane and across it.
            const MeasureRow *line = nullptr;
            for (const MeasureRow &row : rows) {
                if (row.from && row.to && (line == nullptr || row.name == tr_ui("Centre to centre"))) {   // the first line, the centres' before it
                    line = &row;
                    if (row.name == tr_ui("Centre to centre")) {
                        break;
                    }
                }
            }
            if (line != nullptr) {
                const gp_Vec d(*line->from, *line->to);
                const gp_Vec across = gp_Vec(*onto) * d.Dot(gp_Vec(*onto));
                const gp_Pnt flat_to = line->to->Translated(-across);
                add(rows, tr_ui("Projected distance"), mm((d - across).Magnitude()), *line->from, flat_to);
                add(rows, tr_ui("Normal distance"), mm(across.Magnitude()), flat_to, *line->to);
            }
        }
    } else if (picked.size() == 3) {
        three_point_rows(picked, rows);
    }
    return rows;
}

std::vector<MeasureRow> bounding_box(const std::vector<TopoDS_Shape> &shapes, const std::optional<gp_Ax3> &frame,
                                     std::vector<gp_Pnt> *corners) {
    gp_Trsf to_frame;
    if (frame) {
        to_frame.SetTransformation(*frame);
    }
    g_to_frame = gp_Trsf();   // the corners below are given in the frame already
    Bnd_Box box;
    for (const TopoDS_Shape &shape : shapes) {
        if (shape.IsNull()) {
            continue;
        }
        // The shape turned into the frame, its box there exact (optimal, not the tolerance-padded one).
        const bool mesh = is_mesh(shape);   // its triangles are its geometry: turned by place, so that they stay
        const TopoDS_Shape turned = frame ? BRepBuilderAPI_Transform(shape, to_frame, !mesh).Shape() : shape;
        BRepBndLib::AddOptimal(turned, box, mesh, false);
    }
    std::vector<MeasureRow> rows;
    if (box.IsVoid()) {
        return rows;
    }
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    const gp_Trsf back = to_frame.Inverted();
    std::vector<gp_Pnt> all;
    for (int i = 0; i < 8; ++i) {
        all.push_back(gp_Pnt(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0).Transformed(back));
    }
    add(rows, tr_ui("Box X"), mm(x1 - x0), all[0], all[1]);
    add(rows, tr_ui("Box Y"), mm(y1 - y0), all[0], all[2]);
    add(rows, tr_ui("Box Z"), mm(z1 - z0), all[0], all[4]);
    const QString low[3] = {tr_ui("Min X"), tr_ui("Min Y"), tr_ui("Min Z")};
    add_three(rows, low, x0, y0, z0);
    const QString high[3] = {tr_ui("Max X"), tr_ui("Max Y"), tr_ui("Max Z")};
    add_three(rows, high, x1, y1, z1);
    if (corners != nullptr) {
        *corners = all;
    }
    return rows;
}

} // namespace modeleta
