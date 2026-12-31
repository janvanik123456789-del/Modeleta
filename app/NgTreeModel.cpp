// SPDX-License-Identifier: MIT
#include <cmath>
#include "NgTreeModel.hpp"

#include "NgNames.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <functional>

namespace cadcat {

namespace {

const QString kRoot = QStringLiteral("C0");   // the root component's uid

QString text(const QJsonObject &object, const char *key) {
    return object.value(QLatin1String(key)).toString();
}

// ---- Part (STROM.md §1) ---------------------------------------------------------------

// The state of a timeline feature: an error beats suppression, which beats a warning.
NgNodeState feature_state(const QJsonObject &feature) {
    const QString status = text(feature, "status");
    if (!text(feature, "error").isEmpty() || status == QLatin1String("error")) {
        return NgNodeState::Error;
    }
    if (feature.value(QStringLiteral("suppressed")).toBool()) {
        return NgNodeState::Suppressed;
    }
    if (status == QLatin1String("rolled_back")) {
        return NgNodeState::RolledBack;
    }
    if (status == QLatin1String("warning")) {
        return NgNodeState::Warning;
    }
    return NgNodeState::Normal;
}

// The classic kind of a feature (the part of its name before the number), "" when classic CAD has none for
// it. STROM.md §1.4 lists the names; a cut makes a Pad a Pocket and a Shaft a Groove.
QString classic_kind(const QString &type, const QString &operation) {
    if ((type == QLatin1String("base") && operation == QLatin1String("surface")) || (type == QLatin1String("move") && operation == QLatin1String("surfacelink"))) {
        return QStringLiteral("Surface");
    }
    if (type == QLatin1String("construction_axis") && operation == QLatin1String("revolution_axis")) {
        return QStringLiteral("Axis");
    }
    const bool cut = operation == QLatin1String("cut");
    static const QHash<QString, QString> kinds = {
        {"sketch", "Sketch"},
        {"hole", "Hole"},
        {"thread", "Thread"},
        {"fillet", "Edge Fillet"},
        {"chamfer", "Chamfer"},
        {"shell", "Shell"},
        {"draft", QT_TRANSLATE_NOOP("cadcat", "Basic Draft")},
        {"offset_face", "Thickness"},
        {"replace_face", "Replace Face"},
        {"delete_face", "Remove Face"},
        {"move_face", "Move Face"},
        {"split_body", "Split"},
        {"mirror", "Mirror"},
        {"rectangular_pattern", "RectPattern"}, {"thicken", "ThickSurface"}, {"close_surface", "CloseSurface"},
        {"circular_pattern", "CircPattern"},
        {"pattern_at_points", "User Pattern"},
        {"path_pattern", "CurvePattern"},
        {"rib", QT_TRANSLATE_NOOP("cadcat", "Rib")},
        {"web", "Stiffener"},
        {"loft", "Multi-sections Solid"},
        {"scale", "Scaling"},
        {"align", "Axis to Axis"},
        {"coordinate_system", "Axis System"},
        {"base", "Solid"},   // a solid that came ready (a STEP file): a dead solid, no history (a surface is "Surface", below)
        {"construction_plane", "Plane"},
        {"construction_axis", "Line"},
        {"line", "Line"},
        {"spline", "Spline"},
        {"corner", "Corner"}, {"connect_curve", "Connect"}, {"curve_move", "Translate"}, {"polyline", "Polyline"}, {"circle", "Circle"}, {"helix_curve", "Helix"}, {"spiral_curve", "Spiral"}, {"curve_copy", "Curve"}, {"split", "Split"}, {"split_curve", "Split"}, {"trim_curve", "Trim"}, {"join", "Join"}, {"join_curve", "Join"}, {"fill", "Fill"}, {"boundary", "Boundary"}, {"extract", "Extract"}, {"blend", "Blend"}, {"extrapolate", "Extrapol"}, {"heal", "Healing"},
        {"construction_point", "Point"},
        {"ruled_surface", QT_TRANSLATE_NOOP("cadcat", "Extrude")},   // a strip off an edge, made by the Extruded Surface
        {"curve_extrude", QT_TRANSLATE_NOOP("cadcat", "Extrude")},   // a surface from a line, made by the Extruded Surface
        {"curve_sweep", QT_TRANSLATE_NOOP("cadcat", "Sweep")},
        {"curve_revolve", QT_TRANSLATE_NOOP("cadcat", "Revolve")},   // a surface from a curve, made by the Revolution Surface
        {"offset_surface", "Offset"},
        {"intersect", "Intersect"},
        {"multi_loft", "Multi-sections Surface"},
        {"project_curve", "Project"},
    };
    if (type == QLatin1String("extrude")) {
        return operation == QLatin1String("surface") ? QCoreApplication::translate("cadcat", "Extrude") : cut ? QCoreApplication::translate("cadcat", "Pocket") : QCoreApplication::translate("cadcat", "Pad");   // a surface extrusion is Surface's Extrude
    }
    if (type == QLatin1String("sweep")) {
        return operation == QLatin1String("surface") ? QCoreApplication::translate("cadcat", "Sweep") : cut ? QCoreApplication::translate("cadcat", "Slot") : QCoreApplication::translate("cadcat", "Rib");
    }
    if (type == QLatin1String("revolve")) {
        return operation == QLatin1String("surface") ? QCoreApplication::translate("cadcat", "Revolve") : cut ? QCoreApplication::translate("cadcat", "Groove") : QCoreApplication::translate("cadcat", "Shaft");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("symmetry")) {
        return QStringLiteral("Symmetry");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("rotate")) {
        return QStringLiteral("Rotate");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("affinity")) {
        return QStringLiteral("Affinity");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("scaling")) {
        return QStringLiteral("Scaling");
    }
    if (type == QLatin1String("move") && operation == QLatin1String("translate")) {
        return QStringLiteral("Translate");
    }
    if (type == QLatin1String("move") && operation == QLatin1String("link")) {
        return QStringLiteral("Solid");   // a copy pasted With Link: it follows its source
    }
    if (type == QLatin1String("combine")) {
        return cut ? QStringLiteral("Remove")
                   : operation == QLatin1String("intersect") ? QStringLiteral("Intersect")
                                                             : QStringLiteral("Add");
    }
    const QString kind = kinds.value(type);
    return kind.isEmpty() ? kind : QCoreApplication::translate("cadcat", kind.toUtf8().constData());   // the vocabulary (translations/)
}

// The key of a feature's icon (STROM.md section 6): the classic feature kinds, the rest is `feature`.
QString icon_key(const QString &type, const QString &operation) {
    const bool cut = operation == QLatin1String("cut");
    if (type == QLatin1String("extrude")) {
        return operation == QLatin1String("surface") ? QStringLiteral("gs_extrude") : cut ? QStringLiteral("pocket") : QStringLiteral("pad");
    }
    if (type == QLatin1String("ruled_surface") || type == QLatin1String("curve_extrude")) {
        return QStringLiteral("gs_extrude");
    }
    if (type == QLatin1String("curve_revolve")) {
        return QStringLiteral("gs_revolve");
    }
    if (type == QLatin1String("sweep")) {
        return operation == QLatin1String("surface") ? QStringLiteral("gs_sweep") : cut ? QStringLiteral("slot") : QStringLiteral("rib");
    }
    if (type == QLatin1String("revolve")) {
        return operation == QLatin1String("surface") ? QStringLiteral("gs_revolve") : cut ? QStringLiteral("groove") : QStringLiteral("shaft");
    }
    if (type == QLatin1String("base") && operation.startsWith(QLatin1String("ext"))) {
        return QStringLiteral("solid_") + operation;   // _extlink, _extstale, _extbroken
    }
    if (type == QLatin1String("base") && operation == QLatin1String("surface")) {
        return QStringLiteral("gs_fill_dead");   // surfaces that came ready
    }
    if (type == QLatin1String("base")) {
        return QStringLiteral("solid_dead");   // a ready solid (a STEP file, Paste Special > As Result): a grey block with a red flash
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("symmetry")) {
        return QStringLiteral("gs_symmetry");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("rotate")) {
        return QStringLiteral("gs_rotate");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("affinity")) {
        return QStringLiteral("gs_affinity");
    }
    if ((type == QLatin1String("move") || type == QLatin1String("curve_move")) && operation == QLatin1String("scaling")) {
        return QStringLiteral("gs_scaling");
    }
    if (type == QLatin1String("move") && operation == QLatin1String("translate")) {
        return QStringLiteral("gs_translate");
    }
    if (type == QLatin1String("move") && operation == QLatin1String("surfacelink")) {
        return QStringLiteral("gs_fill_link");   // a surface that follows its source
    }
    if (type == QLatin1String("move") && operation == QLatin1String("link")) {
        return QStringLiteral("solid_link");   // the same block with a blue arrow: it follows its source
    }
    if (type == QLatin1String("combine")) {
        return cut ? QStringLiteral("remove")
                   : operation == QLatin1String("intersect") ? QStringLiteral("intersect")
                                                             : QStringLiteral("add");
    }
    static const QHash<QString, QString> keys = {
        {"sketch", "sketch"}, {"hole", "hole"}, {"thread", "hole"}, {"fillet", "fillet"},
        {"chamfer", "chamfer"}, {"shell", "shell"}, {"offset_face", "thickness"}, {"move_face", "move_face"}, {"delete_face", "remove_face"}, {"draft", "draft"},
        {"mirror", "mirror"}, {"rectangular_pattern", "pattern"}, {"circular_pattern", "pattern"},
        {"pattern_at_points", "pattern"}, {"path_pattern", "pattern"}, {"rib", "rib"}, {"web", "rib"}, {"loft", "loft"},
        {"coordinate_system", "axis_system"}, {"construction_plane", "plane"},
        {"construction_axis", "line"}, {"construction_point", "point"}, {"line", "line"}, {"spline", "gs_spline"}, {"corner", "gs_corner"}, {"connect_curve", "gs_connect"}, {"curve_move", "gs_translate"}, {"polyline", "gs_polyline"}, {"circle", "gs_circle"}, {"helix_curve", "gs_helix"}, {"spiral_curve", "gs_spiral"}, {"curve_copy", "gs_spline"}, {"curve_sweep", "gs_sweep"}, {"split", "gs_split"}, {"split_curve", "gs_split"}, {"trim", "gs_trim"}, {"trim_curve", "gs_trim"}, {"join", "gs_join"}, {"join_curve", "gs_join"}, {"fill", "gs_fill"}, {"boundary", "gs_boundary"}, {"extract", "gs_extract"}, {"intersect", "gs_intersect"}, {"multi_loft", "gs_loft"}, {"project_curve", "gs_project"}, {"offset_surface", "gs_offset"}, {"blend", "gs_blend"}, {"heal", "gs_heal"}, {"extrapolate", "gs_extrapolate"},
    };
    if (type == QLatin1String("sketch") && (operation == QLatin1String("dead") || operation.startsWith(QLatin1String("ext")))) {
        return QStringLiteral("sketch_") + operation;   // the sketch with the red flash, or the green arrow
    }
    const QString key = keys.value(type, QStringLiteral("feature"));
    // Wireframe imported or pasted as a result is fixed in place: its icon wears the closed padlock, a linked one the open one.
    if (type.startsWith(QLatin1String("construction_")) || type == QLatin1String("line") || type == QLatin1String("spline") || type == QLatin1String("corner") || type == QLatin1String("connect_curve") || type == QLatin1String("curve_move")
        || type == QLatin1String("polyline") || type == QLatin1String("circle") || type == QLatin1String("helix_curve") || type == QLatin1String("spiral_curve") || type == QLatin1String("curve_copy") || type == QLatin1String("split_curve") || type == QLatin1String("trim_curve") || type == QLatin1String("join_curve") || type == QLatin1String("boundary")) {
        if (operation == QLatin1String("dead")) {
            return key + QStringLiteral("_dead");
        }
        if (operation == QLatin1String("link")) {
            return key + QStringLiteral("_link");
        }
        if (operation.startsWith(QLatin1String("ext"))) {
            return key + QStringLiteral("_") + operation;   // the green arrow, with a red dot when the source changed
        }
    }
    return key;
}

// The name the kernel gives a feature of a type when nobody names it: the type in CamelCase and a
// number (`Extrude3`; the construction features are `Plane2`, `Axis1`, `Point1`).
bool has_default_name(const QString &type, const QString &name) {
    static const QHash<QString, QString> aliases = {
        {"construction_plane", "Plane"}, {"project_curve", "Project"}, {"construction_axis", "Axis"}, {"construction_point", "Point"}, {"curve_copy", "Curve"}, {"curve_sweep", QT_TRANSLATE_NOOP("cadcat", "Sweep")}, {"curve_revolve", QT_TRANSLATE_NOOP("cadcat", "Revolve")}, {"split_curve", "Split"}, {"trim_curve", "Trim"}, {"join_curve", "Join"}, {"extrapolate", "Extrapol"}, {"heal", "Healing"}, {"blend", "Blend"}, {"boundary", "Boundary"},
    };
    QString base = aliases.value(type);
    if (base.isEmpty()) {
        bool upper = true;
        for (const QChar c : type) {
            if (c == QLatin1Char('_')) {
                upper = true;
                continue;
            }
            base += upper ? c.toUpper() : c;
            upper = false;
        }
    }
    if (!name.startsWith(base)) {
        return false;
    }
    const QString rest = name.mid(base.size());
    if (rest.isEmpty()) {
        return false;
    }
    for (const QChar c : rest) {
        if (!c.isDigit()) {
            return false;
        }
    }
    return true;
}

// `classic` is the classic name when the kernel's name is a default one, "" otherwise: a name the user
// chose stays as they wrote it.
NgTreeNode feature_node(const QJsonObject &feature, const QString &classic) {
    NgTreeNode node;
    node.kind = NgNodeKind::Feature;
    node.label = (!classic.isEmpty() && has_default_name(text(feature, "type"), text(feature, "name")))
                     ? classic
                     : text(feature, "name");
    node.uid = text(feature, "uid");
    node.state = feature_state(feature);
    node.suppressed = feature.value(QStringLiteral("suppressed")).toBool();
    // The tooltip says what the row is; a failed feature says why.
    const QString error = text(feature, "error");
    node.tooltip = error.isEmpty()
                       ? QStringLiteral("%1 - %2").arg(text(feature, "type"), text(feature, "status"))
                       : short_text(error);
    if (error.isEmpty() && node.state == NgNodeState::Warning) {
        // A warning says what it is about, as an error does.
        QStringList said;
        for (const QJsonValue &notice : feature.value(QStringLiteral("notices")).toArray()) {
            const QString message = notice.toObject().value(QStringLiteral("message")).toString();
            if (!message.isEmpty() && !said.contains(message)) {
                said << message;
            }
        }
        if (!said.isEmpty()) {
            node.tooltip = short_text(said.join(QChar::LineFeed));
        }
    }
    return node;
}

NgTreeNode sketch_folder(const QString &label, const QString &icon) {
    NgTreeNode folder;
    folder.kind = NgNodeKind::SketchFolder;
    folder.label = label;
    folder.icon = icon;
    return folder;
}

NgTreeNode sketch_item(const QString &label, const QString &icon, const QString &item_id = QString()) {
    NgTreeNode item;
    item.item_id = item_id;
    item.kind = NgNodeKind::SketchItem;
    item.label = label;
    item.icon = icon;
    return item;
}

// The numeric part of an id such as `k12` or `c3`, for the order things were made in.
int id_number(const QString &id) {
    return id.mid(1).toInt();
}

// What the `sketch` query says a sketch holds, as the three folders classic CAD shows under it.
QVector<NgTreeNode> sketch_children(const QJsonObject &sketch) {
    QVector<NgTreeNode> out;

    NgTreeNode axes = sketch_folder(QStringLiteral("AbsoluteAxis"), QStringLiteral("axis_system"));
    axes.children.append(sketch_item(QStringLiteral("Origin"), QStringLiteral("point")));
    axes.children.append(sketch_item(QStringLiteral("HDirection"), QStringLiteral("line")));
    axes.children.append(sketch_item(QStringLiteral("VDirection"), QStringLiteral("line")));
    out.append(axes);

    // Geometry: every curve, and the points that are no end or centre of a curve; numbered per kind
    // in the order the kernel lists them.
    const QJsonArray entities = sketch.value(QStringLiteral("entities")).toArray();
    QSet<QString> used_points;
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        for (const char *key : {"start", "end", "center"}) {
            const QString point = text(entity, key);
            if (!point.isEmpty()) {
                used_points.insert(point);
            }
        }
    }
    const QString sketch_uid = text(sketch, "uid");
    QSet<QString> helpers;   // hidden helper geometry made for dimensions: not listed
    for (const QJsonValue &id : sketch.value(QStringLiteral("helpers")).toArray()) {
        helpers.insert(id.toString());
    }
    const auto item_id = [&sketch_uid](const QString &id) { return sketch_uid.isEmpty() ? QString() : sketch_uid + QLatin1Char('/') + id; };
    NgTreeNode geometry = sketch_folder(QStringLiteral("Geometry"), QStringLiteral("geometry"));
    QHash<QString, int> counted;
    // A spline held tangent or smooth to a curve at both ends is a Connect curve (a blend).
    QHash<QString, int> joins;
    for (const QJsonValue &row : sketch.value(QStringLiteral("constraints")).toArray()) {
        const QJsonObject join = row.toObject();
        const QString join_type = text(join, "type");
        if (join_type == QLatin1String("tangent") || join_type == QLatin1String("smooth")) {
            ++joins[text(join, "a")];
        }
    }
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        const QString type = text(entity, "type");
        if (helpers.contains(text(entity, "id"))) {
            continue;
        }
        if (type == QLatin1String("point") && used_points.contains(text(entity, "id"))) {
            continue;
        }
        if (type == QLatin1String("point") && entity.value(QStringLiteral("fixed")).toBool(false)) {
            const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
            if (at.size() >= 2 && std::abs(at.at(0).toDouble()) < 1e-9 && std::abs(at.at(1).toDouble()) < 1e-9) {
                continue;   // the origin: AbsoluteAxis shows it, it is no geometry of the person's
            }
        }
        const bool connect_curve = type == QLatin1String("spline") && joins.value(text(entity, "id")) >= 2;
        const QString kind = type.isEmpty()                       ? QStringLiteral("Curve")
                             : connect_curve                      ? QStringLiteral("Connect")
                             : type.contains(QLatin1String("spline")) ? QStringLiteral("Spline")
                                                                      : QString(type.left(1).toUpper() + type.mid(1));
        const bool construction = entity.value(QStringLiteral("construction")).toBool(false);
        const QString icon = construction                                 ? QStringLiteral("construction")   // dashed: auxiliary
                             : type == QLatin1String("point")            ? QStringLiteral("point")
                             : type == QLatin1String("circle")           ? QStringLiteral("geo_circle")
                             : type == QLatin1String("arc")              ? QStringLiteral("geo_arc")
                             : type == QLatin1String("ellipse")          ? QStringLiteral("sk_ellipse")
                             : connect_curve                             ? QStringLiteral("sk_connect")
                             : type.contains(QLatin1String("spline"))    ? QStringLiteral("sk_spline")
                                                                         : QStringLiteral("line");
        geometry.children.append(
            sketch_item(QStringLiteral("%1.%2").arg(kind).arg(++counted[kind]), icon, item_id(text(entity, "id"))));
    }
    // Texts are no entities: a row each, after the curves.
    int text_number = 0;
    for (const QJsonValue &value : sketch.value(QStringLiteral("texts")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString id = QStringLiteral("t%1").arg(row.value(QStringLiteral("id")).toVariant().toString().remove(QLatin1Char('t')));
        QString written = text(row, "text").simplified();
        if (written.size() > 20) {
            written = written.left(20) + QStringLiteral("...");
        }
        const QString label = QStringLiteral("Text.%1").arg(++text_number);
        geometry.children.append(sketch_item(written.isEmpty() ? label : QStringLiteral("%1 (%2)").arg(label, written),
                                             QStringLiteral("sk_text"), item_id(id)));
    }
    if (!geometry.children.isEmpty()) {
        out.append(geometry);
    }

    // Constraints: constraints and dimensions share one id sequence (k1, k2 ...), which is the order
    // they were made in; classic CAD numbers them with one counter through the folder.
    QVector<QJsonObject> rows;
    for (const char *key : {"constraints", "dimensions"}) {
        for (const QJsonValue &value : sketch.value(QLatin1String(key)).toArray()) {
            rows.append(value.toObject());
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const QJsonObject &a, const QJsonObject &b) {
        return id_number(text(a, "id")) < id_number(text(b, "id"));
    });
    NgTreeNode constraints = sketch_folder(QStringLiteral("Constraints"), QStringLiteral("constraints"));
    int counter = 0;
    for (const QJsonObject &row : rows) {
        // A dimension the person named shows its name after the row's: Radius.7 (rad).
        QString given;
        if (row.value(QStringLiteral("value")).isString()) {
            static const QRegularExpression automatic(QStringLiteral("^d\\d+$"));
            const QString name = row.value(QStringLiteral("value")).toString();
            if (!automatic.match(name).hasMatch()) {
                given = QStringLiteral(" (%1)").arg(name);
            }
        }
        constraints.children.append(sketch_item(
            QStringLiteral("%1.%2%3").arg(classic_sketch_constraint_kind(text(row, "type"))).arg(++counter).arg(given),
            sketch_constraint_icon(text(row, "type")), item_id(text(row, "id"))));
    }
    {
        // Patterns (an array that follows its originals): a row each, opened again with a double click.
        int pattern_number = 0;
        for (const QJsonValue &value : sketch.value(QStringLiteral("patterns")).toArray()) {
            const QJsonObject row = value.toObject();
            const QJsonValue counts = row.value(QStringLiteral("count"));
            const QJsonArray count = counts.toArray();
            const int n1 = counts.isArray() ? (count.size() > 0 ? count[0].toInt(1) : 1) : counts.toInt(1);
            const int n2 = counts.isArray() && count.size() > 1 ? count[1].toInt(1) : 1;
            const bool circular = row.value(QStringLiteral("type")).toString() == QLatin1String("circular");
            constraints.children.append(sketch_item(
                QStringLiteral("%1.%2 (%3x%4)").arg(circular ? QStringLiteral("Circular Pattern") : QStringLiteral("Pattern")).arg(++pattern_number).arg(n1).arg(n2),
                QStringLiteral("sk_translate"), item_id(text(row, "id"))));
        }
    }
    {
        // Offsets (the kernel's, following their originals): a row each, opened again with a double click.
        int offset_number = 0;
        for (const QJsonValue &value : sketch.value(QStringLiteral("offsets")).toArray()) {
            const QJsonObject row = value.toObject();
            const double distance = row.value(QStringLiteral("value")).toObject().value(QStringLiteral("value")).toDouble();
            constraints.children.append(sketch_item(QStringLiteral("Offset.%1 (%2)").arg(++offset_number).arg(distance, 0, 'g', 6),
                                                    QStringLiteral("sk_offset"), item_id(text(row, "id"))));
        }
    }
    if (!constraints.children.isEmpty()) {
        out.append(constraints);
    }
    return out;
}

NgTreeNode body_node(const QJsonObject &body) {
    NgTreeNode node;
    node.kind = NgNodeKind::Body;
    node.icon = QStringLiteral("body");
    node.label = text(body, "name");
    node.uid = text(body, "uid");
    if (!body.value(QStringLiteral("visible")).toBool(true)) {
        node.state = NgNodeState::Hidden;
    }
    return node;
}

} // namespace

