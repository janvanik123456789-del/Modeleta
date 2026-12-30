// SPDX-License-Identifier: MIT

#include "NgBodyCopy.hpp"

#include "NgDocument.hpp"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

#include <algorithm>

namespace cadcat {

namespace {

QJsonObject object_of(const std::string &text) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
}

std::string compact(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact).toStdString();
}

// The feature a string names ("F3" in "F3", "F3.b0", "F3:side(c1)"), "" when it names none.
QString feature_of(const QString &text) {
    static const QRegularExpression head(QStringLiteral(R"(^(F\d+)(?![0-9]))"));
    const QRegularExpressionMatch match = head.match(text);
    return match.hasMatch() ? match.captured(1) : QString();
}

// What a paste carries over: the new ids of the copied features, and which parameters turn into plain numbers.
struct Carry {
    QHash<QString, QString> map;        // source feature uid -> the new one
    QHash<QString, NgParam> params;     // the source's parameters
    QSet<QString> owners;               // the features copied (and brought along): their model parameters stop being shared
    bool other_document = false;        // a user parameter of another part has no meaning here: it becomes its number too
};

// A string that names a copied feature ("F3") or one of its bodies, faces or curves ("F3.b0", "F3:side(c1)")
// is carried over to the new feature; a parameter the copy owns is its number; any other string stays.
QJsonValue carry(const QJsonValue &value, const Carry &with, const QString &key = QString()) {
    if (value.isString()) {
        const QString text = value.toString();
        const auto param = with.params.constFind(text);
        if (param != with.params.constEnd() && key != QLatin1String("reference")) {
            const bool own = param->kind == QLatin1String("model") && with.owners.contains(param->owner);
            const bool foreign_user = param->kind == QLatin1String("user") && with.other_document;
            if (own || foreign_user) {
                return param->value;   // the copy gets a dimension of its own, made from the number
            }
        }
        const QString head = feature_of(text);
        const auto at = with.map.constFind(head);
        return head.isEmpty() || at == with.map.constEnd() ? text : *at + text.mid(head.size());
    }
    if (value.isArray()) {
        QJsonArray out;
        for (const QJsonValue &item : value.toArray()) {
            out.append(carry(item, with));
        }
        return out;
    }
    if (value.isObject()) {
        QJsonObject out;
        const QJsonObject in = value.toObject();
        for (auto it = in.begin(); it != in.end(); ++it) {
            out.insert(it.key(), carry(it.value(), with, it.key()));
        }
        return out;
    }
    return value;
}

// Every feature a definition's strings point at.
void features_named(const QJsonValue &value, QSet<QString> &out) {
    if (value.isString()) {
        const QString head = feature_of(value.toString());
        if (!head.isEmpty()) {
            out.insert(head);
        }
    } else if (value.isArray()) {
        for (const QJsonValue &item : value.toArray()) {
            features_named(item, out);
        }
    } else if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            features_named(it.value(), out);
        }
    }
}

// A paste that failed halfway leaves nothing behind: each feature it added is one undo step.
void take_back(NgDocument &document, int steps) {
    for (int i = 0; i < steps; ++i) {
        try {
            document.command(R"({"cmd":"undo"})");
        } catch (const KernelError &) {
            return;
        }
    }
}

QSet<QString> body_uids(NgDocument &document) {
    QSet<QString> uids;
    const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})"))).array();
    for (const QJsonValue &row : rows) {
        uids.insert(row.toObject().value(QStringLiteral("uid")).toString());
    }
    return uids;
}

} // namespace

QStringList bodies_of_feature(NgDocument &document, const QString &uid) {
    QStringList found;
    for (const QString &body : body_uids_in(document)) {
        if (body.section(QLatin1Char('.'), 0, 0) == uid) {
            found.append(body);
        }
    }
    return found;
}

