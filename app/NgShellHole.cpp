// SPDX-License-Identifier: MIT
// Hole (docs/DIRY.md): pick up to two edges, click a planar face: a sketch with a point appears at the click, already held by its
// distances from the edges, and a simple hole stands there; the Hole panel on the right then says what it is like. The whole hole
// is one Undo step, and Cancel leaves no trace (the panel works inside a checkpoint of the document).
#include "NgShell.hpp"
#include "NgDocument.hpp"
#include "NgHolePanel.hpp"
#include "NgLog.hpp"
#include "NgSketcher.hpp"
#include "NgThreadDatabase.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDockWidget>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QShortcut>

#include <algorithm>
#include <cmath>

namespace cadcat {

namespace {

QString command_json(const QJsonObject &command) {
    return QString::fromUtf8(QJsonDocument(command).toJson(QJsonDocument::Compact));
}

} // namespace

// Esc while the command waits: the picks go and the command is over.
void NgShell::cancel_hole() {
    disconnect(hole_pick_);
    if (hole_escape_ != nullptr) {
        hole_escape_->setEnabled(false);
    }
    if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
        doc->viewer->set_chain_picking(false);
        doc->viewer->drop_picks();
    }
    hint_->setText(QCoreApplication::translate("cadcat", "Hole cancelled"));
}

void NgShell::insert_hole() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product() || doc->sketcher == nullptr || doc->sketcher->active()) {
        return;
    }
    NgViewer *viewer = doc->viewer;
    disconnect(hole_pick_);
    close_extrude();   // one command at a time
    close_form();
    // The classic way: the edges and the face picked first, then the command. The face's click is the place when it was the last pick.
    {
        const NgViewer::PickInfo info = viewer->last_pick();
        QString face_body, face_name;
        std::vector<std::pair<QString, QString>> edges;
        const std::vector<NgViewer::PickedName> picked = viewer->picked_names();
        for (const NgViewer::PickedName &name : picked) {
            if (name.kind == QLatin1String("face") && name.planar) {
                face_body = name.body;
                face_name = name.name;
            }
        }
        if (!face_name.isEmpty() && info.has_click && info.geometry.type == QLatin1String("plane")) {
            for (const NgViewer::PickedName &name : picked) {
                if (name.kind == QLatin1String("edge") && name.body == face_body && edges.size() < 2) {
                    edges.push_back({name.body, name.name});
                }
            }
            viewer->drop_picks();
            make_hole(*doc, face_body, face_name, {info.click[0], info.click[1], info.click[2]}, edges, true);
            return;
        }
    }
    viewer->set_chain_picking(true);   // the edges stay picked while the face is clicked
    viewer->set_mixed_picking(true);   // and a face may follow them in the same chain
    if (hole_escape_ == nullptr) {
        hole_escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { cancel_hole(); });
    }
    hole_escape_->setEnabled(true);
    hint_->setText(QCoreApplication::translate("cadcat", "Hole: pick up to two edges (Ctrl adds), then click a planar face"));
    hole_pick_ = connect(viewer, &NgViewer::element_picked, this, [this, doc, viewer](const QString &, const QString &kind, int, const QString &) {
        if (kind != QLatin1String("face")) {
            return;
        }
        const NgViewer::PickInfo info = viewer->last_pick();
        QString face_body, face_name;
        std::vector<std::pair<QString, QString>> edges;
        const std::vector<NgViewer::PickedName> picked = viewer->picked_names();
        for (const NgViewer::PickedName &name : picked) {
            if (name.kind == QLatin1String("face") && name.planar) {
                face_body = name.body;   // the last planar face picked is the one clicked
                face_name = name.name;
            }
        }
        if (face_name.isEmpty() || !info.has_click) {
            report_error(QCoreApplication::translate("cadcat", "Hole: click a planar face (face %1, click %2, picks %3)").arg(face_name, info.has_click ? QStringLiteral("yes") : QStringLiteral("no")).arg(static_cast<int>(picked.size())));
            return;
        }
        for (const NgViewer::PickedName &name : picked) {
            if (name.kind == QLatin1String("edge") && name.body == face_body && edges.size() < 2) {
                edges.push_back({name.body, name.name});
            }
        }
        disconnect(hole_pick_);
        hole_escape_->setEnabled(false);
        viewer->set_chain_picking(false);
        viewer->drop_picks();
        make_hole(*doc, face_body, face_name, {info.click[0], info.click[1], info.click[2]}, edges, true);
    });
}

