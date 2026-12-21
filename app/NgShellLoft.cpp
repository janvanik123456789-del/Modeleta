// SPDX-License-Identifier: MIT
//
// The classic Multi-Sections Surface Definition (Surface > Multi-sections surface): the list of Sections and the list of Guides -
// sketches, curves, edges; a click adds, a click on one already listed takes it out - and OK / Cancel / Preview. A click on a
// list makes it the one that is being filled. The kernel's feature is `multi_loft` (core/model/src/features/multi_loft.rs).
// Not made yet, shown grey: tangency to supports, closing points, spine, coupling, relimitation, smoothing.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <cmath>
#include <QStyle>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class LoftListClickFilter : public QObject {
public:
    LoftListClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::loft_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QStringList rows_at_start = edit_uid.isEmpty() ? tree_features(*doc) : QStringList();
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    // One section or guide. `value`: {"sketch": uid} | {"curve": uid} | {"edge": {...}}.
    struct Element {
        QJsonObject value;
        QString label;
    };
    struct State {
        std::array<QVector<Element>, 2> lists;   // 0 sections, 1 guides
        int active = 0;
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
    const auto name_of = [feature_of](const QString &uid) {
        try {
            return feature_of(uid).value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Multi-Sections Surface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QListWidget, QPushButton, QTabWidget { font-size: 8pt; }"
                                         "QListWidget[active=\"true\"] { border: 2px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(270);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    std::array<QListWidget *, 2> lists{};
    layout->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Sections"), dialog));
    lists[0] = new QListWidget(dialog);
    lists[0]->setMinimumHeight(90);
    lists[0]->setMaximumHeight(130);
    layout->addWidget(lists[0]);
    auto *tangent = new QCheckBox(QCoreApplication::translate("cadcat", "Tangent to its surface (the section picked in the list)"), dialog);
    tangent->setEnabled(false);
    layout->addWidget(tangent);
    auto *tabs = new QTabWidget(dialog);
    auto *guide_page = new QWidget(tabs);
    auto *guide_layout = new QVBoxLayout(guide_page);
    guide_layout->setContentsMargins(4, 4, 4, 4);
    lists[1] = new QListWidget(guide_page);
    lists[1]->setMaximumHeight(60);
    guide_layout->addWidget(lists[1]);
    tabs->addTab(guide_page, QCoreApplication::translate("cadcat", "Guides"));
    for (const QString &later : {QCoreApplication::translate("cadcat", "Spine"), QCoreApplication::translate("cadcat", "Coupling"), QCoreApplication::translate("cadcat", "Relimitation")}) {
        tabs->setTabEnabled(tabs->addTab(new QWidget(tabs), later), false);
    }
    layout->addWidget(tabs);
    auto *nearest = new QCheckBox(QCoreApplication::translate("cadcat", "Closing points facing each other (closed sections)"), dialog);
    nearest->setChecked(true);
    nearest->setToolTip(QCoreApplication::translate("cadcat", "Each closed section starts where it lies nearest to the one before it; unchecked: where it was drawn to start"));
    layout->addWidget(nearest);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show = [state, lists] {
        for (size_t k = 0; k < 2; ++k) {
            lists[k]->clear();
            for (int i = 0; i < state->lists[k].size(); ++i) {
                const bool held = k == 0 && state->lists[k].at(i).value.value(QStringLiteral("tangent")).toBool(false);
                lists[k]->addItem(QStringLiteral("%1   %2%3").arg(i + 1).arg(state->lists[k].at(i).label, held ? QCoreApplication::translate("cadcat", "   Tangent") : QString()));
            }
        }
    };
    const auto set_active = [state, lists](int which) {
        state->active = which;
        for (int k = 0; k < 2; ++k) {
            lists[size_t(k)]->setProperty("active", k == which);
            lists[size_t(k)]->style()->unpolish(lists[size_t(k)]);
            lists[size_t(k)]->style()->polish(lists[size_t(k)]);
        }
    };
    for (int k = 0; k < 2; ++k) {
        lists[size_t(k)]->viewport()->installEventFilter(new LoftListClickFilter(dialog, [set_active, k] { set_active(k); }));
    }
    set_active(0);
    const auto changed = [state, status] {
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
    };
    connect(nearest, &QCheckBox::toggled, dialog, [changed] { changed(); });
    // The tangency of the section marked in the list: only an edge has a surface to go on from.
    connect(lists[0], &QListWidget::currentRowChanged, dialog, [state, tangent](int row) {
        const bool edge = row >= 0 && row < state->lists[0].size() && state->lists[0].at(row).value.contains(QStringLiteral("edge"));
        const QSignalBlocker quiet(tangent);
        tangent->setEnabled(edge);
        tangent->setChecked(edge && state->lists[0].at(row).value.value(QStringLiteral("tangent")).toBool(false));
    });
    connect(tangent, &QCheckBox::toggled, dialog, [state, lists, show, changed](bool on) {
        const int row = lists[0]->currentRow();
        if (row >= 0 && row < state->lists[0].size()) {
            state->lists[0][row].value.insert(QStringLiteral("tangent"), on);
            changed();
            show();
            lists[0]->setCurrentRow(row);
        }
    });
    // An element into the list being filled; one already in a list goes out of it.
    const auto toggle = [state, show, changed](const QJsonObject &value, const QString &label) {
        for (QVector<Element> &list : state->lists) {
            for (int i = 0; i < list.size(); ++i) {
                QJsonObject held = list.at(i).value;
                held.remove(QStringLiteral("tangent"));
                if (held == value) {
                    list.removeAt(i);
                    changed();
                    show();
                    return;
                }
            }
        }
        QJsonObject made = value;
        if (state->active == 0 && value.contains(QStringLiteral("edge"))) {
            made.insert(QStringLiteral("tangent"), true);   // an edge of a surface: classic CAD takes the surface as its support
        }
        state->lists[size_t(state->active)].append(Element{made, label});
        changed();
        show();
    };
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && (uid.section(QLatin1Char(':'), 0, 0) == state->made || uid.section(QLatin1Char('.'), 0, 0) == state->made);
    };
    const auto take_uid = [feature_of, own, toggle, name_of](const QString &uid) {
        if (uid.isEmpty() || own(uid) || !uid.startsWith(QLatin1Char('F')) || uid.contains(QLatin1Char(':'))) {
            return;
        }
        try {
            const QString kind = feature_of(uid).value(QStringLiteral("type")).toString();
            if (kind == QLatin1String("sketch")) {
                toggle(QJsonObject{{QStringLiteral("sketch"), uid}}, name_of(uid));
            } else if (kind == QLatin1String("line") || is_feature_curve(kind)) {
                toggle(QJsonObject{{QStringLiteral("curve"), uid}}, name_of(uid));
            }
        } catch (const KernelError &) {
        }
    };
    doc->sketch_listener = take_uid;
    doc->construction_listener = take_uid;
    const auto take_pick = [own, toggle, name_of](const NgViewer::PickedName &pick) {
        if (own(pick.body) || (pick.kind != QLatin1String("edge") && pick.kind != QLatin1String("free_edge"))) {
            return;
        }
        // a surface's boundary edge has no name: it is held by the point it was picked at
        QJsonObject edge{{QStringLiteral("body"), pick.body}, {QStringLiteral("near"), QJsonArray{pick.middle[0], pick.middle[1], pick.middle[2]}}};
        if (pick.kind == QLatin1String("edge") && !pick.name.isEmpty()) {
            edge.insert(QStringLiteral("edge"), pick.name);
        }
        toggle(QJsonObject{{QStringLiteral("edge"), edge}}, QStringLiteral("%1\\Edge").arg(name_of(pick.body.section(QLatin1Char('.'), 0, 0))));
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_pick](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names(true);
        if (!names.empty()) {
            take_pick(names.back());
        }
    });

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
    // The surface as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, query, nearest]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->lists[0].size() < 2) {
            return QCoreApplication::translate("cadcat", "Click two or more sections, in their order");
        }
        std::array<QJsonArray, 2> made;
        for (size_t k = 0; k < 2; ++k) {
            for (const Element &element : state->lists[k]) {
                QJsonObject value = element.value;
                if (value.contains(QStringLiteral("sketch"))) {
                    // the curves of the sketch (not its points, not its construction curves)
                    const QString uid = value.value(QStringLiteral("sketch")).toString();
                    QJsonArray curves;
                    for (const QJsonValue &item : query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object().value(QStringLiteral("entities")).toArray()) {
                        const QJsonObject entity = item.toObject();
                        if (entity.value(QStringLiteral("type")).toString() != QLatin1String("point") && !entity.value(QStringLiteral("construction")).toBool(false)) {
                            curves.append(entity.value(QStringLiteral("id")).toString());
                        }
                    }
                    if (curves.isEmpty()) {
                        return QCoreApplication::translate("cadcat", "%1 has no curves").arg(element.label);
                    }
                    value = QJsonObject{{QStringLiteral("sketch"), QJsonObject{{QStringLiteral("sketch"), uid}, {QStringLiteral("curves"), curves}}}};
                }
                // tangency is held at the first and the last section
                const int at = int(made[k].size());
                if (k == 1 || (at != 0 && at != state->lists[0].size() - 1) || !value.value(QStringLiteral("tangent")).toBool(false)) {
                    value.remove(QStringLiteral("tangent"));
                }
                made[k].append(value);
            }
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("multi_loft")}, {QStringLiteral("sections"), made[0]}};
        if (!made[1].isEmpty()) {
            def.insert(QStringLiteral("guides"), made[1]);
        }
        if (!nearest->isChecked()) {
            def.insert(QStringLiteral("keep_closing_points"), true);
        }
        take_back();
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const auto before = features();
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
                add_to_active_set(*doc);
            }
            rebuild_tree(*doc);
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const auto placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto say = [status](const QString &error) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the surface as it would be") : error);
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, say] { say(apply()); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Multi-sections surface added") : QCoreApplication::translate("cadcat", "Multi-sections surface edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->construction_listener = nullptr;
        doc->sketch_listener = nullptr;
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            const std::array<QString, 2> keys{QStringLiteral("sections"), QStringLiteral("guides")};
            for (size_t k = 0; k < 2; ++k) {
                for (const QJsonValue &item : def.value(keys[k]).toArray()) {
                    const QJsonObject element = item.toObject();
                    if (element.contains(QStringLiteral("sketch"))) {
                        const QString uid = element.value(QStringLiteral("sketch")).toObject().value(QStringLiteral("sketch")).toString();
                        state->lists[k].append(Element{QJsonObject{{QStringLiteral("sketch"), uid}}, name_of(uid)});
                    } else if (element.contains(QStringLiteral("curve"))) {
                        state->lists[k].append(Element{element, name_of(element.value(QStringLiteral("curve")).toString())});
                    } else {
                        const QString body = element.value(QStringLiteral("edge")).toObject().value(QStringLiteral("body")).toString();
                        state->lists[k].append(Element{element, QStringLiteral("%1\\Edge").arg(name_of(body.section(QLatin1Char('.'), 0, 0)))});
                    }
                }
            }
            nearest->setChecked(!def.value(QStringLiteral("keep_closing_points")).toBool(false));
            state->dirty = true;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        // Curves selected before the command are the sections, in the tree's order.
        QStringList held = rows_at_start;
        for (const QString &uid : held_at_start.constructions) {
            held << uid.section(QLatin1Char(':'), 0, 0);
        }
        held.removeDuplicates();
        for (const QString &uid : held) {
            take_uid(uid);
        }
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            take_pick(pick);
        }
    }
    dialog->show();   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Multi-sections surface: click the sections in order; click the Guides list for guides"));
}

