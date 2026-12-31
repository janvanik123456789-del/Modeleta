// SPDX-License-Identifier: MIT
//
// The classic Spline Definition (Wireframe): the points in a list, tangents at them. The points are picked in the view or the tree while
// the dialog stays open - construction points, ends of lines and splines, vertices - and the curve is drawn again after every change.
// A line, a plane, an edge or a curve picked gives the tangent of the row marked in the list: Explicit (parallel to a line, a
// plane's normal) or From curve (the curve's tangent there). The kernel's `spline` is the classic curve (core/model/src/features/spline.rs).
// Curvature constraints and Geometry on support stand grey for later.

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
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

// The element a tangent is taken from: `line` for Explicit (a reference), `curve` for From curve (a path); either may be absent.
struct Direction {
    QJsonValue line;
    QJsonValue curve;
    QString label;
    bool empty() const { return label.isEmpty(); }
};

struct SplineRow {
    QJsonValue point;
    QString label;
    Direction tangent;
    bool from_curve = false;
    bool reverse = false;
    double tension = 1.0;
    QJsonValue kept_tension;   // the parameter an edited spline held, kept while the number stays
    double shown_tension = 1.0;
};

} // namespace

void NgShell::spline_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    NgViewer *viewer = doc->viewer;

    struct State {
        std::vector<SplineRow> rows;
        QString made;       // the uid of the spline the preview made (or the one edited)
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        bool applying = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto feature_of = [query](const QString &uid) {
        return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object();
    };

    // ---- The dialog, as classic CAD lays it out
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("spline_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Spline Definition"));
    auto *layout = new QVBoxLayout(dialog);

    auto *table = new QTableWidget(0, 6, dialog);
    table->setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "No."), QCoreApplication::translate("cadcat", "Point"), QCoreApplication::translate("cadcat", "Tangent"), QCoreApplication::translate("cadcat", "Tension"),
                                      QCoreApplication::translate("cadcat", "Curvature Direction"), QCoreApplication::translate("cadcat", "Curvature Radius")});
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);   // the tangent takes what is left
    table->setColumnHidden(4, true);   // curvature: comes later
    table->setColumnHidden(5, true);
    table->setMinimumSize(150, 200);
    layout->addWidget(table, 1);

    auto *modes = new QVBoxLayout;
    auto *after = new QRadioButton(QCoreApplication::translate("cadcat", "Add Point After"), dialog);
    auto *before = new QRadioButton(QCoreApplication::translate("cadcat", "Add Point Before"), dialog);
    auto *replace = new QRadioButton(QCoreApplication::translate("cadcat", "Replace Point"), dialog);
    after->setChecked(true);
    modes->addWidget(after);
    modes->addWidget(before);
    modes->addWidget(replace);
    layout->addLayout(modes);

    auto *support_row = new QHBoxLayout;
    auto *on_support = new QCheckBox(QCoreApplication::translate("cadcat", "Geometry on support"), dialog);
    on_support->setEnabled(false);
    on_support->setProperty(kUnmadeProperty, true);
    on_support->setToolTip(QCoreApplication::translate("cadcat", "Comes later"));
    auto *support = new QLineEdit(QCoreApplication::translate("cadcat", "No selection"), dialog);
    support->setEnabled(false);
    support->setProperty(kUnmadeProperty, true);
    support_row->addWidget(on_support);
    support_row->addWidget(support);
    support_row->addStretch();
    layout->addLayout(support_row);
    auto *close_spline = new QCheckBox(QCoreApplication::translate("cadcat", "Close Spline"), dialog);
    layout->addWidget(close_spline);

    auto *parameters = new QGroupBox(dialog);
    auto *form = new QFormLayout(parameters);
    auto *constraint = new QComboBox(parameters);
    constraint->addItems({QCoreApplication::translate("cadcat", "Explicit"), QCoreApplication::translate("cadcat", "From curve")});
    form->addRow(QCoreApplication::translate("cadcat", "Constraint type:"), constraint);
    auto *element = new QLineEdit(parameters);
    element->setReadOnly(true);
    element->setPlaceholderText(QCoreApplication::translate("cadcat", "Click a line, plane or curve"));
    form->addRow(QCoreApplication::translate("cadcat", "Element:"), element);
    auto *tension = new QDoubleSpinBox(parameters);
    tension->setRange(0.001, 1000.0);
    tension->setDecimals(3);
    tension->setValue(1.0);
    form->addRow(QCoreApplication::translate("cadcat", "Tangent Tension:"), tension);
    auto *continuity = new QComboBox(parameters);
    continuity->addItem(QCoreApplication::translate("cadcat", "Tangency"));
    continuity->setProperty(kUnmadeProperty, true);
    continuity->setToolTip(QCoreApplication::translate("cadcat", "Curvature continuity comes later"));
    form->addRow(QCoreApplication::translate("cadcat", "Continuity:"), continuity);
    layout->addWidget(parameters);

    auto *removes = new QGridLayout;
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };
    auto *remove_point = button(QCoreApplication::translate("cadcat", "Remove Point"));
    auto *remove_tangent = button(QCoreApplication::translate("cadcat", "Remove Tgt."));
    auto *reverse_tangent = button(QCoreApplication::translate("cadcat", "Reverse Tgt."));
    auto *remove_curvature = button(QCoreApplication::translate("cadcat", "Remove Cur."));
    remove_curvature->setEnabled(false);
    remove_curvature->setProperty(kUnmadeProperty, true);
    remove_curvature->setToolTip(QCoreApplication::translate("cadcat", "Comes later"));
    remove_curvature->hide();
    removes->addWidget(remove_point, 0, 0, 1, 2);
    removes->addWidget(remove_tangent, 1, 0);
    removes->addWidget(reverse_tangent, 1, 1);
    layout->addLayout(removes);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = button(QCoreApplication::translate("cadcat", "OK"));
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    auto *cancel = button(QCoreApplication::translate("cadcat", "Cancel"));
    auto *preview = button(QCoreApplication::translate("cadcat", "Preview"));
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    // ---- The list and the marked row
    const auto current = [state, table] {
        const int row = table->currentRow();
        return row >= 0 && row < static_cast<int>(state->rows.size()) ? row : -1;
    };
    const auto mark = point_marker(dialog, viewer);   // the point of the marked row shows in the view
    const auto show_row = [doc, mark, state, current, element, tension, constraint, remove_point, remove_tangent, reverse_tangent, parameters] {
        const int row = current();
        const QSignalBlocker one(tension), two(constraint);
        const SplineRow held = row >= 0 ? state->rows[row] : SplineRow();
        std::vector<std::array<double, 3>> places;
        if (row >= 0) {
            if (const auto at = point_of_reference(*doc->document, held.point)) {
                places.push_back(*at);
            }
        }
        mark(std::move(places));
        element->setText(held.tangent.label);
        tension->setValue(held.tension);
        constraint->setCurrentIndex(held.from_curve ? 1 : 0);
        parameters->setEnabled(row >= 0);
        remove_point->setEnabled(row >= 0);
        remove_tangent->setEnabled(row >= 0 && !held.tangent.empty());
        reverse_tangent->setEnabled(row >= 0 && !held.tangent.empty());
    };
    const auto show = [state, table, show_row](int mark) {
        const QSignalBlocker block(table);
        table->setRowCount(static_cast<int>(state->rows.size()));
        for (int r = 0; r < static_cast<int>(state->rows.size()); ++r) {
            const SplineRow &row = state->rows[r];
            const QString tangent = row.tangent.empty() ? QString() : row.tangent.label + (row.reverse ? QCoreApplication::translate("cadcat", " (reversed)") : QString());
            const QStringList texts{QString::number(r + 1), row.label, tangent, row.tangent.empty() ? QString() : QString::number(row.tension), QString(), QString()};
            for (int c = 0; c < texts.size(); ++c) {
                table->setItem(r, c, new QTableWidgetItem(texts[c]));
            }
        }
        mark = std::min(mark, static_cast<int>(state->rows.size()) - 1);
        if (mark >= 0) {
            table->selectRow(mark);
            table->setCurrentCell(mark, 0);
        }
        show_row();
    };

    // ---- The spline as the dialog stands, drawn at once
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
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, close_spline, alive, take_back, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        const int least = close_spline->isChecked() ? 3 : 2;
        if (static_cast<int>(state->rows.size()) < least) {
            return close_spline->isChecked() ? QCoreApplication::translate("cadcat", "A closed spline needs at least three points") : QCoreApplication::translate("cadcat", "Pick at least two points");
        }
        QJsonArray points;
        for (const SplineRow &row : state->rows) {
            QJsonObject point{{QStringLiteral("point"), row.point}};
            if (!row.tangent.empty()) {
                QJsonObject tangent;
                if (row.from_curve) {
                    tangent.insert(QStringLiteral("curve"), row.tangent.curve);
                } else {
                    tangent.insert(QStringLiteral("line"), row.tangent.line);
                }
                if (row.reverse) {
                    tangent.insert(QStringLiteral("reverse"), true);
                }
                point.insert(QStringLiteral("tangent"), tangent);
                if (!row.kept_tension.isUndefined() && !row.kept_tension.isNull() && std::abs(row.tension - row.shown_tension) < 1e-9) {
                    point.insert(QStringLiteral("tension"), row.kept_tension);
                } else if (std::abs(row.tension - 1.0) > 1e-9) {
                    point.insert(QStringLiteral("tension"), row.tension);
                }
            }
            points.append(point);
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("spline")}, {QStringLiteral("points"), points}};
        if (close_spline->isChecked()) {
            def.insert(QStringLiteral("closed"), true);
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
    const auto say_error = [status](const QString &error) {
        status->setStyleSheet(QStringLiteral("color: #b00020;"));
        status->setText(error);
    };
    const auto draw = [state, apply, say_error, status] {
        state->dirty = true;
        const QString error = apply();
        status->setStyleSheet(QString());
        status->clear();
        if (error.isEmpty()) {
            return;
        }
        if (state->rows.size() < 2) {
            status->setText(error);   // not wrong yet: only not enough
        } else {
            say_error(error);
        }
    };

    // ---- Elements: points go into the list, anything with a direction becomes the marked point's tangent
    const auto add_point = [state, current, show, draw, status, before, replace](const QJsonValue &point, const QString &label) {
        for (const SplineRow &row : state->rows) {
            if (row.point == point) {
                status->setStyleSheet(QString());
                status->setText(QCoreApplication::translate("cadcat", "%1 is in the list already").arg(label));
                return;
            }
        }
        const int row = current();
        SplineRow made;
        made.point = point;
        made.label = label;
        int at = static_cast<int>(state->rows.size());
        if (replace->isChecked() && row >= 0) {
            state->rows[row].point = point;
            state->rows[row].label = label;
            at = row;
        } else {
            if (row >= 0) {
                at = before->isChecked() ? row : row + 1;
            }
            state->rows.insert(state->rows.begin() + at, made);
        }
        show(at);
        draw();
    };
    const auto set_tangent = [state, current, constraint, show, draw, status](const Direction &direction) {
        const int row = current();
        if (row < 0) {
            status->setStyleSheet(QString());
            status->setText(QCoreApplication::translate("cadcat", "Pick a point first: the element gives its tangent"));
            return;
        }
        SplineRow &held = state->rows[row];
        bool from_curve = constraint->currentIndex() == 1;
        if (from_curve && direction.curve.isNull()) {
            from_curve = false;   // a plane or an axis has no curve to take the tangent from
        } else if (!from_curve && direction.line.isNull()) {
            from_curve = true;    // a spline is no direction by itself
        }
        held.tangent = direction;
        held.from_curve = from_curve;
        show(row);
        draw();
    };
    // Whether a wireframe element belongs to the spline being made: a click on its own preview picks nothing.
    const auto own = [state](const QString &uid) { return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0) == state->made; };
    const auto take_datum = [query, feature_of, add_point, set_tangent, own, status](const QString &uid) {
        if (own(uid)) {
            return;
        }
        const QString id = uid == QLatin1String("zx") ? QStringLiteral("xz") : uid;
        try {
            const bool feature_only = id.startsWith(QLatin1Char('F')) && !id.contains(QLatin1Char(':'));
            const QJsonObject feature = feature_only ? feature_of(id) : QJsonObject();
            const QString type = feature.value(QStringLiteral("type")).toString();
            if (is_feature_curve(type)) {
                set_tangent(Direction{QJsonValue(), QJsonObject{{QStringLiteral("feature"), id}}, feature.value(QStringLiteral("name")).toString(id)});
                return;
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(id)).object();
            const QString kind = datum.value(QStringLiteral("type")).toString();
            const bool origin_plane = id == QLatin1String("xy") || id == QLatin1String("yz") || id == QLatin1String("xz");
            const QString label = origin_plane ? QCoreApplication::translate("cadcat", "%1 plane").arg(id == QLatin1String("xz") ? QStringLiteral("zx") : id)
                                               : datum.value(QStringLiteral("name")).toString(id);
            if (kind == QLatin1String("point")) {
                add_point(id, label);
            } else if (kind == QLatin1String("axis") || kind == QLatin1String("plane")) {
                Direction direction{id, QJsonValue(), label};
                if (type == QLatin1String("line")) {
                    direction.curve = QJsonObject{{QStringLiteral("feature"), id}};
                }
                set_tangent(direction);
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    const auto take_picks = [doc, viewer, add_point, set_tangent] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        const QJsonObject reference{{QStringLiteral("body"), last.body}, {last.kind, last.name}};
        if (last.kind == QLatin1String("vertex")) {
            add_point(reference, vertex_label(*doc, last.body, last.name));
        } else if (last.kind == QLatin1String("edge")) {
            set_tangent(Direction{reference, QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("edges"), QJsonArray{last.name}}},
                                  QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name))});
        } else if (last.kind == QLatin1String("face")) {
            set_tangent(Direction{reference, QJsonValue(), QCoreApplication::translate("cadcat", "Face %1").arg(short_name(last.name))});
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    // ---- The controls
    connect(table, &QTableWidget::itemSelectionChanged, dialog, show_row);
    connect(close_spline, &QCheckBox::toggled, dialog, draw);
    connect(constraint, &QComboBox::currentIndexChanged, dialog, [state, current, show, draw, status](int index) {
        const int row = current();
        if (row < 0 || state->rows[row].tangent.empty()) {
            return;
        }
        SplineRow &held = state->rows[row];
        if ((index == 1 && held.tangent.curve.isNull()) || (index == 0 && held.tangent.line.isNull())) {
            status->setText(QCoreApplication::translate("cadcat", "The element does not give a tangent that way"));
        } else {
            held.from_curve = index == 1;
            draw();
        }
        show(row);
    });
    connect(tension, &QDoubleSpinBox::valueChanged, dialog, [state, current, show, draw](double value) {
        const int row = current();
        if (row >= 0) {
            state->rows[row].tension = value;
            if (!state->rows[row].tangent.empty()) {
                show(row);
                draw();
            }
        }
    });
    tension->setKeyboardTracking(false);   // the curve follows a number when it is finished
    connect(remove_point, &QPushButton::clicked, dialog, [state, current, show, draw] {
        const int row = current();
        if (row >= 0) {
            state->rows.erase(state->rows.begin() + row);
            show(row);
            draw();
        }
    });
    connect(remove_tangent, &QPushButton::clicked, dialog, [state, current, show, draw] {
        const int row = current();
        if (row >= 0) {
            state->rows[row].tangent = Direction();
            state->rows[row].reverse = false;
            state->rows[row].tension = 1.0;
            show(row);
            draw();
        }
    });
    connect(reverse_tangent, &QPushButton::clicked, dialog, [state, current, show, draw] {
        const int row = current();
        if (row >= 0 && !state->rows[row].tangent.empty()) {
            state->rows[row].reverse = !state->rows[row].reverse;
            show(row);
            draw();
        }
    });
    connect(preview, &QPushButton::clicked, dialog, draw);
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, say_error, alive, edit_uid] {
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
                add_to_active_set(*doc);
            }
            hoist_construction(*doc, edit_uid);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Spline added") : QCoreApplication::translate("cadcat", "Spline edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, dialog, alive, take_back, mark] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        mark({});
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what the preview made goes
        }
    });

    // ---- What the dialog opens on
    viewer->set_chain_picking(false);
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            const QJsonArray known = query(QStringLiteral(R"({"query":"parameters"})")).array();
            const auto number = [&known](const QJsonValue &value) {
                if (value.isString()) {
                    for (const QJsonValue &p : known) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            return p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return value.toDouble(1.0);
            };
            // How a reference reads in the list.
            const auto label_of = [doc, query, feature_of](const QJsonValue &value) -> QString {
                const QJsonObject object = value.toObject();
                if (object.contains(QStringLiteral("vertex"))) {
                    return vertex_label(*doc, object.value(QStringLiteral("body")).toString(), object.value(QStringLiteral("vertex")).toString());
                }
                if (object.contains(QStringLiteral("edge"))) {
                    return QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edge")).toString()));
                }
                if (object.contains(QStringLiteral("face"))) {
                    return QCoreApplication::translate("cadcat", "Face %1").arg(short_name(object.value(QStringLiteral("face")).toString()));
                }
                if (object.contains(QStringLiteral("edges"))) {
                    return QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edges")).toArray().at(0).toString()));
                }
                const QString id = value.isString() ? value.toString() : object.value(QStringLiteral("feature")).toString();
                if (id == QLatin1String("xy") || id == QLatin1String("yz") || id == QLatin1String("xz")) {
                    return QCoreApplication::translate("cadcat", "%1 plane").arg(id == QLatin1String("xz") ? QStringLiteral("zx") : id);
                }
                if (id.isEmpty()) {
                    return QCoreApplication::translate("cadcat", "(as defined)");
                }
                try {
                    return feature_of(id).value(QStringLiteral("name")).toString(id);
                } catch (const KernelError &) {
                    return query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(id)).object().value(QStringLiteral("name")).toString(id);
                }
            };
            for (const QJsonValue &value : def.value(QStringLiteral("points")).toArray()) {
                const QJsonObject point = value.toObject();
                SplineRow row;
                row.point = point.value(QStringLiteral("point"));
                row.label = label_of(row.point);
                const QJsonObject tangent = point.value(QStringLiteral("tangent")).toObject();
                if (!tangent.isEmpty()) {
                    row.from_curve = tangent.contains(QStringLiteral("curve"));
                    const QJsonValue held = tangent.value(row.from_curve ? QStringLiteral("curve") : QStringLiteral("line"));
                    row.tangent.label = label_of(held);
                    (row.from_curve ? row.tangent.curve : row.tangent.line) = held;
                    row.reverse = tangent.value(QStringLiteral("reverse")).toBool(false);
                }
                if (point.contains(QStringLiteral("tension"))) {
                    row.kept_tension = point.value(QStringLiteral("tension"));
                    row.tension = row.shown_tension = number(row.kept_tension);
                }
                state->rows.push_back(row);
            }
            const QSignalBlocker block(close_spline);
            close_spline->setChecked(def.value(QStringLiteral("closed")).toBool(false));
            state->made = edit_uid;
            show(0);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        show(-1);
        status->setText(QCoreApplication::translate("cadcat", "Click the points the spline goes through"));
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the points are clicked in the view and the tree meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Spline Definition: click points; a line, plane or curve gives the marked point's tangent"));
}

} // namespace cadcat