QString sketch_constraint_icon(const QString &type) {
    // The sign the sketch draws for it; sizes and angles are dimensions.
    static const QHash<QString, QString> signs = {
        {"horizontal", "sk_horizontal"}, {"horizontal_points", "sk_horizontal"}, {"vertical", "sk_vertical"},
        {"vertical_points", "sk_vertical"}, {"parallel", "sk_parallel"}, {"perpendicular", "sk_perpendicular"},
        {"coincident", "sk_coincident"}, {"tangent", "sk_tangent"}, {"equal", "sk_equal"},
        {"concentric", "sk_concentric"}, {"midpoint", "sk_midpoint"}, {"collinear", "sk_collinear"},
        {"symmetric", "sk_symmetric"}, {"fixed", "sk_fix"}, {"fix", "sk_fix"},
    };
    const auto found = signs.constFind(type);
    if (found != signs.constEnd()) {
        return *found;
    }
    static const QSet<QString> sizes = {"length", "radius", "diameter", "distance", "angle", "horizontal_distance",
                                        "vertical_distance", "point_line_distance", "line_distance"};
    return sizes.contains(type) ? QStringLiteral("dimension") : QStringLiteral("constraint");
}

QString classic_sketch_constraint_kind(const QString &type) {
    static const QHash<QString, QString> names = {
        {"horizontal", "Horizontality"}, {"vertical", "Verticality"}, {"parallel", "Parallelism"},
        {"perpendicular", "Perpendicularity"}, {"coincident", "Coincidence"}, {"midpoint", "Middle Point"},
        {"equal", "Equality"}, {"tangent", "Tangency"}, {"fixed", "Fix"}, {"symmetric", "Symmetry"},
        {"concentric", "Concentricity"}, {"length", "Length"}, {"radius", "Radius"},
        {"diameter", "Diameter"}, {"distance", "Distance"}, {"angle", "Angle"},
    };
    const auto found = names.constFind(type);
    if (found != names.constEnd()) {
        return *found;
    }
    QString words;   // `some_new_kind` -> `Some New Kind`
    bool upper = true;
    for (const QChar c : type) {
        if (c == QLatin1Char('_')) {
            words += QLatin1Char(' ');
            upper = true;
            continue;
        }
        words += upper ? c.toUpper() : c;
        upper = false;
    }
    return words;
}

