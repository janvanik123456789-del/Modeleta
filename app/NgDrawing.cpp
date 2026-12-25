// SPDX-License-Identifier: MIT

#include "NgDrawing.hpp"

#include <QCoreApplication>
#include <QByteArray>
#include <QCryptographicHash>
#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace cadcat {

namespace {

constexpr double kPi = 3.14159265358979323846;

QPointF point_of(const QJsonValue &value) {
    const QJsonArray pair = value.toArray();
    return QPointF(pair.at(0).toDouble(), pair.at(1).toDouble());
}

QVector<QPointF> points_of(const QJsonValue &value) {
    QVector<QPointF> points;
    for (const QJsonValue &point : value.toArray()) {
        points.push_back(point_of(point));
    }
    return points;
}

NgDrawItem read_item(const QJsonObject &json, bool &known) {
    NgDrawItem item;
    known = true;
    item.pen = json.value(QStringLiteral("pen")).toString();
    if (json.contains(QStringLiteral("line"))) {
        item.kind = NgDrawItem::Kind::Line;
        item.points = points_of(json.value(QStringLiteral("line")));
    } else if (json.contains(QStringLiteral("arc"))) {
        item.kind = NgDrawItem::Kind::Arc;
        const QJsonObject arc = json.value(QStringLiteral("arc")).toObject();
        item.points = arc_points(point_of(arc.value(QStringLiteral("center"))), arc.value(QStringLiteral("radius")).toDouble(),
                                 arc.value(QStringLiteral("start")).toDouble(), arc.value(QStringLiteral("end")).toDouble());
    } else if (json.contains(QStringLiteral("polyline"))) {
        item.kind = NgDrawItem::Kind::Polyline;
        item.points = points_of(json.value(QStringLiteral("polyline")));
        item.closed = json.value(QStringLiteral("closed")).toBool();
    } else if (json.contains(QStringLiteral("fill"))) {
        item.kind = NgDrawItem::Kind::Fill;
        item.points = points_of(json.value(QStringLiteral("fill")));
    } else if (json.contains(QStringLiteral("shade"))) {
        item.kind = NgDrawItem::Kind::Shade;
        item.points = points_of(json.value(QStringLiteral("shade")));
        item.grey = json.value(QStringLiteral("grey")).toDouble(0.5);
    } else if (json.contains(QStringLiteral("text"))) {
        item.kind = NgDrawItem::Kind::Text;
        item.text = json.value(QStringLiteral("text")).toString();
        item.at = point_of(json.value(QStringLiteral("at")));
        item.height = json.value(QStringLiteral("height")).toDouble(3.5);
        item.angle = json.value(QStringLiteral("angle")).toDouble();
        item.anchor = json.value(QStringLiteral("anchor")).toString(QStringLiteral("start"));
    } else if (json.contains(QStringLiteral("image"))) {
        item.kind = NgDrawItem::Kind::Image;
        item.at = point_of(json.value(QStringLiteral("at")));
        const QJsonArray size = json.value(QStringLiteral("size")).toArray();
        item.size = QSizeF(size.at(0).toDouble(), size.at(1).toDouble());
        // The picture, decoded once per file: the same bytes are asked for at every redraw.
        const QString format = json.value(QStringLiteral("format")).toString();
        if (format == QLatin1String("png") || format == QLatin1String("jpeg")) {
            static QHash<QByteArray, QImage> decoded;
            const QByteArray base64 = json.value(QStringLiteral("image")).toString().toLatin1();
            const QByteArray key = QCryptographicHash::hash(base64, QCryptographicHash::Md5);
            auto found = decoded.constFind(key);
            if (found == decoded.constEnd()) {
                found = decoded.insert(key, QImage::fromData(QByteArray::fromBase64(base64)));
            }
            item.picture = found.value();
        }
    } else {
        known = false;   // a kind a later kernel adds: left out, never an error
    }
    return item;
}

} // namespace

