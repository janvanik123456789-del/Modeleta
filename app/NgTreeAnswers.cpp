// SPDX-License-Identifier: MIT
#include "NgTreeAnswers.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include <memory>

namespace cadcat {

namespace {

QJsonDocument ask(const NgDocument &document, const QString &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(json.toStdString())));
}

QJsonObject feature_def(const NgDocument &document, const QString &uid) {
    return ask(document, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("def")).toObject();
}

// A user parameter's comment as JSON: the shell keeps its own records there (sets, sketch helpers).
QJsonObject parameter_comment(const NgDocument &document, const char *name) {
    for (const QJsonValue &value : ask(document, QStringLiteral(R"({"query":"parameters"})")).array()) {
        const QJsonObject row = value.toObject();
        if (row.value(QStringLiteral("name")).toString() == QLatin1String(name)) {
            return QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
        }
    }
    return QJsonObject();
}

// The files a product links that hold placements of their own, read on the side (as NgShell's read_links does).
void read_links(const QString &owner_file, QJsonObject &components, QHash<QString, NgLinkedAnswers> &linked, int depth) {
    if (owner_file.isEmpty() || depth > 8) {
        return;
    }
    const QDir folder = QFileInfo(owner_file).absoluteDir();
    QJsonArray rows = components.value(QStringLiteral("components")).toArray();
    for (int i = 0; i < rows.size(); ++i) {
        QJsonObject row = rows.at(i).toObject();
        const QString link = row.value(QStringLiteral("link")).toString();
        if (link.isEmpty()) {
            continue;
        }
        const QString file = QFileInfo(folder.filePath(link)).absoluteFilePath();
        row.insert(QStringLiteral("link_abs"), file);
        rows[i] = row;
        if (linked.contains(file) || !QFileInfo::exists(file)) {
            continue;
        }
        try {
            const std::unique_ptr<NgDocument> other = NgDocument::open(file.toStdString());
            NgLinkedAnswers sub;
            sub.components = ask(*other, QStringLiteral(R"({"query":"components"})")).object();
            sub.bodies = bodies_of(ask(*other, QStringLiteral(R"({"query":"bodies"})")));
            if (!other->is_product()) {
                fill_linked_part(sub, *other, file);
            }
            linked.insert(file, sub);   // before the recursion: a file that links itself ends here
            read_links(file, sub.components, linked, depth + 1);
            linked[file] = sub;
        } catch (const std::exception &) {
            // A file that does not open stays what the kernel shows: one component with its bodies.
        }
    }
    components.insert(QStringLiteral("components"), rows);
}

} // namespace

NgPartState read_part_state(const NgDocument &document) {
    NgPartState state;
    try {
        const QJsonObject answer = ask(document, QStringLiteral(R"({"query":"property_sets","component":"C0"})")).object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                if (set.toObject().value(QStringLiteral("name")).toString() != QLatin1String("CADCAT")) {
                    continue;
                }
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString() != QLatin1String("part_state")) {
                        continue;
                    }
                    const QJsonObject saved = QJsonDocument::fromJson(property.toObject().value(QStringLiteral("value")).toString().toUtf8()).object();
                    state.work_body = saved.value(QStringLiteral("work")).toString();
                    for (const QJsonValue &v : saved.value(QStringLiteral("empty")).toArray()) {
                        state.empty_bodies << v.toString();
                    }
                    for (const QJsonValue &v : saved.value(QStringLiteral("dead")).toArray()) {
                        state.dead_elements << v.toString();
                    }
                    for (const QJsonValue &v : saved.value(QStringLiteral("linked")).toArray()) {
                        state.linked_elements << v.toString();
                    }
                    for (const QJsonValue &v : saved.value(QStringLiteral("xlinks")).toArray()) {
                        state.external_links << v.toObject().value(QStringLiteral("uid")).toString();
                    }
                    state.measures = saved.value(QStringLiteral("measures")).toArray();
                    const QJsonObject members = saved.value(QStringLiteral("feature_body")).toObject();
                    for (auto it = members.begin(); it != members.end(); ++it) {
                        state.feature_body.insert(it.key(), it.value().toString());
                    }
                }
            }
        }
    } catch (const std::exception &) {
        // A file without the property opens as a part with no remembered state.
    }
    return state;
}

void fill_linked_part(NgLinkedAnswers &linked, const NgDocument &document, const QString &file) {
    NgTreeAnswers own = gather_tree_answers(document, read_part_state(document), file);
    linked.timeline = own.timeline;
    linked.operations = own.operations;
    linked.sketches = own.sketches;
    linked.geo_sets = own.geo_sets;
    linked.empty_bodies = own.empty_bodies;
    linked.feature_body = own.feature_body;
}