QString classic_constraint_kind(const QString &row_type) {
    if (row_type == QLatin1String("align")) {
        return QStringLiteral("Coincidence");
    }
    if (row_type == QLatin1String("angle")) {
        return QStringLiteral("Angle");
    }
    if (row_type == QLatin1String("tangent")) {
        return QStringLiteral("Contact");
    }
    return QStringLiteral("Constraint");
}

QString classic_feature_name(const QString &type, int ordinal, const QString &operation) {
    const QString kind = classic_kind(type, operation);
    return kind.isEmpty() ? QString() : QStringLiteral("%1.%2").arg(kind).arg(ordinal);
}

QJsonArray bodies_of(const QJsonDocument &answer) {
    return answer.isArray() ? answer.array()
                            : answer.object().value(QStringLiteral("bodies")).toArray();
}

namespace {

// The kept measures (docs/MERENI.md): a folder at the end of the tree, one row each, grey while hidden.
void append_measures(NgTreeNode &root, const NgTreeAnswers &answers) {
    if (answers.measures.isEmpty()) {
        return;
    }
    NgTreeNode folder;
    folder.kind = NgNodeKind::MeasureFolder;
    folder.label = QStringLiteral("Measures");
    folder.icon = QStringLiteral("measure_item");
    folder.uid = QStringLiteral("measures");
    for (const QJsonValue &value : answers.measures) {
        const QJsonObject row = value.toObject();
        NgTreeNode node;
        node.kind = NgNodeKind::Measure;
        node.label = text(row, "label");
        node.uid = text(row, "id");
        node.icon = text(row, "type") == QLatin1String("item") ? QStringLiteral("measure_item")
                    : text(row, "type") == QLatin1String("inertia") ? QStringLiteral("measure_inertia")
                                                                    : QStringLiteral("measure_between");
        if (!row.value(QStringLiteral("visible")).toBool(true)) {
            node.state = NgNodeState::Hidden;
        }
        folder.children.append(node);
    }
    root.children.append(folder);
}

// The drawings (docs/VYKRESY.md): a folder after the measures, one row each; a double-click opens the sheet.
void append_drawings(NgTreeNode &root, const NgTreeAnswers &answers) {
    if (answers.drawings.isEmpty()) {
        return;
    }
    NgTreeNode folder;
    folder.kind = NgNodeKind::DrawingFolder;
    folder.label = QStringLiteral("Drawings");
    folder.icon = QStringLiteral("drawing_view");
    folder.uid = QStringLiteral("drawings");
    for (const QJsonValue &value : answers.drawings) {
        const QJsonObject row = value.toObject();
        NgTreeNode node;
        node.kind = NgNodeKind::Drawing;
        node.label = text(row, "name");
        node.uid = text(row, "id");
        node.icon = QStringLiteral("drawing_view");
        folder.children.append(node);
    }
    root.children.append(folder);
}

// The section analyses kept in the document, as Mitcad lists them; the one shown cuts the view.
void append_analyses(NgTreeNode &root, const NgTreeAnswers &answers) {
    NgTreeNode folder;
    folder.kind = NgNodeKind::AnalysisFolder;
    folder.label = QCoreApplication::translate("cadcat", "Analysis");
    folder.icon = QStringLiteral("modeleta_section");
    folder.uid = QStringLiteral("analyses");
    for (const QJsonValue &value : answers.analyses) {
        const QJsonObject row = value.toObject();
        if (text(row, "type") != QLatin1String("section")) {
            continue;
        }
        NgTreeNode node;
        node.kind = NgNodeKind::Analysis;
        node.label = text(row, "name");
        node.uid = text(row, "name");
        node.icon = QStringLiteral("modeleta_section");
        if (!row.value(QStringLiteral("visible")).toBool()) {
            node.state = NgNodeState::Hidden;
        }
        folder.children.append(node);
    }
    // the measures kept on request are results of analysis too: they stand in the same node
    for (int i = 0; i < root.children.size(); ++i) {
        if (root.children.at(i).kind == NgNodeKind::MeasureFolder) {
            folder.children.prepend(root.children.takeAt(i));
            break;
        }
    }
    if (!folder.children.isEmpty()) {
        root.children.append(folder);
    }
}

} // namespace