std::optional<NgCalibration> calibrate_picture(const QRectF &box, const QSize &pixels, const NgScalePair &horizontal, const std::optional<NgScalePair> &vertical,
                                               double ratio, double tolerance, QString *problem) {
    const auto fail = [problem](const QString &why) {
        if (problem != nullptr) {
            *problem = why;
        }
        return std::optional<NgCalibration>();
    };
    if (box.width() <= 0 || box.height() <= 0 || pixels.width() <= 0 || pixels.height() <= 0 || ratio <= 0) {
        return fail(QCoreApplication::translate("cadcat", "The picture has no size"));
    }
    // Where a point lies in the picture: 0 to 1 across and from the bottom up.
    const auto u = [&](const QPointF &p) { return (p.x() - box.left()) / box.width(); };
    const auto v = [&](const QPointF &p) { return (p.y() - box.top()) / box.height(); };   // the box's top is its lower edge (y up)
    const double du = std::abs(u(horizontal.b) - u(horizontal.a));
    if (du < 0.002 || horizontal.distance <= 0) {
        return fail(QCoreApplication::translate("cadcat", "The two points are too close across the picture, or the distance is not positive"));
    }
    NgCalibration out;
    out.scale_x = horizontal.distance * ratio / du / pixels.width();
    out.scale_y = out.scale_x;
    if (vertical) {
        const double dv = std::abs(v(vertical->b) - v(vertical->a));
        if (dv < 0.002 || vertical->distance <= 0) {
            return fail(QCoreApplication::translate("cadcat", "The two points are too close up the picture, or the distance is not positive"));
        }
        out.scale_y = vertical->distance * ratio / dv / pixels.height();
        out.difference = 100.0 * std::abs(out.scale_x / out.scale_y - 1.0);
        if (out.difference <= tolerance) {
            out.scale_x = out.scale_y = (out.scale_x + out.scale_y) / 2;
        } else {
            out.affinity = true;
        }
    }
    out.size = QSizeF(out.scale_x * pixels.width(), out.scale_y * pixels.height());
    // The first point of each pair stays where it is: x from the horizontal pair, y from the vertical one (else from the horizontal one).
    const double keep_x = horizontal.a.x() - u(horizontal.a) * out.size.width();
    const QPointF anchor = vertical ? vertical->a : horizontal.a;
    const double keep_y = anchor.y() - v(anchor) * out.size.height();
    out.at = QPointF(keep_x, keep_y);
    return out;
}

QVector<QPointF> arc_points(const QPointF &center, double radius, double start, double end, double tolerance) {
    double sweep = end - start;
    while (sweep < 0) {
        sweep += 2 * kPi;
    }
    if (sweep == 0 && end != start) {
        sweep = 2 * kPi;
    }
    // A chord of angle a is off the arc by r (1 - cos(a/2)): the largest angle that stays within the tolerance.
    const double r = std::max(radius, 1e-9);
    const double step_limit = tolerance >= r ? kPi / 2 : 2 * std::acos(1 - tolerance / r);
    const int segments = std::clamp(static_cast<int>(std::ceil(sweep / std::max(step_limit, 1e-3))), 2, 720);
    QVector<QPointF> points;
    points.reserve(segments + 1);
    for (int i = 0; i <= segments; ++i) {
        const double angle = start + sweep * i / segments;
        points.push_back(QPointF(center.x() + radius * std::cos(angle), center.y() + radius * std::sin(angle)));
    }
    return points;
}

