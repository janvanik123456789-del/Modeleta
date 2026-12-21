// SPDX-License-Identifier: MIT
//
// The classic Rib and Slot Definition (Part Design): a sketch's profile swept along a center curve adds material (Rib) or removes it (Slot).
// The center curve is a sketch, a curve or a line of the part (a Helix, a Spline, a Polyline ...) or an edge. Profile control: Keep angle
// (the profile keeps its angle to the curve), Pulling direction (it keeps its angle to a direction: a plane's normal, a line, an axis -
// what a thread or a spring about a helix needs) or Reference surface (it turns with a face the curve lies on). Thick Profile and the
// merging of ends stand grey. The kernel's feature is `sweep` (core/model/src/features/sweep.rs); a pulling direction is stored as the
// vector it had when it was picked.

#include "NgShell.hpp"
#include "NgSketcher.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPad.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMouseEvent>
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

class RibFieldClickFilter : public QObject {
public:
    RibFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::rib_dialog(Doc &doc_ref, const QString &edit_uid, bool slot) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    const QStringList rows_at_start = tree_features(*doc);
    const QString row_at_start = doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    enum Field { PROFILE, CENTER, REFERENCE, FieldCount };
    struct Element {
        QJsonValue value;
        QString label;
        bool empty() const { return value.isUndefined() || value.isNull(); }
    };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;
        QJsonObject old_def;
        QString made;
        QString target;   // the body a new one joins or cuts
        bool born = false;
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

