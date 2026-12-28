// SPDX-License-Identifier: MIT
// The further tools of MitCad's sketch palette (docs/DIL-0.3.md): each is a row of clicks that makes one kernel command.
#include "NgSketcher.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <algorithm>
#include <cmath>

#include <QMap>
#include <QScopeGuard>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>

namespace cadcat {

// NgSketcher.cpp
bool ng_curve_from_entity(const QJsonObject &entity, NgSketchCurve &curve);
bool arc_through(const double (&a)[2], const double (&b)[2], const double (&c)[2], NgSketchCurve &out);

namespace {

constexpr double kShort = 1e-6;

QJsonArray at(double u, double v) { return QJsonArray{u, v}; }

QByteArray text_of(const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

QString words(const char *source) { return QCoreApplication::translate("cadcat", source); }

NgSketchCurve straight(double au, double av, double bu, double bv) {
    NgSketchCurve curve;
    curve.kind = NgSketchCurve::Kind::Line;
    curve.a[0] = au;
    curve.a[1] = av;
    curve.b[0] = bu;
    curve.b[1] = bv;
    return curve;
}

}  // namespace

bool NgSketcher::more_pick_tool() const {
    return tool_ == Tool::SplitPoint || tool_ == Tool::Chamfer || tool_ == Tool::Extend || tool_ == Tool::ExtendMeet || tool_ == Tool::CircleTan2
           || (tool_ == Tool::ArcTangent && clicks_ == 0);
}

bool NgSketcher::more_draw_tool() const {
    switch (tool_) {
    case Tool::LineMid:
    case Tool::RectRounded:
    case Tool::SlotOverall:
    case Tool::Slot3Arc:
    case Tool::PolygonEdge:
    case Tool::SlotCenter:
    case Tool::SlotArc:
    case Tool::Circle2:
    case Tool::ArcTangent:
    case Tool::PolygonIn:
    case Tool::PolygonOut:
    case Tool::Conic:
    case Tool::Text:
        return true;
    default:
        return false;
    }
}

bool NgSketcher::more_run(QJsonObject command, bool flag_construction) {
    command.insert(QStringLiteral("sketch"), uid_);
    if (flag_construction && construction_) {
        command.insert(QStringLiteral("construction"), true);
    }
    if (!run(text_of(command))) {
        return false;
    }
    reload();
    emit changed();
    return true;
}

void NgSketcher::more_pick(double u, double v) {
    if (tool_ == Tool::ArcTangent) {
        const Point *end = point_near(u, v);
        if (end == nullptr) {
            emit status(words("Tangent arc: click the end of a line or an arc"));
            return;
        }
        first_id_ = end->id;
        first_[0] = end->u;
        first_[1] = end->v;
        clicks_ = 1;
        emit status(words("Tangent arc: click where it ends"));
        return;
    }
    if (tool_ == Tool::SplitPoint) {
        if (const Point *point = point_near(u, v)) {   // curves meeting in one point are taken apart
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.separate_point")}, {QStringLiteral("point"), point->id}}, false);
            return;
        }
    }
    const Curve *curve = curve_near(u, v);
    if (curve == nullptr) {
        return;
    }
    if (tool_ == Tool::SplitPoint) {
        more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.break")}, {QStringLiteral("curve"), curve->id},
                             {QStringLiteral("at"), at(u, v)}, {QStringLiteral("mode"), QStringLiteral("point")}},
                 false);
        return;
    }
    if (tool_ == Tool::Extend) {
        more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.extend")}, {QStringLiteral("curve"), curve->id},
                             {QStringLiteral("at"), at(u, v)}},
                 false);
        return;
    }
    if (more_first_.isEmpty()) {
        more_first_ = curve->id;
        more_at_ = QPointF(u, v);
        draw_selection();
        emit status(words("Click the second element"));
        return;
    }
    if (curve->id == more_first_) {
        return;
    }
    const QString first = more_first_;
    const QString second = curve->id;
    const QPointF first_at = more_at_;
    more_first_.clear();
    if (tool_ == Tool::ExtendMeet) {
        more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.extend_to_meet")}, {QStringLiteral("a"), first},
                             {QStringLiteral("b"), second}, {QStringLiteral("at_a"), at(first_at.x(), first_at.y())},
                             {QStringLiteral("at_b"), at(u, v)}},
                 false);
    } else if (tool_ == Tool::Chamfer) {
        double distance = 5.0;
        if (ask_value(words("Chamfer distance (mm)"), distance)) {
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.chamfer")}, {QStringLiteral("a"), first},
                                 {QStringLiteral("b"), second}, {QStringLiteral("distance"), distance}},
                     false);
        }
    } else {   // a circle tangent to two lines
        double radius = 10.0;
        if (ask_value(words("Radius (mm)"), radius)) {
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.circle")},
                                 {QStringLiteral("mode"), QStringLiteral("two_tangent")},
                                 {QStringLiteral("lines"), QJsonArray{first, second}}, {QStringLiteral("radius"), radius},
                                 {QStringLiteral("near"), at((first_at.x() + u) / 2.0, (first_at.y() + v) / 2.0)}},
                     true);
        }
    }
}

