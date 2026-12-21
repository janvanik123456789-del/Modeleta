// SPDX-License-Identifier: MIT
//
// Curve Pattern: features (Pads, Pockets, Holes, ... with their fillets and chamfers) or solids copied along a curve. The curve is
// a whole sketch (its drawn lines and arcs, joined end to end; its row in the tree) or an edge of a body (with the edges joined to
// it smoothly). Copies are spaced by arc length along the curve, by a spacing or by the length from the first to the last.
// The original is tied to a place on the curve, by default the curve's point nearest to it; each copy keeps the original's
// position relative to its own place. "Keep orientation to the curve" also turns each copy as the curve's tangent turns, so a
// slot across a curved rim stays across it; without it the copies only move.
// Kernel: `path_pattern` (core/model/src/features/pattern.rs).

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgTreeModel.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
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
#include <QListWidget>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <array>
#include <functional>
#include <limits>
#include <memory>

namespace cadcat {

namespace {

class CurvePatternFilter : public QObject {
public:
    CurvePatternFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

struct CurveObject {
    bool feature = false;   // a feature, else a solid body
    QString uid;
    QString label;
};

// The features the kernel can repeat (fillets and chamfers only together with the feature they round).
bool curve_repeats(const QString &type) {
    static const QStringList types = {QStringLiteral("extrude"), QStringLiteral("hole"), QStringLiteral("revolve"), QStringLiteral("rib"),
                                      QStringLiteral("web"), QStringLiteral("sweep"), QStringLiteral("loft"), QStringLiteral("fillet"),
                                      QStringLiteral("chamfer"), QStringLiteral("rectangular_pattern"), QStringLiteral("circular_pattern"),
                                      QStringLiteral("mirror"), QStringLiteral("pattern_at_points"), QStringLiteral("path_pattern")};
    return types.contains(type);
}

QString curve_kernel_text(const char *what) {
    const QString text = QString::fromStdString(what);
    const int placed = text.indexOf(QLatin1String("\n[placed:"));
    return placed >= 0 ? text.left(placed) : text;
}

} // namespace

void NgShell::curve_pattern_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;

