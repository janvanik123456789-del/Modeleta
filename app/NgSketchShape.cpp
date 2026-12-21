// SPDX-License-Identifier: MIT

#include "NgSketchShape.hpp"

#include "NgDocument.hpp"

#include <QHash>
#include <QPointF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

#include <cmath>
#include <functional>

namespace cadcat {

namespace {

QString text(const QJsonObject &object, const char *key) {
    return object.value(QLatin1String(key)).toString();
}

bool is_point(const QJsonObject &entity) {
    return text(entity, "type") == QLatin1String("point");
}

} // namespace

NgSketchShape sketch_shape(NgDocument &document, const QString &uid, const QJsonObject &sketch) {
    // What has only its place free is drawn blue. One point is fixed (and, if the shape still turns, a second is
    // lined up with it) and what is then fully constrained has a defined shape. The trial is undone.
    NgSketchShape result;
    result.over_constrained = !sketch.value(QStringLiteral("status")).toObject()
                                   .value(QStringLiteral("conflicts")).toArray().isEmpty();
    if (result.over_constrained || uid.isEmpty()) {
        return result;
    }
    const QJsonArray entities = sketch.value(QStringLiteral("entities")).toArray();
    bool open = false;
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        if (!is_point(entity) && !entity.contains(QStringLiteral("axis")) &&
            !entity.value(QStringLiteral("construction")).toBool(false) &&
            !entity.value(QStringLiteral("fully_constrained")).toBool(false)) {
            open = true;
        }
    }
    if (!open) {
        return result;
    }
    // The pieces of the sketch: points that curves join are one piece. Each piece with nothing fixed in it is tried.
    QHash<QString, QString> parent;
    const std::function<QString(const QString &)> root = [&](const QString &id) -> QString {
        const QString up = parent.value(id, id);
        if (up == id) {
            return id;
        }
        const QString top = root(up);
        parent.insert(id, top);
        return top;
    };
    const auto join = [&](const QString &x, const QString &y) {
        if (!x.isEmpty() && !y.isEmpty()) {
            parent.insert(root(x), root(y));
        }
    };
    QSet<QString> centers;                   // arc and circle centres: never used to hold a rotation
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        if (is_point(entity)) {
            continue;
        }
        const QString start = text(entity, "start");
        const QString end = text(entity, "end");
        const QString center = text(entity, "center");
        if (!center.isEmpty()) {
            centers.insert(center);
        }
        join(start, end);
        join(start, center);
        join(end, center);
        // A spline's fit points and an ellipse's major end belong to their curve: one piece.
        QString previous;
        for (const QJsonValue &point : entity.value(QStringLiteral("points")).toArray()) {
            join(previous, point.toString());
            previous = point.toString();
        }
        join(center, text(entity, "major"));
    }
    // Coincident constraints hold points together too (the sharp corner a fillet leaves behind lies on both sides).
    QHash<QString, QString> start_of;        // curve id -> its first point
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        if (!is_point(entity)) {
            start_of.insert(text(entity, "id"), text(entity, "start").isEmpty() ? text(entity, "center") : text(entity, "start"));
        }
    }
    for (const QJsonValue &value : sketch.value(QStringLiteral("constraints")).toArray()) {
        const QJsonObject row = value.toObject();
        if (text(row, "type") != QLatin1String("coincident")) {
            continue;
        }
        join(text(row, "point"), start_of.value(text(row, "entity")));
        join(text(row, "a"), text(row, "b"));
    }
    // The origin is the fixed point at (0, 0) that no axis line ends in.
    QString origin;
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
        if (is_point(entity) && at.size() >= 2 && !entity.contains(QStringLiteral("axis")) &&
            entity.value(QStringLiteral("fixed")).toBool(false) &&
            std::hypot(at.at(0).toDouble(), at.at(1).toDouble()) < 1e-9) {
            origin = text(entity, "id");
        }
    }
    QHash<QString, QPointF> place;           // where the points lie
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
        if (is_point(entity) && at.size() >= 2) {
            place.insert(text(entity, "id"), QPointF(at.at(0).toDouble(), at.at(1).toDouble()));
        }
    }
    QHash<QString, QStringList> pieces;      // root -> its free points: ends of lines and arcs in order, centres last
    QHash<QString, QStringList> piece_centers;
    QSet<QString> anchored;                  // pieces that hold a fixed point or the origin
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        if (!is_point(entity) || entity.contains(QStringLiteral("axis")) ||
            entity.value(QStringLiteral("at")).toArray().size() < 2) {
            continue;
        }
        const QString id = text(entity, "id");
        const QString top = root(id);
        if (entity.value(QStringLiteral("fixed")).toBool(false) || id == origin) {
            anchored.insert(top);
        } else if (centers.contains(id)) {
            piece_centers[top].append(id);
        } else {
            pieces[top].append(id);
        }
    }
    for (auto it = piece_centers.constBegin(); it != piece_centers.constEnd(); ++it) {
        pieces[it.key()].append(it.value());
    }
    QJsonArray reps;
    QHash<QString, QString> rep_of;
    for (auto it = pieces.constBegin(); it != pieces.constEnd(); ++it) {
        if (!anchored.contains(it.key()) && !it.value().isEmpty()) {
            reps.append(it.value().first());
            rep_of.insert(it.key(), it.value().first());
        }
    }
    if (reps.isEmpty()) {
        return result;
    }
    int applied = 0;
    const auto trial = [&](const QJsonObject &command) {
        try {
            const QJsonObject answer = QJsonDocument::fromJson(
                QByteArray::fromStdString(document.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            if (!answer.value(QStringLiteral("error")).toString().isEmpty()) {
                return false;
            }
            ++applied;
            return true;
        } catch (const KernelError &) {
            return false;
        }
    };
    const auto fully = [&]() {
        QSet<QString> set;
        try {
            const QJsonObject now = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(
                QJsonDocument(QJsonObject{{QStringLiteral("query"), QStringLiteral("sketch")}, {QStringLiteral("uid"), uid}})
                    .toJson(QJsonDocument::Compact).toStdString()))).object();
            for (const QJsonValue &value : now.value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                if (entity.value(QStringLiteral("fully_constrained")).toBool(false)) {
                    set.insert(text(entity, "id"));
                }
            }
        } catch (const KernelError &) {
        }
        return set;
    };
    if (trial(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.set_fixed")}, {QStringLiteral("sketch"), uid},
                          {QStringLiteral("entities"), reps}, {QStringLiteral("fixed"), true}})) {
        QSet<QString> shape = fully();
        // A piece that still turns gets its rotation held (a second point lined up with the first): what is then
        // fully constrained has its shape defined.
        bool lined_up = false;
        for (auto it = pieces.constBegin(); it != pieces.constEnd(); ++it) {
            if (!rep_of.contains(it.key()) || it.value().size() < 2 || shape.contains(it.value().at(1))) {
                continue;
            }
            const QString first = rep_of.value(it.key());
            const QString second = it.value().at(1) == first ? it.value().at(0) : it.value().at(1);
            const auto line_up = [&](const char *type) {
                return trial(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_constraint")},
                                         {QStringLiteral("sketch"), uid},
                                         {QStringLiteral("constraint"),
                                          QJsonObject{{QStringLiteral("type"), QLatin1String(type)},
                                                      {QStringLiteral("a"), first}, {QStringLiteral("b"), second}}}});
            };
            // The way the two points already lie (the other way would pinch them together). When the kernel finds the
            // rotation held already, it refuses and nothing is added.
            const QPointF a = place.value(first);
            const QPointF b = place.value(second);
            lined_up = line_up(std::abs(b.y() - a.y()) <= std::abs(b.x() - a.x()) ? "horizontal_points" : "vertical_points") || lined_up;
        }
        if (lined_up) {
            shape = fully();
        }
        result.defined = shape;
    }
    for (int step = 0; step < applied; ++step) {
        try {
            document.command(std::string("{\"cmd\": \"undo\"}"));
        } catch (const KernelError &) {
        }
    }
    return result;
}

} // namespace cadcat
