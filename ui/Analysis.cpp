// SPDX-License-Identifier: MIT
#include "Analysis.hpp"

#include "mitcad/SurfaceQuality.hpp"

#include <Graphic3d_ShaderProgram.hxx>
#include <Graphic3d_ShaderObject.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <AIS_DisplayMode.hxx>
#include <TCollection_AsciiString.hxx>
#include <AIS_Point.hxx>
#include <AIS_Shape.hxx>
#include <Geom_CartesianPoint.hxx>
#include <Prs3d_PointAspect.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <AIS_Triangulation.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepLProp_CLProps.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <Poly_Triangulation.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Quantity_Color.hxx>
#include <TColStd_HArray1OfInteger.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

#include <QCoreApplication>
#include <QLocale>

#include <algorithm>
#include <cmath>

namespace modeleta {

namespace {

constexpr double kPi = 3.14159265358979323846;

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

// The three colours of the draft analysis.
const Quantity_Color kAlong(0.30, 0.69, 0.31, Quantity_TOC_sRGB);     // green
const Quantity_Color kShort(0.98, 0.80, 0.08, Quantity_TOC_sRGB);     // yellow
const Quantity_Color kAgainst(0.90, 0.22, 0.21, Quantity_TOC_sRGB);   // red

// A mesh with a colour per node, drawn as it is (AIS_Triangulation reads a node's colour as alpha << 24 | blue << 16 |
// green << 8 | red, sRGB bytes); white and matt underneath so that the nodes' colours are what shows.
Handle(AIS_InteractiveObject) coloured_mesh(const std::vector<gp_Pnt> &nodes, const std::vector<std::array<int, 3>> &triangles,
                                            const std::vector<Quantity_Color> &colours) {
    Handle(Poly_Triangulation) mesh = new Poly_Triangulation(int(nodes.size()), int(triangles.size()), false);
    for (int i = 0; i < int(nodes.size()); ++i) {
        mesh->SetNode(i + 1, nodes[i]);
    }
    for (int t = 0; t < int(triangles.size()); ++t) {
        mesh->SetTriangle(t + 1, Poly_Triangle(triangles[t][0] + 1, triangles[t][1] + 1, triangles[t][2] + 1));
    }
    Handle(TColStd_HArray1OfInteger) argb = new TColStd_HArray1OfInteger(1, int(colours.size()));
    for (int i = 0; i < int(colours.size()); ++i) {
        double r, g, b;
        colours[i].Values(r, g, b, Quantity_TOC_sRGB);
        const unsigned int value = (255u << 24) | (unsigned(std::lround(b * 255)) << 16) | (unsigned(std::lround(g * 255)) << 8)
                                   | unsigned(std::lround(r * 255));
        argb->SetValue(i + 1, int(value));
    }
    Handle(AIS_Triangulation) object = new AIS_Triangulation(mesh);
    Graphic3d_MaterialAspect matt(Graphic3d_NameOfMaterial_UserDefined);
    matt.SetColor(Quantity_NOC_WHITE);
    matt.SetSpecularColor(Quantity_Color(0.1, 0.1, 0.1, Quantity_TOC_RGB));
    object->SetMaterial(matt);
    object->SetColor(Quantity_NOC_WHITE);
    object->SetColors(argb);
    return object;
}

// The mesh deviation for the surface analyses: fine against the bodies' size.
double deviation_for(const std::vector<TopoDS_Shape> &shapes) {
    Bnd_Box box;
    for (const TopoDS_Shape &shape : shapes) {
        if (!shape.IsNull()) {
            BRepBndLib::Add(shape, box);
        }
    }
    const double size = box.IsVoid() ? 100.0 : std::sqrt(box.SquareExtent());
    return std::max(size / 1500.0, 0.002);
}

QString area_text(double value) {
    return QStringLiteral("%1 mm²").arg(QLocale().toString(value, 'f', 1));
}

// A curvature in words: "0.0250 1/mm (R 40.000 mm)" for one in 1/mm that is not zero.
QString curvature_text(double value, bool gaussian) {
    const QString number = QLocale().toString(value, 'g', 4);
    if (gaussian) {
        return QStringLiteral("%1 1/mm²").arg(number);
    }
    return value != 0.0 && std::isfinite(value) ? QStringLiteral("%1 1/mm (R %2)").arg(number, mm(1.0 / std::abs(value)))
                                               : QStringLiteral("%1 1/mm").arg(number);
}

// MitCad's curvature scale: flat grey at zero, shading to blue (hollow) or magenta (bulging) at the limit either way.
const Quantity_Color kHollow(0x33 / 255.0, 0x66 / 255.0, 0xb3 / 255.0, Quantity_TOC_sRGB);
const Quantity_Color kFlatGrey(0xb0 / 255.0, 0xb4 / 255.0, 0xba / 255.0, Quantity_TOC_sRGB);
const Quantity_Color kBulging(0xc2 / 255.0, 0x40 / 255.0, 0x8f / 255.0, Quantity_TOC_sRGB);

Quantity_Color curvature_colour(std::optional<double> value, double limit) {
    if (!value || !std::isfinite(*value) || !(limit > 0.0)) {
        return kFlatGrey;
    }
    const double t = std::clamp(std::abs(*value) / limit, 0.0, 1.0);
    const Quantity_Color &end = *value < 0.0 ? kHollow : kBulging;
    double r0, g0, b0, r1, g1, b1;
    kFlatGrey.Values(r0, g0, b0, Quantity_TOC_sRGB);
    end.Values(r1, g1, b1, Quantity_TOC_sRGB);
    return Quantity_Color(r0 + (r1 - r0) * t, g0 + (g1 - g0) * t, b0 + (b1 - b0) * t, Quantity_TOC_sRGB);
}

} // namespace

DraftResult draft_analysis(const std::vector<TopoDS_Shape> &shapes, const gp_Dir &pull, double angle) {
    DraftResult result;
    const double limit = std::sin(angle * kPi / 180.0);
    for (const TopoDS_Shape &shape : shapes) {
        if (shape.IsNull()) {
            continue;
        }
        // A fine enough mesh for the colours to follow curved faces: a deflection from the body's size.
        Bnd_Box box;
        BRepBndLib::Add(shape, box);
        const double size = box.IsVoid() ? 100.0 : std::sqrt(box.SquareExtent());
        BRepMesh_IncrementalMesh(shape, std::max(size / 800.0, 0.005), false, 0.2, true);
        std::vector<gp_Pnt> nodes;
        std::vector<Quantity_Color> colours;
        std::vector<std::array<int, 3>> triangles;
        for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next()) {
            const TopoDS_Face face = TopoDS::Face(faces.Current());
            TopLoc_Location where;
            const Handle(Poly_Triangulation) mesh = BRep_Tool::Triangulation(face, where);
            if (mesh.IsNull()) {
                continue;
            }
            const gp_Trsf place = where.Transformation();
            const bool reversed = face.Orientation() == TopAbs_REVERSED;
            // The surface's own normal at each node (outward: BRepGProp_Face turns it with the face, in the face's place).
            const BRepGProp_Face surface(face);
            const int base = int(nodes.size());
            std::vector<double> leans;   // each node's sine of its lean along the pull
            for (int i = 1; i <= mesh->NbNodes(); ++i) {
                nodes.push_back(mesh->Node(i).Transformed(place));
                double lean = 0;
                if (mesh->HasUVNodes()) {
                    const gp_Pnt2d uv = mesh->UVNode(i);
                    gp_Pnt at;
                    gp_Vec normal;
                    surface.Normal(uv.X(), uv.Y(), at, normal);
                    if (normal.Magnitude() > 1e-12) {
                        lean = normal.Normalized().Dot(gp_Vec(pull));
                    }
                }
                leans.push_back(lean);
                colours.push_back(lean >= limit ? kAlong : lean <= -limit ? kAgainst : kShort);
            }
            for (int t = 1; t <= mesh->NbTriangles(); ++t) {
                int a, b, c;
                mesh->Triangle(t).Get(a, b, c);
                if (reversed) {
                    std::swap(b, c);
                }
                triangles.push_back({base + a, base + b, base + c});
                // its area to the class of its middle
                const gp_Pnt &pa = nodes[base + a - 1], &pb = nodes[base + b - 1], &pc = nodes[base + c - 1];
                const double area = gp_Vec(pa, pb).Crossed(gp_Vec(pa, pc)).Magnitude() / 2;
                const double lean = (leans[a - 1] + leans[b - 1] + leans[c - 1]) / 3;
                (lean >= limit ? result.area_along : lean <= -limit ? result.area_against : result.area_short) += area;
            }
        }
        if (triangles.empty()) {
            continue;
        }
        // One mesh for the body, a colour per node (the view blends them across each triangle).
        Handle(Poly_Triangulation) merged = new Poly_Triangulation(int(nodes.size()), int(triangles.size()), false);
        for (int i = 0; i < int(nodes.size()); ++i) {
            merged->SetNode(i + 1, nodes[i]);
        }
        for (int t = 0; t < int(triangles.size()); ++t) {
            merged->SetTriangle(t + 1, Poly_Triangle(triangles[t][0], triangles[t][1], triangles[t][2]));
        }
        Handle(TColStd_HArray1OfInteger) argb = new TColStd_HArray1OfInteger(1, int(colours.size()));
        for (int i = 0; i < int(colours.size()); ++i) {
            // AIS_Triangulation reads a node's colour as alpha << 24 | blue << 16 | green << 8 | red (sRGB bytes).
            const NCollection_Vec3<float> rgb = colours[i].Rgb();
            Quantity_Color srgb = colours[i];
            double r, g, bl;
            srgb.Values(r, g, bl, Quantity_TOC_sRGB);
            (void)rgb;
            const unsigned int value = (255u << 24) | (unsigned(std::lround(bl * 255)) << 16) | (unsigned(std::lround(g * 255)) << 8)
                                       | unsigned(std::lround(r * 255));
            argb->SetValue(i + 1, int(value));
        }
        Handle(AIS_Triangulation) coloured = new AIS_Triangulation(merged);
        // White and matt underneath, so that the nodes' colours are what shows (the material tints them otherwise).
        Graphic3d_MaterialAspect matt(Graphic3d_NameOfMaterial_UserDefined);
        matt.SetColor(Quantity_NOC_WHITE);
        matt.SetSpecularColor(Quantity_Color(0.1, 0.1, 0.1, Quantity_TOC_RGB));
        coloured->SetMaterial(matt);
        coloured->SetColor(Quantity_NOC_WHITE);
        coloured->SetColors(argb);
        result.objects.push_back(coloured);
    }
    return result;
}