    try {
        if (!edit_uid.isEmpty()) {
            state->old_def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            slot = state->old_def.value(QStringLiteral("operation")).toString() == QLatin1String("cut");
        } else {
            // The body a new Rib joins or a Slot cuts (as the Pad's).
            const QJsonArray bodies = bodies_of(query(QStringLiteral(R"({"query":"bodies"})")));
            state->target = doc->work_body;
            const bool into_empty = doc->empty_bodies.contains(state->target);
            bool known = into_empty;
            for (const QJsonValue &body : bodies) {
                known = known || body.toObject().value(QStringLiteral("uid")).toString() == state->target;
            }
            if (!known) {
                state->target = bodies.isEmpty() ? QString() : bodies.last().toObject().value(QStringLiteral("uid")).toString();
            }
            state->born = bodies.isEmpty() || into_empty;
            if (slot && state->born) {
                report_error(QCoreApplication::translate("cadcat", "Slot: there is no body to cut yet (make a Pad or a Shaft first)"));
                return;
            }
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    const QString title = slot ? QCoreApplication::translate("cadcat", "Slot") : QCoreApplication::translate("cadcat", "Rib");
    const QString window_title = slot ? QCoreApplication::translate("cadcat", "Slot Definition") : QCoreApplication::translate("cadcat", "Rib Definition");

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(window_title);
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(380);
    auto *layout = new QVBoxLayout(dialog);
    std::array<QLineEdit *, FieldCount> edits{};
    for (int i = 0; i < FieldCount; ++i) {
        edits[i] = new QLineEdit(dialog);
        edits[i]->setReadOnly(true);
        edits[i]->setProperty("active", false);
    }
    edits[PROFILE]->setPlaceholderText(QCoreApplication::translate("cadcat", "a sketch"));
    edits[CENTER]->setPlaceholderText(QCoreApplication::translate("cadcat", "a sketch, a curve or an edge"));
    auto *form = new QFormLayout;
    layout->addLayout(form);
    form->addRow(QCoreApplication::translate("cadcat", "Profile:"), edits[PROFILE]);
    form->addRow(QCoreApplication::translate("cadcat", "Center curve:"), edits[CENTER]);

    auto *control_group = new QGroupBox(QCoreApplication::translate("cadcat", "Profile control"), dialog);
    auto *control_form = new QFormLayout(control_group);
    auto *control = new QComboBox(dialog);
    control->addItem(QCoreApplication::translate("cadcat", "Keep angle"));
    control->addItem(QCoreApplication::translate("cadcat", "Pulling direction"));
    control->addItem(QCoreApplication::translate("cadcat", "Reference surface"));
    control_form->addRow(control);
    auto *reference_label = new QLabel(QCoreApplication::translate("cadcat", "Selection:"), dialog);
    control_form->addRow(reference_label, edits[REFERENCE]);
    auto *axes = new QHBoxLayout;
    std::array<QPushButton *, 3> axis_buttons{};
    for (int k = 0; k < 3; ++k) {
        axis_buttons[k] = new QPushButton(QCoreApplication::translate("cadcat", "%1 axis").arg(QLatin1Char("XYZ"[k])), dialog);
        axis_buttons[k]->setAutoDefault(false);
        axes->addWidget(axis_buttons[k]);
    }
    control_form->addRow(axes);
    auto *merge_ends = new QCheckBox(QCoreApplication::translate("cadcat", "Merge %1's ends").arg(title.toLower()), dialog);
    merge_ends->setEnabled(false);
    merge_ends->setToolTip(QCoreApplication::translate("cadcat", "Comes later"));
    control_form->addRow(merge_ends);
    layout->addWidget(control_group);
    auto *thick = new QCheckBox(QCoreApplication::translate("cadcat", "Thick Profile"), dialog);
    thick->setEnabled(false);
    thick->setToolTip(QCoreApplication::translate("cadcat", "Comes later"));
    layout->addWidget(thick);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    cancel->setAutoDefault(false);
    preview->setAutoDefault(false);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show = [dialog, state, edits, control, reference_label, axis_buttons] {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
        const int how = control->currentIndex();
        edits[REFERENCE]->setPlaceholderText(how == 2 ? QCoreApplication::translate("cadcat", "a face") : QCoreApplication::translate("cadcat", "a plane, a line or an axis"));
        edits[REFERENCE]->setVisible(how != 0);
        reference_label->setVisible(how != 0);
        for (QPushButton *button : axis_buttons) {
            button->setVisible(how == 1);
        }
        dialog->adjustSize();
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
        edits[i]->installEventFilter(new RibFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    const auto put = [state, status, show](int which, const Element &element) {
        state->field[which] = element;
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
        show();
    };
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && (uid.section(QLatin1Char(':'), 0, 0) == state->made || uid.section(QLatin1Char('.'), 0, 0) == state->made);
    };
    // A sketch: into the active field, the profile first; after the profile the center curve is asked for.
    const auto take_sketch = [state, put, set_active, name_of](const QString &uid) {
        const int which = state->active == CENTER || (state->active == PROFILE && !state->field[PROFILE].empty() && state->field[CENTER].empty()
                                                       && state->field[PROFILE].value.toString() != uid)
                              ? CENTER
                              : PROFILE;
        put(which, Element{uid, name_of(uid)});
        if (which == PROFILE && state->field[CENTER].empty()) {
            set_active(CENTER);
        }
    };
    // The direction of a plane (its normal) or an axis.
    const auto direction_of = [query](const QString &uid) -> QJsonArray {
        const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
        const QString type = datum.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("axis")) {
            return datum.value(QStringLiteral("direction")).toArray();
        }
        const QJsonArray normal = datum.value(QStringLiteral("normal")).toArray();
        if (!normal.isEmpty() || type != QLatin1String("plane")) {
            return normal;
        }
        const QJsonArray x = datum.value(QStringLiteral("x_axis")).toArray(), y = datum.value(QStringLiteral("y_axis")).toArray();
        const auto n = [](const QJsonArray &v, int i) { return v.at(i).toDouble(); };
        return QJsonArray{n(x, 1) * n(y, 2) - n(x, 2) * n(y, 1), n(x, 2) * n(y, 0) - n(x, 0) * n(y, 2), n(x, 0) * n(y, 1) - n(x, 1) * n(y, 0)};
    };
    // A curve, a line, an axis or a plane of the part.
    const auto take_datum = [state, query, feature_of, name_of, own, put, direction_of, control, status](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            const bool direction = state->active == REFERENCE && control->currentIndex() == 1;
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
                if (type == QLatin1String("line") || is_feature_curve(type)) {
                    if (direction && type == QLatin1String("line")) {
                        put(REFERENCE, Element{direction_of(uid), name_of(uid)});
                    } else {
                        put(CENTER, Element{QJsonObject{{QStringLiteral("feature"), uid}}, name_of(uid)});
                    }
                    return;
                }
            }
            const QString type = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object().value(QStringLiteral("type")).toString();
            if (control->currentIndex() == 1 && (type == QLatin1String("axis") || type == QLatin1String("plane"))) {
                const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx");
                put(REFERENCE, Element{direction_of(uid), origin ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid) : name_of(uid)});
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    const auto take_picks = [state, viewer, own, put, control] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("edge") && state->active == CENTER) {
            put(CENTER, Element{QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("edges"), QJsonArray{last.name}}},
                                QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name))});
        } else if (last.kind == QLatin1String("face") && control->currentIndex() == 2) {
            put(REFERENCE, Element{QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("face"), last.name}},
                                   QCoreApplication::translate("cadcat", "Face %1").arg(last.name)});
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->sketch_listener = take_sketch;
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;
    for (int k = 0; k < 3; ++k) {
        connect(axis_buttons[k], &QPushButton::clicked, dialog, [put, k] {
            put(REFERENCE, Element{QJsonArray{k == 0 ? 1 : 0, k == 1 ? 1 : 0, k == 2 ? 1 : 0}, QCoreApplication::translate("cadcat", "%1 axis").arg(QLatin1Char("XYZ"[k]))});
        });
    }
    connect(control, &QComboBox::currentIndexChanged, dialog, [state, set_active, show](int how) {
        state->field[REFERENCE] = Element();
        state->dirty = true;
        if (how != 0) {
            set_active(REFERENCE);
        }
        show();
    });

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
    // The feature as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, query, alive, take_back, control, slot, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->field[PROFILE].empty()) {
            return QCoreApplication::translate("cadcat", "Pick the profile: click the Profile field, then a sketch");
        }
        if (state->field[CENTER].empty()) {
            return QCoreApplication::translate("cadcat", "Pick the center curve: click the Center curve field, then a curve, a sketch or an edge");
        }
        if (control->currentIndex() != 0 && state->field[REFERENCE].empty()) {
            return control->currentIndex() == 1 ? QCoreApplication::translate("cadcat", "Pick the pulling direction") : QCoreApplication::translate("cadcat", "Pick the reference surface: a face");
        }
        try {
            QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("sweep")}} : state->old_def;
            const QString sketch = state->field[PROFILE].value.toString();
            const QJsonObject drawn = query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch)).object();
            QJsonArray profiles;
            for (const QString &key : pad_region_keys(drawn.value(QStringLiteral("regions")).toArray(), drawn.value(QStringLiteral("entities")).toArray())) {
                profiles.append(QJsonObject{{QStringLiteral("sketch"), sketch}, {QStringLiteral("region"), key}});
            }
            if (profiles.isEmpty()) {
                return QCoreApplication::translate("cadcat", "The profile sketch holds no closed profile");
            }
            def.insert(QStringLiteral("profiles"), profiles);
            // A sketch as the center curve: all its drawn curves.
            QJsonValue path = state->field[CENTER].value;
            if (path.isString()) {
                QJsonArray curves;
                for (const QJsonValue &value : query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(path.toString())).object().value(QStringLiteral("entities")).toArray()) {
                    const QJsonObject entity = value.toObject();
                    if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") && !entity.value(QStringLiteral("construction")).toBool(false)) {
                        curves.append(entity.value(QStringLiteral("id")).toString());
                    }
                }
                if (curves.isEmpty()) {
                    return QCoreApplication::translate("cadcat", "The center curve's sketch has no curves");
                }
                path = QJsonObject{{QStringLiteral("sketch"), path.toString()}, {QStringLiteral("curves"), curves}};
            }
            def.insert(QStringLiteral("path"), path);
            def.remove(QStringLiteral("binormal"));
            def.remove(QStringLiteral("guide_surfaces"));
            if (control->currentIndex() == 1) {
                def.insert(QStringLiteral("binormal"), state->field[REFERENCE].value);
            } else if (control->currentIndex() == 2) {
                def.insert(QStringLiteral("guide_surfaces"), QJsonArray{state->field[REFERENCE].value});
            }
            if (edit_uid.isEmpty()) {
                def.insert(QStringLiteral("operation"),
                           slot ? QStringLiteral("cut") : state->born ? QStringLiteral("new_body") : QStringLiteral("join"));
                if (!state->born) {
                    def.insert(QStringLiteral("participants"), QJsonArray{state->target});
                }
            }
            const QJsonObject command = edit_uid.isEmpty()
                                            ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                            : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
            const auto count = [query] {
                return query(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size();
            };
            const auto before = count();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (count() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed feature leaves nothing behind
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
    const auto say_error = [status](const QString &error) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error);
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, say_error] { say_error(apply()); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, say_error, alive, edit_uid, title] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say_error(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty()) {
                const QString made = state->made;
                // The sketches used go out of the picture, as with a Pad; one Undo takes all of it back.
                into_last_step(*doc, [doc, state] {
                    QStringList sketches{state->field[PROFILE].value.toString()};
                    if (state->field[CENTER].value.isString()) {
                        sketches << state->field[CENTER].value.toString();
                    }
                    for (const QString &uid : sketches) {
                        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                                         {QStringLiteral("uid"), uid},
                                                                         {QStringLiteral("visible"), false}})
                                                   .toJson(QJsonDocument::Compact).toStdString());
                    }
                });
                if (state->born) {
                    doc->empty_bodies.removeAll(doc->work_body);
                    doc->work_body = made + QStringLiteral(".b0");
                    doc->feature_body.insert(made, doc->work_body);
                } else {
                    doc->feature_body.insert(made, state->target);
                }
                leave_geometrical_set(*doc);
            }
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            activate_workbench(doc);
            update_part_bar();
            hint_->setText(title + (edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", " added") : QCoreApplication::translate("cadcat", " edited")));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->sketch_listener = nullptr;
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);

    set_active(PROFILE);
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject &def = state->old_def;
            const QString sketch = def.value(QStringLiteral("profiles")).toArray().at(0).toObject().value(QStringLiteral("sketch")).toString();
            state->field[PROFILE] = Element{sketch, name_of(sketch)};
            const QJsonObject path = def.value(QStringLiteral("path")).toObject();
            const QString curve = path.contains(QStringLiteral("feature")) ? path.value(QStringLiteral("feature")).toString() : path.value(QStringLiteral("sketch")).toString();
            state->field[CENTER] = Element{path, curve.isEmpty() ? QCoreApplication::translate("cadcat", "(as defined)") : name_of(curve)};
            const QSignalBlocker quiet(control);
            if (def.contains(QStringLiteral("binormal"))) {
                control->setCurrentIndex(1);
                const QJsonArray v = def.value(QStringLiteral("binormal")).toArray();
                state->field[REFERENCE] = Element{v, QStringLiteral("(%1, %2, %3)").arg(v.at(0).toDouble()).arg(v.at(1).toDouble()).arg(v.at(2).toDouble())};
            } else if (def.contains(QStringLiteral("guide_surfaces"))) {
                control->setCurrentIndex(2);
                const QJsonObject face = def.value(QStringLiteral("guide_surfaces")).toArray().at(0).toObject();
                state->field[REFERENCE] = Element{face, QCoreApplication::translate("cadcat", "Face %1").arg(face.value(QStringLiteral("face")).toString())};
            }
            state->made = edit_uid;
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    if (edit_uid.isEmpty()) {
        // Selected before the command: the first sketch is the profile, another sketch or a curve the center curve.
        QStringList held = rows_at_start;
        if (held.isEmpty() && !row_at_start.isEmpty()) {
            held << row_at_start;
        }
        for (const QString &uid : held) {
            try {
                if (feature_of(uid).value(QStringLiteral("type")).toString() == QLatin1String("sketch")) {
                    take_sketch(uid);
                } else {
                    take_datum(uid);
                }
            } catch (const KernelError &) {
            }
        }
    }
    dialog->show();   // not modal: the elements are picked meanwhile
    hint_->setText(window_title + QCoreApplication::translate("cadcat", ": the profile sketch, then the center curve"));
}

