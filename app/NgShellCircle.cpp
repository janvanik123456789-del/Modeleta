// SPDX-License-Identifier: MIT
//
// The classic Circle Definition (Wireframe), full circles. Types: center and radius, center and point, two points and radius, three points,
// center and tangent (the other classic CAD types are left out, the user's choice). A circle lies on a support - a plane, a flat or curved face -
// except one through three points. The partial arc stands grey for now. The picks are made while the dialog is open and the circle is
// drawn again after every change. The kernel's feature is `circle` (core/model/src/features/circle.rs).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPanel.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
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

class CircleFieldClickFilter : public QObject {
public:
    CircleFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::circle_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    enum Field { POINT1, POINT2, POINT3, SUPPORT, TANGENT, FieldCount };
    struct Element {
        QJsonValue value;
        QString label;
        bool empty() const { return value.isUndefined() || value.isNull(); }
    };
    struct State {
        std::array<Element, 5> field;
        int active = 0;
        QJsonValue radius_kept;   // what an edited circle held (a parameter), kept while the number stays
        double radius_shown = 0.0;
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

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("circle_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Circle Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(430);
    auto *layout = new QVBoxLayout(dialog);
    auto *columns = new QHBoxLayout;
    layout->addLayout(columns);
    auto *form = new QFormLayout;
    columns->addLayout(form, 1);

    auto *type = new QComboBox(dialog);
    type->addItem(QCoreApplication::translate("cadcat", "Center and radius"), QStringLiteral("center_radius"));
    type->addItem(QCoreApplication::translate("cadcat", "Center and point"), QStringLiteral("center_point"));
    type->addItem(QCoreApplication::translate("cadcat", "Two points and radius"), QStringLiteral("two_points_radius"));
    type->addItem(QCoreApplication::translate("cadcat", "Three points"), QStringLiteral("three_points"));
    type->addItem(QCoreApplication::translate("cadcat", "Center and tangent"), QStringLiteral("center_tangent"));
    form->addRow(QCoreApplication::translate("cadcat", "Circle type:"), type);

    std::array<QLineEdit *, FieldCount> edits{};
    std::array<QLabel *, FieldCount> labels{};
    const std::array<QString, FieldCount> titles{QCoreApplication::translate("cadcat", "Center:"), QCoreApplication::translate("cadcat", "Point:"), QCoreApplication::translate("cadcat", "Point 3:"), QCoreApplication::translate("cadcat", "Support:"),
                                                 QCoreApplication::translate("cadcat", "Tangent curve:")};
    const std::array<QString, FieldCount> hints{QCoreApplication::translate("cadcat", "a point"), QCoreApplication::translate("cadcat", "a point"), QCoreApplication::translate("cadcat", "a point"), QCoreApplication::translate("cadcat", "a plane or a face"),
                                                QCoreApplication::translate("cadcat", "a line, a curve or an edge")};
    for (int i = 0; i < FieldCount; ++i) {
        labels[i] = new QLabel(titles[i], dialog);
        edits[i] = new QLineEdit(dialog);
        edits[i]->setReadOnly(true);
        edits[i]->setPlaceholderText(hints[i]);
        edits[i]->setProperty("active", false);
        form->addRow(labels[i], edits[i]);
    }
    auto *radius_label = new QLabel(QCoreApplication::translate("cadcat", "Radius:"), dialog);
    auto *radius = new QDoubleSpinBox(dialog);
    radius->setRange(0.001, 1.0e7);
    radius->setDecimals(3);
    radius->setValue(20.0);
    radius->setSuffix(QStringLiteral(" mm"));
    radius->setKeyboardTracking(false);   // the circle follows a number when it is finished
    form->addRow(radius_label, radius);
    auto *next = new QPushButton(QCoreApplication::translate("cadcat", "Next Solution"), dialog);
    next->setCheckable(true);
    next->setAutoDefault(false);
    form->addRow(QString(), next);

    // Circle Limitations: only the full circle for now.
    auto *limits = new QGroupBox(QCoreApplication::translate("cadcat", "Circle Limitations"), dialog);
    auto *limits_form = new QFormLayout(limits);
    auto *kinds = new QHBoxLayout;
    auto *arc = new QPushButton(QCoreApplication::translate("cadcat", "Arc"), limits);
    auto *full = new QPushButton(QCoreApplication::translate("cadcat", "Full circle"), limits);
    for (QPushButton *button : {arc, full}) {
        button->setCheckable(true);
        button->setAutoDefault(false);
        kinds->addWidget(button);
    }
    full->setChecked(true);
    connect(full, &QPushButton::clicked, dialog, [full] { full->setChecked(true); });
    arc->setEnabled(false);
    arc->setToolTip(QCoreApplication::translate("cadcat", "Comes later"));
    limits_form->addRow(kinds);
    const QString end_label = QCoreApplication::translate("cadcat", "End:");
    for (const QString &text : {QCoreApplication::translate("cadcat", "Start:"), end_label}) {
        auto *angle = new QDoubleSpinBox(limits);
        angle->setRange(-360.0, 360.0);
        angle->setSuffix(QStringLiteral(" deg"));
        angle->setValue(text == end_label ? 180.0 : 0.0);
        angle->setEnabled(false);
        limits_form->addRow(text, angle);
    }
    columns->addWidget(limits, 0, Qt::AlignTop);
    limits->setProperty(kUnmadeProperty, true);   // only the full circle is made yet

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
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

    // ---- Which fields the type has
    const auto mode = [type] { return type->currentData().toString(); };
    const auto uses = [mode](int i) {
        const QString m = mode();
        switch (i) {
        case POINT1:
            return true;
        case POINT2:
            return m == QLatin1String("center_point") || m == QLatin1String("two_points_radius") || m == QLatin1String("three_points");
        case POINT3:
            return m == QLatin1String("three_points");
        case SUPPORT:
            return m != QLatin1String("three_points");
        default:
            return m == QLatin1String("center_tangent");
        }
    };
    const auto takes_radius = [mode] { return mode() == QLatin1String("center_radius") || mode() == QLatin1String("two_points_radius"); };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    const auto show = [dialog, state, edits, labels, uses, takes_radius, mode, radius, radius_label, next] {
        const QString m = mode();
        const bool by_points = m == QLatin1String("two_points_radius") || m == QLatin1String("three_points");
        labels[POINT1]->setText(by_points ? QCoreApplication::translate("cadcat", "Point 1:") : QCoreApplication::translate("cadcat", "Center:"));
        labels[POINT2]->setText(by_points ? QCoreApplication::translate("cadcat", "Point 2:") : QCoreApplication::translate("cadcat", "Point:"));
        for (int i = 0; i < FieldCount; ++i) {
            labels[i]->setVisible(uses(i));
            edits[i]->setVisible(uses(i));
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
        radius_label->setVisible(takes_radius());
        radius->setVisible(takes_radius());
        next->setVisible(m == QLatin1String("two_points_radius"));
        dialog->adjustSize();
    };
    // The first field of the type still empty, from `after` on.
    const auto next_empty = [state, uses](int after) {
        for (int step = 1; step <= FieldCount; ++step) {
            const int i = (after + step) % FieldCount;
            if (uses(i) && state->field[i].empty()) {
                return i;
            }
        }
        return after;
    };

    // ---- The circle as the dialog stands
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
    const auto missing = [state, uses, titles]() -> QString {
        for (int i = 0; i < FieldCount; ++i) {
            if (uses(i) && state->field[i].empty()) {
                return i == SUPPORT ? QCoreApplication::translate("cadcat", "Pick the support: a plane or a face") : i == TANGENT ? QCoreApplication::translate("cadcat", "Pick the tangent curve") : QCoreApplication::translate("cadcat", "Pick the points");
            }
        }
        return QString();
    };
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, missing, mode, uses, takes_radius, radius, next, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        const QString lacking = missing();
        if (!lacking.isEmpty()) {
            return lacking;
        }
        QJsonArray points;
        for (int i = POINT1; i <= POINT3; ++i) {
            if (uses(i)) {
                points.append(state->field[i].value);
            }
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("circle")}, {QStringLiteral("mode"), mode()}, {QStringLiteral("points"), points}};
        if (uses(SUPPORT)) {
            def.insert(QStringLiteral("support"), state->field[SUPPORT].value);
        }
        if (uses(TANGENT)) {
            def.insert(QStringLiteral("tangent"), state->field[TANGENT].value);
        }
        if (takes_radius()) {
            const bool kept = !state->radius_kept.isUndefined() && !state->radius_kept.isNull() && std::abs(radius->value() - state->radius_shown) < 1e-9;
            def.insert(QStringLiteral("radius"), kept ? state->radius_kept : QJsonValue(radius->value()));
        }
        if (mode() == QLatin1String("two_points_radius") && next->isChecked()) {
            def.insert(QStringLiteral("other"), true);
        }
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            state->preview = true;
            state->made = edit_uid.isEmpty() ? answer.value(QStringLiteral("uid")).toString() : edit_uid;
            const QString failed = answer.value(QStringLiteral("error")).toString();
            if (!failed.isEmpty()) {
                take_back();
                return failed;
            }
            state->dirty = false;
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto draw = [state, apply, missing, status] {
        state->dirty = true;
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() || !missing().isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error);
    };