CurvatureResult curvature_comb(const std::vector<TopoDS_Shape> &shapes, double scale) {
    CurvatureResult result;
    TopTools_IndexedMapOfShape edges;
    for (const TopoDS_Shape &shape : shapes) {
        if (!shape.IsNull()) {
            TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        }
    }
    // Every edge sampled: where it is, which way its curvature points, how strong it is.
    struct Sample {
        gp_Pnt at;
        gp_Vec spine;   // from the curve outwards, as long as the curvature (1/mm)
    };
    std::vector<std::vector<Sample>> combs;
    double strongest = 0;
    gp_Pnt strongest_at;
    Bnd_Box extent;
    for (int e = 1; e <= edges.Extent(); ++e) {
        const TopoDS_Edge edge = TopoDS::Edge(edges(e));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        BRepBndLib::Add(edge, extent);
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() == GeomAbs_Line) {
            continue;   // straight: no curvature, no comb
        }
        const int count = 80;
        std::vector<Sample> comb;
        for (int i = 0; i <= count; ++i) {
            const double u = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / count;
            BRepLProp_CLProps props(curve, u, 2, 1e-7);
            Sample sample;
            sample.at = props.Value();
            if (props.IsTangentDefined()) {
                const double k = props.Curvature();
                if (k > 1e-9) {
                    gp_Dir normal;
                    props.Normal(normal);   // towards the centre of curvature
                    sample.spine = -gp_Vec(normal) * k;
                    if (k > strongest) {
                        strongest = k;
                        strongest_at = sample.at;
                    }
                }
            }
            comb.push_back(sample);
        }
        combs.push_back(comb);
    }
    if (strongest <= 0) {
        result.rows.push_back({tr_ui("Curvature"), tr_ui("straight edges only"), std::nullopt, std::nullopt});
        return result;
    }
    if (scale <= 0) {
        const double size = extent.IsVoid() ? 100.0 : std::sqrt(extent.SquareExtent());
        scale = 0.2 * size / strongest;
    }
    TopoDS_Compound spines, tips;
    BRep_Builder builder;
    builder.MakeCompound(spines);
    builder.MakeCompound(tips);
    for (const std::vector<Sample> &comb : combs) {
        BRepBuilderAPI_MakePolygon envelope;
        for (const Sample &sample : comb) {
            const gp_Pnt tip = sample.at.Translated(sample.spine * scale);
            if (sample.at.Distance(tip) > 1e-6) {
                builder.Add(spines, BRepBuilderAPI_MakeEdge(sample.at, tip).Edge());
            }
            envelope.Add(tip);
        }
        if (envelope.IsDone()) {
            builder.Add(tips, envelope.Wire());
        }
    }
    const Handle(AIS_Shape) spine_lines = new AIS_Shape(spines);
    spine_lines->SetColor(Quantity_Color(0.55, 0.36, 0.96, Quantity_TOC_sRGB));   // #8B5CF6
    spine_lines->SetWidth(1.0);
    spine_lines->SetZLayer(Graphic3d_ZLayerId_Topmost);   // the comb stands off the edges: over everything
    result.objects.push_back(spine_lines);
    const Handle(AIS_Shape) envelope_line = new AIS_Shape(tips);
    envelope_line->SetColor(Quantity_Color(0.52, 0.80, 0.09, Quantity_TOC_sRGB));   // #84CC16
    envelope_line->SetWidth(2.0);
    envelope_line->SetZLayer(Graphic3d_ZLayerId_Topmost);
    result.objects.push_back(envelope_line);
    result.rows.push_back({tr_ui("Smallest radius"), mm(1.0 / strongest), strongest_at, strongest_at});
    result.rows.push_back({tr_ui("Largest curvature"), QStringLiteral("%1 1/mm").arg(QLocale().toString(strongest, 'f', 5)), std::nullopt, std::nullopt});
    return result;
}

