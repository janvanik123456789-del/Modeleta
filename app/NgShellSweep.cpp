// SPDX-License-Identifier: MIT
//
// The classic Swept Surface Definition (Surface) with an explicit profile: Profile, Guide curve and one Reference field that takes the place
// of the classic subtypes (the user's wish): a surface (the profile keeps its angles to the surface's normal), a direction - a plane, a flat
// face, a line, a straight edge, X Y Z - (it keeps them to that direction), or nothing (it turns as little as possible). The profile is
// taken where it stands at the guide's start. Profile and guide are curves of the part: a Line, a Polyline, a Spline, a Corner. The
// kernel's feature is `curve_sweep` (core/model/src/features/curve_sweep.rs). Sweeping between two guide curves is not made.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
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

class SweepFieldClickFilter : public QObject {
public:
    SweepFieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

void NgShell::sweep_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    enum Field { PROFILE, GUIDE, REFERENCE, FieldCount };
    // What a field holds: `value` is what the definition gets; `surface` says the reference is a surface body, not a direction.
    struct Element {
        QJsonValue value;
        QString label;
        bool surface = false;
        bool empty() const { return value.isUndefined() || value.isNull(); }
    };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;   // PROFILE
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
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Swept Surface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(360);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Profile type: Explicit"), dialog));
    auto *form = new QFormLayout;
    layout->addLayout(form);
    std::array<QLineEdit *, FieldCount> edits{};
    const auto make_field = [dialog, &edits](Field which, const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        edits[which] = edit;
        return edit;
    };
    form->addRow(QCoreApplication::translate("cadcat", "Profile:"), make_field(PROFILE, QCoreApplication::translate("cadcat", "a line or another curve")));
    form->addRow(QCoreApplication::translate("cadcat", "Guide curve:"), make_field(GUIDE, QCoreApplication::translate("cadcat", "a polyline or another curve")));
    form->addRow(QCoreApplication::translate("cadcat", "Reference:"), make_field(REFERENCE, QCoreApplication::translate("cadcat", "none (a surface or a direction)")));
    auto *reference_row = new QHBoxLayout;
    std::array<QPushButton *, 3> axis_buttons{};
    for (int k = 0; k < 3; ++k) {
        axis_buttons[k] = new QPushButton(QString(QLatin1Char("XYZ"[k])), dialog);
        axis_buttons[k]->setAutoDefault(false);
        axis_buttons[k]->setFixedWidth(30);
        axis_buttons[k]->setToolTip(QCoreApplication::translate("cadcat", "The direction is the %1 axis of the part").arg(QLatin1Char("XYZ"[k])));
        reference_row->addWidget(axis_buttons[k]);
    }
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "No reference"), dialog);
    clear->setAutoDefault(false);
    reference_row->addWidget(clear);
    reference_row->addStretch();
    form->addRow(QString(), reference_row);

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

    const auto show = [state, edits] {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setText(state->field[i].empty() ? QString() : state->field[i].label);
        }
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new SweepFieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    set_active(PROFILE);

    const auto put = [state, status, show](int which, const Element &element) {
        state->field[which] = element;
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
        show();
    };
    // A click on the preview's own surface picks nothing.
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && (uid.section(QLatin1Char(':'), 0, 0) == state->made || uid.section(QLatin1Char('.'), 0, 0) == state->made);
    };
    // A curve of the part: the profile or the guide; as the reference, a Line is a direction.
    const auto take_curve = [state, put, set_active, name_of](const QString &uid, bool line) {
        Element element;
        element.value = uid;
        element.label = name_of(uid);
        const int which = state->active;
        if (which == REFERENCE) {
            if (line) {
                put(REFERENCE, element);
            }
            return;
        }
        put(which, element);
        set_active(which == PROFILE ? GUIDE : REFERENCE);
    };
    const auto take_datum = [query, feature_of, own, take_curve, put, status](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
                if (type == QLatin1String("line") || is_feature_curve(type)) {
                    take_curve(uid, type == QLatin1String("line"));
                    return;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("axis") || type == QLatin1String("plane")) {
                Element element;
                element.value = uid;
                element.label = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx")
                                    ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid)
                                    : datum.value(QStringLiteral("name")).toString(uid);
                put(REFERENCE, element);
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    // A surface body as the reference.
    const auto take_surface = [put, name_of](const QString &body) {
        Element element;
        element.value = body;
        element.label = name_of(body.section(QLatin1Char('.'), 0, 0));
        element.surface = true;
        put(REFERENCE, element);
    };
    const auto is_solid = [query](const QString &body) {
        const QJsonArray found = query(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(body)).object().value(QStringLiteral("bodies")).toArray();
        return !found.isEmpty() && std::abs(found.at(0).toObject().value(QStringLiteral("volume")).toDouble(0.0)) > 1e-9;
    };
    const auto take_picks = [viewer, own, take_surface, put, is_solid, status] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || own(names.back().body)) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        try {
            if (last.kind == QLatin1String("face") && !is_solid(last.body)) {
                take_surface(last.body);
            } else if (last.kind == QLatin1String("face") || last.kind == QLatin1String("edge")) {
                // a flat face of a solid or a straight edge: a direction
                Element element;
                element.value = QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}};
                element.label = QStringLiteral("%1 %2").arg(last.kind == QLatin1String("face") ? QCoreApplication::translate("cadcat", "Face") : QCoreApplication::translate("cadcat", "Edge"), last.name);
                put(REFERENCE, element);
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    // A surface clicked in the tree, while the Reference field is the active one.
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, state, dialog, query, own, take_surface, is_solid](const QModelIndex &) {
        // the window's own handler, connected before this one, has noted what the row is
        if (state->active != REFERENCE || doc->sel_kind != QLatin1String("feature")) {
            return;
        }
        const QString uid = doc->sel_uid;
        if (uid.isEmpty() || own(uid)) {
            return;
        }
        // after the click is over: the preview builds the tree anew
        QTimer::singleShot(0, dialog, [uid, query, take_surface, is_solid] {
            try {
                for (const QJsonValue &body : query(QStringLiteral(R"({"query":"bodies"})")).array()) {
                    const QString name = body.toObject().value(QStringLiteral("uid")).toString();
                    if (name.section(QLatin1Char('.'), 0, 0) == uid && !is_solid(name)) {
                        take_surface(name);
                        return;
                    }
                }
            } catch (const KernelError &) {
            }
        });
    });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    for (int k = 0; k < 3; ++k) {
        connect(axis_buttons[k], &QPushButton::clicked, dialog, [put, k] {
            Element element;
            element.value = QJsonObject{{QStringLiteral("origin"), QJsonArray{0, 0, 0}},
                                        {QStringLiteral("direction"), QJsonArray{k == 0 ? 1 : 0, k == 1 ? 1 : 0, k == 2 ? 1 : 0}}};
            element.label = QCoreApplication::translate("cadcat", "%1 axis").arg(QLatin1Char("XYZ"[k]));
            put(REFERENCE, element);
        });
    }
    connect(clear, &QPushButton::clicked, dialog, [put] { put(REFERENCE, Element()); });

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
    const auto apply = [this, doc, state, alive, take_back, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->field[PROFILE].empty()) {
            return QCoreApplication::translate("cadcat", "Pick the profile: click the Profile field, then a line or another curve");
        }
        if (state->field[GUIDE].empty()) {
            return QCoreApplication::translate("cadcat", "Pick the guide curve: click the Guide curve field, then a polyline or another curve");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("curve_sweep")}, {QStringLiteral("profile"), state->field[PROFILE].value},
                        {QStringLiteral("guide"), state->field[GUIDE].value}};
        const Element &reference = state->field[REFERENCE];
        if (!reference.empty()) {
            def.insert(reference.surface ? QStringLiteral("surface") : QStringLiteral("direction"), reference.value);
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
                add_to_active_set(*doc);
            }
            rebuild_tree(*doc);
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
    connect(preview, &QPushButton::clicked, dialog, [apply, say_error, status] {
        const QString error = apply();
        if (error.isEmpty()) {
            status->setStyleSheet(QString());
            status->setText(QCoreApplication::translate("cadcat", "Preview: the surface as it would be"));
        } else {
            say_error(error);
        }
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say_error, state, doc, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say_error(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Swept surface added") : QCoreApplication::translate("cadcat", "Swept surface edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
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
            for (const auto &[which, key] : {std::pair{PROFILE, QStringLiteral("profile")}, std::pair{GUIDE, QStringLiteral("guide")}}) {
                state->field[which].value = def.value(key);
                state->field[which].label = name_of(def.value(key).toString());
            }
            if (def.contains(QStringLiteral("surface"))) {
                const QString body = def.value(QStringLiteral("surface")).toString();
                state->field[REFERENCE] = Element{body, name_of(body.section(QLatin1Char('.'), 0, 0)), true};
            } else if (def.contains(QStringLiteral("direction"))) {
                const QJsonValue held = def.value(QStringLiteral("direction"));
                const QJsonObject object = held.toObject();
                const QString text = held.toString();
                const QString label = !held.isString()                    ? (object.contains(QStringLiteral("edge"))   ? QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(object.value(QStringLiteral("edge")).toString()))
                                                                          : object.contains(QStringLiteral("face")) ? QCoreApplication::translate("cadcat", "Face %1").arg(object.value(QStringLiteral("face")).toString())
                                                                                                                    : QCoreApplication::translate("cadcat", "Vector"))
                                      : text.startsWith(QLatin1Char('F')) ? name_of(text)
                                                                          : text;
                state->field[REFERENCE] = Element{held, label, false};
            }
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    dialog->show();   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Swept Surface: click the profile, then the guide curve; a surface or a direction is optional"));
}

} // namespace cadcat
