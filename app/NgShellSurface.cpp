// SPDX-License-Identifier: MIT
//
// The classic Extruded Surface Definition (Surface): Profile, Direction, Extrusion Limits (Limit 1 and Limit 2 as a Dimension), Mirrored Extent and Reverse
// Direction. What the kernel has behind it:
//   - a profile that is a sketch (clicked in the tree): the kernel's surface extrusion of the sketch's curves (`extrude` with `surface`). The curves lie in
//     the sketch's plane, so the profile is planar, and the extrusion runs along the sketch's normal (Direction stands grey: Default). Limits: one side,
//     both sides or mirrored;
//   - a profile that is an edge of a body (clicked in the view): the kernel's ruled surface, a strip off the edge (`ruled_surface`): along a Direction
//     that is picked (an edge, an axis, a plane, a flat face, X Y Z) or, without one, along the normal of the face beside the edge. One side only (Limit 2
//     and Mirrored Extent stand grey). The edge may be any curve of a body, flat or not.
//   - a profile that is a line of the part (a `line`, clicked while the Profile field is active): the kernel's `curve_extrude`, along a Direction that
//     must be picked (kept as a reference, so the surface follows it). Both limits and Mirrored Extent as for a sketch.
// Draft: each limit's wall may lean from the direction (a positive angle outwards) for a sketch or a curve of the part; the second side
// either carries the first side's wall straight on ("Follow Limit 1") or takes its own angle. The kernel refuses walls that would
// cross each other. A strip off an edge takes none.
// An infinite line (a construction axis) or a curve of another kind is no profile for the kernel yet.
// The elements are picked while the dialog stays open: a click in a field makes it the active one.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgNames.hpp"
#include "NgSketcher.hpp"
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
#include <QStandardItemModel>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>

namespace cadcat {

namespace {

class SurfaceFieldClickFilter : public QObject {
public:
    SurfaceFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

using Vec = std::array<double, 3>;

} // namespace

void NgShell::insert_surface_extrude() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        surface_extrude_dialog(*doc);
    } else {
        hint_->setText(QCoreApplication::translate("cadcat", "Extrude: open the part the surface belongs to"));
    }
}