NgTreeAnswers gather_tree_answers(const NgDocument &document, const NgPartState &state, const QString &file) {
    NgTreeAnswers answers;
    try {
        for (const QJsonValue &value : ask(document, QStringLiteral(R"({"query":"drawings"})")).array()) {
            const QJsonObject row = value.toObject();
            answers.drawings.append(QJsonObject{{"id", row.value("drawing")}, {"name", row.value("name")}});
        }
        for (const QJsonValue &value : state.measures) {
            const QJsonObject record = value.toObject();
            answers.measures.append(QJsonObject{{QStringLiteral("id"), record.value(QStringLiteral("id"))},
                                                {QStringLiteral("label"), record.value(QStringLiteral("label"))},
                                                {QStringLiteral("type"), record.value(QStringLiteral("type"))},
                                                {QStringLiteral("visible"), record.value(QStringLiteral("visible"))}});
        }
        answers.analyses = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"analyses"})"))).array();
        answers.timeline = ask(document, QStringLiteral(R"({"query":"timeline"})")).object();
        if (document.is_product()) {
            answers.components = ask(document, QStringLiteral(R"({"query":"components"})")).object();
            read_links(file, answers.components, answers.linked, 0);
            answers.joints = ask(document, QStringLiteral(R"({"query":"joints"})")).object();
        } else {
            const QJsonObject helpers = parameter_comment(document, "cadcat_sketch_helpers");
            QJsonArray with_volumes;
            bool volumes_asked = false;
            const auto volumes = [&] {
                if (!volumes_asked) {
                    with_volumes = ask(document, QStringLiteral(R"({"query":"bodies","volumes":true})")).array();
                    volumes_asked = true;
                }
                return with_volumes;
            };
            for (const QJsonValue &value : answers.timeline.value(QStringLiteral("features")).toArray()) {
                const QJsonObject row = value.toObject();
                const QString type = row.value(QStringLiteral("type")).toString();
                const QString uid = row.value(QStringLiteral("uid")).toString();
                if (state.external_links.contains(uid)) {
                    answers.operations.insert(uid, QStringLiteral("link"));
                    if (type != QLatin1String("sketch")) {
                        continue;
                    }
                }
                if (type == QLatin1String("sketch")) {
                    if (!answers.operations.contains(uid) && state.dead_elements.contains(uid)) {
                        answers.operations.insert(uid, QStringLiteral("dead"));
                    }
                    QJsonObject sketch = ask(document, QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object();
                    sketch.insert(QStringLiteral("helpers"), helpers.value(uid).toArray());   // hidden helper geometry: not listed
                    answers.sketches.insert(uid, sketch);
                    continue;
                }
                if (type == QLatin1String("curve_move")) {
                    const QString how = feature_def(document, uid).value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
                    if (how == QLatin1String("symmetry") || how == QLatin1String("rotate") || how == QLatin1String("scaling") || how == QLatin1String("affinity")) {
                        answers.operations.insert(uid, how);
                    }
                    continue;
                }
                if (is_wire_element(type)) {   // a plane, axis, point, line or curve
                    if (type == QLatin1String("construction_axis") && !state.dead_elements.contains(uid) && !state.linked_elements.contains(uid)
                        && feature_def(document, uid).value(QStringLiteral("definition")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("circular_face")) {
                        answers.operations.insert(uid, QStringLiteral("revolution_axis"));
                    }
                    if (state.dead_elements.contains(uid)) {
                        answers.operations.insert(uid, QStringLiteral("dead"));
                    } else if (state.linked_elements.contains(uid)) {
                        answers.operations.insert(uid, QStringLiteral("link"));
                    }
                    continue;
                }
                if (type == QLatin1String("move")) {
                    if (state.linked_elements.contains(uid)) {
                        bool surface = false;
                        const QJsonArray rows = volumes();
                        for (const QJsonValue &body_value : rows.size() <= 40 ? rows : QJsonArray()) {
                            const QJsonObject body = body_value.toObject();
                            if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) == uid) {
                                surface = body.contains(QStringLiteral("volume")) && body.value(QStringLiteral("volume")).toDouble(1.0) <= 1e-9;
                            }
                        }
                        answers.operations.insert(uid, surface ? QStringLiteral("surfacelink") : QStringLiteral("link"));
                        continue;
                    }
                    const QString how = feature_def(document, uid).value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
                    if (how == QLatin1String("translate_along") || how == QLatin1String("point_to_point")) {
                        answers.operations.insert(uid, QStringLiteral("translate"));
                    } else if (how == QLatin1String("symmetry") || how == QLatin1String("rotate") || how == QLatin1String("scaling") || how == QLatin1String("affinity")) {
                        answers.operations.insert(uid, how);
                    }
                    continue;
                }
                if (type == QLatin1String("base")) {
                    // Surfaces that came ready are told from solids by having no volume.
                    int own = 0, flat = 0;
                    const QJsonArray rows = volumes();
                    for (const QJsonValue &body_value : rows.size() <= 40 ? rows : QJsonArray()) {
                        const QJsonObject body = body_value.toObject();
                        if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) != uid) {
                            continue;
                        }
                        ++own;
                        flat += body.contains(QStringLiteral("volume")) && !body.value(QStringLiteral("mesh")).toBool(false)
                                && body.value(QStringLiteral("volume")).toDouble(1.0) <= 1e-9;
                    }
                    if (own > 0 && own == flat) {
                        answers.operations.insert(uid, QStringLiteral("surface"));
                    }
                    continue;
                }
                if (type == QLatin1String("combine")) {
                    answers.combines.insert(uid, feature_def(document, uid));
                    continue;
                }
                if (type == QLatin1String("extrude") || type == QLatin1String("revolve") || type == QLatin1String("sweep")) {
                    const QJsonObject def = feature_def(document, uid);
                    answers.operations.insert(uid, def.value(QStringLiteral("surface")).toBool(false) ? QStringLiteral("surface")
                                                                                                      : def.value(QStringLiteral("operation")).toString());
                }
            }
            answers.geo_sets = parameter_comment(document, "cadcat_geometrical_sets");
            answers.empty_bodies = state.empty_bodies;
            answers.work_body = state.work_body;
            answers.feature_body = state.feature_body;
        }
        answers.bodies = bodies_of(ask(document, QStringLiteral(R"({"query":"bodies"})")));
    } catch (const std::exception &) {
        // The kernel is the only truth: when it cannot answer, the tree shows the title and the datums.
        answers = NgTreeAnswers{};
    }
    return answers;
}

NgTreeNode document_tree(const NgDocument &document, const QString &title, const QString &file) {
    const NgTreeAnswers answers = gather_tree_answers(document, read_part_state(document), file);
    return document.is_product() ? build_product_tree(title, answers) : build_part_tree(title, answers);
}

} // namespace cadcat