// Diagnostics (CADCAT_DEBUG_RIB=<log file>): on an empty part a circle sketch is swept along a helix (a spring), then a Slot is cut out
// of the spring's body along the same helix, through the window as a person drives it, with Undo, Redo, an edit and Cancel.
void NgShell::debug_rib() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_RIB"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto run = [doc, say](const QString &command) {
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(command.toStdString()))).object();
            if (!answer.value(QStringLiteral("error")).toString().isEmpty()) {
                say(QStringLiteral("error: %1").arg(answer.value(QStringLiteral("error")).toString()));
            }
            return answer;
        } catch (const KernelError &error) {
            say(QStringLiteral("kernel: %1").arg(QString::fromStdString(error.what())));
            return QJsonObject();
        }
    };
    const auto refresh = [this, doc] {
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        QCoreApplication::processEvents();
    };
    const auto state = [&](const QString &when) {
        double volume = 0.0;
        QStringList uids;
        for (const QJsonValue &body : bodies_of(ask(QStringLiteral(R"({"query":"bodies"})")))) {
            uids << body.toObject().value(QStringLiteral("uid")).toString();
        }
        for (const QString &uid : uids) {
            for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray()) {
                volume += body.toObject().value(QStringLiteral("volume")).toDouble();
            }
        }
        say(QStringLiteral("%1: %2 features, %3 bodies, volume %4, undo depth %5").arg(when)
                .arg(ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size())
                .arg(uids.size()).arg(volume, 0, 'f', 2).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && (dialog->windowTitle() == QCoreApplication::translate("cadcat", "Rib Definition") || dialog->windowTitle() == QCoreApplication::translate("cadcat", "Slot Definition"))) {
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
        QStringList texts;
        for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
            texts << edit->text();
        }
        say(QStringLiteral("window: fields [%1], press %2").arg(texts.join(QStringLiteral(" | ")), name));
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
            QCoreApplication::processEvents();
        }
    };
    // A helix of radius 20 about Z from (20,0,0), and a circle of radius `r` drawn across its start on the zx plane.
    const QString helix = run(QStringLiteral(R"({"cmd":"add_feature","def":{"type":"helix_curve","axis":"z","radius":20,"pitch":10,"revolutions":3}})"))
                              .value(QStringLiteral("uid")).toString();
    const auto circle = [&](double r) {
        const QString sketch = run(QStringLiteral(R"({"cmd":"sketch.create","plane":"xz"})")).value(QStringLiteral("uid")).toString();
        run(QStringLiteral(R"({"cmd":"sketch.add_circle","sketch":"%1","center":[20,0],"diameter":%2})").arg(sketch).arg(2.0 * r));
        return sketch;
    };
    const auto open_with = [&](const QString &profile, bool slot) {
        refresh();
        rib_dialog(*doc, QString(), slot);
        QCoreApplication::processEvents();
        if (window() != nullptr) {
            if (doc->sketch_listener) {
                doc->sketch_listener(profile);
            }
            if (doc->construction_listener) {
                doc->construction_listener(helix);
            }
            window()->findChildren<QComboBox *>().at(0)->setCurrentIndex(1);   // pulling direction
            for (QPushButton *button : window()->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), QStringLiteral("Z axis"))) {
                    button->click();
                }
            }
        }
    };
    const QString wire = circle(3.0);
    refresh();
    state(QStringLiteral("start"));
    open_with(wire, false);
    press(QStringLiteral("Preview"));
    press(QStringLiteral("OK"));
    state(QStringLiteral("rib"));
    const double expected = 9.0 * M_PI * 3.0 * std::hypot(2.0 * M_PI * 20.0, 10.0);   // Pappus: a wire of radius 3 along the helix
    say(QStringLiteral("rib volume expected about %1").arg(expected, 0, 'f', 2));
    run(QStringLiteral(R"({"cmd":"undo"})"));
    refresh();
    state(QStringLiteral("undo"));
    run(QStringLiteral(R"({"cmd":"redo"})"));
    refresh();
    state(QStringLiteral("redo"));
    const QString groove = circle(1.0);
    open_with(groove, true);
    press(QStringLiteral("OK"));
    state(QStringLiteral("slot of radius 1 inside the wire"));
    open_with(circle(0.5), true);
    press(QStringLiteral("Preview"));
    press(QStringLiteral("Cancel"));
    state(QStringLiteral("preview and cancel"));
    QStringList made;
    for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
        if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("sweep")) {
            made << row.toObject().value(QStringLiteral("uid")).toString();
        }
    }
    if (!made.isEmpty()) {
        rib_dialog(*doc, made.last(), false);
        QCoreApplication::processEvents();
        press(QStringLiteral("OK"));
        state(QStringLiteral("opened the slot and OK"));
    }
    // The center curve drawn in a sketch (a line along Y from the profile's centre), Keep angle.
    const QString along = run(QStringLiteral(R"({"cmd":"sketch.create","plane":"xy"})")).value(QStringLiteral("uid")).toString();
    run(QStringLiteral(R"({"cmd":"sketch.add_line","sketch":"%1","start":[20,0],"end":[20,40]})").arg(along));
    const QString bar = circle(3.0);
    refresh();
    rib_dialog(*doc, QString(), false);
    QCoreApplication::processEvents();
    if (window() != nullptr && doc->sketch_listener) {
        doc->sketch_listener(bar);
        doc->sketch_listener(along);
    }
    press(QStringLiteral("OK"));
    state(QStringLiteral("rib along a sketched line"));
    QStringList names;
    const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            names << index.data(Qt::DisplayRole).toString();
            walk(index);
        }
    };
    walk(QModelIndex());
    say(QStringLiteral("tree: %1").arg(names.join(QStringLiteral(", "))));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_RIB_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_RIB_SHOT"));
    }
    say(QStringLiteral("done"));
}