QHash<QString, QString> classic_labels(const QJsonArray &features, const std::function<QString(const QJsonObject &)> &operation_of) {
    QVector<QJsonObject> made;
    for (const QJsonValue &value : features) {
        made.append(value.toObject());
    }
    const auto number = [](const QJsonObject &feature) { return text(feature, "uid").mid(1).toInt(); };
    std::stable_sort(made.begin(), made.end(), [&number](const QJsonObject &a, const QJsonObject &b) { return number(a) < number(b); });
    // The names given already: "Point.3" holds its number whatever else is deleted.
    QHash<QString, int> counted;
    static const QRegularExpression given(QStringLiteral(R"(^(.*\S)\.(\d+)$)"));
    for (const QJsonObject &feature : made) {
        const QRegularExpressionMatch match = given.match(text(feature, "name"));
        if (match.hasMatch()) {
            int &highest = counted[match.captured(1)];
            highest = std::max(highest, match.captured(2).toInt());
        }
    }
    QHash<QString, QString> labels;
    for (const QJsonObject &feature : made) {
        const QString name = text(feature, "name");
        if (given.match(name).hasMatch()) {
            continue;
        }
        const QString kind = classic_kind(text(feature, "type"), operation_of(feature));
        if (kind.isEmpty()) {
            continue;
        }
        const int next = ++counted[kind];   // (a feature the user renamed still takes its number)
        if (has_default_name(text(feature, "type"), name)) {
            labels.insert(text(feature, "uid"), QStringLiteral("%1.%2").arg(kind).arg(next));
        }
    }
    return labels;
}

