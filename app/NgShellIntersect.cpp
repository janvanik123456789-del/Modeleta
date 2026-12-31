// SPDX-License-Identifier: MIT
//
// The classic Intersection Definition (Surface > Intersection): First Element, Second Element - surfaces, solids or planes - and
// "Extrapolate intersection on first element". The kernel's feature is `intersect` (core/model/src/features/intersect.rs).
// Not made, shown grey: extending linear supports, the results of common areas and surface parts, non coplanar lines;
// curve with surface (points).

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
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
#include <QPushButton>
#include <QStandardItemModel>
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

class IntersectFieldClickFilter : public QObject {
public:
    IntersectFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::intersect_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QStringList rows_at_start = edit_uid.isEmpty() ? tree_features(*doc) : QStringList();
    const QString row_at_start = edit_uid.isEmpty() && doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    struct Element {
        QJsonObject value;   // {"body": uid} or {"plane": reference}
        QString label;
        bool empty() const { return value.isEmpty(); }
    };
    struct State {
        std::array<Element, 2> field;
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
    const auto name_of = [query](const QString &uid) {
        try {
            return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("intersect_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Intersection Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QCheckBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit { min-height: 17px; max-height: 17px; }"
                                         "QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(3);
    std::array<QLineEdit *, 2> edits{};
    const auto add_field = [&](int which, const QString &name) {
        auto *form = new QFormLayout;
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(QCoreApplication::translate("cadcat", "a surface, a solid or a plane"));
        edit->setProperty("active", false);
        edits[size_t(which)] = edit;
        form->addRow(name, edit);
        layout->addLayout(form);
        auto *linear = new QCheckBox(QCoreApplication::translate("cadcat", "Extend linear supports for intersection"), dialog);
        linear->setEnabled(false);
        linear->setProperty(kUnmadeProperty, true);
        layout->addWidget(linear);
    };
    add_field(0, QCoreApplication::translate("cadcat", "First Element:"));
    add_field(1, QCoreApplication::translate("cadcat", "Second Element:"));
    auto *extrapolate = new QCheckBox(QCoreApplication::translate("cadcat", "Extrapolate intersection on first element"), dialog);
    layout->addWidget(extrapolate);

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

    const auto show = [state, edits] {
        for (size_t i = 0; i < 2; ++i) {
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < 2; ++i) {
            edits[size_t(i)]->setProperty("active", i == which);
            edits[size_t(i)]->style()->unpolish(edits[size_t(i)]);
            edits[size_t(i)]->style()->polish(edits[size_t(i)]);
        }
    };
    for (int i = 0; i < 2; ++i) {
        edits[size_t(i)]->installEventFilter(new IntersectFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    set_active(0);
    const auto changed = [state, status] {
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
    };
    connect(extrapolate, &QCheckBox::toggled, dialog, [changed] { changed(); });
    // An element into the active field; the first one filled, the second field is next.
    const auto put = [state, show, set_active, changed](const QJsonObject &value, const QString &label) {
        const int which = state->active;
        if (state->field[size_t(1 - which)].value == value) {
            return;
        }
        state->field[size_t(which)] = Element{value, label};
        changed();
        show();
        if (which == 0) {
            set_active(1);
        }
    };
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && (uid.section(QLatin1Char(':'), 0, 0) == state->made || uid.section(QLatin1Char('.'), 0, 0) == state->made);
    };
    const auto take_body = [own, put, name_of](const QString &body) {
        if (!body.isEmpty() && !own(body)) {
            put(QJsonObject{{QStringLiteral("body"), body}}, name_of(body.section(QLatin1Char('.'), 0, 0)));
        }
    };
    // A plane (the part's own or one made), or a feature that has a surface.
    const auto take_uid = [doc, query, own, put, take_body](const QString &uid) {
        if (uid.isEmpty() || own(uid)) {
            return;
        }
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QStringList bodies = bodies_of_feature(*doc->document, uid);
                if (!bodies.isEmpty()) {
                    take_body(bodies.first());
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            if (datum.value(QStringLiteral("type")).toString() == QLatin1String("plane")) {
                const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx");
                put(QJsonObject{{QStringLiteral("plane"), uid}}, origin ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid) : datum.value(QStringLiteral("name")).toString(uid));
            }
        } catch (const KernelError &) {
        }
    };
    doc->plane_listener = take_uid;
    doc->construction_listener = take_uid;
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_body](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("face")) {
            take_body(names.back().body);
        }
    });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_uid](const QModelIndex &) {
        // the window's own handler, connected before this one, has noted what the row is; after the click is over
        if (doc->sel_kind == QLatin1String("feature")) {
            QTimer::singleShot(0, dialog, [take_uid, uid = doc->sel_uid] {
                if (uid.startsWith(QLatin1Char('F'))) {
                    take_uid(uid);
                }
            });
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
    // The curve as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, extrapolate]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->field[0].empty() || state->field[1].empty()) {
            return QCoreApplication::translate("cadcat", "Click both elements: surfaces, solids or planes");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("intersect")}, {QStringLiteral("first"), state->field[0].value},
                        {QStringLiteral("second"), state->field[1].value}};
        if (extrapolate->isChecked()) {
            def.insert(QStringLiteral("extrapolate"), true);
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed curve leaves nothing behind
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the curve as it would be") : error);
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Intersection added") : QCoreApplication::translate("cadcat", "Intersection edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, viewer, state, alive, take_back, dialog] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            int i = 0;
            for (const QString &key : {QStringLiteral("first"), QStringLiteral("second")}) {
                const QJsonObject element = def.value(key).toObject();
                QString label;
                if (element.contains(QStringLiteral("body"))) {
                    label = name_of(element.value(QStringLiteral("body")).toString().section(QLatin1Char('.'), 0, 0));
                } else {
                    const QJsonValue plane = element.value(QStringLiteral("plane"));
                    label = !plane.isString() ? QCoreApplication::translate("cadcat", "Plane") : plane.toString().startsWith(QLatin1Char('F')) ? name_of(plane.toString())
                                                                                                                       : plane.toString() + QStringLiteral(" plane");
                }
                state->field[size_t(i++)] = Element{element, label};
            }
            extrapolate->setChecked(def.value(QStringLiteral("extrapolate")).toBool(false));
            state->dirty = true;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        // Selected before the command: in the tree (in its order), else the faces and planes picked in the view.
        QStringList held = rows_at_start;
        if (held.isEmpty() && !row_at_start.isEmpty()) {
            held << row_at_start;
        }
        for (const QString &uid : held) {
            if (state->field[1].empty()) {
                take_uid(uid);
            }
        }
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            if (state->field[1].empty() && pick.kind == QLatin1String("face")) {
                take_body(pick.body);
            }
        }
        for (const QString &uid : held_at_start.constructions) {
            if (state->field[1].empty()) {
                take_uid(uid);
            }
        }
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Intersection: click the first element, then the second"));
}