void NgSketcher::more_draw(double u, double v, const QString &snap_id) {
    const QJsonValue here = snap_id.isEmpty() ? QJsonValue(at(u, v)) : QJsonValue(snap_id);
    if (tool_ == Tool::Text) {
        QDialog dialog(surface_.widget());
        dialog.setWindowTitle(words("Sketch text"));
        QFormLayout form(&dialog);
        QLineEdit written(&dialog);
        QDoubleSpinBox height(&dialog);
        height.setRange(0.1, 10000);
        height.setValue(10);
        height.setSuffix(QStringLiteral(" mm"));
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form.addRow(words("Text:"), &written);
        form.addRow(words("Text height:"), &height);
        form.addRow(&buttons);
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() == QDialog::Accepted && !written.text().trimmed().isEmpty()) {
            add_text(u, v, written.text(), height.value());
        }
        return;
    }
    if (tool_ == Tool::ArcTangent) {   // its first click took the end of a curve
        cancel_in_flight_keeping([this, &here] {
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.arc")}, {QStringLiteral("mode"), QStringLiteral("tangent")},
                                 {QStringLiteral("from"), first_id_}, {QStringLiteral("end"), here}},
                     true);
        });
        return;
    }
    if (!more_points_.empty() && std::hypot(u - more_points_.back().x(), v - more_points_.back().y()) < kShort) {
        return;
    }
    more_points_.push_back(QPointF(u, v));
    more_values_.push_back(here);
    const std::size_t count = more_points_.size();
    clicks_ = static_cast<int>(count);   // Esc and the preview know something is in flight
    if (count == 1) {
        first_[0] = u;
        first_[1] = v;
    } else if (count == 2) {
        second_[0] = u;
        second_[1] = v;
    }
    const std::size_t needed = tool_ == Tool::SlotArc || tool_ == Tool::Slot3Arc ? 4 : tool_ == Tool::SlotCenter || tool_ == Tool::SlotOverall || tool_ == Tool::Conic ? 3 : 2;
    if (count < needed) {
        emit status(words("Click point %1 of %2").arg(count + 1).arg(needed));
        return;
    }
    const std::vector<QPointF> points = more_points_;
    const std::vector<QJsonValue> values = more_values_;
    const Tool tool = tool_;
    more_points_.clear();
    more_values_.clear();
    clicks_ = 0;
    // The shape under the pointer stays while a radius or a number of sides is asked, and goes with every way out.
    const auto clear_preview = qScopeGuard([this] { show({}); });
    QJsonObject command;
    switch (tool) {
    case Tool::LineMid:
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("mode"), QStringLiteral("midpoint")},
                              {QStringLiteral("center"), values[0]}, {QStringLiteral("end"), values[1]}};
        break;
    case Tool::RectRounded: {
        double radius = 5.0;
        if (!ask_value(words("Radius (mm)"), radius)) {
            return;
        }
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.rectangle")}, {QStringLiteral("mode"), QStringLiteral("two_point")},
                              {QStringLiteral("a"), values[0]}, {QStringLiteral("b"), values[1]}, {QStringLiteral("radius"), radius}};
        break;
    }
    case Tool::Circle2:
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.circle")}, {QStringLiteral("mode"), QStringLiteral("two_point")},
                              {QStringLiteral("a"), values[0]}, {QStringLiteral("b"), values[1]}};
        break;
    case Tool::PolygonIn:
    case Tool::PolygonOut: {
        double sides = 6;
        if (!ask_value(words("Number of sides"), sides) || sides < 3) {
            return;
        }
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.polygon")}, {QStringLiteral("center"), values[0]},
                              {QStringLiteral("vertex"), values[1]}, {QStringLiteral("sides"), static_cast<int>(std::lround(sides))},
                              {QStringLiteral("inscribed"), tool == Tool::PolygonIn}};
        break;
    }
    case Tool::SlotCenter: {
        const QPointF along = points[1] - points[0];
        const double length = std::hypot(along.x(), along.y());
        const double across = std::abs(along.x() * (points[2].y() - points[0].y()) - along.y() * (points[2].x() - points[0].x())) / length;
        if (across < kShort) {
            return;
        }
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.slot")}, {QStringLiteral("mode"), QStringLiteral("center_point")},
                              {QStringLiteral("center"), values[0]}, {QStringLiteral("end"), values[1]},
                              {QStringLiteral("width"), 2.0 * across}};
        break;
    }
    case Tool::SlotArc: {
        const double radius = std::hypot(points[1].x() - points[0].x(), points[1].y() - points[0].y());
        const double reach_out = std::hypot(points[3].x() - points[0].x(), points[3].y() - points[0].y());
        const double half = std::abs(reach_out - radius);
        if (half < kShort) {
            return;
        }
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.slot")}, {QStringLiteral("mode"), QStringLiteral("arc")},
                              {QStringLiteral("center"), values[0]}, {QStringLiteral("start"), values[1]},
                              {QStringLiteral("end"), at(points[2].x(), points[2].y())}, {QStringLiteral("width"), 2.0 * half}};
        break;
    }
    case Tool::SlotOverall: {
        const QPointF along = points[1] - points[0];
        const double length = std::hypot(along.x(), along.y());
        const double width = 2.0 * std::abs(along.x() * (points[2].y() - points[0].y()) - along.y() * (points[2].x() - points[0].x())) / length;
        if (width < kShort || width >= length) {
            emit status(words("The width must be smaller than the overall length"));
            return;
        }
        const QPointF inset = along / length * (width / 2.0);
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.slot")}, {QStringLiteral("mode"), QStringLiteral("center_to_center")},
                              {QStringLiteral("a"), at(points[0].x() + inset.x(), points[0].y() + inset.y())},
                              {QStringLiteral("b"), at(points[1].x() - inset.x(), points[1].y() - inset.y())},
                              {QStringLiteral("width"), width}};
        break;
    }
    case Tool::Slot3Arc: {   // start, end, a point on the arc, the half width
        const double a[2] = {points[0].x(), points[0].y()};
        const double b[2] = {points[2].x(), points[2].y()};
        const double c[2] = {points[1].x(), points[1].y()};
        NgSketchCurve arc;
        if (!arc_through(a, b, c, arc)) {
            return;
        }
        const double half = std::abs(std::hypot(points[3].x() - arc.a[0], points[3].y() - arc.a[1]) - arc.radius);
        if (half < kShort) {
            return;
        }
        // The arc runs counterclockwise from its start angle; the slot takes its ends in that order.
        const double first = std::atan2(a[1] - arc.a[1], a[0] - arc.a[0]);
        const bool from_first = std::abs(std::remainder(first - arc.start_angle, 6.283185307179586)) < 1e-6;
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.slot")}, {QStringLiteral("mode"), QStringLiteral("arc")},
                              {QStringLiteral("center"), at(arc.a[0], arc.a[1])},
                              {QStringLiteral("start"), values[from_first ? 0 : 1]},
                              {QStringLiteral("end"), from_first ? at(c[0], c[1]) : at(a[0], a[1])},
                              {QStringLiteral("width"), 2.0 * half}};
        break;
    }
    case Tool::PolygonEdge: {   // the two ends of one side, the polygon to its left
        double sides = 6;
        if (!ask_value(words("Number of sides"), sides) || sides < 3) {
            return;
        }
        const int n = static_cast<int>(std::lround(sides));
        const QPointF along = points[1] - points[0];
        const double length = std::hypot(along.x(), along.y());
        const double apothem = length / 2.0 / std::tan(3.14159265358979323846 / n);
        const QPointF middle = (points[0] + points[1]) / 2.0;
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.polygon")},
                              {QStringLiteral("center"), at(middle.x() - along.y() / length * apothem, middle.y() + along.x() / length * apothem)},
                              {QStringLiteral("vertex"), values[0]}, {QStringLiteral("sides"), n}, {QStringLiteral("inscribed"), true}};
        break;
    }
    case Tool::Conic:
        command = QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.conic")}, {QStringLiteral("start"), values[0]},
                              {QStringLiteral("end"), values[1]}, {QStringLiteral("apex"), values[2]}};
        break;
    default:
        return;
    }
    show({});
    if (more_run(command, true)) {
        anchor_at_origin();
    }
}

