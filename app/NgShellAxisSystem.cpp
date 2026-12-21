// SPDX-License-Identifier: MIT
//
// The classic Axis System Definition (Tools > Axis System, Insert > Axis System): Origin, X axis, Z axis (each Default (Computed) until picked) and the Reverse
// of the X and the Z axis. The kernel's `coordinate_system` takes an origin (a point), a Z direction and an X direction (turned square to Z), the
// flips, an offset along Z and an angle about Z; Y follows (the frame stays right-handed), so the Y axis field and its Reverse stand grey, as do
// the other axis system types, "Current" and "Under the Axis Systems node" (the axis systems always stand in that folder).
// The elements are picked in the view while the dialog stays open: a click picks one element and it goes into the active field (a click in a field
// makes it the active one). An origin is a vertex, a point of the part or an edge (a circle's centre, a line's middle); a direction is an edge, an
// axis, a plane, a flat face or a round one (a cylinder's, a cone's axis).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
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
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class AxisFieldClickFilter : public QObject {
public:
    AxisFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::insert_axis_system() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        axis_system_dialog(*doc);
    } else {
        hint_->setText(QCoreApplication::translate("cadcat", "Axis System: open the part the axis system belongs to"));
    }
}

void NgShell::axis_system_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    // What a field holds: the kernel's reference to it, how it reads, and what it can be.
    struct Element {
        QJsonValue ref;     // "origin", "xy", "F5", {body, vertex|edge|face}
        QString label;
        bool point = false;      // can be an origin: a vertex, a point of the part, an edge
        bool direction = false;  // can be an axis: an edge, a face, an axis or a plane of the part
        bool empty() const { return ref.isNull() || ref.isUndefined(); }
    };
    enum Field { ORIGIN, XAXIS, ZAXIS, FieldCount };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;   // ORIGIN
        QJsonObject old_def;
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
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Axis System Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(360);
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    const QString later = QCoreApplication::translate("cadcat", "Comes later");

    auto *kind = new QComboBox(dialog);
    kind->addItems({QCoreApplication::translate("cadcat", "Standard"), QCoreApplication::translate("cadcat", "Axis rotation"), QCoreApplication::translate("cadcat", "Euler angles")});
    if (auto *model = qobject_cast<QStandardItemModel *>(kind->model())) {
        model->item(1)->setEnabled(false);   // the kernel's frame turns about Z only (its `angle`): the other types come later
        model->item(2)->setEnabled(false);
    }
    form->addRow(QCoreApplication::translate("cadcat", "Axis system type:"), kind);

    std::array<QLineEdit *, FieldCount> edits{};
    const auto make_field = [dialog, &edits](Field which) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(QCoreApplication::translate("cadcat", "Default (Computed)"));
        edit->setProperty("active", false);
        edits[which] = edit;
        return edit;
    };
    const auto turn_box = [dialog, state](const QString &tip) {
        auto *box = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse"), dialog);
        box->setToolTip(tip);
        QObject::connect(box, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });
        return box;
    };
    auto *row_origin = make_field(ORIGIN);
    form->addRow(QCoreApplication::translate("cadcat", "Origin:"), row_origin);
    auto *flip_x = turn_box(QCoreApplication::translate("cadcat", "Turns the X axis round (Y follows)"));
    auto *row_x = new QHBoxLayout;
    row_x->addWidget(make_field(XAXIS), 1);
    row_x->addWidget(flip_x);
    form->addRow(QCoreApplication::translate("cadcat", "X axis:"), row_x);
    auto *y_edit = new QLineEdit(QCoreApplication::translate("cadcat", "Default (Computed)"), dialog);
    y_edit->setReadOnly(true);
    y_edit->setEnabled(false);
    y_edit->setToolTip(QCoreApplication::translate("cadcat", "Y follows X and Z: the axis system stays right-handed"));
    auto *flip_y = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse"), dialog);
    flip_y->setEnabled(false);
    auto *row_y = new QHBoxLayout;
    row_y->addWidget(y_edit, 1);
    row_y->addWidget(flip_y);
    form->addRow(QCoreApplication::translate("cadcat", "Y axis:"), row_y);
    auto *flip_z = turn_box(QCoreApplication::translate("cadcat", "Turns the Z axis round (Y follows)"));
    auto *row_z = new QHBoxLayout;
    row_z->addWidget(make_field(ZAXIS), 1);
    row_z->addWidget(flip_z);
    form->addRow(QCoreApplication::translate("cadcat", "Z axis:"), row_z);

    auto *current = new QCheckBox(QCoreApplication::translate("cadcat", "Current"), dialog);
    current->setChecked(true);
    current->setEnabled(false);
    current->setToolTip(later);
    auto *handed = new QLabel(QCoreApplication::translate("cadcat", "Right-handed"), dialog);
    auto *current_row = new QHBoxLayout;
    current_row->addWidget(current);
    current_row->addStretch();
    current_row->addWidget(handed);
    layout->addLayout(current_row);
    auto *under_node = new QCheckBox(QCoreApplication::translate("cadcat", "Under the Axis Systems node"), dialog);
    under_node->setChecked(true);
    under_node->setEnabled(false);
    under_node->setToolTip(QCoreApplication::translate("cadcat", "An axis system always stands under the Axis Systems node"));
    layout->addWidget(under_node);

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
    show();
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new AxisFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    set_active(ORIGIN);

    // Where an element goes: the active field when it takes it, else the first empty one that does.
    const auto place = [state, status, show, set_active](const Element &element) {
        const auto takes = [&](int field) { return field == ORIGIN ? element.point : element.direction; };
        int target = -1;
        if (takes(state->active)) {
            target = state->active;
        }
        for (int i = 0; i < FieldCount && target < 0; ++i) {
            if (takes(i) && state->field[i].empty()) {
                target = i;
            }
        }
        for (int i = 0; i < FieldCount && target < 0; ++i) {
            if (takes(i)) {
                target = i;
            }
        }
        if (target < 0) {
            status->setText(QCoreApplication::translate("cadcat", "That element does not fit an axis system"));
            return;
        }
        state->field[target] = element;
        state->dirty = true;
        status->clear();
        // the next field that is still empty is next (origin, X, Z)
        for (int i = 0; i < FieldCount; ++i) {
            if (state->field[i].empty()) {
                set_active(i);
                break;
            }
        }
        show();
    };
    // A datum of the part (a point, an axis, a plane or another axis system) or an origin plane, by its kernel name.
    const auto take_datum = [query, place, status](const QString &uid) {
        Element element;
        element.ref = uid;
        try {
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            element.point = type == QLatin1String("point");
            element.direction = type == QLatin1String("axis") || type == QLatin1String("plane");
            if (uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx")) {
                element.label = QCoreApplication::translate("cadcat", "%1 plane").arg(uid);
            } else {
                const QString name = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString();
                element.label = name.isEmpty() ? uid : name;
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
            return;
        }
        place(element);
    };
    const auto take_picks = [viewer, place] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        Element element;
        const QString key = last.kind == QLatin1String("vertex") ? QStringLiteral("vertex") : last.kind == QLatin1String("edge") ? QStringLiteral("edge") : QStringLiteral("face");
        element.ref = QJsonObject{{QStringLiteral("body"), last.body}, {key, last.name}};
        if (last.kind == QLatin1String("vertex")) {
            const auto places = viewer->picked_vertices();
            element.label = places.empty() ? QCoreApplication::translate("cadcat", "Vertex") : QCoreApplication::translate("cadcat", "Vertex (%1, %2, %3)").arg(places.back()[0], 0, 'f', 2).arg(places.back()[1], 0, 'f', 2).arg(places.back()[2], 0, 'f', 2);
            element.point = true;
        } else if (last.kind == QLatin1String("edge")) {
            element.label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name));
            element.point = true;       // a circle's centre, a line's middle
            element.direction = true;   // a line's direction, a circle's axis
        } else {
            element.label = QCoreApplication::translate("cadcat", "Face %1").arg(last.name);
            element.direction = true;   // a flat face's normal, a round one's axis
        }
        place(element);
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = [take_datum](const QString &plane) { take_datum(plane); };
    doc->construction_listener = [take_datum](const QString &uid) { take_datum(uid); };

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
    // The axis system as the dialog stands, made in the kernel: "" when it worked, else what to say.
    const auto apply = [this, doc, state, flip_x, flip_z, edit_uid, alive, take_back, viewer]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("coordinate_system")}} : state->old_def;
        def.insert(QStringLiteral("origin"), state->field[ORIGIN].empty() ? QJsonValue(QStringLiteral("origin")) : state->field[ORIGIN].ref);   // computed: the part's origin
        for (const auto &axis : {std::make_pair(XAXIS, QStringLiteral("x_axis")), std::make_pair(ZAXIS, QStringLiteral("z_axis"))}) {
            if (state->field[axis.first].empty()) {
                def.remove(axis.second);   // computed: the part's own X and Z
            } else {
                def.insert(axis.second, state->field[axis.first].ref);
            }
        }
        def.insert(QStringLiteral("flip_x"), flip_x->isChecked());
        def.insert(QStringLiteral("flip_z"), flip_z->isChecked());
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed axis system leaves nothing behind
                }
                rebuild_tree(*doc);
                refresh_document(*doc, false);
                return error;
            }
            if (viewer != nullptr) {
                viewer->set_places({});
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            rebuild_tree(*doc);
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, status] {
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the axis system as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                status->setStyleSheet(QStringLiteral("color: #b00020;"));
                status->setText(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Axis system added") : QCoreApplication::translate("cadcat", "Axis system edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, doc, state, viewer, alive, take_back] {
        if (alive()) {
            doc->plane_listener = nullptr;
            doc->construction_listener = nullptr;
            viewer->set_chain_picking(false);
            viewer->drop_picks();
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        // An existing axis system: the dialog opens on its definition.
        try {
            state->old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->deleteLater();
            doc->plane_listener = nullptr;
            doc->construction_listener = nullptr;
            return;
        }
        state->made = edit_uid;
        const std::array<std::pair<Field, const char *>, 3> keys{{{ORIGIN, "origin"}, {XAXIS, "x_axis"}, {ZAXIS, "z_axis"}}};
        for (const auto &pair : keys) {
            const QJsonValue ref = state->old_def.value(QLatin1String(pair.second));
            if (ref.isNull() || ref.isUndefined() || (pair.first == ORIGIN && ref.isString() && ref.toString() == QLatin1String("origin"))) {
                continue;   // computed
            }
            Element element;
            element.ref = ref;
            if (ref.isString()) {
                element.label = ref.toString().size() == 2 ? QCoreApplication::translate("cadcat", "%1 plane").arg(ref.toString()) : ref.toString();
                try {
                    const QString name = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(ref.toString())).object().value(QStringLiteral("name")).toString();
                    if (!name.isEmpty()) {
                        element.label = name;
                    }
                } catch (const KernelError &) {
                }
            } else {
                const QJsonObject object = ref.toObject();
                if (object.contains(QStringLiteral("point"))) {
                    const QJsonArray p = object.value(QStringLiteral("point")).toArray();
                    element.label = QCoreApplication::translate("cadcat", "Point (%1, %2, %3)").arg(p.at(0).toDouble(), 0, 'f', 2).arg(p.at(1).toDouble(), 0, 'f', 2).arg(p.at(2).toDouble(), 0, 'f', 2);
                }
                for (const char *what : {"vertex", "edge", "face"}) {
                    if (object.contains(QLatin1String(what))) {
                        element.label = QStringLiteral("%1 %2").arg(QLatin1String(what), object.value(QLatin1String(what)).toString());
                    }
                }
            }
            state->field[pair.first] = element;
        }
        flip_x->setChecked(state->old_def.value(QStringLiteral("flip_x")).toBool(false));
        flip_z->setChecked(state->old_def.value(QStringLiteral("flip_z")).toBool(false));
        show();
        state->dirty = true;
    }
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    dialog->show();   // not modal: the elements are picked in the view meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Axis System: click a field, then an element in the view"));
}

} // namespace cadcat
