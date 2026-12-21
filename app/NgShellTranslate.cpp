// SPDX-License-Identifier: MIT
//
// The classic Translate Definition, one form for solids, surfaces and curves (the user's choice): what is picked says what happens.
// A solid is moved where it is and its Body becomes the work object; a surface or a curve is copied (a new Translate element) into
// the Geometrical Set the form shows. The vector is a direction with a distance (a plane gives its normal; a line, an axis, an
// edge, or an axis of an axis system clicked in the view) or point to point. Several elements of one kind make one Undo step.
// The kernel's features are `move` (bodies) and `curve_move` (core/model/src/features/moves.rs, curve_move.rs).
// The classic Coordinates definition and "Repeat object after OK" are not made.
//
// The same window is the classic Symmetry Definition: the reference is a plane, a line or a point, and Result chooses whether the element
// is moved there or a mirrored copy is made (a solid is moved, surfaces and curves are copied unless chosen otherwise). A curve that
// is "moved" is the new curve with the source hidden.
//
// The classic Rotate Definition (Axis-Angle) is a window of its own with the same behaviour: a solid turns where it is, surfaces and
// curves are copied; the axis is a line, an axis, an edge or an axis of an axis system. The classic other two definitions are not made.
//
// The classic Scaling Definition likewise: Reference is a point (any point: it need not belong to the element), Ratio the factor.
//
// The classic Affinity Definition: ratios along the axes of an axis system. Instead of the classic hidden system it takes a real one
// (clicked), or Origin, XY plane and X axis, from which a real Axis System is made with the feature (visible, reusable); with
// nothing picked the part's own axes.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QMouseEvent>
#include <QStandardItemModel>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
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

class TranslateFieldFilter : public QObject {
public:
    TranslateFieldFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

enum TranslateField {
    TRANSLATE_ELEMENTS = 0,
    TRANSLATE_DIRECTION,   // (the axis system of an Affinity)
    TRANSLATE_FROM,
    TRANSLATE_TO,
    AFFINITY_ORIGIN,
    AFFINITY_PLANE,
    AFFINITY_AXIS,
    TRANSLATE_FIELDS
};

// A solid or a surface (a body's uid) or a curve (a feature's uid).
struct TranslateElement {
    QString kind;   // "solid", "surface", "curve"
    QString uid;
    QString label;
};

struct TranslateRef {
    QJsonValue value;
    QString label;
    bool empty() const { return value.isUndefined() || value.isNull(); }
};

} // namespace