// Ends a command checkpoint; with `restore` the document and its Undo history are as they were when it began.
void NgShell::end_checkpoint(Doc &doc, const QString &token, bool restore) {
    const auto send = [&doc, &token](const char *name) {
        try {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QLatin1String(name)}, {QStringLiteral("token"), token}}).toStdString());
        } catch (const KernelError &) {
        }
    };
    if (restore) {
        send("restore_command");
    }
    send("discard_command");
}

// The steps made since `depth` become one Undo step.
void NgShell::merge_steps(Doc &doc, int depth, const QString &label) {
    if (depth < 0 || undo_depth_of(doc) <= depth) {
        return;
    }
    try {
        doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")},
                                                       {QStringLiteral("depth"), depth}, {QStringLiteral("label"), label}}).toStdString());
    } catch (const KernelError &) {
    }
}

// The positioning sketch with its point held by the edges' distances, then a simple hole on the point (Ø10, 10 deep, the side that cuts).
bool NgShell::make_hole(Doc &doc, const QString &face_body, const QString &face_name, const std::array<double, 3> &click,
                        const std::vector<std::pair<QString, QString>> &edges, bool with_dialog) {
    const QString face = QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), face_body}, {QStringLiteral("face"), face_name}})
                                               .toJson(QJsonDocument::Compact));
    const auto feature_count = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().size();
    };
    const int depth = undo_depth_of(doc);
    QString token;
    try {
        token = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(R"({"cmd":"begin_command"})")))
                    .object().value(QStringLiteral("token")).toString();
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return false;
    }
    // What was made for a hole that failed goes back (the sketch, its point and dimensions, a feature that stands with an error).
    const auto rollback = [this, &doc, &token] {
        end_checkpoint(doc, token, true);
    };
    // The positioning sketch, then the hole that stands on its point.
    start_sketch(doc, face);
    if (!doc.sketcher->active()) {
        return false;
    }
    const QString point = doc.sketcher->place_point(click, edges);
    const QString sketch_uid = doc.sketcher->sketch_uid();
    doc.sketcher->end();   // the positioning sketch is not opened for the user (classic CAD keeps it behind the hole)
    if (point.isEmpty()) {
        rollback();
        refresh_document(doc, false);
        report_error(QCoreApplication::translate("cadcat", "Hole: the position could not be made"));
        return false;
    }
    const auto body_volume = [&doc, &face_body] {
        const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"properties"})")));
        const QJsonArray rows = answer.object().value(QStringLiteral("bodies")).toArray();
        for (const QJsonValue &row : rows) {
            if (row.toObject().value(QStringLiteral("uid")).toString() == face_body) {
                return row.toObject().value(QStringLiteral("volume")).toDouble();
            }
        }
        return 0.0;
    };
    try {
        const double before = body_volume();
        QString made;
        QString failure;
        for (const bool flip : {false, true}) {
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("hole")},
                                  {QStringLiteral("placement"), QJsonObject{{QStringLiteral("type"), QStringLiteral("sketch_points")},
                                                                           {QStringLiteral("sketch"), sketch_uid},
                                                                           {QStringLiteral("points"), QJsonArray{point}}}},
                                  {QStringLiteral("diameter"), 10.0},
                                  {QStringLiteral("extent"), QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("depth"), 10.0}}},
                                  {QStringLiteral("flip"), flip},
                                  {QStringLiteral("participants"), QJsonArray{face_body}}};
            const int count_before = feature_count();
            QJsonObject result;
            try {
                result = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                             command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toStdString()))).object();
            } catch (const KernelError &error) {
                result.insert(QStringLiteral("error"), QString::fromStdString(error.what()));
            }
            const QString error = result.value(QStringLiteral("error")).toString();
            if (error.isEmpty() && before - body_volume() > 1e-6) {
                made = result.value(QStringLiteral("uid")).toString();
                break;   // material came out: the side is right
            }
            failure = error;
            if (feature_count() > count_before) {
                doc.document->command(R"({"cmd":"undo"})");   // it stands with an error or cut nothing: the other way round
            }
        }
        if (made.isEmpty()) {
            rollback();
            refresh_document(doc, false);
            report_error(failure.isEmpty() ? QCoreApplication::translate("cadcat", "Hole: the hole does not reach the material") : QCoreApplication::translate("cadcat", "Hole: ") + failure);
            return false;
        }
        try {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                            {QStringLiteral("uid"), sketch_uid}, {QStringLiteral("visible"), false}}).toStdString());
        } catch (const KernelError &) {
        }
        doc.feature_body.insert(made, face_body);
        leave_geometrical_set(doc);
        refresh_document(doc, true);
        activate_workbench(&doc);
        if (with_dialog) {
            open_hole_panel(doc, made, token, depth);   // the panel holds the checkpoint: OK keeps the hole, Cancel takes it back
        } else {
            end_checkpoint(doc, token, false);
            save_part_state(doc);   // what the program writes beside the design belongs to the hole's Undo step
            merge_steps(doc, depth, QStringLiteral("Add Hole"));
            refresh_document(doc, false);
            hint_->setText(QCoreApplication::translate("cadcat", "Hole added"));
        }
    } catch (const KernelError &error) {
        rollback();
        refresh_document(doc, false);
        report_error(QString::fromStdString(error.what()));
        return false;
    }
    return true;
}