// Diagnostics (CADCAT_DEBUG_LOFT=<log file>): on the classic loft_1.stp - the sections Sketch.2 .. Sketch.7 with the guides
// Line.1 and Circle.1 through the window -, the areas, Undo, Redo, an edit without guides, and the part saved as STEP
// (CADCAT_DEBUG_LOFT_STEP) to compare the surfaces.
void NgShell::debug_loft() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_LOFT"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto run = [doc, say](const QJsonObject &command) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            say(QStringLiteral("kernel: %1").arg(QString::fromStdString(error.what())));
            return QJsonObject();
        }
    };
    // What to loft: a JSON of the curves (CADCAT's fixed curves) a STEP file's wires could not bring, and the sections and
    // guides by name; a section {"body", "near": [a, b]} is the edge of that body nearest a or b.
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_LOFT_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    QHash<QString, QString> uids;
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
        const QJsonObject row = value.toObject();
        uids.insert(row.value(QStringLiteral("name")).toString(), row.value(QStringLiteral("uid")).toString());
    }
    const QJsonObject wires = spec.value(QStringLiteral("curves")).toObject();
    for (auto it = wires.begin(); it != wires.end(); ++it) {
        const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                                 {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("curve_copy")}, {QStringLiteral("curves"), it.value()}}}});
        if (!made.value(QStringLiteral("error")).toString().isEmpty()) {
            say(QStringLiteral("%1: %2").arg(it.key(), made.value(QStringLiteral("error")).toString()));
        }
        uids.insert(it.key(), made.value(QStringLiteral("uid")).toString());
        add_to_active_set(*doc);
    }
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    const auto areas = [&](const QString &when) {
        QStringList out;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
            const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
            const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
            out << QStringLiteral("%1 area %2").arg(uid).arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 3);
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(out.join(QStringLiteral(" ; "))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Multi-Sections Surface Definition"))) {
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
        QStringList shown;
        for (QListWidget *list : dialog->findChildren<QListWidget *>()) {
            QStringList rows;
            for (int i = 0; i < list->count(); ++i) {
                rows << list->item(i)->text().simplified();
            }
            shown << rows.join(QStringLiteral(", "));
        }
        say(QStringLiteral("window: [%1], press %2").arg(shown.join(QStringLiteral("] [")), name));
        for (QCheckBox *box : dialog->findChildren<QCheckBox *>()) {
            if (spec.value(QStringLiteral("keep")).toBool() && shown_as(box->text(), QStringLiteral("Closing points facing each other (closed sections)"))) {
                box->setChecked(false);
            }
        }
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
        }
    };
    const auto again = [&](const char *command) {
        run(QJsonObject{{QStringLiteral("cmd"), QLatin1String(command)}});
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        areas(QLatin1String(command));
    };
    areas(QStringLiteral("start"));
    const QJsonArray sections = spec.value(QStringLiteral("sections")).toArray();
    if (sections.isEmpty()) {   // only what the file brought: the elements and where their curves run
        QHash<QString, QString> names;
        for (auto it = uids.begin(); it != uids.end(); ++it) {
            names.insert(it.value(), it.key());
        }
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
            const QJsonArray points = value.toObject().value(QStringLiteral("points")).toArray();
            const auto point = [](const QJsonValue &p) {
                const QJsonArray a = p.toArray();
                return QStringLiteral("(%1, %2, %3)").arg(a.at(0).toDouble(), 0, 'f', 3).arg(a.at(1).toDouble(), 0, 'f', 3).arg(a.at(2).toDouble(), 0, 'f', 3);
            };
            say(QStringLiteral("curve %1 from %2 to %3 over %4").arg(names.value(value.toObject().value(QStringLiteral("uid")).toString()), point(points.first()),
                                                                     point(points.last()), point(points.at(points.size() / 2))));
        }
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            say(QStringLiteral("feature %1 %2").arg(value.toObject().value(QStringLiteral("type")).toString(), value.toObject().value(QStringLiteral("name")).toString()));
        }
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_LOFT_SHOT"));
        log.close();
        QCoreApplication::exit(0);
        return;
    }
    if (sections.at(0).toObject().contains(QStringLiteral("body"))) {
        QJsonArray first, second;
        for (const QJsonValue &value : sections) {
            const QJsonObject section = value.toObject();
            const QString body = uids.value(section.value(QStringLiteral("body")).toString()) + QStringLiteral(".b0");
            // the end of the middle guide that is on this body
            QJsonArray near;
            double best = 1.0e30;
            for (const QJsonValue &candidate : section.value(QStringLiteral("near")).toArray()) {
                const QJsonArray at = candidate.toArray();
                for (const QJsonValue &item : ask(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true,"limit":1000})").arg(body)).object().value(QStringLiteral("edges")).toArray()) {
                    const QJsonObject box = item.toObject().value(QStringLiteral("bbox")).toObject();
                    double apart = 0.0;
                    for (int k = 0; k < 3; ++k) {
                        const double value_k = at.at(k).toDouble();
                        const double low = box.value(QStringLiteral("min")).toArray().at(k).toDouble(), high = box.value(QStringLiteral("max")).toArray().at(k).toDouble();
                        apart += std::pow(std::max({low - value_k, value_k - high, 0.0}), 2);
                    }
                    if (apart < best) {
                        best = apart;
                        near = at;
                    }
                }
            }
            say(QStringLiteral("section on %1 (%2) near %3, off by %4").arg(section.value(QStringLiteral("body")).toString(), body,
                                                                            QString::fromUtf8(QJsonDocument(near).toJson(QJsonDocument::Compact))).arg(std::sqrt(best)));
            first.append(QJsonObject{{QStringLiteral("edge"), QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("near"), near}}}, {QStringLiteral("tangent"), true}});
        }
        for (const QJsonValue &guide : spec.value(QStringLiteral("guides")).toArray()) {
            second.append(QJsonObject{{QStringLiteral("curve"), uids.value(guide.toString())}});
        }
        const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                                 {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("multi_loft")}, {QStringLiteral("sections"), first},
                                                                                     {QStringLiteral("guides"), second}}}});
        say(QStringLiteral("loft: %1 %2").arg(made.value(QStringLiteral("uid")).toString(), made.value(QStringLiteral("error")).toString()));
        add_to_active_set(*doc);
        refresh_document(*doc, false);
        rebuild_tree(*doc);
    } else {
        loft_dialog(*doc);
        QCoreApplication::processEvents();
        const auto give = [&](const QString &name) {
            if (doc->construction_listener) {
                doc->construction_listener(uids.value(name));
            }
        };
        for (const QJsonValue &value : sections) {
            give(value.toObject().value(QStringLiteral("name")).toString());
        }
        if (QDialog *dialog = window()) {
            QListWidget *guides = dialog->findChildren<QListWidget *>().value(1);
            QMouseEvent click(QEvent::MouseButtonPress, QPointF(5, 5), guides->viewport()->mapToGlobal(QPointF(5, 5)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(guides->viewport(), &click);
        }
        for (const QJsonValue &guide : spec.value(QStringLiteral("guides")).toArray()) {
            give(guide.toString());
        }
        press(QStringLiteral("OK"));
    }
    areas(QStringLiteral("lofted"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_LOFT_STEP")) {
        say(QStringLiteral("export: %1").arg(export_file(*doc, qEnvironmentVariable("CADCAT_DEBUG_LOFT_STEP"), QStringLiteral("step"), QStringLiteral("ap214"),
                                                         QStringLiteral("mm"), false)));
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_LOFT_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_LOFT_SHOT"));
    }
    again("undo");
    again("redo");
    const QString made = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
    loft_dialog(*doc, made);
    QCoreApplication::processEvents();
    press(QStringLiteral("OK"));
    areas(QStringLiteral("edited, unchanged"));
    QStringList rows;
    const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            rows << index.data(Qt::DisplayRole).toString();
            walk(index);
        }
    };
    walk(QModelIndex());
    say(QStringLiteral("tree: %1").arg(rows.join(QStringLiteral(", "))));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