NgTreeNode build_part_tree(const QString &title, const NgTreeAnswers &answers) {
    NgTreeNode root;
    root.kind = NgNodeKind::Root;
    root.icon = QStringLiteral("part");
    root.label = title;

    // The classic part carries its three origin datums from its first second, in this
    // order and in lower case (05_CAT.jpg). The kernel names the same planes "xy",
    // "yz" and "xz" - the classic "zx plane" is the kernel's "xz".
    static const struct { const char *name; const char *plane; } datums[3] = {
        {"xy plane", "xy"}, {"yz plane", "yz"}, {"zx plane", "xz"},
    };
    for (const auto &datum : datums) {
        NgTreeNode node;
        node.kind = NgNodeKind::Datum;
        // Coloured like the axis arrows of the compass: the plane's normal is Z (blue), X (red), Y (green).
        node.icon = QStringLiteral("plane_") + (QLatin1String(datum.plane) == QLatin1String("xz")
                                                    ? QStringLiteral("zx")
                                                    : QString::fromLatin1(datum.plane));
        node.label = QString::fromLatin1(datum.name);
        node.plane = QString::fromLatin1(datum.plane);
        root.children.append(node);
    }

    const QJsonArray features = answers.timeline.value(QStringLiteral("features")).toArray();

    // "Axis Systems" exists only for a part that has a coordinate system, takes its place
    // after the datums and before the first feature, and opens closed (STROM.md §7.6).
    bool has_axes = false;
    for (const QJsonValue &value : features) {
        if (text(value.toObject(), "type") == QLatin1String("coordinate_system")) {
            has_axes = true;
            break;
        }
    }
    NgTreeNode axes;
    axes.kind = NgNodeKind::AxisFolder;
    axes.icon = QStringLiteral("axis_folder");
    axes.label = QStringLiteral("Axis Systems");
    axes.collapsed_by_default = true;

    // The features in timeline order, each body hung on the feature that made it:
    // the body uid "F4.b0" names its feature "F4".
    QVector<NgTreeNode> feature_nodes;
    QVector<bool> in_axes;
    QHash<QString, int> index_of;
    // Classic CAD numbers the features of each kind on their own (Pad.1, Pad.2, Edge Fillet.1).
    const auto operation_of = [&answers](const QJsonObject &feature) {
        const QString uid = text(feature, "uid");
        return text(feature, "type") == QLatin1String("combine") ? answers.combines.value(uid).value(QStringLiteral("operation")).toString()
                                                                 : answers.operations.value(uid);
    };
    const QHash<QString, QString> labels = classic_labels(features, operation_of);
    for (const QJsonValue &value : features) {
        const QJsonObject feature = value.toObject();
        const QString uid = text(feature, "uid");
        const QString type = text(feature, "type");
        const QString operation = operation_of(feature);
        index_of.insert(uid, feature_nodes.size());
        feature_nodes.append(feature_node(feature, labels.value(uid)));
        feature_nodes.last().icon = icon_key(type, operation);
        if (type == QLatin1String("sketch") && answers.sketches.contains(uid)) {
            feature_nodes.last().children = sketch_children(answers.sketches.value(uid));
            feature_nodes.last().collapsed_by_default = true;   // classic CAD shows a sketch closed
        }
        in_axes.append(type == QLatin1String("coordinate_system"));
    }
    // The current feature (Define In Work Object): the last one before the marker, which is the
    // last of all when nothing is rolled back. The kernel's `marker` counts the features before it.
    // An answer without a marker (the kernel always sends one) marks nothing.
    if (!feature_nodes.isEmpty() && answers.timeline.contains(QStringLiteral("marker"))) {
        const int marker = answers.timeline.value(QStringLiteral("marker")).toInt();
        const int current = qBound(0, marker, int(feature_nodes.size())) - 1;
        if (current >= 0) {
            feature_nodes[current].current = true;
        }
    }
    // A sketch hangs under the feature made from it (STROM.md §1.3): the FIRST feature that uses it
    // owns it, provided the sketch is older; later users only refer to it. The timeline row of a
    // feature lists the sketches it uses in `sketches`. A sketch nobody owns stays on the first level.
    QVector<int> owner_of(feature_nodes.size(), -1);   // for a sketch: the feature that owns it
    QVector<QVector<int>> owned(feature_nodes.size()); // for a feature: its sketches, in order
    for (int i = 0; i < features.size(); ++i) {
        for (const QJsonValue &used : features.at(i).toObject().value(QStringLiteral("sketches")).toArray()) {
            const auto at = index_of.constFind(used.toString());
            if (at == index_of.constEnd()) {
                continue;
            }
            const int j = *at;
            const bool is_sketch = text(features.at(j).toObject(), "type") == QLatin1String("sketch");
            if (is_sketch && j < i && owner_of.at(j) < 0) {
                owner_of[j] = i;
                owned[i].append(j);
            }
        }
    }
    for (int i = 0; i < feature_nodes.size(); ++i) {
        if (owned.at(i).isEmpty()) {
            continue;
        }
        QVector<NgTreeNode> children;   // its sketches
        for (const int j : owned.at(i)) {
            children.append(feature_nodes.at(j));
        }
        children += feature_nodes.at(i).children;   // (nothing else hangs there yet)
        feature_nodes[i].children = children;
    }

    if (has_axes) {
        root.children.append(axes);
    }
    NgTreeNode *folder = has_axes ? &root.children.last() : nullptr;

    // The classic part always has a PartBody and every feature lives inside a body (Part Design help,
    // "Part Body", "Body"). The kernel keeps one timeline: a feature whose operation is new_body
    // (or, for kinds without an operation, one that owns a result body) is where a body is born.
    // The first birth is the PartBody, later ones Body.2, Body.3 ... standing beside it. Features
    // go into the active body (the last one born, or the target of the last Boolean operation) -
    // the kernel does not say which body a join or cut worked on, so this is the classic own rule.
    QHash<QString, QString> body_names;   // birth feature uid -> the kernel's name of its (first) body
    // A feature that makes several bodies at once (a STEP file of one part with several solids) hands
    // the others over as bodies of their own: classic CAD lists each solid as a body beside the first.
    QHash<QString, QVector<QPair<QString, QString>>> more_bodies;   // birth feature uid -> (body uid, name)
    QHash<QString, QVector<QJsonObject>> meshes;   // birth feature uid -> its mesh bodies: shown in "Meshes"
    QHash<QString, QMap<int, QPair<QString, QString>>> born_bodies;   // birth feature uid -> its bodies in order: (uid, name)
    for (const QJsonValue &value : answers.bodies) {
        const QJsonObject body = value.toObject();
        const QString body_uid = text(body, "uid");
        const QString birth = body_uid.section(QLatin1Char('.'), 0, 0);
        if (body.value(QStringLiteral("mesh")).toBool()) {   // (the plain bodies query says it so, without `kind`)
            meshes[birth].append(body);
            continue;
        }
        born_bodies[birth].insert(body_uid.section(QLatin1Char('.'), 1).mid(1).toInt(), {body_uid, text(body, "name")});
    }
    // A body a Boolean used up is no longer among the kernel's bodies; it keeps its row, to stand under that operation.
    for (const QJsonObject &def : std::as_const(answers.combines)) {
        for (const QJsonValue &tool : def.value(QStringLiteral("tools")).toArray()) {
            const QString body_uid = tool.toString();
            auto &of_birth = born_bodies[body_uid.section(QLatin1Char('.'), 0, 0)];
            const int number = body_uid.section(QLatin1Char('.'), 1).mid(1).toInt();
            if (!body_uid.isEmpty() && !of_birth.contains(number)) {
                of_birth.insert(number, {body_uid, QString()});
            }
        }
    }
    for (auto it = born_bodies.cbegin(); it != born_bodies.cend(); ++it) {
        for (const auto &body : std::as_const(it.value())) {
            if (!body_names.contains(it.key())) {
                body_names.insert(it.key(), body.second);
            } else {
                more_bodies[it.key()].append(body);
            }
        }
    }
    struct Pending { int body; int child; QVector<int> tools; };
    QVector<NgTreeNode> bodies(1);   // [0] is the PartBody
    bodies[0].kind = NgNodeKind::PartBody;
    bodies[0].icon = QStringLiteral("body");
    bodies[0].label = QStringLiteral("PartBody");
    QVector<int> lonely_sketches;   // sketches after the last feature, no Pad uses them yet: they wait in the work object
    int last_real = -1;             // the last feature that is not a sketch of its own (or an axis system)
    for (int i = 0; i < feature_nodes.size(); ++i) {
        if (owner_of.at(i) < 0 && text(features.at(i).toObject(), "type") != QLatin1String("sketch") && !in_axes.at(i)) {
            last_real = i;
        }
    }
    QVector<NgTreeNode> wireframe;   // points, planes and axes are no part of a solid: they stand beside the bodies
    NgTreeNode mesh_set;
    mesh_set.kind = NgNodeKind::MeshSet;
    mesh_set.icon = QStringLiteral("mesh_set");
    mesh_set.label = QCoreApplication::translate("cadcat", "Meshes");
    mesh_set.uid = QStringLiteral("meshset");
    QHash<QString, int> body_of_feature;   // birth feature uid -> its body
    QHash<QString, int> row_of_body;       // kernel body uid -> its row (a feature may bring several bodies)
    QVector<Pending> pending;
    bool any_birth = false;
    int active = 0;
    QSet<QString> in_sets;
    for (const QJsonValue &set : answers.geo_sets.value(QStringLiteral("sets")).toArray()) {
        for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
            in_sets.insert(member.toString());
        }
    }
    // A hidden element is greyed like a hidden body: a wireframe element or a sketch by its own light bulb, a surface of a set when
    // all its bodies are hidden.
    for (int i = 0; i < feature_nodes.size(); ++i) {
        const QJsonObject feature = features.at(i).toObject();
        const QString uid = text(feature, "uid");
        // (a sketch a feature has used is hidden by default, set by the user or not: it is as grey as a hidden element)
        bool hidden = feature.contains(QStringLiteral("visible")) && !feature.value(QStringLiteral("visible")).toBool(true);
        if (!hidden && in_sets.contains(uid)) {
            int own = 0, off = 0;
            for (const QJsonValue &value : answers.bodies) {
                const QJsonObject body = value.toObject();
                if (text(body, "uid").section(QLatin1Char('.'), 0, 0) == uid) {
                    ++own;
                    off += !body.value(QStringLiteral("visible")).toBool(true);
                }
            }
            hidden = own > 0 && own == off;
        }
        if (hidden && (feature_nodes.at(i).state == NgNodeState::Normal || feature_nodes.at(i).state == NgNodeState::Warning)) {
            feature_nodes[i].state = NgNodeState::Hidden;
        }
    }
    // The sketches that hang under their features were copied before this: they take the grey of their own light bulb too.
    for (int i = 0; i < feature_nodes.size(); ++i) {
        for (NgTreeNode &child : feature_nodes[i].children) {
            const auto at = index_of.constFind(child.uid);
            if (at != index_of.constEnd() && *at != i && owner_of.at(*at) == i) {
                child.state = feature_nodes.at(*at).state;
            }
        }
    }
    for (int i = 0; i < feature_nodes.size(); ++i) {
        if (owner_of.at(i) >= 0) {
            continue;   // a sketch hangs under its feature
        }
        const QJsonObject feature = features.at(i).toObject();
        const QString uid = text(feature, "uid");
        const QString type = text(feature, "type");
        // An axis system belongs in the folder, not in a body.
        if (in_axes.at(i) && folder != nullptr) {
            folder->children.append(feature_nodes.at(i));
            continue;
        }
        // A mesh (STL) is no solid of a PartBody: its bodies stand in "Meshes", each with its feature.
        if (!in_sets.contains(uid) && meshes.contains(uid) && !body_names.contains(uid)) {
            bool first = true;
            for (const QJsonObject &row : meshes.value(uid)) {
                NgTreeNode mesh;
                mesh.kind = NgNodeKind::Body;
                mesh.icon = QStringLiteral("body");
                mesh.uid = text(row, "uid");
                mesh.label = text(row, "name").isEmpty() ? QStringLiteral("Mesh.%1").arg(mesh_set.children.size() + 1) : text(row, "name");
                if (!row.value(QStringLiteral("visible")).toBool(true)) {
                    mesh.state = NgNodeState::Hidden;
                }
                mesh.icon = QStringLiteral("mesh_body");
                NgTreeNode shown = feature_nodes.at(i);
                shown.current = false;
                shown.icon = QStringLiteral("mesh_part");
                // The kind's own name ("Solid.1") is a solid's: a mesh is Mesh.1. A name the user gave stays.
                if (shown.label.startsWith(classic_kind(QStringLiteral("base"), QString()) + QLatin1Char('.'))) {
                    shown.label = QStringLiteral("Mesh.%1").arg(mesh_set.children.size() + 1);
                }
                if (!first) {
                    shown.uid.clear();
                    shown.children.clear();
                }
                first = false;
                mesh.children.append(shown);
                mesh_set.children.append(mesh);
            }
            continue;
        }
        // An element of a Geometrical Set (a surface) makes no row of a body: it is shown in its set.
        // A pattern's copies make no rows of bodies: as classic CAD shows it, the pattern stands in the body of what it patterns.
        const bool born = !in_sets.contains(uid) && type != QLatin1String("rectangular_pattern") && type != QLatin1String("circular_pattern")
                          && (answers.operations.value(uid) == QLatin1String("new_body")
                              || (type != QLatin1String("extrude") && type != QLatin1String("revolve") && type != QLatin1String("sweep")
                                  && type != QLatin1String("combine") && body_names.contains(uid)));
        if (born) {
            if (!any_birth) {
                any_birth = true;   // the first body is the PartBody; a name the user gave it stays
                bodies[0].uid = uid + QStringLiteral(".b0");   // the kernel body it stands for
                const QString kernel_name = body_names.value(uid);
                if (!kernel_name.isEmpty() && !has_default_name(QStringLiteral("body"), kernel_name)) {
                    bodies[0].label = kernel_name;
                }
            } else {
                NgTreeNode body;
                body.kind = NgNodeKind::Body;
                body.icon = QStringLiteral("body");
                body.label = QStringLiteral("Body.%1").arg(bodies.size() + 1);
                body.uid = uid + QStringLiteral(".b0");
                const QString kernel_name = body_names.value(uid);
                if (!kernel_name.isEmpty() && !has_default_name(QStringLiteral("body"), kernel_name)) {
                    body.label = kernel_name;   // the user named it
                }
                bodies.append(body);
                active = bodies.size() - 1;
            }
            body_of_feature.insert(uid, active);
            row_of_body.insert(uid + QStringLiteral(".b0"), active);
            for (const auto &more : more_bodies.value(uid)) {
                NgTreeNode extra;
                extra.kind = NgNodeKind::Body;
                extra.icon = QStringLiteral("body");
                extra.label = more.second.isEmpty() ? QStringLiteral("Body.%1").arg(bodies.size() + 1) : more.second;
                extra.uid = more.first;
                // The solid is the same imported feature's: the body shows it too, as a row without actions
                // (the feature itself stands under the first body).
                NgTreeNode shown = feature_nodes.at(i);
                shown.uid.clear();
                shown.current = false;
                shown.children.clear();
                extra.children.append(shown);
                row_of_body.insert(more.first, int(bodies.size()));
                bodies.append(extra);   // `active` stays on the body the feature was born in
            }
        }
        if (type == QLatin1String("combine")) {
            const QJsonObject def = answers.combines.value(uid);
            const auto row_of = [&](const QString &body_uid, int otherwise) {
                return row_of_body.value(body_uid, body_of_feature.value(body_uid.section(QLatin1Char('.'), 0, 0), otherwise));
            };
            const int target = row_of(def.value(QStringLiteral("target")).toString(), active);
            QVector<int> tools;
            for (const QJsonValue &tool : def.value(QStringLiteral("tools")).toArray()) {
                const int at = row_of(tool.toString(), -1);
                if (at > 0 && at != target) {
                    tools.append(at);
                }
            }
            bodies[target].children.append(feature_nodes.at(i));
            pending.append({target, int(bodies[target].children.size()) - 1, tools});
            active = target;
        } else if (type == QLatin1String("sketch") && i > last_real) {
            lonely_sketches.append(i);
        } else if (type.startsWith(QLatin1String("construction_")) || type == QLatin1String("line")) {
            wireframe.append(feature_nodes.at(i));
        } else {
            int into = active;   // the body the shell made it in, else the one the timeline worked in last
            const QString wanted = answers.feature_body.value(uid);
            for (int b = 0; b < bodies.size() && !wanted.isEmpty(); ++b) {
                if (bodies.at(b).uid == wanted) {
                    into = b;
                }
            }
            bodies[into].children.append(feature_nodes.at(i));
        }
    }
    if (!any_birth) {
        bodies[0].uid = kEmptyPartBody;   // an empty PartBody is a body too: it can be chosen as the work object
    }
    // A body the person hid is greyed (icon and text) and offers Show, as in an assembly.
    for (NgTreeNode &body : bodies) {
        for (const QJsonValue &value : answers.bodies) {
            const QJsonObject row = value.toObject();
            if (!body.uid.isEmpty() && text(row, "uid") == body.uid && !row.value(QStringLiteral("visible")).toBool(true)) {
                body.state = NgNodeState::Hidden;
            }
        }
    }
    // A tool body moves under the Boolean feature that consumed it. A tool gets its own tools first, whatever the order
    // the bodies were born in.
    QVector<bool> consumed(bodies.size(), false);
    QVector<bool> filled(bodies.size(), false);
    const std::function<void(int)> fill = [&](int b) {
        if (filled.at(b)) {
            return;
        }
        filled[b] = true;
        for (const Pending &p : pending) {
            if (p.body != b) {
                continue;
            }
            for (const int tool : p.tools) {
                fill(tool);
                bodies[b].children[p.child].children.append(bodies.at(tool));
                consumed[tool] = true;
            }
        }
    };
    for (int b = 0; b < bodies.size(); ++b) {
        fill(b);
    }
    for (int b = 0; b < bodies.size(); ++b) {
        if (!consumed.at(b)) {
            root.children.append(bodies.at(b));
        }
    }
    for (const NgTreeNode &node : wireframe) {
        root.children.append(node);   // (a Geometrical Set, below, takes the ones it holds)
    }
    // The classic Insert > Body: an empty body stands in the tree at once and becomes the work object.
    for (int k = 0; k < answers.empty_bodies.size(); ++k) {
        NgTreeNode body;
        body.kind = NgNodeKind::Body;
        body.icon = QStringLiteral("body");
        body.label = QStringLiteral("Body.%1").arg(bodies.size() + k + 1);
        body.uid = answers.empty_bodies.at(k);
        root.children.append(body);
    }
    if (!mesh_set.children.isEmpty()) {
        if (std::all_of(mesh_set.children.cbegin(), mesh_set.children.cend(), [](const NgTreeNode &child) { return child.state == NgNodeState::Hidden; })) {
            mesh_set.state = NgNodeState::Hidden;
        }
        root.children.append(mesh_set);
    }
    // The work object: the body named for it, else the last one. It is underlined, and the sketches that
    // wait for a Pad lie in it, the way a Pad will be made there.
    int work = -1;
    bool named = false;
    for (int c = 0; c < root.children.size(); ++c) {
        const NgNodeKind kind = root.children.at(c).kind;
        if ((kind == NgNodeKind::PartBody || kind == NgNodeKind::Body) && !answers.work_body.isEmpty()
            && root.children.at(c).uid == answers.work_body) {
            work = c;
            named = true;
        }
    }
    if (!named) {
        // No (known) work object: the PartBody, as in classic CAD before anything is defined.
        for (int c = 0; c < root.children.size(); ++c) {
            if (root.children.at(c).kind == NgNodeKind::PartBody) {
                work = c;
            }
        }
    }
    if (work >= 0 && named) {
        // A work object chosen by the user is the one current object: the feature that was current in
        // another body gives the mark up.
        const std::function<void(NgTreeNode &)> clear = [&clear](NgTreeNode &node) {
            if (node.kind == NgNodeKind::Feature) {
                node.current = false;
            }
            for (NgTreeNode &child : node.children) {
                clear(child);
            }
        };
        for (int c = 0; c < root.children.size(); ++c) {
            if (c != work) {
                clear(root.children[c]);
            }
        }
    }
    if (work >= 0) {
        root.children[work].current = true;
        for (const int i : lonely_sketches) {
            root.children[work].children.append(feature_nodes.at(i));
        }
    }
    // Geometrical Sets: folders of construction elements. The elements are ordinary features of the kernel; the set only
    // takes them from where the timeline put them and shows them together (the sets are kept in the file by the shell).
    const QJsonArray sets = answers.geo_sets.value(QStringLiteral("sets")).toArray();
    if (!sets.isEmpty()) {
        const QString active_set = answers.geo_sets.value(QStringLiteral("active")).toString();
        const std::function<bool(NgTreeNode &, const QString &, NgTreeNode &)> take =
            [&take](NgTreeNode &parent, const QString &uid, NgTreeNode &out) {
                for (int c = 0; c < parent.children.size(); ++c) {
                    if (parent.children.at(c).kind == NgNodeKind::Feature && parent.children.at(c).uid == uid) {
                        out = parent.children.at(c);
                        parent.children.removeAt(c);
                        return true;
                    }
                    if (take(parent.children[c], uid, out)) {
                        return true;
                    }
                }
                return false;
            };
        for (const QJsonValue &value : sets) {
            const QJsonObject set = value.toObject();
            NgTreeNode node;
            node.kind = NgNodeKind::GeoSet;
            node.icon = QStringLiteral("geo_set");
            node.label = text(set, "name");
            node.uid = QStringLiteral("geoset:") + text(set, "id");
            node.current = text(set, "id") == active_set;
            for (const QJsonValue &member : set.value(QStringLiteral("members")).toArray()) {
                NgTreeNode taken;
                if (take(root, member.toString(), taken)) {
                    taken.current = false;
                    node.children.append(taken);
                }
            }
            // A set whose elements are all hidden is greyed too.
            if (!node.children.isEmpty()
                && std::all_of(node.children.cbegin(), node.children.cend(), [](const NgTreeNode &child) { return child.state == NgNodeState::Hidden; })) {
                node.state = NgNodeState::Hidden;
            }
            bool placed = false;
            if (text(set, "parent") == QLatin1String("body")) {
                for (NgTreeNode &child : root.children) {
                    if (!placed && child.kind == NgNodeKind::PartBody) {
                        child.children.append(node);
                        placed = true;
                    }
                }
            }
            if (!placed) {
                root.children.append(node);
            }
        }
    }
    append_measures(root, answers);
    append_drawings(root, answers);
    append_analyses(root, answers);
    return root;
}