namespace {

constexpr const char *kThreadMetaName = "cadcat_hole_threads";

// The threads the holes were given from the database: {hole uid: {type, designation}} (a parameter's comment, as the sketch helpers are kept).
QJsonObject read_thread_meta(NgDocument &document, bool *known = nullptr) {
    QJsonObject whole;
    bool found = false;
    try {
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"parameters"})"))).array()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String(kThreadMetaName)) {
                found = true;
                whole = QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
    } catch (const KernelError &) {
    }
    if (known != nullptr) {
        *known = found;
    }
    return whole;
}

// Writes one hole's thread (an empty object takes it away). Returns the number of document commands it took.
int write_thread_meta(NgDocument &document, const QString &uid, const QJsonObject &meta) {
    bool known = false;
    QJsonObject whole = read_thread_meta(document, &known);
    if (whole.value(uid).toObject() == meta) {
        return 0;
    }
    if (meta.isEmpty()) {
        whole.remove(uid);
    } else {
        whole.insert(uid, meta);
    }
    try {
        document.command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                                                   {QStringLiteral("name"), QString::fromLatin1(kThreadMetaName)},
                                                   {QStringLiteral("value"), 0},
                                                   {QStringLiteral("comment"), QString::fromUtf8(QJsonDocument(whole).toJson(QJsonDocument::Compact))}})
                             .toJson(QJsonDocument::Compact).toStdString());
        return 1;
    } catch (const KernelError &) {
        return 0;
    }
}

} // namespace

// The faces a feature made (their names are F<uid>:...) are lit on the part, as its row of the tree is picked.
void NgShell::light_feature_faces(Doc &doc, const QString &uid) {
    if (doc.viewer == nullptr || uid.isEmpty()) {
        return;
    }
    doc.viewer->drop_picks();
    doc.viewer->select_body(QString());   // not the whole body: only the feature's own faces are lit
    if (!doc.viewer->hold_feature_faces(uid)) {
        const QString body = doc.feature_body.value(uid);   // a feature with no faces of its own (a sketch ...): the body, as before
        doc.viewer->select_body(body.isEmpty() ? uid + QStringLiteral(".b0") : body);
        return;
    }
    doc.constraint_lit = true;   // the next row picked lets the lit faces go
}

