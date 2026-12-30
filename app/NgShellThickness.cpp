// SPDX-License-Identifier: MIT
//
// Thickness and Move Face, the panels on the right (docs/PLAN-0.5.md). Thickness offsets the picked faces along their normals
// (positive adds material; a face joins with those that continue it tangentially), so it moves a wall or changes a diameter.
// Move Face moves faces by a distance along a direction; a click in a hole takes the whole hole (the kernel's `hole_faces`).
// In both the neighbouring faces extend or shorten, a click on a listed face takes it out again, and a result whose volume
// cannot be right is taken back (NgVolumeCheck.hpp). The kernel's features are `offset_face` and `move_face`.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"
#include "NgVolumeCheck.hpp"

#include <QCoreApplication>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace cadcat {

void NgShell::insert_thickness() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        thickness_dialog(*doc, QString());
    }
}

void NgShell::insert_move_face() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        move_face_dialog(*doc, QString());
    }
}

void NgShell::thickness_dialog(Doc &doc, const QString &edit_uid) { face_change_dialog(doc, edit_uid, false); }

void NgShell::move_face_dialog(Doc &doc, const QString &edit_uid) { face_change_dialog(doc, edit_uid, true); }

void NgShell::face_change_dialog(Doc &doc_ref, const QString &edit_uid, bool moving) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        QStringList faces;
        QString body;
        QJsonObject old_def;
        QString made;
        bool preview = false;
        bool dirty = true;
        bool set = false;   // the distance or the direction was changed here
        bool committed = false;
        std::array<double, 3> unit{};   // the direction of an edited move that is neither the face's normal nor an axis
    };
    const auto state = std::make_shared<State>();
    const auto words = [](const char *source) { return QCoreApplication::translate("cadcat", source); };
    const auto ask = [doc](const QString &query) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(query.toStdString()))).object();
    };
    // Area and normal of the chosen faces, and the normal of the first one (zero when it is not flat).
    const auto face_sizes = [state, ask](std::array<double, 3> &normal) {
        std::vector<FaceSize> sizes;
        const QJsonArray listed = ask(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":1000000})").arg(state->body))
                                      .value(QStringLiteral("faces")).toArray();
        for (const QString &name : state->faces) {
            for (const QJsonValue &value : listed) {
                const QJsonObject face = value.toObject();
                if (!face.value(QStringLiteral("names")).toArray().contains(name)) {
                    continue;
                }
                FaceSize size;
                size.area = face.value(QStringLiteral("area")).toDouble();
                size.plane = face.value(QStringLiteral("surface")).toString() == QLatin1String("plane");
                const QJsonArray n = face.value(QStringLiteral("normal")).toArray();
                for (int i = 0; i < 3; ++i) {
                    size.normal[i] = n.at(i).toDouble();
                }
                if (name == state->faces.first()) {
                    normal = size.plane ? size.normal : std::array<double, 3>{};
                }
                sizes.push_back(size);
                break;
            }
        }
        return sizes;
    };
    // The feature is switched off for a moment, so that the faces are those before it; the caller takes that back.
    const auto switch_off = [doc, edit_uid] {
        const QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("suppress_feature")}, {QStringLiteral("uid"), edit_uid},
                                  {QStringLiteral("suppressed"), true}};
        const QByteArray result = QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()));
        return QJsonDocument::fromJson(result).object().value(QStringLiteral("error")).toString().isEmpty();
    };
    // A value of the stored feature: a number, or the name of the parameter that holds it.
    const auto number = [ask, doc](const QJsonValue &value, double otherwise) {
        if (!value.isString()) {
            return value.toDouble(otherwise);
        }
        const QJsonArray parameters = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &p : parameters) {
            if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                return p.toObject().value(QStringLiteral("value")).toDouble(0.0);
            }
        }
        return 0.0;
    };
    double distance = 5.0;
    int direction = 0;   // the normal of the first face, X, Y, Z, as the feature has it
    if (!edit_uid.isEmpty()) {
        try {
            state->old_def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        state->body = state->old_def.value(QStringLiteral("body")).toString();
        for (const QJsonValue &face : state->old_def.value(QStringLiteral("faces")).toArray()) {
            state->faces << face.toString();
        }
        if (moving) {
            direction = 4;
            const QJsonObject transform = state->old_def.value(QStringLiteral("transform")).toObject();
            const std::array<double, 3> by{number(transform.value(QStringLiteral("x")), 0.0), number(transform.value(QStringLiteral("y")), 0.0),
                                           number(transform.value(QStringLiteral("z")), 0.0)};
            distance = 0.0;
            const double length = std::hypot(by[0], by[1], by[2]);
            if (transform.value(QStringLiteral("type")).toString() == QLatin1String("translate_xyz") && length > 0.0) {
                std::array<double, 3> normal{};
                try {
                    if (switch_off()) {
                        face_sizes(normal);
                        doc->document->command(R"({"cmd":"undo"})");
                    }
                } catch (const KernelError &) {
                }
                const double along = by[0] * normal[0] + by[1] * normal[1] + by[2] * normal[2];
                const double off = std::hypot(by[0] - along * normal[0], by[1] - along * normal[1], by[2] - along * normal[2]);
                const int axes = (by[0] != 0.0) + (by[1] != 0.0) + (by[2] != 0.0);
                if (normal != std::array<double, 3>{} && off <= 1e-6 * length) {
                    direction = 0;
                    distance = along;
                } else if (axes == 1) {
                    direction = by[0] != 0.0 ? 1 : by[1] != 0.0 ? 2 : 3;
                    distance = by[direction - 1];
                } else {
                    distance = length;
                    state->unit = {by[0] / length, by[1] / length, by[2] / length};
                }
            }
        } else {
            distance = number(state->old_def.value(QStringLiteral("distance")), 5.0);
        }
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(moving ? QStringLiteral("move_face_panel") : QStringLiteral("thickness_panel"));
    dialog->setProperty("previews_in_document", true);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(words(moving ? "Move Face" : "Thickness")), dialog));
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    layout->addLayout(form);
    auto *faces_says = new QLabel(dialog);
    auto *clear = new QPushButton(words("Clear"), dialog);
    auto *faces_row = new QHBoxLayout;
    faces_row->addWidget(faces_says, 1);
    faces_row->addWidget(clear);
    form->addRow(words("Faces:"), faces_row);
    QComboBox *way = nullptr;
    if (moving) {
        way = new QComboBox(dialog);
        way->setObjectName(QStringLiteral("face_direction"));
        way->addItems({words("Normal of the first face"), words("X axis"), words("Y axis"), words("Z axis")});
        if (direction == 4) {
            way->addItem(words("As set"));
        }
        way->setCurrentIndex(direction);
        form->addRow(words("Direction:"), way);
    }
    auto *distance_box = new QDoubleSpinBox(dialog);
    distance_box->setObjectName(QStringLiteral("face_distance"));
    distance_box->setRange(-100000.0, 100000.0);
    distance_box->setDecimals(3);
    distance_box->setSuffix(QStringLiteral(" mm"));
    distance_box->setValue(distance);
    distance_box->setToolTip(words(moving ? "A negative distance moves the other way" : "Positive adds material to the faces, negative takes it away"));
    form->addRow(words(moving ? "Distance:" : "Thickness:"), distance_box);
    auto *status = new QLabel(dialog);
    status->setObjectName(QStringLiteral("face_status"));
    status->setWordWrap(true);
    layout->addWidget(status);
    layout->addStretch();
    auto *buttons = new QHBoxLayout;
    auto *preview = new QPushButton(words("Preview"), dialog);
    preview->setObjectName(QStringLiteral("face_preview"));
    auto *ok = new QPushButton(words("OK"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(words("Cancel"), dialog);
    cancel->setObjectName(QStringLiteral("face_cancel"));
    buttons->addWidget(preview);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto say = [status](const QString &text, bool fault) {
        status->setStyleSheet(fault ? QStringLiteral("color: #b00020;") : QString());
        status->setText(text);
    };
    const auto show_faces = [state, viewer, faces_says, words] {
        faces_says->setText(state->faces.isEmpty() ? words("click a face in the view") : words("%1 face(s)").arg(state->faces.size()));
        std::vector<NgViewer::Place> places;
        if (!state->preview) {
            for (const QString &face : state->faces) {
                NgViewer::Place place;
                place.kind = QStringLiteral("face");
                place.body = state->body;
                place.name = face;
                places.push_back(place);
            }
        }
        viewer->set_places(places);
    };
    const auto take_back = [this, doc, state, alive] {
        if (!state->preview || !alive()) {
            return;
        }
        try {
            doc->document->command(R"({"cmd":"undo"})");
        } catch (const KernelError &) {
        }
        state->preview = false;
        state->made.clear();
        refresh_document(*doc, false);
    };
    const auto apply = [this, doc, state, distance_box, way, moving, edit_uid, alive, take_back, show_faces, ask, words, face_sizes,
                        switch_off]() -> QString {
        if (!alive()) {
            return words("The window is closed");
        }
        if (state->faces.isEmpty()) {
            return words("Pick the faces in the view first");
        }
        // "As set" without a direction is a move the panel cannot read (not a translation): it is left as it is.
        const bool as_set = moving && way->currentIndex() == 4 && state->unit == std::array<double, 3>{};
        const double by = distance_box->value();
        if (!as_set && by == 0.0) {
            return words(moving ? "The distance must not be zero" : "The thickness must not be zero");
        }
        take_back();
        const auto features = [ask] { return ask(QStringLiteral(R"({"query":"timeline"})")).value(QStringLiteral("features")).toArray().size(); };
        const auto volume = [ask, state] {
            return ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(state->body))
                .value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble();
        };
        const auto send = [doc](const QJsonObject &command) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
                                               QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        try {
            // The body and its faces before the change: when the feature is edited, with the feature off for a moment.
            if (!edit_uid.isEmpty() && !switch_off()) {
                return words("The feature cannot be edited: it cannot be switched off");
            }
            const double volume_before = volume();
            std::array<double, 3> normal{};
            const std::vector<FaceSize> sizes = face_sizes(normal);
            if (!edit_uid.isEmpty()) {
                doc->document->command(R"({"cmd":"undo"})");
            }

            QJsonObject def = state->old_def.isEmpty()
                                  ? QJsonObject{{QStringLiteral("type"), moving ? QStringLiteral("move_face") : QStringLiteral("offset_face")}}
                                  : state->old_def;
            def.insert(QStringLiteral("body"), state->body);
            def.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
            std::array<double, 3> move{};
            if (moving && !as_set) {
                const int index = way->currentIndex();
                if (index == 0) {
                    if (normal == std::array<double, 3>{}) {
                        return words("The first face is not flat: pick one of the axes as the direction");
                    }
                    move = {normal[0] * by, normal[1] * by, normal[2] * by};
                } else if (index == 4) {
                    move = {state->unit[0] * by, state->unit[1] * by, state->unit[2] * by};
                } else {
                    move[index - 1] = by;
                }
                if (state->old_def.isEmpty() || state->set) {
                    def.remove(QStringLiteral("to_object"));
                    def.insert(QStringLiteral("transform"), QJsonObject{{QStringLiteral("type"), QStringLiteral("translate_xyz")},
                                                                        {QStringLiteral("x"), move[0]}, {QStringLiteral("y"), move[1]}, {QStringLiteral("z"), move[2]}});
                }
            } else if (!moving && (state->old_def.isEmpty() || state->set)) {
                def.insert(QStringLiteral("distance"), by);
            }
            const QJsonObject command = edit_uid.isEmpty()
                                            ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                            : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
            const int before = features();
            const QJsonObject result = send(command);
            QString error = result.value(QStringLiteral("error")).toString();
            const bool failed = !error.isEmpty();
            if (failed) {
                const QString said = result.value(QStringLiteral("error_notice")).toObject().value(QStringLiteral("message")).toString();
                error = said.isEmpty() ? error : said;
            } else if (!as_set && (state->old_def.isEmpty() || state->set)) {
                // The kernel may report success and leave no body at all: then there is no volume to read.
                double after = 0.0;
                try {
                    after = volume();
                } catch (const KernelError &) {
                }
                const VolumeFault fault = after <= 0.0 ? VolumeFault::Implausible
                                          : moving     ? move_volume_fault(volume_before, after, sizes, move)
                                                       : offset_volume_fault(volume_before, after, sizes, by);
                if (fault == VolumeFault::NoChange) {
                    error = words("Nothing would change: the body keeps its volume.");
                } else if (fault != VolumeFault::None) {
                    error = words("The result is wrong: the volume does not fit the change of the faces. It was not kept.");
                }
            }
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed change leaves nothing behind
                }
                refresh_document(*doc, false);
                show_faces();
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            refresh_document(*doc, false);
            show_faces();
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };

    // A face clicked in the view joins the list - with the faces that continue it (Thickness) or with its whole hole (Move Face);
    // a listed one goes out. Nothing is recomputed while picking: a preview that stood is taken back, Preview or OK make the shape.
    const auto take_picks = [state, viewer, say, show_faces, take_back, ask, moving, words] {
        bool changed = false;
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                say(words("Faces of one body only: that face belongs to another one"), true);
                continue;
            }
            if (!changed) {
                take_back();
                say(QString(), false);
            }
            changed = true;
            state->body = name.body;
            state->dirty = true;
            if (state->faces.removeOne(name.name)) {
                continue;
            }
            QStringList found;
            try {
                const QString query = moving ? QStringLiteral(R"({"query":"hole_faces","body":"%1","face":"%2"})")
                                             : QStringLiteral(R"({"query":"tangent_chains","body":"%1","faces":true,"face":"%2"})");
                const QJsonObject answer = ask(query.arg(name.body, name.name));
                for (const QJsonValue &face : answer.value(moving ? QStringLiteral("faces") : QStringLiteral("chain")).toArray()) {
                    found << face.toString();
                }
            } catch (const KernelError &) {
            }
            if (found.isEmpty()) {
                found << name.name;
            }
            for (const QString &face : found) {
                if (!state->faces.contains(face)) {
                    state->faces << face;
                }
            }
        }
        viewer->drop_picks();
        show_faces();
    };
    show_faces();
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show_faces, take_back, say] {
        take_back();
        state->faces.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        state->dirty = true;
        say(QString(), false);
        viewer->drop_picks();
        show_faces();
    });
    const auto changed_here = [state] {
        state->dirty = true;
        state->set = true;
    };
    connect(distance_box, &QDoubleSpinBox::valueChanged, dialog, changed_here);
    if (way != nullptr) {
        connect(way, &QComboBox::currentIndexChanged, dialog, changed_here);
    }
    connect(preview, &QPushButton::clicked, dialog, [apply, say, words] {
        const QString error = apply();
        say(error.isEmpty() ? words("Preview: the body as it would be") : error, !error.isEmpty());
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, moving, edit_uid, alive, words] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error, true);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty() && !state->made.isEmpty()) {
                doc->feature_body.insert(state->made, state->body);
            }
            // what the program writes beside the design belongs to the command's Undo step
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });
            refresh_document(*doc, false);
            activate_workbench(doc);
            hint_->setText(words(moving ? (edit_uid.isEmpty() ? "Faces moved" : "Move Face edited") : (edit_uid.isEmpty() ? "Thickness added" : "Thickness edited")));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [dialog, state, viewer, alive, take_back] {
        if (alive()) {
            // A closed panel hears no more clicks: a pick would take its committed step back as if it were the preview.
            QObject::disconnect(viewer, nullptr, dialog, nullptr);
            viewer->set_chain_picking(false);
            viewer->set_places({});
            viewer->drop_picks();
            if (!state->committed) {
                take_back();
            }
        }
    });

    dock_form(dialog);
    if (edit_uid.isEmpty()) {
        take_picks();
    }
    viewer->set_chain_picking(true);
}