// Diagnostics (CADCAT_DEBUG_SKETCHPROJ=<log file>): a path sketched on xy, then a sketch on yz across its start: the path is intersected
// and projected there with mouse clicks in the view and a click of its row in the tree, with Undo.
void NgShell::debug_sketch_projection() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_SKETCHPROJ"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto run = [doc, say](const QString &command) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(command.toStdString()))).object();
        } catch (const KernelError &error) {
            say(QStringLiteral("kernel: %1").arg(QString::fromStdString(error.what())));
            return QJsonObject();
        }
    };
    const QString path = run(QStringLiteral(R"({"cmd":"sketch.create","plane":"xy"})")).value(QStringLiteral("uid")).toString();
    run(QStringLiteral(R"({"cmd":"sketch.add_line","sketch":"%1","mode":"two_point","start":[0,5],"end":[60,5]})").arg(path));
    run(QStringLiteral(R"({"cmd":"sketch.arc","sketch":"%1","mode":"three_point","start":[60,5],"through":[74.142,10.858],"end":[80,25]})").arg(path));
    refresh_document(*doc, false);
    start_sketch(*doc, QStringLiteral("yz"));
    QCoreApplication::processEvents();
    if (doc->sketcher == nullptr || !doc->sketcher->active()) {
        say(QStringLiteral("no sketch"));
        return;
    }
    const QString profile = doc->sketcher->sketch_uid();
    NgViewer *viewer = doc->viewer;
    const auto report = [&](const QString &when) {
        const QJsonObject sketch = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
            QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(profile).toStdString()))).object();
        QStringList parts;
        for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
            const QJsonObject entity = value.toObject();
            if (!entity.contains(QStringLiteral("axis"))) {
                parts << QString::fromUtf8(QJsonDocument(entity).toJson(QJsonDocument::Compact));
            }
        }
        const int depth = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})")))
                              .object().value(QStringLiteral("undo_depth")).toInt();
        say(QStringLiteral("%1: undo depth %2, %3").arg(when).arg(depth).arg(parts.join(QStringLiteral("\n    "))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && (shown_as(dialog->windowTitle(), QStringLiteral("Intersection")) || shown_as(dialog->windowTitle(), QStringLiteral("Projection")))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press_ok = [&] {
        if (window() == nullptr) {
            say(QStringLiteral("no window"));
            return;
        }
        say(QStringLiteral("window: %1, field %2").arg(window()->windowTitle(), window()->findChild<QLineEdit *>()->text()));
        window()->accept();
        QCoreApplication::processEvents();
    };
    // The pixel where the view shows a point: found by asking the viewer which element lies under a grid of pixels.
    const auto pixel_of = [&](const QString &wanted) {
        std::vector<QPoint> hits;
        for (int y = 0; y < viewer->height(); y += 3) {
            for (int x = 0; x < viewer->width(); x += 3) {
                if (viewer->sketch_element_at(QPoint(x, y)) == wanted) {
                    hits.push_back(QPoint(x, y));
                }
            }
        }
        return hits.empty() ? QPoint(-1, -1) : hits[hits.size() / 2];
    };
    const auto click = [&](const QPoint &at) {
        QMouseEvent move(QEvent::MouseMove, at, viewer->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(viewer, &move);
        QMouseEvent press(QEvent::MouseButtonPress, at, viewer->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(viewer, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, at, viewer->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(viewer, &release);
        QCoreApplication::processEvents();
    };
    viewer->set_direction(NgViewer::Direction::Iso);
    viewer->fit_all();
    QCoreApplication::processEvents();
    QString line_key;
    for (int y = 0; y < viewer->height(); y += 4) {
        for (int x = 0; x < viewer->width() && line_key.isEmpty(); x += 4) {
            const QString found = viewer->sketch_element_at(QPoint(x, y));
            if (found.contains(QStringLiteral(":c"))) {
                line_key = found;
            }
        }
    }
    say(QStringLiteral("a curve of the path under the cursor: %1").arg(line_key));
    // The path starts on the profile's plane (yz, x = 0): Intersect gives its start there, which the profile is drawn around.
    line_key = QStringLiteral("sketch:%1:c1").arg(path);
    QString point_key;
    for (int y = 0; y < viewer->height() && point_key.isEmpty(); y += 3) {
        for (int x = 0; x < viewer->width() && point_key.isEmpty(); x += 3) {
            const QString found = viewer->sketch_element_at(QPoint(x, y));
            point_key = found.contains(QStringLiteral(":p")) ? found : QString();
        }
    }
    begin_projection(1);
    click(pixel_of(line_key));
    press_ok();
    report(QStringLiteral("intersected the path at its start"));
    run(QStringLiteral(R"({"cmd":"undo"})"));
    begin_projection(0);
    QPoint at = pixel_of(point_key);
    say(QStringLiteral("point %1 at %2,%3").arg(point_key).arg(at.x()).arg(at.y()));
    click(at);
    press_ok();
    report(QStringLiteral("projected the start point"));
    begin_projection(0);
    at = pixel_of(line_key);
    click(at);
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SKETCHPROJ_SHOT")) {
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_SKETCHPROJ_SHOT"));
    }
    press_ok();
    report(QStringLiteral("projected a curve clicked in the view"));
    run(QStringLiteral(R"({"cmd":"undo"})"));
    report(QStringLiteral("after one undo"));
    begin_projection(0);
    if (doc->sketch_listener) {
        doc->sketch_listener(path);
    }
    press_ok();
    report(QStringLiteral("projected the whole sketch from the tree"));
    run(QStringLiteral(R"({"cmd":"undo"})"));
    report(QStringLiteral("after one undo"));
    say(QStringLiteral("done"));
}

} // namespace cadcat