// What the Hole panel works on, while it is shown.
struct NgHoleSession {
    NgShell::Doc *doc = nullptr;
    QString uid;
    QString token;                  // the document's checkpoint: Cancel restores it
    int depth = 0;                  // the Undo steps before the command
    bool is_new = false;
    QString sketch;                 // the sketch that places the hole
    QJsonObject old_def;
    QHash<QString, double> parameters;
    NgHoleSettings start;           // what the panel was given: a value left as it was keeps its expression
    QJsonObject applied;            // the definition the document holds now
    QStringList position_ids;
    QVector<double> positions;      // as the sketch holds them now
    QVector<NgThreadType> types;
    bool foreign_thread = false;    // a thread from a file, kept as it is
    // Values changed once in this panel are written as numbers from then on, also when they are back where they were: the
    // document holds the changed number, and the old definition may only name the parameter it was written into.
    bool diameter_changed = false, depth_changed = false, tip_changed = false;
    QMetaObject::Connection spot;
};

namespace {

constexpr double kPi = 3.14159265358979323846;

bool same(double a, double b) {
    return std::abs(a - b) < 1e-9;
}

// The definition the panel's values describe, on top of the hole's own.
QJsonObject hole_def(const NgHoleSession &session, const NgHoleSettings &now) {
    const QJsonObject &old_def = session.old_def;
    const NgHoleSettings &start = session.start;
    const QJsonObject old_extent = old_def.value(QStringLiteral("extent")).toObject();
    QJsonObject def = old_def;
    if (session.diameter_changed) {
        def.insert(QStringLiteral("diameter"), now.diameter);
    }
    if (now.through) {
        def.insert(QStringLiteral("extent"), QJsonObject{{QStringLiteral("type"), QStringLiteral("through_all")}});
    } else if (start.through || session.depth_changed) {
        def.insert(QStringLiteral("extent"), QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("depth"), now.depth}});
    } else {
        def.insert(QStringLiteral("extent"), old_extent);
    }
    if (now.flat || now.through) {
        def.insert(QStringLiteral("flat"), true);
        def.remove(QStringLiteral("tip_angle"));
    } else {
        def.remove(QStringLiteral("flat"));
        if (session.tip_changed || !old_def.contains(QStringLiteral("tip_angle"))) {
            def.insert(QStringLiteral("tip_angle"), now.tip_angle * kPi / 180.0);
        }
    }
    def.remove(QStringLiteral("kind"));
    def.remove(QStringLiteral("taper"));
    const double head_angle = now.head_angle * kPi / 180.0;
    switch (now.type) {
    case NgHoleSettings::Simple:
        break;
    case NgHoleSettings::Tapered:
        def.insert(QStringLiteral("taper"), now.taper * kPi / 180.0);
        break;
    case NgHoleSettings::Counterbored:
        def.insert(QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), QStringLiteral("counterbore")},
                                                       {QStringLiteral("diameter"), now.head_diameter}, {QStringLiteral("depth"), now.head_depth}});
        break;
    case NgHoleSettings::Countersunk:
        def.insert(QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), QStringLiteral("countersink")},
                                                       {QStringLiteral("diameter"), now.head_diameter}, {QStringLiteral("angle"), head_angle}});
        break;
    case NgHoleSettings::Counterdrilled:
        def.insert(QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), QStringLiteral("counterdrill")},
                                                       {QStringLiteral("diameter"), now.head_diameter},
                                                       {QStringLiteral("depth"), now.head_depth}, {QStringLiteral("angle"), head_angle}});
        break;
    }
    if (!session.foreign_thread) {
        def.remove(QStringLiteral("thread"));
        // The thread is the kernel's, modelled or only marked: a drawing draws and names it (docs/DIRY.md).
        if (now.threaded && now.thread_type >= 0 && now.thread_size >= 0) {
            const NgThreadRow &row = session.types.at(now.thread_type).rows.at(now.thread_size);
            QJsonObject thread{{QStringLiteral("standard"), QStringLiteral("custom")},
                               {QStringLiteral("custom"), QJsonObject{{QStringLiteral("major"), row.major}, {QStringLiteral("pitch"), row.pitch},
                                                                      {QStringLiteral("designation"), row.designation}}},
                               {QStringLiteral("right_handed"), now.right_handed},
                               {QStringLiteral("modeled"), now.modeled}};
            if (now.thread_length > 0) {
                thread.insert(QStringLiteral("length"), now.thread_length);
            }
            def.insert(QStringLiteral("thread"), thread);
        }
    }
    if (now.reverse) {
        def.insert(QStringLiteral("flip"), true);
    } else {
        def.remove(QStringLiteral("flip"));
    }
    return def;
}

