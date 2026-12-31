// SPDX-License-Identifier: MIT
//
// The classic Spiral Curve Definition (Wireframe). Support, Center point, Reference direction, Start radius, Orientation and the three
// types: Angle & Radius, Angle & Pitch, Radius & Pitch. Beyond classic CAD the beginning can be moved: the centre by H and V on the
// support (no centre point: the origin), the first point by the Start angle. The kernel's feature is `spiral_curve`
// (core/model/src/features/spiral_curve.rs).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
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

class SpiralFieldClickFilter : public QObject {
public:
    SpiralFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::spiral_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    enum Field { SUPPORT, CENTER, REFERENCE, SURFACE, FieldCount };
    enum Number { OFFSET_H, OFFSET_V, START_RADIUS, START_ANGLE, END_ANGLE, REVOLUTIONS, END_RADIUS, PITCH, NumberCount };
    struct Element {
        QJsonValue value;
        QString label;
        bool empty() const { return value.isUndefined() || value.isNull(); }
    };
    struct State {
        std::array<Element, FieldCount> field;
        std::array<QJsonValue, NumberCount> kept;   // what an edited spiral held (a parameter), kept while the number stays
        std::array<double, NumberCount> shown{};
        QString type;   // the type shown before, for the values the new type needs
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
    dialog->setObjectName(QStringLiteral("spiral_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Spiral Curve Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    std::array<QLineEdit *, FieldCount> edits{};
    const std::array<QString, FieldCount> titles{QCoreApplication::translate("cadcat", "Support:"), QCoreApplication::translate("cadcat", "Center point:"), QCoreApplication::translate("cadcat", "Reference direction:"), QCoreApplication::translate("cadcat", "Surface:")};
    const std::array<QString, FieldCount> hints{QCoreApplication::translate("cadcat", "a plane or a flat face"), QCoreApplication::translate("cadcat", "the origin"), QCoreApplication::translate("cadcat", "the support's own"), QCoreApplication::translate("cadcat", "none: flat (click a surface to wind it on)")};
    for (int i = 0; i < FieldCount; ++i) {
        edits[i] = new QLineEdit(dialog);
        edits[i]->setReadOnly(true);
        edits[i]->setPlaceholderText(hints[i]);
        edits[i]->setProperty("active", false);
        form->addRow(titles[i], edits[i]);
    }

    std::array<QDoubleSpinBox *, NumberCount> numbers{};
    std::array<QLabel *, NumberCount> number_labels{};
    const auto make_number = [&](int which, const QString &title, double low, double high, double value, const QString &suffix) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setDecimals(3);
        box->setRange(low, high);
        box->setValue(value);
        box->setSuffix(suffix);
        box->setKeyboardTracking(false);   // the spiral follows a number when it is finished
        numbers[which] = box;
        number_labels[which] = new QLabel(title, dialog);
        form->addRow(number_labels[which], box);
    };
    const QString mm = QStringLiteral(" mm"), deg = QStringLiteral(" deg");
    make_number(OFFSET_H, QCoreApplication::translate("cadcat", "Center H:"), -1.0e7, 1.0e7, 0.0, mm);
    make_number(OFFSET_V, QCoreApplication::translate("cadcat", "Center V:"), -1.0e7, 1.0e7, 0.0, mm);
    make_number(START_RADIUS, QCoreApplication::translate("cadcat", "Start radius:"), 0.0, 1.0e7, 0.0, mm);
    make_number(START_ANGLE, QCoreApplication::translate("cadcat", "Start angle:"), -3600.0, 3600.0, 0.0, deg);
    auto *orientation = new QComboBox(dialog);
    orientation->addItem(QCoreApplication::translate("cadcat", "Counterclockwise"), false);
    orientation->addItem(QCoreApplication::translate("cadcat", "Clockwise"), true);
    form->addRow(QCoreApplication::translate("cadcat", "Orientation:"), orientation);
    auto *type = new QComboBox(dialog);
    type->addItem(QCoreApplication::translate("cadcat", "Angle & Radius"), QStringLiteral("angle_radius"));
    type->addItem(QCoreApplication::translate("cadcat", "Angle & Pitch"), QStringLiteral("angle_pitch"));
    type->addItem(QCoreApplication::translate("cadcat", "Radius & Pitch"), QStringLiteral("radius_pitch"));
    form->addRow(QCoreApplication::translate("cadcat", "Type:"), type);
    make_number(END_ANGLE, QCoreApplication::translate("cadcat", "End angle:"), 0.0, 360.0, 0.0, deg);
    make_number(REVOLUTIONS, QCoreApplication::translate("cadcat", "Revolutions:"), 0.0, 10000.0, 3.0, QString());
    make_number(END_RADIUS, QCoreApplication::translate("cadcat", "End radius:"), 0.0, 1.0e7, 30.0, mm);
    make_number(PITCH, QCoreApplication::translate("cadcat", "Pitch:"), 0.001, 1.0e7, 10.0, mm);
    state->type = type->currentData().toString();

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

    // ---- Which numbers the type has
    const auto mode = [type] { return type->currentData().toString(); };
    const auto uses = [mode](int which) {
        const QString m = mode();
        switch (which) {
        case END_ANGLE:
        case REVOLUTIONS:
            return m != QLatin1String("radius_pitch");
        case END_RADIUS:
            return m != QLatin1String("angle_pitch");
        case PITCH:
            return m != QLatin1String("angle_radius");
        default:
            return true;
        }
    };
    const auto set_active = [edits](int which) {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    const auto show = [dialog, state, edits, numbers, number_labels, uses] {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
        for (int i = 0; i < NumberCount; ++i) {
            number_labels[i]->setVisible(uses(i));
            numbers[i]->setVisible(uses(i));
        }
    };

    // ---- The spiral as the dialog stands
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
    const auto missing = [state]() -> QString {
        return state->field[SUPPORT].empty() ? QCoreApplication::translate("cadcat", "Pick the support: a plane or a flat face") : QString();
    };
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, missing, uses, numbers, orientation, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        const QString lacking = missing();
        if (!lacking.isEmpty()) {
            return lacking;
        }
        const auto unchanged = [state, numbers](int which) {
            return !state->kept[which].isUndefined() && !state->kept[which].isNull() && std::abs(numbers[which]->value() - state->shown[which]) < 1e-9;
        };
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("spiral_curve")}, {QStringLiteral("support"), state->field[SUPPORT].value}};
        if (!state->field[CENTER].empty()) {
            def.insert(QStringLiteral("center"), state->field[CENTER].value);
        }
        if (!state->field[REFERENCE].empty()) {
            def.insert(QStringLiteral("reference"), state->field[REFERENCE].value);
        }
        if (!state->field[SURFACE].empty()) {
            def.insert(QStringLiteral("surface"), state->field[SURFACE].value);
        }
        const std::array<const char *, NumberCount> keys{"offset_x", "offset_y", "start_radius", "start_angle", "", "revolutions", "end_radius", "pitch"};
        for (const int i : {OFFSET_H, OFFSET_V, START_RADIUS, START_ANGLE, END_RADIUS, PITCH}) {
            const bool may_be_absent = i == OFFSET_H || i == OFFSET_V || i == START_RADIUS || i == START_ANGLE;
            if (!uses(i) || (may_be_absent && numbers[i]->value() == 0.0)) {
                continue;
            }
            if (unchanged(i)) {
                def.insert(QLatin1String(keys[i]), state->kept[i]);
            } else if (i == START_ANGLE) {
                def.insert(QLatin1String(keys[i]), QStringLiteral("%1 deg").arg(numbers[i]->value(), 0, 'g', 12));   // a bare number is radians
            } else {
                def.insert(QLatin1String(keys[i]), numbers[i]->value());
            }
        }
        if (uses(REVOLUTIONS)) {
            // The classic whole Revolutions and the End angle beyond them: the kernel holds the turns as one number.
            if (unchanged(REVOLUTIONS) && unchanged(END_ANGLE)) {
                def.insert(QStringLiteral("revolutions"), state->kept[REVOLUTIONS]);
            } else {
                def.insert(QStringLiteral("revolutions"), numbers[REVOLUTIONS]->value() + numbers[END_ANGLE]->value() / 360.0);
            }
        }
        if (orientation->currentData().toBool()) {
            def.insert(QStringLiteral("clockwise"), true);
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

    // ---- Picks: a plane or a flat face is the support, a point the centre, a straight element the reference direction
    const auto put = [state, show, set_active, draw](int which, const Element &element) {
        state->field[which] = element;
        set_active(which == SUPPORT && state->field[CENTER].empty() ? CENTER : which);
        show();
        draw();
    };
    const auto own = [state](const QString &uid) { return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0) == state->made; };
    const auto take_datum = [query, feature_of, own, put, status](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QJsonObject feature = feature_of(uid);
                const QString type = feature.value(QStringLiteral("type")).toString();
                if (type == QLatin1String("line")) {
                    put(REFERENCE, Element{uid, feature.value(QStringLiteral("name")).toString(uid)});
                    return;
                }
                if (is_feature_curve(type)) {
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx") || uid == QLatin1String("xz");
            const QString name = origin ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid) : datum.value(QStringLiteral("name")).toString(uid);
            if (type == QLatin1String("plane")) {
                put(SUPPORT, Element{uid, name});
            } else if (type == QLatin1String("point")) {
                put(CENTER, Element{uid, name});
            } else if (type == QLatin1String("axis")) {
                put(REFERENCE, Element{uid, name});
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    // A face clicked while the Surface field is the active one, or a face that is not flat, is what the spiral is wound on.
    const auto take_picks = [doc, viewer, own, put, edits] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("vertex")) {
            put(CENTER, Element{QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, vertex_label(*doc, last.body, last.name)});
        } else if (last.kind == QLatin1String("edge")) {
            put(REFERENCE, Element{doc->document->edge_reference(last.body, last.name, last.ends), QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name))});
        } else if (last.kind == QLatin1String("face") && (edits[SURFACE]->property("active").toBool() || !last.planar)) {
            put(SURFACE, Element{QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("faces"), QJsonArray{last.name}}}, QCoreApplication::translate("cadcat", "Face %1").arg(short_name(last.name))});
        } else if (last.kind == QLatin1String("face")) {
            put(SUPPORT, Element{QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, QCoreApplication::translate("cadcat", "Face %1").arg(short_name(last.name))});
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    // ---- The controls
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new SpiralFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    connect(type, &QComboBox::currentIndexChanged, dialog, [state, mode, numbers, show, draw] {
        // The values the new type shows follow from the old ones: the spiral stays as it was.
        const double from = numbers[START_RADIUS]->value();
        double turns = numbers[REVOLUTIONS]->value() + numbers[END_ANGLE]->value() / 360.0;
        double to = numbers[END_RADIUS]->value(), pitch = numbers[PITCH]->value();
        if (state->type == QLatin1String("angle_radius") && turns > 0.0) {
            pitch = std::abs(to - from) / turns;
        } else if (state->type == QLatin1String("angle_pitch")) {
            to = from + pitch * turns;
        } else if (state->type == QLatin1String("radius_pitch")) {
            turns = std::abs(to - from) / pitch;
        }
        const auto follow = [numbers](int which, double value) {
            const QSignalBlocker quiet(numbers[which]);
            numbers[which]->setValue(value);
        };
        follow(REVOLUTIONS, std::floor(turns + 1e-9));
        follow(END_ANGLE, std::max(0.0, (turns - std::floor(turns + 1e-9)) * 360.0));
        follow(END_RADIUS, to);
        follow(PITCH, pitch);
        state->type = mode();
        show();
        draw();
    });
    for (QDoubleSpinBox *box : numbers) {
        connect(box, &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
    }
    connect(orientation, &QComboBox::currentIndexChanged, dialog, [draw] { draw(); });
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Spiral added") : QCoreApplication::translate("cadcat", "Spiral edited"));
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
                if (value.isNull() || value.isUndefined()) {
                    return Element();
                }
                Element held{value, QCoreApplication::translate("cadcat", "(as defined)")};
                const QJsonObject object = value.toObject();
                const QString uid = value.toString();
                if (!uid.isEmpty()) {
                    held.label = uid;
                    try {
                        held.label = uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))
                                         ? feature_of(uid).value(QStringLiteral("name")).toString(uid)
                                         : query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString(uid);
                    } catch (const KernelError &) {
                    }
                } else if (object.contains(QStringLiteral("face"))) {
                    held.label = QCoreApplication::translate("cadcat", "Face %1").arg(short_name(object.value(QStringLiteral("face")).toString()));
                } else if (object.contains(QStringLiteral("vertex"))) {
                    held.label = vertex_label(*doc, object.value(QStringLiteral("body")).toString(), object.value(QStringLiteral("vertex")).toString());
                } else if (object.contains(QStringLiteral("edges"))) {
                    held.label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edges")).toArray().at(0).toString()));
                }
                return held;
            };
            state->field[SUPPORT] = element(def.value(QStringLiteral("support")));
            state->field[CENTER] = element(def.value(QStringLiteral("center")));
            state->field[REFERENCE] = element(def.value(QStringLiteral("reference")));
            if (def.contains(QStringLiteral("surface"))) {
                state->field[SURFACE] = Element{def.value(QStringLiteral("surface")), QCoreApplication::translate("cadcat", "(as defined)")};
            }
            // A stored number or the parameter it names (angles are radians there).
            const auto number_of = [query](const QJsonValue &held) {
                if (held.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == held.toString()) {
                            return p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return held.toDouble(0.0);
            };
            const auto set = [state, numbers](int which, double value, const QJsonValue &held) {
                const QSignalBlocker quiet(numbers[which]);
                numbers[which]->setValue(value);
                state->kept[which] = held;
                state->shown[which] = numbers[which]->value();
            };
            const std::array<const char *, NumberCount> keys{"offset_x", "offset_y", "start_radius", "start_angle", "", "revolutions", "end_radius", "pitch"};
            for (const int i : {OFFSET_H, OFFSET_V, START_RADIUS, START_ANGLE, END_RADIUS, PITCH}) {
                const QJsonValue held = def.value(QLatin1String(keys[i]));
                if (!held.isUndefined()) {
                    set(i, number_of(held) * (i == START_ANGLE ? 180.0 / M_PI : 1.0), held);
                }
            }
            const QJsonValue turns_held = def.value(QStringLiteral("revolutions"));
            if (!turns_held.isUndefined()) {
                const double turns = number_of(turns_held), whole = std::floor(turns + 1e-9);
                set(REVOLUTIONS, whole, turns_held);
                set(END_ANGLE, std::max(0.0, (turns - whole) * 360.0), turns_held);
            }
            {
                const QSignalBlocker one(type), two(orientation);
                type->setCurrentIndex(turns_held.isUndefined() ? 2 : def.contains(QStringLiteral("pitch")) ? 1 : 0);
                orientation->setCurrentIndex(def.value(QStringLiteral("clockwise")).toBool(false) ? 1 : 0);
            }
            state->type = type->currentData().toString();
            state->made = edit_uid;
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show();
    set_active(state->field[SUPPORT].empty() ? SUPPORT : CENTER);
    if (edit_uid.isEmpty()) {
        status->setText(missing());
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Spiral Curve Definition: click the support, then the center point if it is not the origin"));
}

// Diagnostics (CADCAT_DEBUG_SPIRAL=<log file>): on an empty part a spiral is made through the window, edited, undone and redone, then
// projected onto a curved surface.
void NgShell::debug_spiral() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_SPIRAL"));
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
    // Every curve of the part: its first and last point, its greatest distance from the Z axis, its length and its heights.
    const auto curves = [&](const QString &when) {
        say(QStringLiteral("%1: undo depth %2").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()));
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
            const QJsonObject curve = value.toObject();
            double length = 0.0, reach = 0.0, low = 1e300, high = -1e300;
            std::array<double, 3> first{}, last{};
            bool begun = false;
            QJsonArray runs = curve.value(QStringLiteral("runs")).toArray();
            if (runs.isEmpty()) {
                runs = QJsonArray{curve.value(QStringLiteral("points"))};
            }
            for (const QJsonValue &run_of : runs) {
                bool joined = false;
                for (const QJsonValue &at : run_of.toArray()) {
                    const QJsonArray q = at.toArray();
                    const std::array<double, 3> p{q.at(0).toDouble(), q.at(1).toDouble(), q.at(2).toDouble()};
                    if (joined) {
                        length += std::hypot(p[0] - last[0], p[1] - last[1], p[2] - last[2]);
                    }
                    if (!begun) {
                        first = p;
                        begun = true;
                    }
                    last = p;
                    joined = true;
                    reach = std::max(reach, std::hypot(p[0], p[1]));
                    low = std::min(low, p[2]);
                    high = std::max(high, p[2]);
                }
            }
            say(QStringLiteral("  %1: from (%2, %3, %4)").arg(curve.value(QStringLiteral("uid")).toString())
                    .arg(first[0], 0, 'f', 3).arg(first[1], 0, 'f', 3).arg(first[2], 0, 'f', 3)
                + QStringLiteral(" to (%1, %2, %3)").arg(last[0], 0, 'f', 3).arg(last[1], 0, 'f', 3).arg(last[2], 0, 'f', 3)
                + QStringLiteral(", reach %1, length %2, z %3 .. %4").arg(reach, 0, 'f', 3).arg(length, 0, 'f', 2).arg(low, 0, 'f', 3).arg(high, 0, 'f', 3));
        }
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Spiral Curve Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press = [&](const QString &name) {
        if (window() == nullptr) {
            say(QStringLiteral("no window"));
            return;
        }
        for (QPushButton *button : window()->findChildren<QPushButton *>()) {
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
    // The number boxes in the order they were made: H, V, start radius, start angle, end angle, revolutions, end radius, pitch.
    const auto set = [&](int which, double value) {
        if (window() != nullptr) {
            window()->findChildren<QDoubleSpinBox *>().at(which)->setValue(value);
            QCoreApplication::processEvents();
        }
    };
    refresh_document(*doc, false);
    spiral_dialog(*doc, QString());
    QCoreApplication::processEvents();
    if (doc->plane_listener) {
        doc->plane_listener(QStringLiteral("xy"));
    }
    press(QStringLiteral("OK"));
    curves(QStringLiteral("3 turns to radius 30"));
    QString uid;
    for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
        if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("spiral_curve")) {
            uid = row.toObject().value(QStringLiteral("uid")).toString();
        }
    }
    spiral_dialog(*doc, uid);
    set(0, 100.0);
    set(1, 20.0);
    set(2, 5.0);
    set(3, 90.0);
    press(QStringLiteral("OK"));
    curves(QStringLiteral("moved to (100, 20), starting at radius 5 and 90 degrees"));
    run(QStringLiteral(R"({"cmd":"undo"})"));
    curves(QStringLiteral("undo"));
    run(QStringLiteral(R"({"cmd":"redo"})"));
    curves(QStringLiteral("redo"));
    run(QStringLiteral(R"({"cmd":"undo"})"));
    spiral_dialog(*doc, uid);
    if (window() != nullptr) {
        window()->findChildren<QComboBox *>().at(1)->setCurrentIndex(2);   // Radius & Pitch
    }
    set(7, 5.0);
    press(QStringLiteral("OK"));
    curves(QStringLiteral("radius 30 by a pitch of 5"));
    // A curved surface: an arc on zx extruded to both sides, and the spiral projected down onto it.
    const QString sketch = run(QStringLiteral(R"({"cmd":"sketch.create","plane":"xz"})")).value(QStringLiteral("uid")).toString();
    run(QStringLiteral(R"({"cmd":"sketch.arc","sketch":"%1","mode":"three_point","start":[-40,10],"through":[0,40],"end":[40,10]})").arg(sketch));
    const QString surface = run(QStringLiteral(R"({"cmd":"add_feature","def":{"type":"extrude","surface":true,"operation":"new_body","curves":{"sketch":"%1","curves":["c1"]},)"
                                               R"("extent":{"type":"symmetric","distance":80}}})").arg(sketch)).value(QStringLiteral("uid")).toString();
    run(QStringLiteral(R"({"cmd":"add_feature","def":{"type":"project_curve","curve":"%1","support":{"body":"%2.b0"},"direction":"xy"}})").arg(uid, surface));
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    curves(QStringLiteral("projected onto the surface"));
    const QString half = run(QStringLiteral(R"({"cmd":"sketch.create","plane":"xz"})")).value(QStringLiteral("uid")).toString();
    run(QStringLiteral(R"({"cmd":"sketch.arc","sketch":"%1","mode":"three_point","start":[0,40],"through":[40,0],"end":[0,-40]})").arg(half));
    const QString ball = run(QStringLiteral(R"({"cmd":"add_feature","def":{"type":"revolve","surface":true,"operation":"new_body","curves":{"sketch":"%1","curves":["c1"]},)"
                                            R"("axis":"z","extent":{"type":"full"}}})").arg(half)).value(QStringLiteral("uid")).toString();
    const QString wound = run(QStringLiteral(R"({"cmd":"add_feature","def":{"type":"spiral_curve","support":"xy","revolutions":4,"pitch":10,"surface":{"body":"%1.b0"}}})").arg(ball))
                              .value(QStringLiteral("uid")).toString();
    // How far it leaves the ball, and how far apart the turns are along it: the points where it crosses the half plane of angle 0.
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
        if (value.toObject().value(QStringLiteral("uid")).toString() != wound) {
            continue;
        }
        QJsonArray runs = value.toObject().value(QStringLiteral("runs")).toArray();
        if (runs.isEmpty()) {
            runs = QJsonArray{value.toObject().value(QStringLiteral("points"))};
        }
        double off = 0.0, previous = 0.0;
        QStringList polar;
        bool begun = false;
        std::array<double, 3> last{};
        for (const QJsonValue &run_of : runs) {
            for (const QJsonValue &at : run_of.toArray()) {
                const QJsonArray q = at.toArray();
                const std::array<double, 3> p{q.at(0).toDouble(), q.at(1).toDouble(), q.at(2).toDouble()};
                const double length = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                off = std::max(off, std::abs(length - 40.0));
                if (begun && last[1] < -1e-7 && p[1] >= -1e-7 && p[0] > 0.0) {
                    const double along = 40.0 * std::acos(std::clamp(p[2] / length, -1.0, 1.0));
                    polar << QStringLiteral("%1 (+%2)").arg(along, 0, 'f', 4).arg(along - previous, 0, 'f', 4);
                    previous = along;
                }
                last = p;
                begun = true;
            }
        }
        say(QStringLiteral("on the ball: farthest from it %1 mm; turns cross angle 0 at %2 mm from the pole").arg(off, 0, 'f', 5).arg(polar.join(QStringLiteral(", "))));
    }
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SPIRAL_SHOT")) {
        doc->viewer->set_direction(NgViewer::Direction::Iso);
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_SPIRAL_SHOT"));
    }
    // The surface picked with the mouse in the view: clicks over a grid until the window's Surface field has a face.
    spiral_dialog(*doc, QString());
    QCoreApplication::processEvents();
    if (doc->plane_listener && window() != nullptr) {
        doc->plane_listener(QStringLiteral("xy"));
        QLineEdit *surface_field = nullptr;
        for (QLineEdit *edit : window()->findChildren<QLineEdit *>()) {
            if (edit->placeholderText().startsWith(QLatin1String("none: flat"))) {
                surface_field = edit;
            }
        }
        NgViewer *viewer = doc->viewer;
        for (int y = viewer->height() / 5; surface_field != nullptr && surface_field->text().isEmpty() && y < viewer->height(); y += 25) {
            for (int x = viewer->width() / 3; surface_field->text().isEmpty() && x < viewer->width() * 2 / 3; x += 25) {
                const QPoint at(x, y);
                QMouseEvent press_event(QEvent::MouseButtonPress, at, viewer->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(viewer, &press_event);
                QMouseEvent release(QEvent::MouseButtonRelease, at, viewer->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(viewer, &release);
                QCoreApplication::processEvents();
            }
        }
        set(5, 2.0);
        set(6, 20.0);
        say(QStringLiteral("clicked surface field: %1").arg(surface_field != nullptr ? surface_field->text() : QStringLiteral("none")));
        press(QStringLiteral("OK"));
        curves(QStringLiteral("wound on the clicked face"));
    }
    say(QStringLiteral("done"));
}

} // namespace cadcat
