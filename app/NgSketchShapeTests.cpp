// SPDX-License-Identifier: MIT
//
// Which sketch elements are drawn blue (shape defined, place free), run on real kernel sketches without a window
// (app/NgSketchShape.hpp). ctest `sketch.states`. Each shape that was once drawn wrongly gets its case here.

#include "NgDocument.hpp"
#include "NgSketchShape.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

QJsonObject command(cadcat::NgDocument &document, const char *json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.command(json))).object();
}

QJsonObject read(cadcat::NgDocument &document) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query": "sketch", "uid": "F1"})"))).object();
}

// A new part with an empty sketch F1 on the xy plane.
std::unique_ptr<cadcat::NgDocument> sketch_part() {
    auto document = cadcat::NgDocument::new_part();
    command(*document, R"({"cmd": "sketch.create", "plane": "xy"})");
    return document;
}

QString listing(const QSet<QString> &set) {
    QStringList ids(set.begin(), set.end());
    ids.sort();
    return ids.join(QLatin1Char(' '));
}

// The ids that are blue in the sketch now.
QSet<QString> blue(cadcat::NgDocument &document) {
    return cadcat::sketch_shape(document, QStringLiteral("F1"), read(document)).defined;
}

void expect_blue(cadcat::NgDocument &document, const QStringList &wanted, const QStringList &not_wanted, const char *what) {
    const QSet<QString> got = blue(document);
    for (const QString &id : wanted) {
        if (!got.contains(id)) {
            std::printf("FAIL %s: %s should be blue (blue: %s)\n", what, id.toUtf8().constData(), listing(got).toUtf8().constData());
            ++failures;
        }
    }
    for (const QString &id : not_wanted) {
        if (got.contains(id)) {
            std::printf("FAIL %s: %s should not be blue (blue: %s)\n", what, id.toUtf8().constData(), listing(got).toUtf8().constData());
            ++failures;
        }
    }
}

} // namespace

