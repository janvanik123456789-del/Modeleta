// SPDX-License-Identifier: MIT
//
// The classic Corner Definition (Wireframe): two straight elements that lie in one plane, rounded with a radius. The elements need not
// meet. With Trim the element is cut or lengthened to the arc and becomes one curve with it, and the original is hidden. Next
// Solution goes round the corners the two lines leave. The kernel's feature is `corner` (core/model/src/features/corner.rs).
// The classic Support field is left out: the two elements give the plane.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

class CornerFieldFilter : public QObject {
public:
    CornerFieldFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

struct CornerElement {
    QJsonObject path;
    QString label;
    bool empty() const { return label.isEmpty(); }
};

} // namespace

void NgShell::corner_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    NgViewer *viewer = doc->viewer;

    struct State {
        std::array<CornerElement, 2> element;
        int active = 0;
        int solution = 0;           // which of the four corners: bit 0 flips element 1, bit 1 element 2
        QJsonObject kept;           // the edited corner as it was
        double shown_radius = 0;
        std::array<bool, 2> was_trimmed{false, false};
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

    // ---- The dialog, as classic CAD lays it out
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Corner Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(280);
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    std::array<QLineEdit *, 2> edits{};
    std::array<QCheckBox *, 2> trims{};
    for (int i = 0; i < 2; ++i) {
        edits[i] = new QLineEdit(dialog);
        edits[i]->setReadOnly(true);
        edits[i]->setPlaceholderText(QCoreApplication::translate("cadcat", "Click a line or a straight edge"));
        form->addRow(QCoreApplication::translate("cadcat", "Element %1:").arg(i + 1), edits[i]);
        trims[i] = new QCheckBox(QCoreApplication::translate("cadcat", "Trim element %1").arg(i + 1), dialog);
        trims[i]->setChecked(true);
        form->addRow(trims[i]);
    }
    auto *radius = new QDoubleSpinBox(dialog);
    radius->setRange(0.001, 1.0e7);
    radius->setDecimals(3);
    radius->setSuffix(QStringLiteral(" mm"));
    radius->setValue(5.0);
    radius->setKeyboardTracking(false);   // the curve follows a number when it is finished
    form->addRow(QCoreApplication::translate("cadcat", "Radius:"), radius);
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };
    auto *next = button(QCoreApplication::translate("cadcat", "Next Solution"));
    layout->addWidget(next);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = button(QCoreApplication::translate("cadcat", "OK"));
    ok->setDefault(true);
    auto *cancel = button(QCoreApplication::translate("cadcat", "Cancel"));
    auto *preview = button(QCoreApplication::translate("cadcat", "Preview"));
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show = [state, edits, next] {
        for (int i = 0; i < 2; ++i) {
            edits[i]->setText(state->element[i].label);
        }
        next->setEnabled(!state->element[0].empty() && !state->element[1].empty());
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < 2; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    for (int i = 0; i < 2; ++i) {
        edits[i]->installEventFilter(new CornerFieldFilter(dialog, [set_active, i] { set_active(i); }));
    }

    // ---- The corner as the dialog stands, drawn at once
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
    const auto apply = [this, doc, state, trims, radius, alive, take_back, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (state->element[0].empty() || state->element[1].empty()) {
            return QCoreApplication::translate("cadcat", "Pick the two elements: lines or straight edges");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("corner")}, {QStringLiteral("element1"), state->element[0].path},
                        {QStringLiteral("element2"), state->element[1].path}};
        const QJsonValue old = state->kept.value(QStringLiteral("radius"));
        def.insert(QStringLiteral("radius"), !old.isUndefined() && std::abs(radius->value() - state->shown_radius) < 1e-9 ? old : QJsonValue(radius->value()));
        const char *keys[4] = {"trim1", "trim2", "flip1", "flip2"};
        const bool values[4] = {trims[0]->isChecked(), trims[1]->isChecked(), (state->solution & 1) != 0, (state->solution & 2) != 0};
        for (int i = 0; i < 4; ++i) {
            if (values[i]) {
                def.insert(QLatin1String(keys[i]), true);
            }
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
    const auto draw = [state, apply, status]() -> bool {
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
        if (state->element[0].empty() || state->element[1].empty()) {
            return false;
        }
        const QString error = apply();
        if (!error.isEmpty()) {
            status->setStyleSheet(QStringLiteral("color: #b00020;"));
            status->setText(error);
        }
        return error.isEmpty();
    };

    // ---- Elements
    const auto place = [state, show, set_active, draw, status](const CornerElement &element) {
        const int other = 1 - state->active;
        if (!state->element[other].empty() && state->element[other].path == element.path) {
            status->setText(QCoreApplication::translate("cadcat", "%1 is the other element already").arg(element.label));
            return;
        }
        if (state->element[state->active].path == element.path && !state->element[state->active].empty()) {
            return;   // held already (a click told twice)
        }
        state->element[state->active] = element;
        state->solution = 0;
        show();
        set_active(state->element[0].empty() ? 0 : 1);
        draw();
    };
    const auto take_datum = [state, query, feature_of, place, status](const QString &uid) {
        const QString id = uid.section(QLatin1Char(':'), 0, 0);   // an end of a line: the line
        if (!state->made.isEmpty() && id == state->made) {
            return;   // the preview's own curve
        }
        if (!id.startsWith(QLatin1Char('F'))) {
            status->setText(QCoreApplication::translate("cadcat", "A corner is made of lines and straight edges"));
            return;
        }
        try {
            const QJsonObject feature = feature_of(id);
            if (feature.value(QStringLiteral("type")).toString() != QLatin1String("line")) {
                status->setText(QCoreApplication::translate("cadcat", "A corner is made of lines and straight edges"));
                return;
            }
            place(CornerElement{QJsonObject{{QStringLiteral("feature"), id}}, feature.value(QStringLiteral("name")).toString(id)});
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
    };
    const auto take_picks = [viewer, place] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty() || names.back().kind != QLatin1String("edge")) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        place(CornerElement{QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("edges"), QJsonArray{last.name}}},
                            QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name))});
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->construction_listener = take_datum;

    // ---- Controls
    for (QCheckBox *trim : trims) {
        connect(trim, &QCheckBox::toggled, dialog, [draw] { draw(); });
    }
    connect(radius, &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
    connect(next, &QPushButton::clicked, dialog, [state, draw] {
        // The next corner that can be made (one past the radius's reach is passed over).
        static constexpr int kRound[4] = {0, 1, 3, 2};
        const int from = static_cast<int>(std::find(std::begin(kRound), std::end(kRound), state->solution) - std::begin(kRound));
        for (int step = 1; step <= 4; ++step) {
            state->solution = kRound[(from + step) % 4];
            if (draw()) {
                return;
            }
        }
    });
    connect(preview, &QPushButton::clicked, dialog, [draw] { draw(); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, status, trims, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                status->setStyleSheet(QStringLiteral("color: #b00020;"));
                status->setText(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
            }
            hoist_construction(*doc, edit_uid);
            // A trimmed line is hidden (the corner holds what is left of it); one no longer trimmed comes back.
            into_last_step(*doc, [doc, state, trims] {
                for (int i = 0; i < 2; ++i) {
                    const QString line = state->element[i].path.value(QStringLiteral("feature")).toString();
                    const bool trimmed = trims[i]->isChecked();
                    if (line.isEmpty() || (!trimmed && !state->was_trimmed[i])) {
                        continue;
                    }
                    doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                                     {QStringLiteral("uid"), line}, {QStringLiteral("visible"), !trimmed}})
                                               .toJson(QJsonDocument::Compact).toStdString());
                }
            });
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Corner added") : QCoreApplication::translate("cadcat", "Corner edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->construction_listener = nullptr;
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });

    // ---- What the dialog opens on
    viewer->set_chain_picking(false);
    set_active(0);
    show();
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            for (int i = 0; i < 2; ++i) {
                const QJsonObject path = def.value(QStringLiteral("element%1").arg(i + 1)).toObject();
                const QString line = path.value(QStringLiteral("feature")).toString();
                state->element[i] = CornerElement{path, !line.isEmpty() ? feature_of(line).value(QStringLiteral("name")).toString(line)
                                                        : path.contains(QStringLiteral("edges"))
                                                            ? QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(path.value(QStringLiteral("edges")).toArray().at(0).toString()))
                                                            : QCoreApplication::translate("cadcat", "(as defined)")};
                const bool trimmed = def.value(QStringLiteral("trim%1").arg(i + 1)).toBool(false);
                const QSignalBlocker block(trims[i]);
                trims[i]->setChecked(trimmed);
                state->was_trimmed[i] = trimmed;
            }
            state->solution = (def.value(QStringLiteral("flip1")).toBool(false) ? 1 : 0) | (def.value(QStringLiteral("flip2")).toBool(false) ? 2 : 0);
            const QJsonValue value = def.value(QStringLiteral("radius"));
            double number = value.toDouble(5.0);
            if (value.isString()) {
                for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                    if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                        number = p.toObject().value(QStringLiteral("value")).toDouble();
                    }
                }
            }
            const QSignalBlocker block(radius);
            radius->setValue(number);
            state->shown_radius = radius->value();
            state->kept = def;
            state->made = edit_uid;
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
    dialog->show();   // not modal: the elements are clicked in the view and the tree meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Corner Definition: click two lines or straight edges"));
}

} // namespace cadcat