int feature_number(const QString &uid) {
    static const QRegularExpression pattern(QStringLiteral(R"(^F(\d+)$)"));
    const QRegularExpressionMatch match = pattern.match(uid);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

NgBodySnapshot snapshot_body(const NgDocument &document, const QString &body_uid, const QStringList &uids) {
    NgBodySnapshot snapshot;
    snapshot.body_uid = body_uid;
    const auto definition = [&document](const QString &uid) {
        return object_of(document.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()))
            .value(QStringLiteral("def")).toObject();
    };
    QStringList sorted = uids;
    std::sort(sorted.begin(), sorted.end(),
              [](const QString &a, const QString &b) { return feature_number(a) < feature_number(b); });
    sorted.removeDuplicates();
    QSet<QString> copied;
    for (const QString &uid : sorted) {
        const QJsonObject def = definition(uid);
        if (!def.isEmpty()) {
            snapshot.features.append({uid, def});
            copied.insert(uid);
        }
    }
    // The features the copy stands on that are not part of the body: planes, axes and points come along into another
    // part; anything else (another body, a face of one) cannot, and a paste into another part is refused for it.
    QSet<QString> wanted;
    for (const auto &feature : snapshot.features) {
        features_named(feature.second, wanted);
    }
    QSet<QString> seen = copied;
    QStringList queue(wanted.begin(), wanted.end());
    while (!queue.isEmpty()) {
        const QString uid = queue.takeFirst();
        if (seen.contains(uid)) {
            continue;
        }
        seen.insert(uid);
        const QJsonObject answer = object_of(
            document.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()));
        const QString type = answer.value(QStringLiteral("type")).toString();
        const QJsonObject def = answer.value(QStringLiteral("def")).toObject();
        if (!def.isEmpty() && (is_wire_element(type) || type == QLatin1String("coordinate_system"))) {
            snapshot.extras.append({uid, def});
            QSet<QString> deeper;
            features_named(def, deeper);
            for (const QString &next : deeper) {
                queue.append(next);
            }
        } else {
            snapshot.unresolved.append(uid);
        }
    }
    std::sort(snapshot.extras.begin(), snapshot.extras.end(),
              [](const auto &a, const auto &b) { return feature_number(a.first) < feature_number(b.first); });
    const QJsonArray parameters =
        QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"parameters"})"))).array();
    for (const QJsonValue &row : parameters) {
        const QJsonObject object = row.toObject();
        NgParam param;
        param.kind = object.value(QStringLiteral("kind")).toString();
        param.owner = object.value(QStringLiteral("owner")).toString();
        param.value = object.value(QStringLiteral("value")).toDouble();
        snapshot.params.insert(object.value(QStringLiteral("name")).toString(), param);
    }
    return snapshot;
}

NgPasteResult paste_with_history(NgDocument &document, const NgBodySnapshot &snapshot, bool other_document) {
    NgPasteResult result;
    if (other_document && !snapshot.unresolved.isEmpty()) {
        result.error = QStringLiteral("the body stands on %1, which is not part of it and cannot come along into another part")
                           .arg(snapshot.unresolved.join(QStringLiteral(", ")));
        return result;
    }
    Carry with;
    with.params = snapshot.params;
    with.other_document = other_document;
    for (const auto &feature : snapshot.features) {
        with.owners.insert(feature.first);
    }
    // The planes, axes and points the body stood on are made again, first, with dimensions of their own: the copy
    // leans on nothing of the original. The caller puts them in a Geometrical Set of their own.
    QVector<QPair<QString, QJsonObject>> work;
    QSet<QString> extra_uids;
    if (other_document || snapshot.copy_datums_here) {
        work = snapshot.extras;
        for (const auto &extra : snapshot.extras) {
            with.owners.insert(extra.first);
            extra_uids.insert(extra.first);
        }
    }
    work += snapshot.features;
    int added = 0;                 // features now in the timeline because of this paste
    for (const auto &source : work) {
        QJsonObject def = carry(source.second, with).toObject();
        def.remove(QStringLiteral("name"));   // the copy gets the kernel's own numbering
        const QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}};
        try {
            const QJsonObject made = object_of(document.command(compact(command)));
            const QString error = made.value(QStringLiteral("error")).toString();
            if (!made.value(QStringLiteral("uid")).toString().isEmpty()) {
                ++added;   // a feature that failed stands in the timeline too
            }
            if (!error.isEmpty()) {
                result.error = error;
                take_back(document, added);
                result.features.clear();
                return result;
            }
            with.map.insert(source.first, made.value(QStringLiteral("uid")).toString());
            result.features.append(made.value(QStringLiteral("uid")).toString());
            if (extra_uids.contains(source.first)) {
                result.planes.append(made.value(QStringLiteral("uid")).toString());
            }
        } catch (const KernelError &error) {
            result.error = QString::fromStdString(error.what());
            take_back(document, added);
            result.features.clear();
            return result;
        }
    }
    if (snapshot.body_uid.isEmpty()) {
        return result;   // elements: no body to name
    }
    const QString head = feature_of(snapshot.body_uid);
    const auto at = with.map.constFind(head);
    if (at == with.map.constEnd()) {
        result.error = QStringLiteral("nothing was pasted");
        return result;
    }
    result.body_uid = *at + snapshot.body_uid.mid(head.size());
    return result;
}

