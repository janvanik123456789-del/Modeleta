// SPDX-License-Identifier: MIT
//
// The classic Rectangular Pattern Definition, for solids and surfaces: two directions, each with instances and spacing or length, a
// reference (a plane: the first direction runs along its first axis, the second along the other; or a line, an axis, an edge, an
// axis of an axis system), Reverse, and the row the original stands in. Every instance is marked at its centre of gravity; a click
// on a mark leaves that copy out (or brings it back; a place left out is a grey ring). While the numbers are set only the marks are
// drawn (cheap, as classic CAD shows a pattern); the copies themselves are drawn by Preview and OK. The kernel's feature is `rectangular_pattern` (core/model/src/features/pattern.rs).
// The classic Square Pattern, rotation angle, simplified representation and staggered pattern are left out (the user's choice); curves
// are not patterned yet. At most 5000 elements for now (half of the kernel's limit).
//
// The same window is the classic Circular Pattern Definition (the Axial Reference page): instances and total angle, instances and
// angular spacing, angular spacing and total angle, or a complete crown, about a line, an axis, an edge, a round face or the normal
// of a plane. Its crown definition (More>>) and unequal angular spacing are not made. Kernel: `circular_pattern`.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgTreeModel.hpp"
#include "NgViewer.hpp"

#include <QMenu>
#include <QShortcut>
#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class PatternFilter : public QObject {
public:
    PatternFilter(QObject *parent, std::function<bool(QEvent *)> action) : QObject(parent), action_(std::move(action)) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override { return action_(event); }

private:
    std::function<bool(QEvent *)> action_;
};

enum PatternField { PATTERN_OBJECTS = 0, PATTERN_FIRST, PATTERN_SECOND };

struct PatternObject {
    QString kind;   // "solid", "surface" or "feature" (a Pad, a Pocket or a Hole: the kernel repeats what it made)
    QString uid;    // a body's, or a feature's
    QString label;
};

struct PatternRef {
    QJsonValue value;
    QString label;
    bool empty() const { return value.isUndefined() || value.isNull(); }
};

struct PatternMark {
    std::array<double, 3> at{};
    int element = 0;
};

} // namespace