namespace {

// Zebra with a mirror's gloss: the dark stripes are the zebra's own (equal angles of the normal to `direction`, `stripes`
// over the half turn); between them the surface is polished and reflects a studio that stands still around the viewer,
// sky over ground with a sharp horizon. The stripes are worked out point by point, so their borders stay sharp.
Handle(Graphic3d_ShaderProgram) zebra_program(const gp_Dir &direction, int stripes) {
    const char *vertex = R"(
THE_SHADER_OUT vec3 vNormal;
THE_SHADER_OUT vec3 vModelNormal;
THE_SHADER_OUT vec3 vPosition;
THE_SHADER_OUT vec2 vScreen;
void main() {
    vec4 at = occWorldViewMatrix * occModelWorldMatrix * occVertex;
    vPosition = at.xyz;
    vModelNormal = mat3(occModelWorldMatrixInverseTranspose) * occNormal;
    vNormal = mat3(occWorldViewMatrix) * vModelNormal;
    gl_Position = occProjectionMatrix * at;
    vScreen = gl_Position.xy / gl_Position.w;
})";
    const char *fragment = R"(
THE_SHADER_IN vec3 vNormal;
THE_SHADER_IN vec3 vModelNormal;
THE_SHADER_IN vec3 vPosition;
THE_SHADER_IN vec2 vScreen;
void main() {
    vec3 toEye = occProjectionMatrix[3][3] == 1.0 ? normalize(vec3(-0.55 * vScreen, 1.0)) : normalize(-vPosition);
    vec3 n = normalize(vNormal);
    if (dot(n, toEye) < 0.0) { n = -n; }
    vec3 r = reflect(-toEye, n);
    vec3 ground = mix(vec3(0.20, 0.18, 0.17), vec3(0.62, 0.58, 0.54), smoothstep(-1.0, 0.0, r.y));
    vec3 sky = mix(vec3(0.99, 0.99, 1.0), vec3(0.45, 0.62, 0.88), smoothstep(0.0, 0.9, r.y));
    vec3 seen = mix(ground, sky, smoothstep(-0.015, 0.015, r.y));
    float glint = pow(max(dot(r, normalize(vec3(-0.35, 0.55, 0.75))), 0.0), 60.0);
    seen = mix(seen, vec3(1.0), glint);

    float along = acos(clamp(dot(normalize(vModelNormal), DIRECTION), -1.0, 1.0)) * STRIPES / 3.14159265;
    float edge = max(fwidth(along), 0.001);
    float at = fract(along);
    // dark over the first half of each stripe
    float dark = smoothstep(0.0, edge, at) * (1.0 - smoothstep(0.5 - edge, 0.5 + edge, at)) + (1.0 - smoothstep(0.0, edge, at)) * 0.5;
    occSetFragColor(vec4(mix(seen, vec3(0.012, 0.015, 0.019), dark), 1.0));
})";
    const QString head = QStringLiteral("#define STRIPES %1.0\n#define DIRECTION vec3(%2, %3, %4)\n")
                             .arg(stripes)
                             .arg(direction.X(), 0, 'f', 8)
                             .arg(direction.Y(), 0, 'f', 8)
                             .arg(direction.Z(), 0, 'f', 8);
    const Handle(Graphic3d_ShaderProgram) program = new Graphic3d_ShaderProgram();
    program->AttachShader(Graphic3d_ShaderObject::CreateFromSource(Graphic3d_TOS_VERTEX, vertex));
    program->AttachShader(Graphic3d_ShaderObject::CreateFromSource(Graphic3d_TOS_FRAGMENT, TCollection_AsciiString((head.toStdString() + fragment).c_str())));
    return program;
}

}   // namespace