NgBodySnapshot snapshot_elements(const NgDocument &document, const QStringList &uids) {
    NgBodySnapshot snapshot = snapshot_body(document, QString(), uids);
    snapshot.copy_datums_here = false;
    return snapshot;
}

namespace {

// The definition that fixes a plane, axis or point of `source` where it lies; `type` is its feature type. Empty (and
// `error` set) when `uid` is none of the three.
bool is_identity_matrix(const std::array<double, 16> *m) {
    if (m == nullptr) {
        return true;
    }
    for (int i = 0; i < 16; ++i) {
        if (std::abs((*m)[size_t(i)] - ((i % 5 == 0) ? 1.0 : 0.0)) > 1e-12) {
            return false;
        }
    }
    return true;
}

// A point moved by the placement (rotation and translation), and a direction turned by it.
QJsonArray moved_point(const QJsonValue &value, const std::array<double, 16> *m) {
    const QJsonArray p = value.toArray();
    if (m == nullptr || p.size() != 3) {
        return p;
    }
    QJsonArray out;
    for (int row = 0; row < 3; ++row) {
        out.append((*m)[size_t(row) * 4] * p.at(0).toDouble() + (*m)[size_t(row) * 4 + 1] * p.at(1).toDouble()
                   + (*m)[size_t(row) * 4 + 2] * p.at(2).toDouble() + (*m)[size_t(row) * 4 + 3]);
    }
    return out;
}

QJsonArray turned_direction(const QJsonValue &value, const std::array<double, 16> *m) {
    const QJsonArray d = value.toArray();
    if (m == nullptr || d.size() != 3) {
        return d;
    }
    QJsonArray out;
    for (int row = 0; row < 3; ++row) {
        out.append((*m)[size_t(row) * 4] * d.at(0).toDouble() + (*m)[size_t(row) * 4 + 1] * d.at(1).toDouble()
                   + (*m)[size_t(row) * 4 + 2] * d.at(2).toDouble());
    }
    return out;
}

// One piece of a curve (a line, a conic arc, a spline) moved by the placement.
QJsonObject moved_curve(QJsonObject piece, const std::array<double, 16> *m) {
    if (is_identity_matrix(m)) {
        return piece;
    }
    for (const char *key : {"start", "end", "center"}) {
        if (piece.value(QLatin1String(key)).isArray()) {
            piece.insert(QLatin1String(key), moved_point(piece.value(QLatin1String(key)), m));
        }
    }
    for (const char *key : {"normal", "x_axis"}) {
        if (piece.contains(QLatin1String(key))) {
            piece.insert(QLatin1String(key), turned_direction(piece.value(QLatin1String(key)), m));
        }
    }
    if (piece.contains(QStringLiteral("poles"))) {
        QJsonArray poles;
        for (const QJsonValue &pole : piece.value(QStringLiteral("poles")).toArray()) {
            poles.append(moved_point(pole, m));
        }
        piece.insert(QStringLiteral("poles"), poles);
    }
    return piece;
}

// The definition of a dead element: a curve copy holds its curves itself, the others a definition.
QJsonObject element_def(const QString &type, const QJsonObject &fixed) {
    if (type == QLatin1String("curve_copy")) {
        return QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("curves"), fixed.value(QStringLiteral("curves"))}};
    }
    return QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("definition"), fixed}};
}

