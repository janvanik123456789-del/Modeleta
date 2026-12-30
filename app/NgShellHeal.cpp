// SPDX-License-Identifier: MIT
//
// The classic Healing Definition: faces (a click on a face) and whole surfaces (the tree) made one surface with the gaps between them
// closed. A click on an element already in the list takes it out; the list's context menu removes too. The merging distance says which
// gaps are closed, the distance objective how much of a gap may stay. The healed whole surfaces are hidden; a body whose faces were
// taken stays. The kernel's feature is `heal` (core/model/src/features/heal.rs). Tangency and sharpness are not made.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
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

struct HealItem {
    QJsonObject element;   // what the kernel takes
    QString label;
};

} // namespace

void NgShell::heal_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }

    struct State {
        std::vector<HealItem> items;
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
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };
    const auto label_of = [feature_of](const QJsonObject &element) {
        const QString body = element.value(QStringLiteral("body")).toString();
        QString owner = body.section(QLatin1Char('.'), 0, 0);
        try {
            owner = feature_of(owner).value(QStringLiteral("name")).toString(owner);
        } catch (const KernelError &) {
        }
        return element.contains(QStringLiteral("face"))
                   ? QCoreApplication::translate("cadcat", "%1\\Face %2").arg(owner, element.value(QStringLiteral("face")).toString().section(QLatin1Char(':'), 1))
                   : owner;
    };

    auto *dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("heal_panel"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Healing Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QListWidget, QGroupBox, QPushButton, QDoubleSpinBox { font-size: 8pt; }"
                                         "QDoubleSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(260);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *group = new QGroupBox(QCoreApplication::translate("cadcat", "Elements To Heal"), dialog);
    auto *inside = new QVBoxLayout(group);
    inside->setContentsMargins(6, 4, 6, 4);
    auto *list = new QListWidget(group);
    list->setMinimumHeight(70);
    list->setMaximumHeight(130);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    inside->addWidget(list);
    layout->addWidget(group);

    auto *parameters = new QGroupBox(QCoreApplication::translate("cadcat", "Parameters"), dialog);
    auto *form = new QFormLayout(parameters);
    form->setContentsMargins(6, 4, 6, 4);
    const auto distance = [parameters](double value, double top) {
        auto *made = new QDoubleSpinBox(parameters);
        made->setRange(0.001, top);
        made->setDecimals(3);
        made->setSingleStep(0.001);
        made->setValue(value);
        made->setSuffix(QStringLiteral(" mm"));
        made->setKeyboardTracking(false);
        return made;
    };
    auto *merge = distance(0.001, 100.0);
    auto *objective = distance(0.001, 100.0);
    form->addRow(QCoreApplication::translate("cadcat", "Merging distance:"), merge);
    form->addRow(QCoreApplication::translate("cadcat", "Distance objective:"), objective);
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
        for (const HealItem &item : state->items) {
            list->addItem(item.label);
        }
    };
    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive, depth_now] {
        if (state->depth < 0 || !alive()) {
            return;
        }
        try {
            for (int guard = 0; guard < 12 && depth_now() > state->depth; ++guard) {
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
    // Makes the healing: "" when it worked, else what to say. A preview is taken back first.
    const auto make = [this, doc, state, alive, take_back, depth_now, send, merge, objective, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->items.empty()) {
            return QCoreApplication::translate("cadcat", "Click the surfaces to heal");
        }
        QJsonArray elements;
        for (const HealItem &item : state->items) {
            elements.append(item.element);
        }
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("heal")}, {QStringLiteral("elements"), elements},
                              {QStringLiteral("merge"), merge->value()}, {QStringLiteral("objective"), objective->value()}};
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
        // surfaces healed whole go out of the picture
        for (const HealItem &item : state->items) {
            if (!item.element.contains(QStringLiteral("face"))) {
                QString unused;
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), item.element.value(QStringLiteral("body"))},
                                 {QStringLiteral("visible"), false}}, unused);
            }
        }
        if (final) {
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Healing")}})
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
        say(state->items.empty() ? QCoreApplication::translate("cadcat", "Click the surfaces to heal") : error, !state->items.empty() && !error.isEmpty());
    };

    // A click on an element: into the list, or out of it when it is there.
    const auto toggle = [state, show, draw, label_of](const QJsonObject &element) {
        const auto held = std::find_if(state->items.begin(), state->items.end(), [&element](const HealItem &item) { return item.element == element; });
        if (held != state->items.end()) {
            state->items.erase(held);
        } else {
            state->items.push_back(HealItem{element, label_of(element)});
        }
        show();
        draw();
    };
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made;
    };
    const auto take_uid = [doc, own, toggle](const QString &uid) {
        if (own(uid) || !uid.startsWith(QLatin1Char('F')) || uid.contains(QLatin1Char(':'))) {
            return;
        }
        try {
            for (const QString &body : bodies_of_feature(*doc->document, uid)) {
                toggle(QJsonObject{{QStringLiteral("body"), body}});
            }
        } catch (const KernelError &) {
        }
    };
    const auto take_picks = [viewer, state, own, toggle] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || names.back().kind != QLatin1String("face") || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        // a face of a surface already taken whole takes that surface out
        const QJsonObject whole{{QStringLiteral("body"), last.body}};
        const bool held = std::any_of(state->items.begin(), state->items.end(), [&whole](const HealItem &item) { return item.element == whole; });
        toggle(held ? whole : QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("face"), last.name}});
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_uid, toggle](const QModelIndex &) {
        if (doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body")) {
            QTimer::singleShot(0, dialog, [toggle, uid = doc->sel_uid] { toggle(QJsonObject{{QStringLiteral("body"), uid}}); });
            return;
        }
        if (doc->sel_kind != QLatin1String("feature") || doc->sel_uid.isEmpty()) {
            return;
        }
        const QString uid = doc->sel_uid;
        QTimer::singleShot(0, dialog, [uid, take_uid] { take_uid(uid); });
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
    connect(merge, &QDoubleSpinBox::valueChanged, dialog, draw);
    connect(objective, &QDoubleSpinBox::valueChanged, dialog, draw);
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
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Healing added") : QCoreApplication::translate("cadcat", "Healing edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [doc, viewer, dialog, state, alive, take_back] {
        if (!alive()) {
            return;
        }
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
            state->made = edit_uid;
            for (const QJsonValue &value : def.value(QStringLiteral("elements")).toArray()) {
                state->items.push_back(HealItem{value.toObject(), label_of(value.toObject())});
            }
            const QSignalBlocker one(merge), two(objective);
            merge->setValue(def.value(QStringLiteral("merge")).toDouble(0.001));
            objective->setValue(def.value(QStringLiteral("objective")).toDouble(0.001));
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    say(QCoreApplication::translate("cadcat", "Click the surfaces to heal; click one again to take it out"), false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Healing: click faces or surfaces"));
}

} // namespace cadcat
