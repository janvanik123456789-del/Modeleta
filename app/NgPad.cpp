// SPDX-License-Identifier: MIT
#include "NgPad.hpp"

#include <QHash>
#include <QJsonArray>
#include <QSet>

#include <cmath>

namespace cadcat {
namespace {

using Kind = NgPadLimit::Kind;

QJsonObject distance(double value) {
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("distance"), value}};
}

QJsonObject through_all() {
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("through_all")}};
}

QJsonObject to_object(const QJsonObject &object, double offset) {
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("to_object")},
                       {QStringLiteral("object"), object},
                       {QStringLiteral("offset"), offset}};
}

// A number the kernel wrote: a value, or the name of a parameter, or text with a number first ("10 mm").
double number_of(const QJsonValue &value, const QHash<QString, double> &parameters) {
    if (value.isDouble()) {
        return value.toDouble();
    }
    const QString text = value.toString();
    if (parameters.contains(text)) {
        return parameters.value(text);
    }
    return text.toDouble();
}

// The taper of a side or of the whole extent, in degrees with the settings' sign (the kernel's is the opposite:
// there a positive one widens). The kernel writes radians, a parameter's name or "5 deg".
double taper_of(const QJsonValue &value, const QHash<QString, double> &parameters) {
    constexpr double kDegrees = 180.0 / 3.14159265358979323846;
    const QString text = value.toString().trimmed();
    if (text.endsWith(QLatin1String("deg"))) {
        return -text.left(text.size() - 3).trimmed().toDouble();
    }
    return value.isUndefined() ? 0.0 : -number_of(value, parameters) * kDegrees;
}

QJsonObject tapered(QJsonObject side, double taper) {
    if (taper != 0.0) {
        side.insert(QStringLiteral("taper"), QStringLiteral("%1 deg").arg(-taper, 0, 'g', 12));
    }
    return side;
}

// One side of the extent, without its taper.
QJsonObject shape_of(const NgPadLimit &limit, const QString &next_body) {
    switch (limit.kind) {
    case Kind::Dimension:
        return distance(limit.length);
    case Kind::UpToLast:
        return through_all();
    case Kind::UpToNext:
        return to_object(QJsonObject{{QStringLiteral("type"), QStringLiteral("body")},
                                     {QStringLiteral("body"), next_body},
                                     {QStringLiteral("through"), false}},
                         limit.offset);
    case Kind::UpToPlane:
    case Kind::UpToSurface:
        return to_object(limit.object, limit.offset);
    }
    return distance(limit.length);
}

QJsonObject side_of(const NgPadLimit &limit, const QString &next_body) {
    return tapered(shape_of(limit, next_body), limit.taper);
}

NgPadLimit limit_of(const QJsonObject &side, const QHash<QString, double> &parameters) {
    NgPadLimit limit;
    const QString type = side.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("through_all")) {
        limit.kind = Kind::UpToLast;
    } else if (type == QLatin1String("to_object")) {
        const QJsonObject object = side.value(QStringLiteral("object")).toObject();
        const QString object_type = object.value(QStringLiteral("type")).toString();
        limit.offset = number_of(side.value(QStringLiteral("offset")), parameters);
        limit.object = object;
        limit.kind = object_type == QLatin1String("plane") ? Kind::UpToPlane
                     : object_type == QLatin1String("body") ? Kind::UpToNext
                                                            : Kind::UpToSurface;
    } else {
        limit.length = number_of(side.value(QStringLiteral("distance")), parameters);
    }
    limit.taper = taper_of(side.value(QStringLiteral("taper")), parameters);
    return limit;
}