QJsonObject fixed_definition(NgDocument &source, const QString &uid, QString &type, QString &error,
                             const std::array<double, 16> *placement = nullptr) {
    const QJsonObject feature = object_of(source.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()));
    type = feature.value(QStringLiteral("type")).toString();
    if (is_feature_curve(type)) {
        // A curve (a spline, a corner, a polyline, a circle): its exact pieces as they lie now, kept by a curve copy.
        const QJsonArray curves = QJsonDocument::fromJson(QByteArray::fromStdString(source.query(R"({"query":"feature_curves"})"))).array();
        for (const QJsonValue &value : curves) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("uid")).toString() != uid) {
                continue;
            }
            QJsonArray pieces;
            for (const QJsonValue &piece_value : row.value(QStringLiteral("fixed")).toArray()) {
                pieces.append(moved_curve(piece_value.toObject(), placement));
            }
            if (pieces.isEmpty()) {
                break;
            }
            type = QStringLiteral("curve_copy");
            return QJsonObject{{QStringLiteral("curves"), pieces}};
        }
        error = QStringLiteral("this curve cannot be read, so it cannot be pasted as a result");
        return QJsonObject();
    }
    if (type != QLatin1String("construction_plane") && type != QLatin1String("construction_axis")
        && type != QLatin1String("construction_point") && type != QLatin1String("line")) {
        error = QStringLiteral("As Result works on surfaces, curves, planes, axes, points and lines");
        return QJsonObject();
    }
    const QJsonObject datum = object_of(source.query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toStdString()));
    if (type == QLatin1String("line")) {
        // A line has ends: kept as the line between the two points where they are now.
        const QJsonObject segment = datum.value(QStringLiteral("drawn")).toObject().value(QStringLiteral("segment")).toObject();
        const auto end = [&](const char *key) {
            return QJsonObject{{QStringLiteral("point"), moved_point(segment.value(QLatin1String(key)), placement)}};
        };
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")},
                           {QStringLiteral("point1"), end("start")}, {QStringLiteral("point2"), end("end")}};
    }
    QJsonObject fixed{{QStringLiteral("type"), QStringLiteral("fixed")}};
    if (type == QLatin1String("construction_plane")) {
        fixed.insert(QStringLiteral("origin"), moved_point(datum.value(QStringLiteral("origin")), placement));
        fixed.insert(QStringLiteral("x_axis"), turned_direction(datum.value(QStringLiteral("x_axis")), placement));
        fixed.insert(QStringLiteral("y_axis"), turned_direction(datum.value(QStringLiteral("y_axis")), placement));
    } else if (type == QLatin1String("construction_axis")) {
        fixed.insert(QStringLiteral("origin"), moved_point(datum.value(QStringLiteral("origin")), placement));
        fixed.insert(QStringLiteral("direction"), turned_direction(datum.value(QStringLiteral("direction")), placement));
    } else {
        fixed.insert(QStringLiteral("point"), moved_point(datum.value(QStringLiteral("point")), placement));
    }
    return fixed;
}

} // namespace

QString reference_stamp(NgDocument &source, const QString &ref, bool body) {
    return reference_stamp(source, ref, body ? QStringLiteral("body") : QStringLiteral("datum"));
}

namespace {

// The definition of a sketch as a dead element: entities and plane only.
QJsonObject dead_sketch_definition(const QJsonObject &def) {
    QJsonObject out{{QStringLiteral("type"), QStringLiteral("sketch")}};
    for (const char *key : {"plane", "entities", "texts"}) {
        if (def.contains(QLatin1String(key))) {
            out.insert(QLatin1String(key), def.value(QLatin1String(key)));
        }
    }
    return out;
}

} // namespace