// ---- Product (STROM.md §2) -----------------------------------------------------------------

namespace {

struct ProductContext {
    QHash<QString, QString> links;   // component uid -> linked file
    QHash<QString, QString> names;   // component uid -> the component's own name
    QHash<QString, QString> files;   // component uid -> the linked file's absolute path
    QString active;                  // the component being edited
    QSet<QString> ready;             // features that brought a ready body (an imported file): no history behind it
    QJsonArray bodies;
    const QHash<QString, NgLinkedAnswers> *linked = nullptr;   // linked files read on the side
    int depth = 0;                   // how many linked files deep this context stands
    bool inner = false;              // the answers of a linked file: its ids mean nothing to the product
    mutable QHash<QString, int> solids;   // imported part with no file yet -> the number of its "Solid.N"
};

ProductContext context_of(const QJsonObject &components, const QJsonArray &bodies,
                          const QHash<QString, NgLinkedAnswers> *linked, int depth, bool inner) {
    ProductContext context;
    context.active = inner ? QString() : components.value(QStringLiteral("active")).toString();
    context.bodies = bodies;
    context.linked = linked;
    context.depth = depth;
    context.inner = inner;
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        const QJsonObject component = value.toObject();
        const QString uid = text(component, "uid");
        const QString file = text(component, "link_abs");
        // Inside a linked file a relative link leads from that file's folder, so the absolute one is kept.
        context.links.insert(uid, inner && !file.isEmpty() ? file : text(component, "link"));
        context.names.insert(uid, text(component, "name"));
        context.files.insert(uid, file);
    }
    return context;
}

// What a linked file's own answer shows: the placements under its root, as the product's top level.
QVector<NgTreeNode> placements(const ProductContext &context, const QJsonArray &occurrences);

QVector<NgTreeNode> top_level(const ProductContext &context, const QJsonObject &components) {
    QVector<NgTreeNode> nodes;
    for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
        const QJsonObject node = value.toObject();
        const QVector<NgTreeNode> top =
            text(node, "component") == kRoot
                ? placements(context, node.value(QStringLiteral("children")).toArray())
                : placements(context, QJsonArray{value});
        for (const NgTreeNode &child : top) {
            nodes.append(child);
        }
    }
    return nodes;
}

// The ids of a linked file's rows are that file's own: the product's kernel would take them for its
// components, so they are cleared and the rows can only be read (edited in the file's own window).
// What the 3D view calls a row of another part of an assembly, so that a click on either finds the other.
void tag_context(NgTreeNode &node, const QString &file, const QJsonArray &bodies) {
    if (node.kind == NgNodeKind::Datum && !node.plane.isEmpty()) {
        node.context_key = QStringLiteral("ctx:%1|datum:%2").arg(file, node.plane);
    } else if ((node.kind == NgNodeKind::Body || node.kind == NgNodeKind::PartBody) && !node.uid.isEmpty()) {
        for (const QJsonValue &value : bodies) {
            if (value.toObject().value(QStringLiteral("uid")).toString() == node.uid) {
                node.context_key = QStringLiteral("ctxbody:") + value.toObject().value(QStringLiteral("name")).toString();
            }
        }
    } else if (node.kind == NgNodeKind::Feature && !node.uid.isEmpty()) {
        node.context_key = QStringLiteral("ctx:%1|%2").arg(file, node.uid);
    }
    for (NgTreeNode &child : node.children) {
        tag_context(child, file, bodies);
    }
}