void NgSketcher::more_preview(double u, double v) {
    std::vector<NgSketchCurve> preview;
    const std::size_t count = more_points_.size();
    if (tool_ == Tool::RectRounded) {
        preview = {straight(first_[0], first_[1], u, first_[1]), straight(u, first_[1], u, v), straight(u, v, first_[0], v),
                   straight(first_[0], v, first_[0], first_[1])};
    } else if (tool_ == Tool::LineMid) {
        preview.push_back(straight(2 * first_[0] - u, 2 * first_[1] - v, u, v));
    } else if (tool_ == Tool::PolygonIn || tool_ == Tool::PolygonOut || tool_ == Tool::Circle2) {
        NgSketchCurve circle;
        circle.kind = NgSketchCurve::Kind::Circle;
        const bool across = tool_ == Tool::Circle2;
        circle.a[0] = across ? (first_[0] + u) / 2 : first_[0];
        circle.a[1] = across ? (first_[1] + v) / 2 : first_[1];
        circle.radius = std::hypot(u - first_[0], v - first_[1]) / (across ? 2 : 1);
        preview.push_back(circle);
    } else if (count >= 2) {
        preview.push_back(straight(first_[0], first_[1], second_[0], second_[1]));
        preview.push_back(straight(second_[0], second_[1], u, v));
    } else {
        preview.push_back(straight(first_[0], first_[1], u, v));
    }
    show(preview);
}

