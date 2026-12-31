// SPDX-License-Identifier: MIT
//
// Solid from Surfaces: a surface made a solid, in the panel on the right. One field: the object to close. Its
// faces are sewn and every opening that lies in a plane is closed by a face of its own, so a surface open on one side, or on two (a
// cylinder pulled out as a surface), becomes a solid. The surface is hidden, not removed; the solid is a new body (the first one is the PartBody).
// The kernel's feature is `close_surface` (core/model/src/features/close_surface.rs).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>

namespace cadcat {

void NgShell::close_surface_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QString row_at_start = doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    NgViewer *viewer = doc->viewer;
    struct State {
        QString body;    // the surface closed
        QString made;
        int depth = -1;    // the undo depth before the preview, -1 with none
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto name_of = [query](const QString &uid) {
        try {
            return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };
    const auto is_solid = [query](const QString &body) {
        for (const QJsonValue &value : query(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            if (value.toObject().value(QStringLiteral("uid")).toString() == body) {
                return value.toObject().value(QStringLiteral("kind")).toString() == QLatin1String("solid");
            }
        }
        return false;
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Solid from Surfaces"));
    dialog->setObjectName(QStringLiteral("solid_panel"));
    dialog->setProperty("previews_in_document", true);
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QPushButton { font-size: 8pt; }"
                                         "QLineEdit { min-height: 17px; max-height: 17px; }"
                                         "QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(230);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    auto *surface = new QLineEdit(dialog);
    surface->setReadOnly(true);
    surface->setProperty("active", true);
    surface->setPlaceholderText(QCoreApplication::translate("cadcat", "click a surface"));
    form->addRow(QCoreApplication::translate("cadcat", "Surface to close:"), surface);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    ok->setObjectName(QStringLiteral("form_ok"));
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };
    const auto take_back = [this, doc, state, alive, depth_now, edit_uid] {
        if (state->depth < 0 || !alive()) {
            return;
        }
        try {
            for (int guard = 0; guard < 4 && depth_now() > state->depth; ++guard) {
                doc->document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &) {
        }
        state->depth = -1;
        if (edit_uid.isEmpty()) {
            state->made.clear();
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    const auto send = [doc](const QJsonObject &command, QString &uid) -> QString {
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            uid = answer.value(QStringLiteral("uid")).toString();
            return answer.value(QStringLiteral("error")).toString();
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const auto placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
    };
    // The solid as the dialog stands: "" when it worked, else what to say. A preview is taken back first.
    const auto apply = [this, doc, state, alive, take_back, depth_now, send, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the surface to close");
        }
        take_back();
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("close_surface")}, {QStringLiteral("body"), state->body}};
        const int depth = depth_now();
        QString uid;
        const QString error = send(edit_uid.isEmpty()
                                       ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                       : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}},
                                   uid);
        if (!error.isEmpty()) {
            for (int guard = 0; guard < 4 && depth_now() > depth; ++guard) {
                QString unused;
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}}, unused);
            }
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            return error;
        }
        state->made = edit_uid.isEmpty() ? uid : edit_uid;
        QString unused;
        send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), state->body}, {QStringLiteral("visible"), false}}, unused);
        state->dirty = false;
        if (!final) {
            state->depth = depth;
        } else {
            state->depth = -1;
            if (depth_now() > depth + 1) {
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth}, {QStringLiteral("label"), QStringLiteral("CloseSurface")}}, unused);
            }
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        return QString();
    };
    const auto say = [status](const QString &error) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "The solid as it would be") : error);
    };
    // The surface picked: the solid is drawn at once.
    const auto take_body = [state, surface, name_of, is_solid, apply, say](const QString &body) {
        if (body.isEmpty() || (!state->made.isEmpty() && body.section(QLatin1Char('.'), 0, 0) == state->made)) {
            return;   // the preview's own solid
        }
        if (is_solid(body)) {
            say(QCoreApplication::translate("cadcat", "%1 is a solid: click a surface").arg(name_of(body.section(QLatin1Char('.'), 0, 0))));
            return;
        }
        state->body = body;
        surface->setText(name_of(body.section(QLatin1Char('.'), 0, 0)));
        state->dirty = true;
        say(apply(false));
    };
    const auto take_feature = [doc, take_body](const QString &uid) {
        try {
            const QStringList bodies = uid.isEmpty() ? QStringList() : bodies_of_feature(*doc->document, uid);
            if (!bodies.isEmpty()) {
                take_body(bodies.first());
            }
        } catch (const KernelError &) {
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_body](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("face")) {
            take_body(names.back().body);
        }
    });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_feature](const QModelIndex &) {
        if (doc->sel_kind == QLatin1String("feature")) {
            QTimer::singleShot(0, dialog, [take_feature, uid = doc->sel_uid] { take_feature(uid); });
        }
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, edit_uid] {
        const QString error = apply(true);
        if (!error.isEmpty()) {
            say(error);
            return;
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Solid from Surfaces added") : QCoreApplication::translate("cadcat", "Solid from Surfaces edited"));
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
            take_back();   // Cancel or the window's close: what the preview made goes
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            take_body(def.value(QStringLiteral("body")).toString());
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            if (state->body.isEmpty() && pick.kind == QLatin1String("face")) {
                take_body(pick.body);
            }
        }
        if (state->body.isEmpty()) {
            take_feature(row_at_start);
        }
    }
    fit_panel(dialog);
    dock_form(dialog);
    hint_->setText(QCoreApplication::translate("cadcat", "Solid from Surfaces: click the surface to close"));
}

