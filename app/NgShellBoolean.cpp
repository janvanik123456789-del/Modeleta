// SPDX-License-Identifier: MIT
//
// The classic Boolean operations (Part Design, Insert > Boolean Operations): Add, Remove and Intersect between two bodies. The target body is the
// work object (the underlined body of the tree; Define In Work Object changes it), the other body is picked in the view or the tree. The
// result stays in the target body, the picked body goes under the operation in the tree, as in classic CAD. Add joins the picked body to the
// target, Remove cuts it out, Intersect keeps what the two have in common. The kernel's feature is `combine` (join, cut, intersect).
// Assemble, Union Trim and Remove Lump are not made. Nothing is recomputed while the bodies are picked: Preview or OK make the result.

#include "NgShell.hpp"

#include "NgDocument.hpp"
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

namespace {
// The tree rows carry their kind and the kernel uid in these roles (NgShell.cpp, TreeRole).
constexpr int KindRole = Qt::UserRole;
constexpr int UidRole = Qt::UserRole + 1;
} // namespace

void NgShell::boolean_dialog(Doc &doc_ref, const QString &edit_uid, const QString &operation_in) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        QString operation;   // join, cut or intersect
        QString target;      // the body the result stays in
        QString tool;        // the body added, removed or intersected
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    state->operation = operation_in;
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QJsonObject old_def;
    if (!edit_uid.isEmpty()) {
        try {
            old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        const QString op = old_def.value(QStringLiteral("operation")).toString();
        state->operation = op == QLatin1String("cut") ? QStringLiteral("cut") : op == QLatin1String("intersect") ? QStringLiteral("intersect") : QStringLiteral("join");
        state->target = old_def.value(QStringLiteral("target")).toString();
        const QJsonArray tools = old_def.value(QStringLiteral("tools")).toArray();
        if (!tools.isEmpty()) {
            state->tool = tools.first().isString() ? tools.first().toString() : tools.first().toObject().value(QStringLiteral("body")).toString();
        }
    }
    const QString title = state->operation == QLatin1String("cut") ? QCoreApplication::translate("cadcat", "Remove") : state->operation == QLatin1String("intersect")
                                                                                                    ? QCoreApplication::translate("cadcat", "Intersect")
                                                                                                    : QCoreApplication::translate("cadcat", "Add");
    const QString tool_label = state->operation == QLatin1String("cut") ? QCoreApplication::translate("cadcat", "Body to remove:") : state->operation == QLatin1String("intersect")
                                                                                                          ? QCoreApplication::translate("cadcat", "Body to intersect:")
                                                                                                          : QCoreApplication::translate("cadcat", "Body to add:");

    // The bodies of the tree: (uid, name) of the rows that stand for a kernel body, at any depth (a consumed tool stands under its operation).
    const auto body_rows = [doc] {
        QVector<QPair<QString, QString>> rows;
        const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                const QString kind = index.data(KindRole).toString();
                const QString uid = index.data(UidRole).toString();
                if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && uid != kEmptyPartBody
                    && !doc->empty_bodies.contains(uid)) {
                    rows.append({uid, index.data(Qt::DisplayRole).toString()});
                }
                walk(index);
            }
        };
        walk(QModelIndex());
        return rows;
    };
    const auto name_of = [body_rows](const QString &uid) {
        for (const auto &row : body_rows()) {
            if (row.first == uid) {
                return row.second;
            }
        }
        return uid;
    };
    if (edit_uid.isEmpty()) {
        // The work object: the underlined body, else the PartBody (the first row).
        QString first;
        for (const auto &row : body_rows()) {
            first = first.isEmpty() ? row.first : first;
            if (row.first == doc->work_body) {
                state->target = row.first;
            }
        }
        if (state->target.isEmpty()) {
            state->target = first;
        }
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->setObjectName(QStringLiteral("boolean_panel"));
    dialog->setProperty("previews_in_document", true);
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(title), dialog));
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    layout->addLayout(form);
    auto *target_edit = new QLineEdit(dialog);
    target_edit->setReadOnly(true);
    target_edit->setToolTip(QCoreApplication::translate("cadcat", "The work object (Define In Work Object changes it): the result stays in it"));
    form->addRow(QCoreApplication::translate("cadcat", "Target body:"), target_edit);
    auto *tool_edit = new QLineEdit(dialog);
    tool_edit->setReadOnly(true);
    tool_edit->setProperty("active", true);
    tool_edit->setPlaceholderText(QCoreApplication::translate("cadcat", "click a body"));
    form->addRow(tool_label, tool_edit);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    preview->setObjectName(QStringLiteral("boolean_preview"));
    layout->addStretch();
    buttons->addWidget(preview);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    const auto show_bodies = [state, target_edit, tool_edit, name_of] {
        target_edit->setText(state->target.isEmpty() ? QString() : name_of(state->target));
        tool_edit->setText(state->tool.isEmpty() ? QString() : name_of(state->tool));
    };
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
    // The result as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, old_def]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->target.isEmpty()) {
            return QCoreApplication::translate("cadcat", "There is no target body: make a body first");
        }
        if (state->tool.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the body to take part in the operation");
        }
        take_back();
        QJsonObject def = old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("combine")}} : old_def;
        def.insert(QStringLiteral("target"), state->target);
        def.insert(QStringLiteral("tools"), QJsonArray{state->tool});
        def.insert(QStringLiteral("operation"), state->operation);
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed operation leaves nothing behind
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
    // A body clicked in the view or the tree is the one to take part (the target is the work object).
    const auto take_body = [state, show_bodies, say, name_of, take_back](const QString &body) {
        if (body.isEmpty()) {
            return;
        }
        if (body == state->target) {
            say(QCoreApplication::translate("cadcat", "%1 is the target body: click the other one").arg(name_of(body)), QString());
            return;
        }
        take_back();
        state->tool = body;
        state->dirty = true;
        show_bodies();
        say(QString(), QCoreApplication::translate("cadcat", "Preview or OK make the result"));
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_body](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty()) {
            take_body(names.back().body);
        }
    });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_body](const QModelIndex &) {
        if (doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body")) {
            QTimer::singleShot(0, dialog, [take_body, uid = doc->sel_uid] { take_body(uid); });
        }
    });
    connect(preview, &QPushButton::clicked, dialog, [apply, say] { say(apply(), QCoreApplication::translate("cadcat", "Preview: the result as it would be")); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, edit_uid, title] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error, QString());
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? title + QCoreApplication::translate("cadcat", " done") : title + QCoreApplication::translate("cadcat", " edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [dialog, doc, viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        // A closed panel hears no more clicks: a pick would take its committed step back as if it were the preview.
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    viewer->set_chain_picking(false);
    show_bodies();
    // A body already picked (view) or selected (tree) when the command starts is the one to take part.
    if (edit_uid.isEmpty()) {
        for (const NgViewer::PickedName &pick : viewer->picked_names()) {
            if (state->tool.isEmpty() && pick.body != state->target) {
                take_body(pick.body);
            }
        }
        if (state->tool.isEmpty() && (doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body")) && doc->sel_uid != state->target) {
            take_body(doc->sel_uid);
        }
    }
    dock_form(dialog);
    hint_->setText(title + QCoreApplication::translate("cadcat", ": click the body to take part (the target is the work object)"));
}

// Diagnostics (CADCAT_DEBUG_BOOLEAN=<log>, _SPEC {"operation":"join","target":"F1.b0","tool":"F2.b0"}): drives the window, then Undo and Redo.
void NgShell::debug_boolean() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_BOOLEAN"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_BOOLEAN_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto state_of = [&](const QString &when) {
        QStringList rows;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
            const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
            rows << QStringLiteral("%1 area %2 volume %3").arg(uid).arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 2).arg(found.value(QStringLiteral("volume")).toDouble(), 0, 'f', 2);
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(rows.join(QStringLiteral(" ; "))));
    };
    const auto window = [this](const QString &title) -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), title)) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press = [window](const QString &title, const QString &name) {
        if (QDialog *dialog = window(title)) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), name)) {
                    button->click();
                    break;
                }
            }
            QCoreApplication::processEvents();
        }
    };
    const auto tree_text = [&] {
        QStringList rows;
        const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                rows << QString(2 * level, QLatin1Char(' ')) + index.data(Qt::DisplayRole).toString() + QStringLiteral("  [%1 %2]").arg(index.data(KindRole).toString(), index.data(UidRole).toString());
                walk(index, level + 1);
            }
        };
        walk(QModelIndex(), 0);
        return rows.join(QLatin1Char('\n'));
    };
    state_of(QStringLiteral("start"));
    say(QStringLiteral("tree:\n%1").arg(tree_text()));
    doc->work_body = spec.value(QStringLiteral("target")).toString();
    const QString operation = spec.value(QStringLiteral("operation")).toString(QStringLiteral("join"));
    const QString title = operation == QLatin1String("cut") ? QStringLiteral("Remove") : operation == QLatin1String("intersect") ? QStringLiteral("Intersect") : QStringLiteral("Add");
    doc->sel_kind = QStringLiteral("body");
    doc->sel_uid = spec.value(QStringLiteral("tool")).toString();
    boolean_dialog(*doc, QString(), operation);
    if (QDialog *dialog = window(title)) {
        QStringList out;
        for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
            out << edit->text();
        }
        say(QStringLiteral("window: %1").arg(out.join(QStringLiteral(" | "))));
    }
    press(title, QStringLiteral("Preview"));
    state_of(QStringLiteral("preview"));
    if (QDialog *dialog = window(title)) {
        for (QLabel *label : dialog->findChildren<QLabel *>()) {
            if (!label->text().isEmpty()) {
                say(QStringLiteral("status: %1").arg(label->text()));
            }
        }
    }
    press(title, QStringLiteral("OK"));
    state_of(QStringLiteral("made"));
    rebuild_tree(*doc);
    say(QStringLiteral("tree:\n%1").arg(tree_text()));
    doc->document->command(R"({"cmd":"undo"})");
    state_of(QStringLiteral("undone"));
    doc->document->command(R"({"cmd":"redo"})");
    state_of(QStringLiteral("redone"));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
