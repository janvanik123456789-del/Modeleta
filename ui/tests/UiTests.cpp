// SPDX-License-Identifier: MIT
//
// The new GUI without a window (docs/PROHLIZEC.md, step 1): the tree a file shows, from made-up bodies of an
// assembly and from a real part the kernel builds, saved and opened again; the default layout of the bars.
// ctest `ui.tree`.

#include "Layout.hpp"
#include "Commands.hpp"
#include "Measure.hpp"
#include "Analysis.hpp"
#include "mitcad/SurfaceQuality.hpp"
#include "Section.hpp"
#include "ModelTree.hpp"
#include "NgTreeAnswers.hpp"
#include "NgDocument.hpp"

#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <gp_Ax3.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <TopExp_Explorer.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>

#include <QApplication>
#include <QStandardItemModel>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSet>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        ++failures;
    }
}

QJsonObject command(cadcat::NgDocument &document, const QJsonObject &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(
        document.command(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()))).object();
}


// A plate 40 x 20 x 10 made by the kernel: a rectangle sketched on XY, padded.
void make_plate(cadcat::NgDocument &document) {
    const QString sketch = command(document, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
    command(document, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"},
                       {"a", QJsonArray{0, 0}}, {"b", QJsonArray{40, 20}}});
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
        document.query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString()))).object();
    const QString region = answer.value("regions").toArray().at(0).toObject().value("key").toString();
    command(document, {{"cmd", "add_feature"},
                       {"def", QJsonObject{{"type", "extrude"},
                                           {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                                           {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}},
                                           {"flip", false},
                                           {"operation", "new_body"}}}});
}

// The row of this name, its value; "" when there is none.
QString row(const std::vector<modeleta::MeasureRow> &rows, const char *name) {
    if (qEnvironmentVariableIsSet("MODELETA_TEST_ROWS")) {
        for (const modeleta::MeasureRow &each : rows) {
            std::printf("    [%s] = [%s]\n", each.name.toUtf8().constData(), each.value.toUtf8().constData());
        }
    }
    for (const modeleta::MeasureRow &each : rows) {
        if (each.name == QString::fromUtf8(name)) {
            return each.value;
        }
    }
    return QString();
}

// The planar face of the box whose normal points along `axis` (0 x, 1 y, 2 z), on the side `high` or low.
TopoDS_Shape box_face(const TopoDS_Shape &box, int axis, bool high) {
    for (TopExp_Explorer it(box, TopAbs_FACE); it.More(); it.Next()) {
        BRepAdaptor_Surface surface(TopoDS::Face(it.Current()));
        gp_Dir n = surface.Plane().Axis().Direction();
        if (it.Current().Orientation() == TopAbs_REVERSED) {
            n.Reverse();
        }
        const double c = axis == 0 ? n.X() : axis == 1 ? n.Y() : n.Z();
        if ((high && c > 0.9) || (!high && c < -0.9)) {
            return it.Current();
        }
    }
    return TopoDS_Shape();
}

// The circle on the top of a cylinder.
TopoDS_Shape top_circle(const TopoDS_Shape &cylinder) {
    TopoDS_Shape best;
    double z = -1e18;
    for (TopExp_Explorer it(cylinder, TopAbs_EDGE); it.More(); it.Next()) {
        BRepAdaptor_Curve curve(TopoDS::Edge(it.Current()));
        if (curve.GetType() == GeomAbs_Circle && curve.Circle().Location().Z() > z) {
            z = curve.Circle().Location().Z();
            best = it.Current();
        }
    }
    return best;
}

} // namespace