    struct State {
        QJsonValue curve;             // a sketch's uid (all its drawn curves), or a PathRef of edges
        QString curve_label;
        std::vector<CurveObject> objects;
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        bool replaying = false;
        bool object_field = false;    // the field picks go to
        // An edited pattern's count and distance as stored (a parameter's name keeps its expression), sent back while unchanged.
        QJsonValue kept_count, kept_distance;
        int shown_count = 0;
        double shown_distance = 0.0;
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
            return feature_of(uid).value(QStringLiteral("type")).toString();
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
    // The solid a feature is on: as the tree knows it, the bodies it made, the bodies it cut or joined, else the first solid.
    const auto body_of = [doc, feature_of, solids](const CurveObject &object) -> QString {
        if (!object.feature) {
            return object.uid;
        }
        QString body = doc->feature_body.value(object.uid);
        if (body.isEmpty()) {
            body = bodies_of_feature(*doc->document, object.uid).value(0);
        }
        if (body.isEmpty()) {
            try {
                body = feature_of(object.uid).value(QStringLiteral("def")).toObject().value(QStringLiteral("participants")).toArray().at(0).toString();
            } catch (const KernelError &) {
            }
        }
        return body.isEmpty() ? solids().value(0) : body;
    };
    // The middle of what is copied (the box around the features' faces, or around the solids): the curve's point nearest to it
    // is where the original stands on the curve.
    const auto middle_of_objects = [state, query, body_of]() -> QJsonArray {
        std::array<double, 3> low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        std::array<double, 3> high{-low[0], -low[1], -low[2]};
        bool any = false;
        const auto grow = [&](const QJsonObject &box) {
            const QJsonArray min = box.value(QStringLiteral("min")).toArray(), max = box.value(QStringLiteral("max")).toArray();
            if (min.size() < 3 || max.size() < 3) {
                return;
            }
            for (int i = 0; i < 3; ++i) {
                low[i] = std::min(low[i], min.at(i).toDouble());
                high[i] = std::max(high[i], max.at(i).toDouble());
            }
            any = true;
        };
        for (const CurveObject &object : state->objects) {
            if (object.feature) {
                for (const QJsonValue &face : query(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true})").arg(body_of(object))).array()) {
                    const QJsonObject item = face.toObject();
                    for (const QJsonValue &name : item.value(QStringLiteral("names")).toArray()) {
                        if (name.toString().startsWith(object.uid + QLatin1Char(':'))) {
                            grow(item.value(QStringLiteral("bbox")).toObject());
                            break;
                        }
                    }
                }
            } else {
                for (const QJsonValue &body : query(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
                    if (body.toObject().value(QStringLiteral("uid")).toString() == object.uid) {
                        grow(body.toObject().value(QStringLiteral("bbox")).toObject());
                    }
                }
            }
        }
        if (!any) {
            return QJsonArray();
        }
        return QJsonArray{(low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0, (low[2] + high[2]) / 2.0};
    };

    // ---- The dialog
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Curve Pattern Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QListWidget[active=\"true\"] { border: 2px solid #3b78d8; }"));
    dialog->setMinimumWidth(340);
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *curve = new QLineEdit(dialog);
    curve->setReadOnly(true);
    curve->setObjectName(QStringLiteral("curve"));
    curve->setPlaceholderText(QCoreApplication::translate("cadcat", "A sketch (its row in the tree) or an edge"));
    form->addRow(QCoreApplication::translate("cadcat", "Curve:"), curve);
    auto *objects = new QListWidget(dialog);
    objects->setMaximumHeight(64);
    objects->setSelectionMode(QAbstractItemView::ExtendedSelection);
    form->addRow(QCoreApplication::translate("cadcat", "Object:"), objects);
    auto *parameters = new QComboBox(dialog);
    parameters->setObjectName(QStringLiteral("parameters"));
    parameters->addItems({QCoreApplication::translate("cadcat", "Instance(s) & Spacing"), QCoreApplication::translate("cadcat", "Instance(s) & Length")});
    form->addRow(QCoreApplication::translate("cadcat", "Parameters:"), parameters);
    auto *instances = new QSpinBox(dialog);
    instances->setObjectName(QStringLiteral("instances"));
    instances->setRange(2, 9999);
    instances->setValue(4);
    form->addRow(QCoreApplication::translate("cadcat", "Instance(s):"), instances);
    auto *distance = new QDoubleSpinBox(dialog);
    distance->setObjectName(QStringLiteral("distance"));
    distance->setRange(0.001, 1.0e6);
    distance->setDecimals(3);
    distance->setSuffix(QStringLiteral(" mm"));
    distance->setValue(20.0);
    auto *distance_label = new QLabel(QCoreApplication::translate("cadcat", "Spacing:"), dialog);
    form->addRow(distance_label, distance);
    auto *start = new QComboBox(dialog);
    start->setObjectName(QStringLiteral("start"));
    start->addItems({QCoreApplication::translate("cadcat", "Nearest to the original"), QCoreApplication::translate("cadcat", "Start of the curve")});
    start->setToolTip(QCoreApplication::translate("cadcat", "The place on the curve the original belongs to: each copy keeps the original's position relative to its own place"));
    form->addRow(QCoreApplication::translate("cadcat", "Original at:"), start);
    auto *orient = new QCheckBox(QCoreApplication::translate("cadcat", "Keep orientation to the curve"), dialog);
    orient->setObjectName(QStringLiteral("orient"));
    orient->setToolTip(QCoreApplication::translate("cadcat", "Each copy turns as the curve's tangent turns; off: the copies only move"));
    orient->setChecked(true);
    layout->addWidget(orient);
    auto *reverse = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse direction"), dialog);
    reverse->setObjectName(QStringLiteral("reverse"));
    layout->addWidget(reverse);
    auto *symmetric = new QCheckBox(QCoreApplication::translate("cadcat", "Symmetric (copies on both sides)"), dialog);
    symmetric->setObjectName(QStringLiteral("symmetric"));
    layout->addWidget(symmetric);
    auto *status = new QLabel(dialog);
    status->setObjectName(QStringLiteral("status"));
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
    auto *cancel = button(QCoreApplication::translate("cadcat", "Cancel"));
    auto *preview = button(QCoreApplication::translate("cadcat", "Preview"));
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto say = [status](const QString &text) {
        status->setStyleSheet(QString());
        status->setText(text);
    };
    const auto complain = [status](const QString &text) {
        status->setStyleSheet(QStringLiteral("color: #b00020;"));
        status->setText(text);
    };
    const auto set_active = [state, curve, objects](bool object_field) {
        state->object_field = object_field;
        const auto mark = [](QWidget *widget, bool active) {
            widget->setProperty("active", active);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
        };
        mark(curve, !object_field);
        mark(objects, object_field);
    };
    curve->installEventFilter(new CurvePatternFilter(dialog, [set_active] { set_active(false); }));
    objects->viewport()->installEventFilter(new CurvePatternFilter(dialog, [set_active] { set_active(true); }));

