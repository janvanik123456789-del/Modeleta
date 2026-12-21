// SPDX-License-Identifier: MIT
//
// The classic Extrapolate Definition: the surface continued past one edge of its open boundary by a length, tangent (the surface stays,
// a strip joins it) or by curvature (one longer face). The kernel's feature is `extrapolate` (core/model/src/features/extrapolate.rs).
// The source surface is hidden when the result is assembled with it. "Up to element", constant distance optimization, Normal
// extremities, propagation and "Extend extrapolated edges" are not made.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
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

void NgShell::extrapolate_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }

    struct State {
        QString body;                  // the surface
        QString edge;                  // its boundary, empty for an edge without a name
        std::array<double, 3> near{};
        int depth = -1;                // the undo depth before the preview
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
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Extrapolate Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QCheckBox, QGroupBox, QComboBox, QPushButton, QDoubleSpinBox { font-size: 8pt; }"
                                         "QLineEdit, QComboBox, QDoubleSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(260);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    const auto field = [](QWidget *parent) {
        auto *made = new QLineEdit(parent);
        made->setReadOnly(true);
        made->setText(QCoreApplication::translate("cadcat", "No selection"));
        return made;
    };
    auto *top = new QFormLayout;
    auto *boundary = field(dialog);
    auto *extrapolated = field(dialog);
    top->addRow(QCoreApplication::translate("cadcat", "Boundary:"), boundary);
    top->addRow(QCoreApplication::translate("cadcat", "Extrapolated:"), extrapolated);
    layout->addLayout(top);

    auto *limit = new QGroupBox(QCoreApplication::translate("cadcat", "Limit"), dialog);
    auto *limits = new QFormLayout(limit);
    limits->setContentsMargins(6, 4, 6, 4);
    auto *type = new QComboBox(limit);
    type->addItem(QCoreApplication::translate("cadcat", "Length"));
    type->setEnabled(false);   // "Up to element" is not made
    auto *length = new QDoubleSpinBox(limit);
    length->setRange(0.001, 100000.0);
    length->setDecimals(3);
    length->setValue(10.0);
    length->setSuffix(QStringLiteral(" mm"));
    length->setKeyboardTracking(false);
    auto *constant = new QCheckBox(QCoreApplication::translate("cadcat", "Constant distance optimization"), limit);
    constant->setEnabled(false);
    auto *up_to = field(limit);
    up_to->setEnabled(false);
    limits->addRow(QCoreApplication::translate("cadcat", "Type:"), type);
    limits->addRow(QCoreApplication::translate("cadcat", "Length:"), length);
    limits->addRow(constant);
    limits->addRow(QCoreApplication::translate("cadcat", "Up to:"), up_to);
    layout->addWidget(limit);

    auto *options = new QFormLayout;
    const auto combo = [dialog](const QStringList &items, bool enabled) {
        auto *made = new QComboBox(dialog);
        made->addItems(items);
        made->setEnabled(enabled);
        return made;
    };
    auto *continuity = combo({QCoreApplication::translate("cadcat", "Tangent"), QCoreApplication::translate("cadcat", "Curvature")}, true);
    options->addRow(QCoreApplication::translate("cadcat", "Continuity:"), continuity);
    options->addRow(QCoreApplication::translate("cadcat", "Extremities:"), combo({QCoreApplication::translate("cadcat", "Tangent")}, false));
    options->addRow(QCoreApplication::translate("cadcat", "Propagation mode:"), combo({QCoreApplication::translate("cadcat", "None")}, false));
    layout->addLayout(options);
    auto *assemble = new QCheckBox(QCoreApplication::translate("cadcat", "Assemble result"), dialog);
    assemble->setChecked(true);
    layout->addWidget(assemble);
    auto *extend_edges = new QCheckBox(QCoreApplication::translate("cadcat", "Extend extrapolated edges"), dialog);
    extend_edges->setEnabled(false);
    layout->addWidget(extend_edges);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    ok->setDefault(true);
    cancel->setAutoDefault(false);
    preview->setAutoDefault(false);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show = [state, boundary, extrapolated, owner_of] {
        const bool taken = !state->body.isEmpty();
        boundary->setText(taken ? owner_of(state->body) + QStringLiteral("\\Edge") : QCoreApplication::translate("cadcat", "No selection"));
        extrapolated->setText(taken ? owner_of(state->body) : QCoreApplication::translate("cadcat", "No selection"));
    };
    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive, depth_now] {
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
    // Makes the extrapolation: "" when it worked, else what to say. A preview is taken back first.
    const auto make = [this, doc, state, alive, take_back, depth_now, send, length, continuity, assemble, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the edge of the surface to continue");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("extrapolate")},
                        {QStringLiteral("body"), state->body},
                        {QStringLiteral("near"), QJsonArray{state->near[0], state->near[1], state->near[2]}},
                        {QStringLiteral("length"), length->value()}};
        if (!state->edge.isEmpty()) {
            def.insert(QStringLiteral("edge"), state->edge);
        }
        if (continuity->currentIndex() == 1) {
            def.insert(QStringLiteral("curvature"), true);
        }
        if (!assemble->isChecked()) {
            def.insert(QStringLiteral("assemble"), false);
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
            state->depth = depth;
        } else if (edit_uid.isEmpty()) {
            add_to_active_set(*doc);
        }
        // the surface that went into the result goes out of the picture
        QString unused;
        send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), state->body},
                         {QStringLiteral("visible"), !assemble->isChecked()}}, unused);
        if (final) {
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Extrapolate")}})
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
        const QString error = make(false);
        say(state->body.isEmpty() ? QCoreApplication::translate("cadcat", "Click the edge of the surface to continue") : error, !state->body.isEmpty() && !error.isEmpty());
    };

    const auto take_picks = [viewer, state, show, draw] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names(true);
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        const bool edge = last.kind == QLatin1String("edge") || last.kind == QLatin1String("free_edge");
        if (!edge || (!state->made.isEmpty() && last.body.section(QLatin1Char('.'), 0, 0) == state->made)) {
            return;   // the boundary of the preview itself is not taken
        }
        state->body = last.body;
        state->edge = last.kind == QLatin1String("edge") ? last.name : QString();
        state->near = last.middle;
        show();
        draw();
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });

    connect(length, &QDoubleSpinBox::valueChanged, dialog, [state, draw] {
        if (!state->body.isEmpty()) {
            draw();
        }
    });
    connect(continuity, &QComboBox::currentIndexChanged, dialog, [state, draw] {
        if (!state->body.isEmpty()) {
            draw();
        }
    });
    connect(assemble, &QCheckBox::toggled, dialog, [state, draw] {
        if (!state->body.isEmpty()) {
            draw();
        }
    });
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
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Extrapolate added") : QCoreApplication::translate("cadcat", "Extrapolate edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [doc, viewer, dialog, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            state->body = def.value(QStringLiteral("body")).toString();
            state->edge = def.value(QStringLiteral("edge")).toString();
            const QJsonArray near = def.value(QStringLiteral("near")).toArray();
            for (int k = 0; k < 3 && k < near.size(); ++k) {
                state->near[k] = near.at(k).toDouble();
            }
            const QSignalBlocker one(length), two(continuity), three(assemble);
            double value = def.value(QStringLiteral("length")).toDouble(10.0);
            if (def.value(QStringLiteral("length")).isString()) {
                for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                    if (p.toObject().value(QStringLiteral("name")).toString() == def.value(QStringLiteral("length")).toString()) {
                        value = p.toObject().value(QStringLiteral("value")).toDouble();
                    }
                }
            }
            length->setValue(value);
            continuity->setCurrentIndex(def.value(QStringLiteral("curvature")).toBool(false) ? 1 : 0);
            assemble->setChecked(def.value(QStringLiteral("assemble")).toBool(true));
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    say(QCoreApplication::translate("cadcat", "Click the edge of the surface to continue"), false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    dialog->show();   // not modal: the edge is picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Extrapolate: click an edge of the surface's open boundary"));
}

} // namespace cadcat