QString reference_stamp(NgDocument &source, const QString &ref, const QString &kind) {
    const bool body = kind == QLatin1String("body");
    try {
        if (kind == QLatin1String("sketch")) {
            const QJsonObject def = object_of(source.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(ref).toStdString()))
                                        .value(QStringLiteral("def")).toObject();
            if (def.value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
                return QString();
            }
            return QString::fromUtf8(QJsonDocument(dead_sketch_definition(def)).toJson(QJsonDocument::Compact));
        }
        if (body) {
            const QJsonArray rows =
                QJsonDocument::fromJson(QByteArray::fromStdString(source.query(R"({"query":"properties"})"))).object()
                    .value(QStringLiteral("bodies")).toArray();
            for (const QJsonValue &row : rows) {
                const QJsonObject object = row.toObject();
                if (object.value(QStringLiteral("uid")).toString() != ref) {
                    continue;
                }
                const auto text = [&object](const char *key) {
                    return QString::fromUtf8(QJsonDocument(QJsonArray{object.value(QLatin1String(key))}).toJson(QJsonDocument::Compact));
                };
                return QStringLiteral("%1|%2|%3|%4").arg(object.value(QStringLiteral("volume")).toDouble(), 0, 'g', 9)
                    .arg(object.value(QStringLiteral("area")).toDouble(), 0, 'g', 9).arg(text("center_of_mass"), text("bbox"));
            }
            return QString();
        }
        QString type;
        QString error;
        const QJsonObject fixed = fixed_definition(source, ref, type, error);
        return fixed.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(fixed).toJson(QJsonDocument::Compact));
    } catch (const KernelError &) {
        return QString();
    }
}

NgPasteResult paste_sketch_as_result(NgDocument &target, NgDocument &source, const QString &uid, bool same_part,
                                     const std::array<double, 16> *placement) {
    NgPasteResult result;
    try {
        QJsonObject def = object_of(source.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()))
                              .value(QStringLiteral("def")).toObject();
        if (def.value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
            result.error = QStringLiteral("this is no sketch");
            return result;
        }
        def = dead_sketch_definition(def);
        const QJsonValue plane = def.value(QStringLiteral("plane"));
        if (!plane.isString()) {
            result.error = QStringLiteral("a sketch on a face cannot be copied as a result");
            return result;
        }
        int added = 0;
        const QString where = plane.toString();
        const bool moved = !is_identity_matrix(placement);
        if (moved || (feature_number(where) > 0 && !same_part)) {
            // The plane it stands on comes first, fixed where it is (and moved by the placement the product gives it).
            QJsonObject frame;
            if (feature_number(where) > 0) {
                frame = object_of(source.query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(where).toStdString()));
            } else {
                const bool yz = where == QLatin1String("yz");
                const bool xz = where == QLatin1String("xz");
                frame = QJsonObject{{QStringLiteral("origin"), QJsonArray{0, 0, 0}},
                                    {QStringLiteral("x_axis"), yz ? QJsonArray{0, 1, 0} : QJsonArray{1, 0, 0}},
                                    {QStringLiteral("y_axis"), yz || xz ? QJsonArray{0, 0, 1} : QJsonArray{0, 1, 0}}};
            }
            if (frame.value(QStringLiteral("origin")).toArray().size() != 3) {
                result.error = QStringLiteral("the plane of the sketch cannot be read");
                return result;
            }
            const QJsonObject fixed{{QStringLiteral("type"), QStringLiteral("fixed")},
                                    {QStringLiteral("origin"), moved_point(frame.value(QStringLiteral("origin")), moved ? placement : nullptr)},
                                    {QStringLiteral("x_axis"), turned_direction(frame.value(QStringLiteral("x_axis")), moved ? placement : nullptr)},
                                    {QStringLiteral("y_axis"), turned_direction(frame.value(QStringLiteral("y_axis")), moved ? placement : nullptr)}};
            const QJsonObject made_plane = object_of(target.command(compact(QJsonObject{
                {QStringLiteral("cmd"), QStringLiteral("add_feature")},
                {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_plane")},
                                                    {QStringLiteral("definition"), fixed}}}})));
            if (!made_plane.value(QStringLiteral("error")).toString().isEmpty() || made_plane.value(QStringLiteral("uid")).toString().isEmpty()) {
                result.error = made_plane.value(QStringLiteral("error")).toString();
                return result;
            }
            const QString plane_uid = made_plane.value(QStringLiteral("uid")).toString();
            def.insert(QStringLiteral("plane"), plane_uid);
            result.features.append(plane_uid);
            result.planes.append(plane_uid);
            ++added;
        }
        const QJsonObject made = object_of(target.command(compact(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})));
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty() || made.value(QStringLiteral("uid")).toString().isEmpty()) {
            result.error = error.isEmpty() ? QStringLiteral("the sketch did not come in") : error;
            take_back(target, added);
            result.features.clear();
            result.planes.clear();
            return result;
        }
        result.features.append(made.value(QStringLiteral("uid")).toString());
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