    // What the form holds stays lit: the faces of the chosen features.
    const auto light = [state, query, body_of, viewer] {
        QJsonArray held;
        try {
            for (const CurveObject &object : state->objects) {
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
    const auto show = [state, curve, objects, parameters, distance_label] {
        curve->setText(state->curve_label);
        objects->clear();
        for (const CurveObject &object : state->objects) {
            objects->addItem(object.label);
        }
        distance_label->setText(parameters->currentIndex() == 1 ? QCoreApplication::translate("cadcat", "Length:") : QCoreApplication::translate("cadcat", "Spacing:"));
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
    // The curve as a PathRef: a sketch gives all its drawn (not construction) curves, read as the sketch is now.
    const auto path_of = [state, query]() -> QJsonValue {
        if (!state->curve.isString()) {
            return state->curve;
        }
        QJsonArray curves;
        for (const QJsonValue &value : query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(state->curve.toString())).object()
                                           .value(QStringLiteral("entities")).toArray()) {
            const QJsonObject entity = value.toObject();
            if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") && !entity.value(QStringLiteral("construction")).toBool(false)) {
                curves.append(entity.value(QStringLiteral("id")).toString());
            }
        }
        if (curves.isEmpty()) {
            return QJsonValue();
        }
        return QJsonObject{{QStringLiteral("sketch"), state->curve.toString()}, {QStringLiteral("curves"), curves}};
    };
    // The pattern's command as the dialog stands.
    const auto command_of = [state, edit_uid, instances, distance, parameters, start, orient, reverse, symmetric, middle_of_objects](const QJsonValue &path) -> QJsonObject {
        const bool features = !state->objects.empty() && state->objects.front().feature;
        QJsonArray list;
        for (const CurveObject &object : state->objects) {
            list.append(object.uid);
        }
        const QString key = features ? QStringLiteral("features") : QStringLiteral("bodies");
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("path_pattern")},
                        {QStringLiteral("objects"), QJsonObject{{QStringLiteral("type"), key}, {key, list}}},
                        {QStringLiteral("path"), path},
                        {QStringLiteral("quantity"), !state->kept_count.isNull() && !state->kept_count.isUndefined() && instances->value() == state->shown_count ? state->kept_count : QJsonValue(instances->value())},
                        {QStringLiteral("distance"), !state->kept_distance.isNull() && !state->kept_distance.isUndefined() && distance->value() == state->shown_distance ? state->kept_distance : QJsonValue(distance->value())},
                        {QStringLiteral("distance_type"), parameters->currentIndex() == 1 ? QStringLiteral("extent") : QStringLiteral("spacing")},
                        {QStringLiteral("start"), 0},
                        {QStringLiteral("flip"), reverse->isChecked()},
                        {QStringLiteral("along_path"), orient->isChecked()},
                        {QStringLiteral("symmetric"), symmetric->isChecked()}};
        if (start->currentIndex() == 0) {
            if (const QJsonArray middle = middle_of_objects(); !middle.isEmpty()) {
                def.insert(QStringLiteral("start_point"), middle);
            }
        }
        return edit_uid.isEmpty() ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                  : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
    };
    // "" when it worked, else what to say; the document holds the pattern afterwards.
    const auto apply = [this, doc, state, alive, take_back, command_of, path_of, light, show]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->curve.isNull() || state->curve.isUndefined()) {
            return QCoreApplication::translate("cadcat", "Pick the curve: a sketch's row in the tree, or an edge in the view");
        }
        if (state->objects.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the object: a feature in the tree, or a face of it in the view");
        }
        show();
        light();   // before the command: the faces are looked up in the shape as it stands
        try {
            const QJsonValue path = path_of();
            if (path.isNull() || path.isUndefined()) {
                return QCoreApplication::translate("cadcat", "%1 has no curves (construction curves do not count)").arg(state->curve_label);
            }
            const QString command = QString::fromUtf8(QJsonDocument(command_of(path)).toJson(QJsonDocument::Compact));
            // Tried first without touching the document: a refused pattern leaves nothing in Undo or Redo.
            const QString refused = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->preview(command.toStdString())))
                                        .object().value(QStringLiteral("error")).toString();
            if (!refused.isEmpty()) {
                return refused;
            }
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(command.toStdString()))).object();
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
            return curve_kernel_text(error.what());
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
    const auto take_curve = [state, take_back, changed, set_active](const QJsonValue &path, const QString &label) {
        take_back();
        state->curve = path;
        state->curve_label = label;
        changed();
        if (state->objects.empty()) {
            set_active(true);   // the object next
        }
    };
    const auto take_object = [state, take_back, changed, say](bool feature, const QString &uid, const QString &label) {
        take_back();
        const auto held = std::find_if(state->objects.begin(), state->objects.end(), [&uid](const CurveObject &o) { return o.uid == uid; });
        if (held != state->objects.end()) {
            if (state->replaying) {
                return;
            }
            state->objects.erase(held);
        } else if (!state->objects.empty() && state->objects.front().feature != feature) {
            say(QCoreApplication::translate("cadcat", "Solids or features: one kind at a time"));
            return;
        } else {
            state->objects.push_back(CurveObject{feature, uid, label});
        }
        changed();
    };
    // A row of the tree, or what was selected before the command: a sketch goes to Curve, a feature or a solid to Object.
    const auto take_uid = [own, type_of, name_of, solids, take_curve, take_object, say](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            if (uid.contains(QLatin1Char('.'))) {
                if (solids().contains(uid)) {
                    take_object(false, uid, name_of(uid));
                }
                return;
            }
            const QString type = type_of(uid);
            if (type == QLatin1String("sketch")) {
                take_curve(uid, name_of(uid));
                return;
            }
            if (curve_repeats(type)) {
                take_object(true, uid, name_of(uid));
                return;
            }
        } catch (const KernelError &) {
        }
        say(QCoreApplication::translate("cadcat", "Pick a sketch or an edge for the curve, or a feature to repeat"));
    };
    // In the view: an edge is the curve (with the edges joined to it smoothly), a face stands for its feature (or its solid).
    const auto take_pick = [state, own, type_of, name_of, solids, take_curve, take_object, say](const NgViewer::PickedName &pick) {
        if (own(pick.body)) {
            return;
        }
        try {
            if (pick.kind == QLatin1String("edge") && !pick.name.isEmpty()) {
                if (state->object_field && solids().contains(pick.body)) {
                    take_object(false, pick.body, name_of(pick.body));
                    return;
                }
                take_curve(QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("edges"), QJsonArray{pick.name}}},
                           QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(pick.name)));
                return;
            }
            const QString feature = pick.kind == QLatin1String("face") ? NgViewer::feature_of_names(pick.all_names) : QString();
            if (!feature.isEmpty() && curve_repeats(type_of(feature))) {
                take_object(true, feature, name_of(feature));
            } else if (solids().contains(pick.body)) {
                take_object(false, pick.body, name_of(pick.body));
            } else {
                say(QCoreApplication::translate("cadcat", "Pick an edge for the curve, or a face of the feature to repeat"));
            }
        } catch (const KernelError &error) {
            say(curve_kernel_text(error.what()));
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_pick](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty()) {
            take_pick(names.back());
        }
    });
    connect(parameters, &QComboBox::currentIndexChanged, dialog, [changed] { changed(); });
    connect(instances, &QSpinBox::valueChanged, dialog, [changed] { changed(); });
    connect(distance, &QDoubleSpinBox::valueChanged, dialog, [changed] { changed(); });
    connect(start, &QComboBox::currentIndexChanged, dialog, [changed] { changed(); });
    for (QCheckBox *box : {orient, reverse, symmetric}) {
        connect(box, &QCheckBox::toggled, dialog, [changed] { changed(); });
    }
    doc->construction_listener = take_uid;
    doc->feature_listener = take_uid;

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
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Curve Pattern added") : QCoreApplication::translate("cadcat", "Curve Pattern edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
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
                state->objects.push_back(CurveObject{true, item.toString(), name_of(item.toString())});
            }
            for (const QJsonValue &item : held.value(QStringLiteral("bodies")).toArray()) {
                state->objects.push_back(CurveObject{false, item.toString(), name_of(item.toString())});
            }
            const QJsonObject path = def.value(QStringLiteral("path")).toObject();
            if (path.contains(QStringLiteral("sketch"))) {
                // A sketch's curves stand for the whole sketch again: curves drawn since join on OK.
                state->curve = path.value(QStringLiteral("sketch")).toString();
                state->curve_label = name_of(state->curve.toString());
            } else if (path.contains(QStringLiteral("edges"))) {
                state->curve = path;
                state->curve_label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(path.value(QStringLiteral("edges")).toArray().at(0).toString()));
            } else {
                state->curve = path;
                state->curve_label = QCoreApplication::translate("cadcat", "(a curve this window does not pick)");
            }
            const auto number = [query](const QJsonValue &value, double otherwise) {
                if (value.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            return p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return value.toDouble(otherwise);
            };
            {
                const QSignalBlocker q1(parameters), q2(instances), q3(distance), q4(start), q5(orient), q6(reverse), q7(symmetric);
                parameters->setCurrentIndex(def.value(QStringLiteral("distance_type")).toString() == QLatin1String("extent") ? 1 : 0);
                const double stored = number(def.value(QStringLiteral("distance")), 20.0);
                instances->setValue(static_cast<int>(std::lround(number(def.value(QStringLiteral("quantity")), 4))));
                distance->setValue(std::abs(stored));
                state->shown_count = instances->value();
                state->shown_distance = distance->value();
                state->kept_count = def.value(QStringLiteral("quantity"));
                if (stored >= 0.0) {
                    state->kept_distance = def.value(QStringLiteral("distance"));   // a negative one is shown as Reverse and sent as a number
                }
                start->setCurrentIndex(def.contains(QStringLiteral("start_point")) ? 0 : 1);
                orient->setChecked(def.value(QStringLiteral("along_path")).toBool(false));
                reverse->setChecked(def.value(QStringLiteral("flip")).toBool(false) != (stored < 0.0));
                symmetric->setChecked(def.value(QStringLiteral("symmetric")).toBool(false));
            }
            state->made = edit_uid;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->deleteLater();
            doc->construction_listener = nullptr;
            doc->feature_listener = nullptr;
            return;
        }
    } else {
        state->replaying = true;
        replay_preselection(*doc, held_at_start);
        state->replaying = false;
        show();
        light();
        if (!state->curve.isNull() && !state->curve.isUndefined()) {
            set_active(true);
        }
    }
    dialog->show();   // not modal: the curve and the features are clicked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Curve Pattern: the curve (a sketch in the tree or an edge), then the features to repeat"));
}

