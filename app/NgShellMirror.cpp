// SPDX-License-Identifier: MIT
//
// The classic Mirror Definition for solids: the mirroring element (a plane or a flat face) and what is mirrored: the current solid
// (the work object's body, or the part's only one) or features picked in the tree or by one of their faces (Pads, Pockets,
// Holes, ... with their fillets and chamfers). The copy is drawn by Preview and OK. A mirrored solid is joined to its original
// where they touch; where they do not, the kernel makes a body of its own. Surfaces and curves are mirrored by Symmetry.
// Kernel: `mirror` (core/model/src/features/mirror.rs).

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QShortcut>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class MirrorFilter : public QObject {
public:
    MirrorFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::MouseButtonPress) {
            action_();
        }
        return false;
    }

private:
    std::function<void()> action_;
};

struct MirrorObject {
    bool feature = false;   // a feature, else a solid body
    QString uid;
    QString label;
};

// The features the kernel can repeat (fillets and chamfers only together with the feature they round).
bool mirrors(const QString &type) {
    static const QStringList types = {QStringLiteral("extrude"), QStringLiteral("hole"), QStringLiteral("revolve"), QStringLiteral("rib"),
                                      QStringLiteral("web"), QStringLiteral("sweep"), QStringLiteral("loft"), QStringLiteral("fillet"),
                                      QStringLiteral("chamfer"), QStringLiteral("rectangular_pattern"), QStringLiteral("circular_pattern"),
                                      QStringLiteral("mirror")};
    return types.contains(type);
}

QString kernel_words(const char *what) {
    const QString text = QString::fromStdString(what);
    const int placed = text.indexOf(QLatin1String("\n[placed:"));
    return placed >= 0 ? text.left(placed) : text;
}

} // namespace