QJsonObject extent_of(const NgPadSettings &settings) {
    const NgPadLimit &first = settings.first;
    if (settings.mirrored) {
        // Mirrored extent: the first limit on each side.
        if (first.kind == Kind::Dimension) {
            return tapered(QJsonObject{{QStringLiteral("type"), QStringLiteral("symmetric")},
                                       {QStringLiteral("distance"), first.length},
                                       {QStringLiteral("full_length"), false}},
                           first.taper);
        }
        if (first.kind == Kind::UpToLast) {
            return tapered(QJsonObject{{QStringLiteral("type"), QStringLiteral("through_all")},
                                       {QStringLiteral("both_sides"), true}},
                           first.taper);
        }
        const QJsonObject side = side_of(first, settings.next_body);
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("two_sides")},
                           {QStringLiteral("side1"), side},
                           {QStringLiteral("side2"), side}};
    }
    const bool has_second = settings.second.kind != Kind::Dimension || settings.second.length > 0.0;
    if (!has_second) {
        return side_of(first, settings.next_body);
    }
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("two_sides")},
                       {QStringLiteral("side1"), side_of(first, settings.next_body)},
                       {QStringLiteral("side2"), side_of(settings.second, settings.next_body)}};
}

} // namespace

QJsonObject pad_extent(const NgPadSettings &settings) {
    return extent_of(settings);
}

QJsonObject pad_thin(const NgPadSettings &settings) {
    if (!settings.thick) {
        return {};
    }
    QJsonObject thin;
    if (settings.neutral_fiber) {
        thin.insert(QStringLiteral("location"), QStringLiteral("center"));
        thin.insert(QStringLiteral("thickness"), settings.thickness1);
        return thin;
    }
    // Side 1 lies away from the region's material (outside), side 2 towards it. Thickness1 is the first
    // wall, Thickness2 the one on the other side of the profile; Reverse Side turns them over.
    if (settings.thickness2 > 0.0) {
        thin.insert(QStringLiteral("location"), QStringLiteral("both"));
        thin.insert(QStringLiteral("thickness"), settings.reverse_side ? settings.thickness2 : settings.thickness1);
        thin.insert(QStringLiteral("thickness2"), settings.reverse_side ? settings.thickness1 : settings.thickness2);
    } else {
        thin.insert(QStringLiteral("location"),
                    settings.reverse_side ? QStringLiteral("side2") : QStringLiteral("side1"));
        thin.insert(QStringLiteral("thickness"), settings.thickness1);
    }
    return thin;
}

namespace {

struct CurveEnds {
    bool closed = false;      // a circle, an ellipse, a closed spline: no ends
    QPointF start, end;
};

// The curves a sketch draws (not its points, texts and construction curves), each with its ends.
QVector<CurveEnds> drawn_curves(const QJsonObject &sketch) {
    QVector<CurveEnds> curves;
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        const QJsonObject entity = value.toObject();
        const QString type = entity.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("point") || type == QLatin1String("text") || entity.value(QStringLiteral("construction")).toBool(false)) {
            continue;
        }
        const QJsonObject geometry = entity.value(QStringLiteral("geometry")).toObject();
        const QJsonArray control = geometry.value(QStringLiteral("control")).toArray();   // a spline
        QJsonValue start = geometry.value(QStringLiteral("start")), end = geometry.value(QStringLiteral("end"));
        if (!start.isArray() && !control.isEmpty()) {
            start = control.first();
            end = control.last();
        }
        CurveEnds curve;
        curve.closed = !start.isArray() || !end.isArray() || entity.value(QStringLiteral("closed")).toBool(false);
        curve.start = QPointF(start.toArray().at(0).toDouble(), start.toArray().at(1).toDouble());
        curve.end = QPointF(end.toArray().at(0).toDouble(), end.toArray().at(1).toDouble());
        curves.append(curve);
    }
    return curves;
}

// Ends that lie together are one node.
QString node_of(const QPointF &p) {
    return QStringLiteral("%1 %2").arg(qRound64(p.x() * 1e5)).arg(qRound64(p.y() * 1e5));
}

} // namespace