// Diagnostics (CADCAT_DEBUG_THICKNESS=<log>, CADCAT_DEBUG_THICKNESS_SPEC {"faces":[index...],"distance":d}): lists the faces, adds the
// thickness straight to the kernel with +d and -d, reports volumes, undo and redo.
void NgShell::debug_thickness() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_THICKNESS"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_THICKNESS_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto state_of = [&](const QString &when) {
        QStringList rows;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
            const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
            rows << QStringLiteral("%1 faces %2 area %3 volume %4").arg(uid)
                        .arg(ask(QStringLiteral(R"({"query":"faces","body":"%1","limit":100000})").arg(uid)).object().value(QStringLiteral("faces")).toArray().size())
                        .arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 2).arg(found.value(QStringLiteral("volume")).toDouble(), 0, 'f', 2);
        }
        say(QStringLiteral("%1: %2").arg(when, rows.join(QStringLiteral(" ; "))));
    };
    state_of(QStringLiteral("start"));
    const QJsonArray bodies = ask(QStringLiteral(R"({"query":"bodies"})")).array();
    const QString body = bodies.at(spec.value(QStringLiteral("body")).toInt(0)).toObject().value(QStringLiteral("uid")).toString();
    const QJsonArray faces = ask(QStringLiteral(R"({"query":"faces","body":"%1","limit":100000})").arg(body)).object().value(QStringLiteral("faces")).toArray();
    for (int i = 0; i < faces.size(); ++i) {
        say(QStringLiteral("face %1: %2").arg(i).arg(QString::fromUtf8(QJsonDocument(faces.at(i).toObject()).toJson(QJsonDocument::Compact))));
    }
    QStringList names;
    for (const QJsonValue &i : spec.value(QStringLiteral("faces")).toArray()) {
        names << faces.at(i.toInt()).toObject().value(QStringLiteral("names")).toArray().at(0).toString();
    }
    say(QStringLiteral("props: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(body)).object()).toJson(QJsonDocument::Compact)).left(700)));
    if (spec.contains(QStringLiteral("origin"))) {
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("replace_face")}, {QStringLiteral("body"), body},
                              {QStringLiteral("faces"), QJsonArray::fromStringList(names)},
                              {QStringLiteral("target"), QJsonObject{{QStringLiteral("origin"), spec.value(QStringLiteral("origin"))}, {QStringLiteral("normal"), spec.value(QStringLiteral("normal"))}}},
                              {QStringLiteral("tangent_chain"), true}};
        const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toJson(QJsonDocument::Compact).toStdString()))).object();
        say(QStringLiteral("replace: %1").arg(result.value(QStringLiteral("error")).toString().isEmpty() ? QStringLiteral("ok") : result.value(QStringLiteral("error")).toString()));
        state_of(QStringLiteral("replaced"));
        doc->document->command(R"({"cmd":"undo"})");
    }
    if (spec.value(QStringLiteral("delete")).toBool()) {
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("delete_face")}, {QStringLiteral("body"), body},
                              {QStringLiteral("faces"), QJsonArray::fromStringList(names)}};
        const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toJson(QJsonDocument::Compact).toStdString()))).object();
        say(QStringLiteral("delete: %1").arg(result.value(QStringLiteral("error")).toString().isEmpty() ? QStringLiteral("ok") : result.value(QStringLiteral("error")).toString()));
        state_of(QStringLiteral("deleted"));
        doc->document->command(R"({"cmd":"undo"})");
        state_of(QStringLiteral("undone"));
        log.close();
        QCoreApplication::exit(0);
        return;
    }
    for (const double sign : {1.0, -1.0}) {
        const double distance = sign * spec.value(QStringLiteral("distance")).toDouble();
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("offset_face")}, {QStringLiteral("body"), body},
                              {QStringLiteral("faces"), QJsonArray::fromStringList(names)}, {QStringLiteral("distance"), distance}};
        const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toJson(QJsonDocument::Compact).toStdString()))).object();
        say(QStringLiteral("distance %1: %2").arg(distance).arg(result.value(QStringLiteral("error")).toString().isEmpty() ? QStringLiteral("ok") : result.value(QStringLiteral("error")).toString()));
        state_of(QStringLiteral("made"));
        doc->document->command(R"({"cmd":"undo"})");
    }
    state_of(QStringLiteral("undone"));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
