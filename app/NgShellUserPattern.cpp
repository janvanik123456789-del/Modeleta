// SPDX-License-Identifier: MIT
//
// The classic User Pattern Definition: features (Pads, Pockets, Holes, ... with their fillets and chamfers) or solids copied to the
// points of a sketch. The whole sketch is picked (its row in the tree), not point by point: every point of its geometry that no
// curve ends or centres on, and that is not construction, gets a copy. The anchor is the sketch point the original stands at:
// each copy keeps the original's position relative to it, and no copy is made at the anchor itself. Without an anchor the
// kernel picks one (the middle of the holes, else of the objects) and every point gets a copy.
// The points are read again whenever the pattern is edited, so points added to the sketch since join on the next OK.
// Kernel: `pattern_at_points` (core/model/src/features/point_pattern.rs).

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgTreeModel.hpp"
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
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QShortcut>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class UserPatternFilter : public QObject {
public:
    UserPatternFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

struct PatternObject {
    bool feature = false;   // a feature, else a solid body
    QString uid;
    QString label;
};

// A point of the sketch's geometry, named as the tree names it (Point.N).
struct PositionPoint {
    QString id;
    QString name;
    double u = 0.0, v = 0.0;
    bool construction = false;
};

// The features the kernel can repeat (fillets and chamfers only together with the feature they round).
bool repeats(const QString &type) {
    static const QStringList types = {QStringLiteral("extrude"), QStringLiteral("hole"), QStringLiteral("revolve"), QStringLiteral("rib"),
                                      QStringLiteral("web"), QStringLiteral("sweep"), QStringLiteral("loft"), QStringLiteral("fillet"),
                                      QStringLiteral("chamfer"), QStringLiteral("rectangular_pattern"), QStringLiteral("circular_pattern"),
                                      QStringLiteral("mirror"), QStringLiteral("pattern_at_points"), QStringLiteral("path_pattern")};
    return types.contains(type);
}

QString kernel_text(const char *what) {
    const QString text = QString::fromStdString(what);
    const int placed = text.indexOf(QLatin1String("\n[placed:"));
    return placed >= 0 ? text.left(placed) : text;
}

// The points of a sketch a pattern can stand on, in the tree's order and with its names: the points no curve ends or centres on,
// not the origin, not hidden helpers.
std::vector<PositionPoint> position_points(NgDocument &document, const QString &sketch_uid) {
    std::vector<PositionPoint> out;
    const QJsonObject sketch = QJsonDocument::fromJson(QByteArray::fromStdString(
                                   document.query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch_uid).toStdString())))
                                   .object();
    const QJsonArray entities = sketch.value(QStringLiteral("entities")).toArray();
    QSet<QString> used;
    for (const QJsonValue &value : entities) {
        for (const char *key : {"start", "end", "center"}) {
            const QString point = value.toObject().value(QLatin1String(key)).toString();
            if (!point.isEmpty()) {
                used.insert(point);
            }
        }
    }
    QSet<QString> helpers;
    for (const QJsonValue &id : sketch.value(QStringLiteral("helpers")).toArray()) {
        helpers.insert(id.toString());
    }
    int number = 0;
    for (const QJsonValue &value : entities) {
        const QJsonObject entity = value.toObject();
        const QString id = entity.value(QStringLiteral("id")).toString();
        if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") || used.contains(id) || helpers.contains(id)) {
            continue;
        }
        const QJsonArray at = entity.value(QStringLiteral("at")).toArray();
        if (at.size() < 2) {
            continue;
        }
        if (entity.value(QStringLiteral("fixed")).toBool(false) && std::abs(at.at(0).toDouble()) < 1e-9 && std::abs(at.at(1).toDouble()) < 1e-9) {
            continue;   // the origin
        }
        out.push_back(PositionPoint{id, QStringLiteral("Point.%1").arg(++number), at.at(0).toDouble(), at.at(1).toDouble(),
                                    entity.value(QStringLiteral("construction")).toBool(false)});
    }
    return out;
}

} // namespace