bool pad_profile_open(const QJsonObject &sketch) {
    for (const QJsonValue &region : sketch.value(QStringLiteral("regions")).toArray()) {
        if (!region.isObject() || !region.toObject().value(QStringLiteral("face_bounded")).toBool(false)) {
            return false;   // the drawing closes a region of its own
        }
    }
    // No curve may close a loop, alone or with others: a curve joining two nodes that are joined already closes one.
    QHash<QString, QString> parent;
    const auto root = [&parent](QString node) {
        while (parent.contains(node)) {
            node = parent.value(node);
        }
        return node;
    };
    const QVector<CurveEnds> curves = drawn_curves(sketch);
    for (const CurveEnds &curve : curves) {
        if (curve.closed) {
            return false;
        }
        const QString a = root(node_of(curve.start)), b = root(node_of(curve.end));
        if (a == b) {
            return false;
        }
        parent.insert(a, b);
    }
    return !curves.isEmpty();
}

QVector<QPointF> pad_open_ends(const QJsonObject &sketch) {
    QHash<QString, int> met;
    QVector<QPointF> ends;
    for (const CurveEnds &curve : drawn_curves(sketch)) {
        if (!curve.closed) {
            for (const QPointF &p : {curve.start, curve.end}) {
                ++met[node_of(p)];
                ends.append(p);
            }
        }
    }
    QVector<QPointF> open;
    for (const QPointF &p : ends) {
        if (met.value(node_of(p)) == 1) {
            open.append(p);
        }
    }
    return open;
}

NgPadSettings pad_settings_of(const QJsonObject &definition, const QHash<QString, double> &parameters) {
    NgPadSettings settings;
    const QJsonObject extent = definition.value(QStringLiteral("extent")).toObject();
    const QString type = extent.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("symmetric")) {
        settings.mirrored = true;
        settings.first = limit_of(QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")},
                                              {QStringLiteral("distance"), extent.value(QStringLiteral("distance"))}},
                                  parameters);
    } else if (type == QLatin1String("through_all") && extent.value(QStringLiteral("both_sides")).toBool()) {
        settings.mirrored = true;
        settings.first.kind = Kind::UpToLast;
    } else if (type == QLatin1String("two_sides")) {
        const QJsonObject side1 = extent.value(QStringLiteral("side1")).toObject();
        const QJsonObject side2 = extent.value(QStringLiteral("side2")).toObject();
        settings.first = limit_of(side1, parameters);
        settings.second = limit_of(side2, parameters);
        // The same limit up to an object on both sides is the mirrored extent.
        settings.mirrored = side1 == side2 && side1.value(QStringLiteral("type")).toString() == QLatin1String("to_object");
    } else {
        settings.first = limit_of(extent, parameters);
    }
    if (settings.first.kind == Kind::UpToNext) {
        settings.next_body = settings.first.object.value(QStringLiteral("body")).toString();
    }
    settings.reverse = definition.value(QStringLiteral("flip")).toBool();
    if (type != QLatin1String("two_sides")) {
        settings.first.taper = taper_of(extent.value(QStringLiteral("taper")), parameters);
    }

    const QJsonObject thin = definition.value(QStringLiteral("thin")).toObject();
    if (!thin.isEmpty()) {
        settings.thick = true;
        const QString location = thin.value(QStringLiteral("location")).toString();
        const double t1 = number_of(thin.value(QStringLiteral("thickness")), parameters);
        const double t2 = number_of(thin.value(QStringLiteral("thickness2")), parameters);
        settings.thickness1 = t1;
        settings.neutral_fiber = location == QLatin1String("center");
        if (location == QLatin1String("both")) {
            settings.thickness2 = t2;
        }
        settings.reverse_side = location == QLatin1String("side2");
    }
    const QJsonArray profiles = definition.value(QStringLiteral("profiles")).toArray();
    if (!profiles.isEmpty()) {
        settings.profile = profiles.first().toObject().value(QStringLiteral("sketch")).toString();
    } else if (thin.value(QStringLiteral("curves")).isObject()) {
        // A thick Pad with walls along curves has no profiles: the sketch is the curves'.
        settings.profile = thin.value(QStringLiteral("curves")).toObject().value(QStringLiteral("sketch")).toString();
    }
    return settings;
}

