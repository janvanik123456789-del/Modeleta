// SPDX-License-Identifier: MIT
#include "NgSketcher.hpp"

#include <QSet>
#include <QCoreApplication>
#include <QLocale>
#include <QGuiApplication>

#include "NgDocument.hpp"
#include "NgSketchShape.hpp"
#include "NgPad.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QRegularExpression>
#include <QDialog>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QInputDialog>
#include <QPushButton>
#include <QMenu>
#include <QTimer>
#include <QRegularExpression>
#include <QLineEdit>
#include <QJsonArray>
#include <functional>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>

namespace cadcat {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTiny = 1e-6;
constexpr double kSnapPixels = 9.0;          // a click this near a point of the sketch takes it

QJsonArray pair(double a, double b) {
    return QJsonArray{a, b};
}

void read_vector(const QJsonValue &value, double (&out)[3]) {
    const QJsonArray array = value.toArray();
    for (int i = 0; i < 3 && i < array.size(); ++i) {
        out[i] = array.at(i).toDouble();
    }
}

NgSketchCurve line(double ax, double ay, double bx, double by) {
    NgSketchCurve curve;
    curve.kind = NgSketchCurve::Kind::Line;
    curve.a[0] = ax;
    curve.a[1] = ay;
    curve.b[0] = bx;
    curve.b[1] = by;
    return curve;
}

QByteArray json(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

double angle_of(double cx, double cy, double x, double y) {
    return std::atan2(y - cy, x - cx);
}

// Whether the angle t lies on the counter-clockwise run from s to e.
bool within_run(double s, double e, double t) {
    const auto wrap = [](double x) {
        while (x < 0) {
            x += 2 * kPi;
        }
        while (x >= 2 * kPi) {
            x -= 2 * kPi;
        }
        return x;
    };
    return wrap(t - s) <= wrap(e - s) + 1e-12;
}

// A curve the view draws, from what the kernel's `sketch` query says of an entity; false for the ones not drawn.
// A point of a B-spline (de Boor), t within the knots' span.
std::array<double, 2> bspline_point(const std::vector<std::array<double, 2>> &control, int degree, const std::vector<double> &knots, double t) {
    const int n = static_cast<int>(control.size());
    int span = degree;
    while (span < n - 1 && t >= knots[static_cast<std::size_t>(span) + 1]) {
        ++span;
    }
    std::vector<std::array<double, 2>> d(static_cast<std::size_t>(degree) + 1);
    for (int j = 0; j <= degree; ++j) {
        d[static_cast<std::size_t>(j)] = control[static_cast<std::size_t>(span - degree + j)];
    }
    for (int r = 1; r <= degree; ++r) {
        for (int j = degree; j >= r; --j) {
            const double left = knots[static_cast<std::size_t>(span - degree + j)];
            const double right = knots[static_cast<std::size_t>(span + 1 + j - r)];
            const double alpha = right - left < 1e-14 ? 0.0 : (t - left) / (right - left);
            d[static_cast<std::size_t>(j)][0] = (1 - alpha) * d[static_cast<std::size_t>(j) - 1][0] + alpha * d[static_cast<std::size_t>(j)][0];
            d[static_cast<std::size_t>(j)][1] = (1 - alpha) * d[static_cast<std::size_t>(j) - 1][1] + alpha * d[static_cast<std::size_t>(j)][1];
        }
    }
    return d[static_cast<std::size_t>(degree)];
}

bool curve_from_entity(const QJsonObject &entity, NgSketchCurve &curve) {
    const QString type = entity.value(QStringLiteral("type")).toString();
    const QJsonObject geometry = entity.value(QStringLiteral("geometry")).toObject();
    if (type == QLatin1String("spline") || type == QLatin1String("fitted_spline")) {
        // The kernel gives the control points, the degree and the knots: the curve is sampled for the view.
        std::vector<std::array<double, 2>> control;
        for (const QJsonValue &value : geometry.value(QStringLiteral("control")).toArray()) {
            const QJsonArray point = value.toArray();
            if (point.size() >= 2) {
                control.push_back({point.at(0).toDouble(), point.at(1).toDouble()});
            }
        }
        std::vector<double> knots;
        for (const QJsonValue &value : geometry.value(QStringLiteral("knots")).toArray()) {
            knots.push_back(value.toDouble());
        }
        const int degree = geometry.value(QStringLiteral("degree")).toInt(3);
        if (degree < 1 || control.size() < static_cast<std::size_t>(degree) + 1 || knots.size() != control.size() + static_cast<std::size_t>(degree) + 1) {
            return false;
        }
        curve = NgSketchCurve();
        curve.kind = NgSketchCurve::Kind::Polyline;
        const double t0 = knots[static_cast<std::size_t>(degree)];
        const double t1 = knots[control.size()];
        const int samples = 24 * static_cast<int>(control.size());
        for (int i = 0; i <= samples; ++i) {
            const double t = i == samples ? t1 : t0 + (t1 - t0) * i / samples;
            curve.poly.push_back(bspline_point(control, degree, knots, t));
        }
        return true;
    }
    if (type == QLatin1String("ellipse")) {
        const QJsonArray c = geometry.value(QStringLiteral("center")).toArray();
        if (c.size() < 2) {
            return false;
        }
        const double major = geometry.value(QStringLiteral("major_radius")).toDouble();
        const double minor = geometry.value(QStringLiteral("minor_radius")).toDouble();
        const double rotation = geometry.value(QStringLiteral("rotation")).toDouble();
        if (major <= 0 || minor <= 0) {
            return false;
        }
        curve = NgSketchCurve();
        curve.kind = NgSketchCurve::Kind::Polyline;
        const int samples = 96;
        for (int i = 0; i <= samples; ++i) {
            const double t = 2.0 * 3.14159265358979323846 * i / samples;
            const double x = major * std::cos(t);
            const double y = minor * std::sin(t);
            curve.poly.push_back({c.at(0).toDouble() + x * std::cos(rotation) - y * std::sin(rotation),
                                  c.at(1).toDouble() + x * std::sin(rotation) + y * std::cos(rotation)});
        }
        return true;
    }
    if (type == QLatin1String("line")) {
        const QJsonArray a = geometry.value(QStringLiteral("start")).toArray();
        const QJsonArray b = geometry.value(QStringLiteral("end")).toArray();
        if (a.size() < 2 || b.size() < 2) {
            return false;
        }
        curve = line(a.at(0).toDouble(), a.at(1).toDouble(), b.at(0).toDouble(), b.at(1).toDouble());
        return true;
    }
    if (type == QLatin1String("circle") || type == QLatin1String("arc")) {
        const QJsonArray c = geometry.value(QStringLiteral("center")).toArray();
        if (c.size() < 2) {
            return false;
        }
        curve = NgSketchCurve();
        curve.kind = type == QLatin1String("arc") ? NgSketchCurve::Kind::Arc : NgSketchCurve::Kind::Circle;
        curve.a[0] = c.at(0).toDouble();
        curve.a[1] = c.at(1).toDouble();
        curve.radius = geometry.value(QStringLiteral("radius")).toDouble();
        curve.start_angle = geometry.value(QStringLiteral("start_angle")).toDouble();
        curve.end_angle = geometry.value(QStringLiteral("end_angle")).toDouble();
        return true;
    }
    return false;
}

} // namespace

bool ng_curve_from_entity(const QJsonObject &entity, NgSketchCurve &curve) {
    return curve_from_entity(entity, curve);
}

bool arc_through(const double (&a)[2], const double (&b)[2], const double (&c)[2], NgSketchCurve &out) {
    // The circumcentre of the three points.
    const double d = 2.0 * (a[0] * (b[1] - c[1]) + b[0] * (c[1] - a[1]) + c[0] * (a[1] - b[1]));
    if (std::abs(d) < 1e-9) {
        return false;
    }
    const double a2 = a[0] * a[0] + a[1] * a[1];
    const double b2 = b[0] * b[0] + b[1] * b[1];
    const double c2 = c[0] * c[0] + c[1] * c[1];
    const double ux = (a2 * (b[1] - c[1]) + b2 * (c[1] - a[1]) + c2 * (a[1] - b[1])) / d;
    const double uy = (a2 * (c[0] - b[0]) + b2 * (a[0] - c[0]) + c2 * (b[0] - a[0])) / d;
    out = NgSketchCurve();
    out.kind = NgSketchCurve::Kind::Arc;
    out.a[0] = ux;
    out.a[1] = uy;
    out.radius = std::hypot(a[0] - ux, a[1] - uy);
    const double sa = angle_of(ux, uy, a[0], a[1]);
    const double ta = angle_of(ux, uy, b[0], b[1]);
    const double ea = angle_of(ux, uy, c[0], c[1]);
    // Counter-clockwise from the first point to the last when the middle one is on that run, else the other way round.
    if (within_run(sa, ea, ta)) {
        out.start_angle = sa;
        out.end_angle = ea;
    } else {
        out.start_angle = ea;
        out.end_angle = sa;
    }
    return true;
}

bool read_sketch_display(NgDocument &document, const QString &uid, NgDisplayedSketch &out) {
    QJsonObject sketch;
    try {
        sketch = QJsonDocument::fromJson(QByteArray::fromStdString(
                     document.query(json({{QStringLiteral("query"), QStringLiteral("sketch")}, {QStringLiteral("uid"), uid}})
                                        .toStdString())))
                     .object();
    } catch (const KernelError &) {
        return false;
    }
    const QJsonObject frame = sketch.value(QStringLiteral("frame")).toObject();
    read_vector(frame.value(QStringLiteral("origin")), out.frame.origin);
    read_vector(frame.value(QStringLiteral("x_axis")), out.frame.x_axis);
    read_vector(frame.value(QStringLiteral("y_axis")), out.frame.y_axis);
    read_vector(frame.value(QStringLiteral("normal")), out.frame.normal);
    out.curves.clear();
    out.uid = uid;
    out.curve_ids.clear();
    out.points.clear();
    // Hidden helpers (a projected edge or plane made for a dimension) are not drawn in the part either.
    const QSet<QString> helpers = NgSketcher::helpers_of(document, uid);
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        NgSketchCurve curve;
        if (helpers.contains(value.toObject().value(QStringLiteral("id")).toString())) {
            continue;
        }
        // The axes of a sketch (lines the kernel made when it was anchored) are sketching aids, not its geometry.
        // Auxiliary (construction) geometry is for the sketcher: outside it only the drawn geometry is shown.
        if (!value.toObject().contains(QStringLiteral("axis")) && !value.toObject().value(QStringLiteral("construction")).toBool(false)
            && curve_from_entity(value.toObject(), curve)) {
            out.curves.push_back(curve);
            out.curve_ids << value.toObject().value(QStringLiteral("id")).toString();
        }
        const QJsonArray at = value.toObject().value(QStringLiteral("at")).toArray();
        if (value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("point") && at.size() == 2
            && !value.toObject().contains(QStringLiteral("axis")) && !value.toObject().value(QStringLiteral("construction")).toBool(false)) {
            out.points.push_back({value.toObject().value(QStringLiteral("id")).toString(), at.at(0).toDouble(), at.at(1).toDouble()});
        }
    }
    // Texts have outlines but no entities: they are drawn, not picked (no id).
    for (const auto &[id, curve] : ng_text_curves(sketch.value(QStringLiteral("texts")).toArray())) {
        out.curves.push_back(curve);
        out.curve_ids << QString();
    }
    return true;
}

std::vector<NgPlacementDimension> placement_dimensions(NgDocument &document, const QString &sketch_uid) {
    std::vector<NgPlacementDimension> result;
    QJsonObject sketch;
    try {
        sketch = QJsonDocument::fromJson(QByteArray::fromStdString(
                     document.query(json({{QStringLiteral("query"), QStringLiteral("sketch")}, {QStringLiteral("uid"), sketch_uid}}).toStdString())))
                     .object();
    } catch (const KernelError &) {
        return result;
    }
    NgSketchFrame frame;
    const QJsonObject frame_row = sketch.value(QStringLiteral("frame")).toObject();
    read_vector(frame_row.value(QStringLiteral("origin")), frame.origin);
    read_vector(frame_row.value(QStringLiteral("x_axis")), frame.x_axis);
    read_vector(frame_row.value(QStringLiteral("y_axis")), frame.y_axis);
    const auto world = [&frame](double u, double v, double (&out)[3]) {
        for (int i = 0; i < 3; ++i) {
            out[i] = frame.origin[i] + u * frame.x_axis[i] + v * frame.y_axis[i];
        }
    };
    QHash<QString, QJsonObject> entities;
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        entities.insert(value.toObject().value(QStringLiteral("id")).toString(), value.toObject());
    }
    for (const QJsonValue &value : sketch.value(QStringLiteral("dimensions")).toArray()) {
        const QJsonObject row = value.toObject();
        if (row.value(QStringLiteral("type")).toString() != QLatin1String("point_line_distance")
            || row.value(QStringLiteral("driven")).toBool(false)) {
            continue;
        }
        const QJsonArray at = entities.value(row.value(QStringLiteral("point")).toString()).value(QStringLiteral("at")).toArray();
        NgSketchCurve line;
        if (at.size() < 2 || !curve_from_entity(entities.value(row.value(QStringLiteral("line")).toString()), line)
            || line.kind != NgSketchCurve::Kind::Line) {
            continue;
        }
        const double px = at.at(0).toDouble(), py = at.at(1).toDouble();
        const double dx = line.b[0] - line.a[0], dy = line.b[1] - line.a[1];
        const double length_sq = dx * dx + dy * dy;
        if (length_sq < 1e-12) {
            continue;
        }
        const double t = ((px - line.a[0]) * dx + (py - line.a[1]) * dy) / length_sq;
        NgPlacementDimension dim;
        dim.id = row.value(QStringLiteral("id")).toString();
        dim.value = std::abs(row.value(QStringLiteral("measured")).toDouble());
        world(px, py, dim.a);
        world(line.a[0] + t * dx, line.a[1] + t * dy, dim.b);
        result.push_back(dim);
    }
    return result;
}

NgSketcher::NgSketcher(NgDocument &document, NgViewer &viewer, QObject *parent)
    : NgSketcher(document, *new NgViewerSurface(viewer), parent) {
    surface_.setParent(this);
}

NgSketcher::NgSketcher(NgDocument &document, NgSketchSurface &surface, QObject *parent)
    : QObject(parent), document_(document), surface_(surface) {
    connect(&surface_, &NgSketchSurface::sketch_clicked, this, &NgSketcher::on_click);
    connect(&surface_, &NgSketchSurface::sketch_moved, this, &NgSketcher::on_move);
    connect(&surface_, &NgSketchSurface::sketch_escape, this, &NgSketcher::on_escape);
    connect(&surface_, &NgSketchSurface::sketch_context, this, &NgSketcher::on_context);
    connect(&surface_, &NgSketchSurface::sketch_double_clicked, this, &NgSketcher::on_double_click);
    connect(&surface_, &NgSketchSurface::sketch_drag_begin, this, &NgSketcher::on_drag_begin);
    connect(&surface_, &NgSketchSurface::sketch_drag_to, this, &NgSketcher::on_drag_to);
    connect(&surface_, &NgSketchSurface::sketch_drag_end, this, &NgSketcher::on_drag_end);
    connect(&surface_, &NgSketchSurface::sketch_view_changed, this, [this] {
        if (active_) {
            rebuild_overlay();
            draw_selection();
        }
    });
}

bool NgSketcher::ask_value(const QString &title, double &value, bool allow_negative) {
    if (!prompt_ || !prompt_(title, value, allow_negative)) {
        return false;
    }
    return allow_negative || value > kTiny;
}

double NgSketcher::side_of(const Point &point, const Curve &line) const {
    if (line.axis && line.id == axis_x_id_) {
        return point.v;
    }
    if (line.axis && line.id == axis_y_id_) {
        return point.u;
    }
    const double dx = line.b[0] - line.a[0];
    const double dy = line.b[1] - line.a[1];
    const double length = std::hypot(dx, dy);
    return length < kTiny ? 0.0 : (dx * (point.v - line.a[1]) - dy * (point.u - line.a[0])) / length;
}

bool NgSketcher::flip_point_side(const QString &point_id, const QString &line_id) {
    const Point *point = point_by_id(point_id);
    const Curve *line = curve_by_id(line_id);
    if (point == nullptr || line == nullptr) {
        return false;
    }
    const double dx = line->b[0] - line->a[0];
    const double dy = line->b[1] - line->a[1];
    const double length_sq = dx * dx + dy * dy;
    if (length_sq < kTiny) {
        return false;
    }
    const double t = ((point->u - line->a[0]) * dx + (point->v - line->a[1]) * dy) / length_sq;
    const double target_u = 2.0 * (line->a[0] + t * dx) - point->u;
    const double target_v = 2.0 * (line->a[1] + t * dy) - point->v;
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.drag")},
                   {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("entity"), point_id},
                   {QStringLiteral("to"), pair(target_u, target_v)}}))) {
        return false;
    }
    reload();
    const Point *moved = point_by_id(point_id);
    if (moved == nullptr || std::hypot(moved->u - target_u, moved->v - target_v) > 1e-3 * std::max(1.0, std::hypot(target_u, target_v))) {
        emit error(QCoreApplication::translate("cadcat", "The point cannot be put on the other side of the line: something holds it."));
        return false;
    }
    return true;
}

// The two faces an edge lies between, from its name `E{<face>|<face>}` (a face's own name may hold braces, brackets and brackets of its own).
static QStringList faces_of_edge_name(const QString &edge) {
    if (!edge.startsWith(QLatin1String("E{")) || !edge.endsWith(QLatin1Char('}'))) {
        return {};
    }
    const QString inside = edge.mid(2, edge.size() - 3);
    QStringList parts;
    int depth = 0, from = 0;
    for (int i = 0; i < inside.size(); ++i) {
        const QChar c = inside.at(i);
        if (c == QLatin1Char('(') || c == QLatin1Char('{') || c == QLatin1Char('[')) {
            ++depth;
        } else if (c == QLatin1Char(')') || c == QLatin1Char('}') || c == QLatin1Char(']')) {
            --depth;
        } else if (c == QLatin1Char('|') && depth == 0) {
            parts << inside.mid(from, i - from);
            from = i + 1;
        }
    }
    parts << inside.mid(from);
    return parts.size() == 2 ? parts : QStringList();
}

// A straight edge that runs along a wall square to the sketch plane is projected as the wall seen edge on: the line is the same, but a
// face keeps its name when a chamfer or a fillet takes the edge away, so the sketch (and what is dimensioned from it) keeps its reference.
// Returns the wall's face name, or "" when the edge is not such an edge.
// With `cut` given, an edge that lies IN the sketch plane along a planar wall slanted to it (a draft) gives that wall too, and *cut is set:
// the sketch then takes the wall's section by the plane (the line where the two planes meet), which a chamfer of the edge does not remove.
QString NgSketcher::wall_of_edge(const QString &body, const QString &edge, bool *cut) {
    if (cut != nullptr) {
        *cut = false;
    }
    const QStringList faces = faces_of_edge_name(edge);
    if (faces.size() != 2) {
        return QString();
    }
    try {
        const QJsonObject sketch = QJsonDocument::fromJson(QByteArray::fromStdString(
            document_.query(json({{QStringLiteral("query"), QStringLiteral("sketch")}, {QStringLiteral("uid"), uid_}}).toStdString()))).object();
        const QJsonArray normal = sketch.value(QStringLiteral("frame")).toObject().value(QStringLiteral("normal")).toArray();
        if (normal.size() != 3) {
            return QString();
        }
        const double ns[3] = {normal.at(0).toDouble(), normal.at(1).toDouble(), normal.at(2).toDouble()};
        const QJsonArray origin = sketch.value(QStringLiteral("frame")).toObject().value(QStringLiteral("origin")).toArray();
        bool in_plane = false;   // the edge lies in the sketch plane itself, not in a plane parallel to it
        // The edge runs parallel to the sketch plane: it projects to a line, not to a point.
        const QJsonArray edges = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(
            json({{QStringLiteral("query"), QStringLiteral("edges")}, {QStringLiteral("body"), body}, {QStringLiteral("geometry"), true}}).toStdString()))).array();
        bool parallel = false;
        for (const QJsonValue &value : edges) {
            const QJsonObject one = value.toObject();
            if (one.value(QStringLiteral("name")).toString() != edge || one.value(QStringLiteral("curve")).toString() != QLatin1String("line")) {
                continue;
            }
            const QJsonArray a = one.value(QStringLiteral("start")).toArray(), b = one.value(QStringLiteral("end")).toArray();
            if (a.size() != 3 || b.size() != 3) {
                break;
            }
            double d[3], length = 0.0, along = 0.0;
            for (int k = 0; k < 3; ++k) {
                d[k] = b.at(k).toDouble() - a.at(k).toDouble();
                length += d[k] * d[k];
                along += d[k] * ns[k];
            }
            length = std::sqrt(length);
            parallel = length > 1e-9 && std::abs(along) / length < 1e-6;
            if (parallel && origin.size() == 3) {
                double height = 0.0;
                for (int k = 0; k < 3; ++k) {
                    height += (a.at(k).toDouble() - origin.at(k).toDouble()) * ns[k];
                }
                in_plane = std::abs(height) < 1e-6;
            }
            break;
        }
        if (!parallel) {
            return QString();
        }
        const QJsonArray planes = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(
            json({{QStringLiteral("query"), QStringLiteral("faces")}, {QStringLiteral("body"), body}, {QStringLiteral("geometry"), true}}).toStdString()))).array();
        QString slanted;
        for (const QString &face : faces) {
            for (const QJsonValue &value : planes) {
                const QJsonObject one = value.toObject();
                bool named = false;
                for (const QJsonValue &known : one.value(QStringLiteral("names")).toArray()) {
                    named = named || known.toString() == face;
                }
                const QJsonArray n = one.value(QStringLiteral("normal")).toArray();
                if (!named || one.value(QStringLiteral("surface")).toString() != QLatin1String("plane") || n.size() != 3) {
                    continue;
                }
                const double across = n.at(0).toDouble() * ns[0] + n.at(1).toDouble() * ns[1] + n.at(2).toDouble() * ns[2];
                if (std::abs(across) < 1e-6) {
                    return face;   // a wall square to the sketch plane
                }
                if (in_plane && std::abs(std::abs(across) - 1.0) > 1e-6) {
                    slanted = face;   // a wall slanted to it, meeting the plane along the edge
                }
            }
        }
        if (cut != nullptr && !slanted.isEmpty()) {
            *cut = true;
            return slanted;
        }
    } catch (const KernelError &) {
    }
    return QString();
}

bool NgSketcher::project_wire(const QString &uid, const QString &kind, bool section, bool helper) {
    if (!active_) {
        return false;
    }
    if (kind == QLatin1String("frame") || uid.contains(QLatin1Char(':'))) {
        emit status(QCoreApplication::translate("cadcat", "An axis system or an end of a line cannot be projected: pick the point, line, curve or plane"));
        return false;
    }
    QJsonObject result;
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.project")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("source"), QJsonObject{{QStringLiteral("feature"), uid}}}, {QStringLiteral("linked"), true},
                   {QStringLiteral("section"), section}}), &result)) {
        return false;
    }
    if (helper) {
        // Hidden helper geometry, as the projected edges of bodies are: it is there to be dimensioned and constrained to.
        for (const QJsonValue &id : result.value(QStringLiteral("entities")).toArray()) {
            helpers_.insert(id.toString());
        }
        save_helpers();
    }
    reload();
    emit changed();
    return true;
}

bool NgSketcher::project_sketch(const QString &key, bool section) {
    if (!active_) {
        return false;
    }
    // "sketch:F1:c3" (a curve), "sketch:F1:p7" (a point) or "sketch:F1:" (every curve of the sketch).
    const QString sketch = key.section(QLatin1Char(':'), 1, 1), entity = key.section(QLatin1Char(':'), 2, 2);
    QJsonObject source{{QStringLiteral("sketch"), sketch}};
    if (!entity.isEmpty()) {
        source.insert(entity.startsWith(QLatin1Char('p')) ? QStringLiteral("point") : QStringLiteral("curve"), entity);
    }
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.project")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("source"), source}, {QStringLiteral("linked"), true}, {QStringLiteral("section"), section}}))) {
        return false;
    }
    reload();
    emit changed();
    return true;
}

QString NgSketcher::place_point(const std::array<double, 3> &click, const std::vector<std::pair<QString, QString>> &edges) {
    if (!active_) {
        return QString();
    }
    double u = 0.0, v = 0.0;
    for (int k = 0; k < 3; ++k) {
        const double d = click[static_cast<std::size_t>(k)] - frame_.origin[k];
        u += d * frame_.x_axis[k];
        v += d * frame_.y_axis[k];
    }
    // The edges first: each gives the lines of its projection (new hidden helpers); the one nearest to the click is the edge.
    const auto line_distance = [u, v](const Curve *curve) {
        const double dx = curve->b[0] - curve->a[0], dy = curve->b[1] - curve->a[1];
        const double length = std::hypot(dx, dy);
        return length < kTiny ? 1e300 : std::abs((u - curve->a[0]) * dy - (v - curve->a[1]) * dx) / length;
    };
    QStringList lines;
    for (const auto &edge : edges) {
        const QSet<QString> before = helpers_;
        if (!project_3d({edge}, false, true)) {
            continue;
        }
        reload();
        QString nearest;
        double best = 1e300;
        for (const QString &id : helpers_) {
            if (!before.contains(id)) {
                const Curve *curve = curve_by_id(id);
                if (curve != nullptr && curve->kind == NgSketchCurve::Kind::Line && line_distance(curve) < best) {
                    best = line_distance(curve);
                    nearest = id;
                }
            }
        }
        if (!nearest.isEmpty() && !lines.contains(nearest)) {
            lines << nearest;
        }
    }
    QJsonObject made;
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_point")}, {QStringLiteral("sketch"), uid_}, {QStringLiteral("at"), pair(u, v)}}), &made)) {
        return QString();
    }
    const QJsonArray ids = made.value(QStringLiteral("entities")).toArray();
    const QString point = ids.isEmpty() ? QString() : ids.first().toString();
    if (point.isEmpty()) {
        return QString();
    }
    reload();
    for (const QString &line : lines) {
        const Curve *curve = curve_by_id(line);
        if (curve == nullptr) {
            continue;
        }
        const double dx = curve->b[0] - curve->a[0], dy = curve->b[1] - curve->a[1];
        const double length = std::hypot(dx, dy);
        if (length < kTiny) {
            continue;
        }
        const double distance = std::abs((u - curve->a[0]) * dy - (v - curve->a[1]) * dx) / length;
        if (distance < kTiny) {
            continue;   // on the line: nothing to dimension
        }
        // A refused dimension (it would over-constrain: the edges are parallel) is not an error of the hole.
        try {
            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), uid_},
                                    {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), QStringLiteral("point_line_distance")},
                                                                               {QStringLiteral("point"), point}, {QStringLiteral("line"), line}}},
                                    {QStringLiteral("value"), distance}}).toStdString());
        } catch (const KernelError &) {
        }
    }
    reload();
    emit changed();
    return point;
}

bool NgSketcher::project_3d(const std::vector<std::pair<QString, QString>> &sources_picked, bool section, bool helper) {
    if (!active_ || sources_picked.empty()) {
        return false;
    }
    // Straight edges along a wall are projected as the wall (not for a section: that is where the plane cuts them).
    std::vector<std::pair<QString, QString>> sources;
    std::vector<std::pair<QString, QString>> cuts;   // slanted walls: their section by the sketch plane
    int walls = 0;
    for (const auto &source : sources_picked) {
        bool cut = false;
        const QString wall = section ? QString() : wall_of_edge(source.first, source.second, &cut);
        if (!wall.isEmpty() && cut) {
            ++walls;
            if (std::none_of(cuts.begin(), cuts.end(), [&](const auto &given) { return given.first == source.first && given.second == wall; })) {
                cuts.push_back({source.first, wall});
            }
        } else if (!wall.isEmpty()) {
            ++walls;
            const bool twice = std::any_of(sources.begin(), sources.end(), [&](const auto &given) { return given.first == source.first && given.second == wall; });
            if (!twice) {
                sources.push_back({source.first, wall});
            }
        } else {
            sources.push_back(source);
        }
    }
    if (walls > 0) {
        emit status(walls == 1 ? QCoreApplication::translate("cadcat", "The edge is projected as its wall: it keeps its place when the edge is chamfered or rounded")
                               : QCoreApplication::translate("cadcat", "%1 edges are projected as their walls: they keep their places when the edges are chamfered or rounded").arg(walls));
    }
    bool any = false;
    for (const auto &source : cuts) {
        QJsonObject result;
        const bool done = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.project")}, {QStringLiteral("sketch"), uid_}, {QStringLiteral("source"), source.second},
                                    {QStringLiteral("body"), source.first}, {QStringLiteral("linked"), true}, {QStringLiteral("section"), true}}), &result);
        if (done && !result.value(QStringLiteral("entities")).toArray().isEmpty()) {
            any = true;
            if (helper) {
                for (const QJsonValue &id : result.value(QStringLiteral("entities")).toArray()) {
                    helpers_.insert(id.toString());
                }
            }
        } else {
            // The plane touches the wall only along its boundary: the section may come out empty, and then the edge itself is projected.
            for (const auto &picked : sources_picked) {
                if (picked.first == source.first) {
                    bool again = false;
                    if (wall_of_edge(picked.first, picked.second, &again) == source.second && again) {
                        sources.push_back(picked);
                    }
                }
            }
        }
    }
    for (const auto &source : sources) {
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.project")},
                            {QStringLiteral("sketch"), uid_},
                            {QStringLiteral("source"), source.second},
                            {QStringLiteral("body"), source.first},
                            {QStringLiteral("linked"), true}};
        if (section) {
            command.insert(QStringLiteral("section"), true);
        }
        QJsonObject result;
        if (run(json(command), &result)) {
            any = true;
            if (helper) {
                for (const QJsonValue &id : result.value(QStringLiteral("entities")).toArray()) {
                    helpers_.insert(id.toString());
                }
            }
        }
    }
    if (any) {
        if (helper) {
            save_helpers();
        }
        reload();
        emit changed();
    }
    return any;
}

bool NgSketcher::project_silhouette(const QString &body_uid) {
    std::vector<std::pair<QString, QString>> faces;
    try {
        const QJsonArray answer = QJsonDocument::fromJson(QByteArray::fromStdString(
            document_.query(json({{QStringLiteral("query"), QStringLiteral("faces")}, {QStringLiteral("body"), body_uid}}).toStdString()))).array();
        for (const QJsonValue &value : answer) {
            const QJsonArray names = value.toObject().value(QStringLiteral("names")).toArray();
            if (!names.isEmpty()) {
                faces.push_back({body_uid, names.first().toString()});
            }
        }
    } catch (const KernelError &failure) {
        emit error(QString::fromStdString(failure.what()));
        return false;
    }
    // Face after face. Each face gives its outline, and the faces of a body lie over one another (the top and the
    // bottom of a block, its sides seen edge on), so what an earlier face gave is not kept again.
    const auto same_curve = [](const Curve &x, const Curve &y) {
        const auto near = [](double p, double q) { return std::abs(p - q) < 1e-6 * std::max(1.0, std::max(std::abs(p), std::abs(q))); };
        if (x.kind != y.kind) {
            return false;
        }
        if (x.kind == NgSketchCurve::Kind::Line) {
            return (near(x.a[0], y.a[0]) && near(x.a[1], y.a[1]) && near(x.b[0], y.b[0]) && near(x.b[1], y.b[1]))
                   || (near(x.a[0], y.b[0]) && near(x.a[1], y.b[1]) && near(x.b[0], y.a[0]) && near(x.b[1], y.a[1]));
        }
        const bool same_round = near(x.a[0], y.a[0]) && near(x.a[1], y.a[1]) && near(x.radius, y.radius);
        return x.kind == NgSketchCurve::Kind::Circle ? same_round
                                                     : same_round && near(x.start_angle, y.start_angle) && near(x.end_angle, y.end_angle);
    };
    bool any = false;
    for (const auto &face : faces) {
        QJsonObject result;
        if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.project")},
                       {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("source"), face.second},
                       {QStringLiteral("body"), face.first},
                       {QStringLiteral("linked"), true}}),
                 &result)) {
            continue;
        }
        QStringList made;
        for (const QJsonValue &value : result.value(QStringLiteral("entities")).toArray()) {
            made << value.toString();
        }
        reload();
        QStringList duplicates;
        int fresh_curves = 0;
        for (const QString &id : made) {
            const Curve *fresh = curve_by_id(id);
            if (fresh == nullptr) {
                continue;   // a point
            }
            ++fresh_curves;
            for (const Curve &old : curves_) {
                if (!old.axis && !made.contains(old.id) && same_curve(*fresh, old)) {
                    duplicates << id;
                    break;
                }
            }
        }
        // All of it lies over earlier curves: the whole projection goes (its points too); else only the doubles.
        const QStringList gone = (fresh_curves > 0 && duplicates.size() == fresh_curves) ? made : duplicates;
        if (!gone.isEmpty()) {
            QJsonArray items;
            for (const QString &id : gone) {
                items.append(id);
            }
            run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_}, {QStringLiteral("items"), items}}));
            reload();
        }
        any = any || gone.size() < made.size() || gone.isEmpty();
    }
    if (any) {
        emit changed();
    }
    return any;
}

bool NgSketcher::round_with_spline(const QString &first_id, const QString &second_id, double radius) {
    // The kernel's fillet takes lines and circular arcs only. For a spline the corner is made of the parts the kernel
    // has: where a circle of the radius touches both curves is found here, both curves are cut there, the pieces at the
    // corner removed, and an arc of that radius is drawn tangent to both with its radius dimension, as the fillet does.
    struct Walk {
        QString id;
        std::vector<QPointF> path;   // from the start to the end (a line's two ends, a sample of an arc or a spline)
    };
    const auto walk_of = [this](const QString &id, Walk &out) {
        const Curve *curve = curve_by_id(id);
        if (curve == nullptr) {
            return false;
        }
        out.id = id;
        out.path.clear();
        if (curve->kind == NgSketchCurve::Kind::Line) {
            out.path = {QPointF(curve->a[0], curve->a[1]), QPointF(curve->b[0], curve->b[1])};
        } else if (curve->kind == NgSketchCurve::Kind::Arc) {
            double sweep = curve->end_angle - curve->start_angle;
            while (sweep <= 0) {
                sweep += 2.0 * 3.14159265358979323846;
            }
            for (int i = 0; i <= 96; ++i) {
                const double t = curve->start_angle + sweep * i / 96;
                out.path.push_back(QPointF(curve->a[0] + curve->radius * std::cos(t), curve->a[1] + curve->radius * std::sin(t)));
            }
        } else if (curve->kind == NgSketchCurve::Kind::Polyline && curve->poly.size() >= 2) {
            for (const std::array<double, 2> &point : curve->poly) {
                out.path.push_back(QPointF(point[0], point[1]));
            }
        } else {
            return false;
        }
        return true;
    };
    Walk a, b;
    if (!walk_of(first_id, a) || !walk_of(second_id, b)) {
        emit error(QCoreApplication::translate("cadcat", "A corner needs two curves with ends."));
        return false;
    }
    const auto close = [](const QPointF &p, const QPointF &q) { return std::hypot(p.x() - q.x(), p.y() - q.y()) < 1e-6; };
    bool a_from_start = true;
    bool b_from_start = true;
    QPointF corner;
    bool found = false;
    for (const bool sa : {true, false}) {
        for (const bool sb : {true, false}) {
            const QPointF pa = sa ? a.path.front() : a.path.back();
            const QPointF pb = sb ? b.path.front() : b.path.back();
            if (!found && close(pa, pb)) {
                found = true;
                a_from_start = sa;
                b_from_start = sb;
                corner = pa;
            }
        }
    }
    if (!found) {
        emit error(QCoreApplication::translate("cadcat", "The two curves do not meet in a corner: join them first."));
        return false;
    }
    const auto leaving = [](const Walk &walk, bool from_start) {
        std::vector<QPointF> path = walk.path;
        if (!from_start) {
            std::reverse(path.begin(), path.end());
        }
        return path;
    };
    const auto length_of = [](const std::vector<QPointF> &path) {
        double length = 0;
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            length += std::hypot(path[i + 1].x() - path[i].x(), path[i + 1].y() - path[i].y());
        }
        return length;
    };
    const auto point_at = [](const std::vector<QPointF> &path, double distance) {
        double walked = 0;
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            const double step = std::hypot(path[i + 1].x() - path[i].x(), path[i + 1].y() - path[i].y());
            if (walked + step >= distance && step > 0) {
                const double t = (distance - walked) / step;
                return QPointF(path[i].x() + t * (path[i + 1].x() - path[i].x()), path[i].y() + t * (path[i + 1].y() - path[i].y()));
            }
            walked += step;
        }
        return path.back();
    };
    const std::vector<QPointF> path_a = leaving(a, a_from_start);
    const std::vector<QPointF> path_b = leaving(b, b_from_start);
    const double length_a = length_of(path_a);
    const double length_b = length_of(path_b);
    constexpr int kSamples = 600;
    const auto resample = [&](const std::vector<QPointF> &path, double total) {
        std::vector<QPointF> out;
        for (int i = 0; i <= kSamples; ++i) {
            out.push_back(point_at(path, total * i / kSamples));
        }
        return out;
    };
    const std::vector<QPointF> ra = resample(path_a, length_a);
    const std::vector<QPointF> rb = resample(path_b, length_b);
    const auto unit = [](const QPointF &from, const QPointF &to) {
        const double dx = to.x() - from.x();
        const double dy = to.y() - from.y();
        const double length = std::hypot(dx, dy);
        return length < 1e-12 ? QPointF(1, 0) : QPointF(dx / length, dy / length);
    };
    const QPointF ta0 = unit(ra[0], ra[5]);
    const QPointF tb0 = unit(rb[0], rb[5]);
    if (std::acos(std::clamp(ta0.x() * tb0.x() + ta0.y() * tb0.y(), -1.0, 1.0)) > 3.14159265358979323846 - 1e-3) {
        emit error(QCoreApplication::translate("cadcat", "The curves run straight on: there is no corner to round."));
        return false;
    }
    // The centre goes along curve A at the radius from it, on the side the other curve lies on; the right place is
    // where that centre is the radius from B too.
    const double side = (-ta0.y() * tb0.x() + ta0.x() * tb0.y()) > 0 ? 1.0 : -1.0;
    const auto centre_at = [&](int i) {
        const QPointF t = unit(ra[static_cast<std::size_t>(std::max(i - 1, 0))], ra[static_cast<std::size_t>(std::min(i + 1, kSamples))]);
        return QPointF(ra[static_cast<std::size_t>(i)].x() - side * radius * t.y(), ra[static_cast<std::size_t>(i)].y() + side * radius * t.x());
    };
    const auto nearest_on_b = [&](const QPointF &c, QPointF &at) {
        double best = 1e300;
        for (const QPointF &p : rb) {
            const double d = std::hypot(p.x() - c.x(), p.y() - c.y());
            if (d < best) {
                best = d;
                at = p;
            }
        }
        return best;
    };
    QPointF touch_b;
    double previous = 0;
    int hit = -1;
    for (int i = 1; i <= kSamples && hit < 0; ++i) {
        QPointF scratch;
        const double value = nearest_on_b(centre_at(i), scratch) - radius;
        if (i > 1 && previous < 0 && value >= 0) {
            hit = i;
        }
        previous = value;
    }
    if (hit < 0) {
        emit error(QCoreApplication::translate("cadcat", "A radius of this size does not fit between the two curves."));
        return false;
    }
    const QPointF centre = centre_at(hit);
    nearest_on_b(centre, touch_b);
    const QPointF cut_a = ra[static_cast<std::size_t>(hit)];
    const QPointF cut_b = touch_b;

    int applied = 0;
    const auto step = [&](const QJsonObject &command, QJsonObject *result = nullptr) {
        if (run(json(command), result)) {
            ++applied;
            return true;
        }
        return false;
    };
    const auto give_up = [&](const QString &why) {
        for (int i = 0; i < applied; ++i) {
            try {
                document_.command(std::string("{\"cmd\": \"undo\"}"));
            } catch (const KernelError &) {
            }
        }
        reload();
        emit error(QCoreApplication::translate("cadcat", "The corner could not be rounded: ") + why);
        return false;
    };
    // The point ids at the ends of a curve of the sketch now, and where they are.
    const auto end_point_near = [&](const QString &id, const QPointF &at) {
        const QJsonObject sketch = read_sketch();
        QHash<QString, QPointF> places;
        for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
            const QJsonObject entity = value.toObject();
            const QJsonArray position = entity.value(QStringLiteral("at")).toArray();
            if (entity.value(QStringLiteral("type")).toString() == QLatin1String("point") && position.size() >= 2) {
                places.insert(entity.value(QStringLiteral("id")).toString(), QPointF(position.at(0).toDouble(), position.at(1).toDouble()));
            }
        }
        for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
            const QJsonObject entity = value.toObject();
            if (entity.value(QStringLiteral("id")).toString() != id) {
                continue;
            }
            QStringList ends;
            if (entity.contains(QStringLiteral("start"))) {
                ends << entity.value(QStringLiteral("start")).toString() << entity.value(QStringLiteral("end")).toString();
            }
            for (const QString &key : {QStringLiteral("control"), QStringLiteral("points")}) {
                const QJsonArray list = entity.value(key).toArray();
                if (ends.isEmpty() && !list.isEmpty()) {
                    ends << list.first().toString() << list.last().toString();
                }
            }
            QString best;
            double best_distance = 1e300;
            for (const QString &candidate : ends) {
                if (!places.contains(candidate)) {
                    continue;
                }
                const double d = std::hypot(places[candidate].x() - at.x(), places[candidate].y() - at.y());
                if (d < best_distance) {
                    best_distance = d;
                    best = candidate;
                }
            }
            return best;
        }
        return QString();
    };
    const auto cut = [&](const QString &id, const QPointF &at, QString &kept, QString &near_piece) {
        QJsonObject result;
        if (!step({{QStringLiteral("cmd"), QStringLiteral("sketch.break")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("curve"), id}, {QStringLiteral("at"), pair(at.x(), at.y())}, {QStringLiteral("mode"), QStringLiteral("point")}},
                  &result)) {
            return false;
        }
        reload();
        kept.clear();
        near_piece.clear();
        for (const QJsonValue &value : result.value(QStringLiteral("made")).toArray()) {
            Walk piece;
            if (!walk_of(value.toString(), piece)) {
                continue;
            }
            if (close(piece.path.front(), corner) || close(piece.path.back(), corner)) {
                near_piece = piece.id;
            } else {
                kept = piece.id;
            }
        }
        return !kept.isEmpty() && !near_piece.isEmpty();
    };
    QString kept_a, near_a, kept_b, near_b;
    if (!cut(first_id, cut_a, kept_a, near_a) || !cut(second_id, cut_b, kept_b, near_b)) {
        return give_up(QCoreApplication::translate("cadcat", "a curve could not be cut."));
    }
    const QString point_a = end_point_near(kept_a, cut_a);
    const QString point_b = end_point_near(kept_b, cut_b);
    if (!step({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
               {QStringLiteral("items"), QJsonArray{near_a, near_b}}})) {
        return give_up(QCoreApplication::translate("cadcat", "the pieces at the corner could not be removed."));
    }
    reload();
    if (point_a.isEmpty() || point_b.isEmpty()) {
        return give_up(QCoreApplication::translate("cadcat", "the cut ends were not found."));
    }
    // The arc leaves the first curve tangent at its cut end and arrives at the second's.
    QJsonObject made;
    if (!step({{QStringLiteral("cmd"), QStringLiteral("sketch.arc")}, {QStringLiteral("sketch"), uid_},
               {QStringLiteral("mode"), QStringLiteral("tangent")}, {QStringLiteral("from"), point_a}, {QStringLiteral("end"), point_b}},
              &made)) {
        return give_up(QCoreApplication::translate("cadcat", "the arc was refused."));
    }
    const QJsonArray arcs = made.value(QStringLiteral("made")).toArray();
    const QString arc_id = arcs.isEmpty() ? QString() : arcs.first().toString();
    if (arc_id.isEmpty()) {
        return give_up(QCoreApplication::translate("cadcat", "no arc was made."));
    }
    // Tangent to the second curve too, and the radius as a dimension (the fillet's R).
    if (!step({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")}, {QStringLiteral("sketch"), uid_},
               {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("tangent")}, {QStringLiteral("a"), arc_id},
                                                           {QStringLiteral("b"), kept_b}, {QStringLiteral("at"), point_b}}}})) {
        return give_up(QCoreApplication::translate("cadcat", "the arc could not be made tangent to the second curve."));
    }
    step({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), uid_},
          {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), QStringLiteral("radius")}, {QStringLiteral("curve"), arc_id}}},
          {QStringLiteral("value"), radius}});   // refused when the arc is held already: the arc stays without it
    return true;
}

bool NgSketcher::run(const QByteArray &command, QJsonObject *result) {
    try {
        const QJsonObject answer =
            QJsonDocument::fromJson(QByteArray::fromStdString(document_.command(command.toStdString()))).object();
        const QString failure = answer.value(QStringLiteral("error")).toString();
        if (!failure.isEmpty()) {
            emit error(failure);
            return false;
        }
        if (answer.contains(QStringLiteral("status"))) {
            report_status(answer.value(QStringLiteral("status")).toObject());
        }
        if (construction_) {
            mark_construction(command, answer);
        }
        if (result != nullptr) {
            *result = answer;
        }
        return true;
    } catch (const KernelError &failure) {
        emit error(QString::fromStdString(failure.what()));
        return false;
    }
}

void NgSketcher::report_status(const QJsonObject &state) {
    // MitCad's status line: "Sketch1: fully constrained".
    QString text;
    if (!state.value(QStringLiteral("conflicts")).toArray().isEmpty()) {
        text = QCoreApplication::translate("cadcat", "over-constrained");
    } else if (state.value(QStringLiteral("dof")).toInt() == 0) {
        text = QCoreApplication::translate("cadcat", "fully constrained");
    } else {
        text = QCoreApplication::translate("cadcat", "%1 degrees of freedom").arg(state.value(QStringLiteral("dof")).toInt());
    }
    emit status(text);
}

void NgSketcher::mark_construction(const QByteArray &command, const QJsonObject &result) {
    // A drawing command's curves become construction geometry while the setting is on.
    const QString cmd = QJsonDocument::fromJson(command).object().value(QStringLiteral("cmd")).toString();
    if (cmd != QLatin1String("sketch.add_line") && cmd != QLatin1String("sketch.add_rectangle")
        && cmd != QLatin1String("sketch.add_circle") && cmd != QLatin1String("sketch.arc")
        && cmd != QLatin1String("sketch.rectangle") && cmd != QLatin1String("sketch.circle")) {
        return;
    }
    QJsonArray curves = result.value(QStringLiteral("made")).toArray();
    if (curves.isEmpty()) {
        curves = result.value(QStringLiteral("curves")).toArray();
    }
    if (curves.isEmpty()) {
        return;
    }
    try {
        document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_construction")},
                                {QStringLiteral("sketch"), uid_},
                                {QStringLiteral("curves"), curves},
                                {QStringLiteral("construction"), true}}).toStdString());
    } catch (const KernelError &) {
    }
}

double NgSketcher::grid_step() const {
    if (!options_.grid_automatic) {
        return options_.grid_step;
    }
    // A step of 1, 2 or 5 times a power of ten that is at least a dozen pixels wide.
    const double wanted = 12.0 * surface_.sketch_scale();
    double step = 1e-3;
    while (step < wanted) {
        for (const double factor : {1.0, 2.0, 5.0}) {
            if (step * factor >= wanted) {
                return step * factor;
            }
        }
        step *= 10.0;
    }
    return step;
}

const NgSketcher::Curve *NgSketcher::curve_by_id(const QString &id) const {
    for (const Curve &curve : curves_) {
        if (curve.id == id) {
            return &curve;
        }
    }
    return nullptr;
}

const NgSketcher::Point *NgSketcher::point_by_id(const QString &id) const {
    for (const Point &point : points_) {
        if (point.id == id) {
            return &point;
        }
    }
    return nullptr;
}

void NgSketcher::draw_selection() {
    std::vector<NgSketchCurve> shown;
    std::vector<Pick> lit = selection_;
    lit.insert(lit.end(), related_.begin(), related_.end());
    lit.insert(lit.end(), window_hits_.begin(), window_hits_.end());
    // The first of two elements a tool asks for stays lit until the second is taken.
    for (const QString &first : {fillet_first_, more_first_}) {
        if (!first.isEmpty()) {
            lit.push_back({first, false});
        }
    }
    lit_count_ = static_cast<int>(lit.size());
    for (const Pick &pick : lit) {
        NgSketchCurve drawn;
        if (pick.point) {
            if (const Point *point = point_by_id(pick.id)) {
                drawn.kind = NgSketchCurve::Kind::Circle;   // a point is marked by a small ring
                drawn.a[0] = point->u;
                drawn.a[1] = point->v;
                drawn.radius = 4.0 * surface_.sketch_scale();
                shown.push_back(drawn);
            }
        } else if (const Curve *curve = curve_by_id(pick.id)) {
            drawn.kind = curve->kind;
            drawn.a[0] = curve->a[0];
            drawn.a[1] = curve->a[1];
            drawn.b[0] = curve->b[0];
            drawn.b[1] = curve->b[1];
            drawn.radius = curve->radius;
            drawn.start_angle = curve->start_angle;
            drawn.end_angle = curve->end_angle;
            drawn.poly = curve->poly;
            shown.push_back(drawn);
        }
    }
    show({}, shown);
}

bool NgSketcher::selection_fits(const QString &kind, std::size_t points, std::size_t curves) const {
    if (kind == QLatin1String("horizontal") || kind == QLatin1String("vertical")) {
        return curves >= 1;
    }
    if (kind == QLatin1String("horizontal_vertical")) {
        return curves >= 1 || points == 2;
    }
    if (kind == QLatin1String("coincident")) {
        return points == 2 || (points == 1 && curves == 1);
    }
    if (kind == QLatin1String("midpoint")) {
        return points == 1 && curves == 1;
    }
    if (kind == QLatin1String("fix") || kind == QLatin1String("unfix")) {
        return points + curves >= 1;
    }
    if (kind == QLatin1String("origin")) {
        return points >= 1;
    }
    if (kind == QLatin1String("symmetric")) {
        return (points == 2 && curves == 1) || curves == 3;
    }
    return curves == 2 || (curves == 1 && points == 1);   // parallel, perpendicular, equal, collinear, tangent, concentric
}

void NgSketcher::try_pending_constraint() {
    if (pending_constraint_.isEmpty()) {
        return;
    }
    std::size_t points = 0;
    std::size_t curves = 0;
    for (const Pick &pick : selection_) {
        (pick.point ? points : curves) += 1;
    }
    if (selection_fits(pending_constraint_, points, curves)) {
        const QString kind = pending_constraint_;
        pending_constraint_.clear();
        apply_constraint(kind);
    }
}

void NgSketcher::apply_constraint(const QString &kind) {
    if (!active_) {
        return;
    }
    // What the Select tool picked, sorted into points and curves.
    std::vector<QString> points;
    std::vector<QString> curves;
    for (const Pick &pick : selection_) {
        (pick.point ? points : curves).push_back(pick.id);
    }
    if (!selection_fits(kind, points.size(), curves.size())) {
        // Not enough picked yet: the constraint waits and is made when the picks fit it (Esc gives it up). The
        // elements are picked with the Select tool, so a drawing tool gives way to it.
        if (tool_ != Tool::Select) {
            set_tool(Tool::Select);
            emit tool_changed(static_cast<int>(Tool::Select));
        }
        pending_constraint_ = kind;
        emit status(QCoreApplication::translate("cadcat", "pick the elements for this constraint (Esc gives it up)"));
        return;
    }
    pending_constraint_.clear();
    if (extra_constraint(kind, points, curves)) {
        return;
    }
    QStringList errors;
    const auto add = [&](const QJsonObject &constraint) {
        QJsonObject made;
        if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                       {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("constraint"), constraint}}),
                 &made)) {
            return false;
        }
        return true;
    };
    bool done = false;
    if (kind == QLatin1String("horizontal") || kind == QLatin1String("vertical")) {
        for (const QString &id : curves) {
            if (const Curve *curve = curve_by_id(id); curve != nullptr && curve->kind == NgSketchCurve::Kind::Line) {
                done = add(QJsonObject{{QStringLiteral("type"), kind}, {QStringLiteral("line"), id}}) || done;
            }
        }
    } else if (kind == QLatin1String("horizontal_vertical")) {
        // Each picked line is made horizontal or vertical, whichever it is nearer; two points are aligned.
        for (const QString &id : curves) {
            if (const Curve *curve = curve_by_id(id); curve != nullptr && curve->kind == NgSketchCurve::Kind::Line) {
                const bool horizontal = std::abs(curve->b[0] - curve->a[0]) >= std::abs(curve->b[1] - curve->a[1]);
                done = add(QJsonObject{{QStringLiteral("type"), horizontal ? QStringLiteral("horizontal") : QStringLiteral("vertical")},
                                       {QStringLiteral("line"), id}}) || done;
            }
        }
        if (points.size() == 2) {
            const Point *a = point_by_id(points[0]);
            const Point *b = point_by_id(points[1]);
            if (a != nullptr && b != nullptr) {
                const bool horizontal = std::abs(b->u - a->u) >= std::abs(b->v - a->v);
                done = add(QJsonObject{{QStringLiteral("type"), horizontal ? QStringLiteral("horizontal_points") : QStringLiteral("vertical_points")},
                                       {QStringLiteral("a"), points[0]}, {QStringLiteral("b"), points[1]}}) || done;
            }
        }
    } else if (kind == QLatin1String("coincident")) {
        if (points.size() == 2) {
            done = add(QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                   {QStringLiteral("point"), points[0]}, {QStringLiteral("entity"), points[1]}});
        } else if (points.size() == 1 && curves.size() == 1) {
            done = add(QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                   {QStringLiteral("point"), points[0]}, {QStringLiteral("entity"), curves[0]}});
        }
    } else if (kind == QLatin1String("origin")) {
        // Every picked point is held at the origin.
        const QString origin = ensure_origin();
        for (const QString &id : points) {
            if (!origin.isEmpty() && id != origin) {
                done = add(QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                       {QStringLiteral("point"), id}, {QStringLiteral("entity"), origin}}) || done;
            }
        }
    } else if (kind == QLatin1String("midpoint")) {
        if (points.size() == 1 && curves.size() == 1) {
            done = add(QJsonObject{{QStringLiteral("type"), QStringLiteral("midpoint")},
                                   {QStringLiteral("point"), points[0]}, {QStringLiteral("curve"), curves[0]}});
        }
    } else if (kind == QLatin1String("fix") || kind == QLatin1String("unfix")) {
        QJsonArray entities;
        for (const Pick &pick : selection_) {
            entities.append(pick.id);
        }
        if (!entities.isEmpty()) {
            done = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_fixed")},
                             {QStringLiteral("sketch"), uid_},
                             {QStringLiteral("entities"), entities},
                             {QStringLiteral("fixed"), kind == QLatin1String("fix")}}));
        }
    } else {
        // parallel, perpendicular, equal, collinear, tangent, concentric: two curves.
        QString junction_id;
        if (curves.size() == 1 && points.size() == 1) {
            // A curve and the point where it joins another: the other curve is the second one (the click near the
            // junction picks the point first).
            if (const Point *junction = point_by_id(points[0])) {
                junction_id = junction->id;
                for (const Curve &other : curves_) {
                    if (other.axis || other.id == curves[0]) {
                        continue;
                    }
                    std::vector<QPointF> ends;
                    if (other.kind == NgSketchCurve::Kind::Line) {
                        ends = {QPointF(other.a[0], other.a[1]), QPointF(other.b[0], other.b[1])};
                    } else if (other.kind == NgSketchCurve::Kind::Arc) {
                        ends = {QPointF(other.a[0] + other.radius * std::cos(other.start_angle), other.a[1] + other.radius * std::sin(other.start_angle)),
                                QPointF(other.a[0] + other.radius * std::cos(other.end_angle), other.a[1] + other.radius * std::sin(other.end_angle))};
                    } else if (other.kind == NgSketchCurve::Kind::Polyline && other.poly.size() >= 2) {
                        ends = {QPointF(other.poly.front()[0], other.poly.front()[1]), QPointF(other.poly.back()[0], other.poly.back()[1])};
                    }
                    for (const QPointF &end : ends) {
                        if (std::hypot(end.x() - junction->u, end.y() - junction->v) < 1e-6 && curves.size() == 1) {
                            curves.push_back(other.id);
                        }
                    }
                }
            }
        }
        if (curves.size() == 2) {
            QJsonObject constraint{{QStringLiteral("type"), kind}, {QStringLiteral("a"), curves[0]}, {QStringLiteral("b"), curves[1]}};
            if (kind == QLatin1String("tangent") && !junction_id.isEmpty()) {
                constraint.insert(QStringLiteral("at"), junction_id);   // where the two meet (a spline needs to be told)
            }
            done = add(constraint);
            if (!done && constraint.contains(QStringLiteral("at"))) {
                constraint.remove(QStringLiteral("at"));
                done = add(constraint);
            }
        }
    }
    if (!done) {
        emit status(QCoreApplication::translate("cadcat", "pick what this constraint takes (with the Select tool)"));
        return;
    }
    selection_.clear();
    reload();
    emit changed();
}

QJsonObject NgSketcher::read_sketch() {
    try {
        return QJsonDocument::fromJson(QByteArray::fromStdString(
                                           document_.query(json({{QStringLiteral("query"), QStringLiteral("sketch")},
                                                                 {QStringLiteral("uid"), uid_}}).toStdString())))
            .object();
    } catch (const KernelError &failure) {
        emit error(QString::fromStdString(failure.what()));
        return {};
    }
}

bool NgSketcher::begin(const QString &plane) {
    QJsonObject made;
    // A plane is a name ("xy", a construction plane's uid) or, written as JSON, a planar face of a body.
    const QJsonValue where = plane.startsWith(QLatin1Char('{')) ? QJsonValue(QJsonDocument::fromJson(plane.toUtf8()).object()) : QJsonValue(plane);
    QJsonObject create{{QStringLiteral("cmd"), QStringLiteral("sketch.create")}, {QStringLiteral("plane"), where}};
    // The classic axes on the origin planes: yz has H = Y and V = Z, zx has H = -X and V = Z (xy is the same in both). The kernel's
    // planes are turned otherwise, so the new sketch carries a frame of its own, written in its plane's (x, y, normal); the plane
    // and its normal stay, and sketches made before keep what they have.
    const auto turned = [&create](const QJsonArray &h, const QJsonArray &v) {
        create.insert(QStringLiteral("frame"), QJsonObject{{QStringLiteral("origin"), QJsonArray{0, 0, 0}}, {QStringLiteral("x_axis"), h}, {QStringLiteral("y_axis"), v}});
    };
    if (plane == QLatin1String("yz")) {
        turned(QJsonArray{0, 1, 0}, QJsonArray{-1, 0, 0});
    } else if (plane == QLatin1String("xz")) {
        turned(QJsonArray{-1, 0, 0}, QJsonArray{0, -1, 0});
    }
    if (!run(json(create), &made)) {
        return false;
    }
    return resume(made.value(QStringLiteral("uid")).toString());
}

void NgSketcher::reload_options() {
    options_ = NgSketcherSettings::load();
    construction_ = options_.construction;
    snap_grid_ = options_.snap_to_grid;
    show_grid();
}

void NgSketcher::show_grid() {
    if (!active_) {
        return;
    }
    double step = 0.0;
    QString key;
    if (snap_grid_) {
        step = grid_step();
        const double snapped = step;
        // A fixed step finer than a few pixels would paint the view over: every n-th line of it is drawn then.
        const double least = 4.0 * surface_.sketch_scale();
        if (step > 0.0 && step < least) {
            step *= std::ceil(least / step);
        }
        const auto mm = [](double value) { return QLocale().toString(value, 'g', 6); };
        key = QCoreApplication::translate("cadcat", "Grid %1 mm, darker lines every %2 mm").arg(mm(step), mm(10.0 * step));
        if (step != snapped) {
            key += QCoreApplication::translate("cadcat", "; clicks snap every %1 mm").arg(mm(snapped));
        }
    }
    surface_.set_sketch_grid(step, key);
}

bool NgSketcher::resume(const QString &uid) {
    reload_options();   // a sketch starts with what Tools > Options says
    uid_ = uid;
    // The sketcher draws the sketch itself: its visibility is left as it is, so that opening it adds no Undo step.
    active_ = true;
    cancel_in_flight();
    saved_.clear();
    const QJsonObject frame = read_sketch().value(QStringLiteral("frame")).toObject();
    read_vector(frame.value(QStringLiteral("origin")), frame_.origin);
    read_vector(frame.value(QStringLiteral("x_axis")), frame_.x_axis);
    read_vector(frame.value(QStringLiteral("y_axis")), frame_.y_axis);
    read_vector(frame.value(QStringLiteral("normal")), frame_.normal);
    surface_.begin_sketch(frame_);
    reload();
    if (mark_helpers_construction()) {
        reload();   // helpers of an older file become construction too
    }
    emit changed();   // the sketch stands in the tree
    return true;
}

void NgSketcher::end() {
    if (!active_) {
        return;
    }
    active_ = false;
    hover_.clear();
    hover_key_.clear();
    forget_tracked();
    cancel_in_flight();
    surface_.end_sketch();
    emit left();
}

void NgSketcher::set_tool(Tool tool) {
    tool_ = tool;
    pending_constraint_.clear();
    hover_.clear();
    hover_key_.clear();
    forget_tracked();
    cancel_in_flight();
    if (tool != Tool::Select && tool != Tool::Mirror && tool != Tool::Symmetry && tool != Tool::Translate && tool != Tool::Rotate && tool != Tool::Scale && tool != Tool::Offset) {   // Mirror takes what Select picked
        selection_.clear();
    }
    draw_selection();
    if (tool == Tool::Connect) {
        connecting_ = true;
        open_connect_dialog(nullptr);
    }
    if (tool == Tool::Offset) {
        bool curves_picked = false;
        for (const Pick &pick : selection_) {
            curves_picked = curves_picked || !pick.point;
        }
        if (curves_picked) {
            offsetting_ = true;
            open_offset_dialog(nullptr);   // the picked chain is offset
        } else {
            emit status(QCoreApplication::translate("cadcat", "Offset: click the curve to offset (or pick a chain with Select first)"));
        }
    }
}

void NgSketcher::cancel_in_flight() {
    clear_window();
    if (translating_ || translate_dialog_ != nullptr) {
        translate_close();
    }
    if (rotating_ || rotate_dialog_ != nullptr) {
        rotate_close();
    }
    if (scaling_ || scale_dialog_ != nullptr) {
        scale_close();
    }
    if (offsetting_ || offset_dialog_ != nullptr) {
        offset_close();
    }
    if (connecting_ || connect_dialog_ != nullptr) {
        connect_close();
    }
    spline_pts_.clear();
    spline_ids_.clear();
    more_points_.clear();
    more_values_.clear();
    more_first_.clear();
    tan_lines_.clear();
    connect_curve_.clear();
    clicks_ = 0;
    chain_arc_ = ChainArc::None;
    arc_step_ = 0;
    dim_first_.clear();
    if (!dim_lines_.isEmpty()) {
        dim_lines_.clear();
        dim_shift_.remove(QStringLiteral("pending"));
        rebuild_overlay();
        show();
    }
    fillet_first_.clear();
    first_id_.clear();
    chain_start_id_.clear();
}

void NgSketcher::reload() {
    plane_edges_ready_ = false;   // the body edges in the plane are looked up again when next needed
    window_.clear();
    window_hits_.clear();
    hover_.clear();
    hover_key_.clear();
    saved_.clear();
    points_.clear();
    curves_.clear();
    constraints_.clear();
    dims_.clear();
    origin_id_.clear();
    axis_x_id_.clear();
    axis_y_id_.clear();
    own_axis_id_ = sketch_axis(document_, uid_);
    load_symmetries();
    load_helpers();
    const QJsonObject sketch = read_sketch();
    draw_texts(sketch.value(QStringLiteral("texts")).toArray());
    // The points inside a computed curve (an offset of an ellipse or a spline) cannot be edited: they are neither
    // marked nor picked. The ends of such a curve stay.
    QSet<QString> inner;
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        const QJsonObject entity = value.toObject();
        if (!entity.value(QStringLiteral("derived")).toBool(false)) {
            continue;
        }
        for (const QString &key : {QStringLiteral("control"), QStringLiteral("points")}) {
            const QJsonArray list = entity.value(key).toArray();
            const bool closed = entity.value(QStringLiteral("closed")).toBool(false) || (!list.isEmpty() && list.first() == list.last());
            for (qsizetype i = closed ? 0 : 1; i < list.size() - (closed ? 0 : 1); ++i) {
                inner.insert(list.at(i).toString());
            }
        }
    }
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        const QJsonObject entity = value.toObject();
        const QString type = entity.value(QStringLiteral("type")).toString();
        const bool axis = entity.contains(QStringLiteral("axis"));
        const bool constrained = entity.value(QStringLiteral("fully_constrained")).toBool(false);
        if (type == QLatin1String("point")) {
            const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
            if (at.size() >= 2 && !inner.contains(entity.value(QStringLiteral("id")).toString())) {
                Point point;
                point.id = entity.value(QStringLiteral("id")).toString();
                point.u = at.at(0).toDouble();
                point.v = at.at(1).toDouble();
                point.axis = axis;
                point.fixed = entity.value(QStringLiteral("fixed")).toBool(false);
                point.constrained = constrained;
                point.helper = helpers_.contains(point.id);
                // The origin is the fixed point at (0, 0) that no axis line ends in.
                if (!axis && point.fixed && std::hypot(point.u, point.v) < 1e-9) {
                    origin_id_ = point.id;
                }
                points_.push_back(point);
            }
            continue;
        }
        NgSketchCurve drawn;
        if (!curve_from_entity(entity, drawn)) {
            continue;
        }
        if (axis) {
            (entity.value(QStringLiteral("axis")).toString() == QLatin1String("x") ? axis_x_id_ : axis_y_id_) =
                entity.value(QStringLiteral("id")).toString();
        }
        const bool construction = entity.value(QStringLiteral("construction")).toBool(false);
        drawn.color = entity.value(QStringLiteral("id")).toString() == own_axis_id_ && construction ? (constrained ? SketchAxisDone : SketchAxis)
                      : construction ? (constrained ? SketchConstructionDone : SketchConstruction) : constrained ? SketchGreen : SketchWhite;
        const bool helper = helpers_.contains(entity.value(QStringLiteral("id")).toString());
        if (!axis && !helper) {
            saved_.push_back(drawn);   // the axes are drawn as the sketch's own, longer and yellow
        }
        Curve curve;
        curve.helper = helper;
        curve.axis = axis;
        if (const QJsonValue center = entity.value(QStringLiteral("center")); center.isString()) {
            curve.center = center.toString();
        }
        curve.constrained = constrained;
        curve.construction = construction;
        curve.id = entity.value(QStringLiteral("id")).toString();
        curve.kind = drawn.kind;
        curve.arc = drawn.kind == NgSketchCurve::Kind::Arc;   // its radius dimension stays on it
        curve.a[0] = drawn.a[0];
        curve.a[1] = drawn.a[1];
        curve.b[0] = drawn.b[0];
        curve.b[1] = drawn.b[1];
        curve.radius = drawn.radius;
        curve.start_angle = drawn.start_angle;
        curve.end_angle = drawn.end_angle;
        curve.poly = drawn.poly;
        curves_.push_back(curve);
    }
    for (const QJsonValue &value : sketch.value(QStringLiteral("constraints")).toArray()) {
        const QJsonObject row = value.toObject();
        Constraint constraint;
        constraint.id = row.value(QStringLiteral("id")).toString();
        constraint.type = row.value(QStringLiteral("type")).toString();
        constraint.a = row.value(QStringLiteral("a")).toString();
        constraint.b = row.value(QStringLiteral("b")).toString();
        constraint.line = row.value(QStringLiteral("line")).toString();
        constraint.point = row.value(QStringLiteral("point")).toString();
        constraint.curve = row.value(QStringLiteral("curve")).toString();
        constraint.at = row.value(QStringLiteral("at")).toString();
        constraints_.push_back(constraint);
    }
    connects_.clear();
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        const QJsonObject entity = value.toObject();
        if (entity.value(QStringLiteral("type")).toString() != QLatin1String("spline")) {
            continue;
        }
        const QString spline = entity.value(QStringLiteral("id")).toString();
        ConnectRow row;
        row.spline = spline;
        int found = 0;
        for (const Constraint &constraint : constraints_) {
            if (constraint.a != spline || (constraint.type != QLatin1String("tangent") && constraint.type != QLatin1String("smooth")) || found >= 2) {
                continue;
            }
            const Point *at = point_by_id(constraint.at);
            if (at == nullptr) {
                continue;
            }
            row.curve[found] = constraint.b;
            row.at[found][0] = at->u;
            row.at[found][1] = at->v;
            row.continuity[found] = constraint.type == QLatin1String("smooth") ? 2 : 1;
            ++found;
        }
        if (found < 2) {
            continue;   // a spline without a join at both ends is a plain spline
        }
        row.construction = entity.value(QStringLiteral("construction")).toBool(false);
        // The tension is read back from the legs of the control polygon: a leg of 1 is a third (a fifth) of the gap.
        const QJsonObject geometry = entity.value(QStringLiteral("geometry")).toObject();
        const QJsonArray control = geometry.value(QStringLiteral("control")).toArray();
        const int degree = geometry.value(QStringLiteral("degree")).toInt(3);
        if (control.size() >= 4) {
            const auto at = [&control](int i) { return control.at(i).toArray(); };
            const double gap = std::hypot(at(control.size() - 1).at(0).toDouble() - at(0).at(0).toDouble(),
                                          at(control.size() - 1).at(1).toDouble() - at(0).at(1).toDouble());
            const double nominal = gap / (degree >= 5 ? 5.0 : 3.0);
            if (nominal > 1e-9) {
                const int last = control.size() - 1;
                row.tension[0] = std::hypot(at(1).at(0).toDouble() - at(0).at(0).toDouble(), at(1).at(1).toDouble() - at(0).at(1).toDouble()) / nominal;
                row.tension[1] = std::hypot(at(last - 1).at(0).toDouble() - at(last).at(0).toDouble(), at(last - 1).at(1).toDouble() - at(last).at(1).toDouble()) / nominal;
            }
        }
        connects_.push_back(row);
    }
    offsets_.clear();
    for (const QJsonValue &value : sketch.value(QStringLiteral("offsets")).toArray()) {
        const QJsonObject row = value.toObject();
        OffsetRow offset;
        offset.id = row.value(QStringLiteral("id")).toString();
        for (const QJsonValue &curve : row.value(QStringLiteral("curves")).toArray()) {
            offset.curves.append(curve.toString());
        }
        const QJsonObject info = row.value(QStringLiteral("value")).toObject();
        offset.name = info.value(QStringLiteral("parameter")).toString();
        offset.value = info.value(QStringLiteral("value")).toDouble();
        offsets_.push_back(offset);
    }
    patterns_.clear();
    for (const QJsonValue &value : sketch.value(QStringLiteral("patterns")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString kind = row.value(QStringLiteral("type")).toString();
        if (kind != QLatin1String("rectangular") && kind != QLatin1String("circular")) {
            continue;
        }
        Pattern pattern;
        pattern.id = row.value(QStringLiteral("id")).toString();
        if (kind == QLatin1String("circular")) {
            pattern.circular = true;
            pattern.center = row.value(QStringLiteral("center")).toString();
            pattern.count[0] = row.value(QStringLiteral("count")).toInt(2);
            pattern.count[1] = 1;
            pattern.angle = row.value(QStringLiteral("values")).toArray().at(0).toObject().value(QStringLiteral("value")).toDouble(6.283185307179586);
            for (const QJsonValue &entity : row.value(QStringLiteral("entities")).toArray()) {
                pattern.entities.append(entity.toString());
            }
            patterns_.push_back(pattern);
            continue;
        }
        const QJsonArray count = row.value(QStringLiteral("count")).toArray();
        pattern.count[0] = count.size() > 0 ? count[0].toInt(1) : 1;
        pattern.count[1] = count.size() > 1 ? count[1].toInt(1) : 1;
        const QJsonArray direction = row.value(QStringLiteral("direction")).toArray();
        if (direction.size() == 2) {
            pattern.dir1[0] = direction[0].toDouble();
            pattern.dir1[1] = direction[1].toDouble();
        }
        const QJsonArray direction2 = row.value(QStringLiteral("direction2")).toArray();
        pattern.has_dir2 = direction2.size() == 2;
        pattern.dir2[0] = pattern.has_dir2 ? direction2[0].toDouble() : -pattern.dir1[1];   // else a quarter turn from the first
        pattern.dir2[1] = pattern.has_dir2 ? direction2[1].toDouble() : pattern.dir1[0];
        pattern.spacing = row.value(QStringLiteral("spacing")).toArray();
        pattern.values = row.value(QStringLiteral("values")).toArray();
        for (const QJsonValue &entity : row.value(QStringLiteral("entities")).toArray()) {
            pattern.entities.append(entity.toString());
        }
        patterns_.push_back(pattern);
    }
    for (const QJsonValue &value : sketch.value(QStringLiteral("dimensions")).toArray()) {
        const QJsonObject row = value.toObject();
        Dim dim;
        dim.id = row.value(QStringLiteral("id")).toString();
        dim.type = row.value(QStringLiteral("type")).toString();
        dim.a = row.value(QStringLiteral("a")).toString();
        dim.b = row.value(QStringLiteral("b")).toString();
        dim.line = row.value(QStringLiteral("line")).toString();
        dim.curve = row.value(QStringLiteral("curve")).toString();
        dim.point = row.value(QStringLiteral("point")).toString();
        dim.value = row.value(QStringLiteral("measured")).toDouble();
        dim.is_signed = row.value(QStringLiteral("signed")).toBool(false);
        if (row.value(QStringLiteral("value")).isString()) {
            dim.name = row.value(QStringLiteral("value")).toString();
        }
        dim.driven = row.value(QStringLiteral("driven")).toBool(false);
        if (dim.driven && row.value(QStringLiteral("reference")).isString()) {
            dim.name = row.value(QStringLiteral("reference")).toString();
        }
        dim.expression = row.value(QStringLiteral("expression")).toString();
        if (row.contains(QStringLiteral("reverse_a")) && !row.value(QStringLiteral("reverse_a")).isNull()) {
            dim.has_sides = true;
            dim.reverse_a = row.value(QStringLiteral("reverse_a")).toBool(false);
            dim.reverse_b = row.value(QStringLiteral("reverse_b")).toBool(false);
        }
        if (dim.type == QLatin1String("point_line_distance")) {
            // The kernel measures the size; which side of the line the point lies on is the sign.
            const Point *point = point_by_id(dim.point);
            const Curve *line = curve_by_id(dim.line);
            if (point != nullptr && line != nullptr) {
                dim.is_signed = true;
                if (side_of(*point, *line) < 0) {
                    dim.value = -dim.value;
                }
            }
        }
        dim.side = row.value(QStringLiteral("side")).toString();
        dims_.push_back(dim);
    }
    {
        // Dimensions that share a parameter: the first (lowest number) holds it, the others follow it.
        QHash<QString, int> first_number;
        const auto number_of = [](const QString &id) { return id.mid(1).toInt(); };
        for (const Dim &dim : dims_) {
            if (dim.name.isEmpty() || dim.driven) {
                continue;
            }
            const int n = number_of(dim.id);
            if (!first_number.contains(dim.name) || n < first_number.value(dim.name)) {
                first_number.insert(dim.name, n);
            }
        }
        for (Dim &dim : dims_) {
            dim.follower = !dim.name.isEmpty() && !dim.driven && number_of(dim.id) != first_number.value(dim.name);
        }
    }
    find_internal(sketch);
    recolor();
    rebuild_overlay();
    show();
}

QStringList NgSketcher::selected_curves() const {
    QStringList ids;
    for (const Pick &pick : selection_) {
        if (!pick.point && curve_by_id(pick.id) != nullptr) {
            ids.append(pick.id);
        }
    }
    return ids;
}

void NgSketcher::show_selection() {
    double low[2] = {0, 0}, high[2] = {0, 0};
    bool any = false;
    const auto take = [&](double u, double v) {
        low[0] = any ? std::min(low[0], u) : u;
        low[1] = any ? std::min(low[1], v) : v;
        high[0] = any ? std::max(high[0], u) : u;
        high[1] = any ? std::max(high[1], v) : v;
        any = true;
    };
    for (const Pick &pick : selection_) {
        if (const Point *point = pick.point ? point_by_id(pick.id) : nullptr) {
            take(point->u, point->v);
        }
        const Curve *curve = pick.point ? nullptr : curve_by_id(pick.id);
        if (curve == nullptr) {
            continue;
        }
        if (curve->kind == NgSketchCurve::Kind::Line) {
            take(curve->a[0], curve->a[1]);
            take(curve->b[0], curve->b[1]);
        } else if (!curve->poly.empty()) {
            for (const auto &at : curve->poly) {
                take(at[0], at[1]);
            }
        } else {   // (an arc by its whole circle)
            take(curve->a[0] - curve->radius, curve->a[1] - curve->radius);
            take(curve->a[0] + curve->radius, curve->a[1] + curve->radius);
        }
    }
    if (!any) {
        emit status(QCoreApplication::translate("cadcat", "Show: pick the elements with Select first"));
        return;
    }
    // A single point, or a line along an axis, still gets a box with a size.
    const double least = std::max({high[0] - low[0], high[1] - low[1], 2.0}) / 4.0;
    for (int i = 0; i < 2; ++i) {
        if (high[i] - low[i] < least) {
            const double middle = (low[i] + high[i]) / 2.0;
            low[i] = middle - least / 2.0;
            high[i] = middle + least / 2.0;
        }
    }
    surface_.show_box(low[0], low[1], high[0], high[1]);
}

void NgSketcher::clipboard_menu(const QPoint &global) {
    // Opened after the button is let go, or the release would take the first entry at once.
    QTimer::singleShot(0, this, [this, global] {
        QMenu menu(surface_.widget());
        QAction *copy = menu.addAction(QCoreApplication::translate("cadcat", "Copy"));
        QAction *paste = menu.addAction(QCoreApplication::translate("cadcat", "Paste"));
        QAction *show_them = menu.addAction(QCoreApplication::translate("cadcat", "Show the selected"));
        menu.addSeparator();
        QAction *remove = menu.addAction(QCoreApplication::translate("cadcat", "Delete"));
        copy->setEnabled(has_copyable());
        show_them->setEnabled(has_selection());
        remove->setEnabled(has_copyable() || !selected_constraints_.isEmpty());
        paste->setEnabled(can_paste());
        QAction *chosen = menu.exec(global);
        if (chosen == copy) {
            copy_selection();
        } else if (chosen == paste) {
            paste_selection();
        } else if (chosen == show_them) {
            show_selection();
        } else if (chosen == remove) {
            delete_selection();
        }
    });
}

QStringList NgSketcher::text_ids() const {
    QStringList ids;
    for (const auto &[id, poly] : text_shapes_) {
        if (!ids.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

int NgSketcher::state_color(bool constrained, bool internal) const {
    // Red: over-constrained. Green: fully constrained. Blue: its shape is defined, its place is not. White: free.
    return over_constrained_ ? SketchRed : constrained ? SketchGreen : internal ? SketchBlue : SketchWhite;
}

void NgSketcher::recolor() {
    std::size_t index = 0;
    for (const Curve &curve : curves_) {
        if (curve.axis || curve.helper) {
            continue;   // drawn apart (axes) or not drawn (hidden helpers): `saved_` holds neither, so the colours stay in step
        }
        if (index < saved_.size()) {
            saved_[index].color = curve.construction ? (curve.id == own_axis_id_ ? (curve.constrained ? SketchAxisDone : SketchAxis)
                                                                                 : (curve.constrained ? SketchConstructionDone : SketchConstruction))
                                                     : state_color(curve.constrained, internal_.contains(curve.id));
        }
        ++index;
    }
}

void NgSketcher::find_internal(const QJsonObject &sketch) {
    const NgSketchShape shape = sketch_shape(document_, uid_, sketch);
    internal_ = shape.defined;
    over_constrained_ = shape.over_constrained;
}

void NgSketcher::clear_picks() {
    selection_.clear();
    related_.clear();
    selected_constraints_.clear();
    text_selected_.clear();
    window_texts_.clear();
}

void NgSketcher::select_items(const QStringList &ids) {
    if (!active_) {
        return;
    }
    clear_picks();
    const auto resolve = [this](const QString &id, std::vector<Pick> &into) {
        if (id.isEmpty()) {
            return;
        }
        if (point_by_id(id) != nullptr) {
            into.push_back({id, true});
        } else if (const Curve *curve = curve_by_id(id); curve != nullptr && !curve->axis) {
            into.push_back({id, false});
        }
    };
    for (const QString &id : ids) {
        if (id.startsWith(QLatin1Char('t'))) {
            text_selected_ = id;
        } else if (id.startsWith(QLatin1Char('k'))) {
            selected_constraints_.append(id);
            for (const Constraint &constraint : constraints_) {
                if (constraint.id == id) {
                    for (const QString &held : {constraint.a, constraint.b, constraint.line, constraint.point, constraint.curve}) {
                        resolve(held, related_);
                    }
                }
            }
            for (const Dim &dim : dims_) {
                if (dim.id == id) {
                    for (const QString &held : {dim.a, dim.b, dim.line, dim.curve, dim.point}) {
                        resolve(held, related_);
                    }
                }
            }
        } else {
            resolve(id, selection_);
        }
    }
    reload();   // a picked text is drawn lit
    draw_selection();
}

void NgSketcher::show(const std::vector<NgSketchCurve> &preview, const std::vector<NgSketchCurve> &selected) {
    std::vector<NgSketchCurve> all;
    all.reserve(saved_.size() + decor_.size());
    for (const NgSketchCurve &curve : saved_) {
        // A plain curve over a drawing sheet stays as the sheet prints it, in the colour chosen for it.
        if (surface_.draws_curves() && (curve.color == SketchWhite || curve.color == SketchGreen || curve.color == SketchBlue)) {
            continue;
        }
        all.push_back(curve);
    }
    all.insert(all.end(), decor_.begin(), decor_.end());
    std::vector<NgSketchCurve> lit = preview;
    // What an open Translate, Rotate or Scale is going to make stays shown, whatever else redraws the sketch.
    lit.insert(lit.end(), command_preview_.begin(), command_preview_.end());
    preview_size_ = static_cast<int>(lit.size());
    lit.insert(lit.end(), hover_.begin(), hover_.end());
    lit.insert(lit.end(), window_.begin(), window_.end());
    surface_.set_sketch_curves(all, lit, selected);
    surface_.set_sketch_labels(labels_);
}

// Where the value of a radius or a diameter stands by default: just outside the arc along the middle of it (a circle: at 45 degrees), so that it
// is seen with the curve even when the centre is far away; the dimension line runs from the centre through it.
static void round_dimension_default(double centre_u, double centre_v, double radius, bool arc, double start_angle, double end_angle, double px, double &direction_u,
                                    double &direction_v, double &label_u, double &label_v) {
    double angle = 0.7853981633974483;
    if (arc) {
        double sweep = end_angle - start_angle;
        while (sweep <= 0.0) {
            sweep += 6.283185307179586;
        }
        angle = start_angle + sweep / 2.0;
    }
    direction_u = std::cos(angle);
    direction_v = std::sin(angle);
    label_u = centre_u + direction_u * (radius + 6 * px);
    label_v = centre_v + direction_v * (radius + 6 * px);
}

void NgSketcher::rebuild_overlay() {
    show_grid();   // its step follows the zoom
    // What classic CAD draws over a sketch from its first moment: the axes at the origin, a small mark at every end, the
    // signs of the constraints (H, V ...) and the dimensions with their values. Sizes are in pixels, so this is
    // made again when the view zooms.
    decor_.clear();
    labels_.clear();
    dim_hits_.clear();
    const double px = surface_.sketch_scale();
    const auto segment = [this](double ax, double ay, double bx, double by, int color) {
        NgSketchCurve curve;
        curve.kind = NgSketchCurve::Kind::Line;
        curve.a[0] = ax;
        curve.a[1] = ay;
        curve.b[0] = bx;
        curve.b[1] = by;
        curve.color = color;
        decor_.push_back(curve);
    };
    const auto text = [this](double u, double v, const QString &value, int color = SketchGreen) {
        NgSketchLabel label;
        label.at[0] = u;
        label.at[1] = v;
        label.text = value;
        label.color = color;
        labels_.push_back(label);
    };
    const auto arrow = [&](double tx, double ty, double dx, double dy, int color) {
        // An arrow head at (tx, ty) pointing along (dx, dy) (a unit vector), eight pixels long.
        const double l = 8 * px;
        segment(tx, ty, tx - dx * l + dy * l * 0.35, ty - dy * l - dx * l * 0.35, color);
        segment(tx, ty, tx - dx * l - dy * l * 0.35, ty - dy * l + dx * l * 0.35, color);
    };

    // The axes: yellow arrows from the origin, H along x and V along y, and the mark of the origin's plane.
    const double axis_length = 70 * px;
    segment(0, 0, axis_length, 0, SketchYellow);
    arrow(axis_length, 0, 1, 0, SketchYellow);
    text(axis_length * 0.55, 6 * px, QStringLiteral("H"), SketchYellow);
    segment(0, 0, 0, axis_length, SketchYellow);
    arrow(0, axis_length, 0, 1, SketchYellow);
    text(-12 * px, axis_length * 0.55, QStringLiteral("V"), SketchYellow);
    const double half = 12 * px;
    segment(-half, -half, half, -half, SketchWhite);
    segment(half, -half, half, half, SketchWhite);
    segment(half, half, -half, half, SketchWhite);
    segment(-half, half, -half, -half, SketchWhite);

    // A mark at every point of the geometry: the ends of the lines, the centres, the corners.
    const double mark = 3 * px;
    for (const Point &point : points_) {
        if (point.axis || point.helper || point.id == origin_id_) {
            continue;
        }
        const int color = state_color(point.constrained, internal_.contains(point.id));
        segment(point.u - mark, point.v - mark, point.u + mark, point.v - mark, color);
        segment(point.u + mark, point.v - mark, point.u + mark, point.v + mark, color);
        segment(point.u + mark, point.v + mark, point.u - mark, point.v + mark, color);
        segment(point.u - mark, point.v + mark, point.u - mark, point.v - mark, color);
    }

    // The signs of the constraints, next to the middle of the line they hold.
    const Constraint *current_constraint = nullptr;
    const auto sign_at = [&](const QString &curve_id, const QString &sign) {
        const Curve *curve = curve_by_id(curve_id);
        if (curve == nullptr || curve->axis) {
            return;
        }
        double mu = 0, mv = 0, nu = 0, nv = 1;
        if (curve->kind == NgSketchCurve::Kind::Line) {
            mu = (curve->a[0] + curve->b[0]) / 2;
            mv = (curve->a[1] + curve->b[1]) / 2;
            const double length = std::hypot(curve->b[0] - curve->a[0], curve->b[1] - curve->a[1]);
            if (length > 1e-9) {
                nu = -(curve->b[1] - curve->a[1]) / length;
                nv = (curve->b[0] - curve->a[0]) / length;
            }
        } else {
            mu = curve->a[0];
            mv = curve->a[1] + curve->radius;
        }
        text(mu + nu * 9 * px, mv + nv * 9 * px, sign);
        if (current_constraint != nullptr) {
            dim_hits_.push_back({current_constraint->id, labels_.back().at[0], labels_.back().at[1], 0, true});
        }
    };
    // Where two curves meet (the end they share): a sign of a constraint between them stands there, not in the middle
    // of one of them where it would sit on the H or V of the line.
    const auto junction = [&](const QString &x, const QString &y, double &ju, double &jv) {
        const Curve *cx = curve_by_id(x);
        const Curve *cy = curve_by_id(y);
        if (cx == nullptr || cy == nullptr) {
            return false;
        }
        const auto ends_of = [](const Curve &c) {
            std::vector<QPointF> ends;
            if (c.kind == NgSketchCurve::Kind::Line) {
                ends = {QPointF(c.a[0], c.a[1]), QPointF(c.b[0], c.b[1])};
            } else if (c.kind == NgSketchCurve::Kind::Arc) {
                ends = {QPointF(c.a[0] + c.radius * std::cos(c.start_angle), c.a[1] + c.radius * std::sin(c.start_angle)),
                        QPointF(c.a[0] + c.radius * std::cos(c.end_angle), c.a[1] + c.radius * std::sin(c.end_angle))};
            } else if (c.kind == NgSketchCurve::Kind::Polyline && c.poly.size() >= 2) {
                ends = {QPointF(c.poly.front()[0], c.poly.front()[1]), QPointF(c.poly.back()[0], c.poly.back()[1])};
            }
            return ends;
        };
        for (const QPointF &p : ends_of(*cx)) {
            for (const QPointF &q : ends_of(*cy)) {
                if (std::hypot(p.x() - q.x(), p.y() - q.y()) < 1e-6) {
                    ju = p.x();
                    jv = p.y();
                    return true;
                }
            }
        }
        return false;
    };
    const auto sign_between = [&](const Constraint &constraint, const QString &sign) {
        double ju = 0, jv = 0;
        if (junction(constraint.a, constraint.b, ju, jv)) {
            text(ju + 9 * px, jv + 9 * px, sign);
            dim_hits_.push_back({constraint.id, labels_.back().at[0], labels_.back().at[1], 0, true});
            return true;
        }
        return false;
    };
    for (const Constraint &constraint : constraints_) {
        current_constraint = &constraint;
        if (constraint.type == QLatin1String("horizontal")) {
            sign_at(constraint.line, QStringLiteral("H"));
        } else if (constraint.type == QLatin1String("vertical")) {
            sign_at(constraint.line, QStringLiteral("V"));
        } else if (constraint.type == QLatin1String("parallel")) {
            sign_at(constraint.a, QStringLiteral("//"));
            sign_at(constraint.b, QStringLiteral("//"));
        } else if (constraint.type == QLatin1String("perpendicular")) {
            if (!sign_between(constraint, QStringLiteral("T"))) {
                sign_at(constraint.a, QStringLiteral("T"));
                sign_at(constraint.b, QStringLiteral("T"));
            }
        } else if (constraint.type == QLatin1String("equal")) {
            sign_at(constraint.a, QStringLiteral("="));
            sign_at(constraint.b, QStringLiteral("="));
        } else if (constraint.type == QLatin1String("tangent")) {
            if (!sign_between(constraint, QStringLiteral("t"))) {
                sign_at(constraint.a, QStringLiteral("t"));
            }
        } else if (constraint.type == QLatin1String("collinear")) {
            if (!sign_between(constraint, QStringLiteral("L"))) {
                sign_at(constraint.a, QStringLiteral("L"));
            }
        } else if (constraint.type == QLatin1String("midpoint")) {
            sign_at(constraint.curve, QStringLiteral("M"));
        } else if (constraint.type == QLatin1String("symmetric")) {
            // Both the source and the copy carry the mark (a point of each, or the curve itself).
            for (const QString &side : {constraint.a, constraint.b}) {
                if (const Point *held = point_by_id(side)) {
                    text(held->u + 9 * px, held->v + 9 * px, QStringLiteral("S"));
                    dim_hits_.push_back({constraint.id, labels_.back().at[0], labels_.back().at[1], 0, true});
                } else {
                    sign_at(side, QStringLiteral("S"));
                }
            }
        } else if (constraint.type == QLatin1String("coincident")) {
            // A point held on the origin, an axis or another element: a small C beside it, to pick and to delete.
            if (const Point *held = point_by_id(constraint.point)) {
                text(held->u + 9 * px, held->v - 12 * px, QStringLiteral("C"));
                dim_hits_.push_back({constraint.id, labels_.back().at[0], labels_.back().at[1], 0, true});
            }
        }
    }

    // A pattern: its count at the first original, to pick and to open again with a double click.
    for (const Pattern &pattern : patterns_) {
        Constraint holder;
        holder.id = pattern.id;
        current_constraint = &holder;
        sign_at(pattern.entities.value(0), QStringLiteral("%1x%2").arg(pattern.count[0]).arg(pattern.count[1]));
    }
    for (const OffsetRow &offset : offsets_) {
        Constraint holder;
        holder.id = offset.id;
        current_constraint = &holder;
        sign_at(offset.curves.value(0), QStringLiteral("O"));
    }
    current_constraint = nullptr;

    // The dimensions: an offset line with arrows and the value, for a length and for the distances between points.
    const Dim *current_dim = nullptr;
    const auto value_place = [&](const NgSketchLabel &label) {
        if (current_dim != nullptr) {
            // The label's anchor is its left end: the place to click is the middle of the text.
            dim_hits_.push_back({current_dim->id, label.at[0] + 3.0 * label.text.size() * px, label.at[1], current_dim->value, false, current_dim->is_signed});
        }
    };
    const auto dimension_line = [&](double pu, double pv, double qu, double qv, double ou, double ov, const QString &value) {
        if (current_dim != nullptr) {
            // Dragged by the person: the dimension line moves along its own normal.
            const auto it = dim_shift_.constFind(current_dim->id);
            const double offset_length = std::hypot(ou, ov);
            if (it != dim_shift_.constEnd() && offset_length > 1e-12) {
                const double along = (it->x() * ou + it->y() * ov) / offset_length;
                ou += ou / offset_length * along;
                ov += ov / offset_length * along;
            }
        }
        // From p to q, drawn `offset` (ou, ov) away, with extension lines back to the points.
        const double du = qu - pu;
        const double dv = qv - pv;
        const double length = std::hypot(du, dv);
        if (length < 1e-9) {
            return;
        }
        segment(pu, pv, pu + ou, pv + ov, SketchGreen);
        segment(qu, qv, qu + ou, qv + ov, SketchGreen);
        segment(pu + ou, pv + ov, qu + ou, qv + ov, SketchGreen);
        arrow(pu + ou, pv + ov, -du / length, -dv / length, SketchGreen);
        arrow(qu + ou, qv + ov, du / length, dv / length, SketchGreen);
        // The text starts at its place: beside a steep dimension line (not on it), so that its first sign (a bracket) shows.
        const double beside = std::abs(dv) > std::abs(du) ? 5 * px : 0.0;
        text((pu + qu) / 2 + ou + beside, (pv + qv) / 2 + ov + 3 * px, value);
        value_place(labels_.back());
    };
    const auto number = [&current_dim](double value) {
        QString text = QString::number(value, 'f', 3);
        if (current_dim != nullptr && !current_dim->name.isEmpty()) {
            // A named dimension shows its name, unless it still has the one the kernel gave (d1, d2 ...).
            static const QRegularExpression automatic(QStringLiteral("^d\\d+$"));
            if (!automatic.match(current_dim->name).hasMatch() || current_dim->follower) {
                text = current_dim->name + QStringLiteral(" = ") + text;
            }
        }
        // A dimension that follows another's parameter (or only shows a size) is in brackets: the one without them holds it.
        return current_dim != nullptr && (current_dim->driven || current_dim->follower) ? QStringLiteral("(") + text + QStringLiteral(")") : text;
    };
    std::vector<Dim> all_dims = dims_;
    if (!dim_lines_.isEmpty()) {
        const PendingDim pending = pending_for(dim_mouse_[0], dim_mouse_[1]);   // the dimension in the making follows the pointer
        if (pending.ok) {
            all_dims.push_back(pending.dim);
            dim_shift_.insert(pending.dim.id, pending.shift);
            dim_angle_.insert(pending.dim.id, pending.direction);
        }
    }
    // The dimensions of an angular symmetry are not drawn: the symmetry sign on its two lines stands for them.
    QSet<QString> hidden_dims;
    for (const Symmetry &symmetry : symmetries_) {
        bool whole = symmetry.dims.size() == 2;
        for (const QString &id : symmetry.dims) {
            bool found = false;
            for (const Dim &dim : dims_) {
                found = found || dim.id == id;
            }
            whole = whole && found;
        }
        if (!whole) {
            continue;
        }
        for (const QString &id : symmetry.dims) {
            hidden_dims.insert(id);
        }
        for (const QString &side : {symmetry.a, symmetry.b}) {
            const std::size_t before = labels_.size();
            sign_at(side, QStringLiteral("S"));
            if (labels_.size() > before) {
                // Clicking the sign picks the symmetry (its first dimension: Delete removes both).
                dim_hits_.push_back({symmetry.dims.first(), labels_.back().at[0], labels_.back().at[1], 0, true});
            }
        }
    }
    for (const Dim &dim : all_dims) {
        if (hidden_dims.contains(dim.id)) {
            continue;
        }
        current_dim = &dim;
        if (dim.type == QLatin1String("length")) {
            if (const Curve *curve = curve_by_id(dim.line); curve != nullptr) {
                const double length = std::hypot(curve->b[0] - curve->a[0], curve->b[1] - curve->a[1]);
                if (length > 1e-9) {
                    const double nu = -(curve->b[1] - curve->a[1]) / length;
                    const double nv = (curve->b[0] - curve->a[0]) / length;
                    dimension_line(curve->a[0], curve->a[1], curve->b[0], curve->b[1], nu * 16 * px, nv * 16 * px, number(dim.value));
                }
            }
        } else if (dim.type == QLatin1String("diameter") || dim.type == QLatin1String("radius")) {
            if (const Curve *curve = curve_by_id(dim.curve); curve != nullptr) {
                const bool diameter = dim.type == QLatin1String("diameter");
                const QString prefix = diameter ? QStringLiteral("D ") : QStringLiteral("R ");
                const QPointF shift = dim_shift_.value(dim.id);
                double du = 1.0, dv = 0.0, lu = 0.0, lv = 0.0;
                round_dimension_default(curve->a[0], curve->a[1], curve->radius, curve->arc, curve->start_angle, curve->end_angle, px, du, dv, lu, lv);
                lu += shift.x();
                lv += shift.y();
                // The dimension line runs from the centre (marked) through the value to the curve, its arrow on the curve: a radius from the
                // centre, a diameter across it, in the direction the value was put in.
                double toward_u = lu - curve->a[0], toward_v = lv - curve->a[1];
                const double toward = std::hypot(toward_u, toward_v);
                if (toward > 1e-9) {
                    du = toward_u / toward;
                    dv = toward_v / toward;
                }
                if (curve->arc && toward > 1e-9) {
                    // The arrow stays on the arc: a value dragged past an end stops in line with that end.
                    constexpr double turn = 2.0 * 3.14159265358979323846;
                    double sweep = std::fmod(curve->end_angle - curve->start_angle, turn);
                    if (sweep <= 0) {
                        sweep += turn;
                    }
                    double along = std::fmod(std::atan2(dv, du) - curve->start_angle, turn);
                    if (along < 0) {
                        along += turn;
                    }
                    if (along > sweep) {
                        along = along - sweep < turn - along ? sweep : 0.0;
                        du = std::cos(curve->start_angle + along);
                        dv = std::sin(curve->start_angle + along);
                        lu = curve->a[0] + du * toward;
                        lv = curve->a[1] + dv * toward;
                    }
                }
                const double cross = 4 * px;
                segment(curve->a[0] - cross, curve->a[1], curve->a[0] + cross, curve->a[1], SketchGreen);   // the centre
                segment(curve->a[0], curve->a[1] - cross, curve->a[0], curve->a[1] + cross, SketchGreen);
                const double tip_u = curve->a[0] + du * curve->radius, tip_v = curve->a[1] + dv * curve->radius;
                if (diameter) {
                    segment(curve->a[0] - du * curve->radius, curve->a[1] - dv * curve->radius, tip_u, tip_v, SketchGreen);
                    arrow(tip_u, tip_v, du, dv, SketchGreen);
                    arrow(curve->a[0] - du * curve->radius, curve->a[1] - dv * curve->radius, -du, -dv, SketchGreen);
                } else {
                    segment(curve->a[0], curve->a[1], tip_u, tip_v, SketchGreen);
                    arrow(tip_u, tip_v, du, dv, SketchGreen);
                }
                if (toward > curve->radius + 1e-9) {
                    segment(tip_u, tip_v, lu, lv, SketchGreen);   // the value pulled out of the curve: a leader to it
                }
                text(lu, lv + 3 * px, prefix + number(dim.value));
                value_place(labels_.back());
            }
        } else if (dim.type == QLatin1String("line_distance")) {
            const Curve *la = curve_by_id(dim.a);
            const Curve *lb = curve_by_id(dim.b);
            if (la != nullptr && lb != nullptr && la->kind == NgSketchCurve::Kind::Line && lb->kind == NgSketchCurve::Kind::Line) {
                const double ax = la->b[0] - la->a[0], ay = la->b[1] - la->a[1];
                const double bx = lb->b[0] - lb->a[0], by = lb->b[1] - lb->a[1];
                const double length_a = std::hypot(ax, ay);
                const double length_b = std::hypot(bx, by);
                if (length_a > 1e-9 && length_b > 1e-9) {
                    const double mid_u = (la->a[0] + la->b[0]) / 2;
                    const double mid_v = (la->a[1] + la->b[1]) / 2;
                    const double along = ((mid_u - lb->a[0]) * bx + (mid_v - lb->a[1]) * by) / (length_b * length_b);
                    dimension_line(mid_u, mid_v, lb->a[0] + bx * along, lb->a[1] + by * along,
                                   ax / length_a * 18 * px, ay / length_a * 18 * px, number(dim.value));
                }
            }
        } else if (dim.type == QLatin1String("angle")) {
            const Curve *la = curve_by_id(dim.a);
            const Curve *lb = curve_by_id(dim.b);
            if (la != nullptr && lb != nullptr && la->kind == NgSketchCurve::Kind::Line && lb->kind == NgSketchCurve::Kind::Line) {
                double ax = la->b[0] - la->a[0], ay = la->b[1] - la->a[1];
                double bx = lb->b[0] - lb->a[0], by = lb->b[1] - lb->a[1];
                const double length_a = std::hypot(ax, ay);
                const double length_b = std::hypot(bx, by);
                const double cross = length_a > 1e-9 && length_b > 1e-9 ? (ax * by - ay * bx) / (length_a * length_b) : 0.0;
                if (std::abs(cross) > 1e-6) {
                    ax /= length_a; ay /= length_a; bx /= length_b; by /= length_b;
                    const double t = ((lb->a[0] - la->a[0]) * by - (lb->a[1] - la->a[1]) * bx) / (ax * by - ay * bx);
                    const double cu = la->a[0] + ax * t;
                    const double cv = la->a[1] + ay * t;
                    double sa = dim.reverse_a ? -1.0 : 1.0;
                    double sb = dim.reverse_b ? -1.0 : 1.0;
                    if (!dim.has_sides) {
                        // An old sketch without sides: the sector whose angle is the measured one.
                        const double plain = std::acos(std::clamp(ax * bx + ay * by, -1.0, 1.0));
                        sb = std::abs(plain - dim.value) <= std::abs(3.14159265358979323846 - plain - dim.value) ? 1.0 : -1.0;
                    }
                    const double ea_u = sa * ax, ea_v = sa * ay, eb_u = sb * bx, eb_v = sb * by;
                    double biu = ea_u + eb_u, biv = ea_v + eb_v;
                    const double bil = std::hypot(biu, biv);
                    if (bil < 1e-9) {
                        biu = -ea_v;
                        biv = ea_u;
                    } else {
                        biu /= bil;
                        biv /= bil;
                    }
                    const QPointF shift = dim_shift_.value(dim.id);
                    const double radius = std::max(10 * px, 30 * px + shift.x() * biu + shift.y() * biv);
                    const double start = std::atan2(ea_v, ea_u);
                    double sweep = std::atan2(eb_v, eb_u) - start;
                    while (sweep > 3.14159265358979323846) {
                        sweep -= 2.0 * 3.14159265358979323846;
                    }
                    while (sweep < -3.14159265358979323846) {
                        sweep += 2.0 * 3.14159265358979323846;
                    }
                    const int steps = 24;
                    for (int i = 0; i < steps; ++i) {
                        const double a0 = start + sweep * i / steps;
                        const double a1 = start + sweep * (i + 1) / steps;
                        segment(cu + radius * std::cos(a0), cv + radius * std::sin(a0), cu + radius * std::cos(a1), cv + radius * std::sin(a1), SketchGreen);
                    }
                    const double direction = sweep < 0 ? -1.0 : 1.0;
                    const double end = start + sweep;
                    arrow(cu + radius * std::cos(end), cv + radius * std::sin(end), -std::sin(end) * direction, std::cos(end) * direction, SketchGreen);
                    arrow(cu + radius * std::cos(start), cv + radius * std::sin(start), std::sin(start) * direction, -std::cos(start) * direction, SketchGreen);
                    segment(cu, cv, cu + ea_u * (radius + 6 * px), cv + ea_v * (radius + 6 * px), SketchGreen);
                    segment(cu, cv, cu + eb_u * (radius + 6 * px), cv + eb_v * (radius + 6 * px), SketchGreen);
                    const bool in_brackets = dim.driven || dim.follower;   // a reference, or a dimension that follows another's value
                    text(cu + biu * (radius + 12 * px), cv + biv * (radius + 12 * px),
                         (in_brackets ? QStringLiteral("(") : QString())
                             + QString::number(dim.value * 180.0 / 3.14159265358979323846, 'f', 2) + QStringLiteral("\u00b0")
                             + (in_brackets ? QStringLiteral(")") : QString()));
                    value_place(labels_.back());
                }
            }
        } else if (dim.type == QLatin1String("concentric_distance") || dim.type == QLatin1String("tangent_circle_distance")) {
            // The gap of two circles or arcs: along their centre line (concentric ones: the way they were dimensioned), from side to side.
            const Curve *ca = curve_by_id(dim.a);
            const Curve *cb = curve_by_id(dim.b);
            if (ca != nullptr && cb != nullptr) {
                const double du = cb->a[0] - ca->a[0], dv = cb->a[1] - ca->a[1];
                const double d = std::hypot(du, dv);
                double ex, ey, pu, pv, qu, qv;
                if (d < 1e-6) {
                    const double angle = dim_angle_.value(dim.id, 0.7853981633974483);
                    ex = std::cos(angle);
                    ey = std::sin(angle);
                    pu = ca->a[0] + ex * ca->radius;
                    pv = ca->a[1] + ey * ca->radius;
                    qu = ca->a[0] + ex * cb->radius;
                    qv = ca->a[1] + ey * cb->radius;
                } else if (d < std::abs(ca->radius - cb->radius)) {
                    // One inside the other: from the larger one's side to the smaller one's, the way the smaller lies.
                    const bool a_large = ca->radius > cb->radius;
                    const Curve *large = a_large ? ca : cb;
                    const Curve *small = a_large ? cb : ca;
                    ex = (small->a[0] - large->a[0]) / d;
                    ey = (small->a[1] - large->a[1]) / d;
                    pu = large->a[0] + ex * large->radius;
                    pv = large->a[1] + ey * large->radius;
                    qu = small->a[0] + ex * small->radius;
                    qv = small->a[1] + ey * small->radius;
                } else {
                    ex = du / d;
                    ey = dv / d;
                    pu = ca->a[0] + ex * ca->radius;
                    pv = ca->a[1] + ey * ca->radius;
                    qu = cb->a[0] - ex * cb->radius;
                    qv = cb->a[1] - ey * cb->radius;
                }
                dimension_line(pu, pv, qu, qv, -ey * 16 * px, ex * 16 * px, number(dim.value));
            }
        } else if (dim.type == QLatin1String("point_line_distance")) {
            // From a point to the axis (or line) it is measured from: the dimension runs across, from the foot.
            const Point *point = point_by_id(dim.point);
            const Curve *line = curve_by_id(dim.line);
            if (point != nullptr && line != nullptr && line->kind == NgSketchCurve::Kind::Line) {
                const double dx = line->b[0] - line->a[0];
                const double dy = line->b[1] - line->a[1];
                const double length_sq = dx * dx + dy * dy;
                if (length_sq > 1e-18) {
                    const double t = ((point->u - line->a[0]) * dx + (point->v - line->a[1]) * dy) / length_sq;
                    const double length = std::sqrt(length_sq);
                    dimension_line(line->a[0] + t * dx, line->a[1] + t * dy, point->u, point->v,
                                   -dx / length * 18 * px, -dy / length * 18 * px, number(dim.value));
                }
            }
        } else if (dim.type == QLatin1String("horizontal_distance") || dim.type == QLatin1String("vertical_distance")
                   || dim.type == QLatin1String("distance")) {
            const Point *a = point_by_id(dim.a);
            const Point *b = point_by_id(dim.b);
            if (a != nullptr && b != nullptr) {
                if (dim.type == QLatin1String("horizontal_distance")) {
                    dimension_line(a->u, b->v, b->u, b->v, 0, -18 * px, number(dim.value));
                } else if (dim.type == QLatin1String("vertical_distance")) {
                    dimension_line(b->u, a->v, b->u, b->v, -18 * px, 0, number(dim.value));
                } else {
                    const double du = b->u - a->u;
                    const double dv = b->v - a->v;
                    const double length = std::hypot(du, dv);
                    if (length > 1e-9) {
                        dimension_line(a->u, a->v, b->u, b->v, -dv / length * 16 * px, du / length * 16 * px, number(dim.value));
                    }
                }
            }
        }
    }

    // The free ends of a sketch a Pad found open: a red ring round each, over the rest, gone when the ends are joined.
    if (open_marked_.contains(uid_)) {
        for (const QPointF &end : pad_open_ends(read_sketch())) {
            for (const double radius : {7.0, 8.0, 9.0}) {   // three rings make one thick one
                NgSketchCurve ring;
                ring.kind = NgSketchCurve::Kind::Circle;
                ring.a[0] = end.x();
                ring.a[1] = end.y();
                ring.radius = radius * px;
                ring.color = SketchRed;
                decor_.push_back(ring);
            }
        }
    }
}

QString NgSketcher::ensure_origin() {
    if (!origin_id_.isEmpty()) {
        return origin_id_;
    }
    QJsonObject made;
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.axis")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("axis"), QStringLiteral("origin")}}), &made)) {
        return QString();
    }
    reload();
    return origin_id_;
}

QString NgSketcher::ensure_axis(bool horizontal) {
    const QString &known = horizontal ? axis_x_id_ : axis_y_id_;
    if (!known.isEmpty()) {
        return known;
    }
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.axis")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("axis"), horizontal ? QStringLiteral("x") : QStringLiteral("y")}}))) {
        return QString();
    }
    reload();
    return horizontal ? axis_x_id_ : axis_y_id_;
}

QString NgSketcher::anchor_near(double u, double v) {
    // The origin first, then an axis: what the sketch is anchored to.
    const double near = reach();
    if (std::hypot(u, v) <= near) {
        return ensure_origin();
    }
    if (std::abs(v) <= near && u > 0 && u <= 70 * surface_.sketch_scale()) {
        return QStringLiteral("axis:x");
    }
    if (std::abs(u) <= near && v > 0 && v <= 70 * surface_.sketch_scale()) {
        return QStringLiteral("axis:y");
    }
    return QString();
}

QStringList NgSketcher::regions() {
    QStringList keys;
    if (uid_.isEmpty()) {
        return keys;
    }
    for (const QJsonValue &value : read_sketch().value(QStringLiteral("regions")).toArray()) {
        keys.append(value.isString() ? value.toString() : value.toObject().value(QStringLiteral("key")).toString());
    }
    keys.removeAll(QString());
    return keys;
}

double NgSketcher::reach() const {
    return kSnapPixels * surface_.sketch_scale();
}

const NgSketcher::Point *NgSketcher::point_near(double u, double v) const {
    const Point *best = nullptr;
    double best_distance = reach();
    for (const Point &point : points_) {
        if (point.axis || (point.helper && !external_ok())) {
            continue;
        }
        const double distance = std::hypot(point.u - u, point.v - v);
        if (distance <= best_distance) {
            best_distance = distance;
            best = &point;
        }
    }
    return best;
}

const NgSketcher::Curve *NgSketcher::curve_near(double u, double v) const {
    const Curve *best = nullptr;
    double best_distance = reach();
    for (const Curve &curve : curves_) {
        if (curve.axis || (curve.helper && !external_ok())) {
            continue;
        }
        double distance = 1e300;
        if (curve.kind == NgSketchCurve::Kind::Polyline) {
            for (std::size_t i = 0; i + 1 < curve.poly.size(); ++i) {
                const double ax = curve.poly[i][0], ay = curve.poly[i][1];
                const double dx = curve.poly[i + 1][0] - ax, dy = curve.poly[i + 1][1] - ay;
                const double length2 = dx * dx + dy * dy;
                const double t = length2 > 0 ? std::clamp(((u - ax) * dx + (v - ay) * dy) / length2, 0.0, 1.0) : 0.0;
                distance = std::min(distance, std::hypot(u - (ax + t * dx), v - (ay + t * dy)));
            }
        } else if (curve.kind == NgSketchCurve::Kind::Line) {
            const double dx = curve.b[0] - curve.a[0];
            const double dy = curve.b[1] - curve.a[1];
            const double length2 = dx * dx + dy * dy;
            double t = length2 > 0 ? ((u - curve.a[0]) * dx + (v - curve.a[1]) * dy) / length2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            distance = std::hypot(u - (curve.a[0] + t * dx), v - (curve.a[1] + t * dy));
        } else {
            const double ring = std::abs(std::hypot(u - curve.a[0], v - curve.a[1]) - curve.radius);
            if (curve.kind == NgSketchCurve::Kind::Circle
                || within_run(curve.start_angle, curve.end_angle, angle_of(curve.a[0], curve.a[1], u, v))) {
                distance = ring;
            }
        }
        if (distance <= best_distance) {
            best_distance = distance;
            best = &curve;
        }
    }
    return best;
}

void NgSketcher::auto_constrain(const QString &line_id, double u1, double v1, double u2, double v2) {
    // Classic CAD draws a line near horizontal or vertical as one (its auto constraint).
    if (!options_.auto_horizontal_vertical) {
        return;
    }
    const double tolerance = options_.axis_tolerance();
    const double du = std::abs(u2 - u1);
    const double dv = std::abs(v2 - v1);
    QString type;
    if (dv <= du * tolerance) {
        type = QStringLiteral("horizontal");
    } else if (du <= dv * tolerance) {
        type = QStringLiteral("vertical");
    }
    if (type.isEmpty() || line_id.isEmpty()) {
        return;
    }
    try {
        document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                                {QStringLiteral("sketch"), uid_},
                                {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), type},
                                                                           {QStringLiteral("line"), line_id}}}})
                                 .toStdString());
    } catch (const KernelError &) {
        // A constraint the sketch cannot take (it would conflict) is left out: the line stays as drawn.
    }
}

void NgSketcher::dimension(const Curve &curve) {
    // The dimension of the curve the person clicked: a line's length, a circle's diameter, an arc's radius.
    QJsonObject dimension;
    QString title;
    double value = 0;
    if (curve.kind == NgSketchCurve::Kind::Line) {
        dimension = QJsonObject{{QStringLiteral("type"), QStringLiteral("length")}, {QStringLiteral("line"), curve.id}};
        title = QCoreApplication::translate("cadcat", "Length (mm)");
        value = std::hypot(curve.b[0] - curve.a[0], curve.b[1] - curve.a[1]);
    } else if (curve.kind == NgSketchCurve::Kind::Circle) {
        dimension = QJsonObject{{QStringLiteral("type"), QStringLiteral("diameter")}, {QStringLiteral("curve"), curve.id}};
        title = QCoreApplication::translate("cadcat", "Diameter (mm)");
        value = 2.0 * curve.radius;
    } else {
        dimension = QJsonObject{{QStringLiteral("type"), QStringLiteral("radius")}, {QStringLiteral("curve"), curve.id}};
        title = QCoreApplication::translate("cadcat", "Radius (mm)");
        value = curve.radius;
    }
    if (!ask_value(title, value)) {
        return;
    }
    if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")},
                  {QStringLiteral("sketch"), uid_},
                  {QStringLiteral("dimension"), dimension},
                  {QStringLiteral("value"), value}}))) {
        reload();
        emit changed();
    }
}

void NgSketcher::collect_plane_edges() {
    plane_edges_.clear();
    plane_vertices_.clear();
    plane_edges_ready_ = true;
    try {
        const QJsonDocument bodies_answer = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(R"({"query":"bodies"})")));
        const QJsonArray bodies = bodies_answer.isArray() ? bodies_answer.array() : bodies_answer.object().value(QStringLiteral("bodies")).toArray();
        const auto in_plane = [this](const QJsonArray &p, double &pu, double &pv) {
            if (p.size() != 3) {
                return false;
            }
            double h = 0.0;
            pu = pv = 0.0;
            for (int k = 0; k < 3; ++k) {
                const double d = p.at(k).toDouble() - frame_.origin[k];
                pu += d * frame_.x_axis[k];
                pv += d * frame_.y_axis[k];
                h += d * frame_.normal[k];
            }
            return std::abs(h) < 1e-6;
        };
        for (const QJsonValue &body_value : bodies) {
            const QString body = body_value.toObject().value(QStringLiteral("uid")).toString();
            if (body.isEmpty()) {
                continue;
            }
            const QJsonArray edges = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(
                json({{QStringLiteral("query"), QStringLiteral("edges")}, {QStringLiteral("body"), body}, {QStringLiteral("geometry"), true}}).toStdString()))).array();
            // The corners: the ends of the edges, where three faces meet (the faces of the edges that end there).
            struct Corner {
                double at[3];
                QStringList faces;
            };
            std::vector<Corner> corners;
            const auto corner_of = [&corners](const QJsonArray &end, const QStringList &faces) {
                if (end.size() != 3) {
                    return;
                }
                for (Corner &known : corners) {
                    if (std::abs(known.at[0] - end.at(0).toDouble()) + std::abs(known.at[1] - end.at(1).toDouble()) + std::abs(known.at[2] - end.at(2).toDouble()) < 1e-5) {
                        for (const QString &face : faces) {
                            if (!known.faces.contains(face)) {
                                known.faces << face;
                            }
                        }
                        return;
                    }
                }
                corners.push_back({{end.at(0).toDouble(), end.at(1).toDouble(), end.at(2).toDouble()}, faces});
            };
            for (const QJsonValue &value : edges) {
                const QJsonObject one = value.toObject();
                const QStringList faces = faces_of_edge_name(one.value(QStringLiteral("name")).toString());
                corner_of(one.value(QStringLiteral("start")).toArray(), faces);
                corner_of(one.value(QStringLiteral("end")).toArray(), faces);
            }
            for (Corner &corner : corners) {
                if (corner.faces.size() != 3) {
                    continue;
                }
                const QJsonArray at{corner.at[0], corner.at[1], corner.at[2]};
                BodyVertex vertex;
                if (in_plane(at, vertex.u, vertex.v)) {
                    corner.faces.sort();
                    vertex.body = body;
                    vertex.name = QStringLiteral("V{") + corner.faces.join(QLatin1Char('|')) + QLatin1Char('}');
                    plane_vertices_.push_back(vertex);
                }
            }
            for (const QJsonValue &value : edges) {
                const QJsonObject one = value.toObject();
                BodyEdge edge;
                edge.body = body;
                edge.name = one.value(QStringLiteral("name")).toString();
                const QString curve = one.value(QStringLiteral("curve")).toString();
                if (curve == QLatin1String("circle")) {
                    // A circle or an arc in the sketch plane (the edge of a hole or a boss; a round edge is often two halves).
                    const QJsonArray centre = one.value(QStringLiteral("center")).toArray();
                    const QJsonArray at_start = one.value(QStringLiteral("start")).toArray();
                    const QJsonArray at_end = one.value(QStringLiteral("end")).toArray();
                    double su = 0, sv = 0, eu = 0, ev = 0;
                    if (centre.size() == 3 && in_plane(centre, edge.a[0], edge.a[1]) && in_plane(at_start, su, sv) && in_plane(at_end, eu, ev)) {
                        edge.circle = true;
                        edge.radius = one.value(QStringLiteral("radius")).toDouble();
                        const bool whole = std::hypot(su - eu, sv - ev) < 1e-6;
                        if (!whole) {
                            edge.arc = true;
                            double from = std::atan2(sv - edge.a[1], su - edge.a[0]);
                            double to = std::atan2(ev - edge.a[1], eu - edge.a[0]);
                            const double two_pi = 6.283185307179586;
                            auto ccw = [&](double x, double y) {
                                double sweep = y - x;
                                while (sweep <= 0) {
                                    sweep += two_pi;
                                }
                                return sweep;
                            };
                            // Which way round the edge runs: the way whose middle lies inside the edge's box.
                            const QJsonObject box = one.value(QStringLiteral("bbox")).toObject();
                            const QJsonArray low = box.value(QStringLiteral("min")).toArray(), high = box.value(QStringLiteral("max")).toArray();
                            const auto inside = [&](double angle) {
                                if (low.size() != 3 || high.size() != 3) {
                                    return true;
                                }
                                const double pu = edge.a[0] + edge.radius * std::cos(angle), pv = edge.a[1] + edge.radius * std::sin(angle);
                                for (int k = 0; k < 3; ++k) {
                                    const double w = frame_.origin[k] + pu * frame_.x_axis[k] + pv * frame_.y_axis[k];
                                    if (w < low.at(k).toDouble() - 1e-6 || w > high.at(k).toDouble() + 1e-6) {
                                        return false;
                                    }
                                }
                                return true;
                            };
                            if (!inside(from + ccw(from, to) / 2)) {
                                std::swap(from, to);
                            }
                            edge.start_angle = from;
                            edge.end_angle = from + ccw(from, to);
                        }
                        plane_edges_.push_back(edge);
                    }
                } else if (curve == QLatin1String("line") && in_plane(one.value(QStringLiteral("start")).toArray(), edge.a[0], edge.a[1])
                           && in_plane(one.value(QStringLiteral("end")).toArray(), edge.b[0], edge.b[1])
                           && std::hypot(edge.b[0] - edge.a[0], edge.b[1] - edge.a[1]) > 1e-6) {
                    plane_edges_.push_back(edge);
                }
            }
        }
        // The wireframe of the part as the sketch sees it: points, the lines where planes cut the sketch's plane, axes and curves
        // projected along its normal (no body: a click projects the element by its feature).
        const auto flat = [this](const double *p, double &pu, double &pv) {
            pu = pv = 0.0;
            for (int k = 0; k < 3; ++k) {
                pu += (p[k] - frame_.origin[k]) * frame_.x_axis[k];
                pv += (p[k] - frame_.origin[k]) * frame_.y_axis[k];
            }
        };
        const auto flat_direction = [this](const double *d, double &du, double &dv) {
            du = dv = 0.0;
            for (int k = 0; k < 3; ++k) {
                du += d[k] * frame_.x_axis[k];
                dv += d[k] * frame_.y_axis[k];
            }
        };
        const auto add_line = [this](const QString &uid, double au, double av, double bu, double bv) {
            BodyEdge edge;
            edge.name = uid;
            edge.a[0] = au;
            edge.a[1] = av;
            edge.b[0] = bu;
            edge.b[1] = bv;
            if (std::hypot(bu - au, bv - av) > 1e-9) {
                plane_edges_.push_back(edge);
            }
        };
        constexpr double far = 1.0e5;
        // The three base planes of the part (the xy, yz and zx planes of the tree) act as any other plane.
        std::vector<NgViewer::ConstructionItem> items = surface_.construction_items();
        const struct {
            const char *uid;
            double x[3], y[3];
        } base_planes[] = {{"base:xy", {1, 0, 0}, {0, 1, 0}}, {"base:yz", {0, 1, 0}, {0, 0, 1}}, {"base:zx", {0, 0, 1}, {1, 0, 0}}};
        for (const auto &plane : base_planes) {
            NgViewer::ConstructionItem item;
            item.uid = QString::fromLatin1(plane.uid);
            item.kind = QStringLiteral("plane");
            for (int k = 0; k < 3; ++k) {
                item.a[k] = 0.0;
                item.b[k] = plane.x[k];
                item.c[k] = plane.y[k];
            }
            items.push_back(item);
        }
        for (const NgViewer::ConstructionItem &item : items) {
            if (item.uid.contains(QLatin1Char(':')) && !item.uid.startsWith(QLatin1String("base:"))) {
                continue;
            }
            if (item.kind == QLatin1String("point")) {
                BodyVertex vertex;
                vertex.name = item.uid;
                flat(item.a, vertex.u, vertex.v);
                plane_vertices_.push_back(vertex);
            } else if (item.kind == QLatin1String("axis")) {
                double pu, pv, du, dv;
                flat(item.a, pu, pv);
                flat_direction(item.b, du, dv);
                const double length = std::hypot(du, dv);
                if (length > 1e-9) {
                    add_line(item.uid, pu - du / length * far, pv - dv / length * far, pu + du / length * far, pv + dv / length * far);
                } else {
                    BodyVertex vertex;
                    vertex.name = item.uid;
                    vertex.u = pu;
                    vertex.v = pv;
                    plane_vertices_.push_back(vertex);
                }
            } else if (item.kind == QLatin1String("plane")) {
                const double *n = frame_.normal;
                const double bx = item.b[0], by = item.b[1], bz = item.b[2], cx = item.c[0], cy = item.c[1], cz = item.c[2];
                double pn[3] = {by * cz - bz * cy, bz * cx - bx * cz, bx * cy - by * cx};
                const double pl = std::sqrt(pn[0] * pn[0] + pn[1] * pn[1] + pn[2] * pn[2]);
                if (pl < 1e-12) {
                    continue;
                }
                for (double &c : pn) {
                    c /= pl;
                }
                double d[3] = {n[1] * pn[2] - n[2] * pn[1], n[2] * pn[0] - n[0] * pn[2], n[0] * pn[1] - n[1] * pn[0]};
                const double dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (dl < 1e-9) {
                    continue;   // parallel to the sketch's plane
                }
                for (double &c : d) {
                    c /= dl;
                }
                const double in_sketch[3] = {n[1] * d[2] - n[2] * d[1], n[2] * d[0] - n[0] * d[2], n[0] * d[1] - n[1] * d[0]};
                double over = 0.0, across = 0.0;
                for (int k = 0; k < 3; ++k) {
                    over += (frame_.origin[k] - item.a[k]) * pn[k];
                    across += in_sketch[k] * pn[k];
                }
                const double step = -over / across;
                double at[3];
                for (int k = 0; k < 3; ++k) {
                    at[k] = frame_.origin[k] + in_sketch[k] * step;
                }
                double pu, pv, du, dv;
                flat(at, pu, pv);
                flat_direction(d, du, dv);
                add_line(item.uid, pu - du * far, pv - dv * far, pu + du * far, pv + dv * far);
            } else if (item.kind == QLatin1String("curve")) {
                for (std::size_t i = 0; i + 1 < item.polyline.size(); ++i) {
                    if (std::find(item.breaks.begin(), item.breaks.end(), i + 1) != item.breaks.end()) {
                        continue;
                    }
                    double au, av, bu, bv;
                    flat(item.polyline[i].data(), au, av);
                    flat(item.polyline[i + 1].data(), bu, bv);
                    add_line(item.uid, au, av, bu, bv);
                }
            }
        }
    } catch (const KernelError &) {
    }
}

const NgSketcher::BodyEdge *NgSketcher::body_edge_near(double u, double v) {
    if (!plane_edges_ready_) {
        collect_plane_edges();
    }
    const BodyEdge *best = nullptr;
    double best_distance = reach();
    for (const BodyEdge &edge : plane_edges_) {
        double distance;
        if (edge.circle) {
            distance = std::abs(std::hypot(u - edge.a[0], v - edge.a[1]) - edge.radius);
            if (edge.arc) {
                double along = std::atan2(v - edge.a[1], u - edge.a[0]) - edge.start_angle;
                while (along < 0) {
                    along += 6.283185307179586;
                }
                while (along >= 6.283185307179586) {
                    along -= 6.283185307179586;
                }
                if (along > edge.end_angle - edge.start_angle) {
                    continue;   // the click is on the other half of the circle
                }
            }
        } else {
            const double dx = edge.b[0] - edge.a[0], dy = edge.b[1] - edge.a[1];
            const double t = std::clamp(((u - edge.a[0]) * dx + (v - edge.a[1]) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
            distance = std::hypot(u - (edge.a[0] + t * dx), v - (edge.a[1] + t * dy));
        }
        if (distance < best_distance) {
            best_distance = distance;
            best = &edge;
        }
    }
    return best;
}

// A dimension's value (or, with the Select tool, a constraint's sign) under the click is picked: Ctrl adds it or takes it out, Shift adds
// every one between the last picked and this (in the order they were made); a plain click picks it alone. Delete takes what is picked.
bool NgSketcher::pick_dimension(double u, double v, bool values_only) {
    const DimHit *best = nullptr;
    double best_distance = 1e300;
    for (const DimHit &hit : dim_hits_) {
        if (values_only && hit.sign) {
            continue;
        }
        const double distance = std::hypot(hit.u - u, hit.v - v);
        if (distance <= (hit.sign ? 12 : 20) * surface_.sketch_scale() && distance < best_distance) {
            best_distance = distance;
            best = &hit;
        }
    }
    if (best == nullptr) {
        return false;
    }
    const QString id = best->id;
    const Qt::KeyboardModifiers modifiers = QGuiApplication::keyboardModifiers();
    QStringList ids = selected_constraints_;
    if (modifiers & Qt::ControlModifier) {
        if (!ids.removeOne(id)) {
            ids.append(id);
        }
    } else if ((modifiers & Qt::ShiftModifier) && !ids.isEmpty()) {
        std::vector<QString> all;   // every constraint and dimension, in the order they were made (k1, k2 ...)
        for (const Constraint &constraint : constraints_) {
            all.push_back(constraint.id);
        }
        for (const Dim &dim : dims_) {
            all.push_back(dim.id);
        }
        const auto number = [](const QString &name) { return name.mid(1).toInt(); };
        std::sort(all.begin(), all.end(), [&number](const QString &x, const QString &y) { return number(x) < number(y); });
        int from = -1, to = -1;
        for (std::size_t i = 0; i < all.size(); ++i) {
            from = all[i] == ids.last() ? static_cast<int>(i) : from;
            to = all[i] == id ? static_cast<int>(i) : to;
        }
        if (from >= 0 && to >= 0) {
            for (int i = std::min(from, to); i <= std::max(from, to); ++i) {
                if (!ids.contains(all[static_cast<std::size_t>(i)])) {
                    ids.append(all[static_cast<std::size_t>(i)]);
                }
            }
        } else if (!ids.contains(id)) {
            ids.append(id);
        }
    } else {
        ids = QStringList{id};
    }
    select_items(ids);
    emit items_picked(ids);
    return true;
}

const NgSketcher::BodyVertex *NgSketcher::body_vertex_near(double u, double v) {
    if (!plane_edges_ready_) {
        collect_plane_edges();
    }
    const BodyVertex *best = nullptr;
    double best_distance = reach();
    for (const BodyVertex &vertex : plane_vertices_) {
        const double distance = std::hypot(u - vertex.u, v - vertex.v);
        if (distance <= best_distance) {
            best_distance = distance;
            best = &vertex;
        }
    }
    return best;
}

// A corner of a body in the sketch plane (where three faces meet) is projected as hidden helper geometry: a point to dimension from.
bool NgSketcher::project_vertex_near(double u, double v) {
    const BodyVertex *vertex = body_vertex_near(u, v);
    if (vertex == nullptr) {
        return false;
    }
    if (vertex->body.isEmpty()) {
        return project_wire(vertex->name, surface_.construction_kind(vertex->name), false, true);   // a wireframe point
    }
    const std::pair<QString, QString> source{vertex->body, vertex->name};
    return project_3d({source}, false, true);
}

bool NgSketcher::project_base_plane(const QString &name, double au, double av, double bu, double bv, bool helper) {
    Q_UNUSED(name);
    QJsonObject made;
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("mode"), QStringLiteral("two_point")},
                   {QStringLiteral("start"), QJsonArray{au, av}}, {QStringLiteral("end"), QJsonArray{bu, bv}},
                   {QStringLiteral("construction"), true}}), &made)) {
        return false;
    }
    const QJsonArray lines = made.value(QStringLiteral("made")).toArray();
    if (lines.isEmpty()) {
        return false;
    }
    QJsonArray fixed;
    for (const QJsonValue &line : lines) {
        fixed.append(line);
        if (helper) {
            helpers_.insert(line.toString());
        }
    }
    for (const char *end : {"start", "end"}) {
        const QString id = made.value(QStringLiteral("inputs")).toObject().value(QString::fromLatin1(end)).toString();
        if (!id.isEmpty()) {
            fixed.append(id);
            if (helper) {
                helpers_.insert(id);
            }
        }
    }
    run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_fixed")}, {QStringLiteral("sketch"), uid_},
              {QStringLiteral("entities"), fixed}, {QStringLiteral("fixed"), true}}));
    if (helper) {
        save_helpers();
    }
    reload();
    emit changed();
    return true;
}

bool NgSketcher::project_datum_plane(const QString &key) {
    if (!plane_edges_ready_) {
        collect_plane_edges();
    }
    const QString name = key == QLatin1String("xz") ? QStringLiteral("base:zx") : QStringLiteral("base:") + key;
    for (const BodyEdge &edge : plane_edges_) {
        if (edge.body.isEmpty() && edge.name == name) {
            return project_base_plane(name, edge.a[0], edge.a[1], edge.b[0], edge.b[1], false);
        }
    }
    emit status(QCoreApplication::translate("cadcat", "The plane is parallel to the sketch's plane: it cuts it nowhere"));
    return false;
}

bool NgSketcher::project_edge_near(double u, double v) {
    const BodyEdge *edge = body_edge_near(u, v);
    if (edge == nullptr) {
        return false;
    }
    if (edge->body.isEmpty() && edge->name.startsWith(QLatin1String("base:"))) {
        return project_base_plane(edge->name, edge->a[0], edge->a[1], edge->b[0], edge->b[1]);
    }
    if (edge->body.isEmpty()) {
        return project_wire(edge->name, surface_.construction_kind(edge->name), false, true);   // a wireframe element
    }
    const std::pair<QString, QString> source{edge->body, edge->name};
    return project_3d({source}, false, true);
}

void NgSketcher::on_click(double u, double v) {
    if (!active_) {
        return;
    }
    if (tool_ == Tool::Dimension && dim_lines_.isEmpty() && dim_first_.isEmpty() && !dim_symmetry_ && curve_near(u, v) == nullptr
        && point_near(u, v) == nullptr && pick_dimension(u, v, true)) {
        return;   // a placed dimension was clicked: it is picked (Delete takes it), not a new one started
    }
    if (external_ok() && !dim_symmetry_ && curve_near(u, v) == nullptr && point_near(u, v) == nullptr && anchor_near(u, v).isEmpty()
        && body_vertex_near(u, v) != nullptr && project_vertex_near(u, v)) {
        emit status(QCoreApplication::translate("cadcat", "The corner of the body was projected into the sketch as a point"));
    } else if (external_ok() && !dim_symmetry_ && curve_near(u, v) == nullptr && point_near(u, v) == nullptr && anchor_near(u, v).isEmpty()
        && project_edge_near(u, v)) {
        // A click on an edge of the body that lies in the sketch plane projects it first (its wall, or the section of a slanted wall); the dimension goes on it.
        emit status(QCoreApplication::translate("cadcat", "The edge of the body was projected into the sketch"));
    }
    if (tool_ == Tool::Erase) {
        if (const Curve *curve = curve_near(u, v)) {
            if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")},
                          {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("items"), QJsonArray{curve->id}}}))) {
                reload();
                emit changed();
            }
        } else {
            erase_text(u, v);
        }
        return;
    }
    if (tool_ == Tool::Dimension) {
        if (dim_lines_.size() != 2) {
            dim_symmetry_ = false;
        }
        if (dim_symmetry_) {
            // The two lines of the angle become symmetric about the line clicked now (the classic Allow symmetry line): the
            // lines move to where symmetry puts them.
            const Curve *axis = curve_near(u, v);
            if (axis == nullptr || axis->kind != NgSketchCurve::Kind::Line || dim_lines_.contains(axis->id)) {
                return;   // only a third line can be the line of symmetry
            }
            const QString axis_id = axis->id;
            const QString a = dim_lines_[0];
            const QString b = dim_lines_[1];
            dim_lines_.clear();
            dim_symmetry_ = false;
            dim_shift_.remove(QStringLiteral("pending"));
            // Angular symmetry: the line clicked is the bisector of the two lines, that is the angle from the first line to
            // it equals the angle from it to the second. Two angle dimensions give that; the second takes the first's
            // value, so one number (the half angle) drives both and the lines turn about their crossings with it.
            const Curve *ca = curve_by_id(a);
            const Curve *cb = curve_by_id(b);
            const Curve *cs = curve_by_id(axis_id);
            bool held = false;
            if (ca != nullptr && cb != nullptr && cs != nullptr) {
                const auto direction = [](const Curve *c, double &x, double &y) {
                    x = c->b[0] - c->a[0];
                    y = c->b[1] - c->a[1];
                    const double length = std::hypot(x, y);
                    x /= length;
                    y /= length;
                };
                double ax = 0, ay = 0, bx = 0, by = 0, sx = 0, sy = 0;
                direction(ca, ax, ay);
                direction(cb, bx, by);
                direction(cs, sx, sy);
                // Two lines have two bisectors (a right angle apart): the one nearer to the line clicked is meant. Both lines are
                // taken as rays toward that bisector (Ap, Bp); the ray that lies clockwise of it starts the first angle, the other
                // ends the second, so the half angle is between 0 and 90 degrees whatever way the lines were drawn.
                const auto unit = [](double x, double y, double &ox, double &oy) {
                    const double length = std::hypot(x, y);
                    ox = length > 1e-9 ? x / length : 0.0;
                    oy = length > 1e-9 ? y / length : 0.0;
                    return length > 1e-9;
                };
                double c1x = 0, c1y = 0, c2x = 0, c2y = 0;
                const bool have1 = unit(ax + bx, ay + by, c1x, c1y);
                const bool have2 = unit(ax - bx, ay - by, c2x, c2y);
                const double d1 = have1 ? std::abs(c1x * sx + c1y * sy) : -1.0;
                const double d2 = have2 ? std::abs(c2x * sx + c2y * sy) : -1.0;
                double bisx = d1 >= d2 ? c1x : c2x;
                double bisy = d1 >= d2 ? c1y : c2y;
                if (bisx * sx + bisy * sy < 0) {   // pointing the way the line of symmetry was drawn
                    bisx = -bisx;
                    bisy = -bisy;
                }
                const bool reverse_a = ax * bisx + ay * bisy < 0;
                const bool reverse_b = bx * bisx + by * bisy < 0;
                const double apx = reverse_a ? -ax : ax, apy = reverse_a ? -ay : ay;
                const double bpx = reverse_b ? -bx : bx, bpy = reverse_b ? -by : by;
                const bool a_first = apx * bisy - apy * bisx > 0;   // Ap is clockwise of the bisector
                const QString first_id = a_first ? a : b;
                const QString second_id = a_first ? b : a;
                const bool first_reversed = a_first ? reverse_a : reverse_b;
                const bool second_reversed = a_first ? reverse_b : reverse_a;
                const double fx = a_first ? apx : bpx, fy = a_first ? apy : bpy;
                const double half = std::atan2(fx * bisy - fy * bisx, fx * bisx + fy * bisy) * 180.0 / 3.14159265358979323846;
                // An angle between two directions fits on either side of its first line, and the solver takes the nearer: the line
                // of symmetry is first turned about its middle into the bisector, so that it is the right side that is near.
                if (half > 1e-6) {
                    double turn = std::atan2(bisy, bisx) - std::atan2(sy, sx);
                    while (turn > 3.14159265358979323846) {
                        turn -= 2 * 3.14159265358979323846;
                    }
                    while (turn < -3.14159265358979323846) {
                        turn += 2 * 3.14159265358979323846;
                    }
                    if (std::abs(turn) > 1e-9) {
                        try {
                            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.move")}, {QStringLiteral("sketch"), uid_},
                                                    {QStringLiteral("entities"), QJsonArray{axis_id}},
                                                    {QStringLiteral("rotate"), QJsonObject{{QStringLiteral("center"), pair((cs->a[0] + cs->b[0]) / 2, (cs->a[1] + cs->b[1]) / 2)},
                                                                                           {QStringLiteral("angle"), turn}}}}).toStdString());
                        } catch (const KernelError &) {
                        }
                    }
                }
                QJsonObject first_result;
                if (half > 1e-6 && half < 180.0
                    && run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), uid_},
                                 {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), QStringLiteral("angle")},
                                                                            {QStringLiteral("a"), first_id}, {QStringLiteral("b"), axis_id},
                                                                            {QStringLiteral("reverse_a"), first_reversed},
                                                                            {QStringLiteral("reverse_b"), false}}},
                                 {QStringLiteral("value"), QString::number(half, 'g', 12) + QStringLiteral(" deg")}}),
                           &first_result)) {
                    const QString name = first_result.value(QStringLiteral("parameters")).toArray().isEmpty()
                                             ? QString()
                                             : first_result.value(QStringLiteral("parameters")).toArray().first().toString();
                    // The second angle follows the first. When the lines are held in place already, the first angle alone
                    // turns the line of symmetry into the bisector and the second can only be a reference (driven).
                    QString second_dim;
                    if (!name.isEmpty()) {
                        for (const bool driven : {false, true}) {
                            QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), uid_},
                                                {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), QStringLiteral("angle")},
                                                                                           {QStringLiteral("a"), axis_id}, {QStringLiteral("b"), second_id},
                                                                                           {QStringLiteral("reverse_a"), false},
                                                                                           {QStringLiteral("reverse_b"), second_reversed}}},
                                                {QStringLiteral("value"), name}};
                            if (driven) {
                                command.insert(QStringLiteral("driven"), true);
                            }
                            try {
                                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                                               document_.command(json(command).toStdString()))).object();
                                const QString failure = answer.value(QStringLiteral("error")).toString();
                                if (failure.isEmpty()) {
                                    held = true;
                                    second_dim = answer.value(QStringLiteral("dimensions")).toArray().isEmpty()
                                                     ? QString()
                                                     : answer.value(QStringLiteral("dimensions")).toArray().first().toString();
                                    break;
                                }
                                if (driven) {
                                    emit error(failure);
                                    break;
                                }
                            } catch (const KernelError &failure) {
                                // The kernel refuses by throwing: a driving second angle that cannot hold is tried as a reference.
                                if (driven) {
                                    emit error(QString::fromStdString(failure.what()));
                                    break;
                                }
                            }
                        }
                    }
                    if (held) {
                        // The two dimensions are held but not shown; a symmetry sign stands on the lines.
                        const QString first_dim = first_result.value(QStringLiteral("dimensions")).toArray().isEmpty()
                                                      ? QString()
                                                      : first_result.value(QStringLiteral("dimensions")).toArray().first().toString();
                        // The line of symmetry also passes through the point where the two lines cross (a cone's apex): a point
                        // is made there, held on both lines, and the line of symmetry is held through it.
                        QString apex;
                        {
                            const Curve *pa = curve_by_id(a);
                            const Curve *pb = curve_by_id(b);
                            const double rx = pa->b[0] - pa->a[0], ry = pa->b[1] - pa->a[1];
                            const double sx2 = pb->b[0] - pb->a[0], sy2 = pb->b[1] - pb->a[1];
                            const double cross = rx * sy2 - ry * sx2;
                            if (std::abs(cross) > 1e-6 * std::hypot(rx, ry) * std::hypot(sx2, sy2)) {
                                const double t = ((pb->a[0] - pa->a[0]) * sy2 - (pb->a[1] - pa->a[1]) * sx2) / cross;
                                const double cu = pa->a[0] + rx * t;
                                const double cv = pa->a[1] + ry * t;
                                int steps = 0;
                                try {
                                    const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(document_.command(
                                        json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_point")}, {QStringLiteral("sketch"), uid_},
                                              {QStringLiteral("at"), pair(cu, cv)}}).toStdString()))).object();
                                    ++steps;
                                    const QJsonArray ids = made.value(QStringLiteral("entities")).toArray();
                                    const QString point = ids.isEmpty() ? QString() : ids.first().toString();
                                    if (!point.isEmpty()) {
                                        for (const QString &line : {a, b, axis_id}) {
                                            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                                                                    {QStringLiteral("sketch"), uid_},
                                                                    {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                                                                                               {QStringLiteral("point"), point},
                                                                                                               {QStringLiteral("entity"), line}}}}).toStdString());
                                            ++steps;
                                        }
                                        apex = point;
                                    }
                                } catch (const KernelError &) {
                                    for (int i = 0; i < steps; ++i) {   // the apex is optional: nothing of it stays when it cannot hold
                                        try {
                                            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("undo")}}).toStdString());
                                        } catch (const KernelError &) {
                                        }
                                    }
                                    apex.clear();
                                }
                            }
                        }
                        std::vector<Symmetry> all = symmetries_;
                        all.push_back({a, b, axis_id, QStringList{first_dim, second_dim}, apex});
                        save_symmetries(all);
                    }
                    if (!held) {
                        // The first dimension stays only when the pair holds.
                        try {
                            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("undo")}}).toStdString());
                        } catch (const KernelError &) {
                        }
                    }
                }
            }
            if (held) {
                reload();
                emit changed();
            }
            rebuild_overlay();
            show();
            return;
        }
        // A point, the origin or an axis picked first waits for a second: a distance. A curve alone is its own size.
        QString pick;   // "p:<point id>" or "a:x" / "a:y"
        if (const Point *point = point_near(u, v)) {
            pick = QStringLiteral("p:") + point->id;
        } else {
            const QString anchor = anchor_near(u, v);
            if (anchor == QLatin1String("axis:x")) {
                pick = QStringLiteral("a:x");
            } else if (anchor == QLatin1String("axis:y")) {
                pick = QStringLiteral("a:y");
            } else if (!anchor.isEmpty()) {
                pick = QStringLiteral("p:") + anchor;   // the origin
            }
        }
        if (!dim_lines_.isEmpty()) {
            // A dimension is in the making and follows the pointer: another line turns it into a distance or an
            // angle, any other click puts its text there.
            if ((pick == QLatin1String("a:x") || pick == QLatin1String("a:y")) && dim_lines_.size() == 1) {
                const QString axis_line = ensure_axis(pick == QLatin1String("a:x"));   // an axis of the origin is a line too
                const Curve *first_curve = curve_by_id(dim_lines_[0]);
                if (!axis_line.isEmpty() && axis_line != dim_lines_[0] && first_curve != nullptr && first_curve->kind == NgSketchCurve::Kind::Line) {
                    dim_lines_.push_back(axis_line);
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            if (dim_lines_.size() == 1 && pick.startsWith(QLatin1String("p:")) && !dim_lines_[0].startsWith(QLatin1String("p:"))) {
                // A line and then a point: the distance of the point from the line (as when the point comes first).
                const Curve *line = curve_by_id(dim_lines_[0]);
                const Point *point = point_by_id(pick.mid(2));
                if (line != nullptr && point != nullptr && line->kind == NgSketchCurve::Kind::Line && std::abs(side_of(*point, *line)) > kTiny) {
                    dim_lines_ = QStringList{pick, line->id};
                    dim_point_mode_ = 0;
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            if (dim_lines_.size() == 1 && pick.startsWith(QLatin1String("p:"))) {
                const Curve *round = curve_by_id(dim_lines_[0]);
                if (round != nullptr && !round->center.isEmpty() && round->center != pick.mid(2)
                    && (round->kind == NgSketchCurve::Kind::Circle || round->kind == NgSketchCurve::Kind::Arc)) {
                    // A circle or an arc and then a point: the distance from the point to the centre.
                    dim_lines_ = QStringList{pick, QStringLiteral("p:") + round->center};
                    dim_point_mode_ = 0;
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            const Curve *other = curve_near(u, v);
            if (pick.isEmpty() && dim_lines_.size() == 1 && other != nullptr && other->id != dim_lines_[0]
                && (other->kind == NgSketchCurve::Kind::Circle || other->kind == NgSketchCurve::Kind::Arc)) {
                const Curve *first_round = curve_by_id(dim_lines_[0]);
                if (first_round != nullptr && (first_round->kind == NgSketchCurve::Kind::Circle || first_round->kind == NgSketchCurve::Kind::Arc)) {
                    dim_lines_.push_back(other->id);   // two circles or arcs: the gap between them
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            if (pick.isEmpty() && dim_lines_.size() == 1 && other != nullptr && other->id != dim_lines_[0]
                && other->kind == NgSketchCurve::Kind::Line) {
                const Curve *first_curve = curve_by_id(dim_lines_[0]);
                if (first_curve != nullptr && first_curve->kind == NgSketchCurve::Kind::Line) {
                    dim_lines_.push_back(other->id);
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            const PendingDim pending = pending_for(u, v);
            dim_lines_.clear();
            if (!pending.ok) {
                dim_shift_.remove(QStringLiteral("pending"));
                rebuild_overlay();
                show();
                return;
            }
            QJsonObject what{{QStringLiteral("type"), pending.dim.type}};
            if (pending.dim.type == QLatin1String("point_line_distance")) {
                what.insert(QStringLiteral("point"), pending.dim.point);
                what.insert(QStringLiteral("line"), pending.dim.line);
            } else if (pending.dim.type == QLatin1String("length")) {
                what.insert(QStringLiteral("line"), pending.dim.line);
            } else if (pending.dim.type == QLatin1String("radius") || pending.dim.type == QLatin1String("diameter")) {
                what.insert(QStringLiteral("curve"), pending.dim.curve);
            } else {
                what.insert(QStringLiteral("a"), pending.dim.a);
                what.insert(QStringLiteral("b"), pending.dim.b);
                if (!pending.dim.side.isEmpty()) {
                    what.insert(QStringLiteral("side"), pending.dim.side);
                }
                if (pending.dim.is_signed) {
                    what.insert(QStringLiteral("signed"), true);   // an offset from the origin keeps its sign
                }
                if (pending.dim.type == QLatin1String("angle")) {
                    what.insert(QStringLiteral("reverse_a"), pending.dim.reverse_a);
                    what.insert(QStringLiteral("reverse_b"), pending.dim.reverse_b);
                }
            }
            double value = pending.dim.value;
            bool prepared = true;
            if (pending.dim.type == QLatin1String("line_distance")) {
                // Two lines that are not parallel yet are made so (the classic Distance for two lines): one of them must be free to
                // turn, that is without a horizontal, a vertical or a perpendicular held on it.
                const Curve *la = curve_by_id(pending.dim.a);
                const Curve *lb = curve_by_id(pending.dim.b);
                if (la != nullptr && lb != nullptr) {
                    const double cross = (la->b[0] - la->a[0]) * (lb->b[1] - lb->a[1]) - (la->b[1] - la->a[1]) * (lb->b[0] - lb->a[0]);
                    const double scale = std::hypot(la->b[0] - la->a[0], la->b[1] - la->a[1]) * std::hypot(lb->b[0] - lb->a[0], lb->b[1] - lb->a[1]);
                    if (scale > 1e-12 && std::abs(cross) / scale > 1e-6) {
                        prepared = false;
                        try {
                            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")}, {QStringLiteral("sketch"), uid_},
                                                    {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("parallel")},
                                                                                               {QStringLiteral("a"), pending.dim.a},
                                                                                               {QStringLiteral("b"), pending.dim.b}}}}).toStdString());
                            prepared = true;
                            reload();
                            la = curve_by_id(pending.dim.a);
                            lb = curve_by_id(pending.dim.b);
                            if (la != nullptr && lb != nullptr) {
                                // The distance now: from the middle of the first line to the second.
                                const double bx = lb->b[0] - lb->a[0], by = lb->b[1] - lb->a[1];
                                const double length = std::hypot(bx, by);
                                const double mu = (la->a[0] + la->b[0]) / 2 - lb->a[0];
                                const double mv = (la->a[1] + la->b[1]) / 2 - lb->a[1];
                                if (length > 1e-12) {
                                    value = std::abs(mu * by - mv * bx) / length;
                                }
                            }
                        } catch (const KernelError &failure) {
                            emit error(QCoreApplication::translate("cadcat", "The two lines cannot be made parallel: one of them must be free to turn, without a "
                                                      "horizontal, vertical or perpendicular constraint or a fixed position. (%1)")
                                           .arg(QString::fromStdString(failure.what())));
                        }
                    }
                }
            }
            QJsonObject dimension_command{{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")},
                                          {QStringLiteral("sketch"), uid_},
                                          {QStringLiteral("dimension"), what},
                                          {QStringLiteral("value"), value}};
            if (dim_reference_) {
                dimension_command.insert(QStringLiteral("driven"), true);
            }
            const bool reference = dim_reference_;
            dim_reference_ = false;
            dim_distance_ = false;
            dim_point_mode_ = 0;
            const int depth = undo_depth();
            const bool done = prepared && run(json(dimension_command));
            dim_shift_.remove(QStringLiteral("pending"));
            if (done) {
                reload();
                if (!dims_.empty()) {
                    dim_shift_.insert(dims_.back().id, pending.shift);   // the text stays where it was put
                    dim_angle_.insert(dims_.back().id, pending.direction);
                }
                rebuild_overlay();
                show();
                emit changed();
                // A new dimension asks for its value at once; Cancel keeps the size as drawn. One Undo takes both.
                if (!reference && !dims_.empty()) {
                    const QString id = dims_.back().id;
                    const auto hit = std::find_if(dim_hits_.begin(), dim_hits_.end(), [&id](const DimHit &h) { return !h.sign && h.id == id; });
                    if (hit != dim_hits_.end() && !dims_.back().follower) {
                        change_dimension_value(id, hit->value, hit->is_signed);
                        merge_undo_since(depth, QStringLiteral("Dimension"));
                    }
                }
            } else {
                rebuild_overlay();
                show();
            }
            return;
        }
        if (dim_first_.isEmpty()) {
            if (!pick.isEmpty()) {
                dim_first_ = pick;
                selection_.clear();
                if (pick.startsWith(QLatin1String("p:"))) {
                    selection_.push_back({pick.mid(2), true});
                }
                draw_selection();
            } else if (const Curve *curve = curve_near(u, v)) {
                if (curve->kind != NgSketchCurve::Kind::Polyline) {
                    dim_reference_ = false;
                    dim_distance_ = false;
                    dim_lines_ = QStringList{curve->id};   // its dimension shows at once and follows the pointer
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                    emit status(QCoreApplication::translate("cadcat", "Dimension: move the pointer and click to place it; click another line for a distance or an angle"));
                }
            }
            return;
        }
        const QString first = dim_first_;
        dim_first_.clear();
        selection_.clear();
        draw_selection();
        if (pick.isEmpty() && first.startsWith(QLatin1String("a:"))) {
            // An axis and then a line: a distance (parallel) or an angle, as between two lines.
            const Curve *line = curve_near(u, v);
            if (line != nullptr && line->kind == NgSketchCurve::Kind::Line) {
                const QString line_id = line->id;
                const QString axis_line = ensure_axis(first == QLatin1String("a:x"));
                if (!axis_line.isEmpty() && axis_line != line_id) {
                    dim_lines_ = QStringList{axis_line, line_id};
                    dim_mouse_[0] = u;
                    dim_mouse_[1] = v;
                    rebuild_overlay();
                    show();
                }
            }
            return;
        }
        if (pick.isEmpty() && first.startsWith(QLatin1String("p:"))) {
            // A point and then a line: the distance of the point from it shows at once and follows the pointer, as a line's size does.
            const Curve *line = curve_near(u, v);
            const Point *point = point_by_id(first.mid(2));
            if (line != nullptr && point != nullptr && !line->center.isEmpty() && line->center != point->id
                && (line->kind == NgSketchCurve::Kind::Circle || line->kind == NgSketchCurve::Kind::Arc)) {
                // A point and a circle or an arc: the distance from the point to its centre, as between two points.
                dim_reference_ = false;
                dim_point_mode_ = 0;
                dim_lines_ = QStringList{first, QStringLiteral("p:") + line->center};
                dim_mouse_[0] = u;
                dim_mouse_[1] = v;
                rebuild_overlay();
                show();
                emit status(QCoreApplication::translate("cadcat", "Dimension: move the pointer and click to place it"));
                return;
            }
            if (line != nullptr && point != nullptr && line->kind == NgSketchCurve::Kind::Line && std::abs(side_of(*point, *line)) > kTiny) {
                dim_reference_ = false;
                dim_point_mode_ = 0;
                dim_lines_ = QStringList{first, line->id};
                dim_mouse_[0] = u;
                dim_mouse_[1] = v;
                rebuild_overlay();
                show();
                emit status(QCoreApplication::translate("cadcat", "Dimension: move the pointer and click to place it"));
            }
            return;
        }
        if (pick.isEmpty() || pick == first) {
            return;
        }
        const bool first_axis = first.startsWith(QLatin1String("a:"));
        const bool second_axis = pick.startsWith(QLatin1String("a:"));
        if (first_axis && second_axis) {
            return;   // two axes: nothing to measure
        }
        dim_reference_ = false;
        dim_point_mode_ = 0;
        if (first_axis || second_axis) {
            // A point and an axis: the distance of the point from that line.
            const QString axis = first_axis ? first : pick;
            const QString point = first_axis ? pick : first;
            const QString line = ensure_axis(axis == QLatin1String("a:x"));   // reloads the sketch: points are read after it
            if (line.isEmpty() || point_by_id(point.mid(2)) == nullptr) {
                return;
            }
            dim_lines_ = QStringList{point, line};
        } else {
            if (point_by_id(first.mid(2)) == nullptr || point_by_id(pick.mid(2)) == nullptr) {
                return;
            }
            dim_lines_ = QStringList{first, pick};
        }
        dim_mouse_[0] = u;
        dim_mouse_[1] = v;
        rebuild_overlay();
        show();
        emit status(QCoreApplication::translate("cadcat", "Dimension: move the pointer and click to place it"));
        return;
    }

    if (tool_ == Tool::Select) {
        // A sign or the value of a constraint picks that constraint (the tree shows it; Delete frees what it held).
        if (pick_dimension(u, v, false)) {
            return;
        }
        // Picks toggle: a point first, else a curve; the Constraints menu works on them.
        Pick pick;
        QString anchor;
        const double near = reach();
        const QString text = point_near(u, v) == nullptr && curve_near(u, v) == nullptr ? text_at(u, v) : QString();
        if (!text.isEmpty()) {
            const bool was = text == text_selected_;
            clear_picks();
            text_selected_ = was ? QString() : text;
            reload();
            draw_selection();
            emit items_picked(text_selected_.isEmpty() ? QStringList() : QStringList{text_selected_});
            return;
        }
        if (!text_selected_.isEmpty() || !window_texts_.isEmpty()) {
            text_selected_.clear();
            window_texts_.clear();
            reload();
        }
        if (const Point *point = point_near(u, v)) {
            pick = {point->id, true};
        } else if (std::hypot(u, v) <= near || (std::abs(v) <= near && u > 0 && u <= 70 * surface_.sketch_scale()) || (std::abs(u) <= near && v > 0 && v <= 70 * surface_.sketch_scale())) {
            // The origin and the axes belong to the sketch from its first moment, though the kernel makes them
            // only when something holds to them: picking one makes it, as the Dimension tool does.
            if (std::hypot(u, v) <= near) {
                anchor = ensure_origin();
                pick = {anchor, true};
            } else if (std::abs(v) <= near) {
                anchor = ensure_axis(true);
                pick = {anchor, false};
            } else {
                anchor = ensure_axis(false);
                pick = {anchor, false};
            }
            if (anchor.isEmpty()) {
                return;
            }
        } else if (const Curve *curve = curve_near(u, v)) {
            pick = {curve->id, false};
        } else {
            if (QGuiApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
                return;   // Ctrl or Shift held over nothing: the selection stays
            }
            clear_picks();
            draw_selection();
            emit items_picked({});
            return;
        }
        related_.clear();
        selected_constraints_.clear();
        const auto same = std::find_if(selection_.begin(), selection_.end(), [&pick](const Pick &p) { return p.id == pick.id; });
        if (same != selection_.end()) {
            selection_.erase(same);
        } else {
            // Shift: every curve between the last one picked and this one, in the order they were made.
            if ((QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) && !pick.point && !selection_.empty() && !selection_.back().point) {
                int from = -1, to = -1;
                for (std::size_t i = 0; i < curves_.size(); ++i) {
                    from = curves_[i].id == selection_.back().id ? static_cast<int>(i) : from;
                    to = curves_[i].id == pick.id ? static_cast<int>(i) : to;
                }
                if (from >= 0 && to >= 0) {
                    for (int i = std::min(from, to); i <= std::max(from, to); ++i) {
                        const Curve &between = curves_[static_cast<std::size_t>(i)];
                        const bool known = std::any_of(selection_.begin(), selection_.end(), [&between](const Pick &p) { return p.id == between.id; });
                        if (!between.axis && !between.helper && !known) {
                            selection_.push_back({between.id, false});
                        }
                    }
                }
            }
            if (std::none_of(selection_.begin(), selection_.end(), [&pick](const Pick &p) { return p.id == pick.id; })) {
                selection_.push_back(pick);
            }
        }
        draw_selection();
        {
        QStringList all;
        for (const Pick &p : selection_) {
            all.append(p.id);
        }
        emit items_picked(all);   // the last one is the main one; the tree lights them all
    }
        try_pending_constraint();
        return;
    }
    if (tool_ == Tool::Trim) {
        if (const Curve *curve = curve_near(u, v)) {
            if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.trim")},
                          {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("curve"), curve->id},
                          {QStringLiteral("at"), pair(u, v)}}))) {
                reload();
                emit changed();
            }
        }
        return;
    }
    if (tool_ == Tool::Scale) {
        scale_pick_click(u, v);
        return;
    }
    if (tool_ == Tool::Rotate) {
        rotate_pick_click(u, v);
        return;
    }
    if (tool_ == Tool::Translate) {
        translate_pick_click(u, v);   // the dialog asked for a line, a dimension or points
        return;
    }
    if (tool_ == Tool::Break) {
        // The curve is split where other curves cross it, around the click: all the pieces stay.
        if (const Curve *curve = curve_near(u, v)) {
            if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.break")},
                          {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("curve"), curve->id},
                          {QStringLiteral("at"), pair(u, v)},
                          {QStringLiteral("mode"), QStringLiteral("crossings")}}))) {
                reload();
                emit changed();
            }
        }
        return;
    }
    if (more_pick_tool()) {
        more_pick(u, v);
        return;
    }
    if (tool_ == Tool::Fillet) {
        const Curve *curve = curve_near(u, v);
        if (curve == nullptr || curve->kind == NgSketchCurve::Kind::Circle) {
            return;   // a line or an arc: a circle has no corner
        }
        if (fillet_first_.isEmpty()) {
            fillet_first_ = curve->id;
            draw_selection();
            return;
        }
        if (curve->id == fillet_first_) {
            return;
        }
        double radius = 5.0;
        const QString first = fillet_first_;
        const QString second = curve->id;
        fillet_first_.clear();
        if (!ask_value(QCoreApplication::translate("cadcat", "Radius (mm)"), radius)) {
            return;
        }
        const Curve *fa = curve_by_id(first);
        const Curve *fb = curve_by_id(second);
        if ((fa != nullptr && fa->kind == NgSketchCurve::Kind::Polyline) || (fb != nullptr && fb->kind == NgSketchCurve::Kind::Polyline)) {
            // The kernel's fillet is for lines and circular arcs: a spline is cut back and joined by a tangent curve.
            if (round_with_spline(first, second, radius)) {
                reload();
                emit changed();
            }
            return;
        }
        if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.fillet")},
                      {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("a"), first},
                      {QStringLiteral("b"), second},
                      {QStringLiteral("radius"), radius}}))) {
            reload();
            emit changed();
        }
        return;
    }

    if (tool_ == Tool::Mirror || tool_ == Tool::Symmetry) {
        // The elements are picked first (Select); the click on a line or an axis is the mirror axis.
        if (selection_.empty()) {
            emit status(QCoreApplication::translate("cadcat", "Mirror: pick the elements with Select first, then choose Mirror and click the axis"));
            return;
        }
        QJsonValue axis;
        const double near = reach();
        if (std::abs(v) <= near && u > 0 && u <= 70 * surface_.sketch_scale()) {
            axis = QStringLiteral("x");
        } else if (std::abs(u) <= near && v > 0 && v <= 70 * surface_.sketch_scale()) {
            axis = QStringLiteral("y");
        } else if (const Curve *line = curve_near(u, v); line != nullptr && line->kind == NgSketchCurve::Kind::Line) {
            axis = line->id;   // any line, an auxiliary one too
        } else {
            emit status(QCoreApplication::translate("cadcat", "Mirror: click a line (also an auxiliary one) or an axis of the origin"));
            return;
        }
        QJsonArray entities;
        QJsonArray originals;   // Symmetry moves: the curves it started from stay as auxiliary geometry
        for (const Pick &pick : selection_) {
            entities.append(pick.id);
            if (!pick.point && pick.id != axis.toString()) {   // the line it mirrors about stays a normal one
                originals.append(pick.id);
            }
        }
        const bool moves = tool_ == Tool::Symmetry;
        if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.mirror")}, {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("entities"), entities}, {QStringLiteral("axis"), axis}}))) {
            if (moves && !originals.isEmpty()) {
                run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_construction")}, {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("curves"), originals}, {QStringLiteral("construction"), true}}));
            }
            clear_picks();
            reload();
            emit changed();
        }
        return;
    }
    if (tool_ == Tool::Offset) {
        // No curves were picked before the command: the click picks one (a closed curve, or a single curve) and asks.
        if (offset_dialog_ != nullptr) {
            return;
        }
        if (const Curve *curve = curve_near(u, v)) {
            select_items({curve->id});
            offsetting_ = true;
            open_offset_dialog(nullptr);
        }
        return;
    }
    if (tool_ == Tool::CircleTan3) {
        const Curve *curve = curve_near(u, v);
        if (curve == nullptr || curve->kind != NgSketchCurve::Kind::Line || tan_lines_.contains(curve->id)) {
            return;
        }
        tan_lines_.append(curve->id);
        emit status(QCoreApplication::translate("cadcat", "Tri-tangent circle: %1 of 3 lines picked").arg(tan_lines_.size()));
        if (tan_lines_.size() == 3) {
            QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.circle")}, {QStringLiteral("sketch"), uid_},
                                {QStringLiteral("mode"), QStringLiteral("three_tangent")},
                                {QStringLiteral("lines"), QJsonArray{tan_lines_[0], tan_lines_[1], tan_lines_[2]}}};
            if (construction_) {
                command.insert(QStringLiteral("construction"), true);
            }
            tan_lines_.clear();
            if (run(json(command))) {
                reload();
                emit changed();
            }
        }
        return;
    }
    if (tool_ == Tool::Connect) {
        connect_pick_click(u, v);   // the dialog takes the curves and their ends
        return;
    }
    if (tool_ == Tool::ProjectEdge) {
        project_edge(u, v);
        return;
    }

    // A click near a point of the sketch takes that point, near the origin the origin (that anchors the sketch); else,
    // with the grid on, it snaps to the grid.
    const Point *snap = point_near(u, v);
    QString snap_id = snap != nullptr ? snap->id : QString();
    double outside_u = 0, outside_v = 0;
    const bool outside = snap == nullptr && draws_points() && surface_.outside_point(u, v, reach(), outside_u, outside_v);
    if (outside) {
        u = outside_u;
        v = outside_v;
    } else if (snap != nullptr) {
        u = snap->u;
        v = snap->v;
        if (snap->id == origin_id_) {
            snap_id.clear();   // a position at the origin: the new point is anchored there afterwards by a constraint
        }
    } else if (std::hypot(u, v) <= reach()) {
        if (!ensure_origin().isEmpty()) {   // the origin exists as a point of the sketch for the anchoring
            u = 0;
            v = 0;
        }
    } else {
        if (snap_grid_) {
            const double step = grid_step();
            u = std::round(u / step) * step;
            v = std::round(v / step) * step;
        }
    }
    if (clicks_ == 0 && more_points_.empty()) {
        axis_clicks_.clear();   // a new shape
        aligned_clicks_.clear();
        outside_clicks_.clear();
    }
    if (outside) {
        outside_clicks_.push_back(QPointF(u, v));
    }
    if (snap == nullptr && !outside && draws_points() && snap_to_axes(u, v)) {
        axis_clicks_.push_back(QPointF(u, v));
    }
    if (snap == nullptr && !outside && draws_points()) {
        const Aligned aligned = align_points(u, v);
        if (!aligned.u.isEmpty()) {
            aligned_clicks_.push_back({QPointF(u, v), aligned.u, true});
        }
        if (!aligned.v.isEmpty()) {
            aligned_clicks_.push_back({QPointF(u, v), aligned.v, false});
        }
    }

    if (tool_ == Tool::Point) {
        if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_point")},
                      {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("at"), pair(u, v)}}))) {
            reload();
            anchor_at_origin();
            emit changed();
        }
        return;
    }

    if (more_draw_tool()) {
        more_draw(u, v, snap_id);
        return;
    }

    if (clicks_ == 0) {
        clicks_ = 1;
        first_[0] = u;
        first_[1] = v;
        first_id_ = snap_id;
        if (spline_tool(tool_)) {
            spline_pts_.clear();
            spline_ids_.clear();
            spline_pts_.push_back(QPointF(u, v));
            spline_ids_.push_back(snap_id);
        }
        return;
    }
    if (tool_ == Tool::RectOriented || tool_ == Tool::RectCentered || tool_ == Tool::Circle3 || tool_ == Tool::ArcCenter
        || tool_ == Tool::Hexagon || tool_ == Tool::Slot || tool_ == Tool::Ellipse || spline_tool(tool_)) {
        const QJsonValue first_value = first_id_.isEmpty() ? QJsonValue(pair(first_[0], first_[1])) : QJsonValue(first_id_);
        const QJsonValue here = snap_id.isEmpty() ? QJsonValue(pair(u, v)) : QJsonValue(snap_id);
        if (spline_tool(tool_) && std::hypot(u - spline_pts_.back().x(), v - spline_pts_.back().y()) >= kTiny) {
            spline_ids_.push_back(snap_id);   // the point this click took, if it took one
        }
        if (draw_multi(u, v, first_value, here) == 1) {
            cancel_in_flight();
            reload();
            anchor_at_origin();
            emit changed();
        }
        return;
    }
    if (tool_ == Tool::Line && chain_arc_ != ChainArc::None) {
        // An arc of the chain, chosen in the right-click menu: tangent to the last curve, or through three points.
        if (chain_arc_ == ChainArc::ThreePoint && arc_step_ == 0) {
            if (std::hypot(u - first_[0], v - first_[1]) < kTiny) {
                return;
            }
            second_[0] = u;
            second_[1] = v;
            arc_step_ = 1;
            emit status(QCoreApplication::translate("cadcat", "Arc through three points: click its end point"));
            return;
        }
        if (std::hypot(u - first_[0], v - first_[1]) < kTiny) {
            return;
        }
        const bool closes = !chain_start_id_.isEmpty() && snap_id == chain_start_id_;
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.arc")}, {QStringLiteral("sketch"), uid_}};
        const QJsonValue end = snap_id.isEmpty() ? QJsonValue(pair(u, v)) : QJsonValue(snap_id);
        if (chain_arc_ == ChainArc::Tangent) {
            command.insert(QStringLiteral("mode"), QStringLiteral("tangent"));
            command.insert(QStringLiteral("from"), first_id_);
            command.insert(QStringLiteral("end"), end);
        } else {
            command.insert(QStringLiteral("mode"), QStringLiteral("three_point"));
            command.insert(QStringLiteral("start"), first_id_.isEmpty() ? QJsonValue(pair(first_[0], first_[1])) : QJsonValue(first_id_));
            command.insert(QStringLiteral("through"), pair(second_[0], second_[1]));
            command.insert(QStringLiteral("end"), end);
        }
        QJsonObject result;
        if (run(json(command), &result)) {
            const QString new_end = result.value(QStringLiteral("inputs")).toObject().value(QStringLiteral("end")).toString();
            chain_arc_ = ChainArc::None;   // the chain goes on with lines from the arc's end
            arc_step_ = 0;
            if (chain_start_id_.isEmpty()) {
                chain_start_id_ = first_id_;
            }
            if (closes) {
                cancel_in_flight();
            } else {
                first_id_ = new_end;
                first_[0] = u;
                first_[1] = v;
            }
            reload();
            anchor_at_origin();
            emit changed();
            emit status(QCoreApplication::translate("cadcat", "click to draw, Esc ends the line, Esc again leaves"));
        }
        return;
    }
    const double du = u - first_[0];
    const double dv = v - first_[1];
    bool drawn = false;
    if (tool_ == Tool::Line || tool_ == Tool::Axis) {
        if (std::hypot(du, dv) < kTiny) {
            return;
        }
        // Chained: a line starts where the last one ended; a click on the point the chain began at closes it.
        const bool closes = !chain_start_id_.isEmpty() && snap_id == chain_start_id_;
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("sketch"), uid_}};
        command.insert(QStringLiteral("start"), first_id_.isEmpty() ? QJsonValue(pair(first_[0], first_[1])) : QJsonValue(first_id_));
        command.insert(QStringLiteral("end"), snap_id.isEmpty() ? QJsonValue(pair(u, v)) : QJsonValue(snap_id));
        if (tool_ == Tool::Axis) {
            command.insert(QStringLiteral("construction"), true);   // the axis is a construction line that is marked
        }
        QJsonObject result;
        drawn = run(json(command), &result);
        if (drawn && tool_ == Tool::Axis) {
            const QString made = result.value(QStringLiteral("made")).toArray().isEmpty()
                                     ? QString()
                                     : result.value(QStringLiteral("made")).toArray().first().toString();
            if (!made.isEmpty()) {
                set_sketch_axis(document_, uid_, made);
            }
            reload();
            anchor_at_origin();   // as a line: held on the origin or an axis it was clicked on, upright or level
            auto_constrain(made, first_[0], first_[1], u, v);
            cancel_in_flight();   // one segment: no chain
            reload();
            emit changed();
            return;
        }
        if (drawn) {
            const QJsonObject inputs = result.value(QStringLiteral("inputs")).toObject();
            const QString made = result.value(QStringLiteral("made")).toArray().isEmpty()
                                     ? QString()
                                     : result.value(QStringLiteral("made")).toArray().first().toString();
            reload();
            anchor_at_origin();   // first: the line's own horizontal or vertical may move the points
            auto_constrain(made, first_[0], first_[1], u, v);
            if (chain_start_id_.isEmpty()) {
                chain_start_id_ = inputs.value(QStringLiteral("start")).toString();
            }
            if (closes) {
                cancel_in_flight();
            } else {
                first_id_ = inputs.value(QStringLiteral("end")).toString();
                first_[0] = u;
                first_[1] = v;
            }
        }
    } else if (tool_ == Tool::Rectangle) {
        if (std::abs(du) < kTiny || std::abs(dv) < kTiny) {
            return;
        }
        // Free geometry: four joined lines held horizontal and vertical, nothing fixed. It stays white until the
        // user dimensions and anchors it, as in classic CAD.
        drawn = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.rectangle")},
                          {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("mode"), QStringLiteral("two_point")},
                          {QStringLiteral("a"), first_id_.isEmpty() ? QJsonValue(pair(first_[0], first_[1])) : QJsonValue(first_id_)},
                          {QStringLiteral("b"), pair(u, v)}}));
        cancel_in_flight();
    } else if (tool_ == Tool::Circle) {
        const double radius = std::hypot(du, dv);
        if (radius < kTiny) {
            return;
        }
        drawn = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.circle")},
                          {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("mode"), QStringLiteral("center")},
                          {QStringLiteral("center"), first_id_.isEmpty() ? QJsonValue(pair(first_[0], first_[1])) : QJsonValue(first_id_)},
                          {QStringLiteral("radius"), radius}}));
        cancel_in_flight();
    } else {
        // The three-point arc: start, a point it passes through, end.
        if (clicks_ == 1) {
            if (std::hypot(du, dv) < kTiny) {
                return;
            }
            second_[0] = u;
            second_[1] = v;
            clicks_ = 2;
            return;
        }
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.arc")},
                            {QStringLiteral("sketch"), uid_},
                            {QStringLiteral("mode"), QStringLiteral("three_point")}};
        command.insert(QStringLiteral("start"), first_id_.isEmpty() ? QJsonValue(pair(first_[0], first_[1])) : QJsonValue(first_id_));
        command.insert(QStringLiteral("through"), pair(second_[0], second_[1]));
        command.insert(QStringLiteral("end"), snap_id.isEmpty() ? QJsonValue(pair(u, v)) : QJsonValue(snap_id));
        drawn = run(json(command));
        cancel_in_flight();
    }
    if (drawn) {
        reload();
        anchor_at_origin();
        emit changed();
    }
}

bool NgSketcher::draws_points() const {
    switch (tool_) {
    case Tool::Line:
    case Tool::Rectangle:
    case Tool::Circle:
    case Tool::Arc:
    case Tool::Point:
    case Tool::Axis:
    case Tool::RectOriented:
    case Tool::RectCentered:
    case Tool::Circle3:
    case Tool::ArcCenter:
    case Tool::Hexagon:
    case Tool::Slot:
    case Tool::Ellipse:
        return true;
    default:
        return spline_tool(tool_) || (tool_ != Tool::Text && more_draw_tool());
    }
}

NgSketcher::Aligned NgSketcher::align_points(double &u, double &v) const {
    Aligned aligned;
    const double near = reach();
    const bool chain = tool_ == Tool::Line && chain_arc_ == ChainArc::None && clicks_ == 1;
    QStringList references = tracked_;
    if (chain && !chain_start_id_.isEmpty()) {
        references.prepend(chain_start_id_);   // an outline is closed square without waiting at its first point
    }
    // A coordinate already taken by an axis stays on the axis.
    const bool held_u = u == 0.0;
    const bool held_v = v == 0.0;
    double best_u = near;
    double best_v = near;
    const double at_u = u;
    const double at_v = v;
    for (const QString &id : references) {
        const Point *point = point_by_id(id);
        if (point == nullptr || (chain && std::hypot(point->u - first_[0], point->v - first_[1]) < kTiny)) {
            continue;
        }
        if (std::abs(at_u - point->u) <= best_u && (!held_u || std::abs(point->u) <= 1e-9)) {
            best_u = std::abs(at_u - point->u);
            aligned.u = id;
            u = point->u;
        }
        if (std::abs(at_v - point->v) <= best_v && (!held_v || std::abs(point->v) <= 1e-9)) {
            best_v = std::abs(at_v - point->v);
            aligned.v = id;
            v = point->v;
        }
    }
    // Level with the last point of the outline too, so that the corner is square.
    if (chain && !aligned.u.isEmpty() && aligned.v.isEmpty() && std::abs(v - first_[1]) <= near) {
        v = first_[1];
    }
    if (chain && !aligned.v.isEmpty() && aligned.u.isEmpty() && std::abs(u - first_[0]) <= near) {
        u = first_[0];
    }
    return aligned;
}

void NgSketcher::constrain_points(const QString &type, const QString &a, const QString &b) {
    if (a.isEmpty() || b.isEmpty() || a == b) {
        return;
    }
    try {
        document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                                {QStringLiteral("sketch"), uid_},
                                {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), type},
                                                                           {QStringLiteral("a"), a},
                                                                           {QStringLiteral("b"), b}}}}).toStdString());
    } catch (const KernelError &) {
        // What the sketch already holds is not held twice.
    }
}

// A view's edge under the click becomes a fixed auxiliary curve of the view's sketch: constraints can name it.
void NgSketcher::project_edge(double u, double v) {
    const std::vector<NgSketchCurve> curves = surface_.outside_edge(u, v, reach());
    if (curves.empty()) {
        emit status(QCoreApplication::translate("cadcat", "Project a view edge: click a straight or round edge of the view"));
        return;
    }
    const auto at = [](double x, double y) { return QJsonArray{x, y}; };
    const NgSketchCurve &curve = curves.front();
    if (curve.kind == NgSketchCurve::Kind::Line) {
        project_base_plane(QString(), curve.a[0], curve.a[1], curve.b[0], curve.b[1], false);
    } else {
        QJsonObject command{{QStringLiteral("sketch"), uid_}, {QStringLiteral("construction"), true}};
        if (curve.kind == NgSketchCurve::Kind::Circle) {
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.circle"));
            command.insert(QStringLiteral("mode"), QStringLiteral("center"));
            command.insert(QStringLiteral("center"), at(curve.a[0], curve.a[1]));
            command.insert(QStringLiteral("radius"), curve.radius);
        } else {
            const double sweep = curve.end_angle - curve.start_angle;
            const auto on = [&](double part) {
                const double angle = curve.start_angle + sweep * part;
                return at(curve.a[0] + curve.radius * std::cos(angle), curve.a[1] + curve.radius * std::sin(angle));
            };
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.arc"));
            command.insert(QStringLiteral("mode"), QStringLiteral("three_point"));
            command.insert(QStringLiteral("start"), on(0.0));
            command.insert(QStringLiteral("through"), on(0.5));
            command.insert(QStringLiteral("end"), on(1.0));
        }
        QJsonObject made;
        if (!run(json(command), &made)) {
            return;
        }
        const QJsonArray entities = made.value(QStringLiteral("made")).toArray();
        run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_fixed")}, {QStringLiteral("sketch"), uid_},
                  {QStringLiteral("entities"), entities}, {QStringLiteral("fixed"), true}}));
    }
    reload();
    emit changed();
}

bool NgSketcher::snap_to_axes(double &u, double &v) const {
    const double near = reach();
    const bool on_x = std::abs(v) <= near;   // the horizontal axis
    const bool on_y = std::abs(u) <= near;
    if (on_x) {
        v = 0;
    }
    if (on_y) {
        u = 0;
    }
    return on_x != on_y;   // both: the origin, which anchor_at_origin holds
}

void NgSketcher::forget_tracked() {
    tracked_.clear();
    dwell_id_.clear();
    if (dwell_ != nullptr) {
        dwell_->stop();
    }
    guides_ = 0;
}

void NgSketcher::hint_snaps(double u, double v) {
    pointer_[0] = u;
    pointer_[1] = v;
    const Point *point = point_near(u, v);
    // A point the pointer rests at for a moment is remembered: later places line up with it.
    const QString under = point != nullptr ? point->id : QString();
    if (under != dwell_id_) {
        dwell_id_ = under;
        if (dwell_ == nullptr) {
            dwell_ = new QTimer(this);
            dwell_->setSingleShot(true);
            dwell_->setInterval(500);
            connect(dwell_, &QTimer::timeout, this, [this] {
                if (!active_ || !draws_points() || point_by_id(dwell_id_) == nullptr) {
                    return;
                }
                tracked_.removeAll(dwell_id_);
                tracked_.append(dwell_id_);
                while (tracked_.size() > 4) {
                    tracked_.removeFirst();
                }
                on_move(pointer_[0], pointer_[1]);
            });
        }
        if (under.isEmpty()) {
            dwell_->stop();
        } else {
            dwell_->start();
        }
    }
    const double px = surface_.sketch_scale();
    std::vector<NgSketchCurve> marks;
    const auto ring = [&marks](double cu, double cv, double radius) {
        NgSketchCurve mark;
        mark.kind = NgSketchCurve::Kind::Circle;
        mark.a[0] = cu;
        mark.a[1] = cv;
        mark.radius = radius;
        mark.color = SketchHover;
        marks.push_back(mark);
    };
    for (const QString &id : tracked_) {
        if (const Point *kept = point_by_id(id)) {
            ring(kept->u, kept->v, 4.0 * px);
        }
    }
    guides_ = 0;
    double outside_u = 0, outside_v = 0;
    if (point == nullptr && surface_.outside_point(u, v, reach(), outside_u, outside_v)) {
        ring(outside_u, outside_v, 5.0 * px);
    } else if (point == nullptr) {
        const double near = reach();
        const bool on_x = std::abs(v) <= near;
        const bool on_y = std::abs(u) <= near;
        double su = u;
        double sv = v;
        snap_to_axes(su, sv);
        const Aligned aligned = align_points(su, sv);
        const auto straight = [&marks](double u1, double v1, double u2, double v2, int color) {
            NgSketchCurve mark;
            mark.kind = NgSketchCurve::Kind::Line;
            mark.a[0] = u1;
            mark.a[1] = v1;
            mark.b[0] = u2;
            mark.b[1] = v2;
            mark.color = color;
            marks.push_back(mark);
        };
        if (on_x && on_y) {
            ring(0, 0, 5.0 * px);
        } else if (on_x) {
            straight(su - 80 * px, 0, su + 80 * px, 0, SketchHover);
        } else if (on_y) {
            straight(0, sv - 80 * px, 0, sv + 80 * px, SketchHover);
        }
        for (const QString &id : {aligned.u, aligned.v}) {
            if (const Point *reference = point_by_id(id)) {
                straight(reference->u, reference->v, su, sv, SketchConstruction);
                ++guides_;
            }
        }
    }
    if (marks.empty()) {
        clear_hover();
        return;
    }
    hover_ = marks;
    hover_key_ = QStringLiteral("snap");
    draw_selection();
}

void NgSketcher::anchor_on_axes() {
    // A point clicked on an axis is held there by a Coincidence, one clicked above or level with another point by a
    // vertical or horizontal constraint. The points are looked up first: they stand where they were clicked only
    // until a constraint moves them. What the sketch already holds is refused by the kernel and says nothing.
    const auto point_at = [this](const QPointF &at, const QString &not_this) {
        for (const Point &point : points_) {
            if (!point.axis && point.id != origin_id_ && point.id != not_this && std::hypot(point.u - at.x(), point.v - at.y()) <= 1e-7) {
                return point.id;
            }
        }
        return QString();
    };
    std::vector<std::pair<QString, bool>> on_axis;   // point, horizontal axis
    for (const QPointF &at : axis_clicks_) {
        if (const QString id = point_at(at, QString()); !id.isEmpty()) {
            on_axis.emplace_back(id, std::abs(at.y()) <= 1e-9);
        }
    }
    struct Level {
        QString type, a, b;
    };
    std::vector<Level> levels;
    for (const AlignedClick &click : aligned_clicks_) {
        if (const QString id = point_at(click.at, click.reference); !id.isEmpty()) {
            levels.push_back({click.vertical ? QStringLiteral("vertical_points") : QStringLiteral("horizontal_points"), click.reference, id});
        }
    }
    QJsonArray held;
    for (const QPointF &at : outside_clicks_) {
        if (const QString id = point_at(at, QString()); !id.isEmpty()) {
            held.append(id);
        }
    }
    axis_clicks_.clear();
    aligned_clicks_.clear();
    outside_clicks_.clear();
    bool added = false;
    if (!held.isEmpty()) {
        added = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_fixed")}, {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("entities"), held}, {QStringLiteral("fixed"), true}}));
    }
    for (const auto &[id, horizontal] : on_axis) {
        const QString axis = ensure_axis(horizontal);
        if (axis.isEmpty()) {
            continue;
        }
        try {
            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                                    {QStringLiteral("sketch"), uid_},
                                    {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                                                               {QStringLiteral("point"), id},
                                                                               {QStringLiteral("entity"), axis}}}}).toStdString());
            added = true;
        } catch (const KernelError &) {
        }
    }
    for (const Level &level : levels) {
        constrain_points(level.type, level.a, level.b);
        added = true;
    }
    if (added) {
        reload();
    }
}

void NgSketcher::anchor_at_origin() {
    // What was started on the origin is held there by a Coincidence of its own (it can be picked and deleted), not by
    // sharing the origin's point.
    anchor_on_axes();
    if (origin_id_.isEmpty()) {
        return;
    }
    bool added = false;
    for (const Point &point : points_) {
        if (point.axis || point.id == origin_id_ || std::hypot(point.u, point.v) > 1e-9) {
            continue;
        }
        const bool held = std::any_of(constraints_.begin(), constraints_.end(), [&point](const Constraint &c) {
            return c.type == QLatin1String("coincident") && c.point == point.id;
        });
        if (!held) {
            added = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                              {QStringLiteral("sketch"), uid_},
                              {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                                                         {QStringLiteral("point"), point.id},
                                                                         {QStringLiteral("entity"), origin_id_}}}})) || added;
        }
    }
    if (added) {
        reload();
    }
}

void NgSketcher::clear_hover() {
    if (hover_key_.isEmpty()) {
        return;
    }
    hover_.clear();
    hover_key_.clear();
    draw_selection();
}

void NgSketcher::update_hover(double u, double v) {
    // The same order a click takes: a point, then the origin or an axis, then a curve. Nothing is made in the
    // kernel here (the origin is only looked at, not added).
    std::vector<NgSketchCurve> lit;
    QString key;
    const double near = reach();
    // Mirror and Symmetry take only a line or an axis: nothing else lights up.
    const bool mirror = tool_ == Tool::Mirror || tool_ == Tool::Symmetry;
    if (const Point *point = mirror ? nullptr : point_near(u, v)) {
        key = QStringLiteral("p:") + point->id;
        NgSketchCurve ring;
        ring.kind = NgSketchCurve::Kind::Circle;
        ring.a[0] = point->u;
        ring.a[1] = point->v;
        ring.radius = 5.0 * surface_.sketch_scale();
        ring.color = SketchHover;
        lit.push_back(ring);
    } else if ((!mirror && std::hypot(u, v) <= near) || (std::abs(v) <= near && u > 0 && u <= 70 * surface_.sketch_scale()) || (std::abs(u) <= near && v > 0 && v <= 70 * surface_.sketch_scale())) {
        NgSketchCurve mark;
        mark.color = SketchHover;
        if (!mirror && std::hypot(u, v) <= near) {
            key = QStringLiteral("origin");
            mark.kind = NgSketchCurve::Kind::Circle;
            mark.radius = 5.0 * surface_.sketch_scale();
        } else {
            const bool horizontal = std::abs(v) <= near;
            key = horizontal ? QStringLiteral("axis:x") : QStringLiteral("axis:y");
            const double length = 60.0 * surface_.sketch_scale();
            mark.kind = NgSketchCurve::Kind::Line;
            mark.b[0] = horizontal ? length : 0.0;
            mark.b[1] = horizontal ? 0.0 : length;
        }
        lit.push_back(mark);
    } else if (const Curve *curve = curve_near(u, v); curve != nullptr && (!mirror || curve->kind == NgSketchCurve::Kind::Line)) {
        key = QStringLiteral("c:") + curve->id;
        NgSketchCurve drawn;
        drawn.kind = curve->kind;
        drawn.a[0] = curve->a[0];
        drawn.a[1] = curve->a[1];
        drawn.b[0] = curve->b[0];
        drawn.b[1] = curve->b[1];
        drawn.radius = curve->radius;
        drawn.start_angle = curve->start_angle;
        drawn.end_angle = curve->end_angle;
        drawn.poly = curve->poly;
        drawn.color = SketchHover;
        lit.push_back(drawn);
    } else if (!mirror && external_ok() && !dim_symmetry_ && body_vertex_near(u, v) != nullptr) {
        // A corner of a body in the sketch plane (three faces meeting) lights up like the origin does.
        const BodyVertex *vertex = body_vertex_near(u, v);
        key = QStringLiteral("v:") + vertex->name;
        NgSketchCurve ring;
        ring.kind = NgSketchCurve::Kind::Circle;
        ring.a[0] = vertex->u;
        ring.a[1] = vertex->v;
        ring.radius = 5.0 * surface_.sketch_scale();
        ring.color = SketchHover;
        lit.push_back(ring);
    } else if (external_ok() && !dim_symmetry_) {
        // An edge of a body lying in the sketch plane lights up too: a click projects it as hidden helper geometry for the dimension.
        if (const BodyEdge *edge = body_edge_near(u, v)) {
            key = QStringLiteral("b:") + edge->name;
            NgSketchCurve drawn;
            drawn.kind = edge->arc ? NgSketchCurve::Kind::Arc : edge->circle ? NgSketchCurve::Kind::Circle : NgSketchCurve::Kind::Line;
            drawn.start_angle = edge->start_angle;
            drawn.end_angle = edge->end_angle;
            drawn.a[0] = edge->a[0];
            drawn.a[1] = edge->a[1];
            drawn.b[0] = edge->b[0];
            drawn.b[1] = edge->b[1];
            drawn.radius = edge->radius;
            drawn.color = SketchHover;
            lit.push_back(drawn);
        }
    }
    if (key == hover_key_) {
        return;
    }
    hover_ = lit;
    hover_key_ = key;
    draw_selection();
}

QString NgSketcher::sketch_axis(NgDocument &document, const QString &sketch_uid) {
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String("cadcat_sketch_axes")) {
                return QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object()
                    .value(sketch_uid).toString();
            }
        }
    } catch (const std::exception &) {
    }
    return QString();
}

void NgSketcher::set_sketch_axis(NgDocument &document, const QString &sketch_uid, const QString &line_id) {
    try {
        QJsonObject all;
        bool known = false;
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String("cadcat_sketch_axes")) {
                known = true;
                all = QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
        all.insert(sketch_uid, line_id);
        const QJsonObject command{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                                  {QStringLiteral("name"), QStringLiteral("cadcat_sketch_axes")},
                                  {QStringLiteral("value"), 0},
                                  {QStringLiteral("comment"), QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact))}};
        document.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
    } catch (const std::exception &) {
    }
}

QSet<QString> NgSketcher::helpers_of(NgDocument &document, const QString &sketch_uid) {
    QSet<QString> out;
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() != QLatin1String("cadcat_sketch_helpers")) {
                continue;
            }
            for (const QJsonValue &id : QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object().value(sketch_uid).toArray()) {
                out.insert(id.toString());
            }
        }
        if (!out.isEmpty()) {
            // Only what the sketch really projects is a helper: after an undo a listed id may name a curve drawn later.
            QSet<QString> projected;
            const QJsonObject sketch = QJsonDocument::fromJson(QByteArray::fromStdString(
                document.query(json({{QStringLiteral("query"), QStringLiteral("sketch")}, {QStringLiteral("uid"), sketch_uid}}).toStdString()))).object();
            for (const QJsonValue &projection : sketch.value(QStringLiteral("projections")).toArray()) {
                for (const QJsonValue &id : projection.toObject().value(QStringLiteral("entities")).toArray()) {
                    projected.insert(id.toString());
                }
            }
            // A base plane's line is drawn by the sketcher (no projection): it is fixed, and a curve of it is construction.
            for (const QJsonValue &entity : sketch.value(QStringLiteral("entities")).toArray()) {
                const QJsonObject e = entity.toObject();
                const bool curve = e.value(QStringLiteral("type")).toString() != QLatin1String("point");
                if (e.value(QStringLiteral("fixed")).toBool(false) && (!curve || e.value(QStringLiteral("construction")).toBool(false))) {
                    projected.insert(e.value(QStringLiteral("id")).toString());
                }
            }
            out.intersect(projected);
        }
    } catch (const std::exception &) {
    }
    return out;
}

void NgSketcher::load_helpers() {
    helpers_ = helpers_of(document_, uid_);
}

bool NgSketcher::mark_helpers_construction() {
    QJsonArray curves;
    for (const QString &id : helpers_) {
        if (!id.startsWith(QLatin1Char('c'))) {
            continue;
        }
        const Curve *known = curve_by_id(id);
        if (known == nullptr || !known->construction) {
            curves.append(id);
        }
    }
    if (curves.isEmpty()) {
        return false;
    }
    return run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_construction")}, {QStringLiteral("sketch"), uid_},
                     {QStringLiteral("curves"), curves}, {QStringLiteral("construction"), true}}));
}

void NgSketcher::save_helpers() {
    try {
        QJsonObject whole;
        bool known = false;
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String("cadcat_sketch_helpers")) {
                known = true;
                whole = QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
        QJsonArray list;
        for (const QString &id : helpers_) {
            list.append(id);
        }
        whole.insert(uid_, list);
        document_.command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                                                    {QStringLiteral("name"), QStringLiteral("cadcat_sketch_helpers")},
                                                    {QStringLiteral("value"), 0},
                                                    {QStringLiteral("comment"), QString::fromUtf8(QJsonDocument(whole).toJson(QJsonDocument::Compact))}})
                              .toJson(QJsonDocument::Compact).toStdString());
    } catch (const std::exception &) {
    }
    mark_helpers_construction();
}

void NgSketcher::load_symmetries() {
    symmetries_.clear();
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() != QLatin1String("cadcat_sketch_symmetry")) {
                continue;
            }
            const QJsonArray list = QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object()
                                        .value(uid_).toArray();
            for (const QJsonValue &item : list) {
                const QJsonObject o = item.toObject();
                Symmetry symmetry;
                symmetry.a = o.value(QStringLiteral("a")).toString();
                symmetry.b = o.value(QStringLiteral("b")).toString();
                symmetry.axis = o.value(QStringLiteral("axis")).toString();
                symmetry.apex = o.value(QStringLiteral("apex")).toString();
                for (const QJsonValue &d : o.value(QStringLiteral("dims")).toArray()) {
                    symmetry.dims.append(d.toString());
                }
                symmetries_.push_back(symmetry);
            }
        }
    } catch (const std::exception &) {
    }
}

void NgSketcher::save_symmetries(const std::vector<Symmetry> &all) {
    try {
        QJsonObject whole;
        bool known = false;
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String("cadcat_sketch_symmetry")) {
                known = true;
                whole = QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
        QJsonArray list;
        for (const Symmetry &symmetry : all) {
            list.append(QJsonObject{{QStringLiteral("a"), symmetry.a}, {QStringLiteral("b"), symmetry.b},
                                    {QStringLiteral("axis"), symmetry.axis}, {QStringLiteral("apex"), symmetry.apex},
                                    {QStringLiteral("dims"), QJsonArray::fromStringList(symmetry.dims)}});
        }
        whole.insert(uid_, list);
        const QJsonObject command{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                                  {QStringLiteral("name"), QStringLiteral("cadcat_sketch_symmetry")},
                                  {QStringLiteral("value"), 0},
                                  {QStringLiteral("comment"), QString::fromUtf8(QJsonDocument(whole).toJson(QJsonDocument::Compact))}};
        document_.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
    } catch (const std::exception &) {
    }
}

int NgSketcher::draw_multi(double u, double v, const QJsonValue &first_value, const QJsonValue &here) {
    // 0: more clicks wait, 1: the shape was made, -1: the kernel refused it.
    QJsonObject command{{QStringLiteral("sketch"), uid_}};
    bool ellipse_axes = false;   // an ellipse gets its two axes as construction lines (the handles of its constraints)
    double minor_across = 0.0;
    const auto flag = [&] {
        if (construction_) {
            command.insert(QStringLiteral("construction"), true);
        }
    };
    const double du = u - first_[0];
    const double dv = v - first_[1];
    switch (tool_) {
    case Tool::RectCentered:
        if (std::abs(du) < kTiny || std::abs(dv) < kTiny) {
            return 0;
        }
        command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.rectangle"));
        command.insert(QStringLiteral("mode"), QStringLiteral("center"));
        command.insert(QStringLiteral("center"), first_value);
        command.insert(QStringLiteral("corner"), here);
        flag();
        break;
    case Tool::Hexagon:
        if (std::hypot(du, dv) < kTiny) {
            return 0;
        }
        command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.polygon"));
        command.insert(QStringLiteral("center"), first_value);
        command.insert(QStringLiteral("vertex"), here);
        command.insert(QStringLiteral("sides"), 6);
        flag();
        break;
    case Tool::Spline:
    case Tool::SplineControl:
        if (std::hypot(u - spline_pts_.back().x(), v - spline_pts_.back().y()) >= kTiny) {
            spline_pts_.push_back(QPointF(u, v));
        }
        return 0;
    default: {
        // Three clicks: the second is kept, the third completes the shape.
        if (clicks_ == 1) {
            if (std::hypot(du, dv) < kTiny) {
                return 0;
            }
            second_[0] = u;
            second_[1] = v;
            clicks_ = 2;
            return 0;
        }
        const double ex = second_[0] - first_[0];
        const double ey = second_[1] - first_[1];
        const double length = std::hypot(ex, ey);
        // How far the third click lies from the line through the first two.
        const double across = length < kTiny ? 0.0 : std::abs(ex * (v - first_[1]) - ey * (u - first_[0])) / length;
        if (tool_ == Tool::RectOriented) {
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.rectangle"));
            command.insert(QStringLiteral("mode"), QStringLiteral("three_point"));
            command.insert(QStringLiteral("a"), first_value);
            command.insert(QStringLiteral("b"), pair(second_[0], second_[1]));
            command.insert(QStringLiteral("c"), pair(u, v));
            flag();
        } else if (tool_ == Tool::Circle3) {
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.circle"));
            command.insert(QStringLiteral("mode"), QStringLiteral("three_point"));
            command.insert(QStringLiteral("a"), first_value);
            command.insert(QStringLiteral("b"), pair(second_[0], second_[1]));
            command.insert(QStringLiteral("c"), here);
            flag();
        } else if (tool_ == Tool::ArcCenter) {
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.arc"));
            command.insert(QStringLiteral("mode"), QStringLiteral("center"));
            command.insert(QStringLiteral("center"), first_value);
            command.insert(QStringLiteral("start"), pair(second_[0], second_[1]));
            command.insert(QStringLiteral("end"), pair(u, v));
            flag();
        } else if (tool_ == Tool::Slot) {
            if (across < kTiny) {
                return 0;
            }
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.slot"));
            command.insert(QStringLiteral("mode"), QStringLiteral("center_to_center"));
            command.insert(QStringLiteral("a"), first_value);
            command.insert(QStringLiteral("b"), pair(second_[0], second_[1]));
            command.insert(QStringLiteral("width"), 2.0 * across);   // the third click marks an edge of the slot
        } else if (tool_ == Tool::Ellipse) {
            if (across < kTiny) {
                return 0;
            }
            command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.ellipse"));
            command.insert(QStringLiteral("center"), first_value);
            command.insert(QStringLiteral("major"), pair(second_[0], second_[1]));
            command.insert(QStringLiteral("minor_radius"), across);
            flag();
            ellipse_axes = true;
            minor_across = across;
        } else {
            return 0;
        }
        break;
    }
    }
    QJsonObject result;
    if (!run(json(command), &result)) {
        return -1;
    }
    if (ellipse_axes) {
        // The ellipse alone is hard to hold: its axes are drawn as construction lines kept on it (the centre at the
        // middle of each, the major one ending at its major point, the minor one square to it with an end on the
        // ellipse), so that dimensions and anchors can be put on them.
        const QJsonObject inputs = result.value(QStringLiteral("inputs")).toObject();
        const QString center_id = inputs.value(QStringLiteral("center")).toString();
        const QString major_id = inputs.value(QStringLiteral("major")).toString();
        const QJsonArray made = result.value(QStringLiteral("made")).toArray();
        const QString ellipse_id = made.isEmpty() ? QString() : made.first().toString();
        const double ex = second_[0] - first_[0];
        const double ey = second_[1] - first_[1];
        const double length = std::hypot(ex, ey);
        if (!center_id.isEmpty() && !major_id.isEmpty() && !ellipse_id.isEmpty() && length > kTiny) {
            const auto axis_line = [&](const QJsonValue &start, const QJsonValue &end, QString &line_id, QString &end_id) {
                QJsonObject drawn;
                if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("sketch"), uid_},
                               {QStringLiteral("mode"), QStringLiteral("two_point")}, {QStringLiteral("start"), start},
                               {QStringLiteral("end"), end}, {QStringLiteral("construction"), true}}),
                         &drawn)) {
                    return false;
                }
                const QJsonArray lines = drawn.value(QStringLiteral("made")).toArray();
                line_id = lines.isEmpty() ? QString() : lines.first().toString();
                end_id = drawn.value(QStringLiteral("inputs")).toObject().value(QStringLiteral("end")).toString();
                return !line_id.isEmpty();
            };
            const auto constrain = [&](const QJsonObject &constraint) {
                run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")}, {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("constraint"), constraint}}));
            };
            QString major_line, major_end, minor_line, minor_end;
            if (axis_line(pair(first_[0] - ex, first_[1] - ey), major_id, major_line, major_end)) {
                constrain(QJsonObject{{QStringLiteral("type"), QStringLiteral("midpoint")}, {QStringLiteral("point"), center_id},
                                      {QStringLiteral("curve"), major_line}});
            }
            const double nx = -ey / length;
            const double ny = ex / length;
            if (axis_line(pair(first_[0] - nx * minor_across, first_[1] - ny * minor_across),
                          pair(first_[0] + nx * minor_across, first_[1] + ny * minor_across), minor_line, minor_end)) {
                constrain(QJsonObject{{QStringLiteral("type"), QStringLiteral("midpoint")}, {QStringLiteral("point"), center_id},
                                      {QStringLiteral("curve"), minor_line}});
                if (!major_line.isEmpty()) {
                    constrain(QJsonObject{{QStringLiteral("type"), QStringLiteral("perpendicular")}, {QStringLiteral("a"), major_line},
                                          {QStringLiteral("b"), minor_line}});
                }
                if (!minor_end.isEmpty()) {
                    constrain(QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")}, {QStringLiteral("point"), minor_end},
                                          {QStringLiteral("entity"), ellipse_id}});
                }
            }
        }
    }
    return 1;
}

void NgSketcher::finish_spline() {
    const QVector<QPointF> points = spline_pts_;
    const QStringList ids = spline_ids_;
    const bool by_control = tool_ == Tool::SplineControl;
    cancel_in_flight();
    if (points.size() < 2 || !active_) {
        draw_selection();
        return;
    }
    QJsonArray list;
    for (int i = 0; i < points.size(); ++i) {
        // A click on a point of the sketch joins the spline to it.
        if (i < ids.size() && !ids[i].isEmpty()) {
            list.append(ids[i]);
        } else {
            list.append(pair(points[i].x(), points[i].y()));
        }
    }
    QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.spline")}, {QStringLiteral("sketch"), uid_},
                        {QStringLiteral("points"), list}};
    if (by_control) {
        command.insert(QStringLiteral("degree"), static_cast<int>(std::min<qsizetype>(3, points.size() - 1)));
    }
    if (construction_) {
        command.insert(QStringLiteral("construction"), true);
    }
    if (run(json(command))) {
        reload();
        anchor_at_origin();
        emit changed();
    }
}

void NgSketcher::rename_dimension(const QString &dimension_id) {
    for (const Dim &dim : dims_) {
        if (dim.id != dimension_id) {
            continue;
        }
        if (dim.name.isEmpty()) {
            emit status(QCoreApplication::translate("cadcat", "This dimension has no parameter to name"));
            return;
        }
        const QString old_name = dim.name;
        bool ok = false;
        const QString name = QInputDialog::getText(surface_.widget(), QCoreApplication::translate("cadcat", "Rename dimension"),
                                                   QCoreApplication::translate("cadcat", "Name (other values can use it):"), QLineEdit::Normal, old_name, &ok)
                                 .trimmed();
        if (!ok || name.isEmpty() || name == old_name) {
            return;
        }
        try {
            document_.command(json({{QStringLiteral("cmd"), QStringLiteral("rename_parameter")},
                                    {QStringLiteral("name"), old_name}, {QStringLiteral("new_name"), name}}).toStdString());
        } catch (const KernelError &failure) {
            emit error(QString::fromStdString(failure.what()));
            return;
        }
        reload();
        emit changed();
        return;
    }
}

void NgSketcher::edit_dimension_expression(const QString &dimension_id) {
    for (const Dim &dim : dims_) {
        if (dim.id != dimension_id) {
            continue;
        }
        bool ok = false;
        const QString text = QInputDialog::getText(surface_.widget(), QCoreApplication::translate("cadcat", "Dimension value"),
                                                   QCoreApplication::translate("cadcat", "A value or an expression (d1 * 2, another dimension's name):"),
                                                   QLineEdit::Normal, dim.expression, &ok)
                                 .trimmed();
        if (!ok || text.isEmpty() || text == dim.expression) {
            return;
        }
        if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_dimension")}, {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("dimension"), dimension_id}, {QStringLiteral("value"), text}}))) {
            reload();
            emit changed();
        }
        return;
    }
}

// A radius dimension becomes a diameter one (or the other way round): the same size, so the value is doubled or halved. The kernel keeps no
// switch for the kind, so the dimension is taken off and put on again in the other kind; a value that is a parameter's expression or that
// another dimension follows is left alone (it would change meaning).
void NgSketcher::switch_round_dimension(const QString &dimension_id, const QString &type) {
    for (const Dim &dim : dims_) {
        if (dim.id != dimension_id) {
            continue;
        }
        if (dim.type == type || dim.curve.isEmpty()) {
            return;
        }
        if (dim.driven || dim.follower) {
            emit status(QCoreApplication::translate("cadcat", "A reference dimension or one that follows another is not switched: change the one it follows"));
            return;
        }
        const double value = type == QLatin1String("diameter") ? dim.value * 2.0 : dim.value / 2.0;
        const QString curve = dim.curve;
        if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("items"), QJsonArray{dimension_id}}}))) {
            return;
        }
        if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("curve"), curve}}},
                       {QStringLiteral("value"), value}}))) {
            emit status(QCoreApplication::translate("cadcat", "The dimension could not be written as a %1: it is taken off").arg(type));
        }
        reload();
        emit changed();
        return;
    }
}

void NgSketcher::detach_dimension(const QString &dimension_id) {
    // The kernel changes a shared parameter for every dimension that uses it, so a following dimension is taken off and
    // made again with the value it has: it gets a parameter of its own.
    const Dim *found = nullptr;
    for (const Dim &dim : dims_) {
        if (dim.id == dimension_id) {
            found = &dim;
        }
    }
    if (found == nullptr || !found->follower) {
        return;
    }
    const Dim dim = *found;
    QJsonObject what{{QStringLiteral("type"), dim.type}};
    if (dim.type == QLatin1String("length")) {
        what.insert(QStringLiteral("line"), dim.line);
    } else if (dim.type == QLatin1String("radius") || dim.type == QLatin1String("diameter")) {
        what.insert(QStringLiteral("curve"), dim.curve);
    } else if (dim.type == QLatin1String("point_line_distance")) {
        what.insert(QStringLiteral("point"), dim.point);
        what.insert(QStringLiteral("line"), dim.line);
    } else if (dim.type == QLatin1String("distance") || dim.type == QLatin1String("horizontal_distance")
               || dim.type == QLatin1String("vertical_distance") || dim.type == QLatin1String("line_distance")
               || dim.type == QLatin1String("angle")) {
        what.insert(QStringLiteral("a"), dim.a);
        what.insert(QStringLiteral("b"), dim.b);
        if (dim.is_signed) {
            what.insert(QStringLiteral("signed"), true);
        }
        if (dim.type == QLatin1String("angle") && dim.has_sides) {
            what.insert(QStringLiteral("reverse_a"), dim.reverse_a);
            what.insert(QStringLiteral("reverse_b"), dim.reverse_b);
        }
    } else {
        emit status(QCoreApplication::translate("cadcat", "This kind of dimension cannot be taken off its parameter here"));
        return;
    }
    const double value = std::abs(dim.value);
    const int depth = undo_depth();
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("items"), QJsonArray{dimension_id}}}))) {
        return;
    }
    run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), uid_},
              {QStringLiteral("dimension"), what}, {QStringLiteral("value"), value}}));
    merge_undo_since(depth, QStringLiteral("Remove dependency"));
    reload();
    emit changed();
}

namespace {

// What Ctrl+C took last, for a paste into another sketch (a drawing's sheet into a part's sketch).
struct SharedCopy {
    QJsonObject fragment;
    QString source;
};
SharedCopy shared_copy;

}   // namespace

QString NgSketcher::copy_key() const {
    return QString::number(reinterpret_cast<quintptr>(this)) + QLatin1Char('/') + QString::number(instance_) + QLatin1Char('/') + uid_;
}

void NgSketcher::copy_selection() {
    if (!active_ || (selection_.empty() && text_selected_.isEmpty() && window_texts_.isEmpty())) {
        emit status(QCoreApplication::translate("cadcat", "Copy: pick the elements with Select first"));
        return;
    }
    clipboard_.clear();
    for (const Pick &pick : selection_) {
        clipboard_.append(pick.id);
    }
    // The picked text, and the texts a window took with the rest.
    if (!text_selected_.isEmpty()) {
        clipboard_.append(text_selected_);
    }
    for (const QString &id : window_texts_) {
        if (!clipboard_.contains(id)) {
            clipboard_.append(id);
        }
    }
    paste_count_ = 0;
    static int copies = 0;
    instance_ = ++copies;   // (a sketcher made later never passes for this one)
    shared_copy = SharedCopy();
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(document_.query(
            json({{QStringLiteral("query"), QStringLiteral("sketch_fragment")}, {QStringLiteral("sketch"), uid_},
                  {QStringLiteral("items"), QJsonArray::fromStringList(clipboard_)}}).toStdString()))).object();
        shared_copy = {answer.value(QStringLiteral("fragment")).toObject(), copy_key()};
    } catch (const std::exception &e) {
        emit status(QString::fromUtf8(e.what()));
    }
    emit status(QCoreApplication::translate("cadcat", "%1 element(s) copied").arg(clipboard_.size()));
}

void NgSketcher::paste_at_mouse() {
    double u = 0, v = 0;
    if (surface_.mouse_at(u, v)) {   // (else where it was last seen)
        has_cursor_ = true;
        cursor_[0] = u;
        cursor_[1] = v;
    }
    paste_selection();
}

bool NgSketcher::something_copied() {
    return !shared_copy.fragment.isEmpty();
}

bool NgSketcher::can_paste() const {
    return !shared_copy.fragment.isEmpty() || !clipboard_.isEmpty();
}

void NgSketcher::paste_selection() {
    // Copied elsewhere: the elements come with their shape and constraints, at the mouse.
    if (active_ && !shared_copy.fragment.isEmpty() && (shared_copy.source != copy_key() || has_cursor_)) {
        QJsonObject result;
        if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.paste")}, {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("fragment"), shared_copy.fragment},
                       {QStringLiteral("at"), pair(has_cursor_ ? cursor_[0] : 0.0, has_cursor_ ? cursor_[1] : 0.0)}}), &result)) {
            return;
        }
        QStringList made;
        for (const QJsonValue &value : result.value(QStringLiteral("made")).toArray()) {
            made.append(value.toString());
        }
        reload();
        emit changed();
        select_items(made);
        emit status(QCoreApplication::translate("cadcat", "Pasted"));
        return;
    }
    if (!active_ || clipboard_.isEmpty()) {
        emit status(QCoreApplication::translate("cadcat", "Paste: nothing copied (pick elements, then Ctrl+C)"));
        return;
    }
    QJsonArray entities;
    for (const QString &id : clipboard_) {
        if (point_by_id(id) != nullptr || curve_by_id(id) != nullptr) {
            entities.append(id);
        }
    }
    if (entities.isEmpty()) {
        emit status(QCoreApplication::translate("cadcat", "Paste: the copied elements are gone"));
        return;
    }
    ++paste_count_;
    const double step = 20 * surface_.sketch_scale() * paste_count_;
    QJsonObject result;
    if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.move")}, {QStringLiteral("sketch"), uid_},
                   {QStringLiteral("entities"), entities}, {QStringLiteral("by"), pair(step, -step)},
                   {QStringLiteral("copy"), true}}), &result)) {
        return;
    }
    QStringList made;
    for (const QJsonValue &value : result.value(QStringLiteral("made")).toArray()) {
        made.append(value.toString());
    }
    reload();
    emit changed();
    select_items(made);   // the copies are picked: Translate, Rotate or a drag go on from there
    QStringList all;
    for (const Pick &p : selection_) {
        all.append(p.id);
    }
    emit items_picked(all);
}

bool NgSketcher::edit_pattern(const QString &pattern_id) {
    for (const ConnectRow &connect : connects_) {
        if (connect.spline != pattern_id) {
            continue;
        }
        if (!active_) {
            return false;
        }
        const ConnectRow copy = connect;
        cancel_in_flight();
        tool_ = Tool::Connect;
        connecting_ = true;
        open_connect_dialog(&copy);
        return true;
    }
    for (const OffsetRow &offset : offsets_) {
        if (offset.id != pattern_id) {
            continue;
        }
        if (!active_) {
            return false;
        }
        const OffsetRow copy = offset;
        cancel_in_flight();
        select_items(copy.curves);
        tool_ = Tool::Offset;
        offsetting_ = true;
        open_offset_dialog(&copy);
        return true;
    }
    for (const Pattern &pattern : patterns_) {
        if (pattern.id != pattern_id) {
            continue;
        }
        if (!active_) {
            return false;
        }
        const Pattern copy = pattern;   // the sketch is read again by what follows
        cancel_in_flight();
        select_items(copy.entities);   // the originals are what the preview copies
        if (copy.circular) {
            tool_ = Tool::Rotate;
            rotating_ = true;
            open_rotate_dialog(&copy);
            rotate_update();
            return true;
        }
        tool_ = Tool::Translate;
        translating_ = true;
        open_translate_dialog(&copy);
        translate_update();
        return true;
    }
    return false;
}

void NgSketcher::translate_selection() {
    if (!active_ || selection_.empty()) {
        emit status(QCoreApplication::translate("cadcat", "Translate: pick the elements with Select first"));
        return;
    }
    cancel_in_flight();
    tool_ = Tool::Translate;   // the picks stay: they are what moves
    translating_ = true;
    open_translate_dialog(nullptr);
    translate_update();
}

void NgSketcher::open_translate_dialog(const Pattern *edit) {
    translate_editing_ = edit != nullptr ? edit->id : QString();
    translate_dialog_ = new QDialog(surface_.widget(), Qt::Tool);
    translate_dialog_->setWindowTitle(edit != nullptr ? QCoreApplication::translate("cadcat", "Pattern Definition") : QCoreApplication::translate("cadcat", "Translation Definition"));
    auto *layout = new QVBoxLayout(translate_dialog_);

    auto *mode_box = new QGroupBox(QCoreApplication::translate("cadcat", "Mode"), translate_dialog_);
    auto *mode_layout = new QVBoxLayout(mode_box);
    translate_duplicate_ = new QCheckBox(QCoreApplication::translate("cadcat", "Duplicate mode (copies; off: the elements move)"), mode_box);
    translate_duplicate_->setChecked(true);
    translate_linked_ = new QCheckBox(QCoreApplication::translate("cadcat", "Linked: an array that follows its originals"), mode_box);
    translate_linked_->setChecked(true);   // an array that can be edited again
    translate_keep_ = new QCheckBox(QCoreApplication::translate("cadcat", "Keep internal constraints of the copies"), mode_box);
    translate_keep_->setChecked(true);
    mode_layout->addWidget(translate_duplicate_);
    mode_layout->addWidget(translate_linked_);
    mode_layout->addWidget(translate_keep_);
    layout->addWidget(mode_box);

    for (int d = 0; d < 2; ++d) {
        TranslateDir &dir = translate_dir_[d];
        dir = TranslateDir();
        if (d == 1) {
            dir.ux = 0;
            dir.uy = 1;
        }
        dir.box = new QGroupBox(d == 0 ? QCoreApplication::translate("cadcat", "Direction 1") : QCoreApplication::translate("cadcat", "Direction 2"), translate_dialog_);
        if (d == 1) {
            dir.box->setCheckable(true);
            dir.box->setChecked(false);
        }
        auto *form = new QFormLayout(dir.box);
        dir.mode = new QComboBox(dir.box);
        dir.mode->addItems({QCoreApplication::translate("cadcat", "Horizontal"), QCoreApplication::translate("cadcat", "Vertical"), QCoreApplication::translate("cadcat", "Along a line (click it)"),
                            QCoreApplication::translate("cadcat", "Between two points (click them)")});
        dir.mode->setCurrentIndex(d);
        form->addRow(QCoreApplication::translate("cadcat", "Direction:"), dir.mode);
        dir.count = new QSpinBox(dir.box);
        dir.count->setRange(1, 999);
        dir.count->setValue(1);
        form->addRow(QCoreApplication::translate("cadcat", "Instance(s):"), dir.count);
        dir.length = new QDoubleSpinBox(dir.box);
        dir.length->setRange(-1.0e7, 1.0e7);   // a negative length goes the other way
        dir.length->setDecimals(3);
        dir.length->setValue(10.0);
        dir.length->setSuffix(QStringLiteral(" mm"));
        auto *row = new QWidget(dir.box);
        auto *row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->addWidget(dir.length, 1);
        auto *pick = new QPushButton(QCoreApplication::translate("cadcat", "Dimension..."), row);
        pick->setToolTip(QCoreApplication::translate("cadcat", "Take the length from a dimension (a linked array follows it)"));
        row_layout->addWidget(pick);
        form->addRow(QCoreApplication::translate("cadcat", "Length:"), row);
        layout->addWidget(dir.box);

        connect(pick, &QPushButton::clicked, this, [this, d] {
            translate_pick_dir_ = d;
            translate_pick_kind_ = 2;
            emit status(QCoreApplication::translate("cadcat", "Translate: click the value of a dimension"));
        });
        connect(dir.mode, &QComboBox::currentIndexChanged, this, [this, d](int index) {
            TranslateDir &dir = translate_dir_[d];
            translate_pick_dir_ = d;
            if (index == 0 || index == 1) {
                dir.ux = index == 0 ? 1 : 0;
                dir.uy = index == 0 ? 0 : 1;
                translate_pick_kind_ = 0;
                translate_update();
            } else if (index == 2) {
                translate_pick_kind_ = 1;
                emit status(QCoreApplication::translate("cadcat", "Translate: click a line for the direction"));
            } else {
                translate_pick_kind_ = 3;
                emit status(QCoreApplication::translate("cadcat", "Translate: click the first point, then the second"));
            }
        });
        connect(dir.length, &QDoubleSpinBox::valueChanged, this, [this, d](double) {
            translate_dir_[d].dim_name.clear();   // a typed length no longer follows a dimension
            translate_update();
        });
        connect(dir.count, &QSpinBox::valueChanged, this, [this](int) { translate_update(); });
        if (d == 1) {
            connect(dir.box, &QGroupBox::toggled, this, [this](bool) { translate_update(); });
        }
    }
    connect(translate_duplicate_, &QCheckBox::toggled, this, [this](bool on) {
        translate_linked_->setEnabled(on);
        translate_keep_->setEnabled(on);
        translate_update();
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, translate_dialog_);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { translate_apply(); });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        translate_close();
        show();
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
    });
    if (edit != nullptr) {
        translate_duplicate_->setChecked(true);
        translate_linked_->setChecked(true);
        translate_duplicate_->setEnabled(false);   // it is an array: the kind does not change here
        translate_linked_->setEnabled(false);
        translate_keep_->setEnabled(false);
        for (int d = 0; d < 2; ++d) {
            TranslateDir &dir = translate_dir_[d];
            if (d == 1 && edit->count[1] <= 1) {
                continue;
            }
            double ux = d == 0 ? edit->dir1[0] : edit->dir2[0];
            double uy = d == 0 ? edit->dir1[1] : edit->dir2[1];
            const QJsonObject info = edit->values.at(d).toObject();
            const double value = info.value(QStringLiteral("value")).toDouble(10.0);
            dir.ux = ux;
            dir.uy = uy;
            dir.mode->blockSignals(true);
            dir.mode->setCurrentIndex(std::abs(uy) < 1e-9 && ux > 0 ? 0 : std::abs(ux) < 1e-9 && uy > 0 ? 1 : 2);
            dir.mode->blockSignals(false);
            dir.count->blockSignals(true);
            dir.count->setValue(std::max(1, edit->count[d] - 1));
            dir.count->blockSignals(false);
            dir.length->blockSignals(true);
            dir.length->setValue(value);
            dir.length->blockSignals(false);
            if (edit->spacing.at(d).isString()) {
                dir.dim_name = edit->spacing.at(d).toString();   // the spacing follows this parameter
            }
            if (d == 1) {
                dir.box->setChecked(true);
            }
        }
    }
    translate_dialog_->show();
}

std::vector<std::array<double, 2>> NgSketcher::translate_offsets() const {
    // Where the copies go (duplicate mode: a row, or a grid with the second direction), or the one place the elements move to.
    std::vector<std::array<double, 2>> offsets;
    if (translate_dialog_ == nullptr) {
        return offsets;
    }
    const TranslateDir &d1 = translate_dir_[0];
    const TranslateDir &d2 = translate_dir_[1];
    const bool second = d2.box->isChecked();
    const double l1 = d1.length->value();
    const double l2 = second ? d2.length->value() : 0.0;
    if (!translate_duplicate_->isChecked()) {
        offsets.push_back({d1.ux * l1 + (second ? d2.ux * l2 : 0.0), d1.uy * l1 + (second ? d2.uy * l2 : 0.0)});
        return offsets;
    }
    const int c1 = d1.count->value();
    const int c2 = second ? d2.count->value() : 0;
    for (int i = 0; i <= c1; ++i) {
        for (int j = 0; j <= c2; ++j) {
            if (i == 0 && j == 0) {
                continue;   // the originals
            }
            offsets.push_back({d1.ux * l1 * i + d2.ux * l2 * j, d1.uy * l1 * i + d2.uy * l2 * j});
        }
    }
    return offsets;
}

void NgSketcher::translate_update() {
    if (!translating_ || translate_dialog_ == nullptr) {
        return;
    }
    std::vector<NgSketchCurve> preview;
    for (const std::array<double, 2> &offset : translate_offsets()) {
        for (const Pick &pick : selection_) {
            const Curve *curve = pick.point ? nullptr : curve_by_id(pick.id);
            if (curve == nullptr) {
                continue;
            }
            NgSketchCurve moved;
            moved.kind = curve->kind;
            moved.a[0] = curve->a[0] + offset[0];
            moved.a[1] = curve->a[1] + offset[1];
            moved.b[0] = curve->b[0] + offset[0];
            moved.b[1] = curve->b[1] + offset[1];
            moved.radius = curve->radius;
            moved.start_angle = curve->start_angle;
            moved.end_angle = curve->end_angle;
            moved.poly = curve->poly;
            for (std::array<double, 2> &point : moved.poly) {
                point[0] += offset[0];
                point[1] += offset[1];
            }
            moved.color = SketchHover;
            preview.push_back(moved);
        }
    }
    command_preview_ = preview;
    show();
}

void NgSketcher::translate_pick_click(double u, double v) {
    TranslateDir &dir = translate_dir_[translate_pick_dir_];
    if (translate_pick_kind_ == 1) {
        const Curve *line = curve_near(u, v);
        if (line != nullptr && line->kind == NgSketchCurve::Kind::Line) {
            const double dx = line->b[0] - line->a[0];
            const double dy = line->b[1] - line->a[1];
            const double length = std::hypot(dx, dy);
            if (length > kTiny) {
                dir.ux = dx / length;
                dir.uy = dy / length;
                translate_pick_kind_ = 0;
                translate_update();
            }
        }
    } else if (translate_pick_kind_ == 2) {
        const DimHit *best = nullptr;
        double best_distance = 30 * surface_.sketch_scale();
        for (const DimHit &hit : dim_hits_) {
            const double distance = std::hypot(hit.u - u, hit.v - v);
            if (!hit.sign && distance <= best_distance) {
                best_distance = distance;
                best = &hit;
            }
        }
        if (best != nullptr) {
            QString name;
            bool angle = false;
            for (const Dim &dim : dims_) {
                if (dim.id == best->id) {
                    name = dim.name;
                    angle = dim.type == QLatin1String("angle");
                }
            }
            if (angle) {
                emit status(QCoreApplication::translate("cadcat", "Translate: an angle is not a length"));
                return;
            }
            translate_pick_kind_ = 0;
            dir.length->blockSignals(true);
            dir.length->setValue(std::abs(best->value));
            dir.length->blockSignals(false);
            dir.dim_name = name;   // a linked array follows this dimension
            translate_update();
        }
    } else if (translate_pick_kind_ == 3 || translate_pick_kind_ == 4) {
        const Point *point = point_near(u, v);
        if (point == nullptr) {
            return;
        }
        if (translate_pick_kind_ == 3) {
            translate_p1_[0] = point->u;
            translate_p1_[1] = point->v;
            translate_pick_kind_ = 4;
            emit status(QCoreApplication::translate("cadcat", "Translate: click the second point"));
            return;
        }
        const double dx = point->u - translate_p1_[0];
        const double dy = point->v - translate_p1_[1];
        const double length = std::hypot(dx, dy);
        if (length > kTiny) {
            dir.ux = dx / length;
            dir.uy = dy / length;
            dir.length->blockSignals(true);
            dir.length->setValue(length);
            dir.length->blockSignals(false);
            dir.dim_name.clear();
            translate_pick_kind_ = 0;
            translate_update();
        }
    }
}

void NgSketcher::translate_apply() {
    const std::vector<std::array<double, 2>> offsets = translate_offsets();
    if (offsets.empty()) {
        return;
    }
    const bool duplicate = translate_duplicate_->isChecked();
    const bool linked = duplicate && translate_linked_->isChecked();
    const bool keep = translate_keep_->isChecked();
    const TranslateDir d1 = translate_dir_[0];
    const TranslateDir d2 = translate_dir_[1];
    const bool second = d2.box->isChecked();
    QJsonArray entities;
    for (const Pick &pick : selection_) {
        entities.append(pick.id);
    }
    const QString editing = translate_editing_;
    translate_close();
    if (!editing.isEmpty()) {
        // An array that is edited: the kernel changes it and the copies follow.
        const auto spacing = [](const TranslateDir &dir) -> QJsonValue {
            return dir.dim_name.isEmpty() ? QJsonValue(dir.length->value()) : QJsonValue(dir.dim_name);
        };
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.edit_pattern")}, {QStringLiteral("sketch"), uid_},
                            {QStringLiteral("pattern"), editing},
                            {QStringLiteral("direction"), pair(d1.ux, d1.uy)},
                            {QStringLiteral("count"), QJsonArray{d1.count->value() + 1, second ? d2.count->value() + 1 : 1}},
                            {QStringLiteral("spacing"), QJsonArray{spacing(d1), second ? spacing(d2) : spacing(d1)}},
                            {QStringLiteral("direction2"), second ? QJsonValue(pair(d2.ux, d2.uy)) : QJsonValue(QJsonValue::Null)}};
        if (run(json(command))) {
            reload();
            emit changed();
        }
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
        return;
    }
    const int depth = undo_depth();
    bool done = true;
    QSet<QString> made;
    if (linked) {
        // The kernel's rectangular pattern: the copies follow the originals, and a spacing named after a dimension follows it.
        const auto spacing = [](const TranslateDir &dir) -> QJsonValue {
            return dir.dim_name.isEmpty() ? QJsonValue(dir.length->value()) : QJsonValue(dir.dim_name);
        };
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.rectangular_pattern")}, {QStringLiteral("sketch"), uid_},
                            {QStringLiteral("entities"), entities},
                            {QStringLiteral("direction"), pair(d1.ux, d1.uy)},
                            {QStringLiteral("count"), QJsonArray{d1.count->value() + 1, second ? d2.count->value() + 1 : 1}},
                            {QStringLiteral("spacing"), QJsonArray{spacing(d1), second ? spacing(d2) : spacing(d1)}}};
        if (second) {
            command.insert(QStringLiteral("direction2"), pair(d2.ux, d2.uy));
        }
        done = run(json(command));
    } else {
        for (const std::array<double, 2> &offset : offsets) {
            if (!done) {
                break;
            }
            QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.move")}, {QStringLiteral("sketch"), uid_},
                                {QStringLiteral("entities"), entities}, {QStringLiteral("by"), pair(offset[0], offset[1])}};
            if (duplicate) {
                command.insert(QStringLiteral("copy"), true);
            }
            QJsonObject result;
            done = run(json(command), &result);
            for (const QJsonValue &value : result.value(QStringLiteral("made")).toArray()) {
                made.insert(value.toString());
            }
        }
        if (done && duplicate && !keep && !made.isEmpty()) {
            // Geometry only: what holds the copies among themselves (constraints and dimensions) is taken off again.
            const QJsonObject sketch = read_sketch();
            static const QRegularExpression entity_id(QStringLiteral("^[pc][0-9]+$"));
            QJsonArray loose;
            for (const char *key : {"constraints", "dimensions"}) {
                for (const QJsonValue &value : sketch.value(QLatin1String(key)).toArray()) {
                    const QJsonObject row = value.toObject();
                    bool any = false;
                    bool all = true;
                    for (auto it = row.constBegin(); it != row.constEnd(); ++it) {
                        if (it.key() == QLatin1String("id") || !it.value().isString() || !entity_id.match(it.value().toString()).hasMatch()) {
                            continue;
                        }
                        any = true;
                        all = all && made.contains(it.value().toString());
                    }
                    if (any && all) {
                        loose.append(row.value(QStringLiteral("id")).toString());
                    }
                }
            }
            if (!loose.isEmpty()) {
                run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("items"), loose}}));
            }
        }
    }
    merge_undo_since(depth, QStringLiteral("Translation"));
    reload();
    emit changed();
    set_tool(Tool::Select);
    emit tool_changed(static_cast<int>(Tool::Select));
}

void NgSketcher::translate_close() {
    command_preview_.clear();
    translating_ = false;
    translate_editing_.clear();
    translate_pick_kind_ = 0;
    if (translate_dialog_ != nullptr) {
        translate_dialog_->hide();
        translate_dialog_->deleteLater();
        translate_dialog_ = nullptr;
    }
}

void NgSketcher::rotate_selection() {
    if (!active_ || selection_.empty()) {
        emit status(QCoreApplication::translate("cadcat", "Rotate: pick the elements with Select first"));
        return;
    }
    cancel_in_flight();
    tool_ = Tool::Rotate;   // the picks stay: they are what turns
    rotating_ = true;
    open_rotate_dialog(nullptr);
    rotate_update();
}

void NgSketcher::open_rotate_dialog(const Pattern *edit) {
    rotate_editing_ = edit != nullptr ? edit->id : QString();
    rotate_center_id_.clear();
    rotate_dialog_ = new QDialog(surface_.widget(), Qt::Tool);
    rotate_dialog_->setWindowTitle(edit != nullptr ? QCoreApplication::translate("cadcat", "Pattern Definition") : QCoreApplication::translate("cadcat", "Rotation Definition"));
    auto *layout = new QVBoxLayout(rotate_dialog_);
    auto *mode_box = new QGroupBox(QCoreApplication::translate("cadcat", "Duplicate"), rotate_dialog_);
    auto *mode_layout = new QFormLayout(mode_box);
    rotate_count_ = new QSpinBox(mode_box);
    rotate_count_->setRange(1, 999);
    rotate_count_->setValue(1);
    mode_layout->addRow(QCoreApplication::translate("cadcat", "Instance(s):"), rotate_count_);
    rotate_duplicate_ = new QCheckBox(QCoreApplication::translate("cadcat", "Duplicate mode (copies; off: the elements turn)"), mode_box);
    rotate_duplicate_->setChecked(true);
    rotate_linked_ = new QCheckBox(QCoreApplication::translate("cadcat", "Linked: a pattern that follows its originals"), mode_box);
    rotate_linked_->setChecked(true);
    rotate_keep_ = new QCheckBox(QCoreApplication::translate("cadcat", "Keep internal constraints of the copies"), mode_box);
    rotate_keep_->setChecked(true);
    mode_layout->addRow(rotate_duplicate_);
    mode_layout->addRow(rotate_linked_);
    mode_layout->addRow(rotate_keep_);
    layout->addWidget(mode_box);

    auto *angle_box = new QGroupBox(QCoreApplication::translate("cadcat", "Angle"), rotate_dialog_);
    auto *angle_layout = new QFormLayout(angle_box);
    rotate_angle_ = new QDoubleSpinBox(angle_box);
    rotate_angle_->setRange(-36000.0, 36000.0);
    rotate_angle_->setDecimals(3);
    rotate_angle_->setSuffix(QStringLiteral(" deg"));
    rotate_angle_->setValue(90.0);
    angle_layout->addRow(QCoreApplication::translate("cadcat", "Value:"), rotate_angle_);
    rotate_split_ = new QCheckBox(QCoreApplication::translate("cadcat", "Share out over 360 degrees"), angle_box);
    angle_layout->addRow(rotate_split_);
    layout->addWidget(angle_box);

    auto *center_box = new QGroupBox(QCoreApplication::translate("cadcat", "Center"), rotate_dialog_);
    auto *center_layout = new QHBoxLayout(center_box);
    rotate_center_text_ = new QLineEdit(center_box);
    rotate_center_text_->setReadOnly(true);
    rotate_center_text_->setPlaceholderText(QCoreApplication::translate("cadcat", "click a point of the sketch"));
    center_layout->addWidget(rotate_center_text_, 1);
    auto *pick = new QPushButton(QCoreApplication::translate("cadcat", "Pick..."), center_box);
    center_layout->addWidget(pick);
    layout->addWidget(center_box);
    connect(pick, &QPushButton::clicked, this, [this] { emit status(QCoreApplication::translate("cadcat", "Rotate: click a point of the sketch (or the origin) as the centre")); });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, rotate_dialog_);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { rotate_apply(); });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        rotate_close();
        show();
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
    });
    connect(rotate_angle_, &QDoubleSpinBox::valueChanged, this, [this](double) { rotate_update(); });
    connect(rotate_count_, &QSpinBox::valueChanged, this, [this](int) { rotate_update(); });
    connect(rotate_split_, &QCheckBox::toggled, this, [this](bool) { rotate_update(); });
    connect(rotate_duplicate_, &QCheckBox::toggled, this, [this](bool on) {
        rotate_linked_->setEnabled(on);
        rotate_keep_->setEnabled(on);
        rotate_count_->setEnabled(on);
        rotate_update();
    });
    if (edit != nullptr) {
        rotate_duplicate_->setEnabled(false);
        rotate_linked_->setEnabled(false);
        rotate_keep_->setEnabled(false);
        rotate_count_->setValue(std::max(1, edit->count[0] - 1));
        const double total = edit->angle * 180.0 / 3.14159265358979323846;
        if (std::abs(std::abs(total) - 360.0) < 1e-6) {
            rotate_split_->setChecked(true);
        } else {
            rotate_angle_->setValue(total / std::max(1, edit->count[0] - 1));   // each step
        }
        rotate_center_id_ = edit->center;
        rotate_center_text_->setText(edit->center);
    }
    rotate_dialog_->show();
    if (edit == nullptr) {
        emit status(QCoreApplication::translate("cadcat", "Rotate: click a point of the sketch (or the origin) as the centre"));
    }
}

double NgSketcher::rotate_step() const {
    // The angle between two instances: the one typed, or a full turn shared among the originals and the copies.
    if (rotate_dialog_ == nullptr) {
        return 0.0;
    }
    return rotate_split_->isChecked() ? 360.0 / (rotate_count_->value() + 1) : rotate_angle_->value();
}

void NgSketcher::rotate_update() {
    if (!rotating_ || rotate_dialog_ == nullptr) {
        return;
    }
    rotate_angle_->setEnabled(!rotate_split_->isChecked());
    if (rotate_split_->isChecked()) {
        rotate_angle_->blockSignals(true);
        rotate_angle_->setValue(360.0 / (rotate_count_->value() + 1));   // shown greyed
        rotate_angle_->blockSignals(false);
    }
    std::vector<NgSketchCurve> preview;
    const Point *center = rotate_center_id_.isEmpty() ? nullptr : point_by_id(rotate_center_id_);
    if (center != nullptr) {
        const int copies = rotate_duplicate_->isChecked() ? rotate_count_->value() : 1;
        const double step = rotate_step() * 3.14159265358979323846 / 180.0;
        for (int k = 1; k <= copies; ++k) {
            const double theta = rotate_duplicate_->isChecked() ? step * k : step;
            const double c = std::cos(theta);
            const double s = std::sin(theta);
            const auto turn = [&](double x, double y, double &ox, double &oy) {
                ox = center->u + (x - center->u) * c - (y - center->v) * s;
                oy = center->v + (x - center->u) * s + (y - center->v) * c;
            };
            for (const Pick &pick : selection_) {
                const Curve *curve = pick.point ? nullptr : curve_by_id(pick.id);
                if (curve == nullptr) {
                    continue;
                }
                NgSketchCurve moved;
                moved.kind = curve->kind;
                turn(curve->a[0], curve->a[1], moved.a[0], moved.a[1]);
                turn(curve->b[0], curve->b[1], moved.b[0], moved.b[1]);
                moved.radius = curve->radius;
                moved.start_angle = curve->start_angle + theta;
                moved.end_angle = curve->end_angle + theta;
                moved.poly = curve->poly;
                for (std::array<double, 2> &point : moved.poly) {
                    double ox = 0, oy = 0;
                    turn(point[0], point[1], ox, oy);
                    point[0] = ox;
                    point[1] = oy;
                }
                moved.color = SketchHover;
                preview.push_back(moved);
            }
        }
    }
    command_preview_ = preview;
    show();
}

void NgSketcher::rotate_pick_click(double u, double v) {
    // The centre is an element of the sketch: a point, or the origin.
    QString id;
    if (const Point *point = point_near(u, v)) {
        id = point->id;
    } else if (std::hypot(u, v) <= reach()) {
        id = ensure_origin();
    }
    if (id.isEmpty() || rotate_dialog_ == nullptr) {
        return;
    }
    rotate_center_id_ = id;
    rotate_center_text_->setText(id == origin_id_ ? QCoreApplication::translate("cadcat", "Origin") : id);
    rotate_update();
}

void NgSketcher::drop_inner_constraints(const QSet<QString> &made) {
    // Geometry only: what holds the copies among themselves (constraints and dimensions) is taken off again.
    if (made.isEmpty()) {
        return;
    }
    const QJsonObject sketch = read_sketch();
    static const QRegularExpression entity_id(QStringLiteral("^[pc][0-9]+$"));
    QJsonArray loose;
    for (const char *key : {"constraints", "dimensions"}) {
        for (const QJsonValue &value : sketch.value(QLatin1String(key)).toArray()) {
            const QJsonObject row = value.toObject();
            bool any = false;
            bool all = true;
            for (auto it = row.constBegin(); it != row.constEnd(); ++it) {
                if (it.key() == QLatin1String("id") || !it.value().isString() || !entity_id.match(it.value().toString()).hasMatch()) {
                    continue;
                }
                any = true;
                all = all && made.contains(it.value().toString());
            }
            if (any && all) {
                loose.append(row.value(QStringLiteral("id")).toString());
            }
        }
    }
    if (!loose.isEmpty()) {
        run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_}, {QStringLiteral("items"), loose}}));
    }
}

void NgSketcher::rotate_apply() {
    if (rotate_center_id_.isEmpty()) {
        emit status(QCoreApplication::translate("cadcat", "Rotate: choose the centre first (click a point of the sketch)"));
        return;
    }
    const bool duplicate = rotate_duplicate_->isChecked();
    const bool linked = duplicate && rotate_linked_->isChecked();
    const bool keep = rotate_keep_->isChecked();
    const int instances = rotate_count_->value();
    const double step = rotate_step();
    const bool split = rotate_split_->isChecked();
    const QString center = rotate_center_id_;
    const QString editing = rotate_editing_;
    QJsonArray entities;
    for (const Pick &pick : selection_) {
        entities.append(pick.id);
    }
    rotate_close();
    // A pattern's angle is the one the last instance lies at (a full turn is shared out evenly).
    const QString total = QString::number(split ? 360.0 : step * instances, 'g', 12) + QStringLiteral(" deg");
    if (!editing.isEmpty()) {
        if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.edit_pattern")}, {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("pattern"), editing}, {QStringLiteral("count"), instances + 1},
                      {QStringLiteral("angle"), total}, {QStringLiteral("center"), center}}))) {
            reload();
            emit changed();
        }
    } else if (linked) {
        if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.circular_pattern")}, {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("entities"), entities}, {QStringLiteral("center"), center},
                      {QStringLiteral("count"), instances + 1}, {QStringLiteral("angle"), total}}))) {
            reload();
            emit changed();
        }
    } else {
        const int depth = undo_depth();
        QSet<QString> made;
        bool done = true;
        const int copies = duplicate ? instances : 1;
        for (int k = 1; k <= copies && done; ++k) {
            QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.move")}, {QStringLiteral("sketch"), uid_},
                                {QStringLiteral("entities"), entities},
                                {QStringLiteral("rotate"), QJsonObject{{QStringLiteral("center"), center},
                                                                       {QStringLiteral("angle"), (duplicate ? k : 1) * step * 3.14159265358979323846 / 180.0}}}};
            if (duplicate) {
                command.insert(QStringLiteral("copy"), true);
            }
            QJsonObject result;
            done = run(json(command), &result);
            for (const QJsonValue &value : result.value(QStringLiteral("made")).toArray()) {
                made.insert(value.toString());
            }
        }
        if (done && duplicate && !keep) {
            drop_inner_constraints(made);
        }
        merge_undo_since(depth, QStringLiteral("Rotation"));
        reload();
        emit changed();
    }
    set_tool(Tool::Select);
    emit tool_changed(static_cast<int>(Tool::Select));
}

void NgSketcher::rotate_close() {
    command_preview_.clear();
    rotating_ = false;
    rotate_editing_.clear();
    if (rotate_dialog_ != nullptr) {
        rotate_dialog_->hide();
        rotate_dialog_->deleteLater();
        rotate_dialog_ = nullptr;
    }
}

void NgSketcher::scale_selection() {
    if (!active_) {
        return;
    }
    cancel_in_flight();
    tool_ = Tool::Scale;   // the picks stay: they are what is scaled (nothing picked: the whole sketch)
    scaling_ = true;
    open_scale_dialog();
    scale_update();
}

void NgSketcher::open_connect_dialog(const ConnectRow *edit) {
    connect_editing_ = edit != nullptr ? edit->spline : QString();
    connect_next_ = 0;
    connect_dialog_ = new QDialog(surface_.widget(), Qt::Tool);
    connect_dialog_->setWindowTitle(QCoreApplication::translate("cadcat", "Connect Curve Definition"));
    auto *layout = new QVBoxLayout(connect_dialog_);
    for (int e = 0; e < 2; ++e) {
        ConnectEnd &end = connect_end_[e];
        end = ConnectEnd();
        auto *box = new QGroupBox(e == 0 ? QCoreApplication::translate("cadcat", "First Curve") : QCoreApplication::translate("cadcat", "Second Curve"), connect_dialog_);
        auto *form = new QFormLayout(box);
        end.point = new QLineEdit(box);
        end.point->setReadOnly(true);
        end.curve = new QLineEdit(box);
        end.curve->setReadOnly(true);
        end.point->setPlaceholderText(QCoreApplication::translate("cadcat", "click near the end of a curve"));
        end.continuity = new QComboBox(box);
        end.continuity->addItems({QCoreApplication::translate("cadcat", "Point"), QCoreApplication::translate("cadcat", "Tangent"), QCoreApplication::translate("cadcat", "Curvature")});
        end.continuity->setCurrentIndex(1);
        end.tension = new QDoubleSpinBox(box);
        end.tension->setRange(0.05, 20.0);
        end.tension->setDecimals(3);
        end.tension->setSingleStep(0.1);
        end.tension->setValue(1.0);
        form->addRow(QCoreApplication::translate("cadcat", "Point:"), end.point);
        form->addRow(QCoreApplication::translate("cadcat", "Curve:"), end.curve);
        form->addRow(QCoreApplication::translate("cadcat", "Continuity:"), end.continuity);
        form->addRow(QCoreApplication::translate("cadcat", "Tension:"), end.tension);
        layout->addWidget(box);
    }
    connect_construction_ = new QCheckBox(QCoreApplication::translate("cadcat", "Construction element"), connect_dialog_);
    layout->addWidget(connect_construction_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, connect_dialog_);
    connect_ok_ = buttons->button(QDialogButtonBox::Ok);
    connect_ok_->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { connect_apply(); });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        connect_close();
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
    });
    if (edit != nullptr) {
        for (int e = 0; e < 2; ++e) {
            ConnectEnd &end = connect_end_[e];
            end.curve_id = edit->curve[e];
            end.at[0] = edit->at[e][0];
            end.at[1] = edit->at[e][1];
            end.set = true;
            end.curve->setText(end.curve_id);
            end.point->setText(QStringLiteral("%1, %2").arg(end.at[0], 0, 'f', 3).arg(end.at[1], 0, 'f', 3));
            end.continuity->setCurrentIndex(edit->continuity[e]);
            end.tension->setValue(std::clamp(edit->tension[e], 0.05, 20.0));
        }
        connect_construction_->setChecked(edit->construction);
        connect_ok_->setEnabled(true);
    }
    connect_dialog_->show();
    if (edit == nullptr) {
        emit status(QCoreApplication::translate("cadcat", "Connect: click near the end of the first curve, then near the end of the second"));
    }
}

void NgSketcher::connect_pick_click(double u, double v) {
    if (connect_dialog_ == nullptr) {
        return;
    }
    const Curve *curve = curve_near(u, v);
    if (curve == nullptr || curve->kind == NgSketchCurve::Kind::Circle) {
        return;
    }
    // The end of the curve nearest the click.
    std::vector<QPointF> ends;
    if (curve->kind == NgSketchCurve::Kind::Line) {
        ends = {QPointF(curve->a[0], curve->a[1]), QPointF(curve->b[0], curve->b[1])};
    } else if (curve->kind == NgSketchCurve::Kind::Arc) {
        ends = {QPointF(curve->a[0] + curve->radius * std::cos(curve->start_angle), curve->a[1] + curve->radius * std::sin(curve->start_angle)),
                QPointF(curve->a[0] + curve->radius * std::cos(curve->end_angle), curve->a[1] + curve->radius * std::sin(curve->end_angle))};
    } else if (curve->kind == NgSketchCurve::Kind::Polyline && curve->poly.size() >= 2) {
        ends = {QPointF(curve->poly.front()[0], curve->poly.front()[1]), QPointF(curve->poly.back()[0], curve->poly.back()[1])};
    }
    if (ends.size() < 2) {
        return;
    }
    const QPointF end = std::hypot(ends[0].x() - u, ends[0].y() - v) <= std::hypot(ends[1].x() - u, ends[1].y() - v) ? ends[0] : ends[1];
    ConnectEnd &slot = connect_end_[connect_next_];
    slot.curve_id = curve->id;
    slot.at[0] = end.x();
    slot.at[1] = end.y();
    slot.set = true;
    slot.curve->setText(curve->id);
    slot.point->setText(QStringLiteral("%1, %2").arg(end.x(), 0, 'f', 3).arg(end.y(), 0, 'f', 3));
    connect_next_ = 1 - connect_next_;
    connect_ok_->setEnabled(connect_end_[0].set && connect_end_[1].set);
    if (connect_end_[0].set && connect_end_[1].set) {
        emit status(QCoreApplication::translate("cadcat", "Connect: choose the continuity and the tension, then OK (a click picks the end again)"));
    } else {
        emit status(QCoreApplication::translate("cadcat", "Connect: now the second curve"));
    }
}

void NgSketcher::connect_apply() {
    if (!connect_end_[0].set || !connect_end_[1].set) {
        return;
    }
    if (!connect_editing_.isEmpty()) {
        // The blend is made again under a new number: what is tied to the old one (besides its two joins) would be lost.
        int tied = 0;
        for (const Constraint &constraint : constraints_) {
            const bool joins = constraint.a == connect_editing_ && (constraint.type == QLatin1String("tangent") || constraint.type == QLatin1String("smooth"));
            const bool uses = constraint.a == connect_editing_ || constraint.b == connect_editing_ || constraint.line == connect_editing_
                              || constraint.curve == connect_editing_;
            tied += uses && !joins ? 1 : 0;
        }
        for (const Dim &dim : dims_) {
            tied += dim.curve == connect_editing_ || dim.line == connect_editing_ || dim.a == connect_editing_ || dim.b == connect_editing_ ? 1 : 0;
        }
        if (tied > 0
            && QMessageBox::question(connect_dialog_, QCoreApplication::translate("cadcat", "Connect Curve"),
                                     QCoreApplication::translate("cadcat", "%1 constraint(s) or dimension(s) are tied to this curve and will be lost when it is made again. Continue?").arg(tied))
                   != QMessageBox::Yes) {
            return;   // the dialog stays open
        }
    }
    static const char *names[3] = {"point", "tangent", "curvature"};
    const ConnectEnd first = connect_end_[0];
    const ConnectEnd second = connect_end_[1];
    const int c1 = first.continuity->currentIndex();
    const int c2 = second.continuity->currentIndex();
    const double t1 = first.tension->value();
    const double t2 = second.tension->value();
    const bool construction = connect_construction_->isChecked();
    const QString editing = connect_editing_;
    connect_close();
    const int depth = undo_depth();
    bool ok = true;
    if (!editing.isEmpty()) {
        // The blend is made again: the old one is taken off, and with it what held it to the curves.
        ok = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("items"), QJsonArray{editing}}}));
    }
    QJsonObject result;
    if (ok) {
        ok = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.blend_curve")}, {QStringLiteral("sketch"), uid_},
                       {QStringLiteral("curve1"), first.curve_id}, {QStringLiteral("at1"), pair(first.at[0], first.at[1])},
                       {QStringLiteral("curve2"), second.curve_id}, {QStringLiteral("at2"), pair(second.at[0], second.at[1])},
                       {QStringLiteral("continuity"), QString::fromLatin1(names[c1])},
                       {QStringLiteral("continuity2"), QString::fromLatin1(names[c2])},
                       {QStringLiteral("tension1"), t1}, {QStringLiteral("tension2"), t2}}), &result);
    }
    if (ok && construction) {
        const QJsonArray made = result.value(QStringLiteral("made")).toArray();
        if (!made.isEmpty()) {
            run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_construction")}, {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("curves"), QJsonArray{made.at(0).toString()}}, {QStringLiteral("construction"), true}}));
        }
    }
    merge_undo_since(depth, QStringLiteral("Connect Curve"));
    reload();
    emit changed();
    set_tool(Tool::Select);
    emit tool_changed(static_cast<int>(Tool::Select));
}

void NgSketcher::connect_close() {
    connecting_ = false;
    connect_editing_.clear();
    if (connect_dialog_ != nullptr) {
        connect_dialog_->hide();
        connect_dialog_->deleteLater();
        connect_dialog_ = nullptr;
    }
}

void NgSketcher::open_offset_dialog(const OffsetRow *edit) {
    offset_editing_ = edit != nullptr ? edit->id : QString();
    offset_name_ = edit != nullptr ? edit->name : QString();
    offset_value0_ = edit != nullptr ? edit->value : 0.0;
    offset_dialog_ = new QDialog(surface_.widget(), Qt::Tool);
    offset_dialog_->setWindowTitle(QCoreApplication::translate("cadcat", "Offset Definition"));
    auto *layout = new QVBoxLayout(offset_dialog_);
    auto *copies_box = new QGroupBox(QCoreApplication::translate("cadcat", "Instances"), offset_dialog_);
    auto *copies_layout = new QFormLayout(copies_box);
    offset_count_ = new QSpinBox(copies_box);
    offset_count_->setRange(1, 999);
    offset_count_->setValue(1);
    copies_layout->addRow(QCoreApplication::translate("cadcat", "Instance(s):"), offset_count_);
    offset_both_ = new QCheckBox(QCoreApplication::translate("cadcat", "Both sides"), copies_box);
    copies_layout->addRow(offset_both_);
    offset_linked_ = new QCheckBox(QCoreApplication::translate("cadcat", "Linked: follows the original and is edited again"), copies_box);
    offset_linked_->setChecked(true);
    copies_layout->addRow(offset_linked_);
    layout->addWidget(copies_box);
    auto *distance_box = new QGroupBox(QCoreApplication::translate("cadcat", "Offset"), offset_dialog_);
    auto *distance_layout = new QFormLayout(distance_box);
    offset_distance_ = new QDoubleSpinBox(distance_box);
    offset_distance_->setRange(0.0001, 1.0e7);
    offset_distance_->setDecimals(4);
    offset_distance_->setSuffix(QStringLiteral(" mm"));
    offset_distance_->setValue(edit != nullptr ? std::abs(edit->value) : 5.0);
    distance_layout->addRow(QCoreApplication::translate("cadcat", "Value:"), offset_distance_);
    offset_corners_ = new QComboBox(distance_box);
    if (edit != nullptr) {
        offset_corners_->addItem(QCoreApplication::translate("cadcat", "Corners as they are"));
    }
    offset_corners_->addItem(QCoreApplication::translate("cadcat", "Sharp corners"));
    offset_corners_->addItem(QCoreApplication::translate("cadcat", "Round corners"));
    distance_layout->addRow(QCoreApplication::translate("cadcat", "Corners:"), offset_corners_);
    offset_flip_ = new QCheckBox(QCoreApplication::translate("cadcat", "To the other side"), distance_box);
    distance_layout->addRow(offset_flip_);
    layout->addWidget(distance_box);
    if (edit != nullptr) {
        offset_count_->setEnabled(false);   // one offset is edited: its instances were made one by one
        offset_both_->setEnabled(false);
        offset_linked_->setEnabled(false);
    } else {
        offset_flip_->setVisible(false);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, offset_dialog_);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { offset_apply(); });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        offset_close();
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
    });
    offset_dialog_->show();
}

void NgSketcher::offset_apply() {
    const bool editing = !offset_editing_.isEmpty();
    const int instances = offset_count_->value();
    const double distance = offset_distance_->value();
    const bool both = offset_both_->isChecked();
    const bool linked = offset_linked_->isChecked();
    const bool flip = offset_flip_->isChecked();
    const QString edit_id = offset_editing_;
    const QString name = offset_name_;
    const double value0 = offset_value0_;
    const int corners_index = offset_corners_->currentIndex();
    QString corners = QStringLiteral("sharp");
    if (editing) {
        corners = corners_index == 0 ? QString() : corners_index == 1 ? QStringLiteral("sharp") : QStringLiteral("round");
    } else {
        corners = corners_index == 0 ? QStringLiteral("sharp") : QStringLiteral("round");
    }
    QJsonArray curves;
    for (const Pick &pick : selection_) {
        if (!pick.point) {
            curves.append(pick.id);
        }
    }
    offset_close();
    if (editing) {
        // The offset is changed and follows its original: the value unchanged keeps its parameter.
        const bool unchanged = std::abs(distance - std::abs(value0)) < 1e-9 && !name.isEmpty();
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.edit_offset")}, {QStringLiteral("sketch"), uid_},
                            {QStringLiteral("offset"), edit_id},
                            {QStringLiteral("distance"), unchanged ? QJsonValue(name) : QJsonValue(distance)}};
        if (flip) {
            command.insert(QStringLiteral("flip"), true);
        }
        if (!corners.isEmpty()) {
            command.insert(QStringLiteral("corners"), corners);
        }
        if (run(json(command))) {
            reload();
            emit changed();
        }
    } else if (!curves.isEmpty()) {
        const int depth = undo_depth();
        QJsonArray loose;
        bool done = true;
        std::vector<double> distances;
        for (int i = 1; i <= instances; ++i) {
            distances.push_back(distance * i);
            if (both) {
                distances.push_back(-distance * i);
            }
        }
        for (const double value : distances) {
            if (!done) {
                break;
            }
            QJsonObject result;
            done = run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.offset")}, {QStringLiteral("sketch"), uid_},
                             {QStringLiteral("curves"), curves}, {QStringLiteral("distance"), value},
                             {QStringLiteral("corners"), corners}}), &result);
            for (const char *key : {"constraints", "dimensions"}) {
                for (const QJsonValue &item : result.value(QLatin1String(key)).toArray()) {
                    loose.append(item);
                }
            }
        }
        if (done && !linked && !loose.isEmpty()) {
            // Free copies: what ties them to the original (the offset, its parallels and distances) is taken off again.
            run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
                      {QStringLiteral("items"), loose}}));
        }
        merge_undo_since(depth, QStringLiteral("Offset"));
        reload();
        emit changed();
    } else {
        emit status(QCoreApplication::translate("cadcat", "Offset: pick the curves with Select first"));
    }
    set_tool(Tool::Select);
    emit tool_changed(static_cast<int>(Tool::Select));
}

void NgSketcher::offset_close() {
    offsetting_ = false;
    offset_editing_.clear();
    if (offset_dialog_ != nullptr) {
        offset_dialog_->hide();
        offset_dialog_->deleteLater();
        offset_dialog_ = nullptr;
    }
}

bool NgSketcher::gravity_center(double &u, double &v) const {
    // The centre of gravity of the elements as wire: each curve counts by its length, at its middle (the whole sketch
    // when nothing is picked).
    std::vector<const Curve *> curves;
    if (selection_.empty()) {
        for (const Curve &curve : curves_) {
            if (!curve.axis) {
                curves.push_back(&curve);
            }
        }
    } else {
        for (const Pick &pick : selection_) {
            if (const Curve *curve = pick.point ? nullptr : curve_by_id(pick.id)) {
                curves.push_back(curve);
            }
        }
    }
    double sum_u = 0, sum_v = 0, total = 0;
    for (const Curve *curve : curves) {
        std::vector<std::array<double, 2>> path;
        if (curve->kind == NgSketchCurve::Kind::Line) {
            path = {{curve->a[0], curve->a[1]}, {curve->b[0], curve->b[1]}};
        } else if (curve->kind == NgSketchCurve::Kind::Polyline) {
            path = curve->poly;
        } else {
            double sweep = 2.0 * 3.14159265358979323846;
            double start = 0;
            if (curve->kind == NgSketchCurve::Kind::Arc) {
                start = curve->start_angle;
                sweep = curve->end_angle - curve->start_angle;
                while (sweep <= 0) {
                    sweep += 2.0 * 3.14159265358979323846;
                }
            }
            for (int i = 0; i <= 64; ++i) {
                const double t = start + sweep * i / 64;
                path.push_back({curve->a[0] + curve->radius * std::cos(t), curve->a[1] + curve->radius * std::sin(t)});
            }
        }
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            const double length = std::hypot(path[i + 1][0] - path[i][0], path[i + 1][1] - path[i][1]);
            sum_u += length * (path[i][0] + path[i + 1][0]) / 2;
            sum_v += length * (path[i][1] + path[i + 1][1]) / 2;
            total += length;
        }
    }
    if (total < 1e-12) {
        return false;
    }
    u = sum_u / total;
    v = sum_v / total;
    return true;
}

void NgSketcher::open_scale_dialog() {
    scale_center_id_.clear();
    scale_dialog_ = new QDialog(surface_.widget(), Qt::Tool);
    scale_dialog_->setWindowTitle(QCoreApplication::translate("cadcat", "Scale Definition"));
    auto *layout = new QVBoxLayout(scale_dialog_);
    auto *mode_box = new QGroupBox(QCoreApplication::translate("cadcat", "Duplicate"), scale_dialog_);
    auto *mode_layout = new QVBoxLayout(mode_box);
    scale_duplicate_ = new QCheckBox(QCoreApplication::translate("cadcat", "Duplicate mode (a scaled copy; off: the elements are scaled)"), mode_box);
    scale_keep_ = new QCheckBox(QCoreApplication::translate("cadcat", "Keep internal constraints of the copy"), mode_box);
    scale_keep_->setChecked(true);
    mode_layout->addWidget(scale_duplicate_);
    mode_layout->addWidget(scale_keep_);
    layout->addWidget(mode_box);
    auto *scale_box = new QGroupBox(QCoreApplication::translate("cadcat", "Scale"), scale_dialog_);
    auto *scale_layout = new QFormLayout(scale_box);
    scale_factor_ = new QDoubleSpinBox(scale_box);
    scale_factor_->setRange(0.0001, 10000.0);
    scale_factor_->setDecimals(4);
    scale_factor_->setValue(2.0);
    scale_layout->addRow(QCoreApplication::translate("cadcat", "Value:"), scale_factor_);
    layout->addWidget(scale_box);
    auto *center_box = new QGroupBox(QCoreApplication::translate("cadcat", "Center"), scale_dialog_);
    auto *center_layout = new QHBoxLayout(center_box);
    scale_center_text_ = new QLineEdit(QCoreApplication::translate("cadcat", "Origin"), center_box);
    scale_center_text_->setReadOnly(true);
    center_layout->addWidget(scale_center_text_, 1);
    auto *pick = new QPushButton(QCoreApplication::translate("cadcat", "Pick..."), center_box);
    center_layout->addWidget(pick);
    layout->addWidget(center_box);
    scale_gravity_ = new QCheckBox(QCoreApplication::translate("cadcat", "Center of gravity of the elements"), scale_dialog_);
    layout->addWidget(scale_gravity_);
    connect(scale_gravity_, &QCheckBox::toggled, this, [this, pick](bool on) {
        scale_center_text_->setEnabled(!on);
        pick->setEnabled(!on);
        scale_update();
    });
    connect(pick, &QPushButton::clicked, this, [this] { emit status(QCoreApplication::translate("cadcat", "Scale: click a point of the sketch as the centre (the origin is the default)")); });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, scale_dialog_);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { scale_apply(); });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        scale_close();
        show();
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
    });
    connect(scale_factor_, &QDoubleSpinBox::valueChanged, this, [this](double) { scale_update(); });
    connect(scale_duplicate_, &QCheckBox::toggled, this, [this](bool on) {
        scale_keep_->setEnabled(on);
        scale_update();
    });
    scale_keep_->setEnabled(false);
    scale_dialog_->show();
    emit status(QCoreApplication::translate("cadcat", "Scale: the centre is the origin; click a point of the sketch to take another"));
}

void NgSketcher::scale_update() {
    if (!scaling_ || scale_dialog_ == nullptr) {
        return;
    }
    double cu = 0, cv = 0;
    if (scale_gravity_->isChecked()) {
        gravity_center(cu, cv);
    } else if (const Point *center = scale_center_id_.isEmpty() ? nullptr : point_by_id(scale_center_id_)) {
        cu = center->u;
        cv = center->v;
    }
    const double factor = scale_factor_->value();
    std::vector<NgSketchCurve> preview;
    std::vector<const Curve *> curves;
    if (selection_.empty()) {
        for (const Curve &curve : curves_) {
            if (!curve.axis) {
                curves.push_back(&curve);
            }
        }
    } else {
        for (const Pick &pick : selection_) {
            if (const Curve *curve = pick.point ? nullptr : curve_by_id(pick.id)) {
                curves.push_back(curve);
            }
        }
    }
    for (const Curve *curve : curves) {
        NgSketchCurve moved;
        moved.kind = curve->kind;
        moved.a[0] = cu + (curve->a[0] - cu) * factor;
        moved.a[1] = cv + (curve->a[1] - cv) * factor;
        moved.b[0] = cu + (curve->b[0] - cu) * factor;
        moved.b[1] = cv + (curve->b[1] - cv) * factor;
        moved.radius = curve->radius * factor;
        moved.start_angle = curve->start_angle;
        moved.end_angle = curve->end_angle;
        moved.poly = curve->poly;
        for (std::array<double, 2> &point : moved.poly) {
            point[0] = cu + (point[0] - cu) * factor;
            point[1] = cv + (point[1] - cv) * factor;
        }
        moved.color = SketchHover;
        preview.push_back(moved);
    }
    command_preview_ = preview;
    show();
}

void NgSketcher::scale_pick_click(double u, double v) {
    if (scale_dialog_ == nullptr) {
        return;
    }
    if (const Point *point = point_near(u, v)) {
        scale_center_id_ = point->id;
        scale_center_text_->setText(point->id);
    } else if (std::hypot(u, v) <= reach()) {
        scale_center_id_.clear();   // the origin
        scale_center_text_->setText(QCoreApplication::translate("cadcat", "Origin"));
    } else {
        return;
    }
    scale_update();
}

void NgSketcher::scale_apply() {
    const double factor = scale_factor_->value();
    const bool duplicate = scale_duplicate_->isChecked();
    const bool keep = scale_keep_->isChecked();
    const QString center = scale_center_id_;
    double gu = 0, gv = 0;
    const bool gravity = scale_gravity_->isChecked() && gravity_center(gu, gv);
    QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.scale")}, {QStringLiteral("sketch"), uid_},
                        {QStringLiteral("factor"), factor}};
    if (gravity) {
        command.insert(QStringLiteral("center"), pair(gu, gv));   // the place itself: no point is made
    } else if (!center.isEmpty()) {
        command.insert(QStringLiteral("center"), center);
    }
    if (!selection_.empty()) {
        QJsonArray entities;
        for (const Pick &pick : selection_) {
            entities.append(pick.id);
        }
        command.insert(QStringLiteral("entities"), entities);
    }
    if (duplicate) {
        command.insert(QStringLiteral("copy"), true);
    }
    scale_close();
    const int depth = undo_depth();
    QJsonObject result;
    if (run(json(command), &result)) {
        if (duplicate && !keep) {
            QSet<QString> made;
            for (const QJsonValue &value : result.value(QStringLiteral("made")).toArray()) {
                made.insert(value.toString());
            }
            drop_inner_constraints(made);
        }
        merge_undo_since(depth, QStringLiteral("Scale"));
        reload();
        emit changed();
    }
    set_tool(Tool::Select);
    emit tool_changed(static_cast<int>(Tool::Select));
}

void NgSketcher::scale_close() {
    command_preview_.clear();
    scaling_ = false;
    if (scale_dialog_ != nullptr) {
        scale_dialog_->hide();
        scale_dialog_->deleteLater();
        scale_dialog_ = nullptr;
    }
}

namespace {

// The arc that leaves s along the direction (tx, ty) and reaches e: the centre lies on the normal of the direction
// at s. Counter-clockwise from its start to its end, as the sketch draws arcs.
bool tangent_arc_curve(const double (&s)[2], double tx, double ty, const double (&e)[2], NgSketchCurve &out) {
    const double wx = e[0] - s[0];
    const double wy = e[1] - s[1];
    const double nx = -ty;   // the left normal of the direction
    const double ny = tx;
    const double along = nx * wx + ny * wy;
    if (std::abs(along) < 1e-9) {
        return false;        // the end lies on the tangent line: no arc, a straight run
    }
    const double radius = (wx * wx + wy * wy) / (2.0 * std::abs(along));
    const double side = along > 0 ? 1.0 : -1.0;   // the centre on the side the end lies on
    const double cx = s[0] + side * nx * radius;
    const double cy = s[1] + side * ny * radius;
    out = NgSketchCurve();
    out.kind = NgSketchCurve::Kind::Arc;
    out.a[0] = cx;
    out.a[1] = cy;
    out.radius = radius;
    const double from_s = std::atan2(s[1] - cy, s[0] - cx);
    const double from_e = std::atan2(e[1] - cy, e[0] - cx);
    if (side > 0) {          // the centre on the left: the way round is counter-clockwise
        out.start_angle = from_s;
        out.end_angle = from_e;
    } else {
        out.start_angle = from_e;
        out.end_angle = from_s;
    }
    return true;
}

} // namespace

bool NgSketcher::tangent_at(const QString &point_id, double &tx, double &ty) const {
    const Point *point = point_by_id(point_id);
    if (point == nullptr) {
        return false;
    }
    const auto near_point = [point](double u, double v) { return std::hypot(u - point->u, v - point->v) < 1e-6; };
    for (auto it = curves_.rbegin(); it != curves_.rend(); ++it) {
        const Curve &curve = *it;
        if (curve.axis || curve.construction) {
            continue;
        }
        if (curve.kind == NgSketchCurve::Kind::Line) {
            if (near_point(curve.b[0], curve.b[1])) {
                tx = curve.b[0] - curve.a[0];
                ty = curve.b[1] - curve.a[1];
            } else if (near_point(curve.a[0], curve.a[1])) {
                tx = curve.a[0] - curve.b[0];
                ty = curve.a[1] - curve.b[1];
            } else {
                continue;
            }
        } else if (curve.kind == NgSketchCurve::Kind::Arc) {
            const double es = curve.start_angle;
            const double ee = curve.end_angle;
            if (near_point(curve.a[0] + curve.radius * std::cos(ee), curve.a[1] + curve.radius * std::sin(ee))) {
                tx = -std::sin(ee);   // leaving the end of a counter-clockwise arc
                ty = std::cos(ee);
            } else if (near_point(curve.a[0] + curve.radius * std::cos(es), curve.a[1] + curve.radius * std::sin(es))) {
                tx = std::sin(es);    // leaving its start, going back
                ty = -std::cos(es);
            } else {
                continue;
            }
        } else {
            continue;
        }
        const double length = std::hypot(tx, ty);
        if (length < 1e-12) {
            continue;
        }
        tx /= length;
        ty /= length;
        return true;
    }
    return false;
}

bool NgSketcher::tangent_possible() const {
    double tx = 0;
    double ty = 0;
    return chain_in_flight() && !first_id_.isEmpty() && tangent_at(first_id_, tx, ty);
}

void NgSketcher::continue_chain(ChainArc kind) {
    if (!chain_in_flight()) {
        return;
    }
    if (kind == ChainArc::Tangent && !tangent_possible()) {
        emit error(QCoreApplication::translate("cadcat", "A tangent arc needs a curve to continue: draw a line first."));
        return;
    }
    chain_arc_ = kind;
    arc_step_ = 0;
    emit status(kind == ChainArc::Tangent ? QCoreApplication::translate("cadcat", "Tangent arc: click its end point")
                : kind == ChainArc::ThreePoint ? QCoreApplication::translate("cadcat", "Arc through three points: click a point it passes through")
                                               : QCoreApplication::translate("cadcat", "Line"));
    draw_selection();
}

void NgSketcher::on_move(double u, double v) {
    has_cursor_ = true;
    cursor_[0] = u;
    cursor_[1] = v;
    if (active_ && (tool_ == Tool::Select || tool_ == Tool::Dimension || tool_ == Tool::Fillet || tool_ == Tool::Trim
                    || tool_ == Tool::Erase || tool_ == Tool::Break || tool_ == Tool::Mirror
                    || tool_ == Tool::Symmetry || more_pick_tool())) {
        update_hover(u, v);
    } else if (active_ && tool_ == Tool::ProjectEdge) {
        hover_ = surface_.outside_edge(u, v, reach());   // the edge a click would take
        for (NgSketchCurve &curve : hover_) {
            curve.color = SketchHover;
        }
        hover_key_ = QStringLiteral("edge");
        draw_selection();
    } else if (active_ && draws_points()) {
        hint_snaps(u, v);
    } else {
        clear_hover();
    }
    if (active_ && tool_ == Tool::Dimension && !dim_lines_.isEmpty()) {
        dim_mouse_[0] = u;
        dim_mouse_[1] = v;
        rebuild_overlay();
        show();
        return;
    }
    if (!active_ || clicks_ == 0 || tool_ == Tool::Dimension || tool_ == Tool::Erase || tool_ == Tool::Select
        || tool_ == Tool::Trim || tool_ == Tool::Fillet || tool_ == Tool::Point || tool_ == Tool::Mirror || tool_ == Tool::Symmetry
        || tool_ == Tool::Offset || tool_ == Tool::CircleTan3 || tool_ == Tool::Connect || tool_ == Tool::Break || tool_ == Tool::Translate || tool_ == Tool::Rotate || tool_ == Tool::Scale) {
        return;
    }
    if (const Point *snap = point_near(u, v)) {
        u = snap->u;   // the preview goes to the point the click would take
        v = snap->v;
    } else if (draws_points()) {
        snap_to_axes(u, v);
        align_points(u, v);
    }
    std::vector<NgSketchCurve> shape;
    if (shape_preview(u, v, shape)) {
        show(shape);
        return;
    }
    if (more_draw_tool()) {
        more_preview(u, v);
        return;
    }
    if (more_pick_tool()) {
        return;
    }
    std::vector<NgSketchCurve> preview;
    if (spline_tool(tool_)) {
        for (int i = 0; i + 1 < spline_pts_.size(); ++i) {
            preview.push_back(line(spline_pts_[i].x(), spline_pts_[i].y(), spline_pts_[i + 1].x(), spline_pts_[i + 1].y()));
        }
        preview.push_back(line(first_[0], first_[1], u, v));
        if (!spline_pts_.isEmpty()) {
            preview.pop_back();
            preview.push_back(line(spline_pts_.back().x(), spline_pts_.back().y(), u, v));
        }
    } else if (tool_ == Tool::RectCentered) {
        const double du = u - first_[0];
        const double dv = v - first_[1];
        preview.push_back(line(first_[0] - du, first_[1] - dv, first_[0] + du, first_[1] - dv));
        preview.push_back(line(first_[0] + du, first_[1] - dv, first_[0] + du, first_[1] + dv));
        preview.push_back(line(first_[0] + du, first_[1] + dv, first_[0] - du, first_[1] + dv));
        preview.push_back(line(first_[0] - du, first_[1] + dv, first_[0] - du, first_[1] - dv));
    } else if (tool_ == Tool::RectOriented && clicks_ >= 2) {
        // The first edge is set: the pointer pulls out the rectangle itself (not only a line).
        const double ex = second_[0] - first_[0];
        const double ey = second_[1] - first_[1];
        const double length = std::hypot(ex, ey);
        if (length >= kTiny) {
            const double nx = -ey / length;
            const double ny = ex / length;
            const double side = nx * (u - first_[0]) + ny * (v - first_[1]);   // signed distance from the edge
            const double ax = first_[0], ay = first_[1], bx = second_[0], by = second_[1];
            preview.push_back(line(ax, ay, bx, by));
            preview.push_back(line(bx, by, bx + nx * side, by + ny * side));
            preview.push_back(line(bx + nx * side, by + ny * side, ax + nx * side, ay + ny * side));
            preview.push_back(line(ax + nx * side, ay + ny * side, ax, ay));
        } else {
            preview.push_back(line(second_[0], second_[1], u, v));
        }
    } else if (tool_ == Tool::Hexagon || tool_ == Tool::Circle3 || tool_ == Tool::RectOriented || tool_ == Tool::ArcCenter
               || tool_ == Tool::Slot || tool_ == Tool::Ellipse) {
        if (clicks_ >= 2) {
            preview.push_back(line(second_[0], second_[1], u, v));
        } else {
            preview.push_back(line(first_[0], first_[1], u, v));
        }
    } else if (tool_ == Tool::Line && chain_arc_ != ChainArc::None) {
        const double end[2] = {u, v};
        NgSketchCurve arc;
        double tx = 0;
        double ty = 0;
        if (chain_arc_ == ChainArc::Tangent && tangent_at(first_id_, tx, ty) && tangent_arc_curve(first_, tx, ty, end, arc)) {
            preview.push_back(arc);
        } else if (chain_arc_ == ChainArc::ThreePoint && arc_step_ == 1 && arc_through(first_, second_, end, arc)) {
            preview.push_back(arc);
        } else {
            preview.push_back(line(first_[0], first_[1], u, v));
        }
    } else if (tool_ == Tool::Line || tool_ == Tool::Axis) {
        preview.push_back(line(first_[0], first_[1], u, v));
    } else if (tool_ == Tool::Rectangle) {
        preview.push_back(line(first_[0], first_[1], u, first_[1]));
        preview.push_back(line(u, first_[1], u, v));
        preview.push_back(line(u, v, first_[0], v));
        preview.push_back(line(first_[0], v, first_[0], first_[1]));
    } else if (tool_ == Tool::Circle) {
        NgSketchCurve circle;
        circle.kind = NgSketchCurve::Kind::Circle;
        circle.a[0] = first_[0];
        circle.a[1] = first_[1];
        circle.radius = std::hypot(u - first_[0], v - first_[1]);
        preview.push_back(circle);
    } else if (clicks_ == 1) {
        preview.push_back(line(first_[0], first_[1], u, v));   // the arc's chord until it has its second point
    } else {
        const double end[2] = {u, v};
        NgSketchCurve arc;
        if (arc_through(first_, second_, end, arc)) {
            preview.push_back(arc);
        } else {
            preview.push_back(line(first_[0], first_[1], u, v));
        }
    }
    show(preview);
}

bool NgSketcher::anchor_point(const QString &point_id, double u, double v) {
    // A point let go on the origin is held there; on an axis, it is held on that axis.
    QString anchor = anchor_near(u, v);
    if (anchor.isEmpty() && std::abs(v) <= reach()) {
        anchor = QStringLiteral("axis:x");   // the whole axis, not only the drawn arrow
    } else if (anchor.isEmpty() && std::abs(u) <= reach()) {
        anchor = QStringLiteral("axis:y");
    }
    if (anchor.isEmpty() || anchor == point_id) {
        return false;
    }
    QString entity = anchor;
    if (anchor == QLatin1String("axis:x")) {
        entity = ensure_axis(true);
    } else if (anchor == QLatin1String("axis:y")) {
        entity = ensure_axis(false);
    }
    if (entity.isEmpty()) {
        return false;
    }
    return run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                     {QStringLiteral("sketch"), uid_},
                     {QStringLiteral("constraint"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")},
                                                                {QStringLiteral("point"), point_id},
                                                                {QStringLiteral("entity"), entity}}}}));
}

void NgSketcher::on_drag_begin(double u, double v) {
    drag_kind_ = DragKind::None;
    drag_moved_ = false;
    if (!active_ || tool_ != Tool::Select) {
        return;
    }
    drag_last_[0] = u;
    drag_last_[1] = v;
    // A dimension's value first, then a point, then a curve (which takes the whole sketch with it).
    const double reach_here = 20 * surface_.sketch_scale();
    const DimHit *best = nullptr;
    double best_distance = reach_here;
    for (const DimHit &hit : dim_hits_) {
        if (hit.sign) {
            continue;
        }
        const double distance = std::hypot(hit.u - u, hit.v - v);
        if (distance <= best_distance) {
            best_distance = distance;
            best = &hit;
        }
    }
    if (best != nullptr) {
        drag_kind_ = DragKind::Dimension;
        drag_id_ = best->id;
    } else if (const Point *point = point_near(u, v)) {
        if (point->id == origin_id_) {
            return;
        }
        drag_kind_ = DragKind::Point;
        drag_id_ = point->id;
    } else if (const Curve *grabbed = curve_near(u, v)) {
        drag_kind_ = DragKind::Sketch;
        drag_id_ = grabbed->id;
    } else if (const QString text = text_at(u, v); !text.isEmpty()) {
        drag_kind_ = DragKind::Text;
        drag_id_ = text;
    } else {
        drag_kind_ = DragKind::Window;
        drag_start_[0] = u;
        drag_start_[1] = v;
    }
}

void NgSketcher::clear_window() {
    if (window_.empty() && window_hits_.empty()) {
        return;
    }
    window_.clear();
    window_hits_.clear();
}

bool NgSketcher::curve_inside(const Curve &curve, double u0, double v0, double u1, double v1) const {
    // The box of the curve must lie wholly in the window: a line's ends, a circle's round, an arc's ends and the
    // extremes of the circle that its run takes in.
    double lo_u = 0, hi_u = 0, lo_v = 0, hi_v = 0;
    const auto start = [&](double x, double y) { lo_u = hi_u = x; lo_v = hi_v = y; };
    const auto grow = [&](double x, double y) {
        lo_u = std::min(lo_u, x);
        hi_u = std::max(hi_u, x);
        lo_v = std::min(lo_v, y);
        hi_v = std::max(hi_v, y);
    };
    if (curve.kind == NgSketchCurve::Kind::Polyline) {
        if (curve.poly.empty()) {
            return false;
        }
        start(curve.poly[0][0], curve.poly[0][1]);
        for (const std::array<double, 2> &point : curve.poly) {
            grow(point[0], point[1]);
        }
    } else if (curve.kind == NgSketchCurve::Kind::Line) {
        start(curve.a[0], curve.a[1]);
        grow(curve.b[0], curve.b[1]);
    } else if (curve.kind == NgSketchCurve::Kind::Circle) {
        start(curve.a[0] - curve.radius, curve.a[1] - curve.radius);
        grow(curve.a[0] + curve.radius, curve.a[1] + curve.radius);
    } else {
        start(curve.a[0] + curve.radius * std::cos(curve.start_angle), curve.a[1] + curve.radius * std::sin(curve.start_angle));
        grow(curve.a[0] + curve.radius * std::cos(curve.end_angle), curve.a[1] + curve.radius * std::sin(curve.end_angle));
        const double half_pi = 1.5707963267948966;
        for (const double t : {0.0, half_pi, 2.0 * half_pi, -half_pi}) {   // right, top, left, bottom of its circle
            if (within_run(curve.start_angle, curve.end_angle, t)) {
                grow(curve.a[0] + curve.radius * std::cos(t), curve.a[1] + curve.radius * std::sin(t));
            }
        }
    }
    const double eps = 1e-9;
    return lo_u >= std::min(u0, u1) - eps && hi_u <= std::max(u0, u1) + eps && lo_v >= std::min(v0, v1) - eps
           && hi_v <= std::max(v0, v1) + eps;
}

std::vector<NgSketcher::Pick> NgSketcher::picks_in_window(double u0, double v0, double u1, double v1) const {
    std::vector<Pick> hits;
    for (const Curve &curve : curves_) {
        if (!curve.axis && curve_inside(curve, u0, v0, u1, v1)) {
            hits.push_back({curve.id, false});
        }
    }
    // Points on their own (not an end or the centre of a curve: those belong to it).
    const double lo_u = std::min(u0, u1), hi_u = std::max(u0, u1), lo_v = std::min(v0, v1), hi_v = std::max(v0, v1);
    for (const Point &point : points_) {
        if (point.axis || point.id == origin_id_ || point.u < lo_u || point.u > hi_u || point.v < lo_v || point.v > hi_v) {
            continue;
        }
        bool belongs = false;
        for (const Curve &curve : curves_) {
            if (curve.axis) {
                continue;
            }
            const auto at = [&](double x, double y) { return std::hypot(x - point.u, y - point.v) < 1e-6; };
            if (curve.kind == NgSketchCurve::Kind::Line) {
                belongs = at(curve.a[0], curve.a[1]) || at(curve.b[0], curve.b[1]);
            } else {
                belongs = at(curve.a[0], curve.a[1]);
                if (curve.kind == NgSketchCurve::Kind::Arc) {
                    belongs = belongs
                              || at(curve.a[0] + curve.radius * std::cos(curve.start_angle), curve.a[1] + curve.radius * std::sin(curve.start_angle))
                              || at(curve.a[0] + curve.radius * std::cos(curve.end_angle), curve.a[1] + curve.radius * std::sin(curve.end_angle));
                }
            }
            if (belongs) {
                break;
            }
        }
        if (!belongs) {
            hits.push_back({point.id, true});
        }
    }
    return hits;
}

void NgSketcher::window_to(double u, double v) {
    const double u0 = drag_start_[0], v0 = drag_start_[1];
    window_.clear();
    window_.push_back(line(u0, v0, u, v0));
    window_.push_back(line(u, v0, u, v));
    window_.push_back(line(u, v, u0, v));
    window_.push_back(line(u0, v, u0, v0));
    window_hits_ = picks_in_window(u0, v0, u, v);
    draw_selection();
}

// A dimension of two points, or of a point and a line, in the making: it follows the pointer like a line's size does.
NgSketcher::PendingDim NgSketcher::point_pending(double mu, double mv) const {
    PendingDim result;
    if (dim_lines_.size() != 2 || !dim_lines_[0].startsWith(QLatin1String("p:"))) {
        return result;
    }
    const Point *a = point_by_id(dim_lines_[0].mid(2));
    if (a == nullptr) {
        return result;
    }
    const double px = surface_.sketch_scale();
    Dim &dim = result.dim;
    dim.id = QStringLiteral("pending");
    dim.driven = dim_reference_;
    if (!dim_lines_[1].startsWith(QLatin1String("p:"))) {
        // A point and a line (an axis too): the distance from the point to the line.
        const Curve *line = curve_by_id(dim_lines_[1]);
        if (line == nullptr || line->kind != NgSketchCurve::Kind::Line) {
            return result;
        }
        const double dx = line->b[0] - line->a[0], dy = line->b[1] - line->a[1];
        const double length = std::hypot(dx, dy);
        if (length < kTiny) {
            return result;
        }
        const double ux = dx / length, uy = dy / length;
        const double foot_u = line->a[0] + ux * ((a->u - line->a[0]) * ux + (a->v - line->a[1]) * uy);
        const double foot_v = line->a[1] + uy * ((a->u - line->a[0]) * ux + (a->v - line->a[1]) * uy);
        dim.type = QStringLiteral("point_line_distance");
        dim.point = a->id;
        dim.line = line->id;
        dim.value = std::hypot(a->u - foot_u, a->v - foot_v);
        const double reach = (mu - foot_u) * ux + (mv - foot_v) * uy;
        result.shift = QPointF(ux * (reach + 18 * px), uy * (reach + 18 * px));
        result.ok = dim.value > kTiny;
        return result;
    }
    const Point *b = point_by_id(dim_lines_[1].mid(2));
    if (b == nullptr) {
        return result;
    }
    dim.a = a->id;
    dim.b = b->id;
    // From the origin a dimension is an offset along an axis (the larger one, signed); between other points it is the distance.
    const bool from_origin = a->id == origin_id_ || b->id == origin_id_;
    const Point *first = a->id == origin_id_ ? a : b->id == origin_id_ ? b : a;
    const Point *second = first == a ? b : a;
    int mode = dim_point_mode_;
    if (mode == 0) {
        mode = !from_origin ? 3 : (std::abs(second->u - first->u) >= std::abs(second->v - first->v) ? 1 : 2);
    }
    if (mode == 3) {
        const double du = b->u - a->u, dv = b->v - a->v;
        const double length = std::hypot(du, dv);
        if (length < kTiny) {
            return result;
        }
        dim.type = QStringLiteral("distance");
        dim.value = length;
        const double nu = -dv / length, nv = du / length;
        const double across = (mu - (a->u + b->u) / 2) * nu + (mv - (a->v + b->v) / 2) * nv;
        result.shift = QPointF(nu * (across - 16 * px), nv * (across - 16 * px));
        result.ok = true;
        return result;
    }
    // Horizontal or vertical: from the origin signed (as the point lies), else the size of the offset.
    if (from_origin) {
        dim.a = first->id;
        dim.b = second->id;
        dim.is_signed = true;
        dim.type = mode == 1 ? QStringLiteral("horizontal_distance") : QStringLiteral("vertical_distance");
        dim.value = mode == 1 ? second->u - first->u : second->v - first->v;
    } else {
        dim.type = mode == 1 ? QStringLiteral("horizontal_distance") : QStringLiteral("vertical_distance");
        dim.value = mode == 1 ? std::abs(b->u - a->u) : std::abs(b->v - a->v);
    }
    // The drawing puts the horizontal line at the second point's height and the vertical one at its distance across.
    const Point *end = dim.b == b->id ? b : a;
    result.shift = mode == 1 ? QPointF(0.0, mv - end->v + 18 * px) : QPointF(mu - end->u + 18 * px, 0.0);
    result.ok = std::abs(dim.value) > kTiny;
    return result;
}

NgSketcher::PendingDim NgSketcher::pending_for(double mu, double mv) const {
    PendingDim result;
    if (dim_lines_.isEmpty()) {
        return result;
    }
    if (dim_lines_[0].startsWith(QLatin1String("p:"))) {
        return point_pending(mu, mv);
    }
    const Curve *a = curve_by_id(dim_lines_[0]);
    if (a == nullptr) {
        return result;
    }
    const double px = surface_.sketch_scale();
    Dim &dim = result.dim;
    dim.id = QStringLiteral("pending");
    dim.driven = dim_reference_;
    dim.a = a->id;
    if (dim_lines_.size() == 1) {
        if (a->kind == NgSketchCurve::Kind::Line) {
            const double dx = a->b[0] - a->a[0];
            const double dy = a->b[1] - a->a[1];
            const double length = std::hypot(dx, dy);
            if (length < kTiny || length > 1.0e5) {
                return result;   // a line without an end (a wireframe plane's) has no length to dimension
            }
            dim.type = QStringLiteral("length");
            dim.line = a->id;
            dim.value = length;
            const double nu = -dy / length;
            const double nv = dx / length;
            const double mid_u = (a->a[0] + a->b[0]) / 2;
            const double mid_v = (a->a[1] + a->b[1]) / 2;
            const double across = (mu - mid_u) * nu + (mv - mid_v) * nv;
            result.shift = QPointF(nu * (across - 16 * px), nv * (across - 16 * px));
            result.ok = true;
        } else if (a->kind == NgSketchCurve::Kind::Circle || a->kind == NgSketchCurve::Kind::Arc) {
            dim.type = a->kind == NgSketchCurve::Kind::Circle ? QStringLiteral("diameter") : QStringLiteral("radius");
            dim.curve = a->id;
            dim.value = a->kind == NgSketchCurve::Kind::Circle ? 2.0 * a->radius : a->radius;
            double du = 1.0, dv = 0.0, lu = 0.0, lv = 0.0;
            round_dimension_default(a->a[0], a->a[1], a->radius, a->arc, a->start_angle, a->end_angle, px, du, dv, lu, lv);
            result.shift = QPointF(mu - lu, mv - lv);
            result.ok = true;
        }
        return result;
    }
    const Curve *b = curve_by_id(dim_lines_[1]);
    const auto round = [](const Curve *c) { return c != nullptr && (c->kind == NgSketchCurve::Kind::Circle || c->kind == NgSketchCurve::Kind::Arc); };
    if (round(a) && round(b)) {
        // Two circles or arcs: the gap of their nearest sides (concentric ones: the difference of the radii).
        const double du = b->a[0] - a->a[0], dv = b->a[1] - a->a[1];
        const double d = std::hypot(du, dv);
        const bool concentric = d < 1e-6;
        const bool nested = !concentric && d < std::abs(a->radius - b->radius);
        dim.a = a->id;
        dim.b = b->id;
        dim.type = concentric ? QStringLiteral("concentric_distance") : QStringLiteral("tangent_circle_distance");
        dim.side = nested ? QStringLiteral("inside") : QString();
        dim.value = concentric ? std::abs(a->radius - b->radius) : nested ? std::abs(a->radius - b->radius) - d : d - a->radius - b->radius;
        if (dim.value < kTiny) {
            return result;   // they touch or cross: no gap to measure
        }
        double ex = concentric ? mu - a->a[0] : du, ey = concentric ? mv - a->a[1] : dv;
        const double el = std::hypot(ex, ey);
        if (el < 1e-9) {
            ex = 1.0;
            ey = 0.0;
        } else {
            ex /= el;
            ey /= el;
        }
        result.direction = std::atan2(ey, ex);
        const double nu = -ey, nv = ex;
        // The dimension line lies beside the gap (its middle on the centre line), the pointer sets how far across.
        const double mid_u = a->a[0] + ex * (a->radius + b->radius) / 2.0 * (concentric ? 1.0 : 1.0);
        const double mid_v = a->a[1] + ey * (a->radius + b->radius) / 2.0;
        const double across = (mu - mid_u) * nu + (mv - mid_v) * nv;
        result.shift = QPointF(nu * (across - 16 * px), nv * (across - 16 * px));
        result.ok = true;
        return result;
    }
    if (b == nullptr || a->kind != NgSketchCurve::Kind::Line || b->kind != NgSketchCurve::Kind::Line) {
        return result;
    }
    double ax = a->b[0] - a->a[0], ay = a->b[1] - a->a[1];
    double bx = b->b[0] - b->a[0], by = b->b[1] - b->a[1];
    const double la = std::hypot(ax, ay);
    const double lb = std::hypot(bx, by);
    if (la < kTiny || lb < kTiny) {
        return result;
    }
    ax /= la; ay /= la; bx /= lb; by /= lb;
    dim.b = b->id;
    const double cross = ax * by - ay * bx;
    if (std::abs(cross) < 1e-3 || dim_distance_) {
        // Parallel lines (or lines to be made parallel): the distance between them, measured across from the middle of the first.
        const double mid_u = (a->a[0] + a->b[0]) / 2;
        const double mid_v = (a->a[1] + a->b[1]) / 2;
        const double along = (mid_u - b->a[0]) * bx + (mid_v - b->a[1]) * by;
        const double foot_u = b->a[0] + bx * along;
        const double foot_v = b->a[1] + by * along;
        dim.type = QStringLiteral("line_distance");
        dim.value = std::hypot(mid_u - foot_u, mid_v - foot_v);
        const double reach = (mu - mid_u) * ax + (mv - mid_v) * ay;
        result.shift = QPointF(ax * (reach - 18 * px), ay * (reach - 18 * px));
        result.ok = dim.value > kTiny;
        return result;
    }
    // Two lines that cross: the angle of the sector the pointer is in.
    const double t = ((b->a[0] - a->a[0]) * by - (b->a[1] - a->a[1]) * bx) / cross;
    const double cu = a->a[0] + ax * t;
    const double cv = a->a[1] + ay * t;
    // The pointer's direction from the crossing, as a sum of the two directions: the signs say the sector.
    const double wx = mu - cu;
    const double wy = mv - cv;
    const double x = (wx * by - wy * bx) / cross;
    const double y = (ax * wy - ay * wx) / cross;
    const double sa = x < 0 ? -1.0 : 1.0;
    const double sb = y < 0 ? -1.0 : 1.0;
    dim.type = QStringLiteral("angle");
    dim.has_sides = true;
    dim.reverse_a = sa < 0;
    dim.reverse_b = sb < 0;
    dim.value = std::acos(std::clamp((sa * ax) * (sb * bx) + (sa * ay) * (sb * by), -1.0, 1.0));
    double biu = sa * ax + sb * bx;
    double biv = sa * ay + sb * by;
    const double bil = std::hypot(biu, biv);
    if (bil < 1e-9) {
        biu = -sa * ay;
        biv = sa * ax;
    } else {
        biu /= bil;
        biv /= bil;
    }
    const double radius = std::max(10 * px, std::hypot(wx, wy));
    result.shift = QPointF(biu * (radius - 30 * px), biv * (radius - 30 * px));
    result.ok = dim.value > 1e-6;
    return result;
}

int NgSketcher::undo_depth() {
    try {
        const QJsonObject state = QJsonDocument::fromJson(QByteArray::fromStdString(
            document_.query(R"({"query":"document"})"))).object();
        return state.value(QStringLiteral("undo_depth")).toInt(-1);
    } catch (const KernelError &) {
        return -1;
    }
}

void NgSketcher::merge_undo_since(int depth, const QString &label) {
    // The steps above `depth` (one per mouse move) become a single Undo.
    if (depth < 0 || undo_depth() <= depth + 1) {
        return;
    }
    try {
        document_.command(json({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                {QStringLiteral("label"), label}}).toStdString());
    } catch (const KernelError &) {
    }
}

void NgSketcher::on_drag_to(double u, double v) {
    if (!active_ || drag_kind_ == DragKind::None) {
        return;
    }
    if (drag_kind_ == DragKind::Window) {
        drag_moved_ = true;
        window_to(u, v);
        return;
    }
    const double du = u - drag_last_[0];
    const double dv = v - drag_last_[1];
    if (drag_kind_ == DragKind::Dimension) {
        QPointF shift = dim_shift_.value(drag_id_);
        shift += QPointF(du, dv);
        dim_shift_.insert(drag_id_, shift);
        drag_last_[0] = u;
        drag_last_[1] = v;
        drag_moved_ = true;
        rebuild_overlay();
        show();
        return;
    }
    if (drag_depth_ < 0) {
        drag_depth_ = undo_depth();   // the first step of this drag
    }
    QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("sketch.drag")}, {QStringLiteral("sketch"), uid_}};
    if (drag_kind_ == DragKind::Text) {
        command.insert(QStringLiteral("cmd"), QStringLiteral("sketch.move"));
        command.insert(QStringLiteral("texts"), QJsonArray{drag_id_});
        command.insert(QStringLiteral("by"), QJsonArray{du, dv});
        text_selected_ = drag_id_;
    } else if (drag_kind_ == DragKind::Point) {
        command.insert(QStringLiteral("entity"), drag_id_);
        command.insert(QStringLiteral("to"), QJsonArray{u, v});
    } else {
        // All of the sketch's own curves together: with only the constraints that give it its shape, it moves whole;
        // what is anchored or fixed holds back, as far as the constraints say.
        QJsonArray entities;
        // On a drawing sheet, which holds many unrelated shapes, grabbing one of the picked moves just the picked.
        const QStringList picked = surface_.draws_curves() ? selected_curves() : QStringList();
        if (picked.contains(drag_id_)) {
            entities = QJsonArray::fromStringList(picked);
        } else {
            for (const Curve &curve : curves_) {
                if (!curve.axis) {
                    entities.append(curve.id);
                }
            }
        }
        if (entities.isEmpty()) {
            return;
        }
        command.insert(QStringLiteral("entities"), entities);
        command.insert(QStringLiteral("by"), QJsonArray{du, dv});
    }
    drag_last_[0] = u;
    drag_last_[1] = v;
    if (run(json(command))) {
        drag_moved_ = true;
        reload();
        if (surface_.draws_curves()) {
            emit changed();   // the sheet prints the curves: it follows the mouse
        }
    } else {
        drag_kind_ = DragKind::None;
    }
}

void NgSketcher::on_drag_end(double u, double v) {
    const DragKind kind = drag_kind_;
    drag_kind_ = DragKind::None;
    if (kind == DragKind::Window) {
        // What lies in the window joins the picks (as clicks add to them).
        const std::vector<Pick> hits = picks_in_window(drag_start_[0], drag_start_[1], u, v);
        const double lo_u = std::min(drag_start_[0], u), hi_u = std::max(drag_start_[0], u);
        const double lo_v = std::min(drag_start_[1], v), hi_v = std::max(drag_start_[1], v);
        window_texts_.clear();
        for (const auto &[id, poly] : text_shapes_) {
            const bool inside = std::all_of(poly.begin(), poly.end(), [&](const std::array<double, 2> &p) {
                return p[0] >= lo_u && p[0] <= hi_u && p[1] >= lo_v && p[1] <= hi_v;
            });
            const QString text = id;
            // (a text has one outline per letter: it is taken only when all of them lie in the window)
            if (inside && std::all_of(text_shapes_.begin(), text_shapes_.end(), [&](const auto &other) {
                    return other.first != text || std::all_of(other.second.begin(), other.second.end(), [&](const std::array<double, 2> &p) {
                               return p[0] >= lo_u && p[0] <= hi_u && p[1] >= lo_v && p[1] <= hi_v;
                           });
                }) && !window_texts_.contains(text)) {
                window_texts_.append(text);
            }
        }
        clear_window();
        if (!window_texts_.isEmpty()) {
            reload();   // the texts taken are drawn lit
        }
        related_.clear();
        selected_constraints_.clear();
        for (const Pick &hit : hits) {
            const auto known = std::find_if(selection_.begin(), selection_.end(), [&hit](const Pick &p) { return p.id == hit.id; });
            if (known == selection_.end()) {
                selection_.push_back(hit);
            }
        }
        draw_selection();
        {
        QStringList all;
        for (const Pick &p : selection_) {
            all.append(p.id);
        }
        emit items_picked(all);   // the last one is the main one; the tree lights them all
    }
        emit status(QCoreApplication::translate("cadcat", "%1 element(s) picked").arg(selection_.size()));
        try_pending_constraint();
        return;
    }
    if (!active_ || kind == DragKind::None || !drag_moved_) {
        drag_depth_ = -1;
        return;
    }
    if (kind == DragKind::Point) {
        anchor_point(drag_id_, u, v);   // let go on the origin or an axis: the point is anchored there
        reload();
    }
    if (drag_depth_ >= 0) {
        merge_undo_since(drag_depth_, kind == DragKind::Point ? QStringLiteral("Move point")
                                      : kind == DragKind::Text ? QStringLiteral("Move text") : QStringLiteral("Move sketch"));
        drag_depth_ = -1;
    }
    if (kind != DragKind::Dimension) {
        emit changed();
    }
}

void NgSketcher::on_double_click(double u, double v) {
    // A double click on the value of a dimension changes it.
    if (!active_) {
        return;
    }
    if (spline_tool(tool_) && spline_pts_.size() >= 2) {
        finish_spline();   // a double click ends the spline
        return;
    }
    // The first click of the two has drawn the last line; the chain ends there. (A chain with no line yet goes on.)
    if (tool_ == Tool::Line && clicks_ > 0 && !chain_start_id_.isEmpty()) {
        cancel_in_flight();
        clear_picks();
        draw_selection();
        return;
    }
    for (const DimHit &hit : dim_hits_) {
        if (hit.sign && std::hypot(hit.u - u, hit.v - v) <= 14 * surface_.sketch_scale() && edit_pattern(hit.id)) {
            return;   // the sign of a pattern: its definition opens again
        }
    }
    const double reach_here = 30 * surface_.sketch_scale();
    const DimHit *best = nullptr;
    double best_distance = reach_here;
    for (const DimHit &hit : dim_hits_) {
        if (hit.sign) {
            continue;
        }
        const double distance = std::hypot(hit.u - u, hit.v - v);
        if (distance <= best_distance) {
            best_distance = distance;
            best = &hit;
        }
    }
    if (best == nullptr) {
        emit status(QCoreApplication::translate("cadcat", "no dimension value near the double click (%1 known)").arg(dim_hits_.size()));
        return;
    }
    const QString id = best->id;
    for (const Dim &dim : dims_) {
        if (dim.id == id && (dim.driven || dim.follower)) {
            emit status(dim.follower ? QCoreApplication::translate("cadcat", "This dimension follows %1: change the dimension without brackets").arg(dim.name)
                                     : QCoreApplication::translate("cadcat", "A reference dimension only shows the size: its value cannot be edited"));
            return;   // as in classic CAD
        }
    }
    change_dimension_value(id, best->value, best->is_signed);
}

void NgSketcher::change_dimension_value(const QString &id, double value, bool is_signed) {
    bool is_angle = false;
    for (const Dim &dim : dims_) {
        is_angle = is_angle || (dim.id == id && dim.type == QLatin1String("angle"));
    }
    if (is_angle) {
        value = value * 180.0 / 3.14159265358979323846;
    }
    if (!ask_value(is_angle ? QCoreApplication::translate("cadcat", "Angle (degrees)") : QCoreApplication::translate("cadcat", "Dimension value (mm)"), value, is_signed)) {
        return;
    }
    if (is_angle) {
        value = value * 3.14159265358979323846 / 180.0;
    }
    for (const Dim &dim : dims_) {
        if (dim.id == id && dim.type == QLatin1String("point_line_distance") && (value < 0) != (dim.value < 0)) {
            // The other side of the line: the dimension holds the point where it is, so it is taken off, the point
            // put across, and the dimension made again.
            const QString point_id = dim.point;
            const QString line_id = dim.line;
            if (!run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")},
                           {QStringLiteral("sketch"), uid_},
                           {QStringLiteral("items"), QJsonArray{id}}}))) {
                return;
            }
            reload();
            if (flip_point_side(point_id, line_id)) {
                run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")},
                          {QStringLiteral("sketch"), uid_},
                          {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), QStringLiteral("point_line_distance")},
                                                                     {QStringLiteral("point"), point_id},
                                                                     {QStringLiteral("line"), line_id}}},
                          {QStringLiteral("value"), std::abs(value)}}));
            }
            reload();
            emit changed();
            return;
        }
    }
    if (is_signed && value < 0) {
        value = -value;   // a point from a line: the value is the size, the side is where the point lies
    }
    if (value <= kTiny) {
        return;
    }
    if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_dimension")},
                  {QStringLiteral("sketch"), uid_},
                  {QStringLiteral("dimension"), id},
                  {QStringLiteral("value"), value}}))) {
        reload();
        emit changed();
    }
}

void NgSketcher::on_escape() {
    // The classic Esc ends the running command and nothing more: what is in flight is taken back, a drawing tool gives
    // way to Select, and the picks of Select are let go. The sketch is left by Exit (the sketch tool bar).
    if (spline_tool(tool_) && spline_pts_.size() >= 2) {
        finish_spline();   // Esc ends a spline that has its points
        return;
    }
    if (!pending_constraint_.isEmpty()) {
        pending_constraint_.clear();   // the constraint waiting for its elements is given up
        emit status(QCoreApplication::translate("cadcat", "constraint given up"));
        return;
    }
    if (chain_arc_ != ChainArc::None) {
        chain_arc_ = ChainArc::None;   // the arc of the chain is given up, the line goes on
        arc_step_ = 0;
        draw_selection();
        emit status(QCoreApplication::translate("cadcat", "click to draw, Esc ends the line, Esc again leaves"));
        return;
    }
    if (clicks_ > 0 || !more_first_.isEmpty() || !dim_first_.isEmpty() || !fillet_first_.isEmpty() || !dim_lines_.isEmpty() || translating_ || rotating_ || scaling_ || offsetting_ || connecting_) {
        cancel_in_flight();
        clear_picks();
        draw_selection();
        return;
    }
    if (tool_ != Tool::Select) {
        set_tool(Tool::Select);
        emit tool_changed(static_cast<int>(Tool::Select));
        return;
    }
    if (!selection_.empty() || !related_.empty()) {
        clear_picks();
        draw_selection();
        emit items_picked({});
    }
}

void NgSketcher::on_context(double u, double v, const QPoint &global) {
    if (!active_) {
        return;
    }
    if (spline_tool(tool_) && spline_pts_.size() >= 2) {
        finish_spline();
        return;
    }
    if (tool_ == Tool::Dimension && !dim_lines_.isEmpty()) {
        // The classic menu of a dimension in the making.
        QTimer::singleShot(0, this, [this, global] {
            const bool two = dim_lines_.size() == 2;
            QMenu menu(surface_.widget());
            QAction *reference = menu.addAction(QCoreApplication::translate("cadcat", "Reference"));
            reference->setCheckable(true);
            reference->setChecked(dim_reference_);
            reference->setToolTip(QCoreApplication::translate("cadcat", "The dimension only shows the size (in brackets) and holds nothing"));
            QAction *distance = nullptr;
            QAction *symmetry = nullptr;
            if (two) {
                distance = menu.addAction(QCoreApplication::translate("cadcat", "Distance"));
                distance->setCheckable(true);
                distance->setChecked(dim_distance_);
                distance->setToolTip(QCoreApplication::translate("cadcat", "The distance of the two lines instead of their angle: they are made parallel"));
                symmetry = menu.addAction(QCoreApplication::translate("cadcat", "Allow symmetry line"));
                symmetry->setToolTip(QCoreApplication::translate("cadcat", "Click a third line: the two lines become symmetric about it"));
            }
            // Until the dimension is placed it can become a constraint of the same elements instead (the classic menu of a dimension in the making).
            const bool points = dim_lines_[0].startsWith(QLatin1String("p:"));
            QAction *direction[3] = {nullptr, nullptr, nullptr};
            if (points && two && dim_lines_[1].startsWith(QLatin1String("p:"))) {
                menu.addSeparator();
                direction[0] = menu.addAction(QCoreApplication::translate("cadcat", "Horizontal Measure Direction"));
                direction[1] = menu.addAction(QCoreApplication::translate("cadcat", "Vertical Measure Direction"));
                direction[2] = menu.addAction(QCoreApplication::translate("cadcat", "Aligned (the distance)"));
            }
            // A point and a line, or two points: held together, or aligned (no dimension).
            QAction *hold_together = nullptr, *hold_horizontal = nullptr, *hold_vertical = nullptr;
            if (points && two) {
                menu.addSeparator();
                hold_together = menu.addAction(QCoreApplication::translate("cadcat", "Coincidence"));
                if (dim_lines_[1].startsWith(QLatin1String("p:"))) {
                    hold_horizontal = menu.addAction(QCoreApplication::translate("cadcat", "Horizontal alignment"));
                    hold_vertical = menu.addAction(QCoreApplication::translate("cadcat", "Vertical alignment"));
                }
            }
            std::vector<std::pair<QAction *, QString>> relations;
            const auto relation = [&](const QString &title, const QString &kind) { relations.push_back({menu.addAction(title), kind}); };
            const auto kind_of = [this](const QString &id) {
                const Curve *curve = curve_by_id(id);
                return curve == nullptr ? NgSketchCurve::Kind::Polyline : curve->kind;
            };
            const bool round_first = !points && (kind_of(dim_lines_[0]) == NgSketchCurve::Kind::Circle || kind_of(dim_lines_[0]) == NgSketchCurve::Kind::Arc);
            const bool line_first = !points && kind_of(dim_lines_[0]) == NgSketchCurve::Kind::Line;
            if (!two && line_first) {
                menu.addSeparator();
                relation(QCoreApplication::translate("cadcat", "Horizontal"), QStringLiteral("horizontal"));
                relation(QCoreApplication::translate("cadcat", "Vertical"), QStringLiteral("vertical"));
            } else if (two) {
                const bool round_second = kind_of(dim_lines_[1]) == NgSketchCurve::Kind::Circle || kind_of(dim_lines_[1]) == NgSketchCurve::Kind::Arc;
                const bool line_second = kind_of(dim_lines_[1]) == NgSketchCurve::Kind::Line;
                menu.addSeparator();
                if (line_first && line_second) {
                    relation(QCoreApplication::translate("cadcat", "Parallelism"), QStringLiteral("parallel"));
                    relation(QCoreApplication::translate("cadcat", "Perpendicularity"), QStringLiteral("perpendicular"));
                    relation(QCoreApplication::translate("cadcat", "Coincidence"), QStringLiteral("collinear"));
                    relation(QCoreApplication::translate("cadcat", "Equal length"), QStringLiteral("equal"));
                } else if (round_first && round_second) {
                    relation(QCoreApplication::translate("cadcat", "Coincidence"), QStringLiteral("coincide_round"));
                    relation(QCoreApplication::translate("cadcat", "Concentricity"), QStringLiteral("concentric"));
                    relation(QCoreApplication::translate("cadcat", "Tangency"), QStringLiteral("tangent"));
                    relation(QCoreApplication::translate("cadcat", "Equal radius"), QStringLiteral("equal"));
                } else if ((line_first && round_second) || (round_first && line_second)) {
                    relation(QCoreApplication::translate("cadcat", "Tangency"), QStringLiteral("tangent"));
                }
            }
            menu.addSeparator();
            menu.addAction(QCoreApplication::translate("cadcat", "Position Dimension"));
            QAction *chosen = menu.exec(global);
            if (chosen != nullptr && (chosen == hold_together || chosen == hold_horizontal || chosen == hold_vertical)) {
                const QString first = dim_lines_[0].mid(2);
                const bool second_point = dim_lines_[1].startsWith(QLatin1String("p:"));
                const QString second = second_point ? dim_lines_[1].mid(2) : dim_lines_[1];
                dim_lines_.clear();
                dim_point_mode_ = 0;
                dim_shift_.remove(QStringLiteral("pending"));
                QJsonObject constraint;
                if (chosen == hold_together) {
                    constraint = QJsonObject{{QStringLiteral("type"), QStringLiteral("coincident")}, {QStringLiteral("point"), first}, {QStringLiteral("entity"), second}};
                } else {
                    constraint = QJsonObject{{QStringLiteral("type"), chosen == hold_horizontal ? QStringLiteral("horizontal_points") : QStringLiteral("vertical_points")},
                                             {QStringLiteral("a"), first}, {QStringLiteral("b"), second}};
                }
                if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")}, {QStringLiteral("sketch"), uid_}, {QStringLiteral("constraint"), constraint}}))) {
                    reload();
                    emit changed();
                }
                rebuild_overlay();
                show();
                return;
            }
            for (int mode = 0; mode < 3; ++mode) {
                if (chosen != nullptr && chosen == direction[mode]) {
                    dim_point_mode_ = mode == 0 ? 1 : mode == 1 ? 2 : 3;
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            for (const auto &entry : relations) {
                if (chosen == entry.first) {
                    const QStringList ids = dim_lines_;
                    dim_lines_.clear();
                    dim_symmetry_ = false;
                    dim_shift_.remove(QStringLiteral("pending"));
                    selection_.clear();
                    for (const QString &id : ids) {
                        selection_.push_back({id, false});
                    }
                    if (entry.second == QLatin1String("coincide_round")) {
                        // Two circles or arcs made one: the same centre and the same radius.
                        apply_constraint(QStringLiteral("concentric"));
                        selection_.clear();
                        for (const QString &id : ids) {
                            selection_.push_back({id, false});
                        }
                        apply_constraint(QStringLiteral("equal"));
                    } else {
                        apply_constraint(entry.second);
                    }
                    clear_picks();
                    rebuild_overlay();
                    show();
                    return;
                }
            }
            if (chosen == reference) {
                dim_reference_ = reference->isChecked();
            } else if (chosen != nullptr && chosen == distance) {
                dim_distance_ = distance->isChecked();
            } else if (chosen != nullptr && chosen == symmetry && dim_lines_.size() == 2) {
                dim_symmetry_ = true;
                emit status(QCoreApplication::translate("cadcat", "Click the line of symmetry"));
            }
            rebuild_overlay();
            show();
        });
        return;
    }
    for (const DimHit &hit : dim_hits_) {
        if (!hit.sign || std::hypot(hit.u - u, hit.v - v) > 14 * surface_.sketch_scale()) {
            continue;
        }
        const QString pattern_id = hit.id;
        bool known = false;
        for (const Pattern &pattern : patterns_) {
            known = known || pattern.id == pattern_id;
        }
        if (!known) {
            continue;
        }
        QTimer::singleShot(0, this, [this, pattern_id, global] {
            QMenu menu(surface_.widget());
            QAction *edit = menu.addAction(QCoreApplication::translate("cadcat", "Edit pattern..."));
            QAction *free_copies = menu.addAction(QCoreApplication::translate("cadcat", "Make the copies independent"));
            QAction *chosen = menu.exec(global);
            if (chosen == edit) {
                edit_pattern(pattern_id);
            } else if (chosen == free_copies) {
                // The pattern is taken off: the copies stay as plain geometry.
                if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_},
                              {QStringLiteral("items"), QJsonArray{pattern_id}}}))) {
                    reload();
                    emit changed();
                }
            }
        });
        return;
    }
    if (tool_ == Tool::Select || tool_ == Tool::Dimension) {
        // A right click on the value of a dimension: its name and its value or expression.
        const DimHit *best = nullptr;
        double best_distance = 30 * surface_.sketch_scale();
        for (const DimHit &hit : dim_hits_) {
            const double distance = std::hypot(hit.u - u, hit.v - v);
            if (!hit.sign && distance <= best_distance) {
                best_distance = distance;
                best = &hit;
            }
        }
        if (best != nullptr) {
            const QString id = best->id;
            // Opened after the button is let go, or the release would take the first entry at once.
            QTimer::singleShot(0, this, [this, id, global] {
                QMenu menu(surface_.widget());
                QAction *rename = menu.addAction(QCoreApplication::translate("cadcat", "Rename..."));
                QAction *expression = menu.addAction(QCoreApplication::translate("cadcat", "Value or expression..."));
                bool locked = false;
                for (const Dim &dim : dims_) {
                    if (dim.id == id) {
                        locked = dim.driven || dim.follower;
                    }
                }
                expression->setEnabled(!locked);   // a follower's or a reference's value is not edited
                QAction *detach = nullptr;
                for (const Dim &dim : dims_) {
                    if (dim.id == id && dim.follower) {
                        detach = menu.addAction(QCoreApplication::translate("cadcat", "Remove dependency (holds its own value)"));
                    }
                }
                // A radius is a diameter and the other way round: the same size, written the other way.
                QAction *as_radius = nullptr, *as_diameter = nullptr;
                for (const Dim &dim : dims_) {
                    if (dim.id == id && (dim.type == QLatin1String("radius") || dim.type == QLatin1String("diameter"))) {
                        menu.addSeparator();
                        as_radius = menu.addAction(QCoreApplication::translate("cadcat", "Radius"));
                        as_radius->setCheckable(true);
                        as_radius->setChecked(dim.type == QLatin1String("radius"));
                        as_diameter = menu.addAction(QCoreApplication::translate("cadcat", "Diameter"));
                        as_diameter->setCheckable(true);
                        as_diameter->setChecked(dim.type == QLatin1String("diameter"));
                        as_radius->setEnabled(!locked && dim.type != QLatin1String("radius"));
                        as_diameter->setEnabled(!locked && dim.type != QLatin1String("diameter"));
                    }
                }
                QAction *chosen = menu.exec(global);
                if (chosen != nullptr && chosen == as_radius) {
                    switch_round_dimension(id, QStringLiteral("radius"));
                } else if (chosen != nullptr && chosen == as_diameter) {
                    switch_round_dimension(id, QStringLiteral("diameter"));
                } else if (chosen == rename) {
                    rename_dimension(id);
                } else if (chosen == expression) {
                    edit_dimension_expression(id);
                } else if (detach != nullptr && chosen == detach) {
                    detach_dimension(id);
                }
            });
            return;
        }
        emit status(QCoreApplication::translate("cadcat", "no dimension near (%1 values known)").arg(dim_hits_.size()));
    }
    // What is pasted from this menu lands where it was opened.
    has_cursor_ = true;
    cursor_[0] = u;
    cursor_[1] = v;
    if (tool_ == Tool::Select) {
        const Point *under_point = point_near(u, v);
        const Curve *under_curve = under_point == nullptr ? curve_near(u, v) : nullptr;
        // Over a drawing sheet, and on an empty place of a part's sketch: Copy, Paste, Show, Delete. An element not yet
        // picked is picked first; one of the picked stands for them all.
        if (surface_.draws_curves() || (under_point == nullptr && under_curve == nullptr)) {
            const QString under = under_point != nullptr ? under_point->id : under_curve != nullptr ? under_curve->id : QString();
            if (const QString text = under.isEmpty() ? text_at(u, v) : QString(); !text.isEmpty() && !text_picked(text)) {
                clear_picks();
                text_selected_ = text;
                reload();
                draw_selection();
            }
            bool picked = under.isEmpty();
            for (const Pick &pick : selection_) {
                picked = picked || pick.id == under;
            }
            if (!picked) {
                selection_.clear();
                selection_.push_back({under, under_point != nullptr});
                draw_selection();
            }
            clipboard_menu(global);
            return;
        }
    }
    if (drawing_tool() && (clicks_ > 0 || (point_near(u, v) == nullptr && curve_near(u, v) == nullptr))) {
        emit chain_menu_requested(global);   // how to draw on: arcs for a line in flight, the Construction switch
        return;
    }
    {
        // A right click on one of several picked elements is on all of them.
        bool on_picked = false;
        const Point *clicked_point = point_near(u, v);
        const Curve *clicked_curve = clicked_point == nullptr ? curve_near(u, v) : nullptr;
        for (const Pick &pick : selection_) {
            on_picked = on_picked || (clicked_point != nullptr && pick.id == clicked_point->id)
                        || (clicked_curve != nullptr && pick.id == clicked_curve->id);
        }
        if (selection_.size() > 1 && on_picked) {
            int curves = 0, constructions = 0, lines = 0;
            for (const Pick &pick : selection_) {
                if (const Curve *curve = pick.point ? nullptr : curve_by_id(pick.id)) {
                    ++curves;
                    constructions += curve->construction ? 1 : 0;
                    lines += curve->kind == NgSketchCurve::Kind::Line ? 1 : 0;
                }
            }
            QStringList info;
            info << QCoreApplication::translate("cadcat", "Elements: %1").arg(selection_.size())
                 << QCoreApplication::translate("cadcat", "Curves: %1 (lines %2)").arg(curves).arg(lines)
                 << QCoreApplication::translate("cadcat", "Construction elements: %1").arg(constructions);
            draw_selection();
            emit context_requested(global, QCoreApplication::translate("cadcat", "%1 elements").arg(selection_.size()), QStringLiteral("selection"),
                                   curves > 0 && constructions == curves, info.join(QLatin1Char('\n')));
            return;
        }
    }
    // The element under the click is picked, then its menu is asked for.
    selection_.clear();
    QString name;
    QString kind;
    bool construction = false;
    QStringList info;
    const double scale = 1.0;
    Q_UNUSED(scale);
    if (const Point *point = point_near(u, v)) {
        selection_.push_back({point->id, true});
        int index = 0;
        for (const Point &p : points_) {
            if (!p.axis && p.id != origin_id_ && ++index && p.id == point->id) {
                break;
            }
        }
        name = QStringLiteral("Point.%1").arg(index);
        kind = QStringLiteral("point");
        info << QCoreApplication::translate("cadcat", "Type: Point") << QCoreApplication::translate("cadcat", "Position: %1, %2 mm").arg(point->u, 0, 'f', 3).arg(point->v, 0, 'f', 3)
             << QCoreApplication::translate("cadcat", "Fixed: %1").arg(point->fixed ? QCoreApplication::translate("cadcat", "yes") : QCoreApplication::translate("cadcat", "no"))
             << QCoreApplication::translate("cadcat", "Constrained: %1").arg(point->constrained ? QCoreApplication::translate("cadcat", "yes") : QCoreApplication::translate("cadcat", "no"));
    } else if (const Curve *curve = curve_near(u, v)) {
        selection_.push_back({curve->id, false});
        int index = 0;
        for (const Curve &c : curves_) {
            if (!c.axis && c.kind == curve->kind && ++index && c.id == curve->id) {
                break;
            }
        }
        const bool line = curve->kind == NgSketchCurve::Kind::Line;
        const bool arc = curve->kind == NgSketchCurve::Kind::Arc;
        kind = line ? QStringLiteral("line") : arc ? QStringLiteral("arc") : QStringLiteral("circle");
        name = QStringLiteral("%1.%2").arg(line ? QCoreApplication::translate("cadcat", "Line") : arc ? QCoreApplication::translate("cadcat", "Arc") : QCoreApplication::translate("cadcat", "Circle")).arg(index);
        construction = curve->construction;
        info << QCoreApplication::translate("cadcat", "Type: %1").arg(line ? QCoreApplication::translate("cadcat", "Line") : arc ? QCoreApplication::translate("cadcat", "Arc") : QCoreApplication::translate("cadcat", "Circle"));
        if (line) {
            info << QCoreApplication::translate("cadcat", "Length: %1 mm").arg(std::hypot(curve->b[0] - curve->a[0], curve->b[1] - curve->a[1]), 0, 'f', 3)
                 << QCoreApplication::translate("cadcat", "From: %1, %2").arg(curve->a[0], 0, 'f', 3).arg(curve->a[1], 0, 'f', 3)
                 << QCoreApplication::translate("cadcat", "To: %1, %2").arg(curve->b[0], 0, 'f', 3).arg(curve->b[1], 0, 'f', 3);
        } else {
            info << QCoreApplication::translate("cadcat", "Center: %1, %2").arg(curve->a[0], 0, 'f', 3).arg(curve->a[1], 0, 'f', 3)
                 << QCoreApplication::translate("cadcat", "Radius: %1 mm").arg(curve->radius, 0, 'f', 3);
        }
        info << QCoreApplication::translate("cadcat", "Construction element: %1").arg(construction ? QCoreApplication::translate("cadcat", "yes") : QCoreApplication::translate("cadcat", "no"))
             << QCoreApplication::translate("cadcat", "Fully constrained: %1").arg(curve->constrained ? QCoreApplication::translate("cadcat", "yes") : QCoreApplication::translate("cadcat", "no"));
    } else {
        draw_selection();
        return;
    }
    draw_selection();
    emit context_requested(global, name, kind, construction, info.join(QLatin1Char('\n')));
}

void NgSketcher::delete_selection() {
    QJsonArray items;
    if (!selected_constraints_.isEmpty()) {
        for (const QString &id : selected_constraints_) {
            items.append(id);
        }
    } else {
        for (const Pick &pick : selection_) {
            items.append(pick.id);
        }
        if (!text_selected_.isEmpty()) {
            items.append(text_selected_);
        }
        for (const QString &id : window_texts_) {
            if (!items.contains(id)) {
                items.append(id);
            }
        }
    }
    if (items.isEmpty()) {
        return;
    }
    // A symmetry sign stands for two dimensions: both go.
    {
        const QJsonArray picked = items;
        for (const Symmetry &symmetry : symmetries_) {
            if (symmetry.dims.size() == 2 && picked.contains(symmetry.dims.first()) && !picked.contains(symmetry.dims.last())) {
                items.append(symmetry.dims.last());
                if (!symmetry.apex.isEmpty()) {
                    items.append(symmetry.apex);
                }
            }
        }
    }
    if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), uid_}, {QStringLiteral("items"), items}}))) {
        clear_picks();
        reload();
        emit changed();
        emit items_picked({});
    }
}

void NgSketcher::set_selection_construction(bool on) {
    QJsonArray curves;
    for (const Pick &pick : selection_) {
        if (!pick.point) {
            curves.append(pick.id);
        }
    }
    if (curves.isEmpty()) {
        return;
    }
    if (run(json({{QStringLiteral("cmd"), QStringLiteral("sketch.set_construction")}, {QStringLiteral("sketch"), uid_},
                  {QStringLiteral("curves"), curves}, {QStringLiteral("construction"), on}}))) {
        reload();
        emit changed();
    }
}

} // namespace cadcat