int main() {
    const QStringList sides = {QStringLiteral("c1"), QStringLiteral("c2"), QStringLiteral("c3"), QStringLiteral("c4")};
    try {
        {
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [10, 10], "b": [110, 70]})");
            expect_blue(*document, {}, sides, "a free rectangle has nothing defined");

            command(*document, R"({"cmd": "sketch.add_dimension", "sketch": "F1", "dimension": {"type": "length", "line": "c1"}, "value": 100})");
            expect_blue(*document, {QStringLiteral("c1")}, {QStringLiteral("c2"), QStringLiteral("c4")},
                        "a rectangle with only its width has a free height");

            command(*document, R"({"cmd": "sketch.add_dimension", "sketch": "F1", "dimension": {"type": "length", "line": "c2"}, "value": 60})");
            expect_blue(*document, sides, {}, "a rectangle with width and height has its shape defined");
        }
        {
            // The rounded corner with only its radius set: the sides keep a free width and height, so they are not blue.
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [10, 10], "b": [110, 70]})");
            command(*document, R"({"cmd": "sketch.fillet", "sketch": "F1", "a": "c1", "b": "c4", "radius": 20})");
            expect_blue(*document, {QStringLiteral("c9")}, sides, "a rounded rectangle with only R has its sides free");
        }
        {
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.circle", "sketch": "F1", "mode": "center", "center": [50, 50], "radius": 20})");
            expect_blue(*document, {}, {QStringLiteral("c1")}, "a circle with a free radius");

            command(*document, R"({"cmd": "sketch.add_dimension", "sketch": "F1", "dimension": {"type": "radius", "curve": "c1"}, "value": 20})");
            expect_blue(*document, {QStringLiteral("c1")}, {}, "a circle with its radius has its shape defined");
        }
        {
            // What the Select tool's Coincident asks of the kernel (reported as not working): the origin held to a
            // corner of the sketch, whichever of the two was picked first.
            for (const bool origin_first : {true, false}) {
                auto document = sketch_part();
                command(*document, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [10, 10], "b": [110, 70]})");
                const QString origin = command(*document, R"({"cmd": "sketch.axis", "sketch": "F1", "axis": "origin"})")
                                           .value(QStringLiteral("entity")).toString();
                const QString corner = QStringLiteral("p5");
                const QByteArray row =
                    QStringLiteral(R"({"cmd": "sketch.add_constraint", "sketch": "F1", "constraint": {"type": "coincident", "point": "%1", "entity": "%2"}})")
                        .arg(origin_first ? origin : corner, origin_first ? corner : origin).toUtf8();
                command(*document, row.constData());
                bool held = false;
                for (const QJsonValue &value : read(*document).value(QStringLiteral("entities")).toArray()) {
                    const QJsonObject entity = value.toObject();
                    const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
                    if (entity.value(QStringLiteral("id")).toString() == corner && at.size() == 2) {
                        held = std::abs(at.at(0).toDouble()) < 1e-6 && std::abs(at.at(1).toDouble()) < 1e-6;
                    }
                }
                if (!held) {
                    std::printf("FAIL the origin held to a corner (%s first): the corner did not move to it\n",
                                origin_first ? "origin" : "corner");
                    ++failures;
                }
            }
        }
        {
            // A circle's centre: held to a side of the sketch, and dimensioned from it (point to line).
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [10, 10], "b": [110, 70]})");
            command(*document, R"({"cmd": "sketch.circle", "sketch": "F1", "mode": "center", "center": [50, 40], "radius": 5})");
            QString centre;
            for (const QJsonValue &value : read(*document).value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                if (entity.value(QStringLiteral("type")).toString() == QLatin1String("circle")) {
                    centre = entity.value(QStringLiteral("center")).toString();
                }
            }
            const QByteArray distance =
                QStringLiteral(R"({"cmd": "sketch.add_dimension", "sketch": "F1", "dimension": {"type": "point_line_distance", "point": "%1", "line": "c1"}, "value": 25})")
                    .arg(centre).toUtf8();
            command(*document, distance.constData());
            const QByteArray onto =
                QStringLiteral(R"({"cmd": "sketch.add_constraint", "sketch": "F1", "constraint": {"type": "coincident", "point": "%1", "entity": "c3"}})")
                    .arg(centre).toUtf8();
            command(*document, onto.constData());   // the height of the sketch is free: the opposite side follows
            auto second = sketch_part();
            command(*second, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [10, 10], "b": [110, 70]})");
            command(*second, R"({"cmd": "sketch.circle", "sketch": "F1", "mode": "center", "center": [50, 40], "radius": 5})");
            command(*second, onto.constData());   // the centre on a side alone: accepted
        }
        {
            // Dimensions from the origin are coordinate offsets with their sign: -30 puts the corner left of it.
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [10, 10], "b": [110, 70]})");
            const QString origin = command(*document, R"({"cmd": "sketch.axis", "sketch": "F1", "axis": "origin"})")
                                       .value(QStringLiteral("entity")).toString();
            const QByteArray row =
                QStringLiteral(R"({"cmd": "sketch.add_dimension", "sketch": "F1", "dimension": {"type": "horizontal_distance", "a": "%1", "b": "p5", "signed": true}, "value": -30})")
                    .arg(origin).toUtf8();
            command(*document, row.constData());
            double x = 1e9;
            for (const QJsonValue &value : read(*document).value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
                if (entity.value(QStringLiteral("id")).toString() == QLatin1String("p5") && at.size() == 2) {
                    x = at.at(0).toDouble();
                }
            }
            if (std::abs(x + 30.0) > 1e-6) {
                std::printf("FAIL a signed offset of -30 from the origin put the corner at x = %g\n", x);
                ++failures;
            }
        }
        {
            // The side of a line is the sign of a point's distance from it. The kernel keeps the side a point has
            // when the dimension is made, and a dimensioned point cannot be dragged across: so the app puts the point
            // across first (a free drag), then dimensions it.
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.add_line", "sketch": "F1", "mode": "two_point", "start": [30, -15], "end": [80, -40]})");
            const QString axis = command(*document, R"({"cmd": "sketch.axis", "sketch": "F1", "axis": "x"})")
                                     .value(QStringLiteral("entity")).toString();
            command(*document, R"({"cmd": "sketch.drag", "sketch": "F1", "entity": "p2", "to": [30, 15]})");
            const QByteArray row =
                QStringLiteral(R"({"cmd": "sketch.add_dimension", "sketch": "F1", "dimension": {"type": "point_line_distance", "point": "p2", "line": "%1"}, "value": 15})")
                    .arg(axis).toUtf8();
            command(*document, row.constData());
            command(*document, R"({"cmd": "sketch.drag", "sketch": "F1", "entity": "p2", "to": [30, -15]})");
            double y = 1e9;
            for (const QJsonValue &value : read(*document).value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
                if (entity.value(QStringLiteral("id")).toString() == QLatin1String("p2") && at.size() == 2) {
                    y = at.at(1).toDouble();
                }
            }
            if (std::abs(y - 15.0) > 1e-6) {
                std::printf("FAIL a point put above the axis and held 15 mm from it was dragged to y = %g (the side must hold)\n", y);
                ++failures;
            }
        }
        {
            // Auxiliary geometry does not divide a profile: a construction line across the rectangle leaves one region.
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "two_point", "a": [0, 0], "b": [100, 60]})");
            command(*document, R"({"cmd": "sketch.add_line", "sketch": "F1", "mode": "two_point", "start": [50, -10], "end": [50, 70], "construction": true})");
            const int regions = read(*document).value(QStringLiteral("regions")).toArray().size();
            if (regions != 1) {
                std::printf("FAIL a construction line across a rectangle gave %d regions, not 1\n", regions);
                ++failures;
            }
        }
        {
            // A tangent arc continues a line (the chain's right-click menu): the kernel adds the tangent constraint
            // and the arc starts at the line's end.
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.add_line", "sketch": "F1", "mode": "two_point", "start": [0, 0], "end": [50, 0]})");
            const QJsonObject made = command(*document, R"({"cmd": "sketch.arc", "sketch": "F1", "mode": "tangent", "from": "p3", "end": [80, 30]})");
            bool tangent = false;
            for (const QJsonValue &value : read(*document).value(QStringLiteral("constraints")).toArray()) {
                tangent = tangent || value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("tangent");
            }
            if (!tangent || made.value(QStringLiteral("inputs")).toObject().value(QStringLiteral("end")).toString().isEmpty()) {
                std::printf("FAIL a tangent arc from a line end: no tangent constraint or no end point in the answer\n");
                ++failures;
            }
        }
        {
            // Intersect 3D Elements: the section of a face by the sketch plane (a block through the plane), and a
            // face the plane does not cut is refused in words.
            auto document = cadcat::NgDocument::new_part();
            command(*document, R"({"cmd": "add_feature", "def": {"type": "box", "plane": "xy", "corner": [0, 0], "length": 60, "width": 40, "height": 20, "symmetric": true, "operation": "new_body", "participants": []}})");
            command(*document, R"({"cmd": "sketch.create", "plane": "xy"})");
            const QJsonObject cut = command(*document, R"({"cmd": "sketch.project", "sketch": "F2", "source": "F1:side0", "body": "F1.b0", "linked": true, "section": true})");
            if (cut.value(QStringLiteral("made")).toArray().isEmpty() && cut.value(QStringLiteral("entities")).toArray().isEmpty()) {
                std::printf("FAIL the section of a side face gave nothing\n");
                ++failures;
            }
            bool refused = false;
            try {
                command(*document, R"({"cmd": "sketch.project", "sketch": "F2", "source": "F1:top", "body": "F1.b0", "linked": true, "section": true})");
            } catch (const std::exception &) {
                refused = true;
            }
            if (!refused) {
                std::printf("FAIL the section of a face the plane does not cut was not refused\n");
                ++failures;
            }
        }
        {
            // Project Silhouette: faces of a block lie over one another; removing the doubles leaves the outline.
            auto document = cadcat::NgDocument::new_part();
            command(*document, R"({"cmd": "add_feature", "def": {"type": "box", "plane": "xy", "corner": [0, 0], "length": 60, "width": 40, "height": 20, "symmetric": false, "operation": "new_body", "participants": []}})");
            command(*document, R"({"cmd": "sketch.create", "plane": "xy"})");
            command(*document, R"({"cmd": "sketch.project", "sketch": "F2", "source": "F1:top", "body": "F1.b0", "linked": true})");
            const QJsonObject bottom = command(*document, R"({"cmd": "sketch.project", "sketch": "F2", "source": "F1:bottom", "body": "F1.b0", "linked": true})");
            QJsonArray doubles = bottom.value(QStringLiteral("entities")).toArray();
            QJsonObject remove{{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), QStringLiteral("F2")}, {QStringLiteral("items"), doubles}};
            command(*document, QJsonDocument(remove).toJson(QJsonDocument::Compact).constData());
            int lines = 0;
            const QJsonObject projected = QJsonDocument::fromJson(
                QByteArray::fromStdString(document->query(R"({"query": "sketch", "uid": "F2"})"))).object();   // the box is F1
            for (const QJsonValue &value : projected.value(QStringLiteral("entities")).toArray()) {
                lines += value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("line") ? 1 : 0;
            }
            if (lines != 4) {
                std::printf("FAIL a block's silhouette has %d lines after the doubles are removed, not 4\n", lines);
                ++failures;
            }
        }
        {
            // The drop-down tools of the sketcher: each asks the kernel for one command; the kernel must take it as the
            // app words it (oriented and centred rectangles, three-point circle, centre arc, hexagon, slot, ellipse,
            // spline, mirror, offset, move, rotate, scale).
            auto document = sketch_part();
            const char *commands[] = {
                R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "three_point", "a": [0, 0], "b": [30, 10], "c": [25, 30]})",
                R"({"cmd": "sketch.rectangle", "sketch": "F1", "mode": "center", "center": [100, 0], "corner": [110, 8]})",
                R"({"cmd": "sketch.circle", "sketch": "F1", "mode": "three_point", "a": [0, 100], "b": [10, 110], "c": [0, 120]})",
                R"({"cmd": "sketch.arc", "sketch": "F1", "mode": "center", "center": [50, 100], "start": [60, 100], "end": [50, 110]})",
                R"({"cmd": "sketch.polygon", "sketch": "F1", "center": [100, 100], "vertex": [110, 100], "sides": 6})",
                R"({"cmd": "sketch.slot", "sketch": "F1", "mode": "center_to_center", "a": [0, 200], "b": [40, 200], "width": 10})",
                R"({"cmd": "sketch.ellipse", "sketch": "F1", "center": [100, 200], "major": [120, 200], "minor_radius": 8})",
                R"({"cmd": "sketch.spline", "sketch": "F1", "points": [[0, 300], [10, 320], [20, 300], [30, 315]]})",
            };
            for (const char *row : commands) {
                try {
                    command(*document, row);
                } catch (const std::exception &error) {
                    std::printf("FAIL a drop-down tool's command was refused (%s): %s\n", row, error.what());
                    ++failures;
                }
            }
            const QJsonObject drawn = read(*document);
            QString curve;
            for (const QJsonValue &value : drawn.value(QStringLiteral("entities")).toArray()) {
                if (value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("fitted_spline")) {
                    curve = value.toObject().value(QStringLiteral("id")).toString();
                    const QJsonObject geometry = value.toObject().value(QStringLiteral("geometry")).toObject();
                    if (geometry.value(QStringLiteral("control")).toArray().isEmpty() || geometry.value(QStringLiteral("knots")).toArray().isEmpty()) {
                        std::printf("FAIL a spline gives no control points or knots to draw it by\n");
                        ++failures;
                    }
                }
            }
            if (curve.isEmpty()) {
                std::printf("FAIL the spline is not in the sketch\n");
                ++failures;
            } else {
                const QByteArray move =
                    QStringLiteral(R"({"cmd": "sketch.move", "sketch": "F1", "entities": ["%1"], "rotate": {"angle": 0.5}})").arg(curve).toUtf8();
                const QByteArray offset =
                    QStringLiteral(R"({"cmd": "sketch.mirror", "sketch": "F1", "entities": ["%1"], "axis": "y"})").arg(curve).toUtf8();
                try {
                    command(*document, move.constData());
                    command(*document, offset.constData());
                    command(*document, R"({"cmd": "sketch.scale", "sketch": "F1", "factor": 1.5})");
                } catch (const std::exception &error) {
                    std::printf("FAIL a transformation command was refused: %s\n", error.what());
                    ++failures;
                }
            }
        }
        {
            // Corner between a line and a spline (the kernel's fillet does not take splines): both are cut back from the
            // corner, the pieces at the corner removed, and the ends joined by a tangent curve.
            auto document = sketch_part();
            command(*document, R"({"cmd": "sketch.add_line", "sketch": "F1", "mode": "two_point", "start": [0, 0], "end": [50, 0]})");
            command(*document, R"({"cmd": "sketch.spline", "sketch": "F1", "points": ["p3", [70, 30], [100, 20], [120, 50]]})");
            command(*document, R"({"cmd": "sketch.break", "sketch": "F1", "curve": "c1", "at": [40, 0], "mode": "point"})");
            command(*document, R"({"cmd": "sketch.break", "sketch": "F1", "curve": "c4", "at": [66, 26], "mode": "point"})");
            command(*document, R"({"cmd": "sketch.remove", "sketch": "F1", "items": ["c9", "c4"]})");
            command(*document, R"({"cmd": "sketch.blend_curve", "sketch": "F1", "curve1": "c1", "at1": [40, 0], "curve2": "c11", "at2": [64.5, 28.1], "continuity": "tangent"})");
            int curves = 0;
            for (const QJsonValue &value : read(*document).value(QStringLiteral("entities")).toArray()) {
                const QString type = value.toObject().value(QStringLiteral("type")).toString();
                curves += (type == QLatin1String("line") || type.contains(QLatin1String("spline"))) ? 1 : 0;
            }
            if (curves != 3) {
                std::printf("FAIL a corner between a line and a spline left %d curves, not 3\n", curves);
                ++failures;
            }
        }
    } catch (const std::exception &error) {
        std::printf("FAIL the kernel refused: %s\n", error.what());
        ++failures;
    }
    if (failures == 0) {
        std::printf("sketch.states ok\n");
    }
    return failures == 0 ? 0 : 1;
}