QStringList body_uids_in(NgDocument &document) {
    QStringList uids;
    const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})"))).array();
    for (const QJsonValue &row : rows) {
        uids.append(row.toObject().value(QStringLiteral("uid")).toString());
    }
    return uids;
}

NgPasteResult place_bodies(NgDocument &document, const QStringList &bodies, const std::array<double, 16> &placement) {
    NgPasteResult result;
    bool identity = true;
    for (int i = 0; i < 16; ++i) {
        identity = identity && std::abs(placement[size_t(i)] - ((i % 5 == 0) ? 1.0 : 0.0)) < 1e-12;
    }
    if (identity || bodies.isEmpty()) {
        return result;
    }
    QJsonArray rows;
    for (int row = 0; row < 3; ++row) {
        rows.append(QJsonArray{placement[size_t(row) * 4], placement[size_t(row) * 4 + 1], placement[size_t(row) * 4 + 2],
                               placement[size_t(row) * 4 + 3]});
    }
    try {
        const QJsonObject made = object_of(document.command(compact(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("move")},
                                                {QStringLiteral("bodies"), QJsonArray::fromStringList(bodies)},
                                                {QStringLiteral("copy"), false},
                                                {QStringLiteral("transform"), QJsonObject{{QStringLiteral("type"), QStringLiteral("free")},
                                                                                           {QStringLiteral("matrix"), rows}}}}}})));
        result.error = made.value(QStringLiteral("error")).toString();
        if (result.error.isEmpty()) {
            result.features.append(made.value(QStringLiteral("uid")).toString());
        }
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

NgPasteResult move_to_placement(NgDocument &document, const QString &body, const std::array<double, 16> &placement) {
    NgPasteResult result;
    try {
        const QJsonArray features = object_of(document.query(R"({"query":"timeline"})")).value(QStringLiteral("features")).toArray();
        for (const QJsonValue &row : features) {
            if (row.toObject().value(QStringLiteral("type")).toString() != QLatin1String("move")) {
                continue;
            }
            const QString uid = row.toObject().value(QStringLiteral("uid")).toString();
            QJsonObject def = object_of(document.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()))
                                  .value(QStringLiteral("def")).toObject();
            QJsonObject transform = def.value(QStringLiteral("transform")).toObject();
            if (def.value(QStringLiteral("bodies")).toArray() != QJsonArray{body} || def.value(QStringLiteral("copy")).toBool()
                || transform.value(QStringLiteral("type")).toString() != QLatin1String("free")) {
                continue;
            }
            QJsonArray rows;
            for (int r = 0; r < 3; ++r) {
                rows.append(QJsonArray{placement[size_t(r) * 4], placement[size_t(r) * 4 + 1], placement[size_t(r) * 4 + 2], placement[size_t(r) * 4 + 3]});
            }
            transform.insert(QStringLiteral("matrix"), rows);
            def.insert(QStringLiteral("transform"), transform);
            result.error = object_of(document.command(compact(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")},
                                                                          {QStringLiteral("uid"), uid},
                                                                          {QStringLiteral("def"), def}})))
                               .value(QStringLiteral("error")).toString();
            result.features.append(uid);
            return result;
        }
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
        return result;
    }
    return place_bodies(document, QStringList{body}, placement);
}

NgPasteResult paste_element_as_result(NgDocument &target, NgDocument &source, const QString &uid, bool same_part,
                                      const std::array<double, 16> *placement) {
    try {
        const QString type = object_of(source.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()))
                                 .value(QStringLiteral("type")).toString();
        if (type == QLatin1String("sketch")) {
            return paste_sketch_as_result(target, source, uid, same_part, placement);
        }
        const QStringList bodies = bodies_of_feature(source, uid);
        if (!bodies.isEmpty()) {
            // A surface: a ready surface of each of its bodies, as a solid is pasted As Result.
            NgPasteResult all;
            for (const QString &body : bodies) {
                const QStringList before = body_uids_in(target);
                const NgPasteResult one = paste_as_result_from(target, source, body);
                if (!one.error.isEmpty()) {
                    take_back(target, int(all.features.size()));
                    all.error = one.error;
                    all.features.clear();
                    return all;
                }
                all.features.append(one.features);
                if (!is_identity_matrix(placement)) {
                    QStringList fresh;
                    for (const QString &made : body_uids_in(target)) {
                        if (!before.contains(made)) {
                            fresh.append(made);
                        }
                    }
                    all.error = place_bodies(target, fresh, *placement).error;
                    if (!all.error.isEmpty()) {
                        return all;
                    }
                }
            }
            return all;
        }
    } catch (const KernelError &error) {
        NgPasteResult result;
        result.error = QString::fromStdString(error.what());
        return result;
    }
    return paste_datum_as_result(target, source, uid, placement);
}

