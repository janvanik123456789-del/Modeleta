// SPDX-License-Identifier: MIT
//
// The classic Remove Face Definition: Faces to remove (picked in the view while the dialog stays open, or already picked when the command starts).
// The kernel's `delete_face` removes the faces and the neighbouring faces extend until they close the gap (a hole, a pocket or a rounding
// disappears). A click adds only the clicked face (the tangent ones are not taken along: removing a rounding together with the faces it runs
// into cannot be healed); nothing is recomputed while the faces are picked.
// Faces to keep, Show all faces to remove and More>> are left out.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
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
        QStringList faces;
        QString body;
        QJsonObject old_def;
        QString made;
        bool preview = false;
        bool dirty = true;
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
            state->faces << face.toString();
        }
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Remove Face Definition"));
    auto *layout = new QVBoxLayout(dialog);
    auto *faces_edit = new QLineEdit(dialog);
    faces_edit->setReadOnly(true);
    faces_edit->setPlaceholderText(QCoreApplication::translate("cadcat", "pick the faces in the view"));
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "Clear"), dialog);
    auto *faces_row = new QHBoxLayout;
    faces_row->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Faces to remove:"), dialog));
    faces_row->addWidget(faces_edit, 1);
    faces_row->addWidget(clear);
    layout->addLayout(faces_row);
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
    const auto apply = [this, doc, state, edit_uid, alive, take_back]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->faces.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the faces to remove in the view first");
        }
        take_back();
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("delete_face")}} : state->old_def;
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})")))
                .object().value(QStringLiteral("features")).toArray().size();
        };
        try {
            const int before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed removal leaves nothing behind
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
        faces_edit->setText(state->faces.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "%1 elements").arg(state->faces.size()));
    };
    // A face clicked in the view joins the list. Nothing is recomputed meanwhile: a preview that stood is taken back.
    const auto take_picks = [state, viewer, status, show_faces, take_back, doc] {
        bool changed = false;
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                status->setText(QCoreApplication::translate("cadcat", "Faces are removed from one body: that face belongs to another one"));
                continue;
            }
            if (state->faces.contains(name.name)) {
                continue;
            }
            if (!changed) {
                take_back();
            }
            state->body = name.body;
            state->faces << name.name;   // only the clicked face: a rounding is removed without the faces it runs into
            state->dirty = true;
            changed = true;
        }
        show_faces();
        if (changed) {
            status->setStyleSheet(QString());
            status->setText(QCoreApplication::translate("cadcat", "%1 face(s) picked picked. Preview shows the result.").arg(state->faces.size()));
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
    connect(preview, &QPushButton::clicked, dialog, [apply, status] {
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the body without those faces") : error);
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Faces removed") : QCoreApplication::translate("cadcat", "Remove Face edited"));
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

} // namespace cadcat
