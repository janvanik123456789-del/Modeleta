// SPDX-License-Identifier: MIT
//
// The classic Polyline Definition (Wireframe): the points in a list, a radius at the corners. The points are picked in the view or the
// tree while the dialog stays open - construction points, ends of lines and curves, vertices - and the polyline is drawn again after
// every change. Replace, Add After and Add Before work on the marked row, Add puts the next point at the end. Each corner has its own
// radius (mark it in the list); "Same radius for all corners" is CADCAT's own: one number for every corner, which the corners keep as
// their own when it is turned off. The kernel's feature is `polyline` (core/model/src/features/polyline.rs).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPanel.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

// A radius as the dialog holds it: the number, and what an edited polyline held (a parameter), kept while the number stays.
struct PolylineRadius {
    double value = 0.0;
    QJsonValue kept;
    double shown = 0.0;
    QJsonValue written() const {
        return !kept.isUndefined() && !kept.isNull() && std::abs(value - shown) < 1e-9 ? kept : QJsonValue(value);
    }
};

struct PolylineRow {
    QJsonValue point;
    QString label;
    PolylineRadius radius;
};

enum class PolylineMode { add, add_after, add_before, replace };

} // namespace

void NgShell::polyline_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    NgViewer *viewer = doc->viewer;

    struct State {
        std::vector<PolylineRow> rows;
        PolylineRadius common;
        PolylineMode mode = PolylineMode::add;
        QString made;       // the uid of the polyline the preview made (or the one edited)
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

    // ---- The dialog, as classic CAD lays it out
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("polyline_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Polyline Definition"));
    auto *layout = new QVBoxLayout(dialog);
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };

    auto *list_row = new QHBoxLayout;
    auto *table = new QTableWidget(0, 3, dialog);
    table->setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "No."), QCoreApplication::translate("cadcat", "Point"), QCoreApplication::translate("cadcat", "Radius")});
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);   // the radius takes what is left
    table->setMinimumSize(150, 200);
    list_row->addWidget(table, 1);
    auto *side = new QVBoxLayout;
    auto *replace = button(QCoreApplication::translate("cadcat", "Replace"));
    auto *remove = button(QCoreApplication::translate("cadcat", "Remove", "list"));
    auto *add = button(QCoreApplication::translate("cadcat", "Add", "list"));
    auto *add_after = button(QCoreApplication::translate("cadcat", "Add After"));
    auto *add_before = button(QCoreApplication::translate("cadcat", "Add Before"));
    for (QPushButton *mode : {replace, add, add_after, add_before}) {
        mode->setCheckable(true);
    }
    for (QPushButton *one : {replace, remove, add, add_after, add_before}) {
        side->addWidget(one);
    }
    side->addStretch();
    list_row->addLayout(side);
    layout->addLayout(list_row, 1);

    auto *form = new QFormLayout;
    auto *radius = new QDoubleSpinBox(dialog);
    radius->setRange(0.0, 1.0e7);
    radius->setDecimals(3);
    radius->setSuffix(QStringLiteral(" mm"));
    radius->setKeyboardTracking(false);   // the curve follows a number when it is finished
    form->addRow(QCoreApplication::translate("cadcat", "Radius:"), radius);
    layout->addLayout(form);
    auto *same = new QCheckBox(QCoreApplication::translate("cadcat", "Same radius for all corners"), dialog);
    layout->addWidget(same);
    auto *close_polyline = new QCheckBox(QCoreApplication::translate("cadcat", "Close polyline"), dialog);
    layout->addWidget(close_polyline);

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
        const int row = table->selectionModel()->hasSelection() ? table->currentRow() : -1;
        return row >= 0 && row < static_cast<int>(state->rows.size()) ? row : -1;
    };
    // Whether a row is a corner: the ends of an open polyline are none.
    const auto corner = [state, close_polyline](int row) {
        return row >= 0 && (close_polyline->isChecked() || (row > 0 && row + 1 < static_cast<int>(state->rows.size())));
    };
    // The point of the marked row shows in the view (point_marker).
    const auto mark = point_marker(dialog, viewer);
    const auto mark_point = [doc, state, mark](int row) {
        std::vector<std::array<double, 3>> places;
        if (row >= 0) {
            if (const auto at = point_of_reference(*doc->document, state->rows[row].point)) {
                places.push_back(*at);
            }
        }
        mark(std::move(places));
    };
    const auto show_controls = [mark_point, state, current, corner, same, radius, replace, remove, add, add_after, add_before] {
        const int row = current();
        if (row < 0) {
            state->mode = PolylineMode::add;
        }
        mark_point(row);
        replace->setEnabled(row >= 0);
        remove->setEnabled(row >= 0);
        add_after->setEnabled(row >= 0);
        add_before->setEnabled(row >= 0);
        replace->setChecked(state->mode == PolylineMode::replace);
        add->setChecked(state->mode == PolylineMode::add);
        add_after->setChecked(state->mode == PolylineMode::add_after);
        add_before->setChecked(state->mode == PolylineMode::add_before);
        const QSignalBlocker block(radius);
        radius->setEnabled(same->isChecked() || corner(row));
        radius->setValue(same->isChecked() ? state->common.value : corner(row) ? state->rows[row].radius.value : 0.0);
    };
    const auto show = [state, table, corner, same, show_controls](int mark) {
        const QSignalBlocker block(table);
        table->setRowCount(static_cast<int>(state->rows.size()));
        for (int r = 0; r < static_cast<int>(state->rows.size()); ++r) {
            const double value = same->isChecked() ? state->common.value : state->rows[r].radius.value;
            const QStringList texts{QString::number(r + 1), state->rows[r].label,
                                    corner(r) && value > 0.0 ? QStringLiteral("%1mm").arg(value, 0, 'g', 10) : QString()};
            for (int c = 0; c < texts.size(); ++c) {
                table->setItem(r, c, new QTableWidgetItem(texts[c]));
            }
        }
        table->clearSelection();
        mark = std::min(mark, static_cast<int>(state->rows.size()) - 1);
        if (mark >= 0) {
            table->selectRow(mark);
        }
        show_controls();
    };

    // ---- The polyline as the dialog stands, drawn at once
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
    const auto enough = [state, close_polyline] { return state->rows.size() >= (close_polyline->isChecked() ? 3u : 2u); };
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, same, close_polyline, enough, corner, alive, take_back, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (!enough()) {
            return close_polyline->isChecked() ? QCoreApplication::translate("cadcat", "A closed polyline needs at least three points") : QCoreApplication::translate("cadcat", "Pick at least two points");
        }
        QJsonArray points;
        for (int r = 0; r < static_cast<int>(state->rows.size()); ++r) {
            const PolylineRow &row = state->rows[r];
            QJsonObject point{{QStringLiteral("point"), row.point}};
            if (!same->isChecked() && corner(r) && row.radius.value > 0.0) {
                point.insert(QStringLiteral("radius"), row.radius.written());
            }
            points.append(point);
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("polyline")}, {QStringLiteral("points"), points}};
        if (same->isChecked()) {
            def.insert(QStringLiteral("radius"), state->common.written());
        }
        if (close_polyline->isChecked()) {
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
    const auto draw = [state, apply, enough, say_error, status] {
        state->dirty = true;
        const QString error = apply();
        status->setStyleSheet(QString());
        status->clear();
        if (error.isEmpty()) {
            return;
        }
        if (enough()) {
            say_error(error);
        } else {
            status->setText(error);   // not wrong yet: only not enough
        }
    };

    // ---- Points
    const auto add_point = [state, current, show, draw, status](const QJsonValue &point, const QString &label) {
        const int row = current();
        const int count = static_cast<int>(state->rows.size());
        if (state->mode == PolylineMode::replace && row >= 0) {
            state->rows[row].point = point;
            state->rows[row].label = label;
            state->mode = PolylineMode::add;
            show(row);
        } else {
            int at = count;
            if (row >= 0 && state->mode == PolylineMode::add_after) {
                at = row + 1;
            } else if (row >= 0 && state->mode == PolylineMode::add_before) {
                at = row;
            }
            if ((at > 0 && state->rows[at - 1].point == point) || (at < count && state->rows[at].point == point)) {
                status->setStyleSheet(QString());
                status->setText(QCoreApplication::translate("cadcat", "%1 stands next in the list already").arg(label));
                return;
            }
            PolylineRow made;
            made.point = point;
            made.label = label;
            state->rows.insert(state->rows.begin() + at, made);
            state->mode = PolylineMode::add;
            show(-1);
        }
        draw();
    };
    // Whether a wireframe element belongs to the polyline being made: a click on its own preview picks nothing.
    const auto own = [state](const QString &uid) { return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0) == state->made; };
    const auto take_datum = [query, add_point, own, status](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            if (datum.value(QStringLiteral("type")).toString() == QLatin1String("point")) {
                add_point(uid, datum.value(QStringLiteral("name")).toString(uid));
                return;
            }
        } catch (const KernelError &) {
            // an element without a datum (a curve): no point either
        }
        status->setStyleSheet(QString());
        status->setText(QCoreApplication::translate("cadcat", "A polyline goes through points: click a point or an end"));
    };
    const auto take_picks = [doc, viewer, add_point] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || names.back().kind != QLatin1String("vertex")) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        add_point(QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, vertex_label(*doc, last.body, last.name));
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    // ---- The controls
    connect(table, &QTableWidget::itemSelectionChanged, dialog, [state, show_controls] {
        state->mode = PolylineMode::add;
        show_controls();
    });
    const auto choose = [state, show_controls](PolylineMode mode) {
        state->mode = mode;
        show_controls();
    };
    connect(replace, &QPushButton::clicked, dialog, [choose] { choose(PolylineMode::replace); });
    connect(add, &QPushButton::clicked, dialog, [choose] { choose(PolylineMode::add); });
    connect(add_after, &QPushButton::clicked, dialog, [choose] { choose(PolylineMode::add_after); });
    connect(add_before, &QPushButton::clicked, dialog, [choose] { choose(PolylineMode::add_before); });
    connect(remove, &QPushButton::clicked, dialog, [state, current, show, draw] {
        const int row = current();
        if (row >= 0) {
            state->rows.erase(state->rows.begin() + row);
            show(row);
            draw();
        }
    });
    connect(radius, &QDoubleSpinBox::valueChanged, dialog, [state, current, corner, same, show, draw](double value) {
        const int row = current();
        if (same->isChecked()) {
            state->common.value = value;
        } else if (corner(row)) {
            state->rows[row].radius.value = value;
        } else {
            return;
        }
        show(row);
        draw();
    });
    connect(same, &QCheckBox::toggled, dialog, [state, current, show, draw](bool on) {
        const int row = current();
        if (on && !(state->common.value > 0.0)) {
            // Starts from the marked corner's radius, else the first one given.
            double from = row >= 0 ? state->rows[row].radius.value : 0.0;
            for (const PolylineRow &held : state->rows) {
                if (!(from > 0.0)) {
                    from = held.radius.value;
                }
            }
            state->common.value = from > 0.0 ? from : 5.0;
        }
        // Turned off with no corner given a radius of its own yet: every corner starts from the common one.
        const bool none_own = std::none_of(state->rows.begin(), state->rows.end(), [](const PolylineRow &held) { return held.radius.value > 0.0; });
        if (!on && none_own) {
            for (PolylineRow &held : state->rows) {
                held.radius = state->common;
            }
        }
        show(row);
        draw();
    });
    connect(close_polyline,&QCheckBox::toggled, dialog, [current, show, draw] {
        show(current());
        draw();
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Polyline added") : QCoreApplication::translate("cadcat", "Polyline edited"));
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
            const auto held_radius = [&known](const QJsonValue &value) {
                PolylineRadius held;
                if (value.isUndefined()) {
                    return held;
                }
                held.kept = value;
                held.value = value.toDouble(0.0);
                if (value.isString()) {
                    for (const QJsonValue &p : known) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            held.value = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                held.shown = held.value;
                return held;
            };
            for (const QJsonValue &value : def.value(QStringLiteral("points")).toArray()) {
                const QJsonObject point = value.toObject();
                PolylineRow row;
                row.point = point.value(QStringLiteral("point"));
                const QJsonObject reference = row.point.toObject();
                if (reference.contains(QStringLiteral("vertex"))) {
                    row.label = vertex_label(*doc, reference.value(QStringLiteral("body")).toString(), reference.value(QStringLiteral("vertex")).toString());
                } else if (row.point.isString()) {
                    row.label = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(row.point.toString()))
                                    .object()
                                    .value(QStringLiteral("name"))
                                    .toString(row.point.toString());
                } else {
                    row.label = QCoreApplication::translate("cadcat", "(as defined)");
                }
                row.radius = held_radius(point.value(QStringLiteral("radius")));
                state->rows.push_back(row);
            }
            const QSignalBlocker one(close_polyline), two(same);
            close_polyline->setChecked(def.value(QStringLiteral("closed")).toBool(false));
            same->setChecked(def.contains(QStringLiteral("radius")));
            state->common = held_radius(def.value(QStringLiteral("radius")));
            state->made = edit_uid;
            show(-1);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        show(-1);
        status->setText(QCoreApplication::translate("cadcat", "Click the points the polyline goes through"));
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the points are clicked in the view and the tree meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Polyline Definition: click points; mark a corner in the list to give it a radius"));
}

} // namespace cadcat