// What the database gave is kept beside the hole (the panel finds the size again from it).
QJsonObject hole_meta(const NgHoleSession &session, const NgHoleSettings &now) {
    if (!now.threaded || now.thread_type < 0 || now.thread_size < 0) {
        return {};
    }
    const NgThreadType &type = session.types.at(now.thread_type);
    return QJsonObject{{QStringLiteral("type"), type.name}, {QStringLiteral("designation"), type.rows.at(now.thread_size).designation}};
}

} // namespace

// The panel for a hole that stands. `token` is the checkpoint a new hole was made inside (empty: an existing hole is
// edited, the checkpoint is made here); `depth` the Undo steps before the command.
void NgShell::open_hole_panel(Doc &doc, const QString &uid, QString token, int depth) {
    const bool is_new = !token.isEmpty();
    const auto ask = [&doc](const QByteArray &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    auto session = std::make_shared<NgHoleSession>();
    session->doc = &doc;
    session->uid = uid;
    session->is_new = is_new;
    try {
        session->old_def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8()).object().value(QStringLiteral("def")).toObject();
        for (const QJsonValue &p : ask(R"({"query":"parameters"})").array()) {
            session->parameters.insert(p.toObject().value(QStringLiteral("name")).toString(), p.toObject().value(QStringLiteral("value")).toDouble());
        }
        if (session->old_def.value(QStringLiteral("type")).toString() != QLatin1String("hole")) {
            return;
        }
        if (!is_new) {
            close_extrude();
            depth = undo_depth_of(doc);
            token = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(R"({"cmd":"begin_command"})")))
                        .object().value(QStringLiteral("token")).toString();
        }
    } catch (const KernelError &error) {
        if (is_new) {
            end_checkpoint(doc, token, true);
        }
        report_error(QString::fromStdString(error.what()));
        return;
    }
    session->token = token;
    session->depth = depth;

    const QJsonObject &def = session->old_def;
    const auto number = [&session](const QJsonValue &value, double fallback) {
        if (value.isString()) {
            return session->parameters.value(value.toString(), fallback);
        }
        return value.isDouble() ? value.toDouble() : fallback;
    };
    NgHoleSettings &start = session->start;
    const QJsonObject kind = def.value(QStringLiteral("kind")).toObject();
    const QJsonObject extent = def.value(QStringLiteral("extent")).toObject();
    start.through = extent.value(QStringLiteral("type")).toString() == QLatin1String("through_all");
    start.diameter = number(def.value(QStringLiteral("diameter")), 10.0);
    start.depth = number(extent.value(QStringLiteral("depth")), 10.0);
    start.flat = def.value(QStringLiteral("flat")).toBool(false);
    start.tip_angle = number(def.value(QStringLiteral("tip_angle")), 118.0 * kPi / 180.0) * 180.0 / kPi;
    start.reverse = def.value(QStringLiteral("flip")).toBool(false);
    const QString kind_type = kind.value(QStringLiteral("type")).toString();
    if (kind_type == QLatin1String("counterbore")) {
        start.type = NgHoleSettings::Counterbored;
    } else if (kind_type == QLatin1String("countersink")) {
        start.type = NgHoleSettings::Countersunk;
    } else if (kind_type == QLatin1String("counterdrill")) {
        start.type = NgHoleSettings::Counterdrilled;
    } else if (def.contains(QStringLiteral("taper"))) {
        start.type = NgHoleSettings::Tapered;
    }
    start.taper = number(def.value(QStringLiteral("taper")), 5.0 * kPi / 180.0) * 180.0 / kPi;
    start.head_diameter = number(kind.value(QStringLiteral("diameter")), start.diameter * 1.8);
    start.head_depth = number(kind.value(QStringLiteral("depth")), start.diameter * 0.6);
    start.head_angle = number(kind.value(QStringLiteral("angle")), kPi / 2.0) * 180.0 / kPi;

    // The types are the CSV files of the thread directory, the sizes their rows (docs/DIRY.md).
    session->types = load_thread_types();
    const QJsonObject thread = def.value(QStringLiteral("thread")).toObject();
    session->foreign_thread = !thread.isEmpty() && thread.value(QStringLiteral("standard")).toString() != QLatin1String("custom");
    const QJsonObject meta = read_thread_meta(*doc.document).value(uid).toObject();
    const QJsonObject custom = thread.value(QStringLiteral("custom")).toObject();
    for (int t = 0; t < session->types.size() && start.thread_type < 0; ++t) {
        const NgThreadType &type = session->types.at(t);
        for (int r = 0; r < type.rows.size(); ++r) {
            const NgThreadRow &row = type.rows.at(r);
            const bool by_meta = !meta.isEmpty() && type.name == meta.value(QStringLiteral("type")).toString()
                                 && row.designation == meta.value(QStringLiteral("designation")).toString();
            const bool by_size = !custom.isEmpty() && same(row.major, number(custom.value(QStringLiteral("major")), 0.0))
                                 && same(row.pitch, number(custom.value(QStringLiteral("pitch")), 0.0));
            if (by_meta || by_size) {
                start.thread_type = t;
                start.thread_size = r;
                break;
            }
        }
    }
    start.threaded = start.thread_type >= 0;
    if (start.thread_type < 0) {
        for (int t = 0; t < session->types.size(); ++t) {
            if (session->types.at(t).name.startsWith(QLatin1String("ISO"), Qt::CaseInsensitive)) {
                start.thread_type = t;   // a new thread starts with the metric table
                break;
            }
        }
    }
    start.right_handed = thread.value(QStringLiteral("right_handed")).toBool(true);
    start.modeled = thread.value(QStringLiteral("modeled")).toBool(false);
    start.thread_length = number(thread.value(QStringLiteral("length")), 0.0);

    // The distances that place the hole (from the edges), edited here without opening the sketch.
    session->sketch = def.value(QStringLiteral("placement")).toObject().value(QStringLiteral("sketch")).toString();
    if (!session->sketch.isEmpty()) {
        try {
            const QJsonObject rows = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(session->sketch).toUtf8()).object();
            for (const QJsonValue &value : rows.value(QStringLiteral("dimensions")).toArray()) {
                const QJsonObject row = value.toObject();
                if (row.value(QStringLiteral("driven")).toBool(false) || !row.value(QStringLiteral("measured")).isDouble()) {
                    continue;
                }
                session->position_ids << row.value(QStringLiteral("id")).toString();
                session->positions << std::abs(row.value(QStringLiteral("measured")).toDouble());
            }
        } catch (const KernelError &) {
        }
    }
    start.positions = session->positions;

    if (hole_dock_ == nullptr) {
        hole_panel_ = new NgHolePanel(this);
        hole_dock_ = new QDockWidget(this);
        hole_dock_->setObjectName(QStringLiteral("hole_panel"));
        hole_dock_->setTitleBarWidget(new QWidget(hole_dock_));
        hole_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        hole_dock_->setWidget(hole_panel_);
        addDockWidget(Qt::RightDockWidgetArea, hole_dock_);
        connect(hole_panel_, &NgHolePanel::changed, this, [this] { hole_apply(); });
        connect(hole_panel_, &NgHolePanel::accepted, this, [this] { hole_accept(); });
        connect(hole_panel_, &NgHolePanel::rejected, this, [this] { close_hole(); });
        connect(hole_panel_, &NgHolePanel::position_sketch_wanted, this, [this] {
            if (hole_ == nullptr) {
                return;
            }
            Doc *doc = hole_->doc;
            const QString sketch = hole_->sketch;
            if (!sketch.isEmpty() && hole_accept()) {
                start_sketch(*doc, QString(), sketch);   // further points in it make further holes
            }
        });
    }
    hole_panel_->start(start, session->types,
                       session->foreign_thread ? thread.value(QStringLiteral("designation")).toString() : QString());
    // A threaded hole saved as a plain one (0.4 before the thread went to the kernel) is given its thread now.
    const bool unmarked = !is_new && start.threaded && thread.isEmpty();
    session->applied = unmarked ? session->old_def : hole_def(*session, hole_panel_->settings());
    session->spot = connect(doc.viewer, &NgViewer::spot_double_clicked, this, [this](int index) {
        if (hole_ == nullptr) {
            return;
        }
        const auto marks = placement_dimensions(*hole_->doc->document, hole_->sketch);
        if (index >= 0 && index < static_cast<int>(marks.size())) {
            hole_panel_->focus_position(static_cast<int>(hole_->position_ids.indexOf(marks.at(index).id)));
        }
    });
    hole_ = session;
    hole_dock_->show();
    if (unmarked) {
        hole_apply();
    }
    hole_marks();
    hint_->setText(QCoreApplication::translate("cadcat", "Hole"));
}

