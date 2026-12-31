// SPDX-License-Identifier: MIT
//
// The classic Boundary Definition: the free edges of a surface as a curve. A click on an edge says where, a click on a face takes the
// surface's whole boundary; two clicks on vertices set the limits where the run ends. The kernel's feature is `boundary`
// (core/model/src/features/boundary.rs).

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>

namespace cadcat {

void NgShell::boundary_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }

    struct State {
        QString body;
        QString edge;                                  // empty for an edge without a name
        std::optional<std::array<double, 3>> near;     // none: the whole boundary
        std::array<std::optional<std::array<double, 3>>, 2> limit;
        int depth = -1;
        QString made;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto feature_of = [query](const QString &uid) {
        return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object();
    };
    const auto owner_of = [feature_of](const QString &body) {
        const QString uid = body.section(QLatin1Char('.'), 0, 0);
        try {
            return feature_of(uid).value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("boundary_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Boundary Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QComboBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit, QComboBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    auto *propagation = new QComboBox(dialog);
    propagation->addItems({QCoreApplication::translate("cadcat", "Complete boundary"), QCoreApplication::translate("cadcat", "Point continuity"), QCoreApplication::translate("cadcat", "Tangent continuity"),
                           QCoreApplication::translate("cadcat", "No propagation")});
    const auto field = [dialog] {
        auto *made = new QLineEdit(dialog);
        made->setReadOnly(true);
        made->setContextMenuPolicy(Qt::CustomContextMenu);
        return made;
    };
    auto *edge_field = field();
    const std::array<QLineEdit *, 2> limit_field{field(), field()};
    form->addRow(QCoreApplication::translate("cadcat", "Propagation type:"), propagation);
    form->addRow(QCoreApplication::translate("cadcat", "Surface edge:"), edge_field);
    form->addRow(QCoreApplication::translate("cadcat", "Limit1:"), limit_field[0]);
    form->addRow(QCoreApplication::translate("cadcat", "Limit2:"), limit_field[1]);
    layout->addLayout(form);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    cancel->setAutoDefault(false);
    preview->setAutoDefault(false);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto place = [](const std::array<double, 3> &p) {
        return QStringLiteral("(%1; %2; %3)").arg(p[0], 0, 'f', 1).arg(p[1], 0, 'f', 1).arg(p[2], 0, 'f', 1);
    };
    const auto show = [state, edge_field, limit_field, propagation, owner_of, place] {
        edge_field->setText(state->body.isEmpty() ? QCoreApplication::translate("cadcat", "No selection")
                            : state->near ? owner_of(state->body) + QStringLiteral("\\Edge")
                                          : owner_of(state->body));
        for (int i = 0; i < 2; ++i) {
            limit_field[i]->setText(state->limit[i] ? QCoreApplication::translate("cadcat", "Vertex ") + place(*state->limit[i]) : QCoreApplication::translate("cadcat", "No selection"));
            limit_field[i]->setEnabled(propagation->currentIndex() == 1 || propagation->currentIndex() == 2);
        }
    };
    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, viewer, state, alive, depth_now] {
        if (state->depth < 0 || !alive()) {
            return;
        }
        try {
            for (int guard = 0; guard < 8 && depth_now() > state->depth; ++guard) {
                doc->document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &) {
        }
        state->depth = -1;
        state->made.clear();
        viewer->set_unpickable(QString());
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
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
    };
    const auto make = [this, doc, viewer, state, alive, take_back, depth_now, send, propagation, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click an edge of a surface, or a surface");
        }
        const auto triple = [](const std::array<double, 3> &p) { return QJsonArray{p[0], p[1], p[2]}; };
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("boundary")}, {QStringLiteral("body"), state->body},
                        {QStringLiteral("propagation"), state->near ? propagation->currentIndex() : 0}};
        if (state->near) {
            def.insert(QStringLiteral("near"), triple(*state->near));
            if (!state->edge.isEmpty()) {
                def.insert(QStringLiteral("edge"), state->edge);
            }
        }
        QJsonArray limits;
        for (const auto &limit : state->limit) {
            if (limit && (propagation->currentIndex() == 1 || propagation->currentIndex() == 2)) {
                limits.append(triple(*limit));
            }
        }
        if (!limits.isEmpty()) {
            def.insert(QStringLiteral("limits"), limits);
        }
        const int depth = depth_now();
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        QString uid;
        const QString error = send(command, uid);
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
        if (!final) {
            viewer->set_unpickable(state->made);
            state->depth = depth;
        } else if (edit_uid.isEmpty()) {
            add_to_active_set(*doc);
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Boundary")}})
                                               .toJson(QJsonDocument::Compact).toStdString());
                }
            } catch (const KernelError &) {
            }
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        return QString();
    };
    const auto say = [status](const QString &text, bool wrong) {
        status->setStyleSheet(wrong ? QStringLiteral("color: #b00020;") : QString());
        status->setText(text);
    };
    const auto draw = [state, make, say] {
        if (state->body.isEmpty()) {
            say(QCoreApplication::translate("cadcat", "Click an edge of a surface, or a surface"), false);
            return;
        }
        const QString error = make(false);
        say(error, !error.isEmpty());
    };

    const auto take_picks = [viewer, state, propagation, show, draw] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names(true);
        if (names.empty() || (!state->made.isEmpty() && names.back().body.section(QLatin1Char('.'), 0, 0) == state->made)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("edge") || last.kind == QLatin1String("free_edge")) {
            state->body = last.body;
            state->edge = last.kind == QLatin1String("edge") ? last.name : QString();
            state->near = last.middle;
            state->limit = {};
        } else if (last.kind == QLatin1String("face")) {
            state->body = last.body;
            state->edge.clear();
            state->near.reset();
            state->limit = {};
            const QSignalBlocker quiet(propagation);
            propagation->setCurrentIndex(0);
        } else if (last.kind == QLatin1String("vertex")) {
            const std::vector<std::array<double, 3>> places = viewer->picked_vertices();
            if (places.empty() || !state->near) {
                return;
            }
            state->limit[state->limit[0] ? 1 : 0] = places.back();
            if (propagation->currentIndex() == 0 || propagation->currentIndex() == 3) {
                const QSignalBlocker quiet(propagation);
                propagation->setCurrentIndex(1);   // limits end a run
            }
        } else {
            return;
        }
        show();
        draw();
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });

    connect(propagation, &QComboBox::currentIndexChanged, dialog, [show, draw] {
        show();
        draw();
    });
    for (int i = 0; i < 2; ++i) {
        connect(limit_field[i], &QLineEdit::customContextMenuRequested, dialog, [state, show, draw, i, limit_field](const QPoint &point) {
            QMenu menu(limit_field[i]);
            menu.addAction(QCoreApplication::translate("cadcat", "Remove", "list"));
            if (menu.exec(limit_field[i]->mapToGlobal(point)) != nullptr) {
                state->limit[i].reset();
                show();
                draw();
            }
        });
    }
    connect(preview, &QPushButton::clicked, dialog, draw);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, state, make, say, edit_uid] {
        const QString error = make(true);
        if (!error.isEmpty()) {
            say(error, true);
            return;
        }
        state->committed = true;
        update_part_bar();
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Boundary added") : QCoreApplication::translate("cadcat", "Boundary edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [viewer, dialog, state, alive, take_back, doc] {
        if (!alive()) {
            return;
        }
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        viewer->set_unpickable(QString());
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);

    propagation->setCurrentIndex(1);
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            viewer->set_unpickable(edit_uid);
            state->body = def.value(QStringLiteral("body")).toString();
            state->edge = def.value(QStringLiteral("edge")).toString();
            const auto point = [](const QJsonArray &a) { return std::array<double, 3>{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()}; };
            if (def.value(QStringLiteral("near")).toArray().size() == 3) {
                state->near = point(def.value(QStringLiteral("near")).toArray());
            }
            const QJsonArray limits = def.value(QStringLiteral("limits")).toArray();
            for (int i = 0; i < limits.size() && i < 2; ++i) {
                state->limit[i] = point(limits.at(i).toArray());
            }
            const QSignalBlocker quiet(propagation);
            propagation->setCurrentIndex(def.value(QStringLiteral("propagation")).toInt(0));
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    say(QCoreApplication::translate("cadcat", "Click an edge of a surface, or a surface"), false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Boundary: click an edge (then vertices as limits), or a surface"));
}

} // namespace cadcat