bool NgSketcher::add_text(double u, double v, const QString &written, double height) {
    return more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_text")}, {QStringLiteral("text"), written},
                                {QStringLiteral("at"), at(u, v)}, {QStringLiteral("height"), height}},
                    false);
}

void NgSketcher::auto_constrain() {
    if (active_) {
        more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.auto_constrain")}}, false);
    }
}

void NgSketcher::import_drawing(const QString &path) {
    if (!active_ || path.isEmpty()) {
        return;
    }
    const bool svg = QFileInfo(path).suffix().compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0;
    more_run(QJsonObject{{QStringLiteral("cmd"), svg ? QStringLiteral("sketch.import_svg") : QStringLiteral("sketch.import_dxf")},
                         {QStringLiteral("path"), path}},
             false);
}

// Symmetry (two points and a line, or two curves and a line picked last) and curvature (a spline and the curve it joins).
bool NgSketcher::extra_constraint(const QString &kind, const std::vector<QString> &points, const std::vector<QString> &curves) {
    QJsonObject constraint;
    if (kind == QLatin1String("symmetric")) {
        if (points.size() == 2 && curves.size() == 1) {
            constraint = QJsonObject{{QStringLiteral("a"), points[0]}, {QStringLiteral("b"), points[1]}, {QStringLiteral("axis"), curves[0]}};
        } else if (curves.size() == 3) {
            constraint = QJsonObject{{QStringLiteral("a"), curves[0]}, {QStringLiteral("b"), curves[1]}, {QStringLiteral("axis"), curves[2]}};
        } else {
            return false;
        }
    } else if (kind == QLatin1String("smooth") && curves.size() == 2) {
        const Curve *first = curve_by_id(curves[0]);
        const bool spline_first = first != nullptr && first->kind == NgSketchCurve::Kind::Polyline;
        constraint = QJsonObject{{QStringLiteral("a"), curves[spline_first ? 0 : 1]}, {QStringLiteral("b"), curves[spline_first ? 1 : 0]}};
    } else {
        return false;
    }
    constraint.insert(QStringLiteral("type"), kind);
    if (more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")}, {QStringLiteral("constraint"), constraint}},
                 false)) {
        clear_picks();
        draw_selection();
    }
    return true;
}