void make_read_only(NgTreeNode &node) {
    node.uid.clear();
    node.component.clear();
    node.current = false;
    for (NgTreeNode &child : node.children) {
        make_read_only(child);
    }
}

QVector<NgTreeNode> bodies_on(const ProductContext &context, const QString &component) {
    QVector<NgTreeNode> nodes;
    for (const QJsonValue &value : context.bodies) {
        const QJsonObject body = value.toObject();
        // The bodies query names the component only when it is not the root's.
        if (body.value(QStringLiteral("component")).toString(kRoot) == component) {
            nodes.append(body_node(body));
            if (context.ready.contains(text(body, "uid").section(QLatin1Char('.'), 0, 0))) {
                nodes.last().icon = QStringLiteral("body_dead");
            }
        }
    }
    return nodes;
}

// A part of an imported assembly that has no file yet (a big one is not split at import): the tree shows the same rows as
// after saving - the origin planes, the body and its "Solid.N" - made of what the assembly holds, nothing read.
QVector<NgTreeNode> imported_part(const ProductContext &context, const QString &component, const QString &name) {
    QJsonArray own;
    QStringList uids;
    QString feature;
    for (const QJsonValue &value : context.bodies) {
        const QJsonObject body = value.toObject();
        if (body.value(QStringLiteral("component")).toString(kRoot) != component) {
            continue;
        }
        const QString birth = text(body, "uid").section(QLatin1Char('.'), 0, 0);
        if (!context.ready.contains(birth) || (!feature.isEmpty() && birth != feature)) {
            return {};   // made or changed here: not a part as it came
        }
        feature = birth;
        uids << text(body, "uid");
        own.append(body);
    }
    if (own.isEmpty()) {
        return {};
    }
    if (!context.solids.contains(component)) {
        context.solids.insert(component, context.solids.size() + 1);
    }
    NgTreeAnswers part;
    part.timeline = QJsonObject{{QStringLiteral("features"), QJsonArray{QJsonObject{{QStringLiteral("uid"), feature},
                                {QStringLiteral("type"), QStringLiteral("base")}, {QStringLiteral("name"), QStringLiteral("Solid.%1").arg(context.solids.value(component))}}}}};
    part.bodies = own;
    QVector<NgTreeNode> rows = build_part_tree(name, part).children;
    int next = 0;
    const std::function<void(NgTreeNode &)> mark = [&](NgTreeNode &node) {
        if (node.kind == NgNodeKind::Datum) {
            node.context_key = QStringLiteral("ctx:comp:%1|datum:%2").arg(component, node.plane);
        } else if ((node.kind == NgNodeKind::PartBody || node.kind == NgNodeKind::Body) && next < uids.size()) {
            node.uid = uids.at(next++);   // the body as the assembly knows it
        } else if (node.kind == NgNodeKind::Feature) {
            node.uid.clear();
        }
        node.current = false;
        for (NgTreeNode &child : node.children) {
            mark(child);
        }
    };
    for (NgTreeNode &row : rows) {
        mark(row);
    }
    return rows;
}

// Classic CAD writes a placement `Name (Name.1)`; the kernel names it `Name:1`.
QVector<NgTreeNode> placements(const ProductContext &context, const QJsonArray &occurrences) {
    QVector<NgTreeNode> nodes;
    for (const QJsonValue &value : occurrences) {
        const QJsonObject occurrence = value.toObject();
        const QString component = text(occurrence, "component");
        const QString instance = text(occurrence, "name");
        const int colon = instance.lastIndexOf(QLatin1Char(':'));
        const QString base = colon < 0 ? instance : instance.left(colon);
        const QString number = colon < 0 ? QStringLiteral("1") : instance.mid(colon + 1);
        const QString definition_name = context.names.value(component, base);

        NgTreeNode placement;
        placement.kind = NgNodeKind::Occurrence;
        placement.label = QStringLiteral("%1 (%2.%3)").arg(base, base, number);
        placement.tooltip = text(occurrence, "path");
        placement.uid = text(occurrence, "uid");
        placement.component = component;
        placement.component_name = definition_name;
        placement.link = context.links.value(component);
        if (!occurrence.value(QStringLiteral("visible")).toBool(true)) {
            placement.state = NgNodeState::Hidden;
        }

        // The definition is a row of its own under the placement, and the part's bodies and
        // a sub-product's placements hang on it (04_CAT.jpg).
        NgTreeNode definition;
        definition.kind = NgNodeKind::Component;
        definition.label = definition_name;
        definition.component = component;
        definition.component_name = definition_name;
        definition.link = context.links.value(component);
        definition.current = (component == context.active);
        definition.children = bodies_on(context, component);
        QVector<NgTreeNode> nested =
            placements(context, occurrence.value(QStringLiteral("children")).toArray());
        const QString file = context.files.value(component);
        if (nested.isEmpty() && !file.isEmpty() && context.linked && context.depth < 8
            && context.linked->contains(file)) {
            // A linked sub-product: the kernel keeps only its merged bodies, its structure is in the file.
            const NgLinkedAnswers &sub = context.linked->value(file);
            const ProductContext inner = context_of(sub.components, sub.bodies, context.linked, context.depth + 1, true);
            QVector<NgTreeNode> inside = top_level(inner, sub.components);
            // A part made with File > New Part keeps its features in the one component the kernel gives a new design: it is
            // shown as the part it is (its planes, sets and features, as its own window shows them), not as a sub-product.
            const bool one_part = !sub.timeline.isEmpty() && sub.components.value(QStringLiteral("components")).toArray().size() <= 2;
            if (!inside.isEmpty() && !one_part) {
                definition.children.clear();
                for (NgTreeNode &child : inside) {
                    make_read_only(child);
                }
                nested = inside;
            } else if (!sub.timeline.isEmpty()) {
                // A linked part: what its own window shows under the part - the planes, the bodies with the
                // names the file gives them and the features that made them (the classic Product Structure).
                NgTreeAnswers part;
                part.timeline = sub.timeline;
                part.bodies = sub.bodies;
                part.operations = sub.operations;   // the padlocks of what came ready
                part.sketches = sub.sketches;
                part.geo_sets = sub.geo_sets;       // the Geometrical Sets
                part.empty_bodies = sub.empty_bodies;
                part.feature_body = sub.feature_body;
                definition.children = build_part_tree(definition_name, part).children;
                for (NgTreeNode &child : definition.children) {
                    tag_context(child, file, sub.bodies);   // what the picture calls each row, before the ids are taken off
                    make_read_only(child);
                }
            }
        }
        if (nested.isEmpty() && file.isEmpty() && !context.inner) {
            const QVector<NgTreeNode> rows = imported_part(context, component, definition_name);
            if (!rows.isEmpty()) {
                definition.children = rows;
            }
        }
        for (const NgTreeNode &child : nested) {
            definition.children.append(child);
        }
        // A component that holds other placements is a product, one that holds bodies a part.
        const QString icon = nested.isEmpty() ? QStringLiteral("part") : QStringLiteral("product");
        definition.icon = icon;
        placement.icon = icon;
        if (!nested.isEmpty() && definition.children.size() == nested.size()) {
            // A sub-product is one row, as in classic CAD: its placements hang straight on the instance, with no
            // second row of the same name under it (that is a part's row).
            placement.current = definition.current;
            placement.children = definition.children;
        } else {
            placement.children.append(definition);
        }
        nodes.append(placement);
    }
    return nodes;
}

} // namespace