void NgShell::translate_dialog(Doc &doc_ref, const QString &edit_uid, int kind) {
    const bool symmetry = kind == TRANSFORM_SYMMETRY;
    const bool turning = kind == TRANSFORM_ROTATE;
    const bool scaling = kind == TRANSFORM_SCALING;
    const bool affine = kind == TRANSFORM_AFFINITY;
    const QString title = symmetry  ? QCoreApplication::translate("cadcat", "Symmetry")
                          : turning ? QCoreApplication::translate("cadcat", "Rotate")
                          : scaling ? QCoreApplication::translate("cadcat", "Scaling")
                          : affine  ? QCoreApplication::translate("cadcat", "Affinity")
                                    : QCoreApplication::translate("cadcat", "Translate");
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;

    struct State {
        std::vector<TranslateElement> elements;
        std::array<TranslateRef, TRANSLATE_FIELDS> ref;   // by field (index 0 unused)
        QString system_made;                            // the Axis System an Affinity made for itself
        std::array<QJsonValue, 3> kept_ratio;
        std::array<double, 3> shown_ratio{1, 1, 1};
        int active = TRANSLATE_ELEMENTS;
        QStringList made;     // the preview's features
        QJsonValue kept_distance;
        double shown_distance = 0;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        bool replaying = false;   // the elements selected before the command are being handed over
        bool result_chosen = false;   // Symmetry: Move or Copy was set by hand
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
    const auto is_solid = [query](const QString &body) {
        for (const QJsonValue &value : query(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            if (value.toObject().value(QStringLiteral("uid")).toString() == body) {
                return value.toObject().value(QStringLiteral("kind")).toString() == QLatin1String("solid");
            }
        }
        return false;
    };

    // ---- The dialog, as classic CAD lays it out
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title + QCoreApplication::translate("cadcat", " Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QListWidget[active=\"true\"] { border: 2px solid #3b78d8; }"));
    dialog->setMinimumWidth(280);
    auto *layout = new QVBoxLayout(dialog);
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *mode = new QComboBox(dialog);
    if (turning) {
        mode->addItem(QCoreApplication::translate("cadcat", "Axis-Angle"));
    } else {
        mode->addItems({QCoreApplication::translate("cadcat", "Direction, distance"), QCoreApplication::translate("cadcat", "Point to point")});
    }
    form->addRow(turning ? QCoreApplication::translate("cadcat", "Definition Mode:") : QCoreApplication::translate("cadcat", "Vector Definition:"), mode);
    auto *elements = new QListWidget(dialog);
    elements->setMaximumHeight(52);
    form->addRow(QCoreApplication::translate("cadcat", "Element:"), elements);
    const auto field = [dialog](const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        return edit;
    };
    std::array<QLineEdit *, TRANSLATE_FIELDS> edits{nullptr, field(QCoreApplication::translate("cadcat", "Plane, line, axis or edge")), field(QCoreApplication::translate("cadcat", "Point or vertex")),
                                                    field(QCoreApplication::translate("cadcat", "Point or vertex")), field(QCoreApplication::translate("cadcat", "Point or vertex")),
                                                    field(QCoreApplication::translate("cadcat", "Plane or planar face")), field(QCoreApplication::translate("cadcat", "Line, axis or edge"))};
    if (symmetry) {
        edits[TRANSLATE_DIRECTION]->setPlaceholderText(QCoreApplication::translate("cadcat", "Plane, line or point"));
    } else if (turning) {
        edits[TRANSLATE_DIRECTION]->setPlaceholderText(QCoreApplication::translate("cadcat", "Line, axis or edge"));
    } else if (scaling) {
        edits[TRANSLATE_DIRECTION]->setPlaceholderText(QCoreApplication::translate("cadcat", "Point or vertex"));
    }
    if (affine) {
        edits[TRANSLATE_DIRECTION]->setPlaceholderText(QCoreApplication::translate("cadcat", "Click an axis system, or fill the three"));
    }
    form->addRow(affine                ? QCoreApplication::translate("cadcat", "Axis system:")
                 : symmetry || scaling ? QCoreApplication::translate("cadcat", "Reference:")
                 : turning             ? QCoreApplication::translate("cadcat", "Axis:")
                                       : QCoreApplication::translate("cadcat", "Direction:"),
                 edits[TRANSLATE_DIRECTION]);
    auto *distance = new QDoubleSpinBox(dialog);
    distance->setRange(-1.0e7, 1.0e7);
    distance->setDecimals(3);
    distance->setSuffix(turning ? QStringLiteral(" deg") : scaling ? QString() : QStringLiteral(" mm"));
    if (scaling) {
        distance->setRange(0.000001, 1.0e6);
        distance->setDecimals(6);
        distance->setSingleStep(0.1);
    }
    distance->setValue(turning ? 90.0 : scaling ? 2.0 : 20.0);
    distance->setKeyboardTracking(false);
    form->addRow(turning ? QCoreApplication::translate("cadcat", "Angle:") : scaling ? QCoreApplication::translate("cadcat", "Ratio:") : QCoreApplication::translate("cadcat", "Distance:"), distance);
    form->addRow(QCoreApplication::translate("cadcat", "Start point:"), edits[TRANSLATE_FROM]);
    form->addRow(QCoreApplication::translate("cadcat", "End point:"), edits[TRANSLATE_TO]);
    form->addRow(QCoreApplication::translate("cadcat", "Origin:"), edits[AFFINITY_ORIGIN]);
    form->addRow(QCoreApplication::translate("cadcat", "XY plane:"), edits[AFFINITY_PLANE]);
    form->addRow(QCoreApplication::translate("cadcat", "X axis:"), edits[AFFINITY_AXIS]);
    std::array<QDoubleSpinBox *, 3> ratio{};
    for (int k = 0; k < 3; ++k) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(0.000001, 1.0e6);
        box->setDecimals(6);
        box->setSingleStep(0.1);
        box->setValue(1.0);
        box->setKeyboardTracking(false);
        ratio[static_cast<size_t>(k)] = box;
        form->addRow(QCoreApplication::translate("cadcat", "Ratio %1:").arg(QLatin1Char("XYZ"[k])), box);
    }
    auto *result = new QComboBox(dialog);
    result->addItems({QCoreApplication::translate("cadcat", "Move"), QCoreApplication::translate("cadcat", "Copy")});
    result->setToolTip(QCoreApplication::translate("cadcat", "Move: the element itself goes to the mirrored place. Copy: it stays and a mirrored one is made"));
    form->addRow(QCoreApplication::translate("cadcat", "Result:"), result);
    auto *into = new QComboBox(dialog);
    into->setToolTip(QCoreApplication::translate("cadcat", "The Geometrical Set the copy goes into"));
    form->addRow(QCoreApplication::translate("cadcat", "Into:"), into);
    auto *hide = new QCheckBox(QCoreApplication::translate("cadcat", "Hide initial element"), dialog);
    layout->addWidget(hide);
    auto *says = new QLabel(dialog);
    says->setWordWrap(true);
    layout->addWidget(says);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = button(QCoreApplication::translate("cadcat", "OK"));
    ok->setDefault(true);
    auto *cancel = button(QCoreApplication::translate("cadcat", "Cancel"));
    auto *preview = button(QCoreApplication::translate("cadcat", "Preview"));
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto solid = [state] { return !state->elements.empty() && state->elements.front().kind == QLatin1String("solid"); };
    // Whether new elements are made beside the sources (else the sources themselves go).
    const auto copies = [symmetry, solid, result] { return symmetry ? result->currentIndex() == 1 : !solid(); };
    const auto show = [state, symmetry, turning, scaling, affine, ratio, edit_uid, form, dialog, mode, elements, edits, distance, into, hide, says, solid, result, copies] {
        if (symmetry && !state->result_chosen && !state->elements.empty()) {
            const QSignalBlocker block(result);
            result->setCurrentIndex(solid() ? 0 : 1);
        }
        elements->clear();
        for (const TranslateElement &element : state->elements) {
            elements->addItem(element.label);
        }
        for (int i = TRANSLATE_DIRECTION; i < TRANSLATE_FIELDS; ++i) {
            edits[static_cast<size_t>(i)]->setText(state->ref[static_cast<size_t>(i)].label);
        }
        const bool points = mode->currentIndex() == 1;
        const auto row = [form](QWidget *w, bool shown) {
            w->setVisible(shown);
            if (QWidget *label = form->labelForField(w)) {
                label->setVisible(shown);
            }
        };
        row(mode, !symmetry && !scaling && !affine);
        for (const int i : {AFFINITY_ORIGIN, AFFINITY_PLANE, AFFINITY_AXIS}) {
            row(edits[static_cast<size_t>(i)], affine && edit_uid.isEmpty());   // (an edited one has its axis system)
        }
        for (QDoubleSpinBox *box : ratio) {
            row(box, affine);
        }
        row(result, symmetry && result->isEnabled());   // (an edited curve: the choice was made with its source)
        row(edits[TRANSLATE_DIRECTION], !points);
        row(distance, !points && !symmetry && !affine);
        row(edits[TRANSLATE_FROM], points);
        row(edits[TRANSLATE_TO], points);
        const bool curve = !state->elements.empty() && state->elements.front().kind == QLatin1String("curve");
        const bool beside = !state->elements.empty() && !solid() && copies();
        // a moved curve is a new element too (its source is hidden), so it goes into a set
        row(into, !state->elements.empty() && !solid() && (copies() || (symmetry && curve)));
        hide->setVisible(beside && !scaling && !affine);   // (the user: not in Scaling)
        says->setText(state->elements.empty() ? (symmetry  ? QCoreApplication::translate("cadcat", "Pick a solid, surfaces or curves, then what to mirror them in")
                                                 : turning ? QCoreApplication::translate("cadcat", "Pick a solid (it is turned), or surfaces and curves (they are copied)")
                                                 : scaling ? QCoreApplication::translate("cadcat", "Pick a solid (it is scaled), or surfaces and curves (they are copied)")
                                                 : affine  ? QCoreApplication::translate("cadcat", "Pick a solid (it is stretched), or surfaces and curves (they are copied)")
                                                          : QCoreApplication::translate("cadcat", "Pick a solid (it is moved), or surfaces and curves (they are copied)"))
                      : solid()   ? (symmetry && copies() ? QCoreApplication::translate("cadcat", "Solid: a mirrored body is made")
                                     : turning            ? QCoreApplication::translate("cadcat", "Solid: the body is turned")
                                     : scaling            ? QCoreApplication::translate("cadcat", "Solid: the body is scaled")
                                     : affine             ? QCoreApplication::translate("cadcat", "Solid: the body is stretched")
                                                          : QCoreApplication::translate("cadcat", "Solid: the body is moved"))
                      : copies()  ? QCoreApplication::translate("cadcat", "Surface / curve: a copy is made")
                      : curve     ? QCoreApplication::translate("cadcat", "Curve: the new one takes the place of the source, which is hidden")
                                  : QCoreApplication::translate("cadcat", "Surface: it is moved"));
        dialog->adjustSize();
    };
    const auto set_active = [state, elements, edits](int which) {
        state->active = which;
        elements->setProperty("active", which == TRANSLATE_ELEMENTS);
        elements->style()->unpolish(elements);
        elements->style()->polish(elements);
        for (int i = TRANSLATE_DIRECTION; i < TRANSLATE_FIELDS; ++i) {
            edits[static_cast<size_t>(i)]->setProperty("active", i == which);
            edits[static_cast<size_t>(i)]->style()->unpolish(edits[static_cast<size_t>(i)]);
            edits[static_cast<size_t>(i)]->style()->polish(edits[static_cast<size_t>(i)]);
        }
    };
    elements->viewport()->installEventFilter(new TranslateFieldFilter(dialog, [set_active] { set_active(TRANSLATE_ELEMENTS); }));
    for (int i = TRANSLATE_DIRECTION; i < TRANSLATE_FIELDS; ++i) {
        edits[static_cast<size_t>(i)]->installEventFilter(new TranslateFieldFilter(dialog, [set_active, i] { set_active(i); }));
    }

    // The sets, with the one a copy goes into chosen: the work object, else the set of the source, else the last.
    const auto fill_sets = [this, doc, state, into] {
        const QSignalBlocker block(into);
        const QString had = into->currentData().toString();
        into->clear();
        const QJsonObject sets = geo_sets(*doc);
        QString of_source, last;
        for (const QJsonValue &value : sets.value(QStringLiteral("sets")).toArray()) {
            const QJsonObject set = value.toObject();
            last = set.value(QStringLiteral("id")).toString();
            into->addItem(set.value(QStringLiteral("name")).toString(), last);
            for (const QJsonValue &member : set.value(QStringLiteral("members")).toArray()) {
                if (!state->elements.empty() && member.toString() == state->elements.front().uid.section(QLatin1Char('.'), 0, 0)) {
                    of_source = last;
                }
            }
        }
        if (into->count() == 0) {
            into->addItem(QCoreApplication::translate("cadcat", "Geometrical Set.1 (new)"), QString());
            return;
        }
        const QString active = sets.value(QStringLiteral("active")).toString();
        const QString chosen = !active.isEmpty() ? active : !of_source.isEmpty() ? of_source : !had.isEmpty() ? had : last;
        into->setCurrentIndex(std::max(0, into->findData(chosen)));
    };

    // ---- The result as the dialog stands, drawn at once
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
    const auto complete = [state, mode, affine] {
        if (state->elements.empty()) {
            return false;
        }
        if (affine) {
            return true;   // without a system the part's own axes
        }
        return mode->currentIndex() == 0 ? !state->ref[TRANSLATE_DIRECTION].empty()
                                         : !state->ref[TRANSLATE_FROM].empty() && !state->ref[TRANSLATE_TO].empty();
    };
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, symmetry, turning, scaling, affine, ratio, mode, distance, solid, copies, complete, alive, take_back, query, feature_of, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (!complete()) {
            return QCoreApplication::translate("cadcat", "Pick the elements and the vector");
        }
        QJsonObject transform;
        QJsonObject system;   // an Affinity's own Axis System, made first
        state->system_made.clear();
        if (affine) {
            const TranslateRef &given = state->ref[TRANSLATE_DIRECTION];
            transform = QJsonObject{{QStringLiteral("type"), QStringLiteral("affinity")},
                                    {QStringLiteral("reference"), given.empty() ? QJsonValue(QStringLiteral("xy")) : given.value}};
            for (int k = 0; k < 3; ++k) {
                const size_t i = static_cast<size_t>(k);
                const bool kept = !state->kept_ratio[i].isUndefined() && !state->kept_ratio[i].isNull() && std::abs(ratio[i]->value() - state->shown_ratio[i]) < 1e-9;
                transform.insert(QString(QLatin1Char("xyz"[k])), kept ? state->kept_ratio[i] : QJsonValue(ratio[i]->value()));
            }
            const TranslateRef &origin = state->ref[AFFINITY_ORIGIN], &plane = state->ref[AFFINITY_PLANE], &axis = state->ref[AFFINITY_AXIS];
            if (edit_uid.isEmpty() && given.empty() && !(origin.empty() && plane.empty() && axis.empty())) {
                system = QJsonObject{{QStringLiteral("type"), QStringLiteral("coordinate_system")},
                                     {QStringLiteral("origin"), origin.empty() ? QJsonValue(QStringLiteral("origin")) : origin.value}};
                if (!plane.empty()) {
                    system.insert(QStringLiteral("z_axis"), plane.value);
                }
                if (!axis.empty()) {
                    system.insert(QStringLiteral("x_axis"), axis.value);
                }
            }
        } else if (symmetry) {
            transform = QJsonObject{{QStringLiteral("type"), QStringLiteral("symmetry")}, {QStringLiteral("reference"), state->ref[TRANSLATE_DIRECTION].value}};
        } else if (scaling) {
            const bool kept = !state->kept_distance.isUndefined() && !state->kept_distance.isNull()
                              && std::abs(distance->value() - state->shown_distance) < 1e-9;
            transform = QJsonObject{{QStringLiteral("type"), QStringLiteral("scaling")}, {QStringLiteral("reference"), state->ref[TRANSLATE_DIRECTION].value},
                                    {QStringLiteral("ratio"), kept ? state->kept_distance : QJsonValue(distance->value())}};
        } else if (turning) {
            const bool kept = !state->kept_distance.isUndefined() && !state->kept_distance.isNull()
                              && std::abs(distance->value() - state->shown_distance) < 1e-9;
            transform = QJsonObject{{QStringLiteral("type"), QStringLiteral("rotate")}, {QStringLiteral("axis"), state->ref[TRANSLATE_DIRECTION].value},
                                    {QStringLiteral("angle"), kept ? state->kept_distance : QJsonValue(QStringLiteral("%1 deg").arg(distance->value(), 0, 'g', 12))}};
        } else if (mode->currentIndex() == 0) {
            const bool kept = !state->kept_distance.isUndefined() && !state->kept_distance.isNull()
                              && std::abs(distance->value() - state->shown_distance) < 1e-9;
            transform = QJsonObject{{QStringLiteral("type"), QStringLiteral("translate_along")}, {QStringLiteral("axis"), state->ref[TRANSLATE_DIRECTION].value},
                                    {QStringLiteral("distance"), kept ? state->kept_distance : QJsonValue(distance->value())}};
        } else {
            transform = QJsonObject{{QStringLiteral("type"), QStringLiteral("point_to_point")}, {QStringLiteral("from"), state->ref[TRANSLATE_FROM].value},
                                    {QStringLiteral("to"), state->ref[TRANSLATE_TO].value}};
        }
        const auto send = [doc](const QJsonObject &command, QString &failed) {
            try {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                               doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                               .object();
                failed = answer.value(QStringLiteral("error")).toString();
                return answer.value(QStringLiteral("uid")).toString();
            } catch (const KernelError &error) {
                const QString text = QString::fromStdString(error.what());
                const int placed = text.indexOf(QLatin1String("\n[placed:"));
                failed = placed >= 0 ? text.left(placed) : text;
                return QString();
            }
        };
        // The features: the bodies in one move, each curve in one of its own.
        const bool copied = copies();
        const auto definition = [state, copied](const QJsonObject &how) {
            QVector<QJsonObject> defs;
            QJsonArray bodies;
            for (const TranslateElement &element : state->elements) {
                if (element.kind != QLatin1String("curve")) {
                    bodies.append(element.uid);
                }
            }
            if (!bodies.isEmpty()) {
                QJsonObject def{{QStringLiteral("type"), QStringLiteral("move")}, {QStringLiteral("bodies"), bodies}, {QStringLiteral("transform"), how}};
                if (copied) {
                    def.insert(QStringLiteral("copy"), true);
                }
                defs.append(def);
            }
            for (const TranslateElement &element : state->elements) {
                if (element.kind == QLatin1String("curve")) {
                    defs.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("curve_move")}, {QStringLiteral("source"), element.uid},
                                            {QStringLiteral("transform"), how}});
                }
            }
            return defs;
        };
        QString failed;
        if (!edit_uid.isEmpty()) {
            send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid},
                             {QStringLiteral("def"), definition(transform).value(0)}}, failed);
            state->preview = failed.isEmpty() || state->preview;
        } else {
            // One command opens the Undo step, the rest are merged into it: an Affinity's axis system (if it makes one), the
            // bodies' move, a move for each curve. The later ones share the numbers of the first move.
            const auto add = [send](const QJsonObject &def, QString &error) {
                return send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}, error);
            };
            QJsonObject how = transform;
            const auto share = [feature_of, &how](const QString &uid) {
                const QJsonObject made = feature_of(uid).value(QStringLiteral("def")).toObject().value(QStringLiteral("transform")).toObject();
                for (const char *key : {"distance", "angle", "ratio", "x", "y", "z"}) {
                    if (made.contains(QLatin1String(key))) {
                        how.insert(QLatin1String(key), made.value(QLatin1String(key)));
                    }
                }
            };
            const QString uid = add(system.isEmpty() ? definition(how).value(0) : system, failed);
            if (!uid.isEmpty()) {
                state->preview = true;
                state->made = {uid};
            }
            const int from = system.isEmpty() ? 1 : 0;
            if (!system.isEmpty()) {
                state->system_made = uid;
                how.insert(QStringLiteral("reference"), uid);
            } else if (failed.isEmpty()) {
                share(uid);
            }
            if (failed.isEmpty() && definition(how).size() > from) {
                into_last_step(*doc, [state, definition, add, share, from, &how, &failed] {
                    for (int i = from; i < definition(how).size() && failed.isEmpty(); ++i) {
                        const QString next = add(definition(how).at(i), failed);
                        if (!next.isEmpty()) {
                            state->made << next;
                            if (i == 0) {
                                share(next);
                            }
                        }
                    }
                });
            }
        }
        if (!failed.isEmpty()) {
            take_back();
            return failed;
        }
        state->dirty = false;
        refresh_document(*doc, false);
        return QString();
    };
    const auto draw = [state, apply, complete, show, status, take_back] {
        if (state->replaying) {
            return;
        }
        state->dirty = true;
        take_back();
        show();
        status->setStyleSheet(QString());
        status->clear();
        if (!complete()) {
            return;
        }
        const QString error = apply();
        if (!error.isEmpty()) {
            status->setStyleSheet(QStringLiteral("color: #b00020;"));
            status->setText(error);
        }
    };
    const auto say = [status](const QString &text) {
        status->setStyleSheet(QString());
        status->setText(text);
    };

    // ---- Elements and references
    const auto own = [state](const QString &uid) { return state->made.contains(uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0)); };
    const auto take_element = [this, doc, state, edit_uid, take_back, fill_sets, set_active, draw, say, solid](const QString &kind, const QString &uid,
                                                                                                              const QString &label) {
        if (!edit_uid.isEmpty()) {
            say(QCoreApplication::translate("cadcat", "The element of an existing Translate stays"));
            return;
        }
        take_back();
        const auto held = std::find_if(state->elements.begin(), state->elements.end(), [&uid](const TranslateElement &e) { return e.uid == uid; });
        const bool first = state->elements.empty();
        if (held != state->elements.end()) {
            if (state->replaying) {
                return;
            }
            state->elements.erase(held);   // a click again takes it out
        } else {
            if (!first && (kind == QLatin1String("solid")) != solid()) {
                say(QCoreApplication::translate("cadcat", "Solids are moved, surfaces and curves copied: one kind at a time"));
                return;
            }
            state->elements.push_back(TranslateElement{kind, uid, label});
        }
        if (kind == QLatin1String("solid") && !state->elements.empty()) {
            // the body picked is the work object from now on
            doc->work_body = state->elements.back().uid;
            refresh_document(*doc, false);
        }
        fill_sets();
        draw();
        // the first element picked, the direction is wanted next; a click in the Element list gathers more
        if (first && !state->replaying) {
            set_active(TRANSLATE_DIRECTION);
        }
    };
    const auto take_ref = [state, affine, set_active, draw, mode](const QJsonValue &value, const QString &label) {
        const int which = state->active;
        if (which == TRANSLATE_ELEMENTS) {
            return;
        }
        state->ref[static_cast<size_t>(which)] = TranslateRef{value, label};
        if (affine) {
            // a system, or the three that make one
            if (which == TRANSLATE_DIRECTION) {
                state->ref[AFFINITY_ORIGIN] = state->ref[AFFINITY_PLANE] = state->ref[AFFINITY_AXIS] = TranslateRef{};
            } else {
                state->ref[TRANSLATE_DIRECTION] = TranslateRef{};
                if (which < AFFINITY_AXIS) {
                    set_active(which + 1);
                }
            }
        }
        if (which == TRANSLATE_FROM && mode->currentIndex() == 1) {
            set_active(TRANSLATE_TO);
        }
        draw();
    };
    const auto point_mode = [mode] { return mode->currentIndex() == 1; };
    const auto take_uid = [this, doc, viewer, state, symmetry, turning, scaling, affine, query, feature_of, name_of, is_solid, own, take_element, take_ref, say, point_mode](const QString &given) {
        const QString uid = given == QLatin1String("zx") ? QStringLiteral("xz") : given;
        if (own(uid)) {
            return;
        }
        try {
            const bool feature = uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'));
            if (affine && state->active != TRANSLATE_ELEMENTS) {
                const int field = state->active;
                const bool system = feature && feature_of(uid).value(QStringLiteral("type")).toString() == QLatin1String("coordinate_system");
                if (field == TRANSLATE_DIRECTION) {
                    if (system) {
                        take_ref(uid, name_of(uid));
                    } else {
                        say(QCoreApplication::translate("cadcat", "Pick an axis system, or click Origin and fill the three"));
                    }
                    return;
                }
                if (system) {
                    const int axis = viewer->take_frame_axis(uid);
                    if (field == AFFINITY_AXIS && axis >= 0) {
                        take_ref(QStringLiteral("%1:%2").arg(uid, QString(QLatin1Char("xyz"[axis]))),
                                 QCoreApplication::translate("cadcat", "%1 %2 axis").arg(name_of(uid), QString(QLatin1Char("XYZ"[axis]))));
                    } else {
                        say(QCoreApplication::translate("cadcat", "An axis system goes into the field Axis system"));
                    }
                    return;
                }
                const bool plane_uid = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("xz");
                if (field == AFFINITY_PLANE && plane_uid) {
                    take_ref(uid, QCoreApplication::translate("cadcat", "%1 plane").arg(uid == QLatin1String("xz") ? QStringLiteral("zx") : uid));
                    return;
                }
                if (field == AFFINITY_ORIGIN && uid == QLatin1String("origin")) {
                    take_ref(uid, QCoreApplication::translate("cadcat", "Origin"));
                    return;
                }
                QString type;
                QString label = name_of(uid);
                try {
                    const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
                    type = datum.value(QStringLiteral("type")).toString();
                    label = datum.value(QStringLiteral("name")).toString(label);
                } catch (const KernelError &) {
                    type = QStringLiteral("line");   // a curve: a straight one is an axis
                }
                if ((field == AFFINITY_ORIGIN && type == QLatin1String("point")) || (field == AFFINITY_PLANE && type == QLatin1String("plane"))
                    || (field == AFFINITY_AXIS && (type == QLatin1String("axis") || type == QLatin1String("line")))) {
                    take_ref(uid, label);
                } else {
                    say(field == AFFINITY_ORIGIN  ? QCoreApplication::translate("cadcat", "Pick a point or a vertex")
                        : field == AFFINITY_PLANE ? QCoreApplication::translate("cadcat", "Pick a plane or a planar face")
                                                  : QCoreApplication::translate("cadcat", "Pick a line, an axis or an edge"));
                }
                return;
            }
            if (scaling && state->active != TRANSLATE_ELEMENTS) {
                // only a point: one of its own, a curve's end or the origin
                if (uid == QLatin1String("origin")) {
                    take_ref(uid, QCoreApplication::translate("cadcat", "Origin"));
                    return;
                }
                try {
                    const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
                    if (datum.value(QStringLiteral("type")).toString() == QLatin1String("point")) {
                        take_ref(uid, datum.value(QStringLiteral("name")).toString(name_of(uid)));
                        return;
                    }
                } catch (const KernelError &) {
                }
                say(QCoreApplication::translate("cadcat", "Pick a point or a vertex"));
                return;
            }
            if (state->active == TRANSLATE_ELEMENTS) {
                if (!feature) {
                    say(QCoreApplication::translate("cadcat", "Pick a solid, a surface or a curve"));
                    return;
                }
                if (uid.contains(QLatin1Char('.'))) {   // a body
                    take_element(is_solid(uid) ? QStringLiteral("solid") : QStringLiteral("surface"), uid, name_of(uid));
                    return;
                }
                const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
                if (type == QLatin1String("line") || is_feature_curve(type)) {
                    take_element(QStringLiteral("curve"), uid, name_of(uid));
                    return;
                }
                const QStringList bodies = bodies_of_feature(*doc->document, uid);
                if (!bodies.isEmpty()) {
                    take_element(is_solid(bodies.first()) ? QStringLiteral("solid") : QStringLiteral("surface"), bodies.first(), name_of(uid));
                    return;
                }
                say(QCoreApplication::translate("cadcat", "Pick a solid, a surface or a curve"));
                return;
            }
            const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("xz");
            if (origin) {
                if (turning) {
                    say(QCoreApplication::translate("cadcat", "Pick a line, an axis or an edge"));
                } else if (!point_mode()) {
                    take_ref(uid, QCoreApplication::translate("cadcat", "%1 plane").arg(uid == QLatin1String("xz") ? QStringLiteral("zx") : uid));
                }
                return;
            }
            if (feature && feature_of(uid).value(QStringLiteral("type")).toString() == QLatin1String("coordinate_system")) {
                // an axis system gives the axis that was clicked
                const int axis = viewer->take_frame_axis(uid);
                if (point_mode()) {
                    say(QCoreApplication::translate("cadcat", "Pick a point or a vertex"));
                } else if (axis < 0) {
                    say(QCoreApplication::translate("cadcat", "%1: click one of its axes in the view").arg(name_of(uid)));
                } else {
                    take_ref(QStringLiteral("%1:%2").arg(uid, QString(QLatin1Char("xyz"[axis]))),
                             QCoreApplication::translate("cadcat", "%1 %2 axis").arg(name_of(uid), QString(QLatin1Char("XYZ"[axis]))));
                }
                return;
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            const QString label = datum.value(QStringLiteral("name")).toString(feature ? name_of(uid) : uid);
            if (!point_mode() && ((type == QLatin1String("plane") && !turning) || type == QLatin1String("axis") || type == QLatin1String("line")
                                  || (symmetry && type == QLatin1String("point")))) {
                take_ref(uid, label);
            } else if (point_mode() && type == QLatin1String("point")) {
                take_ref(uid, label);
            } else {
                say(point_mode() ? QCoreApplication::translate("cadcat", "Pick a point or a vertex") : QCoreApplication::translate("cadcat", "Pick a plane, a line, an axis or an edge"));
            }
        } catch (const KernelError &) {
            // a curve has no datum: a straight one is a direction all the same
            if (state->active == TRANSLATE_DIRECTION && uid.startsWith(QLatin1Char('F'))) {
                take_ref(uid, name_of(uid));
            }
        }
    };
    const auto take_pick = [doc, state, symmetry, turning, scaling, affine, own, name_of, is_solid, take_element, take_ref, point_mode, say](const NgViewer::PickedName &pick) {
        if (own(pick.body)) {
            return;
        }
        const QString owner = name_of(pick.body);
        if (state->active == TRANSLATE_ELEMENTS) {
            take_element(is_solid(pick.body) ? QStringLiteral("solid") : QStringLiteral("surface"), pick.body, owner);
        } else if (point_mode()) {
            if (pick.kind == QLatin1String("vertex")) {
                take_ref(QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("vertex"), pick.name}}, QStringLiteral("%1\\Vertex").arg(owner));
            } else {
                say(QCoreApplication::translate("cadcat", "Pick a point or a vertex"));
            }
        } else if (affine) {
            const int field = state->active;
            const QString wanted = field == AFFINITY_ORIGIN ? QStringLiteral("vertex") : field == AFFINITY_PLANE ? QStringLiteral("face") : QStringLiteral("edge");
            if (field == TRANSLATE_DIRECTION || pick.kind != wanted || pick.name.isEmpty()) {
                say(field == TRANSLATE_DIRECTION ? QCoreApplication::translate("cadcat", "Pick an axis system, or click Origin and fill the three")
                    : field == AFFINITY_ORIGIN   ? QCoreApplication::translate("cadcat", "Pick a point or a vertex")
                    : field == AFFINITY_PLANE    ? QCoreApplication::translate("cadcat", "Pick a plane or a planar face")
                                                 : QCoreApplication::translate("cadcat", "Pick a line, an axis or an edge"));
            } else {
                take_ref(QJsonObject{{QStringLiteral("body"), pick.body}, {wanted, pick.name}},
                         QStringLiteral("%1\\%2").arg(owner, wanted.left(1).toUpper() + wanted.mid(1)));
            }
        } else if (scaling && pick.kind != QLatin1String("vertex")) {
            say(QCoreApplication::translate("cadcat", "Pick a point or a vertex"));
        } else if ((symmetry || scaling) && pick.kind == QLatin1String("vertex")) {
            take_ref(QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("vertex"), pick.name}}, QStringLiteral("%1\\Vertex").arg(owner));
        } else if (pick.kind == QLatin1String("face") && !turning) {
            take_ref(QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("face"), pick.name}}, QStringLiteral("%1\\Face").arg(owner));
        } else if (pick.kind == QLatin1String("edge") && !pick.name.isEmpty()) {
            take_ref(doc->document->edge_reference(pick.body, pick.name, pick.ends), QStringLiteral("%1\\Edge").arg(owner));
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
    // A body's row of the tree stands for the body.
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, state, dialog, take_uid](const QModelIndex &) {
        if (state->active == TRANSLATE_ELEMENTS && doc->sel_kind == QLatin1String("body")) {
            QTimer::singleShot(0, dialog, [state, take_uid, uid = doc->sel_uid] {
                if (state->active == TRANSLATE_ELEMENTS && uid.startsWith(QLatin1Char('F'))) {
                    take_uid(uid);
                }
            });
        }
    });
    // ---- Controls
    connect(mode, &QComboBox::currentIndexChanged, dialog, [state, set_active, draw](int index) {
        if (state->active != TRANSLATE_ELEMENTS) {
            set_active(index == 1 ? TRANSLATE_FROM : TRANSLATE_DIRECTION);
        }
        draw();
    });
    connect(distance, &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
    for (QDoubleSpinBox *box : ratio) {
        connect(box, &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
    }
    connect(result, &QComboBox::currentIndexChanged, dialog, [state, draw] {
        state->result_chosen = true;
        draw();
    });
    connect(preview, &QPushButton::clicked, dialog, [draw] { draw(); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, symmetry, title, apply, status, solid, copies, into, hide, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                status->setStyleSheet(QStringLiteral("color: #b00020;"));
                status->setText(error);
                return;
            }
        }
        state->committed = true;
        if (alive() && edit_uid.isEmpty()) {
            const QString chosen = into->currentData().toString();
            if (!solid() && chosen.isEmpty()) {
                ensure_geo_set(*doc);
            }
            into_last_step(*doc, [this, doc, state, symmetry, solid, copies, chosen, hide] {
                QJsonObject sets = geo_sets(*doc);
                if (solid()) {
                    if (!sets.value(QStringLiteral("active")).toString().isEmpty()) {
                        sets.insert(QStringLiteral("active"), QString());   // the body is the work object, not a set
                        write_geo_sets(*doc, sets);
                    }
                    return;
                }
                QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
                QString target = !chosen.isEmpty() || list.isEmpty() ? chosen : list.last().toObject().value(QStringLiteral("id")).toString();
                const bool curve = !state->elements.empty() && state->elements.front().kind == QLatin1String("curve");
                if (symmetry && !copies() && !curve) {
                    // a surface moved where it is: the move stands in the set of its surface
                    for (const QJsonValue &value : std::as_const(list)) {
                        for (const QJsonValue &member : value.toObject().value(QStringLiteral("members")).toArray()) {
                            if (member.toString() == state->elements.front().uid.section(QLatin1Char('.'), 0, 0)) {
                                target = value.toObject().value(QStringLiteral("id")).toString();
                            }
                        }
                    }
                }
                for (int i = 0; i < list.size(); ++i) {
                    QJsonObject set = list.at(i).toObject();
                    if (set.value(QStringLiteral("id")).toString() == target) {
                        QJsonArray members = set.value(QStringLiteral("members")).toArray();
                        for (const QString &uid : state->made) {
                            if (uid != state->system_made) {   // an axis system has its own place in the tree
                                members.append(uid);
                            }
                        }
                        set.insert(QStringLiteral("members"), members);
                        list[i] = set;
                    }
                }
                sets.insert(QStringLiteral("sets"), list);
                write_geo_sets(*doc, sets);
                // a "moved" curve is the new one: its source goes out of the picture
                if ((copies() && hide->isChecked()) || (!copies() && curve)) {
                    for (const TranslateElement &element : state->elements) {
                        const bool curve = element.kind == QLatin1String("curve");
                        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), curve ? QStringLiteral("set_feature_visible")
                                                                                                      : QStringLiteral("set_body_visible")},
                                                                         {QStringLiteral("uid"), element.uid}, {QStringLiteral("visible"), false}})
                                                   .toJson(QJsonDocument::Compact).toStdString());
                    }
                }
            });
        }
        if (alive()) {
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "%1 added").arg(title) : QCoreApplication::translate("cadcat", "%1 edited").arg(title));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        viewer->set_chain_picking(false);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });

    // ---- What the dialog opens on
    viewer->set_chain_picking(false);
    set_active(TRANSLATE_ELEMENTS);
    fill_sets();
    show();
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject feature = feature_of(edit_uid);
            const QJsonObject def = feature.value(QStringLiteral("def")).toObject();
            const QJsonObject how = def.value(QStringLiteral("transform")).toObject();
            if (feature.value(QStringLiteral("type")).toString() == QLatin1String("curve_move")) {
                const QString source = def.value(QStringLiteral("source")).toString();
                state->elements = {TranslateElement{QStringLiteral("curve"), source, name_of(source)}};
            } else {
                const bool copy = def.value(QStringLiteral("copy")).toBool(false);
                for (const QJsonValue &body : def.value(QStringLiteral("bodies")).toArray()) {
                    const bool whole = symmetry ? is_solid(body.toString()) : !copy;
                    state->elements.push_back(TranslateElement{whole ? QStringLiteral("solid") : QStringLiteral("surface"), body.toString(), name_of(body.toString())});
                }
                const QSignalBlocker block(result);
                result->setCurrentIndex(copy ? 1 : 0);
                state->result_chosen = true;
            }
            const auto label_of = [name_of](const QJsonValue &value) {
                if (value.isString()) {
                    const QString text = value.toString();
                    if (text == QLatin1String("origin")) {
                        return QCoreApplication::translate("cadcat", "Origin");
                    }
                    if (text.contains(QLatin1Char(':'))) {
                        const QString part = text.section(QLatin1Char(':'), 1);
                        return QStringLiteral("%1 %2").arg(name_of(text.section(QLatin1Char(':'), 0, 0)),
                                                           part.size() == 1 ? part.toUpper() + QStringLiteral(" axis") : part);
                    }
                    return text == QLatin1String("xz") ? QStringLiteral("zx plane")
                           : text == QLatin1String("xy") || text == QLatin1String("yz") ? QCoreApplication::translate("cadcat", "%1 plane").arg(text)
                                                                                       : name_of(text);
                }
                const QJsonObject object = value.toObject();
                if (object.contains(QStringLiteral("face")) || object.contains(QStringLiteral("edge")) || object.contains(QStringLiteral("vertex"))) {
                    return QStringLiteral("%1\\%2").arg(name_of(object.value(QStringLiteral("body")).toString()),
                                                       object.contains(QStringLiteral("face"))   ? QCoreApplication::translate("cadcat", "Face")
                                                       : object.contains(QStringLiteral("edge")) ? QCoreApplication::translate("cadcat", "Edge")
                                                                                                 : QCoreApplication::translate("cadcat", "Vertex"));
                }
                const QJsonArray direction = object.value(QStringLiteral("direction")).toArray();
                for (int k = 0; k < 3; ++k) {
                    if (direction.size() == 3 && std::abs(direction.at(k).toDouble() - 1.0) < 1e-9) {
                        return QCoreApplication::translate("cadcat", "%1 axis").arg(QLatin1Char("XYZ"[k]));
                    }
                }
                return QCoreApplication::translate("cadcat", "(as defined)");
            };
            const bool points = how.value(QStringLiteral("type")).toString() == QLatin1String("point_to_point");
            {
                const QSignalBlocker block(mode);
                mode->setCurrentIndex(points ? 1 : 0);
            }
            if (points) {
                state->ref[TRANSLATE_FROM] = TranslateRef{how.value(QStringLiteral("from")), label_of(how.value(QStringLiteral("from")))};
                state->ref[TRANSLATE_TO] = TranslateRef{how.value(QStringLiteral("to")), label_of(how.value(QStringLiteral("to")))};
            } else if (affine) {
                const QJsonValue reference = how.value(QStringLiteral("reference"));
                if (reference.toString() != QLatin1String("xy")) {
                    state->ref[TRANSLATE_DIRECTION] = TranslateRef{reference, label_of(reference)};
                }
                for (int k = 0; k < 3; ++k) {
                    const size_t i = static_cast<size_t>(k);
                    state->kept_ratio[i] = how.value(QString(QLatin1Char("xyz"[k])));
                    double number = state->kept_ratio[i].toDouble(1.0);
                    if (state->kept_ratio[i].isString()) {
                        for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                            if (p.toObject().value(QStringLiteral("name")).toString() == state->kept_ratio[i].toString()) {
                                number = p.toObject().value(QStringLiteral("value")).toDouble();
                            }
                        }
                    }
                    const QSignalBlocker block(ratio[i]);
                    ratio[i]->setValue(number);
                    state->shown_ratio[i] = ratio[i]->value();
                }
            } else if (scaling) {
                state->ref[TRANSLATE_DIRECTION] = TranslateRef{how.value(QStringLiteral("reference")), label_of(how.value(QStringLiteral("reference")))};
                state->kept_distance = how.value(QStringLiteral("ratio"));
                double number = state->kept_distance.toDouble(2.0);
                if (state->kept_distance.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == state->kept_distance.toString()) {
                            number = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                const QSignalBlocker block(distance);
                distance->setValue(number);
                state->shown_distance = distance->value();
            } else if (symmetry) {
                state->ref[TRANSLATE_DIRECTION] = TranslateRef{how.value(QStringLiteral("reference")), label_of(how.value(QStringLiteral("reference")))};
                if (!state->elements.empty() && state->elements.front().kind == QLatin1String("curve")) {
                    result->setEnabled(false);
                    const QSignalBlocker block(result);
                    result->setCurrentIndex(1);
                    state->result_chosen = true;
                }
            } else {
                state->ref[TRANSLATE_DIRECTION] = TranslateRef{how.value(QStringLiteral("axis")), label_of(how.value(QStringLiteral("axis")))};
                state->kept_distance = how.value(turning ? QStringLiteral("angle") : QStringLiteral("distance"));
                double number = state->kept_distance.toDouble(turning ? M_PI / 2 : 20.0);
                if (state->kept_distance.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == state->kept_distance.toString()) {
                            number = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                if (turning) {
                    number = number * 180.0 / M_PI;   // an angle parameter is kept in radians
                }
                const QSignalBlocker block(distance);
                distance->setValue(number);
                state->shown_distance = distance->value();
            }
            state->made = {edit_uid};
            show();
            set_active(points ? TRANSLATE_FROM : TRANSLATE_DIRECTION);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        state->replaying = true;
        replay_preselection(*doc, held_at_start);   // selected before the command
        state->replaying = false;
        if (!state->elements.empty()) {
            set_active(TRANSLATE_DIRECTION);
            show();
        }
    }
    dialog->show();   // not modal: the elements are clicked in the view and the tree meanwhile
    hint_->setText(symmetry  ? QCoreApplication::translate("cadcat", "Symmetry: pick a solid, surfaces or curves, then a plane, a line or a point")
                   : turning ? QCoreApplication::translate("cadcat", "Rotate: pick a solid, surfaces or curves, then the axis")
                   : scaling ? QCoreApplication::translate("cadcat", "Scaling: pick a solid, surfaces or curves, then a point")
                   : affine  ? QCoreApplication::translate("cadcat", "Affinity: pick a solid, surfaces or curves, then the axis system and the ratios")
                             : QCoreApplication::translate("cadcat", "Translate: pick a solid, surfaces or curves, then the direction"));
}