std::vector<std::pair<QString, NgSketchCurve>> ng_text_curves(const QJsonArray &texts) {
    std::vector<std::pair<QString, NgSketchCurve>> out;
    for (const QJsonValue &text : texts) {
        const QString id = QStringLiteral("t%1").arg(text.toObject().value(QStringLiteral("id")).toVariant().toString().remove(QLatin1Char('t')));
        for (const QJsonValue &contour : text.toObject().value(QStringLiteral("outline")).toArray()) {
            for (const QJsonValue &piece : contour.toObject().value(QStringLiteral("curves")).toArray()) {
                const QJsonObject geometry = piece.toObject();
                const QString type = geometry.contains(QStringLiteral("degree")) ? QStringLiteral("spline") : QStringLiteral("line");
                NgSketchCurve curve;
                if (ng_curve_from_entity(QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("geometry"), geometry}}, curve)) {
                    out.push_back({id, curve});
                }
            }
        }
    }
    return out;
}

void NgSketcher::draw_texts(const QJsonArray &texts) {
    text_shapes_.clear();
    for (auto &[id, curve] : ng_text_curves(texts)) {
        curve.color = text_picked(id) ? SketchSelected : SketchWhite;
        saved_.push_back(curve);
        std::vector<std::array<double, 2>> along = curve.poly;
        if (along.empty()) {
            along = {{curve.a[0], curve.a[1]}, {curve.b[0], curve.b[1]}};
        }
        text_shapes_.push_back({id, along});
    }
    // A view's layer gives no letters' outlines (the sheet prints the text with its own fonts): the text is picked and
    // moved by a box of about its size.
    for (const QJsonValue &value : texts) {
        const QJsonObject text = value.toObject();
        if (text.contains(QStringLiteral("outline")) || !surface_.draws_curves()) {
            continue;
        }
        const QString id = QStringLiteral("t%1").arg(text.value(QStringLiteral("id")).toVariant().toString().remove(QLatin1Char('t')));
        const QJsonArray at = text.value(QStringLiteral("at")).toArray();
        const double u = at.at(0).toDouble(), v = at.at(1).toDouble(), height = text.value(QStringLiteral("height")).toDouble();
        const double width = 0.7 * height * std::max<qsizetype>(1, text.value(QStringLiteral("text")).toString().size());
        const std::vector<std::array<double, 2>> box{{u, v}, {u + width, v}, {u + width, v + height}, {u, v + height}, {u, v}};
        text_shapes_.push_back({id, box});
        if (text_picked(id)) {
            NgSketchCurve curve;
            curve.kind = NgSketchCurve::Kind::Polyline;
            curve.poly = box;
            curve.color = SketchSelected;
            saved_.push_back(curve);
        }
    }
}

// The text whose letters' box holds the place (the smallest box of those that do).
QString NgSketcher::text_at(double u, double v) const {
    struct Box {
        double lo_u = 1e300, lo_v = 1e300, hi_u = -1e300, hi_v = -1e300;
    };
    QMap<QString, Box> boxes;
    for (const auto &[id, along] : text_shapes_) {
        Box &box = boxes[id];
        for (const auto &point : along) {
            box = {std::min(box.lo_u, point[0]), std::min(box.lo_v, point[1]), std::max(box.hi_u, point[0]), std::max(box.hi_v, point[1])};
        }
    }
    const double near = reach();
    QString found;
    double smallest = 1e300;
    for (auto box = boxes.cbegin(); box != boxes.cend(); ++box) {
        const double area = (box->hi_u - box->lo_u) * (box->hi_v - box->lo_v);
        if (u >= box->lo_u - near && u <= box->hi_u + near && v >= box->lo_v - near && v <= box->hi_v + near && area < smallest) {
            smallest = area;
            found = box.key();
        }
    }
    return found;
}

bool NgSketcher::erase_text(double u, double v) {
    const QString id = text_at(u, v);
    return !id.isEmpty()
        && more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("items"), QJsonArray{id}}}, false);
}

