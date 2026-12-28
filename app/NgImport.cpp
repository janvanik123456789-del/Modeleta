// SPDX-License-Identifier: MIT
#include "NgImport.hpp"

#include "NgFilePoints.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

namespace cadcat {

namespace {

QJsonDocument ask(const NgDocument &document, const char *json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(json)));
}

QJsonObject run(NgDocument &document, const QJsonObject &command) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
        .object();
}

int undo_depth(const NgDocument &document) {
    return ask(document, R"({"query":"document"})").object().value(QStringLiteral("undo_depth")).toInt();
}

QString newest_feature_uid(const NgDocument &document) {
    QString best;
    int best_number = -1;
    for (const QJsonValue &value : ask(document, R"({"query":"timeline"})").object().value(QStringLiteral("features")).toArray()) {
        const QString uid = value.toObject().value(QStringLiteral("uid")).toString();
        bool ok = false;
        const int number = uid.mid(1).toInt(&ok);
        if (ok && number > best_number) {
            best_number = number;
            best = uid;
        }
    }
    return best;
}

// The set the import fills: the part's first one, else a new "Geometrical Set.1" at the part's level.
QJsonObject with_import_set(QJsonObject sets) {
    QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
    if (list.isEmpty()) {
        list.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("GS1")}, {QStringLiteral("name"), QStringLiteral("Geometrical Set.1")},
                                {QStringLiteral("parent"), QStringLiteral("root")}, {QStringLiteral("members"), QJsonArray()}});
        sets.insert(QStringLiteral("sets"), list);
        sets.insert(QStringLiteral("counter"), 1);
        sets.insert(QStringLiteral("active"), QString());
    }
    return sets;
}

QJsonObject add_members(QJsonObject sets, const QStringList &uids) {
    sets = with_import_set(sets);
    QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
    QJsonObject first = list.at(0).toObject();
    QJsonArray members = first.value(QStringLiteral("members")).toArray();
    for (const QString &uid : uids) {
        if (!members.contains(uid)) {
            members.append(uid);
        }
    }
    first.insert(QStringLiteral("members"), members);
    list[0] = first;
    sets.insert(QStringLiteral("sets"), list);
    return sets;
}

// The surfaces that came ready: the "base" features whose every body is a sheet.
QStringList ready_surfaces(const NgDocument &document) {
    const QJsonArray bodies = ask(document, R"({"query":"bodies","properties":true})").array();
    QStringList found;
    for (const QJsonValue &row : ask(document, R"({"query":"timeline"})").object().value(QStringLiteral("features")).toArray()) {
        const QString uid = row.toObject().value(QStringLiteral("uid")).toString();
        if (row.toObject().value(QStringLiteral("type")).toString() != QLatin1String("base")) {
            continue;
        }
        int own = 0, sheets = 0;
        for (const QJsonValue &value : bodies) {
            const QJsonObject body = value.toObject();
            if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) == uid) {
                ++own;
                sheets += body.value(QStringLiteral("kind")).toString() == QLatin1String("sheet");
            }
        }
        if (own > 0 && own == sheets) {
            found << uid;
        }
    }
    return found;
}

// One feature made from the file, named as the file names it.
QString add_feature(NgDocument &document, const QJsonObject &def, const QString &name) {
    run(document, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}});
    const QString uid = newest_feature_uid(document);
    if (!name.isEmpty() && !uid.isEmpty()) {
        try {
            run(document, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("rename_feature")}, {QStringLiteral("uid"), uid}, {QStringLiteral("name"), name}});
        } catch (const KernelError &) {
            // a name the kernel will not take (given twice): the element keeps its own
        }
    }
    return uid;
}

QJsonArray vec(const std::array<double, 3> &v) {
    return QJsonArray{v[0], v[1], v[2]};
}

} // namespace

QJsonObject read_geo_sets(const NgDocument &document) {
    try {
        for (const QJsonValue &value : ask(document, R"({"query":"parameters"})").array()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String("cadcat_geometrical_sets")) {
                return QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
    } catch (const KernelError &) {
    }
    return QJsonObject();
}

void write_geo_sets(NgDocument &document, const QJsonObject &sets) {
    const bool known = !read_geo_sets(document).isEmpty();
    run(document, QJsonObject{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                              {QStringLiteral("name"), QStringLiteral("cadcat_geometrical_sets")},
                              {QStringLiteral("value"), 0},
                              {QStringLiteral("comment"), QString::fromUtf8(QJsonDocument(sets).toJson(QJsonDocument::Compact))}});
}

void add_dead_elements(NgDocument &document, const QStringList &uids) {
    if (uids.isEmpty()) {
        return;
    }
    // The state as the file keeps it, with the new elements added to "dead".
    QJsonObject state;
    try {
        const QJsonObject answer = ask(document, R"({"query":"property_sets","component":"C0"})").object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                if (set.toObject().value(QStringLiteral("name")).toString() != QLatin1String("CADCAT")) {
                    continue;
                }
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString() == QLatin1String("part_state")) {
                        state = QJsonDocument::fromJson(property.toObject().value(QStringLiteral("value")).toString().toUtf8()).object();
                    }
                }
            }
        }
    } catch (const KernelError &) {
    }
    QJsonArray dead = state.value(QStringLiteral("dead")).toArray();
    for (const QString &uid : uids) {
        if (!dead.contains(uid)) {
            dead.append(uid);
        }
    }
    state.insert(QStringLiteral("dead"), dead);
    run(document, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_property")}, {QStringLiteral("key"), QStringLiteral("part_state")},
                              {QStringLiteral("owner"), QStringLiteral("C0")}, {QStringLiteral("set"), QStringLiteral("CADCAT")},
                              {QStringLiteral("type"), QStringLiteral("text")},
                              {QStringLiteral("value"), QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact))}});
}