AnalysisResult zebra_analysis(const std::vector<TopoDS_Shape> &shapes, const gp_Dir &direction, int stripes) {
    AnalysisResult result;
    const Handle(Graphic3d_ShaderProgram) program = zebra_program(direction, std::max(1, stripes));
    const double deviation = deviation_for(shapes);
    for (const TopoDS_Shape &shape : shapes) {
        if (shape.IsNull()) {
            continue;
        }
        BRepMesh_IncrementalMesh(shape, deviation / 2.0, false, 0.08, true);   // fine, so the stripes run smooth
        const Handle(AIS_Shape) polished = new AIS_Shape(shape);
        const Handle(Prs3d_ShadingAspect) gloss = new Prs3d_ShadingAspect();
        gloss->Aspect()->SetShaderProgram(program);
        polished->Attributes()->SetShadingAspect(gloss);
        polished->Attributes()->SetAutoTriangulation(false);
        polished->SetDisplayMode(AIS_Shaded);
        result.objects.push_back(polished);
    }
    return result;
}

AnalysisResult curvature_map(const std::vector<TopoDS_Shape> &shapes, int kind, double limit) {
    AnalysisResult result;
    const double deviation = deviation_for(shapes);
    const mitcad::CurvatureKind kinds[4] = {mitcad::CurvatureKind::Gaussian, mitcad::CurvatureKind::Mean, mitcad::CurvatureKind::Maximum,
                                            mitcad::CurvatureKind::Minimum};
    const mitcad::CurvatureKind chosen = kinds[std::clamp(kind, 0, 3)];
    // All the bodies first: one scale for them all.
    std::vector<std::pair<mitcad::SurfaceSamples, mitcad::CurvatureValues>> all;
    std::optional<std::pair<double, gp_Pnt>> low, high;
    for (const TopoDS_Shape &shape : shapes) {
        mitcad::SurfaceSamples samples = mitcad::surface_samples(shape, deviation, 0.2);
        mitcad::CurvatureValues values = mitcad::curvature_values(samples, chosen);
        if (values.min && (!low || values.min->first < low->first)) {
            low = values.min;
        }
        if (values.max && (!high || values.max->first > high->first)) {
            high = values.max;
        }
        all.emplace_back(std::move(samples), std::move(values));
    }
    const double reach = limit > 0 ? limit
                                   : mitcad::automatic_limit(low ? std::optional<double>(low->first) : std::nullopt,
                                                             high ? std::optional<double>(high->first) : std::nullopt);
    for (const auto &[samples, values] : all) {
        std::vector<Quantity_Color> colours;
        colours.reserve(values.values.size());
        for (const std::optional<double> &value : values.values) {
            colours.push_back(curvature_colour(value, reach));
        }
        if (!samples.triangles.empty()) {
            result.objects.push_back(coloured_mesh(samples.vertices, samples.triangles, colours));
        }
    }
    const bool gaussian = chosen == mitcad::CurvatureKind::Gaussian;
    if (low) {
        result.rows.push_back({tr_ui("Lowest"), curvature_text(low->first, gaussian), low->second, low->second});
    }
    if (high) {
        result.rows.push_back({tr_ui("Highest"), curvature_text(high->first, gaussian), high->second, high->second});
    }
    result.rows.push_back({tr_ui("Scale to"), curvature_text(reach, gaussian), std::nullopt, std::nullopt});
    return result;
}