void NgShell::user_pattern_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;

    struct State {
        QString sketch;
        QString sketch_label;
        std::vector<PositionPoint> points;
        QString anchor;               // the anchor's point id, "" for Automatic
        std::vector<PatternObject> objects;
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        bool replaying = false;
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
    const auto body_of = [doc, feature_of, solids](const PatternObject &object) -> QString {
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

    // ---- The dialog
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "User Pattern Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QListWidget[active=\"true\"] { border: 2px solid #3b78d8; }"));
    dialog->setMinimumWidth(320);
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *positions = new QLineEdit(dialog);
    positions->setReadOnly(true);
    positions->setObjectName(QStringLiteral("positions"));
    positions->setPlaceholderText(QCoreApplication::translate("cadcat", "A sketch with points (its row in the tree)"));
    form->addRow(QCoreApplication::translate("cadcat", "Positions:"), positions);
    auto *anchor = new QComboBox(dialog);
    anchor->setObjectName(QStringLiteral("anchor"));
    anchor->setToolTip(QCoreApplication::translate("cadcat", "The sketch point the original stands at: each copy keeps the original's position relative to it"));
    form->addRow(QCoreApplication::translate("cadcat", "Anchor:"), anchor);
    auto *objects = new QListWidget(dialog);
    objects->setMaximumHeight(64);
    objects->setSelectionMode(QAbstractItemView::ExtendedSelection);
    form->addRow(QCoreApplication::translate("cadcat", "Object:"), objects);
    auto *count = new QLabel(dialog);
    count->setObjectName(QStringLiteral("count"));
    form->addRow(QCoreApplication::translate("cadcat", "Instances:"), count);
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
    const auto set_active = [positions, objects](bool object_field) {
        const auto mark = [](QWidget *widget, bool active) {
            widget->setProperty("active", active);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
        };
        mark(positions, !object_field);
        mark(objects, object_field);
    };
    positions->installEventFilter(new UserPatternFilter(dialog, [set_active] { set_active(false); }));
    objects->viewport()->installEventFilter(new UserPatternFilter(dialog, [set_active] { set_active(true); }));

    // The copies the pattern makes: the sketch's points but the construction ones and the anchor.
    const auto targets = [state] {
        QStringList ids;
        for (const PositionPoint &point : state->points) {
            if (!point.construction && point.id != state->anchor) {
                ids << point.id;
            }
        }
        return ids;
    };
    // What the form holds stays lit: the faces of the chosen features.
    const auto light = [state, query, body_of, viewer] {
        QJsonArray held;
        try {
            for (const PatternObject &object : state->objects) {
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
    const auto show = [state, positions, anchor, objects, count, targets] {
        positions->setText(state->sketch_label);
        {
            const QSignalBlocker quiet(anchor);
            anchor->clear();
            anchor->addItem(QCoreApplication::translate("cadcat", "Automatic"), QString());
            for (const PositionPoint &point : state->points) {
                anchor->addItem(QStringLiteral("%1 (%2; %3)%4").arg(point.name).arg(point.u, 0, 'f', 2).arg(point.v, 0, 'f', 2)
                                    .arg(point.construction ? QCoreApplication::translate("cadcat", ", construction") : QString()),
                                point.id);
            }
            anchor->setCurrentIndex(std::max(0, anchor->findData(state->anchor)));
        }
        objects->clear();
        for (const PatternObject &object : state->objects) {
            objects->addItem(object.label);
        }
        count->setText(state->sketch.isEmpty() ? QString() : QString::number(targets().size()));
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
    // The pattern's command as the dialog stands.
    const auto command_of = [state, edit_uid, targets]() -> QJsonObject {
        const bool features = !state->objects.empty() && state->objects.front().feature;
        QJsonArray list;
        for (const PatternObject &object : state->objects) {
            list.append(object.uid);
        }
        QJsonArray points;
        for (const QString &id : targets()) {
            points.append(QJsonObject{{QStringLiteral("point"), QJsonObject{{QStringLiteral("sketch"), state->sketch}, {QStringLiteral("point"), id}}}});
        }
        const QString key = features ? QStringLiteral("features") : QStringLiteral("bodies");
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("pattern_at_points")},
                        {QStringLiteral("objects"), QJsonObject{{QStringLiteral("type"), key}, {key, list}}},
                        {QStringLiteral("targets"), points}};
        if (!state->anchor.isEmpty()) {
            def.insert(QStringLiteral("anchor"), QJsonObject{{QStringLiteral("point"), QJsonObject{{QStringLiteral("sketch"), state->sketch}, {QStringLiteral("point"), state->anchor}}}});
        }
        return edit_uid.isEmpty() ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                  : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
    };
    // "" when it worked, else what to say; the document holds the pattern afterwards.
    const auto apply = [this, doc, state, alive, take_back, command_of, light, targets, show]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->sketch.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the sketch with the positions: its row in the tree");
        }
        if (state->objects.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the object: a feature in the tree, or a face of it in the view");
        }
        try {
            state->points = position_points(*doc->document, state->sketch);   // the sketch as it is now
        } catch (const KernelError &error) {
            return kernel_text(error.what());
        }
        if (!state->anchor.isEmpty() && std::none_of(state->points.begin(), state->points.end(), [&](const PositionPoint &p) { return p.id == state->anchor; })) {
            state->anchor.clear();   // the anchor point is gone from the sketch
        }
        show();
        if (targets().isEmpty()) {
            return QCoreApplication::translate("cadcat", "The sketch has no point for a copy (besides the anchor and construction points)");
        }
        light();   // before the command: the faces are looked up in the shape as it stands
        try {
            const QString command = QString::fromUtf8(QJsonDocument(command_of()).toJson(QJsonDocument::Compact));
            // Tried first without touching the document: a refused pattern leaves nothing in Undo or Redo.
            const QString refused = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->preview(command.toStdString())))
                                        .object().value(QStringLiteral("error")).toString();
            if (!refused.isEmpty()) {
                // Automatic takes the middle of the holes (or of the objects), which need not lie on the sketch's plane
                return state->anchor.isEmpty() ? refused + QCoreApplication::translate("cadcat", ". Pick the Anchor: the sketch point the original stands at") : refused;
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
            return kernel_text(error.what());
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
    const auto take_sketch = [this, doc, state, take_back, changed, name_of, complain](const QString &uid) {
        take_back();
        try {
            std::vector<PositionPoint> points = position_points(*doc->document, uid);
            if (points.empty()) {
                complain(QCoreApplication::translate("cadcat", "%1 has no points: draw them with the Point tool of the sketcher").arg(name_of(uid)));
                return;
            }
            if (uid != state->sketch) {
                state->anchor.clear();
            }
            state->sketch = uid;
            state->sketch_label = name_of(uid);
            state->points = std::move(points);
        } catch (const KernelError &error) {
            complain(kernel_text(error.what()));
            return;
        }
        changed();
    };
    const auto take_object = [state, take_back, changed, say](bool feature, const QString &uid, const QString &label) {
        take_back();
        const auto held = std::find_if(state->objects.begin(), state->objects.end(), [&uid](const PatternObject &o) { return o.uid == uid; });
        if (held != state->objects.end()) {
            if (state->replaying) {
                return;
            }
            state->objects.erase(held);
        } else if (!state->objects.empty() && state->objects.front().feature != feature) {
            say(QCoreApplication::translate("cadcat", "Solids or features: one kind at a time"));
            return;
        } else {
            state->objects.push_back(PatternObject{feature, uid, label});
        }
        changed();
    };
    // A row of the tree, or what was selected before the command: the sketch goes to Positions, a feature to Object.
    const auto take_uid = [own, type_of, name_of, solids, take_sketch, take_object, say](const QString &uid) {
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
                take_sketch(uid);
                return;
            }
            if (repeats(type)) {
                take_object(true, uid, name_of(uid));
                return;
            }
        } catch (const KernelError &) {
        }
        say(QCoreApplication::translate("cadcat", "Pick a sketch with points, or a feature to repeat"));
    };
    // A point row of the sketch in the tree: the anchor.
    const auto take_point = [state, take_sketch, changed](const QString &item) {
        const QString sketch = item.section(QLatin1Char('/'), 0, 0), point = item.section(QLatin1Char('/'), 1);
        if (point.isEmpty()) {
            return;
        }
        if (sketch != state->sketch) {
            take_sketch(sketch);
            if (state->sketch != sketch) {
                return;
            }
        }
        if (std::none_of(state->points.begin(), state->points.end(), [&](const PositionPoint &p) { return p.id == point; })) {
            return;   // an end of a curve: no position
        }
        state->anchor = point;
        changed();
    };
    const auto take_pick = [own, type_of, name_of, solids, take_object, say](const NgViewer::PickedName &pick) {
        if (own(pick.body)) {
            return;
        }
        try {
            // A face of a Pad, a Pocket or a Hole stands for that feature, anything else for its solid.
            const QString feature = pick.kind == QLatin1String("face") ? NgViewer::feature_of_names(pick.all_names) : QString();
            if (!feature.isEmpty() && repeats(type_of(feature))) {
                take_object(true, feature, name_of(feature));
            } else if (solids().contains(pick.body)) {
                take_object(false, pick.body, name_of(pick.body));
            } else {
                say(QCoreApplication::translate("cadcat", "Pick a face of the feature to repeat; the sketch is picked in the tree"));
            }
        } catch (const KernelError &error) {
            say(kernel_text(error.what()));
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_pick](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty()) {
            take_pick(names.back());
        }
    });
    connect(anchor, &QComboBox::currentIndexChanged, dialog, [state, anchor, changed] {
        state->anchor = anchor->currentData().toString();
        changed();
    });
    doc->construction_listener = take_uid;
    doc->feature_listener = take_uid;
    doc->sketch_item_listener = take_point;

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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "User Pattern added") : QCoreApplication::translate("cadcat", "User Pattern edited"));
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
        doc->sketch_item_listener = nullptr;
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
                state->objects.push_back(PatternObject{true, item.toString(), name_of(item.toString())});
            }
            for (const QJsonValue &item : held.value(QStringLiteral("bodies")).toArray()) {
                state->objects.push_back(PatternObject{false, item.toString(), name_of(item.toString())});
            }
            const QJsonObject first = def.value(QStringLiteral("targets")).toArray().at(0).toObject().value(QStringLiteral("point")).toObject();
            state->sketch = first.value(QStringLiteral("sketch")).toString();
            if (state->sketch.isEmpty()) {
                hint_->setText(QCoreApplication::translate("cadcat", "This pattern does not stand on a sketch's points and cannot be edited here"));
                dialog->deleteLater();
                doc->construction_listener = nullptr;
                doc->feature_listener = nullptr;
                doc->sketch_item_listener = nullptr;
                return;
            }
            state->sketch_label = name_of(state->sketch);
            state->points = position_points(*doc->document, state->sketch);
            state->anchor = def.value(QStringLiteral("anchor")).toObject().value(QStringLiteral("point")).toObject().value(QStringLiteral("point")).toString();
            state->made = edit_uid;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->deleteLater();
            doc->construction_listener = nullptr;
            doc->feature_listener = nullptr;
            doc->sketch_item_listener = nullptr;
            return;
        }
    } else {
        state->replaying = true;
        replay_preselection(*doc, held_at_start);
        state->replaying = false;
        show();
        light();
        if (!state->sketch.isEmpty()) {
            set_active(true);
        }
    }
    dialog->show();   // not modal: the sketch and the features are clicked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "User Pattern: the sketch in the tree, the anchor (a point row of the sketch, or the list), the features"));
}