bool is_neutral_file(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("stp") || suffix == QLatin1String("step") || suffix == QLatin1String("igs") || suffix == QLatin1String("iges")
           || suffix == QLatin1String("brep") || suffix == QLatin1String("brp") || suffix == QLatin1String("stl");
}

std::unique_ptr<NgDocument> import_neutral(const QString &path) {
    // The file's free points, planes and curves: the kernel reads bodies only, so they are read beside it.
    const QVector<FilePoint> points = file_points(path);
    const QVector<FilePlane> planes = file_planes(path);
    const QVector<FileCurve> curves = file_curves(path);
    std::unique_ptr<NgDocument> document;
    try {
        const QTemporaryDir folder;
        document = NgDocument::import_file(kernel_input(path, folder.path()).toStdString());
    } catch (const KernelError &) {
        if (points.isEmpty() && planes.isEmpty() && curves.isEmpty()) {
            throw;
        }
        document = NgDocument::new_part();   // a file of points alone: a part to hold them
    }
    if (document->is_product()) {
        return document;   // an assembly: its parts keep what they hold
    }
    add_file_elements(*document, points, planes, curves, file_frames(path));
    return document;
}

void add_file_elements(NgDocument &target, const QVector<FilePoint> &points, const QVector<FilePlane> &planes,
                       const QVector<FileCurve> &curves, const QVector<FileFrame> &frames) {
    NgDocument *document = &target;
    const int depth = undo_depth(*document);
    QStringList members = ready_surfaces(*document);
    QStringList dead;
    for (const FilePoint &point : points) {
        const QString uid = add_feature(*document, QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_point")},
                                                               {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")},
                                                                                                          {QStringLiteral("point"), vec(point.at)}}}},
                                        point.name);
        members << uid;
        dead << uid;
    }
    for (const FilePlane &plane : planes) {
        const QString uid = add_feature(*document, QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_plane")},
                                                               {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")},
                                                                                                          {QStringLiteral("origin"), vec(plane.origin)},
                                                                                                          {QStringLiteral("x_axis"), vec(plane.x_axis)},
                                                                                                          {QStringLiteral("y_axis"), vec(plane.y_axis)}}}},
                                        plane.name);
        members << uid;
        dead << uid;
    }
    // A single straight curve is a Line (an axis and a direction to the commands), the others curves.
    for (const FileCurve &curve : curves) {
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("curve_copy")}, {QStringLiteral("curves"), curve.pieces}};
        const QJsonObject first = curve.pieces.first().toObject();
        if (curve.pieces.size() == 1 && first.value(QStringLiteral("type")).toString() == QLatin1String("line")) {
            const auto end = [&first](const char *key) { return QJsonObject{{QStringLiteral("point"), first.value(QLatin1String(key))}}; };
            def = QJsonObject{{QStringLiteral("type"), QStringLiteral("line")},
                              {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")},
                                                                          {QStringLiteral("point1"), end("start")}, {QStringLiteral("point2"), end("end")}}}};
        }
        try {
            const QString uid = add_feature(*document, def, curve.name);
            members << uid;
            dead << uid;
        } catch (const KernelError &) {
            // a curve the kernel cannot make is left out
        }
    }
    // The axis systems stand on their own, not in a Geometrical Set.
    bool framed = false;
    for (const FileFrame &frame : frames) {
        const auto along = [&frame](const std::array<double, 3> &direction) {
            return QJsonObject{{QStringLiteral("origin"), vec(frame.origin)}, {QStringLiteral("direction"), vec(direction)}};
        };
        try {
            add_feature(*document, QJsonObject{{QStringLiteral("type"), QStringLiteral("coordinate_system")},
                                               {QStringLiteral("origin"), QJsonObject{{QStringLiteral("point"), vec(frame.origin)}}},
                                               {QStringLiteral("z_axis"), along(frame.z_axis)},
                                               {QStringLiteral("x_axis"), along(frame.x_axis)}},
                        frame.name);
            framed = true;
        } catch (const KernelError &) {
            // an axis system the kernel cannot make is left out
        }
    }
    if (members.isEmpty() && !framed) {
        return;
    }
    if (!members.isEmpty()) {
        write_geo_sets(*document, add_members(read_geo_sets(*document), members));
        add_dead_elements(*document, dead);
    }
    if (undo_depth(*document) > depth + 1) {
        run(*document, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                   {QStringLiteral("label"), QStringLiteral("Import")}});
    }
    // An import is not the user's change: the file is as read.
    try {
        run(*document, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("mark_saved")}});
    } catch (const KernelError &) {
    }
}

} // namespace cadcat