AnalysisResult isocurve_analysis(const std::vector<TopoDS_Shape> &shapes, int count) {
    AnalysisResult result;
    const double deviation = deviation_for(shapes);
    std::vector<mitcad::IsoCurve> curves;
    double reach = 0;
    for (const TopoDS_Shape &shape : shapes) {
        for (mitcad::IsoCurve &curve : mitcad::face_isocurves(shape, std::max(1, count), deviation)) {
            for (const double k : curve.curvatures) {
                if (std::isfinite(k)) {
                    reach = std::max(reach, std::abs(k));
                }
            }
            curves.push_back(std::move(curve));
        }
    }
    // Each curve's pieces between points in the colour of the curvature there, grouped in a few colour steps.
    constexpr int kSteps = 9;
    std::vector<TopoDS_Compound> groups(kSteps);
    BRep_Builder builder;
    for (TopoDS_Compound &group : groups) {
        builder.MakeCompound(group);
    }
    int pieces = 0;
    for (const mitcad::IsoCurve &curve : curves) {
        for (std::size_t i = 1; i < curve.points.size(); ++i) {
            if (curve.points[i - 1].Distance(curve.points[i]) < 1e-9) {
                continue;
            }
            const double k = 0.5 * (curve.curvatures[i - 1] + curve.curvatures[i]);
            const double t = reach > 0 && std::isfinite(k) ? std::clamp(k / reach, -1.0, 1.0) : 0.0;
            const int step = std::clamp(int(std::lround((t + 1.0) / 2.0 * (kSteps - 1))), 0, kSteps - 1);
            builder.Add(groups[step], BRepBuilderAPI_MakeEdge(curve.points[i - 1], curve.points[i]).Edge());
            ++pieces;
        }
    }
    for (int step = 0; step < kSteps; ++step) {
        const double t = double(step) / (kSteps - 1) * 2.0 - 1.0;   // -1 hollow to +1 bulging
        const Handle(AIS_Shape) lines = new AIS_Shape(groups[step]);
        lines->SetColor(t == 0.0 ? Quantity_Color(0.25, 0.27, 0.30, Quantity_TOC_sRGB) : curvature_colour(t, 1.0));
        lines->SetWidth(1.5);
        result.objects.push_back(lines);
    }
    result.rows.push_back({tr_ui("Isocurves"), QString::number(curves.size()), std::nullopt, std::nullopt});
    if (reach > 0) {
        result.rows.push_back({tr_ui("Largest curvature along them"), curvature_text(reach, false), std::nullopt, std::nullopt});
    }
    (void)pieces;
    return result;
}