NgTreeNode build_product_tree(const QString &title, const NgTreeAnswers &answers) {
    NgTreeNode root;
    root.kind = NgNodeKind::Root;
    root.icon = QStringLiteral("product");
    root.label = title;

    ProductContext context = context_of(answers.components, answers.bodies, &answers.linked, 0, false);
    for (const QJsonValue &value : answers.timeline.value(QStringLiteral("features")).toArray()) {
        if (value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("base")) {
            context.ready.insert(value.toObject().value(QStringLiteral("uid")).toString());
        }
    }

    // The answer's tree stands on the root component: its children are what the product
    // shows, hung on the window's name. The root's own bodies, if any, join them.
    for (const NgTreeNode &child : top_level(context, answers.components)) {
        root.children.append(child);
    }
    for (const NgTreeNode &body : bodies_on(context, kRoot)) {
        root.children.append(body);
    }

    // The folder of constraints closes the product: one line per row, numbered by one counter, named
    // after the occurrences it joins ("Base:1" is written "Base.1"). A row that does not hold at the
    // marker warns; a set that failed marks its rows as errors.
    const auto occurrence_name = [](const QJsonObject &side) {
        QString name = text(side, "occurrence");
        name = name.mid(name.lastIndexOf(QLatin1Char('/')) + 1);   // the placement, not its path
        const int colon = name.lastIndexOf(QLatin1Char(':'));
        if (colon >= 0) {
            name[colon] = QLatin1Char('.');
        }
        return name;
    };
    // Classic CAD keeps the constraints in a folder under the assembly that holds them (the product itself or a sub-assembly),
    // numbered by one counter in each: the fixed components first (`Fix.1 (Base.1)`), then the sets in the order they were made.
    QHash<QString, NgTreeNode> folders;
    const auto folder_of = [&folders](const QString &holder) -> NgTreeNode & {
        NgTreeNode &folder = folders[holder];
        if (folder.label.isEmpty()) {
            folder.kind = NgNodeKind::ConstraintFolder;
            folder.icon = QStringLiteral("constraints");
            folder.label = QStringLiteral("Constraints");
        }
        return folder;
    };
    QHash<QString, int> counters;
    // What the timeline says of a set: rolled back past the marker (Define In Work Object on an earlier row), or the current one (the last
    // before the marker, underlined like the classic work object).
    QHash<QString, QJsonObject> timeline_of;
    int current_position = -1;
    {
        const QJsonArray rows = answers.timeline.value(QStringLiteral("features")).toArray();
        for (int i = 0; i < rows.size(); ++i) {
            timeline_of.insert(text(rows.at(i).toObject(), "uid"), rows.at(i).toObject());
        }
        if (answers.timeline.contains(QStringLiteral("marker"))) {
            current_position = qBound(0, answers.timeline.value(QStringLiteral("marker")).toInt(), int(rows.size())) - 1;
        }
    }
    const QJsonArray timeline_rows = answers.timeline.value(QStringLiteral("features")).toArray();
    const std::function<void(const QJsonArray &, const QString &)> fixed = [&](const QJsonArray &list, const QString &holder) {
        for (const QJsonValue &value : list) {
            const QJsonObject occurrence = value.toObject();
            if (text(occurrence, "component") == kRoot) {
                fixed(occurrence.value(QStringLiteral("children")).toArray(), kRoot);
                continue;
            }
            if (occurrence.value(QStringLiteral("grounded")).toBool()) {
                NgTreeNode node;
                node.kind = NgNodeKind::Constraint;
                node.icon = QStringLiteral("constraint_fix");
                node.uid = text(occurrence, "uid");
                node.item_id = QStringLiteral("ground:") + text(occurrence, "uid");
                node.label = QStringLiteral("Fix.%1 (%2)").arg(++counters[holder]).arg(text(occurrence, "name").replace(QLatin1Char(':'), QLatin1Char('.')));
                node.tooltip = QStringLiteral("The component is fixed in space");
                folder_of(holder).children.append(node);
            }
            fixed(occurrence.value(QStringLiteral("children")).toArray(), text(occurrence, "component"));
        }
    };
    fixed(answers.components.value(QStringLiteral("occurrences")).toArray(), kRoot);
    for (const QJsonValue &group_value : answers.joints.value(QStringLiteral("rigid_groups")).toArray()) {
        const QJsonObject group = group_value.toObject();
        const QString holder = text(group, "component").isEmpty() ? kRoot : text(group, "component");
        QStringList names;
        for (const QJsonValue &name : group.value(QStringLiteral("names")).toArray()) {
            names << name.toString().replace(QLatin1Char(':'), QLatin1Char('.'));
        }
        NgTreeNode node;
        node.kind = NgNodeKind::Constraint;
        node.icon = QStringLiteral("asm_fix_together");
        node.uid = text(group, "uid");
        node.item_id = QStringLiteral("rigid:") + text(group, "uid");
        node.label = QStringLiteral("Rigid Group.%1 (%2)").arg(++counters[holder + QStringLiteral("#rigid")]).arg(names.join(QStringLiteral(", ")));
        node.tooltip = text(group, "error").isEmpty() ? QStringLiteral("The components move as one") : text(group, "error");
        if (!text(group, "error").isEmpty()) {
            node.state = NgNodeState::Error;
        }
        folder_of(holder).children.append(node);
    }
    for (const QJsonValue &set_value : answers.joints.value(QStringLiteral("constraints")).toArray()) {
        const QJsonObject set = set_value.toObject();
        const QString holder = text(set, "component").isEmpty() ? kRoot : text(set, "component");
        const bool failed = !text(set, "error").isEmpty() || text(set, "state") == QLatin1String("failed");
        for (const QJsonValue &row_value : set.value(QStringLiteral("rows")).toArray()) {
            const QJsonObject row = row_value.toObject();
            NgTreeNode node;
            node.kind = NgNodeKind::Constraint;
            QString kind = classic_constraint_kind(text(row, "type"));
            if (kind == QLatin1String("Coincidence") && row.contains(QStringLiteral("offset"))) {
                kind = QStringLiteral("Offset");   // an align that holds a distance
            }
            node.icon = kind == QLatin1String("Constraint")
                            ? QStringLiteral("constraint")
                            : QStringLiteral("constraint_") + kind.toLower();
            node.uid = text(set, "uid");
            node.item_id = text(set, "uid") + QLatin1Char('/') + QString::number(row.value(QStringLiteral("row")).toInt(1));   // the set and the row in it
            node.label = QStringLiteral("%1.%2 (%3,%4)")
                             .arg(kind)
                             .arg(++counters[holder])
                             .arg(occurrence_name(row.value(QStringLiteral("a")).toObject()),
                                  occurrence_name(row.value(QStringLiteral("b")).toObject()));
            node.tooltip = failed ? text(set, "error") : text(set, "name");
            if (failed) {
                node.state = NgNodeState::Error;
            } else if (text(timeline_of.value(text(set, "uid")), "status") == QLatin1String("rolled_back")) {
                node.state = NgNodeState::RolledBack;
            } else if (!timeline_of.value(text(set, "uid")).value(QStringLiteral("visible")).toBool(true)) {
                node.state = NgNodeState::Hidden;   // its mark is hidden
            } else if (!row.value(QStringLiteral("holds")).toBool(true)) {
                node.state = NgNodeState::Warning;
            }
            if (current_position >= 0 && current_position < timeline_rows.size() && text(timeline_rows.at(current_position).toObject(), "uid") == text(set, "uid")) {
                node.current = true;   // the work object: new commands go in below it
            }
            folder_of(holder).children.append(node);
        }
    }
    // The folder of the product itself closes the tree; the others hang at the end of their assembly's row.
    for (auto it = folders.begin(); it != folders.end(); ++it) {
        if (it.key() == kRoot) {
            continue;
        }
        const std::function<bool(NgTreeNode &)> attach = [&](NgTreeNode &node) {
            if (node.kind == NgNodeKind::Occurrence && node.component == it.key()) {
                node.children.append(it.value());
                return true;
            }
            for (NgTreeNode &child : node.children) {
                if (attach(child)) {
                    return true;
                }
            }
            return false;
        };
        if (!attach(root)) {
            root.children.append(it.value());   // its assembly has no row of its own (a linked file): at the end
        }
    }
    if (folders.contains(kRoot)) {
        root.children.append(folders.value(kRoot));
    }
    append_measures(root, answers);
    append_drawings(root, answers);
    append_analyses(root, answers);
    return root;
}

// ---- Text form ---------------------------------------------------------------------------------

const char *kind_name(NgNodeKind kind) {
    switch (kind) {
    case NgNodeKind::Root: return "root";
    case NgNodeKind::Datum: return "datum";
    case NgNodeKind::AxisFolder: return "axis_folder";
    case NgNodeKind::Feature: return "feature";
    case NgNodeKind::Body: return "body";
    case NgNodeKind::PartBody: return "part_body";
    case NgNodeKind::GeoSet: return "geoset";
    case NgNodeKind::MeshSet: return "meshset";
    case NgNodeKind::Occurrence: return "occurrence";
    case NgNodeKind::Component: return "component";
    case NgNodeKind::MeasureFolder: return "measure_folder";
    case NgNodeKind::Measure: return "measure";
    case NgNodeKind::DrawingFolder: return "drawing_folder";
    case NgNodeKind::Drawing: return "drawing";
    case NgNodeKind::AnalysisFolder: return "analysis_folder";
    case NgNodeKind::Analysis: return "analysis";
    case NgNodeKind::SketchFolder: return "sketch_folder";
    case NgNodeKind::SketchItem: return "sketch_item";
    case NgNodeKind::ConstraintFolder: return "constraints_folder";
    case NgNodeKind::Constraint: return "constraint";
    }
    return "";
}

namespace {

void dump_into(QString &out, const NgTreeNode &node, int depth) {
    QString tags = QString::fromLatin1(kind_name(node.kind));
    switch (node.state) {
    case NgNodeState::Normal: break;
    case NgNodeState::Suppressed: tags += QStringLiteral(" suppressed"); break;
    case NgNodeState::Warning: tags += QStringLiteral(" warning"); break;
    case NgNodeState::Error: tags += QStringLiteral(" error"); break;
    case NgNodeState::Hidden: tags += QStringLiteral(" hidden"); break;
    case NgNodeState::RolledBack: tags += QStringLiteral(" rolled_back"); break;
    }
    if (node.suppressed && node.state != NgNodeState::Suppressed) {
        tags += QStringLiteral(" suppressed");
    }
    if (node.current) {
        tags += QStringLiteral(" current");
    }
    if (node.collapsed_by_default) {
        tags += QStringLiteral(" closed");
    }
    out += QString(depth * 2, QLatin1Char(' ')) + node.label + QStringLiteral(" [") + tags
           + QStringLiteral("]\n");
    for (const NgTreeNode &child : node.children) {
        dump_into(out, child, depth + 1);
    }
}

} // namespace

namespace {

void dump_icons_into(QString &out, const NgTreeNode &node, int depth) {
    out += QString(depth * 2, QLatin1Char(' ')) + node.label + QStringLiteral(": ") + node.icon
           + QLatin1Char('\n');
    for (const NgTreeNode &child : node.children) {
        dump_icons_into(out, child, depth + 1);
    }
}

} // namespace

QString dump_icons(const NgTreeNode &root) {
    QString out;
    dump_icons_into(out, root, 0);
    return out;
}

QString dump_tree(const NgTreeNode &root) {
    QString out;
    dump_into(out, root, 0);
    return out;
}

} // namespace cadcat
