// SPDX-License-Identifier: MIT
//
// The classic Thickness Definition: Default thickness (positive adds material to the picked faces, negative takes it away) and Default thickness faces
// (picked in the view while the dialog stays open, or already picked when the command starts). The kernel's `offset_face` moves the faces along
// their normals; the neighbouring faces extend or shorten with them. Other thickness faces and More>> are left out.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QFile>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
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

void NgShell::thickness_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        QStringList faces;
        QString body;
        QJsonObject old_def;
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    double distance = 5.0;
    if (!edit_uid.isEmpty()) {
        try {
            state->old_def = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                 QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid).toStdString())))
                                 .object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        state->body = state->old_def.value(QStringLiteral("body")).toString();
        for (const QJsonValue &face : state->old_def.value(QStringLiteral("faces")).toArray()) {
            state->faces << face.toString();
        }
        const QJsonValue value = state->old_def.value(QStringLiteral("distance"));
        distance = value.isString() ? 0.0 : value.toDouble(5.0);
        if (value.isString()) {   // a parameter's name: show its value
            const QJsonArray parameters = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"parameters"})"))).array();
            for (const QJsonValue &p : parameters) {
                if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                    distance = p.toObject().value(QStringLiteral("value")).toDouble(0.0);
                }
            }
        }
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Thickness Definition"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *distance_box = new QDoubleSpinBox(dialog);
    distance_box->setRange(-100000.0, 100000.0);
    distance_box->setDecimals(3);
    distance_box->setSuffix(QStringLiteral(" mm"));
    distance_box->setValue(distance);
    distance_box->setToolTip(QCoreApplication::translate("cadcat", "Positive adds material to the faces, negative takes it away"));
    form->addRow(QCoreApplication::translate("cadcat", "Default thickness:"), distance_box);
    auto *faces_edit = new QLineEdit(dialog);
    faces_edit->setReadOnly(true);
    faces_edit->setPlaceholderText(QCoreApplication::translate("cadcat", "pick the faces in the view"));
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "Clear"), dialog);
    auto *faces_row = new QHBoxLayout;
    faces_row->addWidget(faces_edit, 1);
    faces_row->addWidget(clear);
    form->addRow(QCoreApplication::translate("cadcat", "Default thickness faces:"), faces_row);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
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
    const auto apply = [this, doc, state, distance_box, edit_uid, alive, take_back]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->faces.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the faces in the view first");
        }
        if (distance_box->value() == 0.0) {
            return QCoreApplication::translate("cadcat", "The thickness must not be zero");
        }
        take_back();
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("offset_face")}} : state->old_def;
        const QJsonValue original = def.value(QStringLiteral("distance"));
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
        if (!(original.isString() && state->dirty == false)) {
            def.insert(QStringLiteral("distance"), distance_box->value());
        }
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        try {
            const int before = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})")))
                                   .object().value(QStringLiteral("features")).toArray().size();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                const int now = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})")))
                                    .object().value(QStringLiteral("features")).toArray().size();
                if (now > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed thickness leaves nothing behind
                }
                refresh_document(*doc, false);
                const QString words = result.value(QStringLiteral("error_notice")).toObject().value(QStringLiteral("message")).toString();
                return words.isEmpty() ? error : words;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };

    const auto show_faces = [state, faces_edit] {
        faces_edit->setText(state->faces.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "%1 face(s)").arg(state->faces.size()));
    };
    // A face clicked in the view joins the list together with the faces that continue it tangentially (a chain that is not tangent has to be
    // clicked face by face). Nothing is recomputed while the faces are picked: a preview that stood is taken back, Preview or OK make the shape.
    const auto take_picks = [state, viewer, status, show_faces, take_back, doc] {
        bool changed = false;
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                status->setText(QCoreApplication::translate("cadcat", "A thickness works on one body: that face belongs to another one"));
                continue;
            }
            if (state->faces.contains(name.name)) {
                continue;
            }
            if (!changed) {
                take_back();
            }
            state->body = name.body;
            QStringList chain{name.name};
            try {
                const QJsonObject found = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                              QStringLiteral(R"({"query":"tangent_chains","body":"%1","faces":true,"face":"%2"})").arg(name.body, name.name).toStdString())))
                                              .object();
                chain.clear();
                for (const QJsonValue &face : found.value(QStringLiteral("chain")).toArray()) {
                    chain << face.toString();
                }
                if (chain.isEmpty()) {
                    chain << name.name;
                }
            } catch (const KernelError &) {
            }
            for (const QString &face : chain) {
                if (!state->faces.contains(face)) {
                    state->faces << face;
                }
            }
            state->dirty = true;
            changed = true;
        }
        show_faces();
        if (changed) {
            status->setStyleSheet(QString());
            status->setText(QCoreApplication::translate("cadcat", "%1 face(s) picked (with the tangent ones). Preview shows the result.").arg(state->faces.size()));
        }
    };
    show_faces();
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show_faces, take_back] {
        take_back();
        state->faces.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        state->dirty = true;
        viewer->drop_picks();
        show_faces();
    });
    connect(distance_box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
    connect(preview, &QPushButton::clicked, dialog, [apply, status] {
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the thickness as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, edit_uid, alive] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                status->setStyleSheet(QStringLiteral("color: #b00020;"));
                status->setText(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty() && !state->made.isEmpty()) {
                doc->feature_body.insert(state->made, state->body);
            }
            refresh_document(*doc, false);
            activate_workbench(doc);
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Thickness added") : QCoreApplication::translate("cadcat", "Thickness edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, state, viewer, alive, take_back] {
        if (alive()) {
            viewer->set_chain_picking(false);
            viewer->drop_picks();
            if (!state->committed) {
                take_back();
            }
        }
    });

    if (edit_uid.isEmpty()) {
        take_picks();
    }
    viewer->set_chain_picking(true);
    dialog->show();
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