// The distances drawn in the part (a line from the hole to the edge with its value); a double click goes to its field.
void NgShell::hole_marks() {
    if (hole_ == nullptr) {
        return;
    }
    std::vector<NgViewer::MeasureMark> marks;
    std::vector<std::array<double, 3>> spots;
    for (const NgPlacementDimension &dim : placement_dimensions(*hole_->doc->document, hole_->sketch)) {
        NgViewer::MeasureMark mark;
        for (int i = 0; i < 3; ++i) {
            mark.a[i] = dim.a[i];
            mark.b[i] = dim.b[i];
        }
        mark.text = QString::number(dim.value, 'g', 6);
        marks.push_back(mark);
        spots.push_back({(dim.a[0] + dim.b[0]) / 2, (dim.a[1] + dim.b[1]) / 2, (dim.a[2] + dim.b[2]) / 2});
    }
    hole_->doc->viewer->set_measure_marks(std::move(marks));
    hole_->doc->viewer->set_edit_spots(std::move(spots));
}

// The panel's values go into the hole (the checkpoint keeps the way back).
void NgShell::hole_apply() {
    if (hole_ == nullptr || std::find(docs_.begin(), docs_.end(), hole_->doc) == docs_.end()) {
        return;
    }
    NgHoleSession &session = *hole_;
    Doc &doc = *session.doc;
    const NgHoleSettings now = hole_panel_->settings();
    QString problem;
    try {
        for (qsizetype i = 0; i < session.positions.size() && i < now.positions.size(); ++i) {
            if (!same(now.positions.at(i), session.positions.at(i))) {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.set_dimension")}, {QStringLiteral("sketch"), session.sketch},
                                                               {QStringLiteral("dimension"), session.position_ids.at(i)},
                                                               {QStringLiteral("value"), QString::number(now.positions.at(i), 'g', 12)}}).toStdString());
                session.positions[i] = now.positions.at(i);
            }
        }
        session.diameter_changed = session.diameter_changed || !same(now.diameter, session.start.diameter);
        session.depth_changed = session.depth_changed || !same(now.depth, session.start.depth);
        session.tip_changed = session.tip_changed || !same(now.tip_angle, session.start.tip_angle);
        const QJsonObject def = hole_def(session, now);
        // A hole that stands with an error is tried again: what stood in the way may be gone.
        if (def != session.applied || hole_panel_->has_note()) {
            session.applied = def;
            problem = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                          command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), session.uid},
                                                   {QStringLiteral("def"), def}}).toStdString()))).object().value(QStringLiteral("error")).toString();
        }
        if (problem.isEmpty() && !session.foreign_thread) {
            write_thread_meta(*doc.document, session.uid, hole_meta(session, now));
        }
    } catch (const KernelError &error) {
        problem = QString::fromStdString(error.what());
    }
    hole_panel_->show_note(problem.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "Hole: ") + problem);
    doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), false);
    hole_marks();
}

