// SPDX-License-Identifier: MIT
//
// The classic Revolution Surface Definition (Surface > Revolve): Profile, Revolution axis and two Angular Limits, 360 and 0 degrees
// to start with. A sketch as the profile is the kernel's surface `revolve`; a curve of the part (a Line, a Spline, a Circle, a
// Polyline) is `curve_revolve` (core/model/src/features/curve_revolve.rs). The axis is a line, an axis, a straight edge or the
// axis of the profile's own sketch, which is filled in by itself.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgNames.hpp"
#include "NgSketcher.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QFile>
#include <QStandardItemModel>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class RevolveFieldClickFilter : public QObject {
public:
    RevolveFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::revolve_surface_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QStringList rows_at_start = edit_uid.isEmpty() ? tree_features(*doc) : QStringList();
    const QString row_at_start = edit_uid.isEmpty() && doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);   // surfaces live in a Geometrical Set
    }
    enum Field { PROFILE, AXIS, FieldCount };
    // What a field holds: `value` is what the definition gets (the profile: the sketch's or the curve's uid).
    struct Element {
        QJsonValue value;
        QString label;
        bool sketch = false;
        bool empty() const { return value.isUndefined() || value.isNull(); }
    };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;   // PROFILE
        QString old_type;   // "revolve" or "curve_revolve"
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
    dialog->setObjectName(QStringLiteral("revolve_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Revolution Surface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QLabel, QLineEdit, QAbstractSpinBox, QGroupBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit, QAbstractSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    std::array<QLineEdit *, FieldCount> edits{};
    const auto make_field = [dialog, &edits](Field which, const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        edits[which] = edit;
        return edit;
    };
    form->addRow(QCoreApplication::translate("cadcat", "Profile:"), make_field(PROFILE, QCoreApplication::translate("cadcat", "a sketch or a curve")));
    form->addRow(QCoreApplication::translate("cadcat", "Revolution axis:"), make_field(AXIS, QCoreApplication::translate("cadcat", "a line or an axis")));

    auto *limits = new QGroupBox(QCoreApplication::translate("cadcat", "Angular Limits"), dialog);
    auto *limits_form = new QFormLayout(limits);
    limits_form->setContentsMargins(6, 4, 6, 4);
    limits_form->setVerticalSpacing(3);
    const auto make_angle = [limits](double value) {
        auto *box = new QDoubleSpinBox(limits);
        box->setRange(0.0, 360.0);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" deg"));
        box->setValue(value);
        return box;
    };
    auto *angle1 = make_angle(360.0);
    auto *angle2 = make_angle(0.0);
    limits_form->addRow(QCoreApplication::translate("cadcat", "Angle 1:"), angle1);
    limits_form->addRow(QCoreApplication::translate("cadcat", "Angle 2:"), angle2);
    layout->addWidget(limits);
    // Together at most a full turn: the other angle gives way to the one being set.
    const auto share = [state](QDoubleSpinBox *set, QDoubleSpinBox *other) {
        state->dirty = true;
        if (set->value() + other->value() > 360.0) {
            const QSignalBlocker quiet(other);
            other->setValue(360.0 - set->value());
        }
    };
    connect(angle1, &QDoubleSpinBox::valueChanged, dialog, [share, angle1, angle2] { share(angle1, angle2); });
    connect(angle2, &QDoubleSpinBox::valueChanged, dialog, [share, angle1, angle2] { share(angle2, angle1); });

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
        edits[i]->installEventFilter(new RevolveFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    set_active(PROFILE);
    const auto put = [state, status, show](int which, const Element &element) {
        state->field[which] = element;
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
        show();
    };
    // A click on the preview's own surface picks nothing.
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && (uid.section(QLatin1Char(':'), 0, 0) == state->made || uid.section(QLatin1Char('.'), 0, 0) == state->made);
    };
    // A sketch is always the profile; the axis drawn in it fills the axis field by itself.
    const auto take_sketch = [doc, state, put, set_active, name_of](const QString &uid) {
        Element element;
        element.value = uid;
        element.label = name_of(uid);
        element.sketch = true;
        put(PROFILE, element);
        const QString drawn = NgSketcher::sketch_axis(*doc->document, uid);
        if (!drawn.isEmpty() && state->field[AXIS].empty()) {
            put(AXIS, Element{QJsonObject{{QStringLiteral("sketch"), uid}, {QStringLiteral("curve"), drawn}}, QCoreApplication::translate("cadcat", "Sketch axis"), false});
        }
        set_active(AXIS);
    };
    // A curve or an axis of the part: where the active field is.
    const auto take_datum = [state, query, feature_of, own, put, set_active, status, name_of](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
                const bool line = type == QLatin1String("line");
                if (line || is_feature_curve(type)) {
                    if (state->active == AXIS && line) {
                        put(AXIS, Element{uid, name_of(uid), false});
                    } else if (state->active == PROFILE) {
                        put(PROFILE, Element{uid, name_of(uid), false});
                        set_active(AXIS);
                    } else {
                        status->setText(QCoreApplication::translate("cadcat", "The axis is a straight element: a line, an axis or a straight edge"));
                    }
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            if (datum.value(QStringLiteral("type")).toString() == QLatin1String("axis")) {
                put(AXIS, Element{uid, datum.value(QStringLiteral("name")).toString(uid), false});
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    doc->sketch_listener = [take_sketch](const QString &uid) { take_sketch(uid); };
    doc->plane_listener = [take_datum](const QString &uid) { take_datum(uid); };
    doc->construction_listener = [take_datum](const QString &uid) { take_datum(uid); };
    // A straight edge of a body as the axis.
    const auto take_edge = [own, put, doc](const NgViewer::PickedName &pick) {
        if (!own(pick.body)) {
            // the reference keeps the edge's end vertices, so it outlives the edge itself
            put(AXIS, Element{doc->document->edge_reference(pick.body, pick.name, pick.ends), QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(pick.name)), false});
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_edge](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("edge")) {
            take_edge(names.back());
        }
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
    // The surface as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, angle1, angle2, query]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        const Element &profile = state->field[PROFILE];
        const Element &axis = state->field[AXIS];
        if (profile.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the profile: click the Profile field, then a sketch or a curve");
        }
        if (axis.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the axis: click the Revolution axis field, then a line, an axis or a straight edge");
        }
        const double one = angle1->value(), two = angle2->value();
        if (one + two <= 1e-9) {
            return QCoreApplication::translate("cadcat", "The angles add up to nothing");
        }
        const auto degrees = [](double value) { return QStringLiteral("%1 deg").arg(value, 0, 'g', 12); };
        QJsonObject def;
        if (profile.sketch) {
            QJsonArray curves;
            const QString uid = profile.value.toString();
            const QString drawn_axis = NgSketcher::sketch_axis(*doc->document, uid);
            for (const QJsonValue &value : query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object().value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") && !entity.value(QStringLiteral("construction")).toBool(false)
                    && entity.value(QStringLiteral("id")).toString() != drawn_axis) {
                    curves.append(entity.value(QStringLiteral("id")).toString());
                }
            }
            if (curves.isEmpty()) {
                return QCoreApplication::translate("cadcat", "That sketch has no curves to revolve");
            }
            const QJsonObject extent = one + two >= 360.0 - 1e-9
                                           ? QJsonObject{{QStringLiteral("type"), QStringLiteral("full")}}
                                           : QJsonObject{{QStringLiteral("type"), QStringLiteral("two_sides")}, {QStringLiteral("angle1"), degrees(one)},
                                                         {QStringLiteral("angle2"), degrees(two)}};
            def = QJsonObject{{QStringLiteral("type"), QStringLiteral("revolve")}, {QStringLiteral("surface"), true},
                              {QStringLiteral("profiles"), QJsonArray()},
                              {QStringLiteral("curves"), QJsonObject{{QStringLiteral("sketch"), uid}, {QStringLiteral("curves"), curves}}},
                              {QStringLiteral("axis"), axis.value}, {QStringLiteral("extent"), extent},
                              {QStringLiteral("operation"), QStringLiteral("new_body")}};
        } else {
            def = QJsonObject{{QStringLiteral("type"), QStringLiteral("curve_revolve")}, {QStringLiteral("curve"), profile.value},
                              {QStringLiteral("axis"), axis.value}, {QStringLiteral("angle1"), degrees(one)}};
            if (two > 1e-9) {
                def.insert(QStringLiteral("angle2"), degrees(two));
            }
        }
        take_back();
        if (!edit_uid.isEmpty() && state->old_type != def.value(QStringLiteral("type")).toString()) {
            return QCoreApplication::translate("cadcat", "The kind of profile of an existing surface cannot be changed: make a new one");
        }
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed surface leaves nothing behind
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the surface as it would be") : error);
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Revolution surface added") : QCoreApplication::translate("cadcat", "Revolution surface edited"));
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
        viewer->set_sketch_picking(false);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    connect(viewer, &NgViewer::sketch_picked, dialog, [doc](const QString &uid) {
        if (doc->sketch_listener) {
            doc->sketch_listener(uid);
        }
    });
    viewer->set_sketch_picking(true);
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            state->old_type = def.value(QStringLiteral("type")).toString();
            state->made = edit_uid;
            // An angle parameter is kept in radians.
            const auto degrees_of = [query](const QJsonValue &value) {
                double radians = value.toDouble();
                if (value.isString()) {
                    for (const QJsonValue &row : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (row.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            radians = row.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return radians * 180.0 / M_PI;
            };
            double one = 360.0, two = 0.0;
            Element profile;
            if (state->old_type == QLatin1String("curve_revolve")) {
                profile.value = def.value(QStringLiteral("curve"));
                one = degrees_of(def.value(QStringLiteral("angle1")));
                two = def.contains(QStringLiteral("angle2")) ? degrees_of(def.value(QStringLiteral("angle2"))) : 0.0;
            } else {
                profile.value = def.value(QStringLiteral("curves")).toObject().value(QStringLiteral("sketch"));
                profile.sketch = true;
                const QJsonObject extent = def.value(QStringLiteral("extent")).toObject();
                if (extent.value(QStringLiteral("type")).toString() == QLatin1String("two_sides")) {
                    one = degrees_of(extent.value(QStringLiteral("angle1")));
                    two = degrees_of(extent.value(QStringLiteral("angle2")));
                }
            }
            profile.label = name_of(profile.value.toString());
            state->field[PROFILE] = profile;
            const QJsonValue held = def.value(QStringLiteral("axis"));
            const QJsonObject object = held.toObject();
            const QString text = held.toString();
            const QString label = object.contains(QStringLiteral("edge"))     ? QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edge")).toString()))
                                  : object.contains(QStringLiteral("sketch")) ? QCoreApplication::translate("cadcat", "Sketch axis")
                                  : text.startsWith(QLatin1Char('F'))         ? name_of(text)
                                                                              : text;
            state->field[AXIS] = Element{held, label, false};
            angle1->setValue(one);
            angle2->setValue(two);
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        // Selected before the command, in the tree or in the view: a sketch is the profile wherever it stands in the
        // selection; of the others a curve that is no line comes first, so that a line left over is the axis.
        QStringList held = rows_at_start;
        if (held.isEmpty() && !row_at_start.isEmpty()) {
            held << row_at_start;
        }
        for (const QString &uid : held_at_start.constructions) {
            held << uid.section(QLatin1Char(':'), 0, 0);
        }
        held.removeDuplicates();
        const auto rank = [feature_of](const QString &uid) {
            try {
                const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
                return type == QLatin1String("sketch") ? 0 : type == QLatin1String("line") ? 2 : 1;
            } catch (const KernelError &) {
                return 3;
            }
        };
        std::stable_sort(held.begin(), held.end(), [rank](const QString &a, const QString &b) { return rank(a) < rank(b); });
        for (const QString &uid : held) {
            const int kind = rank(uid);
            if (kind == 0) {
                take_sketch(uid);
            } else if (kind < 3) {
                take_datum(uid);
            }
        }
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            if (pick.kind == QLatin1String("edge") && state->field[AXIS].empty()) {
                take_edge(pick);
            }
        }
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Revolve: click the profile (a sketch or a curve), then the axis"));
}

// Diagnostics (CADCAT_DEBUG_REVOLVE=<log file>): the window driven on the opened part as a person drives it - the profile
// and the axis selected in the tree first, then OK - for a curve and for a sketch, with Undo, Redo and an edit.
void NgShell::debug_revolve() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_REVOLVE"));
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
    const auto features = [ask] { return ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray(); };
    const auto of_type = [features](const QString &type) {
        QStringList uids;
        for (const QJsonValue &row : features()) {
            if (row.toObject().value(QStringLiteral("type")).toString() == type) {
                uids << row.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        return uids;
    };
    const auto state = [&](const QString &when) {
        QStringList rows;
        for (const QJsonValue &row : features()) {
            const QJsonObject o = row.toObject();
            const QString type = o.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("revolve") || type == QLatin1String("curve_revolve")) {
                const QJsonObject def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(o.value(QStringLiteral("uid")).toString())).object();
                rows << QString::fromUtf8(QJsonDocument(def.value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact));
            }
        }
        double area = 0.0;
        QStringList uids;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
            uids << body.toObject().value(QStringLiteral("uid")).toString();
        }
        for (const QString &uid : uids) {
            for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray()) {
                area += body.toObject().value(QStringLiteral("area")).toDouble();
            }
        }
        say(QStringLiteral("%1: %2 features, %3 bodies, area %4, undo depth %5 %6").arg(when).arg(features().size()).arg(uids.size()).arg(area, 0, 'f', 2)
                .arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()).arg(rows.join(QStringLiteral(" "))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Revolution Surface Definition"))) {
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
            if (edit->isReadOnly()) {
                texts << edit->text();
            }
        }
        QStringList angles;
        for (QDoubleSpinBox *box : dialog->findChildren<QDoubleSpinBox *>()) {
            angles << box->text();
        }
        say(QStringLiteral("window: fields [%1], angles [%2], press %3").arg(texts.join(QStringLiteral(" | ")), angles.join(QStringLiteral(" | ")), name));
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
    const auto open_with = [&](const QStringList &selected) {
        doc->tree->expand_all();
        doc->tree->select_many_by_data(Qt::UserRole + 1, selected);   // (NgShell.cpp: UidRole)
        revolve_surface_dialog(*doc);
        QCoreApplication::processEvents();
    };
    const auto undo_redo = [&](const char *command) {
        run(QJsonObject{{QStringLiteral("cmd"), QLatin1String(command)}});
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        state(QLatin1String(command));
    };
    const auto edit_angle = [&](const QString &uid, double value) {
        revolve_surface_dialog(*doc, uid);
        QCoreApplication::processEvents();
        if (QDialog *dialog = window()) {
            dialog->findChildren<QDoubleSpinBox *>().at(0)->setValue(value);
        }
        press(QStringLiteral("OK"));
        state(QStringLiteral("edited to %1").arg(value));
    };

    state(QStringLiteral("start"));
    const QStringList lines = of_type(QStringLiteral("line"));
    const QStringList splines = of_type(QStringLiteral("spline"));
    if (!lines.isEmpty() && !splines.isEmpty()) {
        for (const QString &line : lines) {
            open_with({line, splines.first()});
            press(QStringLiteral("OK"));
            state(QStringLiteral("spline about %1").arg(line));
        }
        const QStringList made = of_type(QStringLiteral("curve_revolve"));
        if (!made.isEmpty()) {
            undo_redo("undo");
            undo_redo("redo");
            edit_angle(made.last(), 90.0);
        }
    }
    // A sketch on zx: a slanting line beside the axis, turned about a line of the part.
    const QString sketch = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.create")}, {QStringLiteral("plane"), QStringLiteral("xz")}}).value(QStringLiteral("uid")).toString();
    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_line")}, {QStringLiteral("sketch"), sketch},
                    {QStringLiteral("start"), QJsonArray{30, 0}}, {QStringLiteral("end"), QJsonArray{40, 25}}});
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    state(QStringLiteral("sketch made"));
    if (!lines.isEmpty()) {
        open_with({lines.first(), sketch});
        press(QStringLiteral("Preview"));
        press(QStringLiteral("OK"));
        state(QStringLiteral("sketch revolved"));
        undo_redo("undo");
        undo_redo("redo");
        const QStringList made = of_type(QStringLiteral("revolve"));
        if (!made.isEmpty()) {
            edit_angle(made.last(), 180.0);
        }
        open_with({lines.first(), sketch});
        press(QStringLiteral("Preview"));
        press(QStringLiteral("Cancel"));
        state(QStringLiteral("preview and cancel"));
    }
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
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_REVOLVE_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_REVOLVE_SHOT"));
    }
}

} // namespace cadcat