namespace {

// The closed curves a sketch draws: circles, and loops of lines that meet end to start.
struct DrawnLoops {
    struct Circle {
        double u, v, r;
    };
    std::vector<Circle> circles;
    std::vector<std::vector<std::array<double, 2>>> polygons;

    explicit DrawnLoops(const QJsonArray &entities) {
        QHash<QString, std::array<double, 2>> at;
        for (const QJsonValue &value : entities) {
            const QJsonObject e = value.toObject();
            if (e.value(QStringLiteral("type")).toString() == QLatin1String("point")) {
                const QJsonArray p = e.value(QStringLiteral("at")).toArray();
                if (p.size() == 2) {
                    at.insert(e.value(QStringLiteral("id")).toString(), {p.at(0).toDouble(), p.at(1).toDouble()});
                }
            }
        }
        QHash<QString, QStringList> next;   // start point -> end points of the lines that leave it
        for (const QJsonValue &value : entities) {
            const QJsonObject e = value.toObject();
            const QString type = e.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("circle") && at.contains(e.value(QStringLiteral("center")).toString())) {
                const auto centre = at.value(e.value(QStringLiteral("center")).toString());
                circles.push_back({centre[0], centre[1], e.value(QStringLiteral("radius")).toDouble()});
            } else if (type == QLatin1String("line") && !e.value(QStringLiteral("construction")).toBool(false)) {
                next[e.value(QStringLiteral("start")).toString()].append(e.value(QStringLiteral("end")).toString());
            }
        }
        QSet<QString> used;
        for (auto it = next.constBegin(); it != next.constEnd(); ++it) {
            if (used.contains(it.key())) {
                continue;
            }
            std::vector<std::array<double, 2>> ring;
            QString here = it.key();
            bool closed = false;
            for (int step = 0; step < 64 && at.contains(here); ++step) {
                ring.push_back(at.value(here));
                used.insert(here);
                const QStringList onward = next.value(here);
                if (onward.size() != 1) {
                    break;
                }
                here = onward.front();
                if (here == it.key()) {
                    closed = true;
                    break;
                }
            }
            if (closed && ring.size() >= 3) {
                polygons.push_back(ring);
            }
        }
    }

