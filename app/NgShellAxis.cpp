// SPDX-License-Identifier: MIT
//
// The classic Axis Definition (Wireframe): the axis of a cylindrical, conical or toroidal face - "Revolution axis", the only type, so its
// list is greyed. A click on the wall of a hole or on a cylinder or cone puts the axis along it; the axis is a construction element of
// the Geometrical Set, and the Coincidence of two components' cylinders or holes takes it as the axis they are concentric about.
// The kernel's feature is `construction_axis` with the definition `circular_face`.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"
#include <QStandardItemModel>

#include <QComboBox>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QDialog>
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
#include <functional>
#include <memory>

namespace cadcat {

void NgShell::insert_axis() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        axis_dialog(*doc, QString());
    }
}

void NgShell::axis_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    close_extrude();
    close_form();
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    struct State {
        QString body, face;   // the round face the axis follows
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Axis Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QPushButton, QComboBox { font-size: 8pt; }"
                                         "QLineEdit { min-height: 17px; max-height: 17px; }"
                                         "QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(240);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    auto *element = new QLineEdit(dialog);
    element->setReadOnly(true);
    element->setProperty("active", true);
    element->setPlaceholderText(QCoreApplication::translate("cadcat", "click a hole, a cylinder or a cone"));
    form->addRow(QCoreApplication::translate("cadcat", "Element:"), element);
    auto *type = new QComboBox(dialog);
    type->addItem(QCoreApplication::translate("cadcat", "Revolution axis"));
    type->setEnabled(false);   // the only type: the axis of a face of revolution
    form->addRow(QCoreApplication::translate("cadcat", "Axis type:"), type);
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
    const auto take_back = [this, doc, state, alive, edit_uid] {
        if (!state->preview || !alive()) {
            return;
        }
        try {
            doc->document->command(R"({"cmd":"undo"})");
        } catch (const KernelError &) {
        }
        state->preview = false;
        if (edit_uid.isEmpty()) {
            state->made.clear();
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    // The axis as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->face.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the wall of a hole, a cylinder or a cone");
        }
        take_back();
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_axis")},
                              {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("circular_face")},
                                                                         {QStringLiteral("face"), QJsonObject{{QStringLiteral("body"), state->body}, {QStringLiteral("face"), state->face}}}}}};
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const int before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed axis leaves nothing behind
                }
                rebuild_tree(*doc);
                refresh_document(*doc, false);
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            rebuild_tree(*doc);
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto say = [status](const QString &error, const QString &fine) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? fine : error);
    };
    // A face clicked: it must be a face of revolution; the axis is drawn at once.
    const auto take_face = [state, element, query, apply, say, take_back](const QString &body, const QString &name) {
        if (body.isEmpty() || name.isEmpty()) {
            return;
        }
        QString surface;
        try {
            for (const QJsonValue &face : query(QStringLiteral(R"({"query":"faces","body":"%1","limit":100000})").arg(body)).object().value(QStringLiteral("faces")).toArray()) {
                for (const QJsonValue &known : face.toObject().value(QStringLiteral("names")).toArray()) {
                    if (known.toString() == name) {
                        surface = face.toObject().value(QStringLiteral("surface")).toString();
                    }
                }
            }
        } catch (const KernelError &) {
        }
        if (surface != QLatin1String("cylinder") && surface != QLatin1String("cone") && surface != QLatin1String("torus")) {
            say(QCoreApplication::translate("cadcat", "That face is %1: click the wall of a hole, a cylinder or a cone").arg(surface.isEmpty() ? QCoreApplication::translate("cadcat", "not round") : QStringLiteral("a ") + surface), QString());
            return;
        }
        take_back();
        state->body = body;
        state->face = name;
        state->dirty = true;
        element->setText(QStringLiteral("%1\\%2").arg(surface, name));
        say(apply(), QCoreApplication::translate("cadcat", "The axis as it would be"));
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_face](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("face")) {
            take_face(names.back().body, names.back().name);
        }
    });
    connect(preview, &QPushButton::clicked, dialog, [apply, say] { say(apply(), QCoreApplication::translate("cadcat", "Preview: the axis as it would be")); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error, QString());
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
                // Classic CAD numbers the axes of faces Axis.1, Axis.2 ... (the kernel's own name for an axis is Line.n).
                try {
                    int number = 1;
                    for (const QJsonValue &feature : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})")))
                                                         .object().value(QStringLiteral("features")).toArray()) {
                        number += feature.toObject().value(QStringLiteral("name")).toString().startsWith(QLatin1String("Axis.")) ? 1 : 0;
                    }
                    const QString name = QStringLiteral("Axis.%1").arg(number);
                    const QString uid = state->made;
                    into_last_step(*doc, [doc, uid, name] {
                        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("rename_feature")}, {QStringLiteral("uid"), uid},
                                                                         {QStringLiteral("name"), name}}).toJson(QJsonDocument::Compact).toStdString());
                    });
                } catch (const KernelError &) {
                }
            }
            hoist_construction(*doc, edit_uid);
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Axis added") : QCoreApplication::translate("cadcat", "Axis edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject face = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject()
                                         .value(QStringLiteral("definition")).toObject().value(QStringLiteral("face")).toObject();
            state->made = edit_uid;
            state->body = face.value(QStringLiteral("body")).toString();
            state->face = face.value(QStringLiteral("face")).toString();
            element->setText(state->face);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            if (state->face.isEmpty() && pick.kind == QLatin1String("face")) {
                take_face(pick.body, pick.name);
            }
        }
    }
    dock_form(dialog);   // not modal: the face is picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Axis: click the wall of a hole, a cylinder or a cone"));
}