AnalysisResult min_radius_analysis(const std::vector<TopoDS_Shape> &shapes, double limit) {
    AnalysisResult result;
    double strongest = 0;
    gp_Pnt where;
    int under = 0;
    double under_area = 0;
    TopoDS_Compound tight;
    BRep_Builder builder;
    builder.MakeCompound(tight);
    for (const TopoDS_Shape &shape : shapes) {
        for (const mitcad::FaceCurvature &face : mitcad::face_curvatures(shape)) {
            if (face.curvature > strongest) {
                strongest = face.curvature;
                where = face.at;
            }
            if (limit > 0 && face.curvature > 0 && 1.0 / face.curvature < limit) {
                ++under;
                GProp_GProps props;
                BRepGProp::SurfaceProperties(face.face, props);
                under_area += props.Mass();
                builder.Add(tight, face.face);
            }
        }
    }
    if (strongest <= 0) {
        result.rows.push_back({tr_ui("Smallest radius"), tr_ui("no face bends"), std::nullopt, std::nullopt});
        return result;
    }
    result.rows.push_back({tr_ui("Smallest radius"), mm(1.0 / strongest), where, where});
    // Its place: a dot over everything.
    const Handle(AIS_Point) dot = new AIS_Point(new Geom_CartesianPoint(where));
    dot->SetColor(kAgainst);
    dot->SetMarker(Aspect_TOM_BALL);
    dot->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, kAgainst, 4.0));
    dot->SetZLayer(Graphic3d_ZLayerId_Topmost);
    result.objects.push_back(dot);
    if (limit > 0) {
        result.rows.push_back({tr_ui("Faces under the limit"), QString::number(under), std::nullopt, std::nullopt});
        result.rows.push_back({tr_ui("Their area"), area_text(under_area), std::nullopt, std::nullopt});
        if (under > 0) {
            const Handle(AIS_Shape) faces = new AIS_Shape(tight);
            faces->SetColor(kAgainst);
            faces->SetDisplayMode(AIS_Shaded);
            result.objects.push_back(faces);
        }
    }
    return result;
}

} // namespace modeleta