    // The area of the smallest drawn loop that holds the point (0 when none does).
    double area_at(double u, double v) const {
        double best = 0.0;
        for (const Circle &c : circles) {
            if (std::hypot(u - c.u, v - c.v) < c.r) {
                const double a = 3.141592653589793 * c.r * c.r;
                best = best == 0.0 ? a : std::min(best, a);
            }
        }
        for (const auto &ring : polygons) {
            bool inside = false;
            double twice = 0.0;
            for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
                twice += ring[j][0] * ring[i][1] - ring[i][0] * ring[j][1];
                if ((ring[i][1] > v) != (ring[j][1] > v)
                    && u < (ring[j][0] - ring[i][0]) * (v - ring[i][1]) / (ring[j][1] - ring[i][1]) + ring[i][0]) {
                    inside = !inside;
                }
            }
            if (inside) {
                const double a = std::abs(twice) / 2.0;
                best = best == 0.0 ? a : std::min(best, a);
            }
        }
        return best;
    }

    bool contains(double u, double v) const {
        for (const Circle &c : circles) {
            if (std::hypot(u - c.u, v - c.v) < c.r) {
                return true;
            }
        }
        for (const auto &ring : polygons) {
            bool inside = false;
            for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
                if ((ring[i][1] > v) != (ring[j][1] > v)
                    && u < (ring[j][0] - ring[i][0]) * (v - ring[i][1]) / (ring[j][1] - ring[i][1]) + ring[i][0]) {
                    inside = !inside;
                }
            }
            if (inside) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

QStringList pad_region_keys(const QJsonArray &regions, const QJsonArray &entities) {
    const DrawnLoops drawn_loops(entities);
    struct Row {
        QString key;
        QString outer;                  // its outer boundary as one string
        QStringList holes;              // its other loops
        bool face_only = false;         // bounded outside by the face's own edges, no drawn curve
    };
    const auto loop_text = [](const QJsonValue &loop) {
        QStringList parts;
        for (const QJsonValue &item : loop.toArray()) {
            parts.append(item.toString());
        }
        parts.sort();                   // the same loop however it is read round
        return parts.join(QLatin1Char('|'));
    };
    QList<Row> rows;
    QStringList always;                 // bare keys
    // A sketch on a body's face also yields regions of the face itself (its outline minus what is drawn, the discs of its
    // holes). Their outer boundary is face edges only ("b{...}"): they belong to the face, not to the drawing. A drawn
    // circle round a hole is face_bounded too, but its outer boundary is the drawn curve.
    bool drawn_region = false;
    for (const QJsonValue &value : regions) {
        if (value.isString()) {
            always.append(value.toString());
            continue;
        }
        const QJsonObject object = value.toObject();
        Row row;
        row.key = object.value(QStringLiteral("key")).toString();
        const QJsonArray loops = object.value(QStringLiteral("loops")).toArray();
        if (row.key.isEmpty()) {
            continue;
        }
        if (loops.isEmpty()) {
            always.append(row.key);
            continue;
        }
        row.outer = loop_text(loops.first());
        // A region whose outer boundary runs along an edge of the face, even partly (the rest of the face after an arc was drawn across
        // it, bounded by that arc and the face's edges), is the face's own: the drawing did not close it, so it is not taken as a profile.
        row.face_only = false;
        if (object.value(QStringLiteral("face_bounded")).toBool(false)) {
            for (const QJsonValue &item : loops.first().toArray()) {
                row.face_only = row.face_only || item.toString().startsWith(QLatin1String("b{"));
            }
        }
        if (row.face_only && !entities.isEmpty()) {
            // Touching the face's edges does not make it the face's own when it lies inside a closed curve the sketch draws.
            const QJsonArray centroid = object.value(QStringLiteral("centroid")).toArray();
            // The centroid alone misleads (the rest of a face with a hole has its centroid inside the circle): the region must also
            // be no larger than that loop.
            if (centroid.size() == 2) {
                const double loop_area = drawn_loops.area_at(centroid.at(0).toDouble(), centroid.at(1).toDouble());
                const QJsonValue area = object.value(QStringLiteral("area"));
                if (loop_area > 0.0 && (!area.isDouble() || area.toDouble() <= loop_area * 1.0001)) {
                    row.face_only = false;
                }
            }
        }
        drawn_region = drawn_region || !row.face_only;
        for (int i = 1; i < loops.size(); ++i) {
            row.holes.append(loop_text(loops.at(i)));
        }
        rows.append(row);
    }
    // The region whose outer boundary is a hole of another lies inside that one: one level deeper.
    QHash<QString, int> parent_of;      // row index -> index of the region it lies in
    for (int i = 0; i < rows.size(); ++i) {
        for (int j = 0; j < rows.size(); ++j) {
            if (i != j && rows[j].holes.contains(rows[i].outer)) {
                parent_of.insert(QString::number(i), j);
                break;
            }
        }
    }
    // Depth counts the drawn regions round a region. A face region takes no part in it: inside a drawn profile it goes
    // with that profile (the disc of a hole the circle surrounds), outside every drawn one it is left out. A sketch that
    // draws no region of its own keeps all of the face's.
    QStringList keys = always;
    drawn_region = drawn_region || !always.isEmpty();
    for (int i = 0; i < rows.size(); ++i) {
        int depth = 0;
        int steps = 0;
        int at = i;
        while (parent_of.contains(QString::number(at)) && steps++ < rows.size()) {
            at = parent_of.value(QString::number(at));
            depth += drawn_region && rows[at].face_only ? 0 : 1;
        }
        if (drawn_region && rows[i].face_only) {
            if (depth % 2 == 1) {
                keys.append(rows[i].key);
            }
        } else if (depth % 2 == 0) {
            keys.append(rows[i].key);
        }
    }
    return keys;
}

} // namespace cadcat