// OK: the hole stays as shown, the whole command one Undo step. False while something stands in the way.
bool NgShell::hole_accept() {
    if (hole_ == nullptr) {
        return true;
    }
    hole_apply();
    if (hole_panel_->has_note()) {
        return false;   // what stands in the way is written in the panel, which keeps what was typed
    }
    const std::shared_ptr<NgHoleSession> session = hole_;
    Doc &doc = *session->doc;
    end_hole_panel();
    end_checkpoint(doc, session->token, false);
    save_part_state(doc);   // what the program writes beside the design belongs to the hole's Undo step
    merge_steps(doc, session->depth, session->is_new ? QStringLiteral("Add Hole") : QStringLiteral("Edit Hole"));
    refresh_document(doc, false);
    activate_workbench(&doc);
    hint_->setText(session->is_new ? QCoreApplication::translate("cadcat", "Hole added") : QCoreApplication::translate("cadcat", "Hole edited"));
    return true;
}

NgShell::Doc *NgShell::hole_doc() const {
    return hole_ != nullptr ? hole_->doc : nullptr;
}

bool NgShell::hole_at(const QString &body, const QString &face, const std::array<double, 3> &point,
                      const std::vector<std::pair<QString, QString>> &edges) {
    Doc *doc = active_doc();
    return doc != nullptr && make_hole(*doc, body, face, point, edges, true);
}

