// SPDX-License-Identifier: MIT
//
// The drawing environment (taken from Mitcad) over a CADCAT part: a plate with a hole, its view from the top, a dimension from the
// bottom edge to the hole's centre by real mouse events; a view along a picked direction, the toolbar's calls. ctest `drawing.stage`.
// argv[1], argv[2]: pictures of the window.

#include "NgDocument.hpp"
#include "NgDrawingStage.hpp"

#include "drawings/DrawingSheetView.hpp"
#include "drawings/DrawingWorkspace.hpp"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPrinter>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

QJsonObject command(cadcat::NgDocument &document, const QJsonObject &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.command(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()))).object();
}

QJsonObject query(const cadcat::NgDocument &document, const QJsonObject &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()))).object();
}

void extrude(cadcat::NgDocument &document, const QString &sketch, const char *operation) {
    const QString key = query(document, {{"query", "sketch"}, {"uid", sketch}}).value("regions").toArray().at(0).toObject().value("key").toString();
    command(document, {{"cmd", "add_feature"},
                       {"def", QJsonObject{{"type", "extrude"},
                                           {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", key}}}},
                                           {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}},
                                           {"flip", false},
                                           {"operation", operation}}}});
}

void wait(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

void mouse(QWidget &widget, QEvent::Type type, const QPointF &at, Qt::MouseButton button, Qt::MouseButtons buttons) {
    QMouseEvent event(type, at, widget.mapToGlobal(at), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

void move_to(mitcad::drawings::DrawingSheetView &view, const QPointF &sheet) {
    mouse(view, QEvent::MouseMove, view.toWidget(sheet), Qt::NoButton, Qt::NoButton);
    wait(250);
}

void click(mitcad::drawings::DrawingSheetView &view, const QPointF &sheet) {
    move_to(view, sheet);
    mouse(view, QEvent::MouseButtonPress, view.toWidget(sheet), Qt::LeftButton, Qt::LeftButton);
    mouse(view, QEvent::MouseButtonRelease, view.toWidget(sheet), Qt::LeftButton, Qt::NoButton);
    wait(250);
}

int failures = 0;

void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        ++failures;
    }
}

int depth_of(const cadcat::NgDocument &document) {
    return query(document, {{"query", "document"}}).value("undo_depth").toInt();
}

// The drawing tools behave as the sketcher's; what they drew is taken back at the end.
void sketching(cadcat::NgDocument &document, cadcat::NgDrawingStage &stage, mitcad::drawings::DrawingSheetView &view) {
    using Tool = cadcat::NgDrawingStage::Tool;
    const int depth = depth_of(document);
    int count = view.annotations().size();
    const auto last = [&] {
        const mitcad::drawings::SheetAnnotation *found = nullptr;
        for (const auto &note : view.annotations()) {
            if (found == nullptr || note.id > found->id) {
                found = &note;
            }
        }
        return found;
    };
    const auto near = [](const QPointF &a, const QPointF &b) { return QLineF(a, b).length() < 0.05; };
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    stage.begin_tool(Tool::Line);
    click(view, QPointF(300, 130));
    click(view, QPointF(360, 131));
    check(view.annotations().size() == count + 1 && !last()->lines.isEmpty() && std::abs(last()->lines.first().dy()) < 0.01, "a line near horizontal is horizontal");
    click(view, QPointF(359.2, 170));
    check(view.annotations().size() == count + 2 && std::abs(last()->lines.first().dx()) < 0.01, "the chain goes on, vertical");
    click(view, QPointF(300.8, 130.7));
    check(view.annotations().size() == count + 3 && near(last()->lines.first().p2(), QPointF(300, 130)), "a click near the start takes it and closes the chain");
    click(view, QPointF(310, 190));
    check(view.annotations().size() == count + 3, "a closed chain does not go on");
    QApplication::sendEvent(&view, &esc);
    check(stage.tool() == Tool::Line, "Esc lets go of the line begun, the tool stays");
    QApplication::sendEvent(&view, &esc);
    check(stage.tool() == Tool::None, "a second Esc ends the tool");
    count += 3;
    {
        using Arc = cadcat::NgDrawingStage::ChainArc;
        const auto passes = [&](const QPointF &p) {
            for (const QLineF &piece : last()->lines) {
                if (QLineF(piece.p1(), p).length() < 1.5 || QLineF(piece.p2(), p).length() < 1.5) {
                    return true;
                }
            }
            return false;
        };
        stage.begin_tool(Tool::Line);
        click(view, QPointF(30, 265));
        check(!stage.tangent_possible(), "no tangent arc where nothing is drawn to");
        click(view, QPointF(60, 265));
        check(stage.tangent_possible(), "a tangent arc is offered after a line");
        stage.continue_chain(Arc::Tangent);
        click(view, QPointF(60, 285));
        check(view.annotations().size() == count + 2 && last()->type == QLatin1String("arc") && passes(QPointF(70, 275)), "the line goes on with a tangent arc");
        check(stage.chain_arc() == Arc::None && stage.chain_in_flight(), "after the arc a line again");
        click(view, QPointF(30, 285));
        check(view.annotations().size() == count + 3 && last()->type == QLatin1String("line"), "and the line after the arc");
        stage.continue_chain(Arc::ThreePoint);
        click(view, QPointF(20, 275));
        check(view.annotations().size() == count + 3, "the middle click of a three point arc draws nothing yet");
        click(view, QPointF(30, 265));
        check(view.annotations().size() == count + 4 && last()->type == QLatin1String("arc") && passes(QPointF(20, 275)) && !stage.chain_in_flight(), "a three point arc closes the outline");
        click(view, QPointF(100, 275));
        stage.continue_chain(Arc::ThreePoint);
        QApplication::sendEvent(&view, &esc);
        check(stage.chain_arc() == Arc::None && stage.chain_in_flight(), "Esc gives up the arc, the line goes on");
        const QString shot = qEnvironmentVariable("MODELETA_DRAW_SHOT");
        stage.begin_tool(Tool::None);
        if (!shot.isEmpty()) {
            view.selectAnnotation(last()->id);
            move_to(view, QPointF(45, 265));
            stage.fit();
            wait(400);
            stage.grab().save(shot);
            view.clearSelection();
        }
        count += 4;
    }
    stage.begin_tool(Tool::Slot);
    click(view, QPointF(300, 210));
    click(view, QPointF(350, 210));
    click(view, QPointF(325, 222));
    check(view.annotations().size() == count + 4, "an elongated hole: two lines and two arcs");
    count += 4;
    stage.begin_tool(Tool::Hexagon);
    click(view, QPointF(390, 160));
    click(view, QPointF(405, 160));
    check(view.annotations().size() == count + 6, "a hexagon");
    count += 6;
    stage.begin_tool(Tool::RectangleOriented);
    click(view, QPointF(370, 90));
    click(view, QPointF(400, 110));
    click(view, QPointF(375, 120));
    check(view.annotations().size() == count + 4, "an oriented rectangle");
    count += 4;
    stage.begin_tool(Tool::Arc);
    click(view, QPointF(240, 130));
    click(view, QPointF(255, 145));
    click(view, QPointF(270, 130));
    const auto *arc = last();
    const auto passes = [&](const QPointF &p) {
        for (const QLineF &piece : arc->lines) {
            if (QLineF(piece.p1(), p).length() < 1.5 || QLineF(piece.p2(), p).length() < 1.5) {
                return true;
            }
        }
        return false;
    };
    check(view.annotations().size() == count + 1 && arc->type == QLatin1String("arc") && passes(QPointF(255, 145)) && !passes(QPointF(255, 115)),
          "a three point arc goes through its middle click");
    stage.begin_tool(Tool::Circle3);
    click(view, QPointF(240, 180));
    click(view, QPointF(255, 195));
    click(view, QPointF(270, 180));
    check(view.annotations().size() == count + 2 && last()->box.normalized().contains(QPointF(255, 166)), "a circle through three points");
    stage.begin_tool(Tool::None);
    while (depth_of(document) > depth) {
        stage.runModelCommand({{"cmd", "undo"}});
    }
    wait(200);
}

// CADCAT's own commands (NgDrawingStageExtras.cpp) on a second, empty sheet of paper: a new drawing.
void extras(cadcat::NgDocument &document, cadcat::NgDrawingStage &stage, mitcad::drawings::DrawingSheetView &view, const QString &picture_to) {
    using Tool = cadcat::NgDrawingStage::Tool;
    const QString drawing = command(document, {{"cmd", "add_drawing"}, {"size", "A3"}}).value("drawing").toString();
    stage.open(drawing);
    wait(300);
    QTemporaryDir folder;

    stage.begin_tool(Tool::EmptyView);
    click(view, QPointF(80, 200));
    check(view.views().size() == 1, "an empty view by a click");
    stage.runModelCommand({{"cmd", "edit_drawing_sheet"}, {"drawing", drawing}, {"annotations", QJsonObject{{"dimensions", true}}}});
    check(!QJsonDocument(query(document, {{"query", "drawing"}, {"drawing", drawing}, {"geometry", true}})).toJson(QJsonDocument::Compact).contains("\"class\":\"dimension\""),
          "an empty view gets no automatic dimensions");
    stage.runModelCommand({{"cmd", "undo"}});

    // Lines drawn in a view go into its sketch layer, where the solver keeps what joins and what runs along an axis.
    {
        const QPointF middle = view.views().first().box.center();
        const int before_lines = depth_of(document);
        stage.begin_tool(Tool::Line);
        click(view, middle + QPointF(-10, -5));
        click(view, middle + QPointF(10, -5));
        click(view, middle + QPointF(10, 10));
        stage.begin_tool(Tool::None);
        const QJsonArray sheets = query(document, {{"query", "drawing"}, {"drawing", drawing}, {"geometry", true}}).value("sheets").toArray();
        const QJsonObject layer = sheets.at(0).toObject().value("views").toArray().at(0).toObject().value("sketches").toArray().at(0).toObject();
        check(layer.value("points").toArray().size() == 3 && layer.value("curves").toArray().size() == 2, "two lines of a chain share their middle point");
        check(layer.value("constraints").toArray().size() == 2, "the horizontal and the vertical line stay so");
        check(depth_of(document) == before_lines + 2, "each line is one undo step");
        // The screen has marks for what the solver holds; the paper has none.
        check(layer.value("marks").toArray().size() == 3, "marks for the horizontal, the vertical and the joint");
        // A click picks a line of the layer, Delete takes it with what hangs on it.
        int newest = 0;
        for (const auto &note : view.annotations()) {
            newest = std::max(newest, note.id);
        }
        view.selectAnnotation(newest);
        stage.remove_selected();
        const QJsonArray after = query(document, {{"query", "drawing"}, {"drawing", drawing}, {"geometry", true}}).value("sheets").toArray();
        const QJsonObject rest = after.at(0).toObject().value("views").toArray().at(0).toObject().value("sketches").toArray().at(0).toObject();
        check(rest.value("curves").toArray().size() == 1 && rest.value("points").toArray().size() == 2, "a deleted line leaves one line");
        check(rest.value("marks").toArray().size() == 1, "the joint and the line's own mark went with it");
        stage.runModelCommand({{"cmd", "undo"}});
        stage.runModelCommand({{"cmd", "undo"}});
        stage.runModelCommand({{"cmd", "undo"}});
    }

    QFile dxf(folder.filePath("plate.dxf"));
    dxf.open(QIODevice::WriteOnly);
    dxf.write("0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n4\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n"
              "0\nLINE\n8\n0\n10\n0\n20\n0\n11\n600\n21\n0\n0\nLINE\n8\n0\n10\n600\n20\n0\n11\n600\n21\n300\n"
              "0\nCIRCLE\n8\n0\n10\n300\n20\n150\n40\n50\n0\nENDSEC\n0\nEOF\n");
    dxf.close();
    int before = depth_of(document);
    check(stage.insert_dxf(dxf.fileName()) && view.views().size() == 2 && view.annotations().size() == 3, "a DXF as a view of its own");
    check(depth_of(document) == before + 1, "the DXF is one undo step");
    const QRectF placed_box = view.views().last().box;
    check(QRectF(0, 0, 420, 297).contains(placed_box), "the DXF stands on the sheet");

    QImage image(200, 100, QImage::Format_RGB32);
    image.fill(QColor(200, 220, 240));
    {
        QPainter painter(&image);
        painter.setPen(QPen(Qt::darkRed, 5));
        painter.drawRect(10, 10, 180, 80);
        painter.drawLine(0, 0, 200, 100);
    }
    image.save(folder.filePath("photo.png"));
    int count = view.annotations().size();
    stage.insert_picture(folder.filePath("photo.png"), 100);
    click(view, QPointF(280, 232));
    check(view.annotations().size() == count + 1, "a picture by a click on its corner");
    int picture = 0;
    for (const auto &note : view.annotations()) {
        if (note.type == QLatin1String("image")) {
            picture = note.id;
        }
    }
    // Two points 50 mm apart on the paper are said to be 100 mm: the picture is twice as large.
    stage.answer_distance([] { return 100.0; });
    stage.begin_calibrate(picture);
    click(view, QPointF(290, 242));
    click(view, QPointF(340, 242));
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &esc);
    wait(200);
    const auto *calibrated = view.annotation(picture);
    // The distance is one on the part: in a view of 1:2 it is half as long on the paper.
    double ratio = 1.0;
    if (const auto *on = calibrated != nullptr ? view.view(calibrated->view) : nullptr) {
        const QStringList parts = on->json.value("scale_text").toString().split(':');
        ratio = parts.size() == 2 ? parts.at(0).toDouble() / parts.at(1).toDouble() : 1.0;
    }
    check(calibrated != nullptr && std::abs(calibrated->box.width() - 200 * ratio) < 0.5, "the picture calibrated by one distance");

    count = view.annotations().size();
    stage.set_color(QColor(200, 0, 0));
    stage.set_pen("thick", "continuous");
    stage.begin_tool(Tool::Line);
    click(view, QPointF(60, 60));
    click(view, QPointF(100, 90));
    click(view, QPointF(140, 60));
    stage.begin_tool(Tool::Rectangle);
    click(view, QPointF(160, 40));
    before = depth_of(document);
    click(view, QPointF(200, 70));
    check(view.annotations().size() == count + 6, "a polyline of two lines and a rectangle");
    check(depth_of(document) == before + 1, "the rectangle is one undo step");
    stage.begin_tool(Tool::Circle);
    click(view, QPointF(230, 60));
    click(view, QPointF(245, 60));
    check(view.annotations().size() == count + 7, "a circle");
    stage.begin_tool(Tool::None);
    stage.set_pen("thin", "continuous");
    stage.start_tool("drawing.line", {{"width", stage.pen_width()}, {"pattern", stage.pen_pattern()}});
    click(view, QPointF(270, 50));
    click(view, QPointF(330, 70));
    check(view.annotations().size() == count + 8, "the environment's line");
    const QByteArray sheet = QJsonDocument(query(document, {{"query", "drawing"}, {"drawing", drawing}, {"geometry", true}})).toJson(QJsonDocument::Compact);
    check(sheet.count("\"color\":\"#c80000\"") == 8, "all that was drawn has the pen's colour");
    stage.start_tool("drawing.line");   // (the same tool again ends it)
    stage.set_color(QColor());

    const int first = view.annotations().last().id;
    const int all = view.annotations().size();
    view.selectAnnotation(first);
    stage.hide_selected();
    check(view.annotations().size() == all - 1 && !stage.hidden_state().isEmpty(), "an element hidden");
    stage.set_swapped(true);
    check(view.annotations().size() == 1 && view.annotations().first().id == first, "the hidden space shows it alone");
    view.selectAnnotation(first);
    stage.hide_selected();
    stage.set_swapped(false);
    check(view.annotations().size() == all && stage.hidden_state().isEmpty(), "and brought back");
    sketching(document, stage, view);
    view.selectView(view.views().first().id);
    stage.hide_selected();
    check(view.views().size() == 1, "a view hidden");
    stage.set_hidden_state({});
    check(view.views().size() == 2, "the hidden state taken away");

    stage.set_layers(true, false, true);
    check(view.annotations().isEmpty(), "the 2D layer off");
    stage.set_layers(true, true, true);
    check(view.annotations().size() == all, "the 2D layer on");
    // A text with its letters (a serif, bold, underlined text on the sheet and a view's label of several lines): the sheet takes them.
    check(stage.runModelCommand({{"cmd", "add_drawing_annotation"}, {"drawing", drawing}, {"type", "text"}, {"sheet", 0}, {"at", QJsonArray{40, 40}},
                                 {"text", "Serif\nbold"}, {"text_format", QJsonObject{{"font", "serif"}, {"bold", true}, {"underline", true}}}}),
          "a text with its letters is added");
    bool formatted = false;
    for (const mitcad::drawings::SheetAnnotation &note : view.annotations()) {
        formatted = formatted || (note.type == QLatin1String("text") && note.json.value("format").toObject().value("font").toString() == QLatin1String("serif"));
    }
    check(formatted, "the sheet's annotation of the text holds its letters");
    check(stage.runModelCommand({{"cmd", "edit_drawing_view"}, {"drawing", drawing}, {"view", view.views().first().id}, {"label", "FRONT\nscale"},
                                 {"label_format", QJsonObject{{"font", "mono"}, {"italic", true}}}, {"label_height", 4}}),
          "a label with its letters and two lines");
    wait(100);
    check(view.grab().width() > 0, "the sheet paints the texts of other letters");
    // The tree: the sheet, its two views and what is drawn; a click on a view there selects it on the sheet.
    wait(200);
    QTreeWidget &tree = *stage.tree();
    int views_listed = 0, notes_listed = 0;
    QTreeWidgetItem *second = nullptr;
    for (QTreeWidgetItemIterator it(&tree); *it != nullptr; ++it) {
        const QString kind = (*it)->data(0, Qt::UserRole).toString();
        views_listed += kind == "view" ? 1 : 0;
        notes_listed += kind == "note" ? 1 : 0;
        if (kind == "view") {
            second = *it;
        }
    }
    check(tree.topLevelItemCount() == 1 && views_listed == 2 && notes_listed == all + 1, "the tree lists the sheet, its views and annotations");
    if (second != nullptr) {
        tree.setCurrentItem(second);
        check(view.selectedView() == second->data(0, Qt::UserRole + 1).toInt(), "a view picked in the tree is selected on the sheet");
    }
    stage.set_frames_shown(true);
    stage.fit();
    wait(300);
    if (!picture_to.isEmpty()) {
        stage.grab().save(picture_to);
    }
    stage.set_frames_shown(false);

    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(folder.filePath("sheet.pdf"));
    check(stage.print_to(printer) && QFile(folder.filePath("sheet.pdf")).size() > 3000, "printed to a PDF");
    if (!picture_to.isEmpty()) {
        QFile::remove(picture_to + ".pdf");
        QFile::copy(folder.filePath("sheet.pdf"), picture_to + ".pdf");
    }
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("CADCAT-test"));   // the user's own settings stay as they are
    QCoreApplication::setApplicationName(QStringLiteral("drawing-stage"));
    QSettings().clear();
    auto document = cadcat::NgDocument::new_part();
    QString sketch = command(*document, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
    command(*document, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{100, 60}}});
    extrude(*document, sketch, "new_body");
    sketch = command(*document, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
    command(*document, {{"cmd", "sketch.circle"}, {"sketch", sketch}, {"mode", "center"}, {"center", QJsonArray{70, 40}}, {"radius", 8}});
    extrude(*document, sketch, "cut");
    const QString drawing = command(*document, {{"cmd", "add_drawing"}, {"size", "A4"}}).value("drawing").toString();
    command(*document, {{"cmd", "add_drawing_view"}, {"drawing", drawing}, {"type", "base"}, {"scale", "1:1"},
                        {"direction", QJsonObject{{"toward_eye", QJsonArray{0, 0, 1}}, {"up", QJsonArray{0, 1, 0}}}}, {"at", QJsonArray{130, 120}}});

    cadcat::NgDrawingStage stage(document.get(), QStringLiteral("Deska"));
    stage.setAttribute(Qt::WA_DontShowOnScreen);
    stage.resize(1400, 900);
    stage.show();
    stage.status = [](const QString &message) { std::printf("status: %s\n", message.toUtf8().constData()); };
    if (!stage.open(drawing)) {
        std::printf("FAIL the drawing does not open\n");
        return 1;
    }
    wait(500);
    auto *view = stage.findChild<mitcad::drawings::DrawingSheetView *>();
    if (view == nullptr || view->views().isEmpty()) {
        std::printf("FAIL no view on the sheet\n");
        return 1;
    }
    const QRectF box = view->views().first().box;
    const double low = std::min(box.top(), box.bottom());
    {   // a line drawn from near a corner of the part takes the corner
        stage.begin_tool(cadcat::NgDrawingStage::Tool::Line);
        click(*view, QPointF(box.left() + 0.9, low + 0.8));
        click(*view, QPointF(box.left() + 99.2, low + 59.3));
        check(view->annotations().size() == 1 && !view->annotations().first().lines.isEmpty()
                  && QLineF(view->annotations().first().lines.first().p1(), QPointF(box.left(), low)).length() < 0.05
                  && QLineF(view->annotations().first().lines.first().p2(), QPointF(box.left() + 100, low + 60)).length() < 0.05,
              "a line takes the corners of the part in the view");
        stage.begin_tool(cadcat::NgDrawingStage::Tool::None);
        stage.runModelCommand({{"cmd", "undo"}});
        wait(200);
    }
    stage.workspace().startTool(QStringLiteral("drawing.dimension"));
    wait(200);
    click(*view, QPointF(box.left() + 25, low));
    click(*view, QPointF(box.left() + 70, low + 40));
    move_to(*view, QPointF(box.right() + 15, low + 20));
    if (argc > 1) {
        stage.grab().save(QString::fromLocal8Bit(argv[1]));
    }
    click(*view, QPointF(box.right() + 15, low + 20));
    const QString answer = QString::fromUtf8(QJsonDocument(query(*document, {{"query", "drawing"}, {"drawing", drawing}, {"geometry", true}})).toJson(QJsonDocument::Compact));
    const bool made = answer.contains(QStringLiteral("\"annotations\":[1")) && answer.contains(QStringLiteral("\"40\""));
    std::printf("%s\n", made ? "drawing stage: the dimension 40 is made" : "FAIL no dimension of 40");
    // As the shell does it: a direction picked in the 3D window, then a click on the sheet; then the toolbar's other calls.
    const int before = view->views().size();
    stage.begin_base_view(QJsonObject{{"toward_eye", QJsonArray{0, -1, 0}}, {"up", QJsonArray{0, 0, 1}}});
    wait(200);
    click(*view, QPointF(230, 60));
    const bool placed = view->views().size() == before + 1;
    if (!placed) {
        std::printf("FAIL no view along the picked direction\n");
    }
    stage.start_tool(QStringLiteral("drawing.dimension"), {{QStringLiteral("type"), QStringLiteral("radius")}});
    stage.fit();
    wait(200);
    if (argc > 2) {
        stage.grab().save(QString::fromLocal8Bit(argv[2]));
    }
    extras(*document, stage, *view, argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString());
    return made && placed && failures == 0 ? 0 : 1;
}
