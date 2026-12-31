// SPDX-License-Identifier: MIT
//
// The classic Projection Definition (Surface > Projection), along a direction only (the user's wish): Projected - a sketch, a line,
// a curve or an edge -, Support - a surface, a solid or a plane -, Direction - a plane (its normal), a line, an axis, a straight
// edge, a flat face, or X Y Z (of an axis system clicked before, else of the part). The kernel's feature is `project_curve`
// (core/model/src/features/project_curve.rs). Points are not projected.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QComboBox>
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
#include <QPushButton>
#include <QStandardItemModel>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class ProjectFieldClickFilter : public QObject {
public:
    ProjectFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

} // namespace

void NgShell::project_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QStringList rows_at_start = edit_uid.isEmpty() ? tree_features(*doc) : QStringList();
    const QString row_at_start = edit_uid.isEmpty() && doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    enum Field { FIELD_WHAT, FIELD_ONTO, FIELD_ALONG, FieldCount };
    // What a field holds. Projected: {"sketch": uid} | {"curve": uid} | {"edge": {...}}; Support: {"body"} | {"plane"};
    // Direction: {"reference": the kernel's reference}.
    struct Element {
        QJsonObject value;
        QString label;
        bool empty() const { return value.isEmpty(); }
    };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;   // what is projected
        QString frame;   // an axis system clicked for the direction: X Y Z are its axes
        QString made;
        bool preview = false;
        bool dirty = true;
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

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("project_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Projection Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QComboBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit, QComboBox { min-height: 17px; max-height: 17px; }"
                                         "QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 24px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    auto *type = new QComboBox(dialog);
    type->addItems({QCoreApplication::translate("cadcat", "Along a direction"), QCoreApplication::translate("cadcat", "Normal")});
    if (auto *model = qobject_cast<QStandardItemModel *>(type->model())) {
        model->item(1)->setEnabled(false);
    }
    form->addRow(QCoreApplication::translate("cadcat", "Projection type:"), type);
    type->setProperty(kUnmadeProperty, true);   // only along a direction is made
    std::array<QLineEdit *, FieldCount> edits{};
    const auto make_field = [dialog, &edits, form](Field which, const QString &name, const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        edits[which] = edit;
        form->addRow(name, edit);
    };
    make_field(FIELD_WHAT, QCoreApplication::translate("cadcat", "Projected:"), QCoreApplication::translate("cadcat", "a sketch, a line, a curve or an edge"));
    make_field(FIELD_ONTO, QCoreApplication::translate("cadcat", "Support:"), QCoreApplication::translate("cadcat", "a surface, a solid or a plane"));
    make_field(FIELD_ALONG, QCoreApplication::translate("cadcat", "Direction:"), QCoreApplication::translate("cadcat", "a plane, a line or an axis"));
    auto *axes = new QHBoxLayout;
    std::array<QPushButton *, 3> axis_buttons{};
    for (int k = 0; k < 3; ++k) {
        axis_buttons[size_t(k)] = new QPushButton(QString(QLatin1Char("XYZ"[k])), dialog);
        axis_buttons[size_t(k)]->setAutoDefault(false);
        axis_buttons[size_t(k)]->setToolTip(QCoreApplication::translate("cadcat", "The direction is an axis: of the axis system clicked, else of the part"));
        axes->addWidget(axis_buttons[size_t(k)]);
    }
    axes->addStretch();
    form->addRow(QString(), axes);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show = [state, edits] {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new ProjectFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    set_active(FIELD_WHAT);
    // An element into a field; the next empty one becomes active.
    const auto put = [state, show, set_active, status](int which, const QJsonObject &value, const QString &label) {
        state->field[which] = Element{value, label};
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
        show();
        for (int step = 1; step < FieldCount; ++step) {
            const int next = (which + step) % FieldCount;
            if (state->field[next].empty()) {
                set_active(next);
                return;
            }
        }
        set_active(which);
    };
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && (uid.section(QLatin1Char(':'), 0, 0) == state->made || uid.section(QLatin1Char('.'), 0, 0) == state->made);
    };
    // A sketch is always what is projected.
    const auto take_sketch = [query, put, name_of](const QString &uid) {
        put(FIELD_WHAT, QJsonObject{{QStringLiteral("sketch"), uid}}, name_of(uid));
    };
    // A feature or a datum, for the active field.
    const auto take_uid = [doc, state, query, feature_of, own, put, name_of, take_sketch, status](const QString &uid) {
        if (uid.isEmpty() || own(uid)) {
            return;
        }
        const int which = state->active;
        try {
            const bool feature = uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'));
            const QString kind = feature ? feature_of(uid).value(QStringLiteral("type")).toString() : QString();
            if (kind == QLatin1String("sketch")) {
                take_sketch(uid);
                return;
            }
            if (which == FIELD_WHAT && (kind == QLatin1String("line") || is_feature_curve(kind))) {
                put(FIELD_WHAT, QJsonObject{{QStringLiteral("curve"), uid}}, name_of(uid));
                return;
            }
            if (kind == QLatin1String("coordinate_system")) {
                state->frame = uid;
                status->setStyleSheet(QString());
                status->setText(QCoreApplication::translate("cadcat", "%1: press X, Y or Z for its axis").arg(name_of(uid)));
                return;
            }
            if (which == FIELD_ONTO && feature) {
                const QStringList bodies = bodies_of_feature(*doc->document, uid);
                if (!bodies.isEmpty()) {
                    put(FIELD_ONTO, QJsonObject{{QStringLiteral("body"), bodies.first()}}, name_of(uid));
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString datum_type = datum.value(QStringLiteral("type")).toString();
            const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx");
            const QString label = origin ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid) : datum.value(QStringLiteral("name")).toString(feature ? name_of(uid) : uid);
            if (which == FIELD_ONTO && datum_type == QLatin1String("plane")) {
                put(FIELD_ONTO, QJsonObject{{QStringLiteral("plane"), uid}}, label);
            } else if (which == FIELD_ALONG && (datum_type == QLatin1String("plane") || datum_type == QLatin1String("axis"))) {
                put(FIELD_ALONG, QJsonObject{{QStringLiteral("reference"), uid}}, label);
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    doc->sketch_listener = take_sketch;
    doc->plane_listener = take_uid;
    doc->construction_listener = take_uid;
    // A face or an edge picked in the view.
    const auto take_pick = [state, own, put, name_of, doc](const NgViewer::PickedName &pick) {
        if (own(pick.body)) {
            return;
        }
        const QString owner = name_of(pick.body.section(QLatin1Char('.'), 0, 0));
        if (pick.kind == QLatin1String("face")) {
            if (state->active == FIELD_ALONG) {
                put(FIELD_ALONG, QJsonObject{{QStringLiteral("reference"), QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("face"), pick.name}}}},
                    QStringLiteral("%1\\Face").arg(owner));
            } else {
                put(FIELD_ONTO, QJsonObject{{QStringLiteral("body"), pick.body}}, owner);
            }
        } else if (pick.kind == QLatin1String("edge") || pick.kind == QLatin1String("free_edge")) {
            // a surface's boundary edge has no name: it is held by the point it was picked at
            QJsonObject edge{{QStringLiteral("body"), pick.body},
                             {QStringLiteral("near"), QJsonArray{pick.middle[0], pick.middle[1], pick.middle[2]}}};
            if (pick.kind == QLatin1String("edge") && !pick.name.isEmpty()) {
                edge.insert(QStringLiteral("edge"), pick.name);
            }
            if (state->active != FIELD_ALONG) {
                put(FIELD_WHAT, QJsonObject{{QStringLiteral("edge"), edge}}, QStringLiteral("%1\\Edge").arg(owner));
            } else if (edge.contains(QStringLiteral("edge"))) {
                put(FIELD_ALONG, QJsonObject{{QStringLiteral("reference"), doc->document->edge_reference(pick.body, pick.name, pick.ends)}}, QStringLiteral("%1\\Edge").arg(owner));
            }
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_pick](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names(true);
        if (!names.empty()) {
            take_pick(names.back());
        }
    });
    // A surface clicked in the tree, while the Support field is the active one.
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, state, dialog, take_uid](const QModelIndex &) {
        // the window's own handler, connected before this one, has noted what the row is; after the click is over
        if (state->active == FIELD_ONTO && doc->sel_kind == QLatin1String("feature")) {
            QTimer::singleShot(0, dialog, [state, take_uid, uid = doc->sel_uid] {
                if (state->active == FIELD_ONTO && uid.startsWith(QLatin1Char('F'))) {
                    take_uid(uid);
                }
            });
        }
    });
    for (int k = 0; k < 3; ++k) {
        connect(axis_buttons[size_t(k)], &QPushButton::clicked, dialog, [state, put, query, name_of, k] {
            QJsonArray direction{k == 0 ? 1 : 0, k == 1 ? 1 : 0, k == 2 ? 1 : 0};
            QString label = QCoreApplication::translate("cadcat", "%1 axis").arg(QLatin1Char("XYZ"[k]));
            if (!state->frame.isEmpty()) {
                try {
                    const QJsonObject frame = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(state->frame)).object();
                    const QJsonArray x = frame.value(QStringLiteral("x_axis")).toArray(), y = frame.value(QStringLiteral("y_axis")).toArray();
                    if (x.size() == 3 && y.size() == 3) {
                        const auto at = [](const QJsonArray &v, int i) { return v.at(i).toDouble(); };
                        direction = k == 0 ? x : k == 1 ? y : QJsonArray{at(x, 1) * at(y, 2) - at(x, 2) * at(y, 1), at(x, 2) * at(y, 0) - at(x, 0) * at(y, 2),
                                                                           at(x, 0) * at(y, 1) - at(x, 1) * at(y, 0)};
                        label = QStringLiteral("%1 %2").arg(name_of(state->frame), label);
                    }
                } catch (const KernelError &) {
                }
            }
            put(FIELD_ALONG, QJsonObject{{QStringLiteral("reference"), QJsonObject{{QStringLiteral("origin"), QJsonArray{0, 0, 0}}, {QStringLiteral("direction"), direction}}}}, label);
        });
    }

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
    // The curve as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, query]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->field[FIELD_WHAT].empty() || state->field[FIELD_ONTO].empty() || state->field[FIELD_ALONG].empty()) {
            return QCoreApplication::translate("cadcat", "Fill all three: what is projected, the support and the direction");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("project_curve")}, {QStringLiteral("support"), state->field[FIELD_ONTO].value},
                        {QStringLiteral("direction"), state->field[FIELD_ALONG].value.value(QStringLiteral("reference"))}};
        const QJsonObject &what = state->field[FIELD_WHAT].value;
        if (what.contains(QStringLiteral("sketch"))) {
            // the curves of the sketch (not its points, not its construction curves)
            const QString uid = what.value(QStringLiteral("sketch")).toString();
            QJsonArray curves;
            for (const QJsonValue &value : query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object().value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") && !entity.value(QStringLiteral("construction")).toBool(false)) {
                    curves.append(entity.value(QStringLiteral("id")).toString());
                }
            }
            if (curves.isEmpty()) {
                return QCoreApplication::translate("cadcat", "That sketch has no curves to project");
            }
            def.insert(QStringLiteral("sketch"), QJsonObject{{QStringLiteral("sketch"), uid}, {QStringLiteral("curves"), curves}});
        } else {
            const QString key = what.contains(QStringLiteral("curve")) ? QStringLiteral("curve") : QStringLiteral("edge");
            def.insert(key, what.value(key));
        }
        take_back();
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const auto before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed curve leaves nothing behind
                }
                rebuild_tree(*doc);
                refresh_document(*doc, false);
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
            }
            rebuild_tree(*doc);
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const auto placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto say = [status](const QString &error) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the curve as it would be") : error);
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, say] { say(apply()); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Projection added") : QCoreApplication::translate("cadcat", "Projection edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, viewer, state, alive, take_back, dialog] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        doc->sketch_listener = nullptr;
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            const auto body_name = [name_of](const QString &body) { return name_of(body.section(QLatin1Char('.'), 0, 0)); };
            const auto reference_name = [name_of, body_name](const QJsonValue &reference) {
                const QJsonObject object = reference.toObject();
                const QString text = reference.toString();
                if (object.contains(QStringLiteral("body"))) {
                    return body_name(object.value(QStringLiteral("body")).toString())
                           + (object.contains(QStringLiteral("face")) ? QStringLiteral("\\Face") : QStringLiteral("\\Edge"));
                }
                if (object.contains(QStringLiteral("direction"))) {
                    return QCoreApplication::translate("cadcat", "Axis");
                }
                if (text == QLatin1String("xy") || text == QLatin1String("yz") || text == QLatin1String("zx")) {
                    return text + QStringLiteral(" plane");
                }
                return text.startsWith(QLatin1Char('F')) ? name_of(text) : text;
            };
            if (def.contains(QStringLiteral("sketch"))) {
                const QString uid = def.value(QStringLiteral("sketch")).toObject().value(QStringLiteral("sketch")).toString();
                state->field[FIELD_WHAT] = Element{QJsonObject{{QStringLiteral("sketch"), uid}}, name_of(uid)};
            } else if (def.contains(QStringLiteral("curve"))) {
                const QString uid = def.value(QStringLiteral("curve")).toString();
                state->field[FIELD_WHAT] = Element{QJsonObject{{QStringLiteral("curve"), uid}}, name_of(uid)};
            } else {
                state->field[FIELD_WHAT] = Element{QJsonObject{{QStringLiteral("edge"), def.value(QStringLiteral("edge"))}},
                                                  reference_name(def.value(QStringLiteral("edge")))};
            }
            const QJsonObject support = def.value(QStringLiteral("support")).toObject();
            state->field[FIELD_ONTO] = Element{support, support.contains(QStringLiteral("body")) ? body_name(support.value(QStringLiteral("body")).toString())
                                                                                             : reference_name(support.value(QStringLiteral("plane")))};
            const QJsonValue direction = def.value(QStringLiteral("direction"));
            state->field[FIELD_ALONG] = Element{QJsonObject{{QStringLiteral("reference"), direction}}, reference_name(direction)};
            state->dirty = true;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        // Selected before the command: a sketch or a curve is projected, a surface after it is the support, a plane or a
        // line after that the direction (the fields move on by themselves).
        QStringList held = rows_at_start;
        if (held.isEmpty() && !row_at_start.isEmpty()) {
            held << row_at_start;
        }
        for (const QString &uid : held_at_start.constructions) {
            held << uid.section(QLatin1Char(':'), 0, 0);
        }
        held.removeDuplicates();
        const auto curve_first = [feature_of](const QString &uid) {
            try {
                const QString kind = feature_of(uid).value(QStringLiteral("type")).toString();
                return kind == QLatin1String("sketch") ? 0 : is_feature_curve(kind) || kind == QLatin1String("line") ? 1 : 2;
            } catch (const KernelError &) {
                return 3;
            }
        };
        std::stable_sort(held.begin(), held.end(), [curve_first](const QString &a, const QString &b) { return curve_first(a) < curve_first(b); });
        for (const QString &uid : held) {
            if (state->field[FIELD_WHAT].empty() || state->field[FIELD_ONTO].empty() || state->field[FIELD_ALONG].empty()) {
                take_uid(uid);
            }
        }
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            take_pick(pick);
        }
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Projection: click what is projected, the support, then the direction"));
}

