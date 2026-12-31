// SPDX-License-Identifier: MIT
//
// The classic Helix Curve Definition (Wireframe). Types: pitch and revolution, height and pitch, height and revolution; constant pitch only
// (variable pitch and its law stand grey). The starting point gives the radius and where the helix starts, the axis what it turns about;
// the taper angle with Way opens it (outward) or closes it (inward), through the axis into an hourglass as the classic one does. The classic
// Profile is left out, the user's choice. The kernel's
// feature is `helix_curve` (core/model/src/features/helix_curve.rs).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QStandardItemModel>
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
#include <QPushButton>
#include <QRadioButton>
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

class HelixFieldClickFilter : public QObject {
public:
    HelixFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::helix_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    enum Field { START, AXIS, FieldCount };
    enum Number { PITCH, REVOLUTIONS, HEIGHT, ANGLE, TAPER, START_RADIUS, START_CHORD, END_RADIUS, END_CHORD, NumberCount };
    struct Element {
        QJsonValue value;
        QString label;
        bool empty() const { return value.isUndefined() || value.isNull(); }
    };
    struct State {
        std::array<Element, FieldCount> field;
        std::array<QJsonValue, NumberCount> kept;   // what an edited helix held (a parameter), kept while the number stays
        std::array<double, NumberCount> shown{};
        QJsonObject other;   // radius and growth of an edited helix that has no starting point (made elsewhere)
        QString type;        // the type shown before, for the value the new type needs
        QString made;
        int way = -1;        // the way an edited helix had its taper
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
    dialog->setObjectName(QStringLiteral("helix_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Helix Curve Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    auto *type = new QComboBox(dialog);
    type->addItem(QCoreApplication::translate("cadcat", "Pitch and Revolution"), QStringLiteral("pitch_revolutions"));
    type->addItem(QCoreApplication::translate("cadcat", "Height and Pitch"), QStringLiteral("height_pitch"));
    type->addItem(QCoreApplication::translate("cadcat", "Height and Revolution"), QStringLiteral("height_revolutions"));
    form->addRow(QCoreApplication::translate("cadcat", "Helix Type:"), type);

    auto *law_row = new QHBoxLayout;
    auto *constant = new QRadioButton(QCoreApplication::translate("cadcat", "Constant Pitch"), dialog);
    constant->setChecked(true);
    auto *variable = new QRadioButton(QCoreApplication::translate("cadcat", "Variable Pitch"), dialog);
    variable->setEnabled(false);
    variable->setToolTip(QCoreApplication::translate("cadcat", "Comes later"));
    auto *law = new QPushButton(QCoreApplication::translate("cadcat", "Law..."), dialog);
    law->setEnabled(false);
    law->setAutoDefault(false);
    for (QWidget *unmade : {static_cast<QWidget *>(constant), static_cast<QWidget *>(variable), static_cast<QWidget *>(law)}) {
        unmade->setProperty(kUnmadeProperty, true);   // only the constant pitch is made
    }
    law_row->addWidget(constant);
    law_row->addWidget(variable);
    law_row->addStretch();
    law_row->addWidget(law);
    form->addRow(law_row);

    std::array<QDoubleSpinBox *, NumberCount> numbers{};
    std::array<QLabel *, NumberCount> number_labels{};
    const auto make_number = [&](int which, const QString &title, double low, double high, double value, const QString &suffix) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setDecimals(3);
        box->setRange(low, high);
        box->setValue(value);
        box->setSuffix(suffix);
        box->setKeyboardTracking(false);   // the helix follows a number when it is finished
        numbers[which] = box;
        number_labels[which] = new QLabel(title, dialog);
        form->addRow(number_labels[which], box);
    };
    make_number(PITCH, QCoreApplication::translate("cadcat", "Pitch:"), 0.001, 1.0e7, 5.0, QStringLiteral(" mm"));
    make_number(REVOLUTIONS, QCoreApplication::translate("cadcat", "Revolutions:"), 0.001, 10000.0, 2.0, QString());
    make_number(HEIGHT, QCoreApplication::translate("cadcat", "Height:"), 0.001, 1.0e7, 10.0, QStringLiteral(" mm"));

    std::array<QLineEdit *, FieldCount> edits{};
    const std::array<QString, FieldCount> titles{QCoreApplication::translate("cadcat", "Starting Point:"), QCoreApplication::translate("cadcat", "Axis:")};
    const std::array<QString, FieldCount> hints{QCoreApplication::translate("cadcat", "a point"), QCoreApplication::translate("cadcat", "a line, an axis or a straight edge")};
    for (int i = 0; i < FieldCount; ++i) {
        edits[i] = new QLineEdit(dialog);
        edits[i]->setReadOnly(true);
        edits[i]->setPlaceholderText(hints[i]);
        edits[i]->setProperty("active", false);
        form->addRow(titles[i], edits[i]);
    }
    auto *orientation = new QComboBox(dialog);
    orientation->addItem(QCoreApplication::translate("cadcat", "Counterclockwise"), false);   // right-handed about the way it rises
    orientation->addItem(QCoreApplication::translate("cadcat", "Clockwise"), true);
    form->addRow(QCoreApplication::translate("cadcat", "Orientation:"), orientation);
    make_number(ANGLE, QCoreApplication::translate("cadcat", "Starting Angle:"), -3600.0, 3600.0, 0.0, QStringLiteral(" deg"));
    form->addRow(new QLabel(QCoreApplication::translate("cadcat", "Radius variation"), dialog));
    make_number(TAPER, QCoreApplication::translate("cadcat", "Taper Angle:"), 0.0, 89.0, 0.0, QStringLiteral(" deg"));
    auto *way = new QComboBox(dialog);
    way->addItem(QCoreApplication::translate("cadcat", "Inward"), -1);   // the radius shrinks, through the axis if the helix is long enough
    way->addItem(QCoreApplication::translate("cadcat", "Outward"), 1);
    form->addRow(QCoreApplication::translate("cadcat", "Way:"), way);
    // CADCAT: arcs that close the ends, each tangent to the helix, bending towards the axis; given by radius and chord.
    std::array<QCheckBox *, 2> closing{};
    for (int end = 0; end < 2; ++end) {
        closing[end] = new QCheckBox(end == 0 ? QCoreApplication::translate("cadcat", "Closing radius at the start") : QCoreApplication::translate("cadcat", "Closing radius at the end"), dialog);
        form->addRow(closing[end]);
        make_number(end == 0 ? START_RADIUS : END_RADIUS, QCoreApplication::translate("cadcat", "    Radius:"), 0.001, 1.0e7, 7.0, QStringLiteral(" mm"));
        make_number(end == 0 ? START_CHORD : END_CHORD, QCoreApplication::translate("cadcat", "    Chord:"), 0.001, 1.0e7, 6.0, QStringLiteral(" mm"));
    }
    auto *reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), dialog);
    reverse->setCheckable(true);
    reverse->setAutoDefault(false);
    form->addRow(reverse);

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
    const auto uses = [mode, closing](int which) {
        const QString m = mode();
        switch (which) {
        case START_RADIUS:
        case START_CHORD:
            return closing[0]->isChecked();
        case END_RADIUS:
        case END_CHORD:
            return closing[1]->isChecked();
        case PITCH:
            return m != QLatin1String("height_revolutions");
        case REVOLUTIONS:
            return m != QLatin1String("height_pitch");
        case HEIGHT:
            return m != QLatin1String("pitch_revolutions");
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

    // ---- The helix as the dialog stands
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
        if (state->field[AXIS].empty()) {
            return state->field[START].empty() ? QCoreApplication::translate("cadcat", "Pick the starting point and the axis") : QCoreApplication::translate("cadcat", "Pick the axis");
        }
        if (state->field[START].empty() && state->other.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the starting point");
        }
        return QString();
    };
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, missing, uses, numbers, way, orientation, reverse, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        const QString lacking = missing();
        if (!lacking.isEmpty()) {
            return lacking;
        }
        // A number as the dialog shows it, or the parameter an edited helix held while the number stays.
        const auto number = [state, numbers, way](int which) {
            const bool kept = !state->kept[which].isUndefined() && !state->kept[which].isNull() && std::abs(numbers[which]->value() - state->shown[which]) < 1e-9
                              && (which != TAPER || way->currentData().toInt() == state->way);
            if (kept) {
                return state->kept[which];
            }
            // An angle goes with its unit (a bare number is read as radians); the kernel's taper angle is signed, Way gives the sign.
            if (which == ANGLE || which == TAPER) {
                const double degrees = numbers[which]->value() * (which == TAPER ? way->currentData().toInt() : 1);
                return QJsonValue(QStringLiteral("%1 deg").arg(degrees, 0, 'g', 12));
            }
            return QJsonValue(numbers[which]->value());
        };
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("helix_curve")}, {QStringLiteral("axis"), state->field[AXIS].value}};
        if (!state->field[START].empty()) {
            def.insert(QStringLiteral("start_point"), state->field[START].value);
        } else {
            for (auto it = state->other.begin(); it != state->other.end(); ++it) {
                def.insert(it.key(), it.value());
            }
        }
        const std::array<const char *, NumberCount> keys{"pitch", "revolutions", "height", "start_angle", "taper_angle",
                                                               "start_radius", "start_chord", "end_radius", "end_chord"};
        for (int i = 0; i < NumberCount; ++i) {
            const bool zero = (i == ANGLE || i == TAPER) && numbers[i]->value() == 0.0;
            if (uses(i) && !zero) {
                def.insert(QLatin1String(keys[i]), number(i));
            }
        }
        if (def.contains(QStringLiteral("taper_angle"))) {
            def.remove(QStringLiteral("growth"));
        }
        if (orientation->currentData().toBool()) {
            def.insert(QStringLiteral("left_handed"), true);
        }
        if (reverse->isChecked()) {
            def.insert(QStringLiteral("flip"), true);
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

    // ---- Picks: a point is the starting point, a straight element the axis
    const auto put = [state, show, set_active, draw](int which, const Element &element) {
        state->field[which] = element;
        const int other = which == START ? AXIS : START;
        set_active(state->field[other].empty() ? other : which);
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
                    put(AXIS, Element{uid, feature.value(QStringLiteral("name")).toString(uid)});
                    return;
                }
                if (is_feature_curve(type)) {
                    status->setText(QCoreApplication::translate("cadcat", "The axis is a straight element: a line, an axis or a straight edge"));
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            const QString name = datum.value(QStringLiteral("name")).toString(uid);
            if (type == QLatin1String("point")) {
                put(START, Element{uid, name});
            } else if (type == QLatin1String("axis")) {
                put(AXIS, Element{uid, name});
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    const auto take_picks = [doc, viewer, own, put] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("vertex")) {
            put(START, Element{QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, vertex_label(*doc, last.body, last.name)});
        } else if (last.kind == QLatin1String("edge")) {
            put(AXIS, Element{doc->document->edge_reference(last.body, last.name, last.ends), QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name))});
        } else if (last.kind == QLatin1String("face")) {
            put(AXIS, Element{QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, QCoreApplication::translate("cadcat", "Face %1").arg(short_name(last.name))});   // a round face's axis
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    // ---- The controls
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new HelixFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    connect(type, &QComboBox::currentIndexChanged, dialog, [state, mode, numbers, show, draw] {
        // The value the new type shows follows from the two of the old one: the helix stays as it was.
        const double pitch = numbers[PITCH]->value(), turns = numbers[REVOLUTIONS]->value(), height = numbers[HEIGHT]->value();
        const auto follow = [numbers](int which, double value) {
            const QSignalBlocker quiet(numbers[which]);
            numbers[which]->setValue(value);
        };
        if (state->type == QLatin1String("pitch_revolutions")) {
            follow(HEIGHT, pitch * turns);
        } else if (state->type == QLatin1String("height_pitch")) {
            follow(REVOLUTIONS, height / pitch);
        } else {
            follow(PITCH, height / turns);
        }
        state->type = mode();
        show();
        draw();
    });
    for (QDoubleSpinBox *box : numbers) {
        connect(box, &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
    }
    connect(way, &QComboBox::currentIndexChanged, dialog, [draw] { draw(); });
    for (QCheckBox *box : closing) {
        connect(box, &QCheckBox::toggled, dialog, [show, draw] {
            show();
            draw();
        });
    }
    connect(orientation, &QComboBox::currentIndexChanged, dialog, [draw] { draw(); });
    connect(reverse, &QPushButton::toggled, dialog, [draw] { draw(); });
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Helix added") : QCoreApplication::translate("cadcat", "Helix edited"));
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
                    try {
                        held.label = uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))
                                         ? feature_of(uid).value(QStringLiteral("name")).toString(uid)
                                         : query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString(uid);
                    } catch (const KernelError &) {
                        held.label = uid;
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
            const std::array<const char *, NumberCount> keys{"pitch", "revolutions", "height", "start_angle", "taper_angle",
                                                               "start_radius", "start_chord", "end_radius", "end_chord"};
            const bool has_height = def.contains(QStringLiteral("height"));
            {
                const QSignalBlocker one(type), two(orientation), three(reverse);
                type->setCurrentIndex(!has_height ? 0 : def.contains(QStringLiteral("pitch")) ? 1 : 2);
                orientation->setCurrentIndex(def.value(QStringLiteral("left_handed")).toBool(false) ? 1 : 0);
                reverse->setChecked(def.value(QStringLiteral("flip")).toBool(false));
            }
            for (int end = 0; end < 2; ++end) {
                const QSignalBlocker quiet(closing[end]);
                closing[end]->setChecked(def.contains(end == 0 ? QStringLiteral("start_radius") : QStringLiteral("end_radius")));
            }
            state->field[START] = element(def.value(QStringLiteral("start_point")));
            state->field[AXIS] = element(def.value(QStringLiteral("axis")));
            for (const char *key : {"radius", "growth"}) {
                if (def.contains(QLatin1String(key))) {
                    state->other.insert(QLatin1String(key), def.value(QLatin1String(key)));
                }
            }
            if (state->field[START].empty() && state->other.isEmpty()) {
                state->other.insert(QStringLiteral("axis"), def.value(QStringLiteral("axis")));   // a face gives the radius
            }
            for (int i = 0; i < NumberCount; ++i) {
                const QJsonValue held = def.value(QLatin1String(keys[i]));
                if (held.isUndefined()) {
                    continue;
                }
                double value = held.toDouble(0.0);
                if (held.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == held.toString()) {
                            value = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                if (i == ANGLE || i == TAPER) {
                    value *= 180.0 / M_PI;   // the kernel holds radians
                }
                const QSignalBlocker quiet(numbers[i]);
                if (i == TAPER) {
                    const QSignalBlocker still(way);
                    way->setCurrentIndex(value > 0.0 ? 1 : 0);
                    state->way = way->currentData().toInt();
                    value = std::abs(value);
                }
                numbers[i]->setValue(value);
                state->kept[i] = held;
                state->shown[i] = numbers[i]->value();
            }
            state->made = edit_uid;
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    state->type = mode();
    show();
    set_active(state->field[START].empty() ? START : AXIS);
    if (edit_uid.isEmpty()) {
        status->setText(QCoreApplication::translate("cadcat", "Click the starting point, then the axis"));
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Helix Curve Definition: click the starting point and the axis"));
}

// Diagnostics (CADCAT_DEBUG_HELIX=<log file>): on an empty part a point and a line are made and the window is driven as a person drives
// it - both selected in the tree first, then OK - for the three types, with Undo, Redo, an edit, Cancel and a STEP and IGES export.
void NgShell::debug_helix() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    const QString log_path = qEnvironmentVariable("CADCAT_DEBUG_HELIX");
    QFile log(log_path);
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto run = [doc, say](const char *command) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(command))).object();
        } catch (const KernelError &error) {
            say(QStringLiteral("kernel: %1").arg(QString::fromStdString(error.what())));
            return QJsonObject();
        }
    };
    const auto features = [ask] { return ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray(); };
    const auto helices = [features] {
        QStringList uids;
        for (const QJsonValue &row : features()) {
            if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("helix_curve")) {
                uids << row.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        return uids;
    };
    const auto state = [&](const QString &when) {
        QStringList rows;
        for (const QString &uid : helices()) {
            rows << QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact));
        }
        say(QStringLiteral("%1: %2 features, undo depth %3 %4").arg(when).arg(features().size())
                .arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()).arg(rows.join(QStringLiteral(" "))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Helix Curve Definition"))) {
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
            if (edit->isReadOnly() && edit->placeholderText().size() > 0) {
                texts << edit->text();
            }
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
    const auto choose = [&](int type) {
        if (QDialog *dialog = window()) {
            dialog->findChildren<QComboBox *>().at(0)->setCurrentIndex(type);
            QCoreApplication::processEvents();
        }
    };
    const auto refresh = [this, doc] {
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        QCoreApplication::processEvents();
    };

    const QString point = run(R"({"cmd":"add_feature","def":{"type":"construction_point","definition":{"type":"fixed","point":[20,0,0]}}})").value(QStringLiteral("uid")).toString();
    const QString top = run(R"({"cmd":"add_feature","def":{"type":"construction_point","definition":{"type":"fixed","point":[0,0,40]}}})").value(QStringLiteral("uid")).toString();
    const QString low = run(R"({"cmd":"add_feature","def":{"type":"construction_point","definition":{"type":"fixed","point":[0,0,0]}}})").value(QStringLiteral("uid")).toString();
    const QString line = run(QStringLiteral(R"({"cmd":"add_feature","def":{"type":"line","definition":{"type":"two_points","point1":"%1","point2":"%2"}}})").arg(low, top).toUtf8().constData())
                             .value(QStringLiteral("uid")).toString();
    refresh();
    state(QStringLiteral("start"));
    const auto open_new = [&] {
        doc->tree->expand_all();
        doc->tree->select_many_by_data(Qt::UserRole + 1, {point, line});   // (NgShell.cpp: UidRole)
        tree_multi_ = true;   // as Ctrl+click in the tree leaves it
        helix_dialog(*doc, QString());
        QCoreApplication::processEvents();
    };
    open_new();
    press(QStringLiteral("Preview"));
    press(QStringLiteral("OK"));
    state(QStringLiteral("pitch and revolution"));
    refresh();
    run(R"({"cmd":"undo"})");
    refresh();
    state(QStringLiteral("undo"));
    run(R"({"cmd":"redo"})");
    refresh();
    state(QStringLiteral("redo"));
    const QStringList made = helices();
    if (!made.isEmpty()) {
        for (int type : {1, 2}) {
            helix_dialog(*doc, made.last());
            QCoreApplication::processEvents();
            choose(type);
            press(QStringLiteral("OK"));
            state(QStringLiteral("edited, type %1").arg(type));
        }
        helix_dialog(*doc, made.last());
        QCoreApplication::processEvents();
        if (QDialog *dialog = window()) {
            dialog->findChildren<QDoubleSpinBox *>().at(4)->setValue(15.0);   // the taper angle
            dialog->findChildren<QComboBox *>().at(1)->setCurrentIndex(1);    // clockwise
            dialog->findChildren<QComboBox *>().at(2)->setCurrentIndex(1);    // outward
        }
        press(QStringLiteral("OK"));
        state(QStringLiteral("taper 15 outward, clockwise"));
    }
    open_new();
    press(QStringLiteral("Preview"));
    press(QStringLiteral("Cancel"));
    state(QStringLiteral("preview and cancel"));
    // The classic example: from (50,0,0), pitch 20, 9 turns, taper 30 deg inward - through the axis, an hourglass.
    const QString far = run(R"({"cmd":"add_feature","def":{"type":"construction_point","definition":{"type":"fixed","point":[50,0,0]}}})").value(QStringLiteral("uid")).toString();
    refresh();
    helix_dialog(*doc, QString());
    QCoreApplication::processEvents();
    if (window() != nullptr && doc->construction_listener) {
        doc->construction_listener(far);
        doc->construction_listener(line);
        const QList<QDoubleSpinBox *> boxes = window()->findChildren<QDoubleSpinBox *>();
        boxes.at(0)->setValue(20.0);
        boxes.at(1)->setValue(9.0);
        boxes.at(4)->setValue(30.0);
    }
    press(QStringLiteral("OK"));
    state(QStringLiteral("hourglass"));
    // Opened again: the angle and the way come back as they were typed, and OK changes nothing.
    for (const QString &uid : helices()) {
        helix_dialog(*doc, uid);
        QCoreApplication::processEvents();
        if (QDialog *dialog = window()) {
            say(QStringLiteral("opened: taper %1, way %2, orientation %3").arg(dialog->findChildren<QDoubleSpinBox *>().at(4)->text(),
                    dialog->findChildren<QComboBox *>().at(2)->currentText(), dialog->findChildren<QComboBox *>().at(1)->currentText()));
        }
        press(QStringLiteral("OK"));
    }
    state(QStringLiteral("opened and OK"));
    for (const char *format : {"step", "iges"}) {
        const QString path = log_path + (qstrcmp(format, "step") == 0 ? QStringLiteral(".stp") : QStringLiteral(".igs"));
        const QString error = export_file(*doc, path, QLatin1String(format), QStringLiteral("ap214"), QStringLiteral("mm"), true);
        say(QStringLiteral("export %1: %2").arg(QLatin1String(format), error.isEmpty() ? QStringLiteral("ok") : error));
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
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_HELIX_SHOT")) {
        // A wide helix of many turns, for the eye: it is drawn smooth at any diameter.
        run(R"({"cmd":"add_feature","def":{"type":"helix_curve","axis":"z","radius":200,"pitch":8,"revolutions":12}})");
        refresh();
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_HELIX_SHOT"));
    }
    say(QStringLiteral("done"));
}

} // namespace cadcat