int main(int argc, char **argv) {
    QApplication application(argc, argv);

    // A real part: made, saved as .mlpart, opened again; its tree is CADCAT's, whole; Hide/Show goes through the kernel.
    {
        QTemporaryDir folder;
        const QString file = QDir(folder.path()).filePath(QStringLiteral("Deska.mlpart"));
        auto made = cadcat::NgDocument::new_part();
        make_plate(*made);
        made->save_as(file.toStdString());
        auto opened = cadcat::NgDocument::open(file.toStdString());
        check(opened != nullptr && !opened->is_product(), "the saved .mlpart opens as a part");
        const std::vector<cadcat::NgBody> bodies = opened ? opened->shown_bodies() : std::vector<cadcat::NgBody>{};
        check(bodies.size() == 1 && bodies[0].shape != nullptr, "the part shows its one body");
        const cadcat::NgTreeNode tree = cadcat::document_tree(*opened, QStringLiteral("Deska"), file);
        const QString text = cadcat::dump_tree(tree);
        std::printf("%s\n", text.toUtf8().constData());
        check(text.contains(QStringLiteral("xy")) || text.contains(QStringLiteral("[datum]")), "the tree has the datums");
        check(text.contains(QStringLiteral("[feature")) && text.contains(QStringLiteral("[part_body")), "the tree has the features and the body");
        QStandardItemModel model;
        QVector<QStandardItem *> closed;
        modeleta::fill_tree(model, tree, closed);
        check(model.rowCount() == 1 && model.index(0, 0).data(modeleta::kKindRole).toString() == QLatin1String("root"), "the model's top row is the part");

        // Hide the body: the kernel hides it, the view shows nothing, the tree greys its row.
        const QString body = QString::fromStdString(bodies[0].uid);
        command(*opened, {{"cmd", "set_body_visible"}, {"uid", body}, {"visible", false}});
        check(opened->shown_bodies().empty(), "a hidden body is not shown");
        check(opened->shown_bodies(true).size() == 1, "the hidden space shows it");
        const QString hidden = cadcat::dump_tree(cadcat::document_tree(*opened, QStringLiteral("Deska"), file));
        check(hidden.contains(QStringLiteral("hidden")), "the tree marks the hidden body");
        command(*opened, {{"cmd", "set_body_visible"}, {"uid", body}, {"visible", true}});
        check(opened->shown_bodies().size() == 1, "shown again");
    }

    // A section: a box 10 x 20 x 30 cut at Z 15 gives its outline, 60 around; it reaches 0 to 30 along Z.
    {
        QLocale::setDefault(QLocale::c());
        const TopoDS_Shape box = BRepPrimAPI_MakeBox(10, 20, 30).Shape();
        const auto [low, high] = modeleta::reach_along({box}, modeleta::normal_of(modeleta::SectionPlane::XY));
        check(std::abs(low) < 1e-6 && std::abs(high - 30) < 1e-6, "the box reaches 0 to 30 along Z");
        modeleta::Section section;
        section.offset = 15;
        const TopoDS_Shape outline = modeleta::section_edges({box}, modeleta::plane_of(section));
        int edges = 0;
        for (TopExp_Explorer it(outline, TopAbs_EDGE); it.More(); it.Next()) {
            ++edges;
        }
        check(edges == 4, "the cut at Z 15 is four edges");
        check(row(modeleta::measure({outline}), "Length").isEmpty(), "the outline is a compound, no single edge");
        section.flip = true;
        check(modeleta::plane_of(section).Axis().Direction().Z() < 0, "flip turns the plane round");
    }

    // The default layout stands the icons where classic CAD has them.
    {
        const modeleta::Layout &classic = modeleta::layout(QString());
        check(classic.id == QLatin1String("classic"), "the default layout is the classic one");
        check(classic.places.value(QStringLiteral("measure")).area == Qt::BottomToolBarArea, "Measure is on a bottom bar");
        check(classic.places.value(QStringLiteral("open")).area == Qt::BottomToolBarArea, "Open is on the bottom Standard bar");
    }

    // The command list: each command once, with a name and one short sentence; the layouts name only commands that are in it.
    {
        const std::vector<modeleta::Command> &all = modeleta::commands();
        QSet<QString> seen;
        bool unique = true, described = true, short_enough = true, named = true;
        for (const modeleta::Command &each : all) {
            unique = unique && !seen.contains(each.id);
            seen.insert(each.id);
            const QString description = modeleta::command_description(each);
            described = described && description.endsWith(QLatin1Char('.')) && !description.contains(QLatin1Char('\n'));
            short_enough = short_enough && description.size() <= 130;
            named = named && !modeleta::command_plain_name(each).trimmed().isEmpty();
        }
        check(all.size() >= 20 && unique, "every command is in the list once");
        check(named && described, "every command has a name and a description of one sentence");
        check(short_enough, "a description is short");
        bool known = true;
        for (const modeleta::Layout &each : modeleta::layouts()) {
            for (auto it = each.places.cbegin(); it != each.places.cend(); ++it) {
                known = known && modeleta::find_command(it.key()) != nullptr;
            }
        }
        check(known, "a layout places only commands of the list");
        // A ribbon names only commands of the list, each group has a caption and a command.
        bool ribbon_known = true, ribbon_whole = true;
        int ribbons = 0;
        for (const modeleta::Layout &each : modeleta::layouts()) {
            ribbons += each.is_ribbon() ? 1 : 0;
            for (const modeleta::RibbonTab &tab : each.ribbon) {
                ribbon_whole = ribbon_whole && !tab.title.isEmpty() && !tab.groups.empty();
                for (const modeleta::RibbonGroup &group : tab.groups) {
                    ribbon_whole = ribbon_whole && !group.title.isEmpty() && !group.commands.empty();
                    for (const QString &id : group.commands) {
                        ribbon_known = ribbon_known && modeleta::find_command(id) != nullptr;
                    }
                }
            }
        }
        check(ribbons == 1 && modeleta::layout(QStringLiteral("ribbon")).is_ribbon(), "the settings offer a ribbon beside the bars");
        check(!modeleta::layout(QString()).is_ribbon(), "the default layout is the bars");
        check(ribbon_known && ribbon_whole, "a ribbon names only commands of the list, and its groups have captions");
        const modeleta::Command *fit = modeleta::find_command(QStringLiteral("fit_all"));
        check(fit != nullptr && modeleta::command_tip(*fit).contains(QLatin1Char('\n')), "the tip has the name and the description");
        const modeleta::Command *measure = modeleta::find_command(QStringLiteral("measure"));
        check(measure != nullptr && modeleta::command_tip(*measure).startsWith(QStringLiteral("Measure (M)")), "the tip shows the key");
    }

    // Measuring: a box 10 x 20 x 30 and two cylinders of radius 5, 40 apart.
    {
        QLocale::setDefault(QLocale::c());
        const TopoDS_Shape box = BRepPrimAPI_MakeBox(10, 20, 30).Shape();
        const std::vector<modeleta::MeasureRow> face = modeleta::measure({box_face(box, 2, true)});
        check(row(face, "Area") == QStringLiteral("200.000 mm²") && row(face, "Perimeter") == QLatin1String("60.000 mm"),
              "a face of the box: area 200, perimeter 60");
        const std::vector<modeleta::MeasureRow> body = modeleta::measure({box});
        check(row(body, "Volume") == QStringLiteral("6000.000 mm³") && row(body, "Size X") == QLatin1String("10.000 mm") && row(body, "Size Z") == QLatin1String("30.000 mm"),
              "the box: volume 6000, size 10 x 20 x 30");
        const std::vector<modeleta::MeasureRow> opposite = modeleta::measure({box_face(box, 0, false), box_face(box, 0, true)});
        check(row(opposite, "Minimum distance") == QLatin1String("10.000 mm"), "two opposite faces: 10 apart");
        check(row(opposite, "Angle") == QStringLiteral("180.000°"), "two opposite faces: their normals 180 degrees apart");
        const std::vector<modeleta::MeasureRow> corner = modeleta::measure({box_face(box, 0, true), box_face(box, 2, true)});
        check(row(corner, "Angle") == QStringLiteral("90.000°") && row(corner, "Minimum distance") == QLatin1String("0.000 mm"),
              "two faces meeting at an edge: 90 degrees, touching");
        check(row(opposite, "Maximum distance") == QLatin1String("37.417 mm"), "two opposite faces: the farthest corners sqrt(10^2+20^2+30^2) apart");

        const TopoDS_Shape left = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 0), gp::DZ()), 5, 10).Shape();
        const TopoDS_Shape right = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(40, 0, 0), gp::DZ()), 5, 10).Shape();
        const std::vector<modeleta::MeasureRow> circle = modeleta::measure({top_circle(left)});
        check(row(circle, "Diameter") == QLatin1String("10.000 mm") && row(circle, "Length") == QLatin1String("31.416 mm"),
              "a circle: diameter 10, length 31.416");
        const std::vector<modeleta::MeasureRow> holes = modeleta::measure({top_circle(left), top_circle(right)});
        check(row(holes, "Centre to centre") == QLatin1String("40.000 mm"), "two circles: centres 40 apart");
        check(row(holes, "Length 1") == QLatin1String("31.416 mm") && row(holes, "Length 2") == QLatin1String("31.416 mm"), "two edges: each one's length too");
        check(row(holes, "Minimum distance") == QLatin1String("30.000 mm") && row(holes, "Maximum distance") == QLatin1String("50.000 mm"),
              "two circles: 30 at the nearest, 50 at the farthest");
        check(row(holes, "dX") == QLatin1String("40.000 mm") && row(holes, "dY") == QLatin1String("0.000 mm"), "two circles: dX 40 between the centres");
        check(row(holes, "Angle").isEmpty(), "two parallel axes: no angle");
        check(modeleta::describe(top_circle(left)) == QLatin1String("Edge (circle, D 10.000 mm)"), "the chip says what a circle is");
        // A length is drawn along its curve: points on the circle, the middle one opposite the start.
        const std::vector<gp_Pnt> &along = circle.front().along;
        check(along.size() > 8 && std::abs(along[along.size() / 2].Distance(along.front()) - 10.0) < 1e-6,
              "a circle's length is drawn along the circle, not across it");

        // Three points: a right angle at the second; the circle through them has its centre in the middle of 1-3.
        const auto vertex = [](double x, double y, double z) { return TopoDS_Shape(BRepBuilderAPI_MakeVertex(gp_Pnt(x, y, z)).Vertex()); };
        const std::vector<modeleta::MeasureRow> corner3 = modeleta::measure({vertex(0, 0, 0), vertex(10, 0, 0), vertex(10, 10, 0)});
        check(row(corner3, "Angle at 2") == QStringLiteral("90.000°"), "three points: 90 degrees at the second");
        check(row(corner3, "Radius through 3 points") == QLatin1String("7.071 mm") && row(corner3, "Centre X") == QLatin1String("5.000 mm"),
              "three points: the circle through them, radius 7.071 about (5, 5)");
        // Projected on XY: two points 3, 4, 5 apart along X, Y, Z.
        const std::vector<modeleta::MeasureRow> projected = modeleta::measure({vertex(0, 0, 0), vertex(3, 4, 5)}, gp::DZ());
        check(row(projected, "Projected distance") == QLatin1String("5.000 mm") && row(projected, "Normal distance") == QLatin1String("5.000 mm"),
              "projected on XY: 5 in the plane, 5 across it");

        // Planes, axes, centres: two holes' axes, a sphere's centre to a face's plane, an axis to a plane.
        const auto side = [](const TopoDS_Shape &solid) {
            for (TopExp_Explorer it(solid, TopAbs_FACE); it.More(); it.Next()) {
                if (BRepAdaptor_Surface(TopoDS::Face(it.Current())).GetType() == GeomAbs_Cylinder) {
                    return it.Current();
                }
            }
            return TopoDS_Shape();
        };
        modeleta::MeasureOptions ideal;
        ideal.ideal = true;
        const std::vector<modeleta::MeasureRow> axes = modeleta::measure({side(left), side(right)}, ideal);
        check(axes.size() >= 1 && axes[0].value == QLatin1String("40.000 mm"),
              "planes, axes, centres: two parallel holes 40 apart axis to axis");
        const TopoDS_Shape ball = BRepPrimAPI_MakeSphere(gp_Pnt(5, 10, 50), 8).Shape();
        TopoDS_Shape sphere_face;
        for (TopExp_Explorer it(ball, TopAbs_FACE); it.More(); it.Next()) {
            sphere_face = it.Current();
        }
        const std::vector<modeleta::MeasureRow> centre_plane = modeleta::measure({sphere_face, box_face(box, 2, true)}, ideal);
        check(!centre_plane.empty() && centre_plane[0].value == QLatin1String("20.000 mm"), "a sphere's centre 20 above the box's top plane");
        const std::vector<modeleta::MeasureRow> real = modeleta::measure({sphere_face, box_face(box, 2, true)});
        check(row(real, "Minimum distance") == QLatin1String("12.000 mm"), "the faces as they are: 12 between the sphere and the top");
        const std::vector<modeleta::MeasureRow> axis_plane = modeleta::measure({side(left), box_face(box, 0, false)}, ideal);
        check(!axis_plane.empty() && axis_plane[0].value == QLatin1String("0.000 mm"), "the hole's axis lies in the box's x 0 plane");

        // An axis system turned 90 degrees about Z: the box 10 x 20 x 30 is 20 x 10 x 30 along its axes, and dX dY swap.
        const gp_Ax3 turned(gp_Pnt(100, 0, 0), gp::DZ(), gp::DY());
        std::vector<gp_Pnt> corners;
        const std::vector<modeleta::MeasureRow> box_rows = modeleta::bounding_box({box}, turned, &corners);
        check(row(box_rows, "Box X") == QLatin1String("20.000 mm") && row(box_rows, "Box Y") == QLatin1String("10.000 mm")
                  && row(box_rows, "Box Z") == QLatin1String("30.000 mm") && corners.size() == 8,
              "the box along a turned axis system: 20 x 10 x 30");
        check(row(box_rows, "Min Y") == QLatin1String("90.000 mm") || row(box_rows, "Max Y") == QLatin1String("100.000 mm"),
              "the box's corners in the axis system's coordinates");
        modeleta::MeasureOptions in_turned;
        in_turned.frame = turned;
        const std::vector<modeleta::MeasureRow> turned_holes = modeleta::measure({top_circle(left), top_circle(right)}, in_turned);
        check(row(turned_holes, "dX") == QLatin1String("0.000 mm") && row(turned_holes, "dY") == QLatin1String("-40.000 mm"),
              "two circles in the turned axis system: 40 along its -Y");
        const std::vector<modeleta::MeasureRow> absolute_box = modeleta::bounding_box({box}, std::nullopt);
        check(row(absolute_box, "Box X") == QLatin1String("10.000 mm"), "the box along the absolute axes: 10 along X");

        // Draft along Z with 1 degree asked: the top leans along (200 mm²), the bottom against (200), the walls too little (1800).
        const modeleta::DraftResult draft = modeleta::draft_analysis({box}, gp::DZ(), 1.0);
        check(std::abs(draft.area_along - 200) < 1e-6 && std::abs(draft.area_against - 200) < 1e-6 && std::abs(draft.area_short - 1800) < 1e-6
                  && draft.objects.size() == 1,
              "draft of the box along Z: top green 200, bottom red 200, walls yellow 1800");
        // The curvature comb on a circle of radius 5: its tightest radius 5, straight edges none.
        const modeleta::CurvatureResult comb = modeleta::curvature_comb({top_circle(left)});
        check(row(comb.rows, "Smallest radius") == QLatin1String("5.000 mm") && comb.objects.size() == 2, "the comb of a circle: radius 5");
        const modeleta::CurvatureResult straight = modeleta::curvature_comb({box_face(box, 2, true)});
        check(straight.objects.empty() && row(straight.rows, "Curvature") == QLatin1String("straight edges only"), "a square face's edges: no comb");

        // Taken from MitCad 0.82 (ui/mitcad): a ball of radius 8 bends 1/8 everywhere, outwards; the box not at all.
        const modeleta::AnalysisResult radius = modeleta::min_radius_analysis({ball}, 10.0);
        check(row(radius.rows, "Smallest radius") == QLatin1String("8.000 mm") && row(radius.rows, "Faces under the limit") == QLatin1String("1"),
              "minimum radius of a ball R 8: 8, its face under a 10 mm limit");
        check(row(modeleta::min_radius_analysis({box}, 0).rows, "Smallest radius") == QLatin1String("no face bends"), "minimum radius of a box: none");
        const modeleta::mitcad::SurfaceSamples samples = modeleta::mitcad::surface_samples(ball, 0.01, 0.2);
        const modeleta::mitcad::CurvatureValues mean = modeleta::mitcad::curvature_values(samples, modeleta::mitcad::CurvatureKind::Mean);
        check(mean.min && mean.max && std::abs(mean.min->first - 0.125) < 1e-6 && std::abs(mean.max->first - 0.125) < 1e-6,
              "curvature map of a ball R 8: mean curvature 1/8 everywhere, outwards");
        const modeleta::mitcad::ZebraStripes stripes = modeleta::mitcad::zebra(samples, gp_Vec(0, 0, 1), 12, 0.5);
        check(std::abs(stripes.dark_area + stripes.light_area - 4 * 3.14159265358979 * 64) < 4 * 3.14159265358979 * 64 * 0.01
                  && std::abs(stripes.dark_area - stripes.light_area) < stripes.dark_area * 0.1,
              "zebra on a ball: the stripes cover it, dark and light about half each");
        check(!modeleta::isocurve_analysis({ball}, 5).objects.empty(), "isocurves of a ball are drawn");
    }

    std::printf("%s\n", failures == 0 ? "all passed" : "FAILED");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