// Diagnostics (CADCAT_DEBUG_AXIS=<log>, _SPEC {"body":"F1.b0","face":"F1:import(6)"}): the window driven with a replayed click, OK, the tree, Undo, Redo.
void NgShell::debug_axis() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_AXIS"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_AXIS_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto features = [&] {
        QStringList rows;
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray()) {
            rows << value.toObject().value(QStringLiteral("uid")).toString() + QLatin1Char(' ') + value.toObject().value(QStringLiteral("type")).toString() + QLatin1Char(' ') + value.toObject().value(QStringLiteral("name")).toString();
        }
        return rows.join(QStringLiteral(" ; "));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Axis Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    say(QStringLiteral("start: %1").arg(features()));
    axis_dialog(*doc, QString());
    NgViewer::PickedName pick;
    pick.body = spec.value(QStringLiteral("body")).toString();
    pick.kind = QStringLiteral("face");
    pick.name = spec.value(QStringLiteral("face")).toString();
    doc->viewer->replay(pick);
    QCoreApplication::processEvents();
    if (QDialog *dialog = window()) {
        for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
            say(QStringLiteral("element: %1").arg(edit->text()));
        }
        for (QLabel *label : dialog->findChildren<QLabel *>()) {
            if (!label->text().isEmpty() && label->text() != QLatin1String("Element:") && label->text() != QLatin1String("Axis type:")) {
                say(QStringLiteral("status: %1").arg(label->text()));
            }
        }
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (shown_as(button->text(), QStringLiteral("OK"))) {
                button->click();
                break;
            }
        }
        QCoreApplication::processEvents();
    }
    say(QStringLiteral("made: %1").arg(features()));
    try {
        const QString last = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
        say(QStringLiteral("datum: %1").arg(QString::fromStdString(doc->document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(last).toStdString()))).left(400));
    } catch (const KernelError &error) {
        say(QStringLiteral("datum failed: %1").arg(QString::fromStdString(error.what())));
    }
    rebuild_tree(*doc);
    const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            say(QStringLiteral("tree %1%2").arg(QString(2 * level, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString()));
            walk(index, level + 1);
        }
    };
    walk(QModelIndex(), 0);
    doc->document->command(R"({"cmd":"undo"})");
    say(QStringLiteral("undone: %1").arg(features()));
    doc->document->command(R"({"cmd":"redo"})");
    say(QStringLiteral("redone: %1").arg(features()));
    log.close();
    QCoreApplication::exit(0);
}

// Diagnostics (CADCAT_DEBUG_OPENPART=<log>, _SPEC {"component":"C3","name":"Valec","path":"..."}): the steps of Open in New Window for a component
// that is not a file yet, without the file dialog.
void NgShell::debug_open_part() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_OPENPART"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_OPENPART_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    say(QStringLiteral("windows before: %1").arg(docs_.size()));
    try {
        const QString path = spec.value(QStringLiteral("path")).toString();
        const QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("save_component_as_design")}, {QStringLiteral("component"), spec.value(QStringLiteral("component"))},
                                  {QStringLiteral("path"), path}, {QStringLiteral("replace"), true}};
        say(QStringLiteral("save -> %1").arg(QString::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).left(400));
        say(QStringLiteral("file exists: %1").arg(QFileInfo::exists(path)));
        say(QStringLiteral("components -> %1").arg(QString::fromStdString(doc->document->query(R"({"query":"components"})"))).left(900));
        say(QStringLiteral("openPath -> %1").arg(openPath(path)));
    } catch (const KernelError &error) {
        say(QStringLiteral("failed: %1").arg(QString::fromStdString(error.what())));
    }
    say(QStringLiteral("windows after: %1").arg(docs_.size()));
    for (Doc *other : docs_) {
        say(QStringLiteral("window: %1 product %2 path %3").arg(other->base_name).arg(other->document->is_product()).arg(QString::fromStdString(other->document->path())));
    }
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