std::vector<NgSketcher::LooseEnd> NgSketcher::loose_ends() const {
    std::vector<QPointF> ends;
    for (const Curve &curve : curves_) {
        if (curve.axis || curve.helper || curve.construction || curve.kind == NgSketchCurve::Kind::Circle) {
            continue;
        }
        if (curve.kind == NgSketchCurve::Kind::Line) {
            ends.push_back({curve.a[0], curve.a[1]});
            ends.push_back({curve.b[0], curve.b[1]});
        } else if (curve.kind == NgSketchCurve::Kind::Arc) {
            for (double angle : {curve.start_angle, curve.end_angle}) {
                ends.push_back({curve.a[0] + curve.radius * std::cos(angle), curve.a[1] + curve.radius * std::sin(angle)});
            }
        } else if (curve.poly.size() > 1) {
            ends.push_back({curve.poly.front()[0], curve.poly.front()[1]});
            ends.push_back({curve.poly.back()[0], curve.poly.back()[1]});
        }
    }
    std::vector<LooseEnd> loose;
    for (std::size_t i = 0; i < ends.size(); ++i) {
        bool met = false;
        for (std::size_t k = 0; k < ends.size() && !met; ++k) {
            met = k != i && std::hypot(ends[i].x() - ends[k].x(), ends[i].y() - ends[k].y()) < 1e-6;
        }
        if (met) {
            continue;
        }
        for (const Point &point : points_) {
            if (!point.axis && std::hypot(ends[i].x() - point.u, ends[i].y() - point.v) < 1e-6) {
                loose.push_back({point.u, point.v, point.id});
                break;
            }
        }
    }
    return loose;
}

int NgSketcher::remove_duplicates() {
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    const auto ends_match = [&near](const double *a, const double *b) { return near(a[0], b[0]) && near(a[1], b[1]); };
    QJsonArray twice;
    for (std::size_t i = 0; i < curves_.size(); ++i) {
        const Curve &one = curves_[i];
        for (std::size_t k = 0; k < i; ++k) {
            const Curve &other = curves_[k];
            if (one.axis || other.axis || one.kind != other.kind || one.construction != other.construction) {
                continue;
            }
            bool same = false;
            if (one.kind == NgSketchCurve::Kind::Line) {
                same = (ends_match(one.a, other.a) && ends_match(one.b, other.b)) || (ends_match(one.a, other.b) && ends_match(one.b, other.a));
            } else if (one.kind == NgSketchCurve::Kind::Circle) {
                same = ends_match(one.a, other.a) && near(one.radius, other.radius);
            } else if (one.kind == NgSketchCurve::Kind::Arc) {
                same = ends_match(one.a, other.a) && near(one.radius, other.radius) && near(one.start_angle, other.start_angle)
                       && near(one.end_angle, other.end_angle);
            } else {
                same = one.poly.size() == other.poly.size() && !one.poly.empty()
                       && std::equal(one.poly.begin(), one.poly.end(), other.poly.begin(),
                                     [&ends_match](const auto &a, const auto &b) { return ends_match(a.data(), b.data()); });
            }
            if (same) {
                twice.append(one.id);
                break;
            }
        }
    }
    if (!twice.isEmpty()) {
        more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("items"), twice}}, false);
    }
    return static_cast<int>(twice.size());
}