NgPasteResult update_linked_sketch(NgDocument &target, NgDocument &source, const QString &target_uid, const QString &ref) {
    NgPasteResult result;
    try {
        QJsonObject def = object_of(source.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(ref).toStdString()))
                              .value(QStringLiteral("def")).toObject();
        if (def.value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
            result.error = QStringLiteral("the reference is no sketch");
            return result;
        }
        def = dead_sketch_definition(def);
        // The copy keeps the plane it stands on here.
        const QJsonObject mine = object_of(target.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(target_uid).toStdString()))
                                     .value(QStringLiteral("def")).toObject();
        def.insert(QStringLiteral("plane"), mine.value(QStringLiteral("plane")));
        const QJsonObject edited = object_of(target.command(compact(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), target_uid}, {QStringLiteral("def"), def}})));
        result.error = edited.value(QStringLiteral("error")).toString();
        result.features.append(target_uid);
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

NgPasteResult update_linked_datum(NgDocument &target, NgDocument &source, const QString &target_uid, const QString &ref,
                                  const std::array<double, 16> *placement) {
    NgPasteResult result;
    try {
        QString type;
        const QJsonObject fixed = fixed_definition(source, ref, type, result.error, placement);
        if (fixed.isEmpty()) {
            return result;
        }
        const QJsonObject edited = object_of(target.command(compact(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), target_uid},
            {QStringLiteral("def"), element_def(type, fixed)}})));
        result.error = edited.value(QStringLiteral("error")).toString();
        result.features.append(target_uid);
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

NgPasteResult update_linked_body(NgDocument &target, NgDocument &source, const QString &target_uid, const QString &ref) {
    // The new solid is read into a part of its own first (a source that cannot be read leaves the old one as it was), then
    // takes the old one's place under the same feature: what was done with the copy since (its placement in the assembly,
    // a Boolean operation) stays on it.
    const std::unique_ptr<NgDocument> scratch = NgDocument::new_part();
    NgPasteResult result = paste_as_result_from(*scratch, source, ref);
    if (!result.error.isEmpty() || result.features.isEmpty()) {
        return result;
    }
    try {
        const QJsonObject def = object_of(scratch->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(result.features.first()).toStdString()))
                                    .value(QStringLiteral("def")).toObject();
        const QJsonObject done = object_of(target.command(compact(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")},
                                                                              {QStringLiteral("uid"), target_uid},
                                                                              {QStringLiteral("def"), def}})));
        result.error = done.value(QStringLiteral("error")).toString();
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    result.features = QStringList{target_uid};
    result.body_uid = target_uid + QStringLiteral(".b0");
    return result;
}

NgPasteResult paste_datum_as_result(NgDocument &target, NgDocument &source, const QString &uid,
                                    const std::array<double, 16> *placement) {
    NgPasteResult result;
    try {
        QString type;
        const QJsonObject fixed = fixed_definition(source, uid, type, result.error, placement);
        if (fixed.isEmpty()) {
            return result;
        }
        const QJsonObject made = object_of(target.command(compact(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), element_def(type, fixed)}})));
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            result.error = error;
            return result;
        }
        result.features.append(made.value(QStringLiteral("uid")).toString());
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

NgPasteResult paste_as_result(NgDocument &document, const QString &body_uid) {
    return paste_as_result_from(document, document, body_uid);
}