// Diagnostics (CADCAT_DEBUG_PROJECT=<log file>): on the classic Intersection.stp - the profile edge of the second surface
// projected along the xy plane's normal onto the first must be the intersection curve -, then Undo, Redo, an edit, a
// sketch and a plane as the support.
void NgShell::debug_project() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_PROJECT"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto run = [doc, say](const QJsonObject &command) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            say(QStringLiteral("kernel: %1").arg(QString::fromStdString(error.what())));
            return QJsonObject();
        }
    };
    QStringList bodies;
    for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
        bodies << body.toObject().value(QStringLiteral("uid")).toString();
    }
    if (bodies.size() < 2) {
        say(QStringLiteral("two surfaces wanted"));
        QCoreApplication::exit(0);
        return;
    }
    const auto curves = [&](const QString &when) {
        QStringList out;
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
            const QJsonObject curve = value.toObject();
            const QJsonArray runs = curve.value(QStringLiteral("runs")).toArray();
            for (const QJsonValue &run_points : runs.isEmpty() ? QJsonArray{curve.value(QStringLiteral("points"))} : runs) {
                const QJsonArray points = run_points.toArray();
                double length = 0.0;
                for (int i = 1; i < points.size(); ++i) {
                    const QJsonArray a = points.at(i - 1).toArray(), b = points.at(i).toArray();
                    length += std::sqrt(std::pow(a.at(0).toDouble() - b.at(0).toDouble(), 2) + std::pow(a.at(1).toDouble() - b.at(1).toDouble(), 2)
                                        + std::pow(a.at(2).toDouble() - b.at(2).toDouble(), 2));
                }
                const auto point = [](const QJsonValue &p) {
                    const QJsonArray a = p.toArray();
                    return QStringLiteral("(%1, %2, %3)").arg(a.at(0).toDouble(), 0, 'f', 4).arg(a.at(1).toDouble(), 0, 'f', 4).arg(a.at(2).toDouble(), 0, 'f', 4);
                };
                out << QStringLiteral("%1 length %2 from %3 to %4").arg(curve.value(QStringLiteral("uid")).toString()).arg(length, 0, 'f', 3)
                           .arg(point(points.first()), point(points.last()));
            }
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(out.join(QStringLiteral(" ; "))));
    };
    // The profile of the second surface: its edges that lie level at its highest height.
    QList<QJsonObject> level;
    double highest = -1.0e30;
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true,"limit":1000})").arg(bodies.at(1))).object().value(QStringLiteral("edges")).toArray()) {
        const QJsonObject edge = value.toObject();
        const QJsonObject box = edge.value(QStringLiteral("bbox")).toObject();
        const double low = box.value(QStringLiteral("min")).toArray().at(2).toDouble(), high = box.value(QStringLiteral("max")).toArray().at(2).toDouble();
        if (high - low < 1.0e-3) {
            if (high > highest + 1.0e-3) {
                highest = high;
                level.clear();
            }
            if (high > highest - 1.0e-3) {
                level << edge;
            }
        }
    }
    say(QStringLiteral("profile edges: %1 at z %2").arg(level.size()).arg(highest));
    if (level.isEmpty()) {
        QCoreApplication::exit(0);
        return;
    }
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Projection Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press = [&](const QString &name) {
        QDialog *dialog = window();
        if (dialog == nullptr) {
            say(QStringLiteral("no window"));
            return;
        }
        const QList<QLineEdit *> edits = dialog->findChildren<QLineEdit *>();
        say(QStringLiteral("window: [%1] [%2] [%3], press %4").arg(edits.value(0)->text(), edits.value(1)->text(), edits.value(2)->text(), name));
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (shown_as(button->text(), name)) {
                button->click();
            }
        }
        QCoreApplication::processEvents();
        if (name == QLatin1String("OK") && window() != nullptr) {
            for (QLabel *label : window()->findChildren<QLabel *>()) {
                if (!label->styleSheet().isEmpty()) {
                    say(QStringLiteral("refused: %1").arg(label->text()));
                }
            }
            window()->reject();
        }
    };
    const auto again = [&](const char *command) {
        run(QJsonObject{{QStringLiteral("cmd"), QLatin1String(command)}});
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        curves(QLatin1String(command));
    };
    curves(QStringLiteral("start"));
    project_dialog(*doc);
    QCoreApplication::processEvents();
    NgViewer::PickedName edge;
    edge.body = bodies.at(1);
    edge.name = level.first().value(QStringLiteral("name")).toString();
    const QJsonObject box = level.first().value(QStringLiteral("bbox")).toObject();
    const QJsonArray start = level.first().value(QStringLiteral("start")).toArray();
    edge.kind = edge.name.isEmpty() ? QStringLiteral("free_edge") : QStringLiteral("edge");
    for (int k = 0; k < 3; ++k) {
        edge.middle[size_t(k)] = start.at(k).toDouble();
    }
    Q_UNUSED(box);
    doc->viewer->replay(edge);
    QCoreApplication::processEvents();
    NgViewer::PickedName face;
    face.body = bodies.at(0);
    face.kind = QStringLiteral("face");
    face.name = ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(bodies.at(0))).object().value(QStringLiteral("faces")).toArray().at(0).toObject()
                    .value(QStringLiteral("names")).toArray().at(0).toString();
    doc->viewer->replay(face);
    QCoreApplication::processEvents();
    if (doc->plane_listener) {
        doc->plane_listener(QStringLiteral("xy"));
    }
    QCoreApplication::processEvents();
    press(QStringLiteral("OK"));
    curves(QStringLiteral("edge projected"));
    again("undo");
    again("redo");
    const QString uid = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
    project_dialog(*doc, uid);
    QCoreApplication::processEvents();
    press(QStringLiteral("Z"));
    press(QStringLiteral("OK"));
    curves(QStringLiteral("edited to the Z axis"));
    // A sketch on xy (a straight line) onto the surface, and onto a plane.
    const QString sketch = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.create")}, {QStringLiteral("plane"), QStringLiteral("xy")}}).value(QStringLiteral("uid")).toString();
    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("sketch"), sketch},
                    {QStringLiteral("start"), QJsonArray{20, 30}}, {QStringLiteral("end"), QJsonArray{60, 70}}});
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    project_dialog(*doc);
    QCoreApplication::processEvents();
    if (doc->sketch_listener) {
        doc->sketch_listener(sketch);
    }
    doc->viewer->replay(face);
    QCoreApplication::processEvents();
    press(QStringLiteral("Z"));
    press(QStringLiteral("OK"));
    curves(QStringLiteral("sketch projected"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_PROJECT_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_PROJECT_SHOT"));
    }
    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                    {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("project_curve")},
                                                        {QStringLiteral("edge"), QJsonObject{{QStringLiteral("body"), edge.body}, {QStringLiteral("near"), start}}},
                                                        {QStringLiteral("support"), QJsonObject{{QStringLiteral("plane"), QStringLiteral("xy")}}},
                                                        {QStringLiteral("direction"), QStringLiteral("xy")}}}});
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    curves(QStringLiteral("onto the xy plane"));
    QStringList rows;
    const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            rows << index.data(Qt::DisplayRole).toString();
            walk(index);
        }
    };
    walk(QModelIndex());
    say(QStringLiteral("tree: %1").arg(rows.join(QStringLiteral(", "))));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
