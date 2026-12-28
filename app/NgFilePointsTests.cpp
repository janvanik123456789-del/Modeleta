// SPDX-License-Identifier: MIT
//
// The free points of IGES and STEP text (NgFilePoints.hpp): ctest `file.points`.

#include "NgFilePoints.hpp"

#include <QJsonDocument>
#include <cmath>
#include <cstdio>

using namespace cadcat;

namespace {

int failures = 0;

void check(bool good, const char *what) {
    if (!good) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

bool at(const FilePoint &p, double x, double y, double z) {
    return std::abs(p.at[0] - x) < 1e-9 && std::abs(p.at[1] - y) < 1e-9 && std::abs(p.at[2] - z) < 1e-9;
}

// An IGES line: 72 columns, the section letter, the number.
QByteArray row(const QByteArray &text, char section, int number) {
    return text.leftJustified(72, ' ', true) + section + QByteArray::number(number).rightJustified(7, ' ') + "\r\n";
}

QByteArray field(const QByteArray &text) { return text.rightJustified(8, ' '); }

// The two directory lines of an entity; `status` is the eight digits (the third and fourth: what it belongs to).
QByteArray entry(int type, int data, int matrix, const QByteArray &status, const QByteArray &name, int number) {
    const QByteArray first = field(QByteArray::number(type)) + field(QByteArray::number(data)) + field("0") + field("0") + field("0") + field("0")
                             + field(QByteArray::number(matrix)) + field("0") + status;
    const QByteArray second = field(QByteArray::number(type)) + field("0") + field("0") + field("1") + field("0") + field("") + field("")
                              + name.leftJustified(8, ' ', true) + field("0");
    return row(first, 'D', number) + row(second, 'D', number + 1);
}

QByteArray parameters(const QByteArray &text, int owner, int number) {
    return row(text.leftJustified(64, ' ') + field(QByteArray::number(owner)), 'P', number);
}

void iges() {
    // Inches; the second point is moved by a transformation, the third belongs to another entity.
    QByteArray text = row("start", 'S', 1);
    text += row("1H,,1H;,4HPart,8Hfile.igs,3Hcad,3Hcad,32,75,6,75,15,4HPart,1.0,1,4HINCH,1,0.01,", 'G', 1);
    text += entry(116, 1, 0, "00000001", "Point.1", 1);
    text += entry(116, 2, 7, "00000001", "Point.2", 3);
    text += entry(116, 3, 0, "00010001", "Hidden", 5);
    text += entry(124, 4, 0, "00000000", "", 7);
    text += parameters("116,1.0,2.0D0,3.,0,0,0;", 1, 1);
    text += parameters("116,1.0,0.0,0.0,0,0,0;", 3, 2);
    text += parameters("116,9.0,9.0,9.0,0,0,0;", 5, 3);
    text += parameters("124,0.,-1.,0.,5.,1.,0.,0.,0.,0.,0.,1.,0.;", 7, 4);
    const QVector<FilePoint> points = iges_points_of(text);
    check(points.size() == 2, "two free points");
    if (points.size() == 2) {
        check(points[0].name == QLatin1String("Point.1") && at(points[0], 25.4, 50.8, 76.2), "the first in millimetres");
        check(points[1].name == QLatin1String("Point.2") && at(points[1], 127.0, 25.4, 0.0), "the second transformed");
    }
}

void step() {
    const QString text = QStringLiteral(
        "#1=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n"
        "#10 = CARTESIAN_POINT('Point.1',(0.,0.,0.));\n"
        "#11 = CARTESIAN_POINT ( 'Mike''s', ( 1.5E1, -2., 3. ) ) ;\n"
        "#12 = CARTESIAN_POINT('',(7.,7.,7.));\n"
        "#15 = GEOMETRIC_CURVE_SET('',(#10,#11,#20));\n"
        "#20 = TRIMMED_CURVE('',#21,(#12),(#10),.T.,.CARTESIAN.);\n");
    const QVector<FilePoint> points = step_points_of(text);
    check(points.size() == 2, "the points of the set only");
    if (points.size() == 2) {
        check(points[0].name == QLatin1String("Point.1") && at(points[0], 0, 0, 0), "the first");
        check(points[1].name == QLatin1String("Mike's") && at(points[1], 15, -2, 3), "the quoted name and the numbers");
    }
    check(step_points_of(QStringLiteral("#10=CARTESIAN_POINT('',(1.,2.,3.));")).isEmpty(), "no set, no points");
}

void planes() {
    const QString text = QStringLiteral(
        "#1=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.CENTI.,.METRE.));\n"
        "#30=CARTESIAN_POINT('Axis2P3D Location',(10.,10.,10.));\n"
        "#31=DIRECTION('Axis2P3D Direction',(-0.,0.707106781187,0.707106781187)) ;\n"
        "#32=DIRECTION('Axis2P3D XDirection',(1.,0.,0.)) ;\n"
        "#33=AXIS2_PLACEMENT_3D('Plane Axis2P3D',#30,#31,#32) ;\n"
        "#34=PLANE('Plane.2',#33) ;\n"
        "#35=CONSTRUCTIVE_GEOMETRY_REPRESENTATION('supplemental geometry',(#34),#16) ;\n"
        "#40=AXIS2_PLACEMENT_3D('',#30,$,$);\n"
        "#41=PLANE('a face of a body',#40);\n");
    const QVector<FilePlane> found = step_planes_of(text);
    check(found.size() == 1, "the plane of the supplemental geometry only");
    if (found.size() == 1) {
        const FilePlane &p = found[0];
        check(p.name == QLatin1String("Plane.2"), "its name");
        check(std::abs(p.origin[0] - 100.0) < 1e-9, "its origin in millimetres");
        check(std::abs(p.x_axis[0] - 1.0) < 1e-9, "its x axis");
        check(std::abs(p.y_axis[1] - 0.707106781187) < 1e-9 && std::abs(p.y_axis[2] + 0.707106781187) < 1e-9, "its y axis: normal x x");
    }
}

// The free curves: a line, an arc moved by a transformation, a trimmed spline; in STEP a trimmed circle and a composite.
void curves() {
    QByteArray text = row("start", 'S', 1);
    text += row("1H,,1H;,4HPart,8Hfile.igs,3Hcad,3Hcad,32,75,6,75,15,4HPart,1.0,2,2HMM,1,0.01,", 'G', 1);
    text += entry(110, 1, 0, "00000001", "Line.1", 1);
    text += entry(100, 2, 7, "00000001", "Circle.1", 3);
    text += entry(126, 3, 0, "00000001", "Spline.1", 5);
    text += entry(124, 4, 0, "00000000", "", 7);
    text += entry(110, 5, 0, "00010001", "Hidden", 9);
    text += parameters("110,0.,0.,0.,10.,0.,0.;", 1, 1);
    text += parameters("100,0.,0.,0.,2.,0.,0.,2.;", 3, 2);   // a quarter of a circle of radius 2
    text += parameters("126,1,1,0,0,1,0,0.,0.,1.,1.,1.,1.,0.,0.,0.,8.,0.,0.,0.25,0.75;", 5, 3);
    text += parameters("124,1.,0.,0.,0.,0.,1.,0.,0.,0.,0.,1.,5.;", 7, 4);
    text += parameters("110,0.,0.,0.,1.,0.,0.;", 9, 5);
    const QVector<FileCurve> found = iges_curves_of(text);
    check(found.size() == 3, "three free curves");
    if (found.size() == 3) {
        const QJsonObject arc = found.at(1).pieces.first().toObject();
        check(found.at(0).name == QLatin1String("Line.1") && found.at(0).pieces.first().toObject().value(QStringLiteral("type")).toString() == QLatin1String("line"), "the line");
        check(std::abs(arc.value(QStringLiteral("end")).toDouble() - 1.5707963267948966) < 1e-9 && std::abs(arc.value(QStringLiteral("center")).toArray().at(2).toDouble() - 5.0) < 1e-9
                  && !arc.value(QStringLiteral("closed")).toBool(), "the moved quarter arc");
        const QJsonArray poles = found.at(2).pieces.first().toObject().value(QStringLiteral("poles")).toArray();
        check(poles.size() == 2 && std::abs(poles.at(0).toArray().at(0).toDouble() - 2.0) < 1e-9 && std::abs(poles.at(1).toArray().at(0).toDouble() - 6.0) < 1e-9, "the trimmed spline");
    }
    const QString step_text = QStringLiteral(
        "#1=SI_UNIT(.MILLI.,.METRE.);\n"
        "#10=CARTESIAN_POINT('',(0.,0.,0.));\n#11=DIRECTION('',(0.,0.,1.));\n#12=DIRECTION('',(1.,0.,0.));\n"
        "#13=AXIS2_PLACEMENT_3D('',#10,#11,#12);\n#14=CIRCLE('c',#13,3.);\n"
        "#15=CARTESIAN_POINT('',(3.,0.,0.));\n#16=CARTESIAN_POINT('',(0.,3.,0.));\n"
        "#17=TRIMMED_CURVE('',#14,(#15),(#16),.T.,.CARTESIAN.);\n"
        "#18=COMPOSITE_CURVE_SEGMENT(.DISCONTINUOUS.,.T.,#17);\n#19=COMPOSITE_CURVE('Sketch.1',(#18),.U.);\n"
        "#20=GEOMETRIC_SET('NONE',(#19));\n");
    const QVector<FileCurve> from_step = step_curves_of(step_text);
    check(from_step.size() == 1 && from_step.first().name == QLatin1String("Sketch.1")
              && std::abs(from_step.first().pieces.first().toObject().value(QStringLiteral("end")).toDouble() - 1.5707963267948966) < 1e-9, "the arc of a STEP set");
}

// An assembly: the elements go to the product they belong to; the axis systems of the supplemental geometry.
void parts() {
    const QString text = QStringLiteral(
        "#1=PRODUCT('FRAMES','','',(#90));\n"
        "#2=PRODUCT_DEFINITION_FORMATION_WITH_SPECIFIED_SOURCE(' ',' ',#1,.NOT_KNOWN.);\n"
        "#3=PRODUCT_DEFINITION(' ',' ',#2,#90);\n"
        "#4=PRODUCT_DEFINITION_SHAPE(' ',' ',#3);\n"
        "#5=SHAPE_REPRESENTATION(' ',(#90),#91);\n"
        "#6=SHAPE_DEFINITION_REPRESENTATION(#4,#5);\n"
        "#10=CARTESIAN_POINT('Point.1',(1.,2.,3.));\n"
        "#11=GEOMETRIC_SET('NONE',(#10));\n"
        "#12=GEOMETRICALLY_BOUNDED_SURFACE_SHAPE_REPRESENTATION('NONE',(#11),#91);\n"
        "#13=SHAPE_REPRESENTATION_RELATIONSHIP(' ',' ',#5,#12);\n"
        "#20=CARTESIAN_POINT('',(10.,0.,0.));\n"
        "#21=DIRECTION('',(0.,1.,0.));\n"
        "#22=DIRECTION('',(1.,0.,0.));\n"
        "#23=AXIS2_PLACEMENT_3D('LEHRE',#20,#21,#22);\n"
        "#24=CONSTRUCTIVE_GEOMETRY_REPRESENTATION('supplemental geometry',(#23),#91);\n"
        "#25=CONSTRUCTIVE_GEOMETRY_REPRESENTATION_RELATIONSHIP('supplemental geometry','',#5,#24);\n");
    const QHash<qulonglong, QString> owners = step_owners(text);
    check(owners.value(10) == QLatin1String("FRAMES"), "STEP: a point of a geometric set belongs to its product");
    check(owners.value(23) == QLatin1String("FRAMES"), "STEP: an axis system belongs to its product");
    const QVector<FileFrame> frames = step_frames_of(text);
    check(frames.size() == 1 && frames.first().name == QLatin1String("LEHRE"), "STEP: the axis system is read with its name");
    check(frames.size() == 1 && frames.first().origin[0] == 10.0 && frames.first().z_axis[1] == 1.0 && frames.first().x_axis[0] == 1.0,
          "STEP: the axis system's origin and axes");
    check(step_planes_of(text).isEmpty(), "STEP: an axis system is no plane");
    const QByteArray one = text.toLatin1();
    check(step_without_wire_sets(one) == one, "STEP: a single part goes to the kernel as it is");
    const QByteArray two = one + "#30=PRODUCT('OTHER','','',(#90));\n";
    const QByteArray hidden = step_without_wire_sets(two);
    check(!hidden.contains("#13=") && hidden.contains("#11=GEOMETRIC_SET") && hidden.contains("#25="),
          "STEP: in an assembly the tie to a set of points is left out, nothing else");
}

} // namespace

int main(int argc, char **argv) {
    // With file names: what is read of them, to look at.
    for (int i = 1; i < argc; ++i) {
        const QString path = QString::fromLocal8Bit(argv[i]);
        for (const FileCurve &curve : file_curves(path)) {
            std::printf("%s | %s\n", qPrintable(curve.name), QJsonDocument(curve.pieces).toJson(QJsonDocument::Compact).left(200).constData());
        }
        std::printf("points %d, curves %d\n", int(file_points(path).size()), int(file_curves(path).size()));
    }
    if (argc > 1) {
        return 0;
    }
    parts();
    iges();
    step();
    planes();
    curves();
    std::printf(failures == 0 ? "file points ok\n" : "%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