NgSheet read_sheet(const QJsonObject &answer) {
    NgSheet sheet;
    sheet.width = sheet.height = 0;
    const QJsonArray sheets = answer.value(QStringLiteral("sheets")).toArray();
    if (sheets.isEmpty()) {
        return sheet;
    }
    sheet.drawing = answer.value(QStringLiteral("drawing")).toString();
    sheet.index = answer.value(QStringLiteral("sheet")).toInt();
    sheet.sheet_count = static_cast<int>(sheets.size());
    // The query answers the sheet it was asked for in `sheets` at that index when it lists them all, else the only one.
    const QJsonObject json = sheets.at(std::min(sheet.index, static_cast<int>(sheets.size()) - 1)).toObject();
    sheet.name = json.value(QStringLiteral("name")).toString();
    sheet.width = json.value(QStringLiteral("width")).toDouble();
    sheet.height = json.value(QStringLiteral("height")).toDouble();
    sheet.scale = json.value(QStringLiteral("scale")).toString();
    sheet.size = json.value(QStringLiteral("size")).toString();
    sheet.orientation = json.value(QStringLiteral("orientation")).toString();
    {
        const QJsonArray box = json.value(QStringLiteral("title_box")).toArray();
        if (box.size() == 2) {
            sheet.title_box = QRectF(point_of(box.at(0)), point_of(box.at(1))).normalized();
            // the revision table stands on the block (5 mm a row, at most four of them)
            const int rows = std::min<qsizetype>(json.value(QStringLiteral("revisions")).toArray().size(), 4);
            sheet.title_box.setBottom(sheet.title_box.bottom() + 5.0 * rows);
        }
    }
    const QJsonArray frame = json.value(QStringLiteral("frame")).toArray();
    if (frame.size() == 2) {
        const QPointF low = point_of(frame.at(0));
        const QPointF high = point_of(frame.at(1));
        sheet.frame = QRectF(low, high).normalized();
    }
    for (const QJsonValue &warning : json.value(QStringLiteral("warnings")).toArray()) {
        sheet.warnings.push_back(warning.toString());
    }
    for (const QJsonValue &note : json.value(QStringLiteral("annotations")).toArray()) {
        const QJsonObject entry = note.toObject();
        NgSheetNote listed;
        listed.id = entry.value(QStringLiteral("id")).toInt();
        listed.type = entry.value(QStringLiteral("type")).toString();
        listed.label = entry.value(QStringLiteral("label")).toString();
        listed.view = entry.value(QStringLiteral("view")).toInt();
        sheet.notes.push_back(listed);
        if (entry.value(QStringLiteral("broken")).toBool()) {
            const int id = entry.value(QStringLiteral("id")).toInt();
            sheet.broken_notes.insert(id, entry.value(QStringLiteral("error")).toString());
            const QJsonArray box = entry.value(QStringLiteral("box")).toArray();
            if (box.size() == 2) {
                sheet.broken_boxes.insert(id, QRectF(point_of(box.at(0)), point_of(box.at(1))).normalized());
            }
        }
    }
    const QJsonObject pens = json.value(QStringLiteral("pens")).toObject();
    for (auto it = pens.begin(); it != pens.end(); ++it) {
        NgPen pen;
        pen.width = it.value().toObject().value(QStringLiteral("width")).toDouble(0.18);
        for (const QJsonValue &dash : it.value().toObject().value(QStringLiteral("dashes")).toArray()) {
            pen.dashes.push_back(dash.toDouble());
        }
        sheet.pens.insert(it.key(), pen);
    }
    for (const QJsonValue &value : json.value(QStringLiteral("groups")).toArray()) {
        const QJsonObject group = value.toObject();
        NgDrawGroup out;
        out.kind = group.value(QStringLiteral("class")).toString();
        if (const QColor ink(group.value(QStringLiteral("color")).toString()); ink.isValid()) {
            out.color = ink;
        }
        out.id = group.value(QStringLiteral("id")).toString();
        for (const QJsonValue &item : group.value(QStringLiteral("items")).toArray()) {
            bool known = true;
            const NgDrawItem read = read_item(item.toObject(), known);
            if (known) {
                out.items.push_back(read);
            }
        }
        sheet.groups.push_back(out);
    }
    for (const QJsonValue &value : json.value(QStringLiteral("views")).toArray()) {
        const QJsonObject view = value.toObject();
        NgSheetView out;
        out.id = view.value(QStringLiteral("id")).toInt();
        out.type = view.value(QStringLiteral("type")).toString();
        out.group = view.value(QStringLiteral("group")).toString();
        out.scale_text = view.value(QStringLiteral("scale_text")).toString();
        out.follow_visibility = view.value(QStringLiteral("follow_visibility")).isBool() ? (view.value(QStringLiteral("follow_visibility")).toBool() ? 1 : 0) : -1;
        const QJsonArray box = view.value(QStringLiteral("box")).toArray();
        if (box.size() == 2) {
            out.box = QRectF(point_of(box.at(0)), point_of(box.at(1))).normalized();
        }
        out.parent = view.value(QStringLiteral("parent")).toInt();
        out.direction = view.value(QStringLiteral("direction"));
        const QJsonObject subject = view.value(QStringLiteral("subject")).toObject();
        for (const QJsonValue &each : subject.value(QStringLiteral("bodies")).toArray()) {
            const QString body = each.toObject().value(QStringLiteral("body")).toString();
            if (!body.isEmpty() && !out.parts.contains(body)) {
                out.parts << body;
            }
        }
        sheet.views.push_back(out);
    }
    // The views a view moves along with: those that come from it, however far.
    for (NgSheetView &view : sheet.views) {
        int parent = view.parent;
        for (int guard = 0; parent != 0 && guard < 64; ++guard) {
            view.parent_chain.push_back(parent);
            const auto up = std::find_if(sheet.views.begin(), sheet.views.end(), [parent](const NgSheetView &other) { return other.id == parent; });
            parent = up == sheet.views.end() ? 0 : up->parent;
        }
    }
    return sheet;
}

