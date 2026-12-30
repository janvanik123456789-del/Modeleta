// SPDX-License-Identifier: MIT
//
// Remove Face, the panel on the right (docs/PLAN-0.5.md): "Remove" - a click in a hole takes the whole hole (the kernel's
// `hole_faces`), a click on another face takes that face; "Heal into" - faces the gap closes into, which the growing never
// takes (left empty, the program shows its estimate). Red goes, blue stays. The kernel's `delete_face` removes the faces and
// the neighbouring ones extend until they close the gap. A click on a listed face takes it out again.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QButtonGroup>
#include <QRadioButton>
#include <QTimer>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace cadcat {

void NgShell::insert_remove_face() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        remove_face_dialog(*doc, QString());
    }
}

void NgShell::remove_face_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        QStringList seeds;      // the faces clicked into "Remove"
        QStringList out;        // faces of a grown hole taken out again by a click
        QStringList into;       // the faces named to close into
        QStringList remove;     // what goes: grown from the seeds
        QStringList estimate;   // what stays round it, as the program sees it
        QString body;
        QJsonObject old_def;
        QString made;
        bool grown = false;     // a whole hole was taken: removing it must add material
        bool preview = false;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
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
            state->remove << face.toString();
        }
    }
    const auto words = [](const char *source) { return QCoreApplication::translate("cadcat", source); };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("remove_face_panel"));
    dialog->setProperty("previews_in_document", true);
    auto *layout = new QVBoxLayout(dialog);
    auto *title = new QLabel(QStringLiteral("<b>%1</b>").arg(words("Remove Face")), dialog);
    layout->addWidget(title);
    // The field a click in the view goes into.
    auto *take_remove = new QRadioButton(words("Remove (red)"), dialog);
    take_remove->setObjectName(QStringLiteral("remove_faces"));
    take_remove->setChecked(true);
    auto *take_into = new QRadioButton(words("Heal into (blue)"), dialog);
    take_into->setObjectName(QStringLiteral("remove_into"));
    auto *remove_says = new QLabel(dialog);
    auto *into_says = new QLabel(dialog);
    layout->addWidget(take_remove);
    layout->addWidget(remove_says);
    layout->addWidget(take_into);
    layout->addWidget(into_says);
    auto *clear = new QPushButton(words("Clear"), dialog);
    layout->addWidget(clear);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    layout->addStretch();
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(words("OK"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(words("Cancel"), dialog);
    auto *preview = new QPushButton(words("Preview"), dialog);
    preview->setObjectName(QStringLiteral("remove_preview"));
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
    const auto show_faces = [state, viewer, remove_says, into_says, words] {
        const QStringList stays = state->into.isEmpty() ? state->estimate : state->into;
        remove_says->setText(state->remove.isEmpty() ? words("click a face in the view") : words("%1 face(s)").arg(state->remove.size()));
        into_says->setText(!state->into.isEmpty() ? words("%1 face(s)").arg(state->into.size())
                           : stays.isEmpty()     ? words("left to the program")
                                                 : words("estimated: %1 face(s)").arg(stays.size()));
        std::vector<NgViewer::Place> places;
        if (!state->preview) {
            for (const bool blue : {false, true}) {
                for (const QString &face : blue ? stays : state->remove) {
                    NgViewer::Place place;
                    place.kind = QStringLiteral("face");
                    place.body = state->body;
                    place.name = face;
                    place.blue = blue;
                    places.push_back(place);
                }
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
    // What goes and what stays, from the faces clicked.
    const auto grow = [doc, state] {
        state->remove.clear();
        state->estimate.clear();
        state->grown = false;
        QStringList round;
        for (const QString &seed : state->seeds) {
            const QJsonObject query{{QStringLiteral("query"), QStringLiteral("hole_faces")}, {QStringLiteral("body"), state->body},
                                    {QStringLiteral("face"), seed}, {QStringLiteral("stop"), QJsonArray::fromStringList(state->into)}};
            QStringList found{seed};
            try {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                               doc->document->query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString()))).object();
                found.clear();
                for (const QJsonValue &face : answer.value(QStringLiteral("faces")).toArray()) {
                    found << face.toString();
                }
                for (const QJsonValue &face : answer.value(QStringLiteral("into")).toArray()) {
                    round << face.toString();
                }
            } catch (const KernelError &) {   // a face the kernel cannot grow from stands alone
            }
            state->grown = state->grown || found.size() > 1;
            for (const QString &face : found) {
                if (!state->out.contains(face) && !state->remove.contains(face)) {
                    state->remove << face;
                }
            }
        }
        for (const QString &face : round) {
            if (!state->remove.contains(face) && !state->estimate.contains(face)) {
                state->estimate << face;
            }
        }
    };
    const auto apply = [this, doc, state, edit_uid, alive, take_back, show_faces, words]() -> QString {
        if (!alive()) {
            return words("The window is closed");
        }
        if (state->remove.isEmpty()) {
            return words("Pick the faces to remove in the view first");
        }
        take_back();
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("delete_face")}} : state->old_def;
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->remove));
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto ask = [doc](const QString &query) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(query.toStdString()))).object();
        };
        const auto features = [ask] { return ask(QStringLiteral(R"({"query":"timeline"})")).value(QStringLiteral("features")).toArray().size(); };
        const auto volume = [ask, state] {   // 0 when the body is gone
            try {
                return ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(state->body))
                    .value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble();
            } catch (const KernelError &) {
                return 0.0;
            }
        };
        try {
            const int before = features();
            const double volume_before = edit_uid.isEmpty() ? volume() : 0.0;
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                const QString said = result.value(QStringLiteral("error_notice")).toObject().value(QStringLiteral("message")).toString();
                error = said.isEmpty() ? error : said;
            } else if (volume() <= 0.0) {
                error = words("The result is wrong: the body would be gone. It was not kept.");
            } else if (edit_uid.isEmpty() && std::abs(volume() - volume_before) <= 1e-6 * std::abs(volume_before)) {
                error = words("Nothing would change: the body keeps its volume. Pick all the faces of what is to go.");
            } else if (edit_uid.isEmpty() && state->grown && volume() < volume_before) {
                error = words("The result is wrong: removing a hole must add material, this would take it away.");
            }
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed removal leaves nothing behind
                }
                refresh_document(*doc, false);
                show_faces();
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            refresh_document(*doc, false);
            show_faces();
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };

    // A face clicked in the view goes into the field that is on; a listed one goes out again.
    const auto take_picks = [state, viewer, take_into, say, take_back, grow, show_faces, words] {
        bool changed = false;
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                say(words("Faces are removed from one body: that face belongs to another one"), true);
                continue;
            }
            if (!changed) {
                take_back();
                say(QString(), false);
            }
            changed = true;
            state->body = name.body;
            const QString face = name.name;
            if (take_into->isChecked()) {
                if (!state->into.removeOne(face)) {
                    state->into << face;
                    state->seeds.removeAll(face);
                }
            } else if (state->remove.contains(face)) {
                if (!state->seeds.removeOne(face)) {
                    state->out << face;
                }
            } else {
                state->into.removeAll(face);
                if (!state->out.removeOne(face)) {
                    state->seeds << face;
                }
            }
        }
        if (changed) {
            grow();
        }
        viewer->drop_picks();
        show_faces();
    };
    show_faces();
    connect(viewer, &NgViewer::element_picked, dialog, [dialog, take_picks](const QString &, const QString &, int, const QString &) {
        QTimer::singleShot(0, dialog, take_picks);   // after the click's own handling
    });
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show_faces, take_back, say] {
        take_back();
        state->seeds.clear();
        state->out.clear();
        state->into.clear();
        state->remove.clear();
        state->estimate.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        say(QString(), false);
        viewer->drop_picks();
        show_faces();
    });
    connect(preview, &QPushButton::clicked, dialog, [apply, say, words] {
        const QString error = apply();
        say(error.isEmpty() ? words("Preview: the body without those faces") : error, !error.isEmpty());
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, edit_uid, alive, words] {
        if (!state->preview) {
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
            hint_->setText(edit_uid.isEmpty() ? words("Faces removed") : words("Remove Face edited"));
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

} // namespace cadcat