NgPasteResult paste_datum_linked(NgDocument &document, const QString &uid) {
    NgPasteResult result;
    try {
        const QString type = object_of(document.query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString()))
                                 .value(QStringLiteral("type")).toString();
        const QStringList bodies = bodies_of_feature(document, uid);
        if (!bodies.isEmpty()) {
            // A surface follows its source the way a solid does.
            for (const QString &body : bodies) {
                const NgPasteResult one = paste_body_linked(document, body);
                if (!one.error.isEmpty()) {
                    take_back(document, int(result.features.size()));
                    result.features.clear();
                    result.error = one.error;
                    return result;
                }
                result.features.append(one.features);
            }
            return result;
        }
        QJsonObject definition;
        QJsonObject whole;   // a definition that is not {type, definition}
        if (is_feature_curve(type)) {
            whole = QJsonObject{{QStringLiteral("type"), QStringLiteral("curve_copy")}, {QStringLiteral("source"), uid}};
        } else if (type == QLatin1String("line")) {
            // The line between the source's ends: still a line, and it follows.
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")},
                                     {QStringLiteral("point1"), uid + QStringLiteral(":start")},
                                     {QStringLiteral("point2"), uid + QStringLiteral(":end")}};
        } else if (type == QLatin1String("construction_plane")) {
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("offset")}, {QStringLiteral("plane"), uid},
                                     {QStringLiteral("distance"), 0}};
        } else if (type == QLatin1String("construction_axis")) {
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("edge")}, {QStringLiteral("edge"), uid}};
        } else if (type == QLatin1String("construction_point")) {
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("point")}, {QStringLiteral("point"), uid}};
        } else {
            result.error = QStringLiteral("With Link works on surfaces, curves, planes, axes, points and lines");
            return result;
        }
        const QJsonObject made = object_of(document.command(compact(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), !whole.isEmpty() ? whole : QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("definition"), definition}}}})));
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            result.error = error;
            return result;
        }
        result.features.append(made.value(QStringLiteral("uid")).toString());
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

NgPasteResult paste_body_linked(NgDocument &document, const QString &body_uid) {
    NgPasteResult result;
    const QJsonObject command{
        {QStringLiteral("cmd"), QStringLiteral("add_feature")},
        {QStringLiteral("def"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("move")},
                     {QStringLiteral("bodies"), QJsonArray{body_uid}},
                     {QStringLiteral("copy"), true},
                     {QStringLiteral("transform"), QJsonObject{{QStringLiteral("type"), QStringLiteral("translate_xyz")},
                                                               {QStringLiteral("x"), 0}, {QStringLiteral("y"), 0},
                                                               {QStringLiteral("z"), 0}}}}}};
    try {
        const QJsonObject made = object_of(document.command(compact(command)));
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            result.error = error;
            return result;
        }
        const QString uid = made.value(QStringLiteral("uid")).toString();
        result.features.append(uid);
        result.body_uid = uid + QStringLiteral(".b0");
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    return result;
}

NgPasteResult paste_as_result_from(NgDocument &target, NgDocument &source, const QString &body_uid) {
    NgPasteResult result;
    // The body travels as a STEP file, the way any solid comes in from another program; it lands as a ready solid.
    const QString path = QDir::temp().filePath(QStringLiteral("cadcat_paste_%1.step").arg(QUuid::createUuid().toString(QUuid::Id128)));
    try {
        source.command(compact(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("export")},
                                           {QStringLiteral("path"), path},
                                           {QStringLiteral("bodies"), QJsonArray{body_uid}}}));
        const QSet<QString> before = body_uids(target);
        const QJsonObject made = object_of(target.command(compact(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("import_file")},
                                                                              {QStringLiteral("path"), path},
                                                                              {QStringLiteral("wrap"), false}})));
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            result.error = error;
        } else {
            QStringList fresh;
            for (const QString &uid : body_uids(target)) {
                if (!before.contains(uid)) {
                    fresh.append(uid);
                }
            }
            fresh.sort();
            if (fresh.isEmpty()) {
                result.error = QStringLiteral("the body did not come in");
            } else {
                result.body_uid = fresh.first();
                result.features.append(feature_of(fresh.first()));
            }
        }
    } catch (const KernelError &error) {
        result.error = QString::fromStdString(error.what());
    }
    QFile::remove(path);
    return result;
}

} // namespace cadcat