// A spline or an ellipse as a chain of lines and arcs, none farther from it than `tolerance`.
bool NgSketcher::replace_with_lines_and_arcs(const QString &id, double tolerance) {
    const Curve *curve = curve_by_id(id);
    if (curve == nullptr || curve->kind != NgSketchCurve::Kind::Polyline || curve->poly.size() < 2) {
        return false;
    }
    const std::vector<std::array<double, 2>> poly = curve->poly;
    const bool construction = curve->construction;
    const auto line_fits = [&](std::size_t i, std::size_t j) {
        const double dx = poly[j][0] - poly[i][0];
        const double dy = poly[j][1] - poly[i][1];
        const double length = std::hypot(dx, dy);
        for (std::size_t k = i + 1; k < j; ++k) {
            if (length < kShort || std::abs(dx * (poly[k][1] - poly[i][1]) - dy * (poly[k][0] - poly[i][0])) / length > tolerance) {
                return false;
            }
        }
        return length >= kShort;
    };
    const auto arc_fits = [&](std::size_t i, std::size_t j) {
        const std::size_t m = (i + j) / 2;
        const double a[2] = {poly[i][0], poly[i][1]};
        const double b[2] = {poly[m][0], poly[m][1]};
        const double c[2] = {poly[j][0], poly[j][1]};
        NgSketchCurve arc;
        if (m == i || !arc_through(a, b, c, arc)) {
            return false;
        }
        for (std::size_t k = i; k <= j; ++k) {
            if (std::abs(std::hypot(poly[k][0] - arc.a[0], poly[k][1] - arc.a[1]) - arc.radius) > tolerance) {
                return false;
            }
        }
        return true;
    };
    QJsonValue start = at(poly.front()[0], poly.front()[1]);
    for (std::size_t i = 0; i + 1 < poly.size();) {
        std::size_t straight_to = i + 1;
        while (straight_to + 1 < poly.size() && line_fits(i, straight_to + 1)) {
            ++straight_to;
        }
        std::size_t round_to = i + 1;
        // Half of a closed curve at the most: an arc must not come back to its start.
        while (round_to + 1 < poly.size() && round_to - i < poly.size() / 2 && arc_fits(i, round_to + 1)) {
            ++round_to;
        }
        const bool round = round_to > straight_to;
        const std::size_t j = round ? round_to : straight_to;
        QJsonObject command{{QStringLiteral("sketch"), uid_}, {QStringLiteral("start"), start},
                            {QStringLiteral("end"), at(poly[j][0], poly[j][1])}, {QStringLiteral("construction"), construction}};
        if (round) {
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.arc"));
            command.insert(QStringLiteral("mode"), QStringLiteral("three_point"));
            command.insert(QStringLiteral("through"), at(poly[(i + j) / 2][0], poly[(i + j) / 2][1]));
        } else {
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.add_line"));
            command.insert(QStringLiteral("mode"), QStringLiteral("two_point"));
        }
        QJsonObject made;
        if (!run(text_of(command), &made)) {
            return false;
        }
        const QString end = made.value(QStringLiteral("inputs")).toObject().value(QStringLiteral("end")).toString();
        start = end.isEmpty() ? QJsonValue(at(poly[j][0], poly[j][1])) : QJsonValue(end);
        i = j;
    }
    return more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("items"), QJsonArray{id}}}, false);
}

