// SPDX-License-Identifier: MIT
//
// Drawings on real kernel parts, without a window (app/NgDrawing.hpp, docs/VYKRESY.md). ctest `drawing.basic`.

#include "NgDocument.hpp"
#include "NgDrawing.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

QJsonObject command(cadcat::NgDocument &document, const QJsonObject &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(
        document.command(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()))).object();
}

QJsonObject query(const cadcat::NgDocument &document, const QJsonObject &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(
        document.query(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()))).object();
}

// A block width x height x length on the xy plane: a rectangle sketch padded as a new body.
void block(cadcat::NgDocument &document, double width, double height, double length) {
    const QString sketch = command(document, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
    command(document, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"},
                       {"a", QJsonArray{0, 0}}, {"b", QJsonArray{width, height}}});
    const QJsonObject answer = query(document, {{"query", "sketch"}, {"uid", sketch}});
    const QString key = answer.value("regions").toArray().at(0).toObject().value("key").toString();
    const QJsonObject def{{"type", "extrude"},
                          {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", key}}}},
                          {"extent", QJsonObject{{"type", "distance"}, {"distance", length}}},
                          {"flip", false},
                          {"operation", "new_body"}};
    check(command(document, {{"cmd", "add_feature"}, {"def", def}}).value("error").toString().isEmpty(), "the block is made");
}

const cadcat::NgSheetView *view_of(const cadcat::NgSheet &sheet, int id) {
    for (const cadcat::NgSheetView &view : sheet.views) {
        if (view.id == id) {
            return &view;
        }
    }
    return nullptr;
}

const cadcat::NgDrawGroup *group_of(const cadcat::NgSheet &sheet, const QString &id) {
    for (const cadcat::NgDrawGroup &group : sheet.groups) {
        if (group.id == id) {
            return &group;
        }
    }
    return nullptr;
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // The arc reader: a quarter circle goes from the start point to the end point and stays within the tolerance of the circle.
    {
        const QVector<QPointF> arc = cadcat::arc_points(QPointF(10, 5), 20, 0, M_PI / 2, 0.01);
        check(arc.size() > 4, "an arc has points");
        check(std::abs(arc.first().x() - 30) < 1e-9 && std::abs(arc.first().y() - 5) < 1e-9, "the arc starts at its start angle");
        check(std::abs(arc.last().x() - 10) < 1e-9 && std::abs(arc.last().y() - 25) < 1e-9, "and ends at its end angle");
        double worst = 0;
        for (int i = 0; i + 1 < arc.size(); ++i) {
            const QPointF middle = (arc[i] + arc[i + 1]) / 2;
            worst = std::max(worst, 20 - std::hypot(middle.x() - 10, middle.y() - 5));
        }
        check(worst <= 0.01 + 1e-9, "the chords stay within the tolerance");
        const QVector<QPointF> full = cadcat::arc_points(QPointF(0, 0), 5, 0, 2 * M_PI);
        check(std::abs(full.first().x() - full.last().x()) < 1e-9, "a full circle closes");
    }

    // The projection decides where the top view stands: first angle puts it below the front view, third angle puts the bottom view there.
    for (const char *mode : {"first_angle", "third_angle"}) {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"size", "A3"}, {"projection", mode}, {"template", "iso"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "front"}, {"at", QJsonArray{200, 150}}, {"scale", "1:1"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "projected"}, {"parent", 1}, {"at", QJsonArray{200, 100}}});
        const QJsonObject answer = query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}});
        const QJsonArray views = answer.value("sheets").toArray().at(0).toObject().value("views").toArray();
        check(views.at(1).toObject().value("group").toString() == (std::string(mode) == "first_angle" ? "view-top" : "view-bottom"), "the view below the front one follows the projection");
    }
    // A view of nothing: an area for lines and texts of its own.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "E"}, {"size", "A3"}});
        const QJsonObject made = command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"},
            {"subject", QJsonObject{{"type", "empty"}, {"bounds", QJsonArray{QJsonArray{0, 0}, QJsonArray{80, 50}}}}}, {"at", QJsonArray{150, 100}}, {"scale", "1:1"}});
        check(made.value("error").isNull() && made.value("view").toInt() == 1, "an empty view is made");
        const QJsonObject line = command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "line"},
            {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{80, 50}}}});
        check(line.value("error").isNull(), "a line is drawn in it");
        const cadcat::NgSheet sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        check(sheet.views.size() == 1 && std::abs(sheet.views.first().box.width() - 80) < 0.5 && std::abs(sheet.views.first().box.height() - 50) < 0.5,
              "its box is its area");
    }
    // A view that follows the 3D light bulbs: a part's view keeps a hidden body drawn, a following one leaves it out.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "E"}, {"size", "A3"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "front"}, {"at", QJsonArray{150, 100}}, {"scale", "1:1"}});
        const QJsonArray bodies = QJsonDocument::fromJson(QByteArray::fromStdString(doc->query(R"({"query":"bodies"})"))).array();
        command(*doc, {{"cmd", "set_body_visible"}, {"uid", bodies.at(0).toObject().value("uid").toString()}, {"visible", false}});
        cadcat::NgSheet sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        check(sheet.views.size() == 1 && sheet.views.first().box.width() > 30, "a part's view keeps showing a body hidden in 3D");
        command(*doc, {{"cmd", "edit_drawing_view"}, {"drawing", "D1"}, {"view", 1}, {"follow_visibility", true}});
        const QJsonObject view = query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}}).value("sheets").toArray().at(0).toObject().value("views").toArray().at(0).toObject();
        check(view.value("follow_visibility").toBool(false), "the flag is kept and told");
        sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        const cadcat::NgDrawGroup *group = sheet.views.isEmpty() ? nullptr : group_of(sheet, sheet.views.first().group);
        check(sheet.views.isEmpty() || group == nullptr || group->items.isEmpty() || sheet.views.first().box.width() < 1, "a following view leaves the hidden body out");
    }
    // The hidden space of a part: a hidden body leaves the shown ones and stands in the swapped space.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        check(doc->shown_bodies().size() == 1 && doc->shown_bodies(true).empty(), "a body is in the visible space");
        const QJsonArray bodies = QJsonDocument::fromJson(QByteArray::fromStdString(doc->query(R"({"query":"bodies"})"))).array();
        command(*doc, {{"cmd", "set_body_visible"}, {"uid", bodies.at(0).toObject().value("uid").toString()}, {"visible", false}});
        check(doc->shown_bodies().empty() && doc->shown_bodies(true).size() == 1, "a hidden body stands in the hidden space");
    }
    // A drawn line, arc and text in a colour (white on a dark picture): the group carries the ink, SVG and PDF use it.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "E"}, {"size", "A3"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"subject", QJsonObject{{"type", "empty"}}}, {"at", QJsonArray{150, 100}}, {"scale", "1:1"}});
        command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "line"}, {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{50, 30}}}, {"color", "#ff8000"}});
        command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "text"}, {"at", QJsonArray{10, 10}}, {"text", "ABC"}, {"color", "#00aa00"}});
        bool refused = false;
        try {
            command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "line"}, {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{5, 5}}}, {"color", "red"}});
        } catch (...) {
            refused = true;
        }
        check(refused, "a colour that is not #rrggbb is refused");
        cadcat::NgSheet sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        const cadcat::NgDrawGroup *line = group_of(sheet, "A1");
        const cadcat::NgDrawGroup *text = group_of(sheet, "A2");
        check(line != nullptr && line->color == QColor("#ff8000") && text != nullptr && text->color == QColor("#00aa00"), "the groups carry the colours");
        command(*doc, {{"cmd", "edit_drawing_annotation"}, {"drawing", "D1"}, {"annotation", 1}, {"color", ""}});
        sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        check(group_of(sheet, "A1") != nullptr && !group_of(sheet, "A1")->color.isValid(), "an empty colour gives the sheet's ink back");
        const QString out = QDir::temp().filePath("cadcat-colour-test.svg");
        command(*doc, {{"cmd", "export_drawing"}, {"drawing", "D1"}, {"path", out}, {"format", "svg"}});
        QFile svg(out);
        svg.open(QIODevice::ReadOnly);
        check(QString::fromUtf8(svg.readAll()).contains("#00aa00"), "the SVG draws the text in its colour");
        svg.close();
        QFile::remove(out);
    }
    // A DXF file into an empty view: a line, a circle and a text.
    {
        const QString file = QDir::temp().filePath("cadcat-test-import.dxf");
        QFile out(file);
        check(out.open(QIODevice::WriteOnly | QIODevice::Text), "the DXF test file is written");
        out.write("0\nSECTION\n2\nENTITIES\n0\nLINE\n8\n0\n10\n0\n20\n0\n11\n60\n21\n30\n0\nCIRCLE\n8\n0\n10\n30\n20\n15\n40\n10\n"
                  "0\nTEXT\n8\n0\n10\n5\n20\n40\n40\n4\n1\nHELLO\n0\nENDSEC\n0\nEOF\n");
        out.close();
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "E"}, {"size", "A3"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"subject", QJsonObject{{"type", "empty"}}}, {"at", QJsonArray{150, 100}}, {"scale", "1:1"}});
        const QJsonObject done = command(*doc, {{"cmd", "import_drawing_dxf"}, {"drawing", "D1"}, {"view", 1}, {"path", file}});
        check(done.value("error").isNull() && done.value("items").toInt() == 3, "the DXF file gives a line, an arc and a text");
        const cadcat::NgSheet sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        check(sheet.notes.size() == 3, "the three are annotations of the sheet");
        check(!sheet.views.isEmpty() && sheet.views.first().box.width() > 59 && sheet.views.first().box.width() < 62, "the view takes the drawing's extent");
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"subject", QJsonObject{{"type", "empty"}}}, {"at", QJsonArray{300, 200}}, {"scale", "1:10"}});
        const QJsonObject in_cm = command(*doc, {{"cmd", "import_drawing_dxf"}, {"drawing", "D1"}, {"view", 2}, {"path", file}, {"unit", "cm"}});
        const QJsonArray span = in_cm.value("bounds").toArray();
        check(!span.isEmpty() && std::abs(span.at(1).toArray().at(0).toDouble() - span.at(0).toArray().at(0).toDouble() - 600) < 1, "a file in centimetres is read in millimetres");
        QFile::remove(file);
    }
    // A picture on an empty view: kept as an annotation, drawn whole in its box.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "E"}, {"size", "A3"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"subject", QJsonObject{{"type", "empty"}}}, {"at", QJsonArray{150, 100}}, {"scale", "1:1"}});
        const QString png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==";
        const QJsonObject made = command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "image"},
            {"at", QJsonArray{100, 80}}, {"size", QJsonArray{30, 20}}, {"image", png}});
        check(made.value("error").isNull() && made.value("annotation").toInt() == 1, "a picture is added");
        const cadcat::NgSheet sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        bool drawn = false;
        for (const cadcat::NgDrawGroup &group : sheet.groups) {
            if (group.id == "A1") {
                for (const cadcat::NgDrawItem &item : group.items) {
                    drawn = drawn || item.kind == cadcat::NgDrawItem::Kind::Image;
                }
            }
        }
        check(drawn, "the sheet draws the picture");
        check(sheet.notes.size() == 1 && sheet.notes.first().type == "image", "the tree lists it as an image");
        const QJsonObject moved = command(*doc, {{"cmd", "edit_drawing_annotation"}, {"drawing", "D1"}, {"annotation", 1}, {"size", QJsonArray{60, 40}}});
        check(moved.value("error").isNull(), "its size is edited");
        {
            // The picture is drawn exactly in its box: a 1x1 pixel picture in a 60x40 box is not fitted to a square.
            const cadcat::NgSheet again = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
            double w = 0, h = 0;
            for (const cadcat::NgDrawGroup &group : again.groups) {
                for (const cadcat::NgDrawItem &item : group.items) {
                    if (item.kind == cadcat::NgDrawItem::Kind::Image && group.id == "A1") {
                        w = item.size.width();
                        h = item.size.height();
                    }
                }
            }
            check(std::abs(w - 60) < 1e-6 && std::abs(h - 40) < 1e-6, "the picture fills its box exactly");
            // The frame of an empty view follows what is drawn in it, and a second empty view may lie over the first.
            const QJsonObject second = command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"subject", QJsonObject{{"type", "empty"}}},
                                                      {"at", QJsonArray{150, 100}}, {"scale", "1:1"}});
            check(second.value("error").isNull(), "a second empty view is made over the first");
            const cadcat::NgSheet two = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
            check(two.views.size() == 2 && std::abs(two.views.at(1).box.center().x() - 150) < 0.5 && std::abs(two.views.at(1).box.center().y() - 100) < 0.5,
                  "an empty view stays where it was put, over another");
            check(std::abs(two.views.at(0).box.width() - 60) < 0.5 && std::abs(two.views.at(0).box.height() - 40) < 0.5, "the frame follows the picture drawn in it");
        }
        {
            // Calibrating: the clicked points and the real distances give the scales; near-equal ones are averaged, others stay an affinity.
            const QRectF box(0, 0, 100, 50);   // 200 x 100 pixels
            const cadcat::NgScalePair across{QPointF(10, 10), QPointF(60, 10), 100};   // 50 mm on paper show 100 mm: ratio 1 -> 2 mm per half... scale_x = 100/0.5/200
            const cadcat::NgScalePair near_up{QPointF(10, 10), QPointF(10, 35), 50.5};   // a fraction of 0.5 -> 50.5/0.5/100 = 1.01 vs 1.0
            const auto even = cadcat::calibrate_picture(box, QSize(200, 100), across, near_up, 1.0, 1.5);
            check(even && !even->affinity && std::abs(even->scale_x - even->scale_y) < 1e-12, "close scales are averaged");
            const auto stretched = cadcat::calibrate_picture(box, QSize(200, 100), across, near_up, 1.0, 0.3);
            check(stretched && stretched->affinity && std::abs(stretched->difference - 1.0) < 0.01, "different scales make an affinity");
            const auto alone = cadcat::calibrate_picture(box, QSize(200, 100), across, std::nullopt, 0.5, 0.3);
            check(alone && std::abs(alone->size.width() - 100) < 1e-9 && std::abs(alone->size.height() - 50) < 1e-9, "one distance scales both axes");
            check(!cadcat::calibrate_picture(box, QSize(200, 100), cadcat::NgScalePair{QPointF(10, 10), QPointF(10.1, 20), 5}, std::nullopt, 1.0, 0.3),
                  "two points above each other cannot give the horizontal scale");
        }
        for (const char *format : {"pdf", "svg", "dxf"}) {
            const QString out = QDir::temp().filePath(QString("cadcat-picture-test.%1").arg(format));
            const QJsonObject exported = command(*doc, {{"cmd", "export_drawing"}, {"drawing", "D1"}, {"path", out}, {"format", QString(format)}});
            check(exported.value("error").isNull() && QFileInfo(out).size() > 0, format);
            QFile::remove(out);
        }
        // A DXF file in the version asked for.
        {
            const QString out = QDir::temp().filePath("cadcat-version-test.dxf");
            const QJsonObject exported = command(*doc, {{"cmd", "export_drawing"}, {"drawing", "D1"}, {"path", out}, {"dxf_version", "r2013"}});
            QFile file(out);
            check(exported.value("error").isNull() && file.open(QIODevice::ReadOnly) && file.readAll().contains("AC1027"), "a DXF of the version asked for");
            file.close();
            QFile::remove(out);
        }
    }
    // The sample part of 0.3: a plate 160 x 100 x 20 with a pocket 80 x 50 x 8, drawn and dimensioned; the thickness
    // changed to 25 recomputes the part and the drawing, and the sheet prints to PDF.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 160, 100, 20);
        const QString sketch = command(*doc, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
        command(*doc, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"},
                       {"a", QJsonArray{40, 25}}, {"b", QJsonArray{120, 75}}});
        const QString region = query(*doc, {{"query", "sketch"}, {"uid", sketch}}).value("regions").toArray().at(0).toObject().value("key").toString();
        const QJsonObject pocket = command(*doc, {{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "extrude"},
            {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
            {"extent", QJsonObject{{"type", "distance"}, {"distance", 8}}}, {"flip", false}, {"operation", "cut"}}}});
        check(pocket.value("error").toString().isEmpty(), "sample: the pocket is cut");
        const auto volume = [&] {
            double all = 0;
            for (const QJsonValue &body : query(*doc, {{"query", "properties"}}).value("bodies").toArray()) {
                all += body.toObject().value("volume").toDouble();
            }
            return all;
        };
        check(std::abs(volume() - 288000) < 1.0, "sample: 288 000 mm3 with the pocket");
        command(*doc, {{"cmd", "add_drawing"}, {"name", "Plate"}, {"size", "A3"}, {"template", "iso"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "front"}, {"at", QJsonArray{150, 200}}, {"scale", "1:1"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "top"}, {"at", QJsonArray{150, 90}}, {"scale", "1:1"}});
        const auto sheet_of = [&] { return query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}); };
        const QRectF box = cadcat::read_sheet(sheet_of()).views.first().box;
        check(std::abs(box.width() - 160) < 0.5 && std::abs(box.height() - 20) < 0.5, "sample: the front view is 160 x 20");
        // The thickness: between the lower and the upper edge of the front view.
        const double x = box.left() + 20;
        const QJsonObject made = command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "linear"},
            {"picks", QJsonArray{QJsonArray{x, box.top() + 0.2}, QJsonArray{x, box.bottom() - 0.2}}}, {"at", QJsonArray{box.left() - 12, box.center().y()}}});
        check(made.value("error").isNull(), "sample: the thickness is dimensioned");
        const auto dimension = [&] {
            return sheet_of().value("sheets").toArray().at(0).toObject().value("annotations").toArray().at(0).toObject();
        };
        check(std::abs(dimension().value("value").toDouble() - 20) < 1e-6, "sample: the dimension reads 20");
        QString extrude;
        for (const QJsonValue &feature : query(*doc, {{"query", "timeline"}}).value("features").toArray()) {
            if (extrude.isEmpty() && feature.toObject().value("type").toString() == "extrude") {
                extrude = feature.toObject().value("uid").toString();
            }
        }
        QJsonObject def = query(*doc, {{"query", "feature"}, {"uid", extrude}}).value("def").toObject();
        def.insert("extent", QJsonObject{{"type", "distance"}, {"distance", 25}});
        const QJsonObject edited = command(*doc, {{"cmd", "edit_feature"}, {"uid", extrude}, {"def", def}});
        check(edited.value("error").toString().isEmpty(), "sample: the thickness is changed");
        check(std::abs(volume() - 368000) < 1.0, "sample: 368 000 mm3 after the change");
        const QRectF now = cadcat::read_sheet(sheet_of()).views.first().box;
        check(std::abs(now.height() - 25) < 0.5, "sample: the front view follows the part");
        check(!dimension().value("broken").toBool() && std::abs(dimension().value("value").toDouble() - 25) < 1e-6, "sample: the dimension reads 25");
        const QString out = QDir::temp().filePath("modeleta-sample-plate.pdf");
        const QJsonObject printed = command(*doc, {{"cmd", "export_drawing"}, {"drawing", "D1"}, {"path", out}});
        check(printed.value("error").isNull() && QFileInfo(out).size() > 1000, "sample: the drawing prints to PDF");
    }
    // A dimension whose edge is chamfered away afterwards stays, but is marked broken with a warning.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "E"}, {"size", "A3"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "front"}, {"at", QJsonArray{200, 150}}, {"scale", "1:1"}});
        const cadcat::NgSheet sh = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        const QRectF box = sh.views.first().box;
        const QJsonObject dim = command(*doc, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "linear"},
            {"picks", QJsonArray{QJsonArray{box.left() + 0.2, box.top() + 3}, QJsonArray{box.right() - 0.2, box.top() + 3}}}, {"at", QJsonArray{200, box.top() - 10}}});
        check(dim.value("error").isNull(), "the dimension is made");
        const auto first_annotation = [&]() {
            const QJsonObject answer = query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}});
            return answer.value("sheets").toArray().at(0).toObject().value("annotations").toArray().at(0).toObject();
        };
        check(!first_annotation().value("broken").toBool(), "the dimension is whole before the chamfer");
        const QJsonObject cf = command(*doc, {{"cmd", "add_feature"}, {"def", QJsonObject{{"body", "F2.b0"}, {"type", "chamfer"},
            {"sets", QJsonArray{QJsonObject{{"edges", QJsonArray{"E{F2:side(c1[c4,c2])|F2:side(c4[c3,c1])}"}}, {"flip", false},
                {"size", QJsonObject{{"type", "distance_angle"}, {"distance", 3}, {"angle", 0.785398}}}, {"tangent_chain", true}}}}}}});
        check(cf.value("error").isNull(), "the chamfer is made");
        const QJsonObject after = first_annotation();
        const cadcat::NgSheet broken_sheet = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        check(after.value("broken").toBool() && after.value("level").toString() == "warning" && after.value("error").toString().contains("is gone"), "the dimension is broken with a warning once its edge is gone");
        check(broken_sheet.broken_notes.contains(1) && broken_sheet.broken_boxes.contains(1), "the sheet knows the broken dimension and where it stood");
        // Re-picked on the chamfer's edge and the other side's edge, the dimension is whole again.
        const QRectF now = broken_sheet.views.first().box;
        const QJsonObject again = command(*doc, {{"cmd", "edit_drawing_annotation"}, {"drawing", "D1"}, {"annotation", 1},
            {"picks", QJsonArray{QJsonArray{now.left() + 0.2, now.top() + 6}, QJsonArray{now.right() - 0.2, now.top() + 6}}}});
        check(again.value("error").isNull() && !first_annotation().value("broken").toBool(), "a re-picked dimension is whole again");
    }
    // What New Drawing sends with the default Options: A3, first angle, the ISO standard and the ISO template.
    {
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        const QJsonObject made = command(*doc, {{"cmd", "add_drawing"}, {"size", "A3"}, {"orientation", "landscape"}, {"projection", "first_angle"},
                                               {"standard", "iso"}, {"template", "iso"}});
        check(made.value("error").isNull() && !made.value("drawing").toString().isEmpty(), "a drawing with the ISO template is made");
        const QJsonObject answer = query(*doc, {{"query", "drawing"}, {"drawing", made.value("drawing").toString()}, {"sheet", 0}});
        const QJsonObject sheet = answer.value("sheets").toArray().at(0).toObject();
        check(sheet.value("projection").toString() == "first_angle" && sheet.value("template").toObject().value("id").toString() == "iso", "first angle and the ISO template");
    }
    // A first view's direction from edges and points picked in 3D: the first edge runs horizontally on the sheet.
    {
        using Pick = cadcat::NgPickedGeometry;
        const auto edge = [](std::array<double, 3> a, std::array<double, 3> b) { Pick p; p.edge = true; p.a = a; p.b = b; return p; };
        const auto point = [](std::array<double, 3> a) { Pick p; p.a = a; return p; };
        const auto close = [](const QJsonValue &value, double x, double y, double z) {
            const QJsonArray v = value.toArray();
            return v.size() == 3 && std::abs(v[0].toDouble() - x) < 1e-9 && std::abs(v[1].toDouble() - y) < 1e-9 && std::abs(v[2].toDouble() - z) < 1e-9;
        };
        // The front of a 40 x 20 x 10 block: an edge along X, then one along Z.
        auto front = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), edge({0, 0, 0}, {0, 0, 10})});
        check(front && close(front->value("toward_eye"), 0, -1, 0) && close(front->value("x_axis"), 1, 0, 0), "two edges: the front view");
        // The edges the other way round: the same plane, seen from the same side (up is Z), and the first edge horizontal.
        auto turned = cadcat::direction_from_picks({edge({40, 0, 0}, {0, 0, 0}), edge({0, 0, 0}, {0, 0, 10})});
        check(turned && close(turned->value("toward_eye"), 0, 1, 0) && close(turned->value("x_axis"), -1, 0, 0), "the first edge's direction is the sheet's horizontal");
        auto top = cadcat::direction_from_picks({edge({0, 0, 10}, {40, 0, 10}), edge({0, 0, 10}, {0, 20, 10})});
        check(top && close(top->value("toward_eye"), 0, 0, 1), "two edges on a horizontal face: the top view");
        auto parallel = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), edge({0, 0, 10}, {40, 0, 10})});
        check(parallel && close(parallel->value("toward_eye"), 0, -1, 0), "two parallel edges span a plane");
        auto edge_point = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), point({0, 0, 10})});
        check(edge_point && close(edge_point->value("toward_eye"), 0, -1, 0) && close(edge_point->value("x_axis"), 1, 0, 0), "an edge and a point");
        auto three = cadcat::direction_from_picks({point({0, 0, 0}), point({40, 0, 0}), point({0, 0, 10})});
        check(three && close(three->value("toward_eye"), 0, -1, 0) && close(three->value("x_axis"), 1, 0, 0), "three points: the first two are the horizontal");
        check(!cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0})}) && !cadcat::direction_from_picks({point({0, 0, 0}), point({1, 0, 0})}), "too few picks wait");
        QString problem;
        check(!cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), point({10, 0, 0})}, &problem) && !problem.isEmpty(), "a point on the edge's line is said to be wrong");
        problem.clear();
        check(!cadcat::direction_from_picks({point({0, 0, 0}), point({1, 0, 0}), point({2, 0, 0})}, &problem) && !problem.isEmpty(), "three points on a line too");

        // A line and a plane: the view looks at the plane, the line (laid in it) is horizontal.
        const auto plane = [](std::array<double, 3> n) { Pick p; p.plane = true; p.a = n; return p; };
        auto line_plane = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), plane({0, -1, 0})});
        check(line_plane && close(line_plane->value("toward_eye"), 0, -1, 0) && close(line_plane->value("x_axis"), 1, 0, 0), "an edge and a plane: the front");
        auto points_plane = cadcat::direction_from_picks({point({0, 0, 0}), point({40, 0, 0}), plane({0, -1, 0})});
        check(points_plane && close(points_plane->value("x_axis"), 1, 0, 0), "two points and a plane");
        auto from_back = cadcat::direction_from_picks({edge({40, 0, 0}, {0, 0, 0}), plane({0, 1, 0})});
        check(from_back && close(from_back->value("toward_eye"), 0, 1, 0) && close(from_back->value("x_axis"), -1, 0, 0), "the back of the part, up still up");
        auto slanted = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 10}), plane({0, -1, 0})});
        check(slanted && close(slanted->value("toward_eye"), 0, -1, 0) && close(slanted->value("x_axis"), 40 / std::hypot(40, 10), 0, 10 / std::hypot(40, 10)), "a line out of the plane is laid in it");
        QString square;
        check(!cadcat::direction_from_picks({edge({0, 0, 0}, {0, 10, 0}), plane({0, 1, 0})}, &square) && !square.isEmpty(), "a line square to the plane is said to be wrong");
        check(!cadcat::direction_from_picks({plane({0, -1, 0})}), "a plane alone waits for its line");
        // The first line is the bottom horizontal: with the part's middle known, up points from the line toward the part.
        const std::array<double, 3> middle{20, 10, 5};
        auto bottom = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), plane({0, -1, 0})}, nullptr, &middle);
        check(bottom && close(bottom->value("x_axis"), 1, 0, 0), "the lower edge of the front is the bottom horizontal: upright");
        auto top_edge = cadcat::direction_from_picks({edge({0, 0, 10}, {40, 0, 10}), plane({0, -1, 0})}, nullptr, &middle);
        check(top_edge && close(top_edge->value("toward_eye"), 0, -1, 0) && close(top_edge->value("x_axis"), -1, 0, 0), "the upper edge as the bottom horizontal turns the part over");
        auto top_two = cadcat::direction_from_picks({edge({0, 0, 10}, {40, 0, 10}), edge({0, 0, 10}, {0, 0, 0})}, nullptr, &middle);
        check(top_two && close(top_two->value("x_axis"), 1, 0, 0) && close(top_two->value("toward_eye"), 0, 1, 0), "two edges: the part lies above the first, seen from the back");
        auto low_two = cadcat::direction_from_picks({edge({0, 0, 0}, {40, 0, 0}), edge({0, 0, 0}, {0, 0, 10})}, nullptr, &middle);
        check(low_two && close(low_two->value("toward_eye"), 0, -1, 0), "two edges, the first below the part: the front");
        // With the eye of the 3D window: seen from above whichever end of the first edge came first, and still upright.
        const std::array<double, 3> above{0.5, -0.5, 0.7}, plate{20, 10, -5};
        for (const bool reversed : {false, true}) {
            const Pick first = reversed ? edge({40, 0, 0}, {0, 0, 0}) : edge({0, 0, 0}, {40, 0, 0});
            auto seen = cadcat::direction_from_picks({first, edge({0, 0, 0}, {0, 20, 0})}, nullptr, &plate, &above);
            check(seen && close(seen->value("toward_eye"), 0, 0, 1) && close(seen->value("x_axis"), 1, 0, 0), "two edges seen from the side looked at");
        }
        // As the 3D window shows it, turned by hand a little askew: square to the face, the picked edge upright or level.
        const std::array<double, 3> askew{0.05, -0.08, 1}, screen{0.1, 1, 0}, flat{0, 0, 1};
        const std::array<double, 3> side{0, -20, 0};
        auto upright = cadcat::direction_from_view(askew, screen, &side, true, &flat);
        check(upright && close(upright->value("toward_eye"), 0, 0, 1) && close(upright->value("up"), 0, 1, 0), "a picked edge upright, seen square");
        auto level = cadcat::direction_from_view(askew, screen, &side, false, &flat);
        check(level && close(level->value("toward_eye"), 0, 0, 1) && close(level->value("up"), 1, 0, 0),
              "a picked edge level: the sense nearer the screen's right, its up square to it");
        auto as_turned = cadcat::direction_from_view(flat, screen, nullptr, false);
        check(as_turned && close(as_turned->value("toward_eye"), 0, 0, 1), "the view as turned");
        QString why;
        const std::array<double, 3> at_me{0, 0, 3};
        check(!cadcat::direction_from_view(flat, screen, &at_me, true, nullptr, &why) && !why.isEmpty(), "an edge pointing at the viewer");
        // The kernel takes the direction and shows the same view as the named one.
        auto doc = cadcat::NgDocument::new_part();
        block(*doc, 40, 20, 10);
        command(*doc, {{"cmd", "add_drawing"}, {"name", "D"}, {"size", "A3"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "front"}});
        command(*doc, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", *front}, {"at", QJsonArray{300, 150}}});
        const cadcat::NgSheet two = cadcat::read_sheet(query(*doc, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
        check(two.views.size() == 2 && std::abs(two.views[0].box.width() - two.views[1].box.width()) < 1e-6
                  && std::abs(two.views[0].box.height() - two.views[1].box.height()) < 1e-6,
              "the kernel shows the edge-picked view like the front");
    }
    auto document = cadcat::NgDocument::new_part();
    block(*document, 40, 20, 10);

    const QJsonObject made = command(*document, {{"cmd", "add_drawing"}, {"name", "Plate"}, {"size", "A3"}});
    check(made.value("error").isNull() && made.value("drawing").toString() == "D1", "a drawing is made");
    command(*document, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"direction", "front"}});
    command(*document, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "projected"}, {"parent", 1}, {"side", "right"}});
    command(*document, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "projected"}, {"parent", 1}, {"side", "below"}});

    const cadcat::NgSheet sheet = cadcat::read_sheet(query(*document, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 0}, {"geometry", true}}));
    check(sheet.valid() && std::abs(sheet.width - 420) < 1e-9 && std::abs(sheet.height - 297) < 1e-9, "the sheet is A3 landscape");
    check(sheet.name == "Sheet1" && sheet.sheet_count == 1, "with one sheet");
    check(sheet.frame.width() > 300 && sheet.frame.height() > 200, "and a frame");
    check(sheet.pens.contains("thick") && std::abs(sheet.pens.value("thick").width - 0.35) < 1e-9, "the thick pen is 0.35 mm (ISO 128)");
    check(sheet.pens.value("hidden").dashes.size() == 2, "a hidden pen is dashed");
    check(sheet.views.size() == 3, "three views");
    check(group_of(sheet, "view-front") != nullptr && !group_of(sheet, "view-front")->items.isEmpty(), "the front view has lines");
    check(group_of(sheet, "view-right") != nullptr && group_of(sheet, "view-bottom") != nullptr, "and the right and bottom ones");
    const cadcat::NgSheetView *front = view_of(sheet, 1);
    const cadcat::NgSheetView *right = view_of(sheet, 2);
    check(front != nullptr && right != nullptr, "the views are read");
    if (front != nullptr && right != nullptr) {
        // The front view of a 40 x 10 face (x by z) and the right view (y by z) share their height; the right one stands beside it.
        check(std::abs(front->box.width() / front->box.height() - 4) < 1e-6, "the front view is a 40 x 10 face");
        check(right->box.left() > front->box.right() && std::abs(right->box.height() - front->box.height()) < 1e-6, "the right view stands beside it");
    }
    bool has_text = false;
    bool has_line = false;
    for (const cadcat::NgDrawGroup &group : sheet.groups) {
        for (const cadcat::NgDrawItem &item : group.items) {
            has_text = has_text || (item.kind == cadcat::NgDrawItem::Kind::Text && !item.text.isEmpty());
            has_line = has_line || item.kind == cadcat::NgDrawItem::Kind::Line;
        }
    }
    check(has_text && has_line, "the title block has texts and the views lines");

    // A second sheet, with its own (no) views.
    const QJsonObject second = command(*document, {{"cmd", "add_drawing_sheet"}, {"drawing", "D1"}, {"name", "Details"}});
    check(second.value("error").isNull(), "a second sheet is added");
    const cadcat::NgSheet two = cadcat::read_sheet(query(*document, {{"query", "drawing"}, {"drawing", "D1"}, {"sheet", 1}, {"geometry", true}}));
    check(two.valid() && two.index == 1 && two.name == "Details" && two.views.isEmpty(), "sheet 1 is the new one, empty");
    check(two.sheet_count == 2, "the drawing has two sheets");
    {
        const QJsonDocument listed = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"drawings"})")));
        const QJsonArray rows = listed.isArray() ? listed.array() : listed.object().value("drawings").toArray();
        check(rows.size() == 1 && rows.at(0).toObject().value("name").toString() == "Plate", "the drawing is listed");
    }

    // Output: PDF and DXF have contents.
    const QString dir = QDir::tempPath();
    for (const char *extension : {"pdf", "dxf", "svg"}) {
        const QString path = dir + QStringLiteral("/cadcat_drawing_basic.") + QString::fromLatin1(extension);
        QFile::remove(path);
        const QJsonObject exported = command(*document, {{"cmd", "export_drawing"}, {"path", path}, {"drawing", "D1"}, {"sheet", 0}});
        check(exported.value("error").isNull(), "the drawing is exported");
        QFile file(path);
        check(file.exists() && file.size() > 500, "and the file has contents");
        file.remove();
    }

    // A hole callout counts the copies a pattern made of its hole.
    try {
        auto plate = cadcat::NgDocument::new_part();
        // Centred on the origin, so that all four copies about z stand on it.
        const QString base = command(*plate, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
        QJsonArray low, high;
        low.append(-50);
        low.append(-50);
        high.append(50);
        high.append(50);
        command(*plate, {{"cmd", "sketch.rectangle"}, {"sketch", base}, {"mode", "two_point"}, {"a", low}, {"b", high}});
        const QString region = query(*plate, {{"query", "sketch"}, {"uid", base}}).value("regions").toArray().at(0).toObject().value("key").toString();
        QJsonArray profiles;
        profiles.append(QJsonObject{{"sketch", base}, {"region", region}});
        command(*plate, {{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "extrude"}, {"profiles", profiles},
                                                                 {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}}, {"operation", "new_body"}}}});
        const auto ask = [&plate](const QString &query) { return QJsonDocument::fromJson(QByteArray::fromStdString(plate->query(query.toStdString()))); };
        const QString body = ask(QStringLiteral(R"({"query":"properties"})")).object().value("bodies").toArray().at(0).toObject().value("uid").toString();
        QString top;
        for (const QJsonValue &face : ask(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true})").arg(body)).array()) {
            const QString name = face.toObject().value("names").toArray().at(0).toString();
            if (name.section(QLatin1Char(':'), 1).startsWith(QLatin1String("end("))) {
                top = name;
            }
        }
        QJsonArray points;   // appended: a brace list of one array would be that array
        points.append(QJsonArray{30, 0, 10});
        const QString hole = command(*plate, {{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "hole"}, {"diameter", 6}, {"extent", QJsonObject{{"type", "through_all"}}},
                                                                                {"placement", QJsonObject{{"type", "face"}, {"body", body}, {"face", top}, {"points", points}}}}}})
                                 .value("uid").toString();
        command(*plate, {{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "circular_pattern"}, {"objects", QJsonObject{{"type", "features"}, {"features", QJsonArray{hole}}}},
                                                                 {"axis", "z"}, {"quantity", 4}, {"angle", 6.283185307179586}}}});
        command(*plate, {{"cmd", "add_drawing"}, {"size", "A4"}});
        command(*plate, {{"cmd", "add_drawing_view"}, {"drawing", "D1"}, {"type", "base"}, {"scale", "1:1"}, {"at", QJsonArray{130, 100}}, {"subject", QJsonObject{{"type", "design"}}},
                         {"direction", QJsonObject{{"toward_eye", QJsonArray{0, 0, 1}}, {"up", QJsonArray{0, 1, 0}}}}});
        const QString occurrence = ask(QStringLiteral(R"({"query":"components"})")).object().value("occurrences").toArray().at(0).toObject().value("uid").toString();
        command(*plate, {{"cmd", "add_drawing_annotation"}, {"drawing", "D1"}, {"view", 1}, {"type", "hole_callout"}, {"at", QJsonArray{180, 180}},
                         {"picks", QJsonArray{QJsonObject{{"body", body}, {"occurrence", occurrence}, {"face", hole + QStringLiteral(":hole0.wall")}}}}});
        const QString sheet = QString::fromStdString(plate->query(R"({"query":"drawing","drawing":"D1","sheet":0,"geometry":true})"));
        check(sheet.contains(QStringLiteral("4x \u00d8")), "the callout counts the four holes of the pattern");
        // In Czech the drawing writes its own words in Czech.
        qputenv("MODELETA_DRAWING_LANG", "cs");
        command(*plate, {{"cmd", "set_body_material"}, {"uid", body}, {"material", "steel"}});
        command(*plate, {{"cmd", "add_drawing"}, {"size", "A4"}, {"template", "iso-cs"}});
        check(QString::fromStdString(plate->query(R"({"query":"drawing","drawing":"D2"})")).contains(QStringLiteral("\"decimal_separator\":\"comma\"")),
              "a drawing made in Czech writes a decimal comma");
        command(*plate, {{"cmd", "add_drawing_view"}, {"drawing", "D2"}, {"type", "base"}, {"subject", QJsonObject{{"type", "design"}}}, {"scale", "1:1"},
                         {"at", QJsonArray{130, 100}}});
        const QString titled = QDir::tempPath() + QStringLiteral("/modeleta_drawing_czech.svg");
        command(*plate, {{"cmd", "export_drawing"}, {"path", titled}, {"drawing", "D2"}});
        QFile file(titled);
        const QString block_text = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        file.close();
        file.remove();
        check(block_text.contains(QStringLiteral("Ocel")) && block_text.contains(QStringLiteral("MATERIÁL")), "the title block is Czech, the material too");
        const QString czech = QString::fromStdString(plate->query(R"({"query":"drawing","drawing":"D1","sheet":0,"geometry":true})"));
        qunsetenv("MODELETA_DRAWING_LANG");
        check(czech.contains(QStringLiteral("SKRZ")), "the callout says SKRZ in Czech");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        check(false, "the callout of patterned holes");
    }

    // An assembly of three components (two equal blocks and a different one): its parts list counts them, balloons number them.
    {
        const QString dir_a = QDir::tempPath() + QStringLiteral("/cadcat_asm_plate.mitpart");
        const QString dir_b = QDir::tempPath() + QStringLiteral("/cadcat_asm_bar.mitpart");
        {
            auto plate = cadcat::NgDocument::new_part();
            block(*plate, 60, 30, 10);
            plate->save_as(dir_a.toStdString());
            auto bar = cadcat::NgDocument::new_part();
            block(*bar, 10, 10, 40);
            bar->save_as(dir_b.toStdString());
        }
        auto product = cadcat::NgDocument::new_product();
        const auto insert = [&](const QString &path, double x, const char *name) {
            return command(*product, {{"cmd", "insert_component"}, {"path", path}, {"link", false}, {"name", name},
                                      {"transform", QJsonObject{{"translation", QJsonArray{x, 0, 0}}}}});
        };
        const QJsonObject first = insert(dir_a, 0, "Plate");
        check(first.value("error").isNull(), "a plate is inserted");
        const QJsonObject copied = command(*product, {{"cmd", "copy_occurrence"}, {"occurrence", first.value("occurrence").toString()},
                                                      {"transform", QJsonObject{{"translation", QJsonArray{80, 0, 0}}}}});
        check(copied.value("error").isNull(), "a second occurrence of the same plate");
        check(insert(dir_b, 160, "Bar").value("error").isNull(), "and a bar");
        const QJsonObject asm_drawing = command(*product, {{"cmd", "add_drawing"}, {"name", "Assembly"}, {"size", "A3"}});
        check(asm_drawing.value("error").isNull(), "the assembly has a drawing");
        const QString uid = asm_drawing.value("drawing").toString();
        check(command(*product, {{"cmd", "add_drawing_view"}, {"drawing", uid}, {"type", "base"}, {"direction", "front"}, {"at", QJsonArray{150, 200}}})
                  .value("error").isNull(), "with a front view of all of it");
        const QJsonObject list = command(*product, {{"cmd", "add_drawing_annotation"}, {"drawing", uid}, {"view", 1}, {"type", "parts_list"},
                                                    {"at", QJsonArray{250, 120}}, {"balloons", true}});
        check(list.value("error").isNull(), "a parts list with balloons is made");
        if (!list.value("error").isNull()) {
            std::printf("  refused: %s\n", list.value("error").toString().toUtf8().constData());
        }
        const cadcat::NgSheet sheet = cadcat::read_sheet(query(*product, {{"query", "drawing"}, {"drawing", uid}, {"sheet", 0}, {"geometry", true}}));
        QStringList table;
        int balloons = 0;
        QStringList numbers;
        for (const cadcat::NgDrawGroup &group : sheet.groups) {
            if (group.kind == QLatin1String("balloon")) {
                ++balloons;
                for (const cadcat::NgDrawItem &item : group.items) {
                    if (item.kind == cadcat::NgDrawItem::Kind::Text) {
                        numbers << item.text;
                    }
                }
            }
            if (group.kind == QLatin1String("parts-list")) {
                for (const cadcat::NgDrawItem &item : group.items) {
                    if (item.kind == cadcat::NgDrawItem::Kind::Text) {
                        table << item.text;
                    }
                }
            }
        }
        check(table.contains(QStringLiteral("Plate")) && table.contains(QStringLiteral("Bar")), "the list names both components");
        const int plate_at = table.indexOf(QStringLiteral("Plate"));
        check(plate_at >= 2 && table.at(plate_at - 1) == QStringLiteral("2"), "the plate's two occurrences count as quantity 2");
        numbers.sort();
        check(numbers == QStringList({QStringLiteral("1"), QStringLiteral("2")}), "the balloons carry the list's item numbers");
        check(balloons == 2, "one balloon for each row (the plate's two occurrences are one row)");
        QFile::remove(dir_a);
        QFile::remove(dir_b);
    }
    if (failures == 0) {
        std::printf("drawing: all passed\n");
    }
    return failures == 0 ? 0 : 1;
}