void NgShell::hole_edit(const QString &uid) {
    if (Doc *doc = active_doc(); doc != nullptr) {
        open_hole_panel(*doc, uid);
    }
}

// The panel goes; what it did stays or goes is the caller's to say.
void NgShell::end_hole_panel() {
    disconnect(hole_->spot);
    Doc *doc = hole_->doc;
    hole_.reset();
    hole_dock_->hide();
    if (std::find(docs_.begin(), docs_.end(), doc) != docs_.end() && doc->viewer != nullptr) {
        doc->viewer->set_measure_marks({});
        doc->viewer->set_edit_spots({});
        doc->viewer->drop_picks();
    }
}

// Cancel, and another command taking over: nothing of the command stays.
void NgShell::close_hole() {
    close_dress();   // whatever closes the Hole panel closes the Fillet and Chamfer one
    if (hole_escape_ != nullptr && hole_escape_->isEnabled()) {
        cancel_hole();   // the command was still waiting for its face
    }
    if (hole_ == nullptr) {
        return;
    }
    const std::shared_ptr<NgHoleSession> session = hole_;
    Doc *doc = session->doc;
    end_hole_panel();
    if (std::find(docs_.begin(), docs_.end(), doc) == docs_.end()) {
        return;
    }
    end_checkpoint(*doc, session->token, true);
    refresh_document(*doc, false);
}

} // namespace cadcat