// Diagnostics (CADCAT_DEBUG_TRANSLATE=<log file>): runs Translate through its window on the opened part. CADCAT_DEBUG_TRANSLATE_SPEC:
// JSON {"setup": [feature defs], "cases": [{"elements": [name], "mode": 0|1, "direction": name|"xz"|"X"|"Y"|"Z", "distance": d,
// "from": reference, "to": reference, "hide": bool}]}.
void NgShell::debug_translate() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_TRANSLATE"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto compact = [](const QJsonValue &v) {
        return QString::fromUtf8(v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact) : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_TRANSLATE_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    for (const QJsonValue &def : spec.value(QStringLiteral("setup")).toArray()) {
        try {
            doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})
                                       .toJson(QJsonDocument::Compact).toStdString());
        } catch (const KernelError &error) {
            say(QString::fromStdString(error.what()));
        }
    }
    refresh_document(*doc, false);
    const auto uid_of = [ask](const QString &name) {
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            if (value.toObject().value(QStringLiteral("name")).toString() == name) {
                return value.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        return name;
    };
    const auto state_of = [&](const QString &when) {
        say(QStringLiteral("%1: undo depth %2").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()));
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
            const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
            const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
            say(QStringLiteral("  body %1 %2").arg(uid, compact(found).left(420)));
        }
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
            const QJsonArray points = value.toObject().value(QStringLiteral("points")).toArray();
            if (!points.isEmpty()) {
                say(QStringLiteral("  curve %1 from %2 to %3").arg(value.toObject().value(QStringLiteral("uid")).toString(), compact(points.first()), compact(points.last())));
            }
        }
    };
    const auto tree = [&] {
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
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && (shown_as(dialog->windowTitle(), QStringLiteral("Translate Definition")) || shown_as(dialog->windowTitle(), QStringLiteral("Symmetry Definition"))
                                        || shown_as(dialog->windowTitle(), QStringLiteral("Rotate Definition")) || shown_as(dialog->windowTitle(), QStringLiteral("Scaling Definition"))
                                        || shown_as(dialog->windowTitle(), QStringLiteral("Affinity Definition")))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto click = [](QWidget *w) {
        QMouseEvent event(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &event);
    };
    const auto press = [window, say](const QString &name) {
        if (QDialog *dialog = window()) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), name)) {
                    button->click();
                    break;
                }
            }
            QCoreApplication::processEvents();
        } else {
            say(QStringLiteral("no window"));
        }
    };
    const auto shown = [window, say] {
        if (QDialog *dialog = window()) {
            QStringList out;
            for (QListWidget *list : dialog->findChildren<QListWidget *>()) {
                for (int i = 0; i < list->count(); ++i) {
                    out << list->item(i)->text();
                }
            }
            for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                if (!edit->text().isEmpty() && !edit->placeholderText().isEmpty()) {
                    out << edit->text();
                }
            }
            for (QComboBox *box : dialog->findChildren<QComboBox *>()) {
                out << box->currentText();
            }
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (!label->styleSheet().isEmpty()) {
                    out << QStringLiteral("ERROR ") + label->text();
                }
            }
            say(QStringLiteral("window: %1").arg(out.join(QStringLiteral(" | "))));
        }
    };
    state_of(QStringLiteral("start"));
    for (const QJsonValue &value : spec.value(QStringLiteral("cases")).toArray()) {
        const QJsonObject it = value.toObject();
        say(QStringLiteral("== case %1").arg(compact(it)));
        if (it.contains(QStringLiteral("sets"))) {
            write_geo_sets(*doc, it.value(QStringLiteral("sets")).toObject());
            refresh_document(*doc, false);
        }
        translate_dialog(*doc, QString(), it.value(QStringLiteral("kind")).toInt());
        QDialog *dialog = window();
        if (dialog == nullptr) {
            continue;
        }
        QListWidget *list = dialog->findChild<QListWidget *>();
        for (const QJsonValue &element : it.value(QStringLiteral("elements")).toArray()) {
            click(list->viewport());
            doc->construction_listener(uid_of(element.toString()));
        }
        const bool points = it.value(QStringLiteral("mode")).toInt() == 1;
        dialog->findChildren<QComboBox *>().first()->setCurrentIndex(points ? 1 : 0);
        const QJsonArray on = it.value(QStringLiteral("click")).toArray();   // a point of the model to click in the view
        QList<QLineEdit *> edits;
        for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
            if (!edit->placeholderText().isEmpty()) {
                edits << edit;
            }
        }
        for (QDoubleSpinBox *spin : dialog->findChildren<QDoubleSpinBox *>()) {
            spin->setValue(it.value(QStringLiteral("distance")).toDouble(20));
        }
        if (it.value(QStringLiteral("kind")).toInt() == TRANSFORM_AFFINITY) {
            // "system": name, or "three": [origin, plane, axis]; "ratios": [x, y, z]
            const auto boxes = dialog->findChildren<QDoubleSpinBox *>();
            for (int k = 0; k < 3; ++k) {
                boxes.at(1 + k)->setValue(it.value(QStringLiteral("ratios")).toArray().at(k).toDouble(1.0));
            }
            if (it.contains(QStringLiteral("system"))) {
                click(edits.at(0));
                doc->construction_listener(uid_of(it.value(QStringLiteral("system")).toString()));
            }
            const QJsonArray three = it.value(QStringLiteral("three")).toArray();
            if (!three.isEmpty()) {
                click(edits.at(3));
                for (const QJsonValue &given : three) {
                    doc->construction_listener(uid_of(given.toString()));
                }
            }
        }
        if (it.value(QStringLiteral("kind")).toInt() == TRANSFORM_AFFINITY) {
        } else if (points) {
            click(edits.at(1));
            doc->construction_listener(uid_of(it.value(QStringLiteral("from")).toString()));
            doc->construction_listener(uid_of(it.value(QStringLiteral("to")).toString()));
        } else {
            click(edits.at(0));
            if (on.size() == 3) {
                doc->viewer->fit_all();
                const auto pause = [](int ms) {
                    QEventLoop loop;
                    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                    loop.exec();
                };
                pause(500);
                const QPoint at = doc->viewer->window_of(on.at(0).toDouble(), on.at(1).toDouble(), on.at(2).toDouble());
                const auto send = [doc, at](QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons held) {
                    QMouseEvent event(type, at, doc->viewer->mapToGlobal(at), button, held, Qt::NoModifier);
                    QCoreApplication::sendEvent(doc->viewer, &event);
                };
                send(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
                pause(300);
                send(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
                pause(150);
                send(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
                pause(400);
            } else {
                doc->construction_listener(uid_of(it.value(QStringLiteral("direction")).toString()));
            }
        }
        for (QCheckBox *box : dialog->findChildren<QCheckBox *>()) {
            box->setChecked(it.value(QStringLiteral("hide")).toBool());
        }
        if (it.contains(QStringLiteral("result"))) {
            dialog->findChildren<QComboBox *>().at(1)->setCurrentIndex(it.value(QStringLiteral("result")).toInt());
        }
        shown();
        press(QStringLiteral("OK"));
        if (window() != nullptr) {
            shown();
            window()->reject();
        }
        state_of(QStringLiteral("made"));
        doc->document->command(R"({"cmd":"undo"})");
        state_of(QStringLiteral("undone"));
        doc->document->command(R"({"cmd":"redo"})");
        refresh_document(*doc, false);
        say(QStringLiteral("sets: %1").arg(compact(geo_sets(*doc))));
    }
    // the last feature opened again and accepted as it is
    const QJsonArray features = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray();
    if (!features.isEmpty()) {
        const QString last = features.last().toObject().value(QStringLiteral("uid")).toString();
        const auto def = [&] {
            return compact(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(last)).object().value(QStringLiteral("def")));
        };
        say(QStringLiteral("def %1: %2").arg(last, def()));
        translate_dialog(*doc, last,
                         def().contains(QLatin1String("\"symmetry\"")) ? TRANSFORM_SYMMETRY
                         : def().contains(QLatin1String("\"rotate\"")) ? TRANSFORM_ROTATE
                         : def().contains(QLatin1String("\"scaling\"")) ? TRANSFORM_SCALING
                         : def().contains(QLatin1String("\"affinity\"")) ? TRANSFORM_AFFINITY
                                                                        : TRANSFORM_TRANSLATE);
        shown();
        press(QStringLiteral("OK"));
        say(QStringLiteral("def after edit: %1").arg(def()));
        state_of(QStringLiteral("edited"));
    }
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    tree();
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_TRANSLATE_STEP")) {
        say(QStringLiteral("export: %1").arg(export_file(*doc, qEnvironmentVariable("CADCAT_DEBUG_TRANSLATE_STEP"), QStringLiteral("step"), QStringLiteral("ap214"),
                                                         QStringLiteral("mm"), false)));
    }
    doc->viewer->fit_all();
    QCoreApplication::processEvents();
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_TRANSLATE_SHOT")) {
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_TRANSLATE_SHOT"));
    }
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