void NgShell::pattern_dialog(Doc &doc_ref, const QString &edit_uid, bool circular) {
    constexpr int kMostElements = 5000;
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    close_form();   // a form before this one takes its preview back first

    struct State {
        std::vector<PatternObject> objects;
        std::array<PatternRef, 3> ref;   // by field (index 0 unused)
        int active = PATTERN_OBJECTS;
        QSet<int> skipped;
        std::vector<PatternMark> marks;
        std::array<QJsonValue, 2> kept_spacing;   // an edited pattern's own numbers (parameters' names), kept while unchanged
        std::array<double, 2> shown_spacing{};
        std::array<QJsonValue, 2> kept_count;
        std::array<int, 2> shown_count{};
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        bool replaying = false;
        int loaded_mode = 1;   // a circular pattern's way of giving the turn, as it was opened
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
    dialog->setWindowTitle(circular ? QCoreApplication::translate("cadcat", "Circular Pattern Definition") : QCoreApplication::translate("cadcat", "Rectangular Pattern Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QListWidget[active=\"true\"] { border: 2px solid #3b78d8; }"));
    dialog->setMinimumWidth(300);
    auto *layout = new QVBoxLayout(dialog);
    dialog->setProperty("previews_in_document", true);
    auto *heading = new QLabel(dialog->windowTitle(), dialog);
    heading->setStyleSheet(QStringLiteral("font-weight: 600;"));
    layout->addWidget(heading);
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };
    auto *tabs = new QTabWidget(dialog);
    layout->addWidget(tabs);
    std::array<QComboBox *, 2> how{};
    std::array<QSpinBox *, 2> count{};
    std::array<QDoubleSpinBox *, 2> spacing{};
    std::array<QDoubleSpinBox *, 2> length{};
    std::array<QLineEdit *, 3> edits{};
    std::array<QPushButton *, 2> reverse{};
    for (int i = 0; i < 2; ++i) {
        const size_t d = static_cast<size_t>(i);
        auto *page = new QWidget(tabs);
        auto *form = new QFormLayout(page);
        how[d] = new QComboBox(page);
        if (circular) {
            how[d]->addItems({QCoreApplication::translate("cadcat", "Instance(s) & total angle"), QCoreApplication::translate("cadcat", "Instance(s) & angular spacing"),
                              QCoreApplication::translate("cadcat", "Angular spacing & total angle"), QCoreApplication::translate("cadcat", "Complete crown"),
                              QCoreApplication::translate("cadcat", "Instance(s) & unequal angular spacing")});
            // not made: the item is there, grey
            if (auto *model = qobject_cast<QStandardItemModel *>(how[d]->model())) {
                model->item(4)->setEnabled(false);
            }
            how[d]->setCurrentIndex(1);
        } else {
            how[d]->addItems({QCoreApplication::translate("cadcat", "Instance(s) & Spacing"), QCoreApplication::translate("cadcat", "Instance(s) & Length")});
        }
        form->addRow(QCoreApplication::translate("cadcat", "Parameters:"), how[d]);
        count[d] = new QSpinBox(page);
        count[d]->setRange(1, 1000);
        count[d]->setValue(i == 0 ? 2 : 1);
        count[d]->setKeyboardTracking(false);
        form->addRow(QCoreApplication::translate("cadcat", "Instance(s):"), count[d]);
        const auto distance = [page] {
            auto *box = new QDoubleSpinBox(page);
            box->setRange(-1.0e7, 1.0e7);
            box->setDecimals(3);
            box->setSuffix(QStringLiteral(" mm"));
            box->setKeyboardTracking(false);
            return box;
        };
        spacing[d] = distance();
        spacing[d]->setValue(circular ? 45.0 : 50.0);
        form->addRow(circular ? QCoreApplication::translate("cadcat", "Angular spacing:") : QCoreApplication::translate("cadcat", "Spacing:"), spacing[d]);
        length[d] = distance();
        form->addRow(circular ? QCoreApplication::translate("cadcat", "Total angle:") : QCoreApplication::translate("cadcat", "Length:"), length[d]);
        if (circular) {
            for (QDoubleSpinBox *box : {spacing[d], length[d]}) {
                box->setSuffix(QStringLiteral(" deg"));
                box->setRange(-3600.0, 3600.0);
                box->setDecimals(4);
            }
            length[d]->setValue(45.0);
        }
        edits[d + 1] = new QLineEdit(page);
        edits[d + 1]->setReadOnly(true);
        edits[d + 1]->setPlaceholderText(circular ? QCoreApplication::translate("cadcat", "Line, axis, edge, round face or plane")
                                         : i == 0 ? QCoreApplication::translate("cadcat", "Plane, line, axis or edge") : QCoreApplication::translate("cadcat", "As the first, if it is a plane"));
        form->addRow(QCoreApplication::translate("cadcat", "Reference element:"), edits[d + 1]);
        reverse[d] = button(QCoreApplication::translate("cadcat", "Reverse"));
        form->addRow(reverse[d]);
        count[d]->setObjectName(QStringLiteral("count%1").arg(i));
        spacing[d]->setObjectName(QStringLiteral("spacing%1").arg(i));
        edits[d + 1]->setObjectName(QStringLiteral("reference%1").arg(i));
        how[d]->setObjectName(QStringLiteral("how%1").arg(i));
        length[d]->setObjectName(QStringLiteral("length%1").arg(i));
        if (circular && i == 1) {
            page->hide();   // one axis only; its widgets stay as unused defaults
            continue;
        }
        tabs->addTab(page, circular ? QCoreApplication::translate("cadcat", "Axial Reference") : i == 0 ? QCoreApplication::translate("cadcat", "First Direction") : QCoreApplication::translate("cadcat", "Second Direction"));
    }
    auto *object_box = new QGroupBox(QCoreApplication::translate("cadcat", "Object to Pattern"), dialog);
    auto *object_form = new QFormLayout(object_box);
    auto *objects = new QListWidget(object_box);
    objects->setMaximumHeight(40);
    object_form->addRow(QCoreApplication::translate("cadcat", "Object:"), objects);
    layout->addWidget(object_box);
    auto *position_box = new QGroupBox(QCoreApplication::translate("cadcat", "Position of Object in Pattern"), dialog);
    auto *position_form = new QFormLayout(position_box);
    std::array<QSpinBox *, 2> row{};
    for (int i = 0; i < 2; ++i) {
        const size_t d = static_cast<size_t>(i);
        row[d] = new QSpinBox(position_box);
        row[d]->setRange(1, 1000);
        row[d]->setKeyboardTracking(false);
        row[d]->setObjectName(QStringLiteral("row%1").arg(i));
        position_form->addRow(circular ? QCoreApplication::translate("cadcat", "Row in angular direction:") : QCoreApplication::translate("cadcat", "Row in direction %1:").arg(i + 1), row[d]);
        if (circular && i == 1) {
            row[d]->hide();
            position_form->labelForField(row[d])->hide();
        }
    }
    layout->addWidget(position_box);
    auto *into_row = new QWidget(dialog);
    auto *into_form = new QFormLayout(into_row);
    into_form->setContentsMargins(0, 0, 0, 0);
    auto *into = new QComboBox(into_row);
    into_form->addRow(QCoreApplication::translate("cadcat", "Into:"), into);
    layout->addWidget(into_row);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = button(QCoreApplication::translate("cadcat", "OK"));
    ok->setDefault(true);
    ok->setObjectName(QStringLiteral("form_ok"));
    auto *cancel = button(QCoreApplication::translate("cadcat", "Cancel"));
    auto *preview = button(QCoreApplication::translate("cadcat", "Preview"));
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);
    layout->addStretch();   // in the panel on the right the form stays at the top

    // The body an object lives in (a feature's: the one it changed), for the marks and for where the pattern is shown.
    const auto body_of = [doc, state](const PatternObject &object) -> QString {
        if (object.kind != QLatin1String("feature")) {
            return object.uid;
        }
        const QString known = doc->feature_body.value(object.uid);
        return known.isEmpty() ? bodies_of_feature(*doc->document, object.uid).value(0) : known;
    };
    // What the pattern repeats, as the kernel's `objects`.
    const auto objects_json = [state]() -> QJsonObject {
        QJsonArray list;
        for (const PatternObject &object : state->objects) {
            list.append(object.uid);
        }
        const bool features = !state->objects.empty() && state->objects.front().kind == QLatin1String("feature");
        return QJsonObject{{QStringLiteral("type"), features ? QStringLiteral("features") : QStringLiteral("bodies")},
                           {features ? QStringLiteral("features") : QStringLiteral("bodies"), list}};
    };
    const auto surfaces = [state] { return !state->objects.empty() && state->objects.front().kind == QLatin1String("surface"); };
    const auto show = [state, circular, objects, edits, how, count, spacing, length, row, into_row, surfaces] {
        objects->clear();
        for (const PatternObject &object : state->objects) {
            objects->addItem(object.label);
        }
        for (int i = PATTERN_FIRST; i <= PATTERN_SECOND; ++i) {
            edits[static_cast<size_t>(i)]->setText(state->ref[static_cast<size_t>(i)].label);
        }
        if (circular) {
            // the four ways of giving a turn: what is given, and what follows from it (grey)
            const int mode = how[0]->currentIndex();
            const bool whole = mode == 3;
            const bool all_round = std::abs(std::abs(length[0]->value()) - 360.0) < 1e-6;
            count[0]->setEnabled(mode != 2);
            spacing[0]->setEnabled(mode == 1 || mode == 2);
            length[0]->setEnabled(mode == 0 || mode == 2);
            const int q = count[0]->value();
            if (whole) {
                const QSignalBlocker block(length[0]);
                const double sign = length[0]->value() < 0 ? -1.0 : 1.0;
                length[0]->setValue(sign * 360.0);
            }
            if (mode == 0 || whole) {
                const QSignalBlocker block(spacing[0]);
                spacing[0]->setValue(length[0]->value() / (whole || all_round ? q : std::max(1, q - 1)));
            } else if (mode == 1) {
                const QSignalBlocker block(length[0]);
                length[0]->setValue(spacing[0]->value() * (q - 1));
            } else if (mode == 2 && std::abs(spacing[0]->value()) > 1e-9) {
                const QSignalBlocker block(count[0]);
                const double steps = length[0]->value() / spacing[0]->value();
                count[0]->setValue(std::max(1, static_cast<int>(std::lround(all_round ? steps : steps + 1))));
            }
            const QSignalBlocker block_row(row[0]);
            row[0]->setMaximum(count[0]->value());
            into_row->setVisible(surfaces());
            return;
        }
        for (size_t d = 0; d < 2; ++d) {
            // Classic CAD shows the one that follows from the other two grey
            const bool by_length = how[d]->currentIndex() == 1;
            spacing[d]->setEnabled(!by_length);
            length[d]->setEnabled(by_length);
            const int steps = std::max(1, count[d]->value() - 1);
            QDoubleSpinBox *follows = by_length ? spacing[d] : length[d];
            const QSignalBlocker block(follows);
            follows->setValue(by_length ? length[d]->value() / steps : spacing[d]->value() * (count[d]->value() - 1));
            const QSignalBlocker block_row(row[d]);
            row[d]->setMaximum(count[d]->value());
        }
        into_row->setVisible(surfaces());
    };
    const auto set_active = [state, objects, edits, tabs](int which) {
        state->active = which;
        objects->setProperty("active", which == PATTERN_OBJECTS);
        objects->style()->unpolish(objects);
        objects->style()->polish(objects);
        for (int i = PATTERN_FIRST; i <= PATTERN_SECOND; ++i) {
            edits[static_cast<size_t>(i)]->setProperty("active", i == which);
            edits[static_cast<size_t>(i)]->style()->unpolish(edits[static_cast<size_t>(i)]);
            edits[static_cast<size_t>(i)]->style()->polish(edits[static_cast<size_t>(i)]);
        }
        if (which != PATTERN_OBJECTS) {
            tabs->setCurrentIndex(which - PATTERN_FIRST);
        }
    };
    const auto field_clicked = [](const std::function<void()> &action) {
        return [action](QEvent *event) {
            if (event->type() == QEvent::MouseButtonPress) {
                action();
            }
            return false;
        };
    };
    objects->viewport()->installEventFilter(new PatternFilter(dialog, field_clicked([set_active] { set_active(PATTERN_OBJECTS); })));
    for (int i = PATTERN_FIRST; i <= PATTERN_SECOND; ++i) {
        edits[static_cast<size_t>(i)]->installEventFilter(new PatternFilter(dialog, field_clicked([set_active, i] { set_active(i); })));
    }

    const auto fill_sets = [this, doc, into] {
        const QString had = into->currentData().toString();
        into->clear();
        const QJsonObject sets = geo_sets(*doc);
        QString last;
        for (const QJsonValue &value : sets.value(QStringLiteral("sets")).toArray()) {
            const QJsonObject set = value.toObject();
            last = set.value(QStringLiteral("id")).toString();
            into->addItem(set.value(QStringLiteral("name")).toString(), last);
        }
        if (into->count() == 0) {
            into->addItem(QCoreApplication::translate("cadcat", "Geometry Folder.1 (new)"), QString());
            return;
        }
        const QString active = sets.value(QStringLiteral("active")).toString();
        into->setCurrentIndex(std::max(0, into->findData(!active.isEmpty() ? active : !had.isEmpty() ? had : last)));
    };

    // ---- The pattern as the dialog stands, drawn at once
    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive, viewer, edit_uid] {
        if (alive()) {
            viewer->set_end_marks({});
        }
        state->marks.clear();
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
    const auto complete = [state, count] {
        return !state->objects.empty() && !state->ref[PATTERN_FIRST].empty()
               && (count[1]->value() == 1 || !state->ref[PATTERN_SECOND].empty() || state->ref[PATTERN_FIRST].value.isString()
                   || state->ref[PATTERN_FIRST].value.toObject().contains(QStringLiteral("face")));
    };
    // The pattern's command as the dialog stands.
    const auto command_of = [doc, state, circular, how, count, spacing, length, row, edit_uid, objects_json]() -> QJsonObject {
        if (circular) {
            const int mode = how[0]->currentIndex();
            const bool as_spacing = mode == 1;
            const double angle = as_spacing ? spacing[0]->value() : length[0]->value();
            const bool kept_angle = !state->kept_spacing[0].isUndefined() && !state->kept_spacing[0].isNull() && mode == state->loaded_mode
                                    && std::abs(angle - state->shown_spacing[0]) < 1e-9;
            const bool kept_count = !state->kept_count[0].isUndefined() && !state->kept_count[0].isNull() && count[0]->value() == state->shown_count[0];
            QJsonObject def{{QStringLiteral("type"), QStringLiteral("circular_pattern")},
                            {QStringLiteral("objects"), objects_json()},
                            {QStringLiteral("axis"), state->ref[PATTERN_FIRST].value},
                            {QStringLiteral("quantity"), kept_count ? state->kept_count[0] : QJsonValue(count[0]->value())},
                            {QStringLiteral("angle"), kept_angle ? state->kept_spacing[0] : QJsonValue(QStringLiteral("%1 deg").arg(angle, 0, 'g', 12))}};
            if (as_spacing) {
                def.insert(QStringLiteral("angle_is_spacing"), true);
            }
            if (row[0]->value() > 1) {
                def.insert(QStringLiteral("original_row"), row[0]->value());
            }
            QJsonArray skipped;
            QList<int> in_order = state->skipped.values();
            std::sort(in_order.begin(), in_order.end());
            for (const int element : std::as_const(in_order)) {
                if (element > 0 && element < count[0]->value()) {
                    skipped.append(element);
                }
            }
            if (!skipped.isEmpty()) {
                def.insert(QStringLiteral("skipped_copies"), skipped);
            }
            return edit_uid.isEmpty() ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                      : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        }
        const bool by_length = how[0]->currentIndex() == 1;
        const auto direction = [&](size_t d, const PatternRef &reference) {
            const double value = by_length ? length[d]->value() : spacing[d]->value();
            const bool kept_value = !state->kept_spacing[d].isUndefined() && !state->kept_spacing[d].isNull() && std::abs(value - state->shown_spacing[d]) < 1e-9;
            const bool kept_count = !state->kept_count[d].isUndefined() && !state->kept_count[d].isNull() && count[d]->value() == state->shown_count[d];
            QJsonObject made{{QStringLiteral("axis"), reference.value},
                             {QStringLiteral("quantity"), kept_count ? state->kept_count[d] : QJsonValue(count[d]->value())},
                             {QStringLiteral("distance"), kept_value ? state->kept_spacing[d] : QJsonValue(value)}};
            if (row[d]->value() > 1) {
                made.insert(QStringLiteral("original_row"), row[d]->value());
            }
            return made;
        };
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("rectangular_pattern")},
                        {QStringLiteral("objects"), objects_json()},
                        {QStringLiteral("direction1"), direction(0, state->ref[PATTERN_FIRST])},
                        {QStringLiteral("distance_type"), by_length ? QStringLiteral("extent") : QStringLiteral("spacing")}};
        if (count[1]->value() > 1) {
            def.insert(QStringLiteral("direction2"), direction(1, state->ref[PATTERN_SECOND].empty() ? state->ref[PATTERN_FIRST] : state->ref[PATTERN_SECOND]));
        }
        const int total = count[0]->value() * count[1]->value();
        QJsonArray skipped;
        QList<int> in_order = state->skipped.values();
        std::sort(in_order.begin(), in_order.end());
        for (const int element : std::as_const(in_order)) {
            if (element > 0 && element < total) {
                skipped.append(element);
            }
        }
        if (!skipped.isEmpty()) {
            def.insert(QStringLiteral("skipped_copies"), skipped);
        }
        return edit_uid.isEmpty() ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                  : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
    };
    // Where the instances go (the kernel's preview), marked at the first object's centre of gravity; a place left out is a ring.
    // "" when it worked, else what to say. The document must not hold the pattern's copies meanwhile.
    const auto mark = [doc, state, viewer, query, command_of, count, body_of]() -> QString {
        if (count[0]->value() * count[1]->value() > kMostElements) {
            return QCoreApplication::translate("cadcat", "At most %1 elements for now").arg(kMostElements);
        }
        std::array<double, 3> centre{};
        bool has_centre = false;
        if (state->objects.front().kind == QLatin1String("feature")) {
            // A feature (a Pad, a Pocket, a Hole): the marks stand at the centre of what it made, not of the whole body.
            has_centre = viewer->feature_centre(state->objects.front().uid, centre);
        }
        try {
            const QJsonArray found = has_centre ? QJsonArray() : query(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(body_of(state->objects.front())))
                                         .object().value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("center_of_mass")).toArray();
            if (found.size() == 3) {
                centre = {found.at(0).toDouble(), found.at(1).toDouble(), found.at(2).toDouble()};
                has_centre = true;
            }
        } catch (const KernelError &) {
        }
        QJsonObject report;
        try {
            report = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->preview(QJsonDocument(command_of()).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        const QString failed = report.value(QStringLiteral("error")).toString();
        if (!failed.isEmpty()) {
            return failed;
        }
        const QJsonArray elements = report.value(QStringLiteral("elements")).toArray();
        std::vector<std::array<double, 3>> places;
        std::vector<bool> left_out;
        state->marks.clear();
        for (int k = 0; has_centre && k < elements.size(); ++k) {
            const QJsonArray matrix = elements.at(k).toArray();
            PatternMark mark_here;
            mark_here.element = k;
            for (int r = 0; r < 3 && r < matrix.size(); ++r) {
                const QJsonArray line = matrix.at(r).toArray();
                mark_here.at[static_cast<size_t>(r)] = line.at(0).toDouble() * centre[0] + line.at(1).toDouble() * centre[1] + line.at(2).toDouble() * centre[2]
                                                       + line.at(3).toDouble();
            }
            state->marks.push_back(mark_here);
            places.push_back(mark_here.at);
            left_out.push_back(state->skipped.contains(k));
        }
        viewer->set_end_marks(places, left_out);
        return QString();
    };
    // "" when it worked, else what to say: the copies themselves, in the document.
    const auto apply = [this, doc, state, viewer, mark, complete, alive, take_back, command_of]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (!complete()) {
            return QCoreApplication::translate("cadcat", "Pick the object and the reference of the first direction");
        }
        if (const QString error = mark(); !error.isEmpty()) {
            return error;
        }
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command_of()).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            state->preview = true;
            state->made = answer.value(QStringLiteral("uid")).toString().isEmpty() ? state->made : answer.value(QStringLiteral("uid")).toString();
            const QString failed = answer.value(QStringLiteral("error")).toString();
            if (!failed.isEmpty()) {
                take_back();
                return failed;
            }
            state->dirty = false;
            refresh_document(*doc, false);
            viewer->set_end_marks([&state] {
                std::vector<std::array<double, 3>> places;
                for (const PatternMark &m : state->marks) {
                    places.push_back(m.at);
                }
                return places;
            }(), [&state] {
                std::vector<bool> left_out;
                for (const PatternMark &m : state->marks) {
                    left_out.push_back(state->skipped.contains(m.element));
                }
                return left_out;
            }());
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto draw = [state, mark, complete, show, status, take_back] {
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
        const QString error = mark();   // only the marks: the copies come with Preview and OK
        if (!error.isEmpty()) {
            status->setStyleSheet(QStringLiteral("color: #b00020;"));
            status->setText(error);
        }
    };
    const auto draw_copies = [state, apply, show, status] {
        state->dirty = true;
        show();
        status->setStyleSheet(QString());
        status->clear();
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

    // A click on a mark leaves that instance out, or brings it back. The original stays.
    connect(viewer, &NgViewer::end_mark_picked, dialog, [state, draw, say](int index) {
        if (index < 0 || index >= static_cast<int>(state->marks.size())) {
            return;
        }
        const int element = state->marks[static_cast<size_t>(index)].element;
        if (element == 0) {
            say(QCoreApplication::translate("cadcat", "The original stays"));
            return;
        }
        if (!state->skipped.remove(element)) {
            state->skipped.insert(element);
        }
        draw();
    });

    // ---- Objects and references
    const auto own = [state](const QString &uid) { return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made; };
    const auto take_object = [state, take_back, fill_sets, set_active, draw, say, surfaces](const QString &kind, const QString &uid, const QString &label) {
        take_back();
        const auto held = std::find_if(state->objects.begin(), state->objects.end(), [&uid](const PatternObject &o) { return o.uid == uid; });
        const bool first = state->objects.empty();
        if (held != state->objects.end()) {
            if (state->replaying) {
                return;
            }
            state->objects.erase(held);
        } else {
            if (!first && kind != state->objects.front().kind) {
                say(QCoreApplication::translate("cadcat", "Solids, surfaces or features: one kind at a time"));
                return;
            }
            state->objects.push_back(PatternObject{kind, uid, label});
        }
        state->skipped.clear();
        fill_sets();
        draw();
        if (first && !state->replaying) {
            set_active(PATTERN_FIRST);
        }
    };
    const auto take_ref = [state, set_active, draw](const QJsonValue &value, const QString &label) {
        if (state->active == PATTERN_OBJECTS) {
            return;
        }
        state->ref[static_cast<size_t>(state->active)] = PatternRef{value, label};
        draw();
    };
    const auto take_uid = [doc, viewer, state, query, feature_of, name_of, is_solid, own, take_object, take_ref, say](const QString &given) {
        const QString uid = given == QLatin1String("zx") ? QStringLiteral("xz") : given;
        if (own(uid)) {
            return;
        }
        try {
            const bool feature = uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'));
            if (state->active == PATTERN_OBJECTS) {
                if (!feature) {
                    say(QCoreApplication::translate("cadcat", "Pick a solid or a surface"));
                    return;
                }
                if (!uid.contains(QLatin1Char('.'))) {
                    // A Pad, a Pocket or a Hole is repeated as a feature; any other feature stands for its body, as before.
                    const QString type = feature_of(uid).value(QStringLiteral("def")).toObject().value(QStringLiteral("type")).toString();
                    if (type == QLatin1String("extrude") || type == QLatin1String("hole")) {
                        take_object(QStringLiteral("feature"), uid, name_of(uid));
                        return;
                    }
                }
                const QStringList bodies = uid.contains(QLatin1Char('.')) ? QStringList{uid} : bodies_of_feature(*doc->document, uid);
                if (bodies.isEmpty()) {
                    say(QCoreApplication::translate("cadcat", "Pick a solid or a surface"));
                    return;
                }
                take_object(is_solid(bodies.first()) ? QStringLiteral("solid") : QStringLiteral("surface"), bodies.first(), name_of(uid));
                return;
            }
            if (uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("xz")) {
                take_ref(uid, QCoreApplication::translate("cadcat", "%1 plane").arg(uid == QLatin1String("xz") ? QStringLiteral("zx") : uid));
                return;
            }
            if (feature && feature_of(uid).value(QStringLiteral("type")).toString() == QLatin1String("coordinate_system")) {
                const int axis = viewer->take_frame_axis(uid);
                if (axis < 0) {
                    say(QCoreApplication::translate("cadcat", "%1: click one of its axes in the view").arg(name_of(uid)));
                } else {
                    take_ref(QStringLiteral("%1:%2").arg(uid, QString(QLatin1Char("xyz"[axis]))),
                             QCoreApplication::translate("cadcat", "%1 %2 axis").arg(name_of(uid), QString(QLatin1Char("XYZ"[axis]))));
                }
                return;
            }
            QString type = QStringLiteral("line");
            QString label = name_of(uid);
            try {
                const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
                type = datum.value(QStringLiteral("type")).toString();
                label = datum.value(QStringLiteral("name")).toString(label);
            } catch (const KernelError &) {
                // a curve: a straight one is a direction
            }
            if (type == QLatin1String("plane") || type == QLatin1String("axis") || type == QLatin1String("line")) {
                take_ref(uid, label);
            } else {
                say(QCoreApplication::translate("cadcat", "Pick a plane, a line, an axis or an edge"));
            }
        } catch (const KernelError &error) {
            say(QString::fromStdString(error.what()));
        }
    };
    const auto take_pick = [doc, state, own, name_of, is_solid, take_object, take_ref, say, feature_of](const NgViewer::PickedName &pick) {
        if (own(pick.body)) {
            return;
        }
        const QString owner = name_of(pick.body);
        if (state->active == PATTERN_OBJECTS) {
            if (pick.kind == QLatin1String("face")) {
                // A face of a Pad, a Pocket or a Hole stands for that feature (the one that made it, or changed it last).
                const QString feature = NgViewer::feature_of_names(pick.all_names);
                try {
                    const QString type = feature.isEmpty() ? QString() : feature_of(feature).value(QStringLiteral("def")).toObject().value(QStringLiteral("type")).toString();
                    if (type == QLatin1String("extrude") || type == QLatin1String("hole")) {
                        take_object(QStringLiteral("feature"), feature, name_of(feature));
                        return;
                    }
                } catch (const KernelError &) {
                }
            }
            take_object(is_solid(pick.body) ? QStringLiteral("solid") : QStringLiteral("surface"), pick.body, owner);
        } else if (pick.kind == QLatin1String("face")) {
            take_ref(QJsonObject{{QStringLiteral("body"), pick.body}, {QStringLiteral("face"), pick.name}}, QStringLiteral("%1\\Face").arg(owner));
        } else if (pick.kind == QLatin1String("edge") && !pick.name.isEmpty()) {
            take_ref(doc->document->edge_reference(pick.body, pick.name, pick.ends), QStringLiteral("%1\\Edge").arg(owner));
        } else {
            say(QCoreApplication::translate("cadcat", "Pick a plane, a face, a line, an axis or an edge"));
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
    doc->feature_listener = [state, take_uid](const QString &uid) {
        if (state->active == PATTERN_OBJECTS) {
            take_uid(uid);   // a row of the tree (a Pad, a Pocket, a Hole) is an object too
        }
    };
    // The object list: Delete or a right click takes the selected objects out (picking one in the view adds it, or takes it out again).
    objects->setSelectionMode(QAbstractItemView::ExtendedSelection);
    const auto remove_selected = [state, objects, take_back, fill_sets, draw] {
        QList<int> rows;
        for (const QModelIndex &index : objects->selectionModel()->selectedRows()) {
            rows << index.row();
        }
        if (rows.isEmpty()) {
            return;
        }
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        take_back();
        for (const int row_index : std::as_const(rows)) {
            if (row_index >= 0 && static_cast<size_t>(row_index) < state->objects.size()) {
                state->objects.erase(state->objects.begin() + row_index);
            }
        }
        state->skipped.clear();
        fill_sets();
        draw();
    };
    auto *remove_key = new QShortcut(QKeySequence(Qt::Key_Delete), objects);
    remove_key->setContext(Qt::WidgetShortcut);
    connect(remove_key, &QShortcut::activated, dialog, remove_selected);
    objects->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(objects, &QWidget::customContextMenuRequested, dialog, [objects, remove_selected](const QPoint &where) {
        if (objects->itemAt(where) == nullptr) {
            return;
        }
        if (!objects->selectionModel()->isSelected(objects->indexAt(where))) {
            objects->setCurrentRow(objects->row(objects->itemAt(where)));
        }
        QMenu menu(objects);
        menu.addAction(QCoreApplication::translate("cadcat", "Remove", "list"), remove_selected);
        menu.exec(objects->viewport()->mapToGlobal(where));
    });

    // ---- Controls
    for (int i = 0; i < 2; ++i) {
        const size_t d = static_cast<size_t>(i);
        // one way of giving the distances for both directions
        connect(how[d], &QComboBox::currentIndexChanged, dialog, [circular, how, spacing, length, count, d, draw](int index) {
            if (circular) {
                draw();   // (show() makes the numbers follow)
                return;
            }
            const QSignalBlocker block(how[1 - d]);
            how[1 - d]->setCurrentIndex(index);
            for (size_t k = 0; k < 2; ++k) {
                // the number taken over: what was grey is what is given now
                const QSignalBlocker given(index == 1 ? length[k] : spacing[k]);
                if (index == 1) {
                    length[k]->setValue(spacing[k]->value() * std::max(1, count[k]->value() - 1));
                } else {
                    spacing[k]->setValue(length[k]->value() / std::max(1, count[k]->value() - 1));
                }
            }
            draw();
        });
        connect(count[d], &QSpinBox::valueChanged, dialog, [state, draw] {
            state->skipped.clear();   // the places are numbered anew
            draw();
        });
        connect(spacing[d], &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
        connect(length[d], &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
        connect(row[d], &QSpinBox::valueChanged, dialog, [state, draw] {
            state->skipped.clear();
            draw();
        });
        connect(reverse[d], &QPushButton::clicked, dialog, [circular, how, spacing, length, d, draw] {
            if (circular) {
                // both numbers turn over (the one that follows is made again from the other)
                const int mode = how[0]->currentIndex();
                const QSignalBlocker block_spacing(spacing[0]);
                const QSignalBlocker block_length(length[0]);
                if (mode == 1 || mode == 2) {
                    spacing[0]->setValue(-spacing[0]->value());
                }
                if (mode != 1) {
                    length[0]->setValue(-length[0]->value());
                }
                draw();
                return;
            }
            QDoubleSpinBox *given = how[d]->currentIndex() == 1 ? length[d] : spacing[d];
            const QSignalBlocker block(given);
            given->setValue(-given->value());
            draw();
        });
    }
    connect(preview, &QPushButton::clicked, dialog, [draw_copies] { draw_copies(); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, circular, apply, status, surfaces, into, alive, edit_uid, body_of] {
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
            const bool surface = surfaces();
            const QString chosen = into->currentData().toString();
            if (surface && chosen.isEmpty()) {
                ensure_geo_set(*doc);
            }
            const QString object_body = body_of(state->objects.front());
            into_last_step(*doc, [this, doc, state, surface, chosen, object_body] {
                QJsonObject sets = geo_sets(*doc);
                if (!surface) {
                    doc->work_body = object_body;
                    doc->feature_body.insert(state->made, object_body);   // the tree shows it there
                    if (!sets.value(QStringLiteral("active")).toString().isEmpty()) {
                        sets.insert(QStringLiteral("active"), QString());
                        write_geo_sets(*doc, sets);
                    }
                    return;
                }
                QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
                const QString target = !chosen.isEmpty() || list.isEmpty() ? chosen : list.last().toObject().value(QStringLiteral("id")).toString();
                for (int i = 0; i < list.size(); ++i) {
                    QJsonObject set = list.at(i).toObject();
                    if (set.value(QStringLiteral("id")).toString() == target) {
                        QJsonArray members = set.value(QStringLiteral("members")).toArray();
                        members.append(state->made);
                        set.insert(QStringLiteral("members"), members);
                        list[i] = set;
                    }
                }
                sets.insert(QStringLiteral("sets"), list);
                write_geo_sets(*doc, sets);
            });
        }
        if (alive()) {
            // what the program writes beside the design belongs to the command's Undo step
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(circular ? (edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Circular pattern added") : QCoreApplication::translate("cadcat", "Circular pattern edited"))
                                    : (edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Rectangular pattern added") : QCoreApplication::translate("cadcat", "Rectangular pattern edited")));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [dialog, doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        // A closed form hears no more clicks, even before it is deleted: its take-back would undo somebody else's step.
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        doc->feature_listener = nullptr;
        viewer->set_end_marks({});
        state->marks.clear();
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });

    // ---- What the dialog opens on
    viewer->set_chain_picking(false);
    set_active(PATTERN_OBJECTS);
    fill_sets();
    show();
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            for (const QJsonValue &item : def.value(QStringLiteral("objects")).toObject().value(QStringLiteral("features")).toArray()) {
                state->objects.push_back(PatternObject{QStringLiteral("feature"), item.toString(), name_of(item.toString())});
            }
            for (const QJsonValue &body : def.value(QStringLiteral("objects")).toObject().value(QStringLiteral("bodies")).toArray()) {
                state->objects.push_back(PatternObject{is_solid(body.toString()) ? QStringLiteral("solid") : QStringLiteral("surface"), body.toString(),
                                                       name_of(body.toString())});
            }
            const bool by_length = !circular && def.value(QStringLiteral("distance_type")).toString() == QLatin1String("extent");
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
            const auto label_of = [name_of](const QJsonValue &value) {
                if (value.isString()) {
                    const QString text = value.toString();
                    if (text == QLatin1String("xy") || text == QLatin1String("yz") || text == QLatin1String("xz")) {
                        return QCoreApplication::translate("cadcat", "%1 plane").arg(text == QLatin1String("xz") ? QStringLiteral("zx") : text);
                    }
                    if (text.contains(QLatin1Char(':'))) {
                        return QCoreApplication::translate("cadcat", "%1 %2 axis").arg(name_of(text.section(QLatin1Char(':'), 0, 0)), text.section(QLatin1Char(':'), 1).toUpper());
                    }
                    return text.size() == 1 ? text.toUpper() + QStringLiteral(" axis") : name_of(text);
                }
                const QJsonObject object = value.toObject();
                return object.contains(QStringLiteral("face"))   ? QStringLiteral("%1\\Face").arg(name_of(object.value(QStringLiteral("body")).toString()))
                       : object.contains(QStringLiteral("edge")) ? QStringLiteral("%1\\Edge").arg(name_of(object.value(QStringLiteral("body")).toString()))
                                                                 : QCoreApplication::translate("cadcat", "(as defined)");
            };
            if (circular) {
                const bool as_spacing = def.value(QStringLiteral("angle_is_spacing")).toBool(false);
                state->ref[PATTERN_FIRST] = PatternRef{def.value(QStringLiteral("axis")), label_of(def.value(QStringLiteral("axis")))};
                state->kept_count[0] = def.value(QStringLiteral("quantity"));
                state->kept_spacing[0] = def.value(QStringLiteral("angle"));
                const double turn = number(state->kept_spacing[0], 0.7853981633974483) * 180.0 / M_PI;   // kept in radians
                state->loaded_mode = as_spacing ? 1 : std::abs(std::abs(turn) - 360.0) < 1e-6 ? 3 : 0;
                const QSignalBlocker block_how(how[0]);
                how[0]->setCurrentIndex(state->loaded_mode);
                const QSignalBlocker block_count(count[0]);
                count[0]->setValue(static_cast<int>(std::lround(number(state->kept_count[0], 2))));
                state->shown_count[0] = count[0]->value();
                QDoubleSpinBox *given = as_spacing ? spacing[0] : length[0];
                const QSignalBlocker block_given(given);
                given->setValue(turn);
                state->shown_spacing[0] = given->value();
                const QSignalBlocker block_row(row[0]);
                row[0]->setMaximum(count[0]->value());
                row[0]->setValue(def.value(QStringLiteral("original_row")).toInt(1));
            }
            for (size_t d = 0; d < 2 && !circular; ++d) {
                const QString key = d == 0 ? QStringLiteral("direction1") : QStringLiteral("direction2");
                const QSignalBlocker block_how(how[d]);
                how[d]->setCurrentIndex(by_length ? 1 : 0);
                if (!def.contains(key)) {
                    const QSignalBlocker block_value(by_length ? length[d] : spacing[d]);
                    (by_length ? length[d] : spacing[d])->setValue(50.0);
                    continue;
                }
                const QJsonObject direction = def.value(key).toObject();
                state->ref[d + 1] = PatternRef{direction.value(QStringLiteral("axis")), label_of(direction.value(QStringLiteral("axis")))};
                state->kept_count[d] = direction.value(QStringLiteral("quantity"));
                state->kept_spacing[d] = direction.value(QStringLiteral("distance"));
                const QSignalBlocker block_count(count[d]);
                count[d]->setValue(static_cast<int>(std::lround(number(state->kept_count[d], 2))));
                state->shown_count[d] = count[d]->value();
                QDoubleSpinBox *given = by_length ? length[d] : spacing[d];
                const QSignalBlocker block_value(given);
                given->setValue(number(state->kept_spacing[d], 50));
                state->shown_spacing[d] = given->value();
                const QSignalBlocker block_row(row[d]);
                row[d]->setMaximum(count[d]->value());
                row[d]->setValue(direction.value(QStringLiteral("original_row")).toInt(1));
            }
            for (const QJsonValue &element : def.value(QStringLiteral("skipped_copies")).toArray()) {
                state->skipped.insert(element.toInt());
            }
            state->made = edit_uid;
            show();
            set_active(PATTERN_FIRST);
            draw();   // the marks, to click on
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        state->replaying = true;
        replay_preselection(*doc, held_at_start);
        if (state->objects.empty()) {
            // The classic "Current Solid": the work object's solid, else the part's only one
            QStringList solids;
            for (const QJsonValue &value : query(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
                if (value.toObject().value(QStringLiteral("kind")).toString() == QLatin1String("solid")) {
                    solids << value.toObject().value(QStringLiteral("uid")).toString();
                }
            }
            const QString current = solids.contains(doc->work_body) ? doc->work_body : solids.size() == 1 ? solids.first() : QString();
            if (!current.isEmpty()) {
                state->objects.push_back(PatternObject{QStringLiteral("solid"), current, name_of(current)});
            }
        }
        state->replaying = false;
        show();
        if (!state->objects.empty()) {
            set_active(PATTERN_FIRST);
        }
    }
    dock_form(dialog);   // not modal: the object and the references are clicked meanwhile
    hint_->setText(circular ? QCoreApplication::translate("cadcat", "Circular Pattern: pick the axis; click a mark to leave that copy out")
                            : QCoreApplication::translate("cadcat", "Rectangular Pattern: pick the reference; click a mark to leave that copy out"));
}

// Diagnostics (CADCAT_DEBUG_PATTERN=<log file>): runs the Rectangular Pattern window on the opened part. CADCAT_DEBUG_PATTERN_SPEC:
// JSON {"setup": [feature defs], "object": name, "count": [n1, n2], "spacing": [d1, d2], "first": reference, "second": reference,
// "row": [r1, r2], "click": element, "length": bool}.
void NgShell::debug_pattern() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_PATTERN"));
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
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_PATTERN_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    for (const QJsonValue &def : spec.value(QStringLiteral("setup")).toArray()) {
        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})
                                   .toJson(QJsonDocument::Compact).toStdString());
    }
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    const auto uid_of = [ask](const QString &name) {
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            if (value.toObject().value(QStringLiteral("name")).toString() == name) {
                return value.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        return name;
    };
    const auto state_of = [&](const QString &when) {
        QStringList centres;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
            const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
            const QJsonArray c = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject()
                                     .value(QStringLiteral("center_of_mass")).toArray();
            centres << QStringLiteral("%1(%2,%3,%4)").arg(uid).arg(c.at(0).toDouble(), 0, 'f', 1).arg(c.at(1).toDouble(), 0, 'f', 1).arg(c.at(2).toDouble(), 0, 'f', 1);
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(centres.join(QLatin1Char(' '))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && (shown_as(dialog->windowTitle(), QStringLiteral("Rectangular Pattern Definition"))
                                        || shown_as(dialog->windowTitle(), QStringLiteral("Circular Pattern Definition")))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto click = [](QWidget *w, const QPoint &at) {
        QMouseEvent press(QEvent::MouseButtonPress, at, w->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, at, w->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &release);
    };
    const auto shown = [&] {
        if (QDialog *dialog = window()) {
            QStringList out;
            for (QListWidget *list : dialog->findChildren<QListWidget *>()) {
                for (int i = 0; i < list->count(); ++i) {
                    out << list->item(i)->text();
                }
            }
            for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                if (!edit->placeholderText().isEmpty() && !edit->text().isEmpty()) {
                    out << edit->text();
                }
            }
            for (QDoubleSpinBox *box : dialog->findChildren<QDoubleSpinBox *>()) {
                out << QString::number(box->value());
            }
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (!label->styleSheet().isEmpty()) {
                    out << QStringLiteral("ERROR ") + label->text();
                }
            }
            say(QStringLiteral("window: %1").arg(out.join(QStringLiteral(" | "))));
        }
    };
    const auto press_button = [window](const QString &name) {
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
    state_of(QStringLiteral("start"));
    doc->viewer->fit_all();
    QCoreApplication::processEvents();
    pattern_dialog(*doc, QString(), spec.value(QStringLiteral("circular")).toBool());
    QDialog *dialog = window();
    if (dialog == nullptr) {
        say(QStringLiteral("no window"));
        return;
    }
    QListWidget *list = dialog->findChild<QListWidget *>();
    if (spec.contains(QStringLiteral("object"))) {
        click(list->viewport(), QPoint(5, 5));
        doc->construction_listener(uid_of(spec.value(QStringLiteral("object")).toString()));
    }
    const auto named = [dialog](const char *name, int d) { return dialog->findChild<QWidget *>(QStringLiteral("%1%2").arg(QLatin1String(name)).arg(d)); };
    QElapsedTimer settle;
    settle.start();
    for (int d = 0; d < 2; ++d) {
        qobject_cast<QSpinBox *>(named("count", d))->setValue(spec.value(QStringLiteral("count")).toArray().at(d).toInt(d == 0 ? 2 : 1));
        qobject_cast<QDoubleSpinBox *>(named("spacing", d))->setValue(spec.value(QStringLiteral("spacing")).toArray().at(d).toDouble(50));
        const QString reference = spec.value(d == 0 ? QStringLiteral("first") : QStringLiteral("second")).toString();
        if (!reference.isEmpty()) {
            click(named("reference", d), QPoint(5, 5));
            doc->construction_listener(uid_of(reference));
        }
    }
    if (spec.contains(QStringLiteral("mode"))) {
        qobject_cast<QComboBox *>(named("how", 0))->setCurrentIndex(spec.value(QStringLiteral("mode")).toInt());
        if (spec.contains(QStringLiteral("total"))) {
            qobject_cast<QDoubleSpinBox *>(named("length", 0))->setValue(spec.value(QStringLiteral("total")).toDouble());
        }
        if (spec.contains(QStringLiteral("count"))) {
            qobject_cast<QSpinBox *>(named("count", 0))->setValue(spec.value(QStringLiteral("count")).toArray().at(0).toInt(2));
        }
        if (spec.contains(QStringLiteral("spacing"))) {
            qobject_cast<QDoubleSpinBox *>(named("spacing", 0))->setValue(spec.value(QStringLiteral("spacing")).toArray().at(0).toDouble(45));
        }
    }
    if (spec.value(QStringLiteral("length")).toBool()) {
        qobject_cast<QComboBox *>(named("how", 0))->setCurrentIndex(1);
    }
    for (int d = 0; d < 2; ++d) {
        qobject_cast<QSpinBox *>(named("row", d))->setValue(spec.value(QStringLiteral("row")).toArray().at(d).toInt(1));
    }
    say(QStringLiteral("setting the numbers (every change redraws the marks) took %1 ms").arg(settle.elapsed()));
    shown();
    state_of(QStringLiteral("marks only"));
    if (spec.value(QStringLiteral("preview")).toBool()) {
        press_button(QStringLiteral("Preview"));
        state_of(QStringLiteral("preview"));
    }
    const int element = spec.value(QStringLiteral("click")).toInt(0);
    if (element > 0) {
        // the mark of that element, clicked in the view; the marks are where the copies' centres are
        const QJsonArray at = spec.value(QStringLiteral("at")).toArray();
        const QPoint where = doc->viewer->window_of(at.at(0).toDouble(), at.at(1).toDouble(), at.at(2).toDouble());
        click(doc->viewer, where);
        QCoreApplication::processEvents();
        state_of(QStringLiteral("after the click"));
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_PATTERN_SHOT")) {
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_PATTERN_SHOT"));
    }
    press_button(QStringLiteral("OK"));
    if (window() != nullptr) {
        shown();
        window()->reject();
    }
    state_of(QStringLiteral("made"));
    doc->document->command(R"({"cmd":"undo"})");
    state_of(QStringLiteral("undone"));
    doc->document->command(R"({"cmd":"redo"})");
    refresh_document(*doc, false);
    const QString last = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
    const auto def = [&] { return compact(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(last)).object().value(QStringLiteral("def"))); };
    say(QStringLiteral("def: %1").arg(def()));
    pattern_dialog(*doc, last, spec.value(QStringLiteral("circular")).toBool());
    shown();
    press_button(QStringLiteral("OK"));
    say(QStringLiteral("def after edit: %1").arg(def()));
    state_of(QStringLiteral("edited"));
    refresh_document(*doc, false);
    rebuild_tree(*doc);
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
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
