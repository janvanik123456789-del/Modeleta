// SPDX-License-Identifier: MIT
//
// The classic Blend Definition: a ruled surface joining an edge of one surface to an edge of another. A click on an edge fills the first
// curve, then the second; a click on a surface makes it the support of the curve lying on it. Without a support the surface leaves the
// curve straight (Point), with one tangent or with its curvature. A field's context menu removes what it holds. The kernel's feature is
// `blend` (core/model/src/features/blend.rs). Trimming the supports, tangent borders, closing points and smoothing are not made.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <memory>

namespace cadcat {

namespace {

struct BlendCurve {
    QString body;                // empty: not picked
    QString edge;                // empty for an edge without a name
    std::array<double, 3> near{};
    bool supported = false;
    QString face;                // the support face, when one was clicked
};

} // namespace

void NgShell::blend_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }

    struct State {
        std::array<BlendCurve, 2> curve;
        int last = -1;       // the curve picked last
        int depth = -1;      // the undo depth before the preview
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
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Blend Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QCheckBox, QComboBox, QPushButton, QDoubleSpinBox, QTabBar { font-size: 8pt; }"
                                         "QLineEdit, QComboBox, QDoubleSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(270);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    const auto field = [](QWidget *parent) {
        auto *made = new QLineEdit(parent);
        made->setReadOnly(true);
        made->setContextMenuPolicy(Qt::CustomContextMenu);
        return made;
    };
    auto *top = new QFormLayout;
    const std::array<QLineEdit *, 2> curve_field{field(dialog), field(dialog)};
    const std::array<QLineEdit *, 2> support_field{field(dialog), field(dialog)};
    top->addRow(QCoreApplication::translate("cadcat", "First curve:"), curve_field[0]);
    top->addRow(QCoreApplication::translate("cadcat", "First support:"), support_field[0]);
    top->addRow(QCoreApplication::translate("cadcat", "Second curve:"), curve_field[1]);
    top->addRow(QCoreApplication::translate("cadcat", "Second support:"), support_field[1]);
    layout->addLayout(top);

    auto *tabs = new QTabWidget(dialog);
    auto *basic = new QWidget(tabs);
    auto *rows = new QFormLayout(basic);
    rows->setContentsMargins(6, 4, 6, 4);
    std::array<QComboBox *, 2> continuity{};
    const std::array<QString, 2> which{QCoreApplication::translate("cadcat", "First"), QCoreApplication::translate("cadcat", "Second")};
    for (int i = 0; i < 2; ++i) {
        continuity[i] = new QComboBox(basic);
        continuity[i]->addItems({QCoreApplication::translate("cadcat", "Point"), QCoreApplication::translate("cadcat", "Tangency"), QCoreApplication::translate("cadcat", "Curvature")});
        continuity[i]->setCurrentIndex(1);
        rows->addRow(which[i] + QCoreApplication::translate("cadcat", " continuity:"), continuity[i]);
        auto *trim = new QCheckBox(QCoreApplication::translate("cadcat", "Trim %1 support").arg(which[i].toLower()), basic);
        trim->setEnabled(false);
        rows->addRow(trim);
        auto *borders = new QComboBox(basic);
        borders->addItem(QCoreApplication::translate("cadcat", "Both extremities"));
        borders->setEnabled(false);
        rows->addRow(which[i] + QCoreApplication::translate("cadcat", " tangent borders:"), borders);
    }
    tabs->addTab(basic, QCoreApplication::translate("cadcat", "Basic"));
    auto *tension_page = new QWidget(tabs);
    auto *tension_rows = new QFormLayout(tension_page);
    tension_rows->setContentsMargins(6, 4, 6, 4);
    std::array<QDoubleSpinBox *, 2> tension{};
    for (int i = 0; i < 2; ++i) {
        tension[i] = new QDoubleSpinBox(tension_page);
        tension[i]->setRange(0.05, 20.0);
        tension[i]->setDecimals(3);
        tension[i]->setSingleStep(0.1);
        tension[i]->setValue(1.0);
        tension[i]->setKeyboardTracking(false);
        tension_rows->addRow(which[i] + QCoreApplication::translate("cadcat", " tension:"), tension[i]);
    }
    tabs->addTab(tension_page, QCoreApplication::translate("cadcat", "Tension"));
    layout->addWidget(tabs);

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

    const auto show = [state, curve_field, support_field, continuity, owner_of] {
        for (int i = 0; i < 2; ++i) {
            const BlendCurve &curve = state->curve[i];
            curve_field[i]->setText(curve.body.isEmpty() ? QCoreApplication::translate("cadcat", "No selection") : owner_of(curve.body) + QStringLiteral("\\Edge"));
            support_field[i]->setText(curve.supported ? owner_of(curve.body) : QCoreApplication::translate("cadcat", "No selection"));
            continuity[i]->setEnabled(curve.supported);   // without a support the surface leaves the curve straight
        }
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
    // Makes the blend: "" when it worked, else what to say. A preview is taken back first.
    const auto make = [this, doc, state, alive, take_back, depth_now, send, continuity, tension, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->curve[0].body.isEmpty() || state->curve[1].body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the two curves to join");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("blend")}};
        for (int i = 0; i < 2; ++i) {
            const BlendCurve &curve = state->curve[i];
            QJsonObject side{{QStringLiteral("body"), curve.body},
                             {QStringLiteral("near"), QJsonArray{curve.near[0], curve.near[1], curve.near[2]}},
                             {QStringLiteral("continuity"), curve.supported ? continuity[i]->currentIndex() : 0}};
            if (!curve.edge.isEmpty()) {
                side.insert(QStringLiteral("edge"), curve.edge);
            }
            if (curve.supported && !curve.face.isEmpty()) {
                side.insert(QStringLiteral("face"), curve.face);
            }
            if (tension[i]->value() != 1.0) {
                side.insert(QStringLiteral("tension"), tension[i]->value());
            }
            def.insert(i == 0 ? QStringLiteral("first") : QStringLiteral("second"), side);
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
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Blend")}})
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
        if (state->curve[0].body.isEmpty() || state->curve[1].body.isEmpty()) {
            say(state->curve[0].body.isEmpty() ? QCoreApplication::translate("cadcat", "Click the first curve (an edge)") : QCoreApplication::translate("cadcat", "Click the second curve; a surface is the support"),
                false);
            return;
        }
        const QString error = make(false);
        say(error, !error.isEmpty());
    };

    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made;
    };
    // A surface clicked: the support of the curve lying on it (the one picked last, when both do).
    const auto support = [state, show, draw, say](const QString &body, const QString &face) {
        int found = -1;
        for (int i = 0; i < 2; ++i) {
            if (state->curve[i].body == body && (found < 0 || i == state->last)) {
                found = i;
            }
        }
        if (found < 0) {
            say(QCoreApplication::translate("cadcat", "A support is the surface one of the curves lies on: click the curve first"), true);
            return;
        }
        state->curve[found].supported = true;
        state->curve[found].face = face;
        show();
        draw();
    };
    const auto take_picks = [viewer, state, own, support, show, draw] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names(true);
        if (names.empty() || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("edge") || last.kind == QLatin1String("free_edge")) {
            const int at = state->curve[0].body.isEmpty() ? 0 : 1;
            BlendCurve &curve = state->curve[at];
            curve = BlendCurve();
            curve.body = last.body;
            curve.edge = last.kind == QLatin1String("edge") ? last.name : QString();
            curve.near = last.middle;
            state->last = at;
            show();
            draw();
        } else if (last.kind == QLatin1String("face")) {
            support(last.body, last.name);
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, own, support](const QModelIndex &) {
        // a surface of the tree is a support
        if (doc->sel_kind != QLatin1String("feature") || doc->sel_uid.isEmpty() || own(doc->sel_uid)) {
            return;
        }
        const QString uid = doc->sel_uid;
        QTimer::singleShot(0, dialog, [doc, uid, support] {
            const QStringList bodies = bodies_of_feature(*doc->document, uid);
            if (!bodies.isEmpty()) {
                support(bodies.first(), QString());
            }
        });
    });

    for (int i = 0; i < 2; ++i) {
        const auto menu_of = [state, show, draw, i](QLineEdit *at, bool curve) {
            return [state, show, draw, i, at, curve](const QPoint &point) {
                QMenu menu(at);
                menu.addAction(QCoreApplication::translate("cadcat", "Remove", "list"));
                if (menu.exec(at->mapToGlobal(point)) == nullptr) {
                    return;
                }
                if (curve) {
                    state->curve[i] = BlendCurve();
                } else {
                    state->curve[i].supported = false;
                    state->curve[i].face.clear();
                }
                show();
                draw();
            };
        };
        connect(curve_field[i], &QLineEdit::customContextMenuRequested, dialog, menu_of(curve_field[i], true));
        connect(support_field[i], &QLineEdit::customContextMenuRequested, dialog, menu_of(support_field[i], false));
        connect(continuity[i], &QComboBox::currentIndexChanged, dialog, draw);
        connect(tension[i], &QDoubleSpinBox::valueChanged, dialog, draw);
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
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Blend added") : QCoreApplication::translate("cadcat", "Blend edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [doc, viewer, dialog, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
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
            for (int i = 0; i < 2; ++i) {
                const QJsonObject side = def.value(i == 0 ? QStringLiteral("first") : QStringLiteral("second")).toObject();
                BlendCurve &curve = state->curve[i];
                curve.body = side.value(QStringLiteral("body")).toString();
                curve.edge = side.value(QStringLiteral("edge")).toString();
                curve.face = side.value(QStringLiteral("face")).toString();
                const QJsonArray near = side.value(QStringLiteral("near")).toArray();
                for (int k = 0; k < 3 && k < near.size(); ++k) {
                    curve.near[k] = near.at(k).toDouble();
                }
                const int kind = side.value(QStringLiteral("continuity")).toInt(0);
                curve.supported = kind > 0;
                const QSignalBlocker one(continuity[i]), two(tension[i]);
                continuity[i]->setCurrentIndex(kind > 0 ? kind : 1);
                tension[i]->setValue(side.value(QStringLiteral("tension")).toDouble(1.0));
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    say(QCoreApplication::translate("cadcat", "Click the first curve (an edge)"), false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    dialog->show();   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Blend: click the first curve and its support, then the second"));
}

} // namespace cadcat
