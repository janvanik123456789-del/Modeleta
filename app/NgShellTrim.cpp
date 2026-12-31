// SPDX-License-Identifier: MIT
//
// Trim: two surfaces, or two curves, cut by each other; of each one side stays and the two parts are one element. The kernel's
// features are `trim` and `trim_curve` (core/model/src/features/mutual_trim.rs). The result is shown with the sources hidden as soon
// as both elements are picked; "Other side" under each swaps what stays of it.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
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
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class TrimClickFilter : public QObject {
public:
    TrimClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

struct TrimElement {
    QString kind;    // "surface" (uid: a body) or "curve" (uid: a feature); empty: nothing yet
    QString uid;
    QString label;
};

} // namespace

void NgShell::trim_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;

    struct State {
        std::array<TrimElement, 2> element;
        std::array<bool, 2> other{false, false};
        int active = 0;     // the field a click fills
        int depth = -1;     // the undo depth before the preview
        QString made;       // the preview's feature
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
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };

    // ---- The form
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Trim Definition"));
    dialog->setObjectName(QStringLiteral("trim_panel"));
    dialog->setProperty("previews_in_document", true);
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(QCoreApplication::translate("cadcat", "Trim")), dialog));
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    std::array<QLineEdit *, 2> edits{};
    std::array<QPushButton *, 2> sides{};
    const std::array<QString, 2> titles{QCoreApplication::translate("cadcat", "Element 1:"), QCoreApplication::translate("cadcat", "Element 2:")};
    for (int i = 0; i < 2; ++i) {
        edits[i] = new QLineEdit(dialog);
        edits[i]->setReadOnly(true);
        edits[i]->setPlaceholderText(QCoreApplication::translate("cadcat", "a surface or a curve"));
        form->addRow(titles[i], edits[i]);
        sides[i] = new QPushButton(QCoreApplication::translate("cadcat", "Other side"), dialog);
        sides[i]->setCheckable(true);
        sides[i]->setAutoDefault(false);
        sides[i]->setObjectName(QStringLiteral("trim_side%1").arg(i + 1));
        form->addRow(QString(), sides[i]);
    }
    layout->addLayout(form);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    ok->setDefault(true);
    ok->setObjectName(QStringLiteral("form_ok"));
    cancel->setAutoDefault(false);
    preview->setAutoDefault(false);
    buttons->addWidget(preview);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < 2; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    const auto show = [state, edits, sides] {
        for (int i = 0; i < 2; ++i) {
            edits[i]->setText(state->element[i].label);
            const QSignalBlocker quiet(sides[i]);
            sides[i]->setChecked(state->other[i]);
        }
    };

    // ---- The preview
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
    const auto ready = [state] { return !state->element[0].kind.isEmpty() && !state->element[1].kind.isEmpty(); };
    const auto definition = [state] {
        QJsonObject def{{QStringLiteral("type"), state->element[0].kind == QLatin1String("curve") ? QStringLiteral("trim_curve") : QStringLiteral("trim")},
                        {QStringLiteral("first"), state->element[0].uid},
                        {QStringLiteral("second"), state->element[1].uid}};
        if (state->other[0]) {
            def.insert(QStringLiteral("first_other"), true);
        }
        if (state->other[1]) {
            def.insert(QStringLiteral("second_other"), true);
        }
        return def;
    };
    // The kernel's refusal in the person's words.
    const auto worded = [](const QString &error) {
        return error.contains(QLatin1String("does not cut")) || error.contains(QLatin1String("leaves nothing"))
                   ? QCoreApplication::translate("cadcat", "The elements must cross each other, each cutting the other in two.")
               : error.contains(QLatin1String("separate pieces"))
                   ? QCoreApplication::translate("cadcat", "The kept parts do not meet: try the other side.")
                   : error;
    };
    const auto send = [doc, worded](const QJsonObject &command, QString &uid) -> QString {
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            uid = answer.value(QStringLiteral("uid")).toString();
            return worded(answer.value(QStringLiteral("error")).toString());
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return worded(placed >= 0 ? text.left(placed) : text);
        }
    };
    const auto hide_sources = [state, send] {
        for (const TrimElement &element : state->element) {
            const bool surface = element.kind == QLatin1String("surface");
            QString unused;
            send(QJsonObject{{QStringLiteral("cmd"), surface ? QStringLiteral("set_body_visible") : QStringLiteral("set_feature_visible")},
                             {QStringLiteral("uid"), element.uid},
                             {QStringLiteral("visible"), false}},
                 unused);
        }
    };
    const auto command_of = [definition, edit_uid] {
        return edit_uid.isEmpty() ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), definition()}}
                                  : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), definition()}};
    };
    // Makes it: "" when it worked, else what to say. A preview is taken back first.
    const auto make = [this, doc, state, alive, take_back, ready, depth_now, command_of, send, hide_sources, edit_uid](bool final) -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (!ready()) {
            return QCoreApplication::translate("cadcat", "Pick two surfaces or two curves");
        }
        const int depth = depth_now();
        QString uid;
        const QString error = send(command_of(), uid);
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
        hide_sources();
        if (!final) {
            state->depth = depth;
        } else {
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
            }
            try {
                if (depth_now() > depth + 1) {
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                    {QStringLiteral("label"), QStringLiteral("Trim")}})
                                               .toJson(QJsonDocument::Compact).toStdString());
                }
            } catch (const KernelError &) {
            }
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        return QString();
    };
    const auto draw = [make, ready, status] {
        const QString error = make(false);
        status->setStyleSheet(error.isEmpty() || !ready() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error);
    };

    // ---- Picks
    const auto own = [state](const QString &uid) {
        return !state->made.isEmpty() && uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0) == state->made;
    };
    const auto take = [state, set_active, show, draw, status](const TrimElement &element) {
        const int at = state->active;
        const TrimElement &partner = state->element[1 - at];
        if (partner.uid == element.uid) {
            status->setText(QCoreApplication::translate("cadcat", "An element cannot trim itself"));
            return;
        }
        if (!partner.kind.isEmpty() && partner.kind != element.kind) {
            status->setText(QCoreApplication::translate("cadcat", "Trim takes two surfaces or two curves; for one of each use Split"));
            return;
        }
        state->element[at] = element;
        if (state->element[1 - at].kind.isEmpty()) {
            set_active(1 - at);
        }
        show();
        draw();
    };
    // An element of the part by its uid: a curve, or the surface a feature or a body row stands for.
    const auto take_uid = [feature_of, name_of, own, take, is_solid, status, doc](const QString &uid) {
        if (own(uid) || !uid.startsWith(QLatin1Char('F')) || uid.contains(QLatin1Char(':'))) {
            return;
        }
        try {
            const QString type = feature_of(uid.section(QLatin1Char('.'), 0, 0)).value(QStringLiteral("type")).toString();
            if (!uid.contains(QLatin1Char('.')) && (type == QLatin1String("line") || is_feature_curve(type))) {
                take(TrimElement{QStringLiteral("curve"), uid, name_of(uid)});
                return;
            }
            const QStringList bodies = uid.contains(QLatin1Char('.')) ? QStringList{uid} : bodies_of_feature(*doc->document, uid);
            if (bodies.isEmpty()) {
                return;
            }
            if (is_solid(bodies.first())) {
                status->setText(QCoreApplication::translate("cadcat", "Trim takes surfaces and curves, not solids"));
                return;
            }
            take(TrimElement{QStringLiteral("surface"), bodies.first(), name_of(uid)});
        } catch (const KernelError &) {
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, own, take_uid](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("face") && !own(names.back().body)) {
            take_uid(names.back().body);
        }
    });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, own, take_uid](const QModelIndex &) {
        // the window's own handler, connected before, has noted what the row is
        const bool body = doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body");
        if ((!body && doc->sel_kind != QLatin1String("feature")) || doc->sel_uid.isEmpty() || own(doc->sel_uid)) {
            return;
        }
        QTimer::singleShot(0, dialog, [doc, body, uid = doc->sel_uid, take_uid] {
            if (body || !bodies_of_feature(*doc->document, uid).isEmpty()) {   // curves come by the construction listener
                take_uid(uid);
            }
        });
    });
    doc->plane_listener = nullptr;
    doc->construction_listener = take_uid;

    // ---- The controls
    for (int i = 0; i < 2; ++i) {
        edits[i]->installEventFilter(new TrimClickFilter(dialog, [set_active, i] { set_active(i); }));
        connect(sides[i], &QPushButton::toggled, dialog, [state, draw, i](bool on) {
            state->other[i] = on;
            draw();
        });
    }
    connect(preview, &QPushButton::clicked, dialog, draw);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, state, make, status, edit_uid] {
        const QString error = make(true);
        if (!error.isEmpty()) {
            status->setStyleSheet(QStringLiteral("color: #b00020;"));
            status->setText(error);
            return;
        }
        state->committed = true;
        update_part_bar();
        hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Trim added") : QCoreApplication::translate("cadcat", "Trim edited"));
        dialog->accept();
    });
    connect(dialog, &QDialog::finished, this, [dialog, doc, viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        // A closed panel hears no more clicks: a pick would take its committed step back as if it were the preview.
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        doc->construction_listener = nullptr;
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);
    set_active(0);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            const bool curve = def.value(QStringLiteral("type")).toString() == QLatin1String("trim_curve");
            for (int i = 0; i < 2; ++i) {
                const QString key = i == 0 ? QStringLiteral("first") : QStringLiteral("second");
                const QString uid = def.value(key).toString();
                state->element[i] = TrimElement{curve ? QStringLiteral("curve") : QStringLiteral("surface"), uid, name_of(uid)};
                state->other[i] = def.value(key + QStringLiteral("_other")).toBool(false);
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
    fit_panel(dialog);
    dock_form(dialog);
    hint_->setText(QCoreApplication::translate("cadcat", "Trim: pick two surfaces or two curves that cross"));
}

} // namespace cadcat