// Diagnostics (CADCAT_DEBUG_USERPATTERN=<log file>): runs the User Pattern window on the opened part. CADCAT_DEBUG_USERPATTERN_SPEC:
// JSON {"sketch": kernel name of the sketch, "features": [kernel names], "anchor": "Point.N" or absent (Automatic)}.
void NgShell::debug_user_pattern() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_USERPATTERN"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_USERPATTERN_SPEC"));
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
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("User Pattern Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto shown = [&] {
        if (QDialog *dialog = window()) {
            QStringList out{dialog->findChild<QLineEdit *>(QStringLiteral("positions"))->text(),
                            QStringLiteral("anchor ") + dialog->findChild<QComboBox *>(QStringLiteral("anchor"))->currentText()};
            QListWidget *list = dialog->findChild<QListWidget *>();
            for (int i = 0; i < list->count(); ++i) {
                out << list->item(i)->text();
            }
            out << QStringLiteral("instances ") + dialog->findChild<QLabel *>(QStringLiteral("count"))->text();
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
    const QString sketch = uid_of(spec.value(QStringLiteral("sketch")).toString());
    // The sketch, the features and the anchor are given the way the tree's rows give them, into the open window.
    const auto open = [&](const QString &edit_uid) {
        user_pattern_dialog(*doc, edit_uid);
        if (window() == nullptr || !edit_uid.isEmpty()) {
            return;
        }
        if (doc->feature_listener) {
            doc->feature_listener(sketch);
            for (const QJsonValue &name : spec.value(QStringLiteral("features")).toArray()) {
                doc->feature_listener(uid_of(name.toString()));
            }
        }
        if (spec.contains(QStringLiteral("anchor")) && doc->sketch_item_listener) {
            for (const PositionPoint &point : position_points(*doc->document, sketch)) {
                if (point.name == spec.value(QStringLiteral("anchor")).toString()) {
                    doc->sketch_item_listener(sketch + QLatin1Char('/') + point.id);
                }
            }
        }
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
    // A point added to the sketch joins on the next edit.
    if (spec.contains(QStringLiteral("add_point"))) {
        const QJsonArray at = spec.value(QStringLiteral("add_point")).toArray();
        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.add_point")}, {QStringLiteral("sketch"), sketch},
                                                         {QStringLiteral("at"), at}})
                                   .toJson(QJsonDocument::Compact).toStdString());
        refresh_document(*doc, false);
        state_of(QStringLiteral("point added"));
    }
    open(last);
    shown();
    press(QStringLiteral("OK"));
    say(QStringLiteral("def after edit: %1").arg(def()));
    state_of(QStringLiteral("edited"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_USERPATTERN_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_USERPATTERN_SHOT"));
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
