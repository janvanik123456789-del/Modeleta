// SPDX-License-Identifier: MIT
//
// The classic Join Definition: faces (a click on a face), whole surfaces (the tree) or curves (curves of the part, edges) made one surface
// or one curve - the first element decides which. A click on an element already in the list takes it out (the classic Add Mode and Remove
// Mode are not needed); the list's context menu removes too. The checks stand as the classic one: connexity and manifold on, tangency off.
// The surfaces and curves that were joined whole are hidden; a body whose faces were joined stays. The kernel's features are `join`
// and `join_curve` (core/model/src/features/join.rs). "Ignore erroneous elements", the angular threshold and Sub-Elements To Remove
// are not made.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

struct JoinItem {
    QJsonObject element;   // what the kernel takes
    QString label;
};

} // namespace

void NgShell::join_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }

    struct State {
        std::vector<JoinItem> items;
        bool curves = false;       // the list holds curves (else surfaces)
        int depth = -1;            // the undo depth before the preview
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
    const auto name_of = [feature_of](const QString &uid) {
        try {
            return feature_of(uid).value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };
    // How an element of the part is called in the list ("Extrude.1", "EdgeFillet.1\Face.2").
    const auto label_of = [name_of](const QJsonObject &element) {
        const QString body = element.value(QStringLiteral("body")).toString();
        const QString feature = element.value(QStringLiteral("feature")).toString();
        const QString owner = name_of(feature.isEmpty() ? body.section(QLatin1Char('.'), 0, 0) : feature);
        if (element.contains(QStringLiteral("face"))) {
            return QCoreApplication::translate("cadcat", "%1\\Face %2").arg(owner, element.value(QStringLiteral("face")).toString().section(QLatin1Char(':'), 1));
        }
        if (element.contains(QStringLiteral("edge"))) {
            return QCoreApplication::translate("cadcat", "%1\\Edge %2").arg(owner, element.value(QStringLiteral("edge")).toString());
        }
        return owner;
    };

    auto *dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("join_panel"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Join Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QListWidget, QCheckBox, QGroupBox, QPushButton, QDoubleSpinBox { font-size: 8pt; }"
                                         "QDoubleSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(260);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *group = new QGroupBox(QCoreApplication::translate("cadcat", "Elements To Join"), dialog);
    auto *inside = new QVBoxLayout(group);
    inside->setContentsMargins(6, 4, 6, 4);
    auto *list = new QListWidget(group);
    list->setMinimumHeight(80);
    list->setMaximumHeight(140);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    inside->addWidget(list);
    layout->addWidget(group);

    auto *parameters = new QGroupBox(QCoreApplication::translate("cadcat", "Parameters"), dialog);
    auto *boxes = new QVBoxLayout(parameters);
    boxes->setContentsMargins(6, 4, 6, 4);
    boxes->setSpacing(2);
    const auto box = [parameters, boxes](const QString &text, bool checked) {
        auto *made = new QCheckBox(text, parameters);
        made->setChecked(checked);
        boxes->addWidget(made);
        return made;
    };
    auto *tangency = box(QCoreApplication::translate("cadcat", "Check tangency"), false);
    auto *connexity = box(QCoreApplication::translate("cadcat", "Check connexity"), true);
    auto *manifold = box(QCoreApplication::translate("cadcat", "Check manifold"), true);
    auto *simplify = box(QCoreApplication::translate("cadcat", "Simplify the result"), false);
    box(QCoreApplication::translate("cadcat", "Ignore erroneous elements"), false)->setEnabled(false);
    auto *form = new QFormLayout;
    auto *merge = new QDoubleSpinBox(parameters);
    merge->setRange(0.001, 100.0);
    merge->setDecimals(3);
    merge->setSingleStep(0.001);
    merge->setValue(0.001);
    merge->setSuffix(QStringLiteral(" mm"));
    merge->setKeyboardTracking(false);
    form->addRow(QCoreApplication::translate("cadcat", "Merging distance:"), merge);
    auto *threshold = new QDoubleSpinBox(parameters);
    threshold->setValue(0.5);
    threshold->setSuffix(QStringLiteral(" deg"));
    threshold->setEnabled(false);
    form->addRow(QCoreApplication::translate("cadcat", "Angular Threshold:"), threshold);
    boxes->addLayout(form);
    layout->addWidget(parameters);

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

    const auto show = [state, list] {
        list->clear();
        for (const JoinItem &item : state->items) {
            list->addItem(item.label);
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
    const auto definition = [state, tangency, connexity, manifold, simplify, merge] {
        QJsonArray elements;
        for (const JoinItem &item : state->items) {
            elements.append(item.element);
        }
        QJsonObject def{{QStringLiteral("type"), state->curves ? QStringLiteral("join_curve") : QStringLiteral("join")}, {QStringLiteral("elements"), elements},
                        {QStringLiteral("merge"), merge->value()}};
        if (!connexity->isChecked()) {
            def.insert(QStringLiteral("check_connexity"), false);
        }
        if (!manifold->isChecked()) {
            def.insert(QStringLiteral("check_manifold"), false);
        }
        if (tangency->isChecked()) {
            def.insert(QStringLiteral("check_tangency"), true);
        }
        if (simplify->isChecked()) {
            def.insert(QStringLiteral("simplify"), true);
        }
        return def;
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
    // What was joined whole goes out of the picture: surfaces and curves of their own; a body that gave faces or edges stays.
    const auto hide_sources = [state, send, query] {
        for (const JoinItem &item : state->items) {
            QString unused;
            if (item.element.contains(QStringLiteral("face")) || item.element.contains(QStringLiteral("edge"))) {
                continue;
            }
            if (item.element.contains(QStringLiteral("feature"))) {
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")}, {QStringLiteral("uid"), item.element.value(QStringLiteral("feature"))},
                                 {QStringLiteral("visible"), false}}, unused);
            } else {
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), item.element.value(QStringLiteral("body"))},
                                 {QStringLiteral("visible"), false}}, unused);
            }
        }
    };
    // Makes the join: "" when it worked, else what to say. A preview is taken back first.
    const auto make = [this, doc, state, alive, take_back, depth_now, definition, send, hide_sources, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->items.empty()) {
            return QCoreApplication::translate("cadcat", "Click the elements to join: faces, surfaces, curves or edges");
        }
        const int depth = depth_now();
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), definition()}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), definition()}};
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
        hide_sources();
        if (final) {
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Join")}})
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
        say(state->items.empty() ? QCoreApplication::translate("cadcat", "Click the elements to join") : error, !state->items.empty() && !error.isEmpty());
    };

    // A click on an element: into the list, or out of it when it is there.
    const auto toggle = [state, show, draw, say, label_of](const QJsonObject &element, bool curve) {
        const auto held = std::find_if(state->items.begin(), state->items.end(), [&element](const JoinItem &item) { return item.element == element; });
        if (held != state->items.end()) {
            state->items.erase(held);
        } else {
            if (!state->items.empty() && state->curves != curve) {
                say(state->curves ? QCoreApplication::translate("cadcat", "Curves are being joined: pick curves or edges") : QCoreApplication::translate("cadcat", "Surfaces are being joined: pick faces or surfaces"), true);
                return;
            }
            state->curves = curve;
            state->items.push_back(JoinItem{element, label_of(element)});
        }
        show();
        draw();
    };
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made;
    };
    const auto take_uid = [doc, feature_of, own, toggle](const QString &uid) {
        if (own(uid) || !uid.startsWith(QLatin1Char('F')) || uid.contains(QLatin1Char(':'))) {
            return;
        }
        try {
            const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
            if (type == QLatin1String("line") || is_feature_curve(type)) {
                toggle(QJsonObject{{QStringLiteral("feature"), uid}}, true);
                return;
            }
            for (const QString &body : bodies_of_feature(*doc->document, uid)) {
                toggle(QJsonObject{{QStringLiteral("body"), body}}, false);
            }
        } catch (const KernelError &) {
        }
    };
    const auto take_picks = [viewer, state, own, toggle] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (own(last.body)) {
            return;
        }
        if (last.kind == QLatin1String("face")) {
            // a face of a surface already taken whole takes that surface out
            const QJsonObject whole{{QStringLiteral("body"), last.body}};
            const bool held = std::any_of(state->items.begin(), state->items.end(), [&whole](const JoinItem &item) { return item.element == whole; });
            toggle(held ? whole : QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("face"), last.name}}, false);
        } else if (last.kind == QLatin1String("edge")) {
            toggle(QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("edge"), last.name},
                                         {QStringLiteral("near"), QJsonArray{last.middle[0], last.middle[1], last.middle[2]}}}, true);
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_uid, toggle](const QModelIndex &) {
        // surfaces of the tree; the window's own handler, connected before, has noted what the row is
        if (doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body")) {
            QTimer::singleShot(0, dialog, [toggle, uid = doc->sel_uid] { toggle(QJsonObject{{QStringLiteral("body"), uid}}, false); });
            return;
        }
        if (doc->sel_kind != QLatin1String("feature") || doc->sel_uid.isEmpty()) {
            return;
        }
        const QString uid = doc->sel_uid;
        QTimer::singleShot(0, dialog, [doc, uid, take_uid] {
            if (!bodies_of_feature(*doc->document, uid).isEmpty()) {
                take_uid(uid);
            }
        });
    });
    doc->construction_listener = take_uid;

    connect(list, &QListWidget::customContextMenuRequested, dialog, [list, state, show, draw](const QPoint &at) {
        if (list->selectedItems().isEmpty() && list->itemAt(at) != nullptr) {
            list->itemAt(at)->setSelected(true);
        }
        if (list->selectedItems().isEmpty()) {
            return;
        }
        QMenu menu(list);
        menu.addAction(QCoreApplication::translate("cadcat", "Remove", "list"));
        if (menu.exec(list->viewport()->mapToGlobal(at)) == nullptr) {
            return;
        }
        for (int row = list->count() - 1; row >= 0; --row) {
            if (list->item(row)->isSelected()) {
                state->items.erase(state->items.begin() + row);
            }
        }
        show();
        draw();
    });
    for (QCheckBox *option : {tangency, connexity, manifold, simplify}) {
        connect(option, &QCheckBox::toggled, dialog, draw);
    }
    connect(merge, &QDoubleSpinBox::valueChanged, dialog, draw);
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
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Join added") : QCoreApplication::translate("cadcat", "Join edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [doc, viewer, dialog, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        // A closed panel hears no more clicks: a pick would take its committed step back as if it were the preview.
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        doc->construction_listener = nullptr;
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            state->curves = def.value(QStringLiteral("type")).toString() == QLatin1String("join_curve");
            state->made = edit_uid;
            for (const QJsonValue &value : def.value(QStringLiteral("elements")).toArray()) {
                state->items.push_back(JoinItem{value.toObject(), label_of(value.toObject())});
            }
            const QSignalBlocker one(tangency), two(connexity), three(manifold), four(simplify), five(merge);
            tangency->setChecked(def.value(QStringLiteral("check_tangency")).toBool(false));
            connexity->setChecked(def.value(QStringLiteral("check_connexity")).toBool(true));
            manifold->setChecked(def.value(QStringLiteral("check_manifold")).toBool(true));
            simplify->setChecked(def.value(QStringLiteral("simplify")).toBool(false));
            if (def.value(QStringLiteral("merge")).toDouble(0.0) > 0.0) {
                merge->setValue(def.value(QStringLiteral("merge")).toDouble());
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    say(QCoreApplication::translate("cadcat", "Click the elements to join; click one again to take it out"), false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Join: click faces, surfaces, curves or edges"));
}

} // namespace cadcat