// Diagnostics (CADCAT_DEBUG_INTERSECT=<log file>): on the first two surfaces of the opened part (a STEP file of the classic),
// the window with and without extrapolation - the pieces' ends and lengths -, Undo, Redo, an edit and a plane.
void NgShell::debug_intersect() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_INTERSECT"));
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
    QStringList bodies;
    for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
        bodies << body.toObject().value(QStringLiteral("uid")).toString();
    }
    say(QStringLiteral("surfaces: %1").arg(bodies.join(QLatin1Char(' '))));
    if (bodies.size() < 2) {
        QCoreApplication::exit(0);
        return;
    }
    const auto curves = [&](const QString &when) {
        QStringList out;
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
            const QJsonObject curve = value.toObject();
            const QJsonArray runs = curve.value(QStringLiteral("runs")).toArray();
            for (const QJsonValue &run : runs.isEmpty() ? QJsonArray{curve.value(QStringLiteral("points"))} : runs) {
                const QJsonArray points = run.toArray();
                double length = 0.0;
                for (int i = 1; i < points.size(); ++i) {
                    const QJsonArray a = points.at(i - 1).toArray(), b = points.at(i).toArray();
                    length += std::sqrt(std::pow(a.at(0).toDouble() - b.at(0).toDouble(), 2) + std::pow(a.at(1).toDouble() - b.at(1).toDouble(), 2)
                                        + std::pow(a.at(2).toDouble() - b.at(2).toDouble(), 2));
                }
                const auto point = [](const QJsonValue &p) {
                    const QJsonArray a = p.toArray();
                    return QStringLiteral("(%1, %2, %3)").arg(a.at(0).toDouble(), 0, 'f', 4).arg(a.at(1).toDouble(), 0, 'f', 4).arg(a.at(2).toDouble(), 0, 'f', 4);
                };
                out << QStringLiteral("%1 length %2 from %3 to %4").arg(curve.value(QStringLiteral("uid")).toString()).arg(length, 0, 'f', 3)
                           .arg(point(points.first()), point(points.last()));
            }
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(out.join(QStringLiteral(" ; "))));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Intersection Definition"))) {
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
        const QList<QLineEdit *> edits = dialog->findChildren<QLineEdit *>();
        say(QStringLiteral("window: [%1] [%2], press %3").arg(edits.value(0)->text(), edits.value(1)->text(), name));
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
    const auto set_extrapolate = [&] {
        if (QDialog *dialog = window()) {
            for (QCheckBox *box : dialog->findChildren<QCheckBox *>()) {
                if (box->isEnabled()) {
                    box->setChecked(true);
                }
            }
        }
    };
    const auto again = [&](const char *command) {
        run(QJsonObject{{QStringLiteral("cmd"), QLatin1String(command)}});
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        curves(QLatin1String(command));
    };
    const auto face_of = [&](const QString &body) {
        NgViewer::PickedName pick;
        pick.body = body;
        pick.kind = QStringLiteral("face");
        pick.name = ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body)).object().value(QStringLiteral("faces")).toArray().at(0).toObject()
                        .value(QStringLiteral("names")).toArray().at(0).toString();
        return pick;
    };
    curves(QStringLiteral("start"));
    intersect_dialog(*doc);
    QCoreApplication::processEvents();
    doc->viewer->replay(face_of(bodies.at(0)));
    QCoreApplication::processEvents();
    doc->viewer->replay(face_of(bodies.at(1)));
    QCoreApplication::processEvents();
    press(QStringLiteral("Preview"));
    curves(QStringLiteral("plain"));
    set_extrapolate();
    press(QStringLiteral("OK"));
    curves(QStringLiteral("extrapolated"));
    again("undo");
    again("redo");
    const QString uid = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
    intersect_dialog(*doc, uid);
    QCoreApplication::processEvents();
    press(QStringLiteral("OK"));
    curves(QStringLiteral("edited, unchanged"));
    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                    {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("intersect")},
                                                        {QStringLiteral("first"), QJsonObject{{QStringLiteral("body"), bodies.at(0)}}},
                                                        {QStringLiteral("second"), QJsonObject{{QStringLiteral("plane"), QStringLiteral("xy")}}}}}});
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    curves(QStringLiteral("with the xy plane"));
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
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_INTERSECT_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_INTERSECT_SHOT"));
    }
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