// Diagnostics (CADCAT_DEBUG_CLOSE=<log file>): CADCAT_DEBUG_CLOSE_SPEC {"object": uid} drives the window on the opened part, then Undo,
// Redo and an edit; CADCAT_DEBUG_CLOSE_STEP writes the bodies as STEP.
void NgShell::debug_close() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_CLOSE"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_CLOSE_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto state_of = [&](const QString &when) {
        QStringList rows;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            const QJsonObject b = body.toObject();
            const QString uid = b.value(QStringLiteral("uid")).toString();
            const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
            rows << QStringLiteral("%1 %2 faces %3 area %4 volume %5").arg(uid, b.value(QStringLiteral("kind")).toString())
                        .arg(ask(QStringLiteral(R"({"query":"faces","body":"%1","limit":100000})").arg(uid)).object().value(QStringLiteral("faces")).toArray().size())
                        .arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 2).arg(found.value(QStringLiteral("volume")).toDouble(), 0, 'f', 2);
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(rows.join(QStringLiteral(" ; "))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Solid from Surfaces"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press = [window](const QString &name) {
        if (QDialog *dialog = window()) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), name)) {
                    button->click();
                    break;
                }
            }
            QCoreApplication::processEvents();
        }
    };
    const auto says = [window, &say] {
        if (QDialog *dialog = window()) {
            QStringList out;
            for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                out << edit->text();
            }
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (!label->text().isEmpty()) {
                    out << label->text();
                }
            }
            say(QStringLiteral("window: %1").arg(out.join(QStringLiteral(" | "))));
        }
    };
    state_of(QStringLiteral("start"));
    doc->sel_kind = QStringLiteral("feature");   // the row of the surface's feature, as a click in the tree
    doc->sel_uid = spec.value(QStringLiteral("object")).toString();
    close_surface_dialog(*doc, QString());
    says();
    state_of(QStringLiteral("preview"));
    press(QStringLiteral("OK"));
    state_of(QStringLiteral("made"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CLOSE_STEP")) {
        say(QStringLiteral("export: %1").arg(export_file(*doc, qEnvironmentVariable("CADCAT_DEBUG_CLOSE_STEP"), QStringLiteral("step"), QStringLiteral("ap214"),
                                                         QStringLiteral("mm"), false)));
    }
    doc->document->command(R"({"cmd":"undo"})");
    state_of(QStringLiteral("undone"));
    doc->document->command(R"({"cmd":"redo"})");
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    const QString last = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
    say(QStringLiteral("def: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(last)).object().value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact))));
    close_surface_dialog(*doc, last);
    says();
    press(QStringLiteral("OK"));
    state_of(QStringLiteral("edited"));
    QStringList rows;
    const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            rows << QString(2 * level, QLatin1Char(' ')) + index.data(Qt::DisplayRole).toString();
            walk(index, level + 1);
        }
    };
    walk(QModelIndex(), 0);
    say(QStringLiteral("tree:\n%1").arg(rows.join(QLatin1Char('\n'))));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