// Diagnostics (CADCAT_DEBUG_CURVEPATTERN=<log file>): runs the Curve Pattern window on the opened part.
// CADCAT_DEBUG_CURVEPATTERN_SPEC: JSON {"sketch": kernel name of the curve's sketch, "features": [kernel names], "instances": n,
// "distance": mm, "length": true (Instance(s) & Length), "orient": bool, "start": "nearest" | "start", "reverse": bool,
// "symmetric": bool, "edit": {the same keys, changed on the edit}}. CADCAT_DEBUG_CURVEPATTERN_SHOT: a picture after the edit.
void NgShell::debug_curve_pattern() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_CURVEPATTERN"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_CURVEPATTERN_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto features = [ask] { return ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray(); };
    const auto uid_of = [&](const QString &name) {
        for (const QJsonValue &feature : features()) {
            if (feature.toObject().value(QStringLiteral("name")).toString() == name) {
                return feature.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        return QString();
    };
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
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Curve Pattern Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto shown = [&] {
        if (QDialog *dialog = window()) {
            QStringList out{dialog->findChild<QLineEdit *>(QStringLiteral("curve"))->text()};
            QListWidget *list = dialog->findChild<QListWidget *>();
            for (int i = 0; i < list->count(); ++i) {
                out << list->item(i)->text();
            }
            out << dialog->findChild<QComboBox *>(QStringLiteral("parameters"))->currentText()
                << QStringLiteral("n=%1").arg(dialog->findChild<QSpinBox *>(QStringLiteral("instances"))->value())
                << QStringLiteral("d=%1").arg(dialog->findChild<QDoubleSpinBox *>(QStringLiteral("distance"))->value())
                << dialog->findChild<QComboBox *>(QStringLiteral("start"))->currentText();
            for (const char *box : {"orient", "reverse", "symmetric"}) {
                out << QStringLiteral("%1=%2").arg(QLatin1String(box)).arg(dialog->findChild<QCheckBox *>(QLatin1String(box))->isChecked());
            }
            QLabel *status = dialog->findChild<QLabel *>(QStringLiteral("status"));
            if (!status->styleSheet().isEmpty()) {
                out << QStringLiteral("ERROR ") + status->text();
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
    // The spec's settings typed into the open window.
    const auto set = [&](const QJsonObject &values) {
        QDialog *dialog = window();
        if (dialog == nullptr) {
            return;
        }
        if (values.contains(QStringLiteral("length"))) {
            dialog->findChild<QComboBox *>(QStringLiteral("parameters"))->setCurrentIndex(values.value(QStringLiteral("length")).toBool() ? 1 : 0);
        }
        if (values.contains(QStringLiteral("instances"))) {
            dialog->findChild<QSpinBox *>(QStringLiteral("instances"))->setValue(values.value(QStringLiteral("instances")).toInt());
        }
        if (values.contains(QStringLiteral("distance"))) {
            dialog->findChild<QDoubleSpinBox *>(QStringLiteral("distance"))->setValue(values.value(QStringLiteral("distance")).toDouble());
        }
        if (values.contains(QStringLiteral("start"))) {
            dialog->findChild<QComboBox *>(QStringLiteral("start"))->setCurrentIndex(values.value(QStringLiteral("start")).toString() == QLatin1String("start") ? 1 : 0);
        }
        for (const char *box : {"orient", "reverse", "symmetric"}) {
            if (values.contains(QLatin1String(box))) {
                dialog->findChild<QCheckBox *>(QLatin1String(box))->setChecked(values.value(QLatin1String(box)).toBool());
            }
        }
    };
    const QString sketch = uid_of(spec.value(QStringLiteral("sketch")).toString());
    // The sketch and the features are given the way the tree's rows give them, into the open window.
    const auto open = [&](const QString &edit_uid) {
        curve_pattern_dialog(*doc, edit_uid);
        if (window() == nullptr || !edit_uid.isEmpty()) {
            return;
        }
        if (doc->feature_listener) {
            doc->feature_listener(sketch);
            for (const QJsonValue &name : spec.value(QStringLiteral("features")).toArray()) {
                doc->feature_listener(uid_of(name.toString()));
            }
        }
        set(spec);
    };
    state_of(QStringLiteral("start"));
    open(QString());
    shown();
    press(QStringLiteral("Preview"));
    shown();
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
    if (spec.contains(QStringLiteral("edit"))) {
        open(last);
        shown();
        set(spec.value(QStringLiteral("edit")).toObject());
        press(QStringLiteral("OK"));
        say(QStringLiteral("def after edit: %1").arg(def()));
        state_of(QStringLiteral("edited"));
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CURVEPATTERN_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_CURVEPATTERN_SHOT"));
    }
    rebuild_tree(*doc);
    QStringList rows;
    const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            if (level <= 2) {
                rows << QString(2 * level, QLatin1Char(' ')) + index.data(Qt::DisplayRole).toString();
            }
            walk(index, level + 1);
        }
    };
    walk(QModelIndex(), 0);
    say(QStringLiteral("tree:\n%1").arg(rows.join(QLatin1Char('\n'))));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