    // ---- Picks
    const auto put = [state, show, set_active, next_empty, draw](int which, const Element &element) {
        state->field[which] = element;
        set_active(next_empty(which));
        show();
        draw();
    };
    const auto own = [state](const QString &uid) { return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0) == state->made; };
    // A point goes into the active point field, else the first empty one.
    const auto take_point = [state, uses, put](const Element &element) {
        int which = state->active <= POINT3 && uses(state->active) ? state->active : -1;
        for (int i = POINT1; which < 0 && i <= POINT3; ++i) {
            if (uses(i) && state->field[i].empty()) {
                which = i;
            }
        }
        if (which >= 0) {
            put(which, element);
        }
    };
    const auto take_datum = [query, feature_of, own, uses, take_point, put, status](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QJsonObject feature = feature_of(uid);
                const QString type = feature.value(QStringLiteral("type")).toString();
                if (type == QLatin1String("line") || is_feature_curve(type)) {
                    if (uses(TANGENT)) {
                        put(TANGENT, Element{QJsonObject{{QStringLiteral("feature"), uid}}, feature.value(QStringLiteral("name")).toString(uid)});
                    }
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx");
            const QString name = origin ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid) : datum.value(QStringLiteral("name")).toString(uid);
            if (type == QLatin1String("point")) {
                take_point(Element{uid, name});
            } else if (type == QLatin1String("plane") && uses(SUPPORT)) {
                put(SUPPORT, Element{uid, name});
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    const auto take_picks = [doc, viewer, own, uses, take_point, put] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("vertex")) {
            take_point(Element{QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, vertex_label(*doc, last.body, last.name)});
        } else if (last.kind == QLatin1String("face") && uses(SUPPORT)) {
            put(SUPPORT, Element{QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, QCoreApplication::translate("cadcat", "Face %1").arg(last.name)});
        } else if (last.kind == QLatin1String("edge") && uses(TANGENT)) {
            put(TANGENT, Element{QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("edges"), QJsonArray{last.name}}}, QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name))});
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    // ---- The controls
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new CircleFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    connect(type, &QComboBox::currentIndexChanged, dialog, [show, set_active, next_empty, draw] {
        show();
        set_active(next_empty(FieldCount - 1));
        draw();
    });
    connect(radius, &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
    connect(next, &QPushButton::toggled, dialog, [draw] { draw(); });
    connect(preview, &QPushButton::clicked, dialog, draw);
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, status, alive, edit_uid] {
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
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
            }
            hoist_construction(*doc, edit_uid);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Circle added") : QCoreApplication::translate("cadcat", "Circle edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, dialog, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what the preview made goes
        }
    });
    viewer->set_chain_picking(false);

    // ---- What the dialog opens on
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            const auto element = [doc, query, feature_of](const QJsonValue &value) {
                Element held{value, QCoreApplication::translate("cadcat", "(as defined)")};
                const QJsonObject object = value.toObject();
                QString uid = value.toString();
                if (value.isNull() || value.isUndefined()) {
                    return Element();
                }
                if (object.contains(QStringLiteral("feature"))) {
                    uid = object.value(QStringLiteral("feature")).toString();
                }
                if (uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx")) {
                    held.label = QCoreApplication::translate("cadcat", "%1 plane").arg(uid);
                } else if (!uid.isEmpty()) {
                    try {
                        held.label = uid.contains(QLatin1Char(':'))
                                         ? query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString(uid)
                                         : feature_of(uid).value(QStringLiteral("name")).toString(uid);
                    } catch (const KernelError &) {
                        held.label = uid;
                    }
                } else if (object.contains(QStringLiteral("face"))) {
                    held.label = QCoreApplication::translate("cadcat", "Face %1").arg(object.value(QStringLiteral("face")).toString());
                } else if (object.contains(QStringLiteral("vertex"))) {
                    held.label = vertex_label(*doc, object.value(QStringLiteral("body")).toString(), object.value(QStringLiteral("vertex")).toString());
                } else if (object.contains(QStringLiteral("edges"))) {
                    held.label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edges")).toArray().at(0).toString()));
                }
                return held;
            };
            const QSignalBlocker one(type), two(radius), three(next);
            type->setCurrentIndex(std::max(0, type->findData(def.value(QStringLiteral("mode")).toString())));
            const QJsonArray points = def.value(QStringLiteral("points")).toArray();
            for (int i = 0; i < points.size() && i < 3; ++i) {
                state->field[i] = element(points.at(i));
            }
            state->field[SUPPORT] = element(def.value(QStringLiteral("support")));
            state->field[TANGENT] = element(def.value(QStringLiteral("tangent")));
            next->setChecked(def.value(QStringLiteral("other")).toBool(false));
            const QJsonValue held = def.value(QStringLiteral("radius"));
            if (!held.isUndefined()) {
                double number = held.toDouble(0.0);
                if (held.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == held.toString()) {
                            number = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                radius->setValue(number);
                state->radius_kept = held;
                state->radius_shown = radius->value();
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
    set_active(next_empty(FieldCount - 1));
    if (edit_uid.isEmpty()) {
        status->setText(QCoreApplication::translate("cadcat", "Click the center, then a plane or a face"));
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Circle Definition: click the points and the support"));
}

} // namespace cadcat