void NgShell::mirror_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    close_form();   // a form before this one takes its preview back first

    struct State {
        QJsonValue plane;
        QString plane_label;
        std::vector<MirrorObject> objects;
        bool current_solid = false;   // the object is the one offered, not one the user picked
        bool object_field = false;    // which field takes a click on a face
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        bool replaying = false;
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
            return feature_of(uid.section(QLatin1Char('.'), 0, 0)).value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };
    const auto type_of = [feature_of](const QString &uid) {
        try {
            return feature_of(uid).value(QStringLiteral("def")).toObject().value(QStringLiteral("type")).toString();
        } catch (const KernelError &) {
            return QString();
        }
    };
    const auto solids = [query] {
        QStringList found;
        for (const QJsonValue &value : query(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            if (value.toObject().value(QStringLiteral("kind")).toString() == QLatin1String("solid")) {
                found << value.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        return found;
    };
    const auto body_of = [doc](const MirrorObject &object) -> QString {
        if (!object.feature) {
            return object.uid;
        }
        const QString known = doc->feature_body.value(object.uid);
        return known.isEmpty() ? bodies_of_feature(*doc->document, object.uid).value(0) : known;
    };

    // ---- The dialog, as classic CAD lays it out
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Mirror Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QListWidget[active=\"true\"] { border: 2px solid #3b78d8; }"));
    dialog->setMinimumWidth(300);
    auto *layout = new QVBoxLayout(dialog);
    dialog->setProperty("previews_in_document", true);
    auto *heading = new QLabel(dialog->windowTitle(), dialog);
    heading->setStyleSheet(QStringLiteral("font-weight: 600;"));
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *plane = new QLineEdit(dialog);
    plane->setReadOnly(true);
    plane->setObjectName(QStringLiteral("plane"));
    plane->setPlaceholderText(QCoreApplication::translate("cadcat", "Plane or flat face"));
    form->addRow(QCoreApplication::translate("cadcat", "Mirroring element:"), plane);
    auto *objects = new QListWidget(dialog);
    objects->setMaximumHeight(64);
    objects->setSelectionMode(QAbstractItemView::ExtendedSelection);
    form->addRow(QCoreApplication::translate("cadcat", "Object to mirror:"), objects);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };
    auto *ok = button(QCoreApplication::translate("cadcat", "OK"));
    ok->setDefault(true);
    ok->setObjectName(QStringLiteral("form_ok"));
    auto *cancel = button(QCoreApplication::translate("cadcat", "Cancel"));
    auto *preview = button(QCoreApplication::translate("cadcat", "Preview"));
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);
    layout->addStretch();   // in the panel on the right the form stays at the top

    const auto say = [status](const QString &text) {
        status->setStyleSheet(QString());
        status->setText(text);
    };
    const auto complain = [status](const QString &text) {
        status->setStyleSheet(QStringLiteral("color: #b00020;"));
        status->setText(text);
    };
    const auto set_active = [state, plane, objects, viewer](bool object_field) {
        state->object_field = object_field;
        viewer->set_plane_hover(!object_field);   // a base plane is taken over the edges of the body
        const auto mark = [](QWidget *widget, bool active) {
            widget->setProperty("active", active);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
        };
        mark(plane, !object_field);
        mark(objects, object_field);
    };
    plane->installEventFilter(new MirrorFilter(dialog, [set_active] { set_active(false); }));
    objects->viewport()->installEventFilter(new MirrorFilter(dialog, [set_active] { set_active(true); }));

    // What the form holds stays lit: the mirroring face or plane and the faces of the chosen features.
    const auto light = [state, query, body_of, viewer] {
        QJsonArray held{state->plane};
        try {
            for (const MirrorObject &object : state->objects) {
                if (!object.feature) {
                    continue;
                }
                const QString body = body_of(object);
                QJsonArray faces;
                for (const QJsonValue &face : query(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body)).array()) {
                    const QString name = face.toObject().value(QStringLiteral("names")).toArray().at(0).toString();
                    if (name.startsWith(object.uid + QLatin1Char(':'))) {
                        faces.append(name);
                    }
                }
                held.append(QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("faces"), faces}});
            }
        } catch (const KernelError &) {
        }
        viewer->set_held(held);
    };
    const auto show = [state, plane, objects] {
        plane->setText(state->plane_label);
        objects->clear();
        for (const MirrorObject &object : state->objects) {
            objects->addItem(object.label);
        }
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
        refresh_document(*doc, false);
    };
    // The mirror's command as the dialog stands.
    const auto command_of = [state, edit_uid]() -> QJsonObject {
        const bool features = !state->objects.empty() && state->objects.front().feature;
        QJsonArray list;
        for (const MirrorObject &object : state->objects) {
            list.append(object.uid);
        }
        const QString key = features ? QStringLiteral("features") : QStringLiteral("bodies");
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("mirror")},
                        {QStringLiteral("objects"), QJsonObject{{QStringLiteral("type"), key}, {key, list}}},
                        {QStringLiteral("plane"), state->plane}};
        if (!features) {
            def.insert(QStringLiteral("combine"), true);
        }
        return edit_uid.isEmpty() ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                  : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
    };
    // "" when it worked, else what to say; the document holds the mirror afterwards.
    const auto apply = [this, doc, state, alive, take_back, command_of, light]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->plane.isNull() || state->plane.isUndefined() || state->objects.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the mirroring element and the object");
        }
        light();   // before the command: the faces are looked up in the shape as it stands
        try {
            // Tried first without touching the document: a refused mirror leaves nothing in Undo or Redo.
            const QString refused = QJsonDocument::fromJson(QByteArray::fromStdString(
                                        doc->document->preview(QJsonDocument(command_of()).toJson(QJsonDocument::Compact).toStdString())))
                                        .object().value(QStringLiteral("error")).toString();
            if (!refused.isEmpty()) {
                return refused;
            }
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command_of()).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            state->preview = true;
            const QString uid = answer.value(QStringLiteral("uid")).toString();
            state->made = uid.isEmpty() ? state->made : uid;
            const QString failed = answer.value(QStringLiteral("error")).toString();
            if (!failed.isEmpty()) {
                take_back();
                return failed;
            }
            state->dirty = false;
            refresh_document(*doc, false);
            light();
        } catch (const KernelError &error) {
            return kernel_words(error.what());
        }
        return QString();
    };
    const auto changed = [state, take_back, show, light, status] {
        if (state->replaying) {
            return;
        }
        state->dirty = true;
        take_back();
        status->clear();
        show();
        light();
    };

    // ---- What is picked
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made;
    };
    const auto take_plane = [state, changed](const QJsonValue &value, const QString &label) {
        state->plane = value;
        state->plane_label = label;
        changed();
    };
    const auto take_object = [state, take_back, changed, say](bool feature, const QString &uid, const QString &label) {
        take_back();
        const auto held = std::find_if(state->objects.begin(), state->objects.end(), [&uid](const MirrorObject &o) { return o.uid == uid; });
        if (state->current_solid) {
            state->objects.clear();   // what the user picks replaces the solid offered
            state->current_solid = false;
            state->objects.push_back(MirrorObject{feature, uid, label});
        } else if (held != state->objects.end()) {
            if (state->replaying) {
                return;
            }
            state->objects.erase(held);
        } else if (!state->objects.empty() && state->objects.front().feature != feature) {
            say(QCoreApplication::translate("cadcat", "Solids or features: one kind at a time"));
            return;
        } else {
            state->objects.push_back(MirrorObject{feature, uid, label});
        }
        changed();
    };
    // A row of the tree, a datum clicked in the view, or what was selected before the command.
    const auto take_uid = [state, name_of, type_of, query, own, solids, take_plane, take_object, say](const QString &given) {
        const QString uid = given == QLatin1String("zx") ? QStringLiteral("xz") : given;
        if (own(uid)) {
            return;
        }
        if (uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("xz")) {
            take_plane(uid, QCoreApplication::translate("cadcat", "%1 plane").arg(uid == QLatin1String("xz") ? QStringLiteral("zx") : uid));
            return;
        }
        try {
            if (uid.contains(QLatin1Char('.'))) {
                if (solids().contains(uid)) {
                    take_object(false, uid, name_of(uid));
                }
                return;
            }
            if (mirrors(type_of(uid))) {
                take_object(true, uid, name_of(uid));
                return;
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            if (datum.value(QStringLiteral("type")).toString() == QLatin1String("plane")) {
                take_plane(uid, datum.value(QStringLiteral("name")).toString(name_of(uid)));
                return;
            }
        } catch (const KernelError &) {
        }
        say(QCoreApplication::translate("cadcat", "Pick a plane, a flat face or a feature to mirror"));
    };
    const auto take_pick = [state, query, own, name_of, type_of, solids, take_plane, take_object, say](const NgViewer::PickedName &pick) {
        if (own(pick.body)) {
            return;
        }
        try {
            if (state->object_field) {
                // A face of a Pad, a Pocket or a Hole stands for that feature, anything else for its solid.
                const QString feature = pick.kind == QLatin1String("face") ? NgViewer::feature_of_names(pick.all_names) : QString();
                if (!feature.isEmpty() && mirrors(type_of(feature))) {
                    take_object(true, feature, name_of(feature));
                } else if (solids().contains(pick.body)) {
                    take_object(false, pick.body, name_of(pick.body));
                } else {
                    say(QCoreApplication::translate("cadcat", "Surfaces and curves are mirrored by Symmetry"));
                }
                return;
            }
            if (pick.kind == QLatin1String("face")) {
                for (const QJsonValue &face : query(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(pick.body)).array()) {
                    if (face.toObject().value(QStringLiteral("names")).toArray().contains(pick.name)
                        && face.toObject().value(QStringLiteral("surface")).toString() == QLatin1String("plane")) {
                        take_plane(QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("face"), pick.name}},
                                   QStringLiteral("%1\\Face").arg(name_of(pick.body)));
                        return;
                    }
                }
            }
            say(QCoreApplication::translate("cadcat", "Pick a plane or a flat face"));
        } catch (const KernelError &error) {
            say(kernel_words(error.what()));
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_pick](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty()) {
            take_pick(names.back());
        }
    });
    doc->plane_listener = take_uid;
    doc->construction_listener = take_uid;
    // A body's row of the tree (PartBody, Body.2): the whole solid is mirrored.
    const auto take_row_body = [solids, take_object, name_of] {
        return [solids, take_object, name_of](const QString &uid) {
            try {
                if (solids().contains(uid)) {
                    take_object(false, uid, name_of(uid));
                }
            } catch (const KernelError &) {
            }
        };
    }();
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_row_body](const QModelIndex &) {
        if (doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body")) {
            QTimer::singleShot(0, dialog, [take_row_body, uid = doc->sel_uid] { take_row_body(uid); });
        }
    });
    doc->feature_listener = [type_of, take_uid](const QString &uid) {
        if (mirrors(type_of(uid))) {
            take_uid(uid);   // a feature's row of the tree; planes come through the other listeners
        }
    };

    auto *remove_key = new QShortcut(QKeySequence(Qt::Key_Delete), objects);
    remove_key->setContext(Qt::WidgetShortcut);
    connect(remove_key, &QShortcut::activated, dialog, [state, objects, take_back, changed] {
        QList<int> rows;
        for (const QModelIndex &index : objects->selectionModel()->selectedRows()) {
            rows << index.row();
        }
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        take_back();
        for (const int row : std::as_const(rows)) {
            if (row >= 0 && static_cast<size_t>(row) < state->objects.size()) {
                state->objects.erase(state->objects.begin() + row);
                state->current_solid = false;
            }
        }
        changed();
    });

    connect(preview, &QPushButton::clicked, dialog, [apply, complain, status] {
        status->clear();
        if (const QString error = apply(); !error.isEmpty()) {
            complain(error);
        }
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, complain, alive, edit_uid, body_of] {
        if (state->dirty || !state->preview) {
            if (const QString error = apply(); !error.isEmpty()) {
                complain(error);
                return;
            }
        }
        state->committed = true;
        if (alive() && edit_uid.isEmpty()) {
            const QString object_body = body_of(state->objects.front());
            into_last_step(*doc, [this, doc, state, object_body] {
                doc->work_body = object_body;
                doc->feature_body.insert(state->made, object_body);   // the tree shows it there
                QJsonObject sets = geo_sets(*doc);
                if (!sets.value(QStringLiteral("active")).toString().isEmpty()) {
                    sets.insert(QStringLiteral("active"), QString());
                    write_geo_sets(*doc, sets);
                }
            });
        }
        if (alive()) {
            // what the program writes beside the design belongs to the command's Undo step
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Mirror added") : QCoreApplication::translate("cadcat", "Mirror edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [dialog, doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        // A closed form hears no more clicks, even before it is deleted: its take-back would undo somebody else's step.
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        viewer->set_plane_hover(false);
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        doc->feature_listener = nullptr;
        viewer->set_held(QJsonValue());
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });

    // ---- What the dialog opens on
    viewer->set_chain_picking(false);
    set_active(false);
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            const QJsonObject held = def.value(QStringLiteral("objects")).toObject();
            for (const QJsonValue &item : held.value(QStringLiteral("features")).toArray()) {
                state->objects.push_back(MirrorObject{true, item.toString(), name_of(item.toString())});
            }
            for (const QJsonValue &item : held.value(QStringLiteral("bodies")).toArray()) {
                state->objects.push_back(MirrorObject{false, item.toString(), QCoreApplication::translate("cadcat", "Current Solid")});
            }
            state->plane = def.value(QStringLiteral("plane"));
            const QString text = state->plane.toString();
            state->plane_label = state->plane.isObject() ? QStringLiteral("%1\\Face").arg(name_of(state->plane.toObject().value(QStringLiteral("body")).toString()))
                                 : text == QLatin1String("xz") ? QStringLiteral("zx plane")
                                 : text == QLatin1String("xy") || text == QLatin1String("yz") ? text + QStringLiteral(" plane")
                                                                                              : name_of(text);
            state->made = edit_uid;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        state->replaying = true;
        replay_preselection(*doc, held_at_start);
        if (state->objects.empty()) {
            // The classic "Current Solid": the work object's solid, else the part's only one
            const QStringList found = solids();
            const QString current = found.contains(doc->work_body) ? doc->work_body : found.size() == 1 ? found.first() : QString();
            if (!current.isEmpty()) {
                state->objects.push_back(MirrorObject{false, current, QCoreApplication::translate("cadcat", "Current Solid")});
                state->current_solid = true;
            }
        }
        state->replaying = false;
        show();
        light();
        if (state->objects.empty()) {
            set_active(true);
        }
    }
    dock_form(dialog);   // not modal: the plane and the features are clicked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Mirror: pick the plane or flat face; for features click the object field first"));
}

