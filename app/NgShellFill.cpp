// SPDX-License-Identifier: MIT
//
// The classic Fill Surface Definition: a surface in a closed contour of edges (of surfaces and solids) and curves. A click on an edge or a
// curve puts it into the list (after, before or instead of the marked row), a click on one already there takes it out. A click on a
// surface (in the view or the tree) makes it the support of the marked rows: the fill is then tangent to it. Points of the tree, and
// with "Passing element(s)" pressed vertices of the view, are passed through. The kernel's feature is `fill`
// (core/model/src/features/fill.rs). Inner boundaries, "Planar Boundary Only", "Deviation", the canonical portion detection and
// curvature continuity are not made.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

struct FillRow {
    QString sketch;   // a sketch as a whole, else empty
    QString body;        // an edge of this body, or
    QString edge;        // (empty for an edge without a name)
    std::array<double, 3> near{};
    QString feature;     // a curve
    QString label;
    bool tangent = false;
    QString face;        // the support face, when one was clicked
    QString support;     // how the support is called
};

struct FillPoint {
    QJsonValue reference;
    QString label;
};

double apart(const std::array<double, 3> &a, const std::array<double, 3> &b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

} // namespace

void NgShell::fill_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }

    struct State {
        std::vector<FillRow> rows;
        std::vector<FillPoint> points;
        int depth = -1;      // the undo depth before the preview
        QString made;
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
    const auto owner_of = [name_of](const QString &body) { return name_of(body.section(QLatin1Char('.'), 0, 0)); };
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("fill_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Fill Surface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QListWidget, QTableWidget, QHeaderView, QCheckBox, QComboBox, QPushButton, QTabBar { font-size: 8pt; }"
                                         "QComboBox { min-height: 17px; max-height: 17px; }"
                                         "QPushButton { padding: 2px 6px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);

    auto *tabs = new QTabWidget(dialog);
    auto *outer = new QWidget(tabs);
    auto *inside = new QVBoxLayout(outer);
    inside->setContentsMargins(4, 4, 4, 4);
    inside->setSpacing(3);
    auto *table = new QTableWidget(0, 3, outer);
    table->setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "No."), QCoreApplication::translate("cadcat", "Curves"), QCoreApplication::translate("cadcat", "Supports")});
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(17);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->setMinimumHeight(80);
    table->setMaximumHeight(130);
    inside->addWidget(table);
    auto *grid = new QGridLayout;
    grid->setSpacing(3);
    const auto button = [outer](const QString &text) {
        auto *made = new QPushButton(text, outer);
        made->setAutoDefault(false);
        return made;
    };
    auto *add_after = button(QCoreApplication::translate("cadcat", "Add After"));
    auto *replace = button(QCoreApplication::translate("cadcat", "Replace"));
    auto *remove = button(QCoreApplication::translate("cadcat", "Remove", "list"));
    auto *add_before = button(QCoreApplication::translate("cadcat", "Add Before"));
    auto *replace_support = button(QCoreApplication::translate("cadcat", "Replace Support"));
    auto *remove_support = button(QCoreApplication::translate("cadcat", "Remove Support"));
    for (QPushButton *mode : {add_after, replace, add_before}) {
        mode->setCheckable(true);
        mode->setAutoExclusive(true);
    }
    add_after->setChecked(true);
    grid->addWidget(add_after, 0, 0);
    grid->addWidget(replace, 0, 1);
    grid->addWidget(remove, 0, 2);
    grid->addWidget(add_before, 1, 0);
    grid->addWidget(replace_support, 1, 1);
    grid->addWidget(remove_support, 1, 2);
    inside->addLayout(grid);
    tabs->addTab(outer, QCoreApplication::translate("cadcat", "Outer Boundaries"));
    tabs->addTab(new QWidget(tabs), QCoreApplication::translate("cadcat", "Inner Boundaries"));
    tabs->setTabEnabled(1, false);
    tabs->setTabVisible(1, false);   // inner boundaries are not made
    layout->addWidget(tabs);

    auto *continuity_row = new QHBoxLayout;
    continuity_row->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Continuity:"), dialog));
    auto *continuity = new QComboBox(dialog);
    continuity->addItems({QCoreApplication::translate("cadcat", "Point"), QCoreApplication::translate("cadcat", "Tangent")});
    continuity->setEnabled(false);
    continuity_row->addWidget(continuity, 1);
    layout->addLayout(continuity_row);

    // pressed: points (vertices) clicked in the view are taken; else a click near the end of an edge would add one unnoticed
    auto *take_points = new QPushButton(QCoreApplication::translate("cadcat", "Passing element(s)"), dialog);
    take_points->setCheckable(true);
    take_points->setAutoDefault(false);
    layout->addWidget(take_points);
    auto *passing = new QListWidget(dialog);
    passing->setMaximumHeight(36);
    passing->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(passing);
    const auto greyed = [dialog, layout](const QString &text, bool checked) {
        auto *made = new QCheckBox(text, dialog);
        made->setChecked(checked);
        made->setEnabled(false);
        made->setProperty(kUnmadeProperty, true);
        layout->addWidget(made);
    };
    greyed(QCoreApplication::translate("cadcat", "Planar Boundary Only"), false);
    greyed(QCoreApplication::translate("cadcat", "Deviation 0.001 mm"), false);
    greyed(QCoreApplication::translate("cadcat", "Canonical portion detection"), false);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    cancel->setAutoDefault(false);
    preview->setAutoDefault(false);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto marked = [table] {
        std::vector<int> rows;
        for (const QModelIndex &index : table->selectionModel()->selectedRows()) {
            rows.push_back(index.row());
        }
        std::sort(rows.begin(), rows.end());
        return rows;
    };
    const auto show_continuity = [state, marked, continuity] {
        const std::vector<int> rows = marked();
        continuity->setCurrentIndex(!rows.empty() && rows.front() < static_cast<int>(state->rows.size()) && state->rows[rows.front()].tangent ? 1 : 0);
    };
    // The table anew, with these rows marked.
    const auto show = [state, table, passing, show_continuity](const std::vector<int> &select) {
        {
            const QSignalBlocker quiet(table);
            table->clearSelection();
            table->setRowCount(static_cast<int>(state->rows.size()));
            for (int i = 0; i < static_cast<int>(state->rows.size()); ++i) {
                const FillRow &row = state->rows[i];
                const QStringList cells{QString::number(i + 1), row.label, row.support};
                for (int c = 0; c < 3; ++c) {
                    table->setItem(i, c, new QTableWidgetItem(cells.at(c)));
                    table->item(i, c)->setSelected(std::find(select.begin(), select.end(), i) != select.end());
                }
            }
            if (!select.empty() && select.front() < table->rowCount()) {
                table->selectionModel()->setCurrentIndex(table->model()->index(select.front(), 0), QItemSelectionModel::NoUpdate);
            }
        }
        table->viewport()->update();
        passing->clear();
        for (const FillPoint &point : state->points) {
            passing->addItem(point.label);
        }
        show_continuity();
    };

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive, depth_now] {
        if (state->depth < 0 || !alive()) {
            return;
        }
        try {
            for (int guard = 0; guard < 8 && depth_now() > state->depth; ++guard) {
                doc->document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &) {
        }
        state->depth = -1;
        state->made.clear();
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    const auto definition = [state] {
        QJsonArray boundary;
        for (const FillRow &row : state->rows) {
            QJsonObject side;
            if (!row.sketch.isEmpty()) {
                side.insert(QStringLiteral("sketch"), row.sketch);
            } else if (!row.feature.isEmpty()) {
                side.insert(QStringLiteral("feature"), row.feature);
            } else {
                side.insert(QStringLiteral("body"), row.body);
                if (!row.edge.isEmpty()) {
                    side.insert(QStringLiteral("edge"), row.edge);
                }
                side.insert(QStringLiteral("near"), QJsonArray{row.near[0], row.near[1], row.near[2]});
                if (row.tangent) {
                    side.insert(QStringLiteral("tangent"), true);
                    if (!row.face.isEmpty()) {
                        side.insert(QStringLiteral("face"), row.face);
                    }
                }
            }
            boundary.append(side);
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("fill")}, {QStringLiteral("boundary"), boundary}};
        if (!state->points.empty()) {
            QJsonArray points;
            for (const FillPoint &point : state->points) {
                points.append(point.reference);
            }
            def.insert(QStringLiteral("points"), points);
        }
        return def;
    };
    const auto send = [doc](const QJsonObject &command, QString &uid) -> QString {
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            uid = answer.value(QStringLiteral("uid")).toString();
            return answer.value(QStringLiteral("error")).toString();
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
    };
    // Makes the fill: "" when it worked, else what to say. A preview is taken back first.
    const auto make = [this, doc, state, alive, take_back, depth_now, definition, send, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->rows.empty()) {
            return QCoreApplication::translate("cadcat", "Click a sketch, or the edges and curves around the opening");
        }
        const int depth = depth_now();
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), definition()}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), definition()}};
        QString uid;
        const QString error = send(command, uid);
        if (!error.isEmpty()) {
            for (int guard = 0; guard < 4 && depth_now() > depth; ++guard) {
                QString unused;
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}}, unused);
            }
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            return error;
        }
        state->made = edit_uid.isEmpty() ? uid : edit_uid;
        if (!final) {
            state->depth = depth;
        } else if (edit_uid.isEmpty()) {
            add_to_active_set(*doc);
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Fill")}})
                                               .toJson(QJsonDocument::Compact).toStdString());
                }
            } catch (const KernelError &) {
            }
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        return QString();
    };
    const auto say = [status](const QString &text, bool wrong) {
        status->setStyleSheet(wrong ? QStringLiteral("color: #b00020;") : QString());
        status->setText(text);
    };
    const auto draw = [state, make, say] {
        const QString error = make(false);
        if (state->rows.empty()) {
            say(QCoreApplication::translate("cadcat", "Click a sketch, or the edges and curves around the opening"), false);
        } else if (error.isEmpty()) {
            say(QCoreApplication::translate("cadcat", "Closed contour"), false);
        } else if (error.contains(QLatin1String("do not close up"))) {
            say(QCoreApplication::translate("cadcat", "Open contour: click the next edge"), false);
        } else {
            say(error, true);
        }
    };

    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made;
    };
    // An edge or a curve clicked: out of the list when it is there, else into it.
    const auto toggle = [state, marked, show, draw, add_after, add_before, replace](const FillRow &row) {
        const auto held = std::find_if(state->rows.begin(), state->rows.end(), [&row](const FillRow &other) {
            return row.feature.isEmpty() ? other.sketch == row.sketch && other.feature.isEmpty() && other.body == row.body && (row.edge.isEmpty() ? apart(other.near, row.near) < 1e-4 : other.edge == row.edge)
                                         : other.feature == row.feature;
        });
        std::vector<int> select;
        if (held != state->rows.end()) {
            state->rows.erase(held);
        } else {
            const std::vector<int> rows = marked();
            int at = static_cast<int>(state->rows.size());
            if (replace->isChecked() && !rows.empty()) {
                at = rows.front();
                state->rows[at] = row;
                add_after->setChecked(true);
            } else {
                if (!rows.empty()) {
                    at = add_before->isChecked() ? rows.front() : rows.back() + 1;
                }
                state->rows.insert(state->rows.begin() + at, row);
            }
            select = {at};
        }
        show(select);
        draw();
    };
    // A surface clicked: the support of the marked rows that lie on it.
    const auto support = [state, marked, show, draw, say, owner_of](const QString &body, const QString &face) {
        const std::vector<int> rows = marked();
        if (rows.empty()) {
            say(QCoreApplication::translate("cadcat", "Mark the edges in the list first, then click their surface"), true);
            return;
        }
        int taken = 0;
        for (const int i : rows) {
            FillRow &row = state->rows[i];
            if (row.feature.isEmpty() && row.body == body) {
                row.tangent = true;
                row.face = face;
                row.support = owner_of(body);
                ++taken;
            }
        }
        if (taken == 0) {
            say(QCoreApplication::translate("cadcat", "The support must be the surface the marked edge lies on"), true);
            return;
        }
        show(rows);
        draw();
    };
    const auto add_point = [state, marked, show, draw](const QJsonValue &reference, const QString &label) {
        const auto held = std::find_if(state->points.begin(), state->points.end(), [&reference](const FillPoint &point) { return point.reference == reference; });
        if (held != state->points.end()) {
            state->points.erase(held);
        } else {
            state->points.push_back(FillPoint{reference, label});
        }
        show(marked());
        draw();
    };
    // A curve or a point clicked, in the tree or the view.
    const auto take_uid = [query, feature_of, own, toggle, add_point](const QString &uid) {
        if (own(uid) || !uid.startsWith(QLatin1Char('F')) || uid.contains(QLatin1Char(':'))) {
            return;
        }
        try {
            const QJsonObject feature = feature_of(uid);
            const QString type = feature.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("line") || is_feature_curve(type)) {
                FillRow row;
                row.feature = uid;
                row.label = feature.value(QStringLiteral("name")).toString(uid);
                toggle(row);
            } else if (type == QLatin1String("construction_point")) {
                add_point(uid, feature.value(QStringLiteral("name")).toString(uid));
            }
        } catch (const KernelError &) {
        }
    };
    const auto take_picks = [doc, viewer, state, own, toggle, support, add_point, owner_of, draw, show, take_points] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names(true);
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        const bool edge = last.kind == QLatin1String("edge") || last.kind == QLatin1String("free_edge");
        if (own(last.body)) {
            // the preview lies on its boundary: a click there takes that boundary out
            for (auto row = state->rows.begin(); edge && row != state->rows.end(); ++row) {
                if (row->feature.isEmpty() && apart(row->near, last.middle) < 0.05) {
                    state->rows.erase(row);
                    show({});
                    draw();
                    break;
                }
            }
            return;
        }
        if (edge) {
            FillRow row;
            row.body = last.body;
            row.edge = last.kind == QLatin1String("edge") ? last.name : QString();
            row.near = last.middle;
            row.label = owner_of(last.body) + QStringLiteral("\\Edge");
            toggle(row);
        } else if (last.kind == QLatin1String("face")) {
            support(last.body, last.name);
        } else if (last.kind == QLatin1String("vertex") && take_points->isChecked()) {
            add_point(QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("vertex"), last.name}}, vertex_label(*doc, last.body, last.name));
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, own, support](const QModelIndex &) {
        // a surface of the tree is a support; the window's own handler, connected before, has noted what the row is
        if (doc->sel_kind != QLatin1String("feature") || doc->sel_uid.isEmpty() || own(doc->sel_uid)) {
            return;
        }
        const QString uid = doc->sel_uid;
        QTimer::singleShot(0, dialog, [doc, uid, support] {
            const QStringList bodies = bodies_of_feature(*doc->document, uid);
            if (!bodies.isEmpty()) {
                support(bodies.first(), QString());
            }
        });
    });
    doc->plane_listener = take_uid;
    doc->construction_listener = take_uid;
    // A sketch, clicked in the tree or by one of its curves: all of it is the boundary.
    doc->sketch_listener = [toggle, name_of](const QString &uid) {
        FillRow row;
        row.sketch = uid;
        row.label = name_of(uid);
        toggle(row);
    };

    connect(table, &QTableWidget::itemSelectionChanged, dialog, show_continuity);
    const auto drop_rows = [state, marked, show, draw] {
        const std::vector<int> rows = marked();
        for (auto i = rows.rbegin(); i != rows.rend(); ++i) {
            state->rows.erase(state->rows.begin() + *i);
        }
        show({});
        draw();
    };
    const auto drop_support = [state, marked, show, draw] {
        const std::vector<int> rows = marked();
        for (const int i : rows) {
            state->rows[i].tangent = false;
            state->rows[i].face.clear();
            state->rows[i].support.clear();
        }
        show(rows);
        draw();
    };
    connect(remove, &QPushButton::clicked, dialog, drop_rows);
    connect(remove_support, &QPushButton::clicked, dialog, drop_support);
    connect(replace_support, &QPushButton::clicked, dialog, [say] { say(QCoreApplication::translate("cadcat", "Click the surface the marked edge lies on"), false); });
    connect(table, &QTableWidget::customContextMenuRequested, dialog, [table, marked, drop_rows, drop_support](const QPoint &at) {
        if (marked().empty() && table->indexAt(at).isValid()) {
            table->selectRow(table->indexAt(at).row());
        }
        if (marked().empty()) {
            return;
        }
        QMenu menu(table);
        const QAction *gone = menu.addAction(QCoreApplication::translate("cadcat", "Remove", "list"));
        const QAction *bare = menu.addAction(QCoreApplication::translate("cadcat", "Remove Support"));
        const QAction *chosen = menu.exec(table->viewport()->mapToGlobal(at));
        if (chosen == gone) {
            drop_rows();
        } else if (chosen == bare) {
            drop_support();
        }
    });
    connect(passing, &QListWidget::customContextMenuRequested, dialog, [passing, state, marked, show, draw](const QPoint &at) {
        QListWidgetItem *item = passing->itemAt(at);
        if (item == nullptr) {
            return;
        }
        const int row = passing->row(item);
        QMenu menu(passing);
        menu.addAction(QCoreApplication::translate("cadcat", "Remove", "list"));
        if (menu.exec(passing->viewport()->mapToGlobal(at)) != nullptr) {
            state->points.erase(state->points.begin() + row);
            show(marked());
            draw();
        }
    });
    connect(preview, &QPushButton::clicked, dialog, draw);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, state, make, say, edit_uid] {
        const QString error = make(true);
        if (!error.isEmpty()) {
            say(error, true);
            return;
        }
        state->committed = true;
        update_part_bar();
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Fill added") : QCoreApplication::translate("cadcat", "Fill edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [doc, viewer, dialog, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        // a closed form hears no more picks (it is deleted only later)
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        doc->sketch_listener = nullptr;
        viewer->set_sketch_picking(false);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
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
            state->made = edit_uid;
            for (const QJsonValue &value : def.value(QStringLiteral("boundary")).toArray()) {
                const QJsonObject side = value.toObject();
                FillRow row;
                row.sketch = side.value(QStringLiteral("sketch")).toString();
                row.feature = side.value(QStringLiteral("feature")).toString();
                row.body = side.value(QStringLiteral("body")).toString();
                row.edge = side.value(QStringLiteral("edge")).toString();
                const QJsonArray near = side.value(QStringLiteral("near")).toArray();
                for (int k = 0; k < 3 && k < near.size(); ++k) {
                    row.near[k] = near.at(k).toDouble();
                }
                row.tangent = side.value(QStringLiteral("tangent")).toBool(false);
                row.face = side.value(QStringLiteral("face")).toString();
                row.label = !row.sketch.isEmpty() ? name_of(row.sketch) : row.feature.isEmpty() ? owner_of(row.body) + QStringLiteral("\\Edge") : name_of(row.feature);
                if (row.tangent) {
                    row.support = owner_of(row.body);
                }
                state->rows.push_back(row);
            }
            for (const QJsonValue &value : def.value(QStringLiteral("points")).toArray()) {
                state->points.push_back(FillPoint{value, value.isString() ? name_of(value.toString())
                                                               : vertex_label(*doc, value.toObject().value(QStringLiteral("body")).toString(), value.toObject().value(QStringLiteral("vertex")).toString())});
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show({});
    say(QCoreApplication::translate("cadcat", "Click a sketch, or the edges and curves around the opening"), false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Fill: click edges or curves; for tangency mark rows and click their surface"));
}

} // namespace cadcat