void NgShell::surface_extrude_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);   // surfaces live in a Geometrical Set
    }
    // What a field holds.
    struct Element {
        QString kind;     // "sketch" (a sketch of the part: all its curves), "curve" (a line of the part as the profile), "edge" (an edge of a body), "vector" (a direction), "datum" (an axis or a plane of the part), "face"
        QString body;
        QString name;     // the sketch's uid, the edge's or face's name, the datum's uid
        QString label;
        Vec vector{0, 0, 0};   // a direction picked as a vector
        bool empty() const { return kind.isEmpty(); }
    };
    enum Field { PROFILE, DIRECTION, FieldCount };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;   // PROFILE
        QJsonObject old_def;
        QString old_type;   // "extrude", "ruled_surface" or "curve_extrude"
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
    dialog->setObjectName(QStringLiteral("extrude_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Extruded Surface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QLabel, QLineEdit, QComboBox, QAbstractSpinBox, QCheckBox, QGroupBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit, QComboBox, QAbstractSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    const QString later = QCoreApplication::translate("cadcat", "Comes later");

    std::array<QLineEdit *, FieldCount> edits{};
    const auto make_field = [dialog, &edits](Field which, const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        edits[which] = edit;
        return edit;
    };
    form->addRow(QCoreApplication::translate("cadcat", "Profile:"), make_field(PROFILE, QCoreApplication::translate("cadcat", "click here, then a sketch, a line, a spline or an edge")));
    form->addRow(QCoreApplication::translate("cadcat", "Direction:"), make_field(DIRECTION, QCoreApplication::translate("cadcat", "Default")));

    auto *limits = new QGroupBox(QCoreApplication::translate("cadcat", "Extrusion Limits"), dialog);
    auto *limits_form = new QFormLayout(limits);
    limits_form->setContentsMargins(6, 4, 6, 4);
    limits_form->setVerticalSpacing(3);
    const auto make_type = [dialog, limits]() {
        auto *box = new QComboBox(limits);
        box->addItems({QCoreApplication::translate("cadcat", "Dimension"), QCoreApplication::translate("cadcat", "Up-to next"), QCoreApplication::translate("cadcat", "Up-to last"), QCoreApplication::translate("cadcat", "Up-to plane"), QCoreApplication::translate("cadcat", "Up-to surface")});
        if (auto *model = qobject_cast<QStandardItemModel *>(box->model())) {
            for (int i = 1; i < 5; ++i) {
                model->item(i)->setEnabled(false);   // the limits that need an element come later
            }
        }
        box->setProperty(kUnmadeProperty, true);   // only Dimension is made
        return box;
    };
    const auto make_dimension = [dialog, state, limits](double value) {
        auto *box = new QDoubleSpinBox(limits);
        box->setRange(0.0, 1.0e7);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        QObject::connect(box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
        return box;
    };
    limits_form->addRow(new QLabel(QCoreApplication::translate("cadcat", "Limit 1"), limits));
    limits_form->addRow(QCoreApplication::translate("cadcat", "Type:"), make_type());
    auto *dimension1 = make_dimension(20.0);
    limits_form->addRow(QCoreApplication::translate("cadcat", "Dimension:"), dimension1);
    const auto make_draft = [dialog, state, limits]() {
        auto *box = new QDoubleSpinBox(limits);
        box->setRange(-89.0, 89.0);
        box->setDecimals(2);
        box->setSuffix(QStringLiteral(" deg"));
        box->setToolTip(QCoreApplication::translate("cadcat", "The lean of the wall from the direction; positive outwards"));
        QObject::connect(box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
        return box;
    };
    auto *draft1 = make_draft();
    limits_form->addRow(QCoreApplication::translate("cadcat", "Draft:"), draft1);
    limits_form->addRow(new QLabel(QCoreApplication::translate("cadcat", "Limit 2"), limits));
    auto *type2 = make_type();
    limits_form->addRow(QCoreApplication::translate("cadcat", "Type:"), type2);
    auto *dimension2 = make_dimension(0.0);
    limits_form->addRow(QCoreApplication::translate("cadcat", "Dimension:"), dimension2);
    auto *draft2 = make_draft();
    limits_form->addRow(QCoreApplication::translate("cadcat", "Draft:"), draft2);
    auto *follow = new QCheckBox(QCoreApplication::translate("cadcat", "Follow Limit 1"), limits);
    follow->setChecked(true);
    follow->setToolTip(QCoreApplication::translate("cadcat", "The second side carries the wall of the first straight on; unchecked: its own angle"));
    limits_form->addRow(QString(), follow);
    connect(follow, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });
    layout->addWidget(limits);

    auto *mirrored = new QCheckBox(QCoreApplication::translate("cadcat", "Mirrored Extent"), dialog);
    mirrored->setToolTip(QCoreApplication::translate("cadcat", "Limit 1 on both sides of the profile"));
    layout->addWidget(mirrored);
    auto *reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), dialog);
    reverse->setCheckable(true);
    layout->addWidget(reverse);
    connect(mirrored, &QCheckBox::toggled, dialog, [state, dimension2](bool on) {
        state->dirty = true;
        dimension2->setEnabled(!on);
    });
    connect(follow, &QCheckBox::toggled, dialog, [draft2](bool on) { draft2->setEnabled(!on); });
    connect(reverse, &QPushButton::toggled, dialog, [state] { state->dirty = true; });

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

    // What depends on the profile: a sketch runs along its normal (no Direction, both limits); an edge takes a Direction and one limit.
    const auto adapt = [state, edits, dimension2, mirrored, type2, later, draft1, draft2, follow] {
        const bool sketch = state->field[PROFILE].kind == QLatin1String("sketch");
        const bool edge = state->field[PROFILE].kind == QLatin1String("edge");
        edits[DIRECTION]->setEnabled(!sketch);
        edits[DIRECTION]->setPlaceholderText(sketch ? QCoreApplication::translate("cadcat", "Default (the sketch's normal)")
                                             : edge ? QCoreApplication::translate("cadcat", "click here, then an edge, a face, an axis or a plane (Default: the face's normal)")
                                                    : QCoreApplication::translate("cadcat", "click here, then an edge, a face, an axis or a plane"));
        draft1->setEnabled(!edge);
        follow->setEnabled(!edge);
        draft2->setEnabled(!edge && !follow->isChecked());
        dimension2->setEnabled(!edge && !mirrored->isChecked());
        mirrored->setEnabled(!edge);
        type2->setEnabled(!edge);
        const QString tip = edge ? QCoreApplication::translate("cadcat", "A strip off an edge has one limit") : QString();
        dimension2->setToolTip(tip);
        mirrored->setToolTip(edge ? tip : QCoreApplication::translate("cadcat", "Limit 1 on both sides of the profile"));
        (void)later;
    };
    const auto show = [state, edits, adapt] {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
        adapt();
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
        edits[i]->installEventFilter(new SurfaceFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    set_active(PROFILE);
    // Where an element goes: the profile takes a sketch or an edge, the direction an edge, a face, an axis or a plane.
    const auto place = [state, status, show, set_active](const Element &element) {
        const bool profile_kind = element.kind == QLatin1String("sketch") || element.kind == QLatin1String("curve") || element.kind == QLatin1String("edge");
        const bool direction_kind = element.kind != QLatin1String("sketch") && element.kind != QLatin1String("curve");
        if (state->active == PROFILE && !profile_kind) {
            // a line, a plane or a face where the profile is wanted: it is not taken for the direction behind the person's back
            status->setText(QCoreApplication::translate("cadcat", "That cannot be the profile: the kernel extrudes a sketch, a line of a length, a spline or an edge of a body. "
                                           "Click the Direction field to take it as the direction."));
            return;
        }
        int target = -1;
        const bool sketch_profile = state->field[PROFILE].kind == QLatin1String("sketch");
        if (state->active == PROFILE && profile_kind) {
            target = PROFILE;
        } else if (state->active == DIRECTION && direction_kind && !sketch_profile) {
            target = DIRECTION;
        } else if (element.kind == QLatin1String("sketch")) {
            target = PROFILE;
        } else if (state->field[PROFILE].empty() && profile_kind) {
            target = PROFILE;
        } else if (direction_kind && !sketch_profile) {
            target = DIRECTION;
        }
        if (target < 0) {
            status->setText(QCoreApplication::translate("cadcat", "That element does not fit here: the profile is a sketch, a line, a spline or an edge"));
            return;
        }
        state->field[target] = element;
        state->dirty = true;
        status->clear();
        if (target == PROFILE) {
            if (element.kind == QLatin1String("sketch")) {
                state->field[DIRECTION] = Element();   // a sketch runs along its normal
            }
            set_active(DIRECTION);
        }
        show();
    };
    // A sketch clicked in the tree is a profile; an axis or a plane of the part clicked is a direction.
    doc->sketch_listener = [state, place, query](const QString &uid) {
        Element element;
        element.kind = QStringLiteral("sketch");
        element.name = uid;
        try {
            const QString name = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString();
            element.label = name.isEmpty() ? uid : name;
        } catch (const KernelError &) {
            element.label = uid;
        }
        place(element);
    };
    const auto take_datum = [state, query, place, status](const QString &uid) {
        Element element;
        element.kind = QStringLiteral("datum");
        element.name = uid;
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QJsonObject feature = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object();
                if (is_feature_curve(feature.value(QStringLiteral("type")).toString())) {
                    element.kind = QStringLiteral("curve");   // a curve and no datum: only ever the profile
                    element.label = feature.value(QStringLiteral("name")).toString(uid);
                    place(element);
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            if (type != QLatin1String("axis") && type != QLatin1String("plane")) {
                return;
            }
            const QJsonArray v = datum.value(type == QLatin1String("plane") ? QStringLiteral("normal") : QStringLiteral("direction")).toArray();
            if (v.size() != 3) {
                return;
            }
            element.vector = Vec{v.at(0).toDouble(), v.at(1).toDouble(), v.at(2).toDouble()};
            if (uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx")) {
                element.label = QCoreApplication::translate("cadcat", "%1 plane").arg(uid);
            } else {
                const QString name = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString();
                element.label = name.isEmpty() ? uid : name;
                // A line with ends, clicked where the profile is wanted, is the profile; elsewhere it is a direction.
                if (state->active == PROFILE && !uid.contains(QLatin1Char(':'))
                    && query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("type")).toString() == QLatin1String("line")) {
                    element.kind = QStringLiteral("curve");
                    element.name = uid;
                }
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
            return;
        }
        place(element);
    };
    doc->plane_listener = [take_datum](const QString &plane) { take_datum(plane); };
    doc->construction_listener = [take_datum](const QString &uid) { take_datum(uid); };
    const auto take_picks = [viewer, place] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        Element element;
        element.body = last.body;
        element.name = last.name;
        if (last.kind == QLatin1String("edge")) {
            element.kind = QStringLiteral("edge");
            element.label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name));
        } else if (last.kind == QLatin1String("face")) {
            element.kind = QStringLiteral("face");
            element.label = QCoreApplication::translate("cadcat", "Face %1").arg(last.name);
        } else {
            return;
        }
        place(element);
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });

    // A direction as a vector: an edge that is straight, a flat face's normal, a datum's, a picked axis.
    const auto direction_of = [query](const Element &element) -> std::optional<Vec> {
        if (element.kind == QLatin1String("vector") || element.kind == QLatin1String("datum")) {
            return element.vector;
        }
        if (element.kind == QLatin1String("edge")) {
            const QJsonValue answer = query(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true,"limit":100000})").arg(element.body)).object().value(QStringLiteral("edges"));
            const QJsonArray edges = answer.isArray() ? answer.toArray() : query(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true})").arg(element.body)).array();
            for (const QJsonValue &value : edges) {
                const QJsonObject edge = value.toObject();
                if (edge.value(QStringLiteral("name")).toString() != element.name || edge.value(QStringLiteral("curve")).toString() != QLatin1String("line")) {
                    continue;
                }
                const QJsonArray a = edge.value(QStringLiteral("start")).toArray(), b = edge.value(QStringLiteral("end")).toArray();
                if (a.size() == 3 && b.size() == 3) {
                    return Vec{b.at(0).toDouble() - a.at(0).toDouble(), b.at(1).toDouble() - a.at(1).toDouble(), b.at(2).toDouble() - a.at(2).toDouble()};
                }
            }
            return std::nullopt;
        }
        if (element.kind == QLatin1String("face")) {
            const QJsonArray faces = query(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(element.body)).object().value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                const QJsonObject face = value.toObject();
                bool mine = false;
                for (const QJsonValue &name : face.value(QStringLiteral("names")).toArray()) {
                    mine = mine || name.toString() == element.name;
                }
                const QJsonArray normal = face.value(QStringLiteral("normal")).toArray();
                if (mine && face.value(QStringLiteral("surface")).toString() == QLatin1String("plane") && normal.size() == 3) {
                    return Vec{normal.at(0).toDouble(), normal.at(1).toDouble(), normal.at(2).toDouble()};
                }
            }
        }
        return std::nullopt;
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
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    // The surface as the dialog stands, made in the kernel: "" when it worked, else what to say.
    const auto apply = [this, doc, state, dimension1, dimension2, mirrored, reverse, draft1, draft2, follow, direction_of, query, edit_uid, alive, take_back]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        const Element &profile = state->field[PROFILE];
        if (profile.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the profile: click the Profile field, then a sketch in the tree, a line, a spline or an edge in the view");
        }
        QJsonObject def;
        if (profile.kind == QLatin1String("sketch")) {
            // the curves of the sketch (not its points, not its construction curves)
            QJsonArray curves;
            const QJsonObject sketch = query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(profile.name)).object();
            for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") && !entity.value(QStringLiteral("construction")).toBool(false)) {
                    curves.append(entity.value(QStringLiteral("id")).toString());
                }
            }
            if (curves.isEmpty()) {
                return QCoreApplication::translate("cadcat", "That sketch has no curves to extrude");
            }
            // A side of the extent with its draft.
            const auto side = [](double distance, double draft) {
                QJsonObject made{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("distance"), distance}};
                if (std::abs(draft) > 1e-9) {
                    made.insert(QStringLiteral("taper"), QStringLiteral("%1 deg").arg(draft, 0, 'g', 12));
                }
                return made;
            };
            const double lean = draft1->value();
            const double lean2 = follow->isChecked() ? -lean : draft2->value();
            const bool drafted = std::abs(lean) > 1e-9 || std::abs(lean2) > 1e-9;
            const double second = mirrored->isChecked() ? dimension1->value() : dimension2->value();
            QJsonObject extent;
            if (mirrored->isChecked() && !drafted) {
                extent = QJsonObject{{QStringLiteral("type"), QStringLiteral("symmetric")}, {QStringLiteral("distance"), dimension1->value()}};
            } else if (second > 1e-9) {
                extent = QJsonObject{{QStringLiteral("type"), QStringLiteral("two_sides")}, {QStringLiteral("signed"), true},
                                     {QStringLiteral("side1"), side(dimension1->value(), lean)}, {QStringLiteral("side2"), side(second, lean2)}};
            } else {
                extent = side(dimension1->value(), lean);
            }
            if (dimension1->value() <= 1e-9) {
                return QCoreApplication::translate("cadcat", "Limit 1 must be more than zero");
            }
            def = state->old_type == QLatin1String("extrude") ? state->old_def : QJsonObject();
            def.insert(QStringLiteral("type"), QStringLiteral("extrude"));
            def.insert(QStringLiteral("surface"), true);
            def.insert(QStringLiteral("operation"), QStringLiteral("new_body"));
            def.remove(QStringLiteral("profiles"));
            def.insert(QStringLiteral("curves"), QJsonObject{{QStringLiteral("sketch"), profile.name}, {QStringLiteral("curves"), curves}});
            def.insert(QStringLiteral("extent"), extent);
            def.insert(QStringLiteral("flip"), reverse->isChecked());
        } else if (profile.kind == QLatin1String("curve")) {
            const Element &direction = state->field[DIRECTION];
            if (direction.empty()) {
                return QCoreApplication::translate("cadcat", "Pick the direction: click the Direction field, then an edge, a face, an axis or a plane (or X, Y, Z)");
            }
            const bool both = mirrored->isChecked();
            if (dimension1->value() + (both ? dimension1->value() : dimension2->value()) <= 1e-9) {
                return QCoreApplication::translate("cadcat", "The limits add up to nothing: give Limit 1 or Limit 2 a length");
            }
            // The direction as a reference, so that the surface follows what was picked.
            QJsonValue reference;
            if (direction.kind == QLatin1String("datum")) {
                reference = direction.name;
            } else if (direction.kind == QLatin1String("edge") || direction.kind == QLatin1String("face")) {
                reference = QJsonObject{{QStringLiteral("body"), direction.body}, {direction.kind, direction.name}};
            } else if (direction.kind == QLatin1String("reference")) {
                reference = state->old_def.value(QStringLiteral("direction"));
            } else {
                reference = QJsonObject{{QStringLiteral("origin"), QJsonArray{0, 0, 0}},
                                        {QStringLiteral("direction"), QJsonArray{direction.vector[0], direction.vector[1], direction.vector[2]}}};
            }
            def = QJsonObject{{QStringLiteral("type"), QStringLiteral("curve_extrude")}, {QStringLiteral("curve"), profile.name},
                              {QStringLiteral("direction"), reference}, {QStringLiteral("distance"), dimension1->value()}};
            if (both) {
                def.insert(QStringLiteral("symmetric"), true);
            } else if (dimension2->value() > 1e-9) {
                def.insert(QStringLiteral("distance2"), dimension2->value());
            }
            if (reverse->isChecked()) {
                def.insert(QStringLiteral("flip"), true);
            }
            const auto degrees = [](double value) { return QStringLiteral("%1 deg").arg(value, 0, 'g', 12); };
            if (std::abs(draft1->value()) > 1e-9) {
                def.insert(QStringLiteral("draft_angle"), degrees(draft1->value()));
            }
            if (both || dimension2->value() > 1e-9) {
                if (follow->isChecked() && std::abs(draft1->value()) > 1e-9) {
                    def.insert(QStringLiteral("draft_through"), true);
                } else if (!follow->isChecked() && std::abs(draft2->value()) > 1e-9) {
                    def.insert(QStringLiteral("draft2_angle"), degrees(draft2->value()));
                }
            }
        } else {
            // an edge of a body: a strip off it, along the picked direction or the normal of the face beside it
            if (dimension1->value() <= 1e-9) {
                return QCoreApplication::translate("cadcat", "Limit 1 must be more than zero");
            }
            QString face;
            const QStringList faces = profile.name.mid(2, profile.name.size() - 3).split(QLatin1Char('|'));   // E{a|b}: the faces it lies between
            if (!faces.isEmpty() && !faces.first().isEmpty()) {
                face = faces.first();
            }
            def = state->old_type == QLatin1String("ruled_surface") ? state->old_def : QJsonObject();
            def.insert(QStringLiteral("type"), QStringLiteral("ruled_surface"));
            def.insert(QStringLiteral("body"), profile.body);
            def.insert(QStringLiteral("edges"), QJsonArray{profile.name});
            def.insert(QStringLiteral("distance"), dimension1->value());
            def.insert(QStringLiteral("flip"), reverse->isChecked());
            if (!face.isEmpty()) {
                def.insert(QStringLiteral("face"), face);
            }
            const Element &direction = state->field[DIRECTION];
            if (!direction.empty()) {
                const std::optional<Vec> vector = direction_of(direction);
                if (!vector) {
                    return QCoreApplication::translate("cadcat", "The direction must be a straight edge, a flat face, an axis or a plane");
                }
                def.insert(QStringLiteral("mode"), QStringLiteral("direction"));
                def.insert(QStringLiteral("direction"), QJsonArray{(*vector)[0], (*vector)[1], (*vector)[2]});
            } else {
                def.insert(QStringLiteral("mode"), QStringLiteral("normal"));
                def.remove(QStringLiteral("direction"));
            }
        }
        take_back();
        const bool same_type = !edit_uid.isEmpty() && state->old_def.value(QStringLiteral("type")).toString() == def.value(QStringLiteral("type")).toString();
        if (!edit_uid.isEmpty() && !same_type) {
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
            const int before = features();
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
                add_to_active_set(*doc);   // the surface joins the Geometrical Set that is the work object
            }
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the surface as it would be") : error);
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Extruded surface added") : QCoreApplication::translate("cadcat", "Extruded surface edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, doc, state, viewer, alive, take_back, dialog] {
        if (alive()) {
            doc->plane_listener = nullptr;
            doc->construction_listener = nullptr;
            doc->sketch_listener = nullptr;
            viewer->set_chain_picking(false);
            QObject::disconnect(viewer, nullptr, dialog, nullptr);
            viewer->set_sketch_picking(false);
            viewer->drop_picks();
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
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
        // An existing surface: the dialog opens on its definition.
        try {
            state->old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
        state->old_type = state->old_def.value(QStringLiteral("type")).toString();
        state->made = edit_uid;
        const auto number_of = [&query](const QJsonValue &value) {
            if (!value.isString()) {
                return value.toDouble();
            }
            for (const QJsonValue &row : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                if (row.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                    return row.toObject().value(QStringLiteral("value")).toDouble();
                }
            }
            return 0.0;
        };
        reverse->setChecked(state->old_def.value(QStringLiteral("flip")).toBool(false));
        // An angle parameter is kept in radians.
        const auto degrees_of = [&number_of](const QJsonValue &value) { return value.isUndefined() ? 0.0 : number_of(value) * 180.0 / M_PI; };
        const auto drafts = [draft1, draft2, follow](double first, double second, bool straight) {
            draft1->setValue(first);
            follow->setChecked(straight);
            draft2->setValue(straight ? -first : second);
        };
        if (state->old_type == QLatin1String("ruled_surface")) {
            Element e;
            e.kind = QStringLiteral("edge");
            e.body = state->old_def.value(QStringLiteral("body")).toString();
            e.name = state->old_def.value(QStringLiteral("edges")).toArray().at(0).toString();
            e.label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(e.name));
            state->field[PROFILE] = e;
            dimension1->setValue(number_of(state->old_def.value(QStringLiteral("distance"))));
            const QJsonArray d = state->old_def.value(QStringLiteral("direction")).toArray();
            if (state->old_def.value(QStringLiteral("mode")).toString() == QLatin1String("direction") && d.size() == 3) {
                Element dir;
                dir.kind = QStringLiteral("vector");
                dir.label = QCoreApplication::translate("cadcat", "Vector (%1, %2, %3)").arg(d.at(0).toDouble(), 0, 'g', 4).arg(d.at(1).toDouble(), 0, 'g', 4).arg(d.at(2).toDouble(), 0, 'g', 4);
                dir.vector = Vec{d.at(0).toDouble(), d.at(1).toDouble(), d.at(2).toDouble()};
                state->field[DIRECTION] = dir;
            }
        } else if (state->old_type == QLatin1String("curve_extrude")) {
            Element e;
            e.kind = QStringLiteral("curve");
            e.name = state->old_def.value(QStringLiteral("curve")).toString();
            try {
                const QString name = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(e.name)).object().value(QStringLiteral("name")).toString();
                e.label = name.isEmpty() ? e.name : name;
            } catch (const KernelError &) {
                e.label = e.name;
            }
            state->field[PROFILE] = e;
            // The direction stays the reference it was until another one is picked.
            Element dir;
            dir.kind = QStringLiteral("reference");
            const QJsonValue stored = state->old_def.value(QStringLiteral("direction"));
            const QJsonObject object = stored.toObject();
            const QJsonArray fixed = object.value(QStringLiteral("direction")).toArray();
            QString named = stored.toString();
            if (named.startsWith(QLatin1Char('F'))) {
                try {
                    named = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(named)).object().value(QStringLiteral("name")).toString(named);
                } catch (const KernelError &) {
                }
            } else if (named == QLatin1String("xy") || named == QLatin1String("yz") || named == QLatin1String("zx") || named == QLatin1String("xz")) {
                named += QStringLiteral(" plane");
            }
            dir.label = stored.isString()          ? named
                        : fixed.size() == 3        ? QCoreApplication::translate("cadcat", "Vector (%1, %2, %3)").arg(fixed.at(0).toDouble(), 0, 'g', 4).arg(fixed.at(1).toDouble(), 0, 'g', 4).arg(fixed.at(2).toDouble(), 0, 'g', 4)
                        : object.contains(QStringLiteral("edge")) ? QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edge")).toString()))
                                                   : QCoreApplication::translate("cadcat", "Face %1").arg(object.value(QStringLiteral("face")).toString());
            state->field[DIRECTION] = dir;
            dimension1->setValue(number_of(state->old_def.value(QStringLiteral("distance"))));
            {
                const double first = degrees_of(state->old_def.value(QStringLiteral("draft_angle")));
                const double second = degrees_of(state->old_def.value(QStringLiteral("draft2_angle")));
                // Without a second side yet the switch stands as in a new surface.
                const bool one_side = !state->old_def.contains(QStringLiteral("distance2")) && !state->old_def.value(QStringLiteral("symmetric")).toBool(false);
                drafts(first, second, state->old_def.value(QStringLiteral("draft_through")).toBool(false) || one_side || (first == 0.0 && second == 0.0));
            }
            if (state->old_def.value(QStringLiteral("symmetric")).toBool(false)) {
                mirrored->setChecked(true);
            } else if (state->old_def.contains(QStringLiteral("distance2"))) {
                dimension2->setValue(number_of(state->old_def.value(QStringLiteral("distance2"))));
            }
        } else {
            Element e;
            e.kind = QStringLiteral("sketch");
            e.name = state->old_def.value(QStringLiteral("curves")).toObject().value(QStringLiteral("sketch")).toString();
            try {
                const QString name = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(e.name)).object().value(QStringLiteral("name")).toString();
                e.label = name.isEmpty() ? e.name : name;
            } catch (const KernelError &) {
                e.label = e.name;
            }
            state->field[PROFILE] = e;
            const QJsonObject extent = state->old_def.value(QStringLiteral("extent")).toObject();
            const QString kind = extent.value(QStringLiteral("type")).toString();
            {
                const bool two = kind == QLatin1String("two_sides");
                const double first = degrees_of(two ? extent.value(QStringLiteral("side1")).toObject().value(QStringLiteral("taper")) : extent.value(QStringLiteral("taper")));
                const double second = two ? degrees_of(extent.value(QStringLiteral("side2")).toObject().value(QStringLiteral("taper"))) : first;
                drafts(first, second, !two || std::abs(first + second) < 1e-6);
            }
            if (kind == QLatin1String("symmetric")) {
                mirrored->setChecked(true);
                dimension1->setValue(number_of(extent.value(QStringLiteral("distance"))));
            } else if (kind == QLatin1String("two_sides")) {
                dimension1->setValue(number_of(extent.value(QStringLiteral("side1")).toObject().value(QStringLiteral("distance"))));
                dimension2->setValue(number_of(extent.value(QStringLiteral("side2")).toObject().value(QStringLiteral("distance"))));
            } else {
                dimension1->setValue(number_of(extent.value(QStringLiteral("distance"))));
            }
        }
        show();
        state->dirty = true;
    }
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Extruded Surface: click the Profile field, then a sketch in the tree, a line, a spline or an edge in the view"));
}

} // namespace cadcat