void NgSketcher::tidy(const QString &what) {
    if (!active_) {
        return;
    }
    QStringList picked_curves;
    QJsonArray curves;
    QJsonArray everything;
    for (const Pick &pick : selection_) {
        everything.append(pick.id);
        if (!pick.point) {
            picked_curves.append(pick.id);
            curves.append(pick.id);
        }
    }
    const auto need_picks = [this](bool have) {
        if (!have) {
            emit status(words("Select the elements first"));
        }
        return have;
    };
    if (what == QLatin1String("equation")) {
        QDialog dialog(surface_.widget());
        dialog.setWindowTitle(words("Curve from an equation"));
        QFormLayout form(&dialog);
        QLineEdit x(QStringLiteral("t * 10 mm"), &dialog);
        QLineEdit y(QStringLiteral("sin(t * 1 rad) * 10 mm"), &dialog);
        QDoubleSpinBox from(&dialog);
        QDoubleSpinBox to(&dialog);
        from.setRange(-1e6, 1e6);
        to.setRange(-1e6, 1e6);
        to.setValue(6.283);
        from.setDecimals(3);
        to.setDecimals(3);
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form.addRow(QStringLiteral("x(t) ="), &x);
        form.addRow(QStringLiteral("y(t) ="), &y);
        form.addRow(words("t from:"), &from);
        form.addRow(words("t to:"), &to);
        form.addRow(&buttons);
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() == QDialog::Accepted) {
            add_equation_curve(x.text(), y.text(), from.value(), to.value());
        }
    } else if (what == QLatin1String("duplicates")) {
        emit status(words("Duplicate curves removed: %1").arg(remove_duplicates()));
    } else if (what == QLatin1String("join_ends")) {
        double gap = 1.0;
        if (!ask_value(words("Largest gap to close (mm)"), gap)) {
            return;
        }
        std::vector<LooseEnd> ends = loose_ends();
        for (std::size_t i = 0; i < ends.size(); ++i) {
            for (std::size_t k = i + 1; k < ends.size(); ++k) {
                if (!ends[i].point.isEmpty() && !ends[k].point.isEmpty()
                    && std::hypot(ends[i].u - ends[k].u, ends[i].v - ends[k].v) <= gap) {
                    more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                                         {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                                                                    {QStringLiteral("point"), ends[i].point},
                                                                                    {QStringLiteral("entity"), ends[k].point}}}},
                             false);
                    ends[k].point.clear();
                    break;
                }
            }
        }
    } else if (what == QLatin1String("close_line")) {
        std::vector<LooseEnd> ends = loose_ends();
        while (ends.size() >= 2) {   // every open end to its nearest one
            std::size_t best = 1;
            for (std::size_t k = 2; k < ends.size(); ++k) {
                if (std::hypot(ends[0].u - ends[k].u, ends[0].v - ends[k].v)
                    < std::hypot(ends[0].u - ends[best].u, ends[0].v - ends[best].v)) {
                    best = k;
                }
            }
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("mode"), QStringLiteral("two_point")},
                                 {QStringLiteral("start"), ends[0].point}, {QStringLiteral("end"), ends[best].point}},
                     true);
            ends.erase(ends.begin() + static_cast<std::ptrdiff_t>(best));
            ends.erase(ends.begin());
        }
    } else if (what == QLatin1String("clean")) {
        const int removed = remove_duplicates();
        QJsonArray small;
        for (const Curve &curve : curves_) {
            if (!curve.axis && curve.kind == NgSketchCurve::Kind::Line && std::hypot(curve.b[0] - curve.a[0], curve.b[1] - curve.a[1]) < 0.01) {
                small.append(curve.id);
            }
        }
        if (!small.isEmpty()) {
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("items"), small}}, false);
        }
        emit status(words("Cleaned: %1 curves removed").arg(removed + static_cast<int>(small.size())));
    } else if (what == QLatin1String("lines_arcs")) {
        double tolerance = 0.1;
        if (need_picks(!picked_curves.isEmpty()) && ask_value(words("Tolerance (mm)"), tolerance)) {
            for (const QString &id : picked_curves) {
                replace_with_lines_and_arcs(id, tolerance);
            }
            clear_picks();
        }
    } else if (what == QLatin1String("convert")) {
        if (need_picks(!curves.isEmpty())
            && more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.convert_to_curve")}, {QStringLiteral("curves"), curves}}, false)) {
            clear_picks();
        }
    } else if (what == QLatin1String("simplify")) {
        double tolerance = 0.1;
        if (need_picks(!picked_curves.isEmpty()) && ask_value(words("Tolerance (mm)"), tolerance)) {
            int before = 0;
            int removed = 0;
            bool answered = false;
            for (const QString &id : picked_curves) {
                QJsonObject result;
                if (run(text_of(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.simplify_spline")}, {QStringLiteral("sketch"), uid_},
                                            {QStringLiteral("curve"), id}, {QStringLiteral("tolerance"), tolerance}}),
                        &result)) {
                    const QJsonObject told = result.value(QStringLiteral("simplify")).toObject();
                    before += told.value(QStringLiteral("points_before")).toInt();
                    removed += told.value(QStringLiteral("points_before")).toInt() - told.value(QStringLiteral("points_after")).toInt();
                    answered = true;
                }
            }
            if (answered) {
                reload();
                emit changed();
                // Said last, so that it is not written over: a tolerance too small looks like a command that does nothing.
                emit status(removed > 0 ? words("Points removed: %1 of %2").arg(removed).arg(before)
                                        : words("No point can be removed within this tolerance"));
            }
            clear_picks();
        }
    } else if (what == QLatin1String("unlink") || what == QLatin1String("link")) {
        if (need_picks(!everything.isEmpty())) {
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.set_projection_link")}, {QStringLiteral("entities"), everything},
                                 {QStringLiteral("linked"), what == QLatin1String("link")}},
                     false);
        }
    } else if (what == QLatin1String("boundary")) {
        if (need_picks(!curves.isEmpty())) {
            more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.set_profile_boundary")}, {QStringLiteral("curves"), curves}}, false);
        }
    }
    draw_selection();
}

bool NgSketcher::add_equation_curve(const QString &x, const QString &y, double from, double to) {
    return more_run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.equation_curve")}, {QStringLiteral("mode"), QStringLiteral("parametric")},
                                {QStringLiteral("x"), x},
                                {QStringLiteral("y"), y}, {QStringLiteral("start"), from}, {QStringLiteral("end"), to}},
                    true);
}

}  // namespace cadcat