// Diagnostics (CADCAT_DEBUG_MIRROR=<log file>): runs the Mirror window on the opened part. CADCAT_DEBUG_MIRROR_SPEC:
// JSON {"features": [names clicked in the tree with the window open], "plane": "yz", "preselect": name of a tree row selected before the
// command, "face": {"body", "face"} clicked as the mirroring element}; no features: the current solid.
void NgShell::debug_mirror() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_MIRROR"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_MIRROR_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto features = [ask] { return ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray(); };
    const auto state_of = [&](const QString &when) {
        double volume = 0.0;
        const QJsonArray bodies = ask(QStringLiteral(R"({"query":"bodies","properties":true})")).array();
        for (const QJsonValue &body : bodies) {
            volume += body.toObject().value(QStringLiteral("volume")).toDouble();
        }
        say(QStringLiteral("%1: volume %2, %3 bodies, %4 features, undo depth %5")
                .arg(when)
                .arg(volume, 0, 'f', 1)
                .arg(bodies.size())
                .arg(features().size())
                .arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Mirror Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto shown = [&] {
        if (QDialog *dialog = window()) {
            QStringList out{dialog->findChild<QLineEdit *>(QStringLiteral("plane"))->text()};
            QListWidget *list = dialog->findChild<QListWidget *>();
            for (int i = 0; i < list->count(); ++i) {
                out << list->item(i)->text();
            }
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (!label->styleSheet().isEmpty()) {
                    out << QStringLiteral("ERROR ") + label->text();
                }
            }
            say(QStringLiteral("window: %1").arg(out.join(QStringLiteral(" | "))));
        }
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
    // The features named by the spec are selected the way a tree row is, one by one into the open window.
    const auto open = [&](const QString &edit_uid) {
        if (edit_uid.isEmpty() && spec.contains(QStringLiteral("preselect"))) {
            for (const QJsonValue &feature : features()) {
                if (feature.toObject().value(QStringLiteral("name")).toString() == spec.value(QStringLiteral("preselect")).toString()) {
                    doc->viewer->drop_picks();
                    doc->sel_kind = QStringLiteral("feature");
                    doc->sel_uid = feature.toObject().value(QStringLiteral("uid")).toString();
                }
            }
        }
        mirror_dialog(*doc, edit_uid);
        if (window() == nullptr || !edit_uid.isEmpty()) {
            return;
        }
        for (const QJsonValue &name : spec.value(QStringLiteral("features")).toArray()) {
            for (const QJsonValue &feature : features()) {
                if (feature.toObject().value(QStringLiteral("name")).toString() == name.toString() && doc->feature_listener) {
                    doc->feature_listener(feature.toObject().value(QStringLiteral("uid")).toString());
                }
            }
        }
        if (spec.contains(QStringLiteral("face"))) {
            NgViewer::PickedName pick;
            pick.body = spec.value(QStringLiteral("face")).toObject().value(QStringLiteral("body")).toString();
            pick.kind = QStringLiteral("face");
            pick.name = spec.value(QStringLiteral("face")).toObject().value(QStringLiteral("face")).toString();
            doc->viewer->replay(pick);
        } else if (doc->plane_listener) {
            doc->plane_listener(spec.value(QStringLiteral("plane")).toString(QStringLiteral("yz")));
        }
    };
    state_of(QStringLiteral("start"));
    open(QString());
    shown();
    press(QStringLiteral("Preview"));
    state_of(QStringLiteral("preview"));
    press(QStringLiteral("Cancel"));
    state_of(QStringLiteral("cancelled"));
    open(QString());
    press(QStringLiteral("Preview"));
    press(QStringLiteral("OK"));
    shown();
    state_of(QStringLiteral("made"));
    doc->document->command(R"({"cmd":"undo"})");
    state_of(QStringLiteral("undone"));
    doc->document->command(R"({"cmd":"redo"})");
    refresh_document(*doc, false);
    state_of(QStringLiteral("redone"));
    const QString last = features().last().toObject().value(QStringLiteral("uid")).toString();
    const auto def = [&] {
        return QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(last)).object().value(QStringLiteral("def")).toObject())
                                     .toJson(QJsonDocument::Compact));
    };
    say(QStringLiteral("def: %1").arg(def()));
    open(last);
    shown();
    press(QStringLiteral("OK"));
    say(QStringLiteral("def after edit: %1").arg(def()));
    state_of(QStringLiteral("edited"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MIRROR_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_MIRROR_SHOT"));
    }
    refresh_document(*doc, false);
    rebuild_tree(*doc);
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