namespace {

using Vec3 = std::array<double, 3>;

Vec3 minus(const Vec3 &p, const Vec3 &q) { return {p[0] - q[0], p[1] - q[1], p[2] - q[2]}; }
Vec3 cross(const Vec3 &p, const Vec3 &q) { return {p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]}; }
double dot_of(const Vec3 &p, const Vec3 &q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; }
double length_of(const Vec3 &p) { return std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]); }

} // namespace

std::optional<QJsonObject> direction_from_view(const std::array<double, 3> &eye, const std::array<double, 3> &up, const std::array<double, 3> *edge,
                                               bool upright, const std::array<double, 3> *normal, QString *problem) {
    using Vec = std::array<double, 3>;
    const auto dot = [](const Vec &a, const Vec &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto cross = [](const Vec &a, const Vec &b) { return Vec{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    // `a` without its part along the unit `b`.
    const auto across = [&dot](const Vec &a, const Vec &b) {
        const double k = dot(a, b);
        return Vec{a[0] - k * b[0], a[1] - k * b[1], a[2] - k * b[2]};
    };
    const auto unit = [&dot](Vec &a) {
        const double length = std::sqrt(dot(a, a));
        if (length < 1e-9) {
            return false;
        }
        for (double &component : a) {
            component /= length;
        }
        return true;
    };
    const auto json = [](const Vec &a) { return QJsonArray{a[0], a[1], a[2]}; };
    const double nearly = std::cos(15.0 * 3.14159265358979323846 / 180.0);

    Vec toward = eye;
    if (!unit(toward)) {
        return std::nullopt;
    }
    if (normal != nullptr) {
        Vec n = *normal;
        if (unit(n) && std::abs(dot(n, toward)) >= nearly) {
            const double sense = dot(n, toward) < 0 ? -1.0 : 1.0;
            toward = {sense * n[0], sense * n[1], sense * n[2]};
        }
    }
    Vec screen_up = across(up, toward);
    if (!unit(screen_up)) {
        return std::nullopt;
    }
    if (edge == nullptr) {
        return QJsonObject{{QStringLiteral("toward_eye"), json(toward)}, {QStringLiteral("up"), json(screen_up)}};
    }
    Vec line = *edge;
    if (!unit(line)) {
        return std::nullopt;
    }
    if (std::abs(dot(line, toward)) > 0.95) {
        if (problem != nullptr) {
            *problem = QCoreApplication::translate("cadcat", "The edge points at you: turn the view so that it is seen as a line");
        }
        return std::nullopt;
    }
    if (std::abs(dot(line, toward)) <= std::sqrt(1.0 - nearly * nearly)) {
        toward = across(toward, line);
        unit(toward);
    }
    Vec along = across(line, toward);
    unit(along);
    const Vec screen_right = cross(screen_up, toward);
    const bool back = dot(along, upright ? screen_up : screen_right) < -1e-9;
    if (back) {
        along = {-along[0], -along[1], -along[2]};
    }
    return QJsonObject{{QStringLiteral("toward_eye"), json(toward)}, {QStringLiteral("up"), json(upright ? along : cross(toward, along))}};
}

std::optional<QJsonObject> direction_from_line_and_plane(const std::array<double, 3> &line, const std::array<double, 3> &normal, QString *problem,
                                                         const std::array<double, 3> *from, const std::array<double, 3> *center) {
    const double ln = length_of(normal);
    if (ln < 1e-12) {
        return std::nullopt;
    }
    Vec3 n{normal[0] / ln, normal[1] / ln, normal[2] / ln};
    const double along = line[0] * n[0] + line[1] * n[1] + line[2] * n[2];
    Vec3 x{line[0] - along * n[0], line[1] - along * n[1], line[2] - along * n[2]};
    const double lx = length_of(x);
    if (lx < 1e-6 * length_of(line)) {
        if (problem != nullptr) {
            *problem = QCoreApplication::translate("cadcat", "The line stands square to the plane: pick another line.");
        }
        return std::nullopt;
    }
    for (double &component : x) {
        component /= lx;
    }
    const Vec3 up = cross(n, x);   // the sheet's up
    const double toward_part = from != nullptr && center != nullptr ? dot_of(minus(*center, *from), up) : 0.0;
    const bool turn = std::abs(toward_part) > 1e-9 ? toward_part < 0 : (up[2] < -1e-9 || (std::abs(up[2]) <= 1e-9 && up[1] < 0));
    if (turn) {
        for (double &component : x) {
            component = -component;
        }
    }
    return QJsonObject{{QStringLiteral("toward_eye"), QJsonArray{n[0], n[1], n[2]}}, {QStringLiteral("x_axis"), QJsonArray{x[0], x[1], x[2]}}};
}

std::optional<QJsonObject> direction_from_picks(const std::vector<NgPickedGeometry> &picks, QString *problem, const std::array<double, 3> *center,
                                                const std::array<double, 3> *eye) {
    std::vector<NgPickedGeometry> edges;
    std::vector<NgPickedGeometry> points;
    std::vector<NgPickedGeometry> planes;
    for (const NgPickedGeometry &pick : picks) {
        (pick.plane ? planes : pick.edge ? edges : points).push_back(pick);
    }
    // A plane with a line: the line is the first edge, or the first two points.
    if (!planes.empty()) {
        if (!edges.empty()) {
            return direction_from_line_and_plane(minus(edges[0].b, edges[0].a), planes[0].a, problem, &edges[0].a, center);
        }
        if (points.size() >= 2) {
            return direction_from_line_and_plane(minus(points[1].a, points[0].a), planes[0].a, problem, &points[0].a, center);
        }
        return std::nullopt;
    }
    Vec3 x{};
    Vec3 n{};
    QString why;
    if (edges.size() >= 2) {
        const Vec3 d1 = minus(edges[0].b, edges[0].a);
        const Vec3 d2 = minus(edges[1].b, edges[1].a);
        x = d1;
        n = cross(d1, d2);
        if (length_of(n) < 1e-9 * length_of(d1) * length_of(d2)) {
            n = cross(d1, minus(edges[1].a, edges[0].a));   // parallel edges: the plane they span
            why = QCoreApplication::translate("cadcat", "The two edges lie on one line: pick two that span a plane.");
        }
    } else if (edges.size() == 1 && !points.empty()) {
        x = minus(edges[0].b, edges[0].a);
        n = cross(x, minus(points[0].a, edges[0].a));
        why = QCoreApplication::translate("cadcat", "The point lies on the edge's line: pick another point.");
    } else if (points.size() >= 3) {
        x = minus(points[1].a, points[0].a);
        n = cross(x, minus(points[2].a, points[0].a));
        why = QCoreApplication::translate("cadcat", "The three points lie on one line: pick points that span a plane.");
    } else {
        return std::nullopt;
    }
    if (length_of(x) < 1e-9 || length_of(n) < 1e-9 * std::max(1.0, length_of(x) * length_of(x))) {
        if (problem != nullptr) {
            *problem = why;
        }
        return std::nullopt;
    }
    const double lx = length_of(x);
    const double ln = length_of(n);
    for (int k = 0; k < 3; ++k) {
        x[k] /= lx;
        n[k] /= ln;
    }
    // The side: the one the 3D window shows. It does not hang on which end of the edge came first.
    if (eye != nullptr && n[0] * (*eye)[0] + n[1] * (*eye)[1] + n[2] * (*eye)[2] < 0) {
        for (double &component : n) {
            component = -component;
        }
    }
    // The sheet's up is toward_eye x x_axis; turn the view round so that it points up in the model (Z, or Y when it lies flat).
    const Vec3 up = cross(n, x);
    // The first line is the bottom horizontal when the part's middle is known: up points from the line toward the part.
    const Vec3 start = !edges.empty() ? edges[0].a : points[0].a;
    const double toward_part = center != nullptr ? dot_of(minus(*center, start), up) : 0.0;
    const bool turn = std::abs(toward_part) > 1e-9 ? toward_part < 0 : (up[2] < -1e-9 || (std::abs(up[2]) <= 1e-9 && up[1] < 0));
    // Turned upright: in its own plane when the side is given, else by looking from the other side.
    if (turn) {
        for (double &component : eye != nullptr ? x : n) {
            component = -component;
        }
    }
    return QJsonObject{{QStringLiteral("toward_eye"), QJsonArray{n[0], n[1], n[2]}}, {QStringLiteral("x_axis"), QJsonArray{x[0], x[1], x[2]}}};
}

} // namespace cadcat
