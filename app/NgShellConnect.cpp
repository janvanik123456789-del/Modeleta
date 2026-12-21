// SPDX-License-Identifier: MIT
//
// The classic Connect Curve Definition (Wireframe): a curve from a point of one curve to a point of another, each end with its
// continuity (Point, Tangency, Curvature), tension and direction. A click on a curve takes it with its end nearest the click;
// a click on a point sets the point of the field that is marked. The kernel's feature is `connect_curve`
// (core/model/src/features/connect_curve.rs). The classic Trim elements is not made yet.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QCoreApplication>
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
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>

namespace cadcat {

namespace {

class ConnectFieldFilter : public QObject {
public:
    ConnectFieldFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

using Place = std::array<double, 3>;

struct ConnectSide {
    QJsonObject curve;
    QString curve_label;
    QJsonValue at;            // a point's reference
    QString point_label;
    std::vector<Place> ends;  // the curve's two ends, where they are known
    Place place{};            // where the point is
    bool placed = false;
    bool reversed = false;
    QJsonValue tension;       // the edited feature's own (a parameter's name), kept while the number stands
    double shown = 1.0;
};

double apart(const Place &a, const Place &b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// How far a point is from the ray through the clicked place of the screen.
double off_ray(const Place &p, const double *o, const double *d) {
    const double v[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
    const double c[3] = {v[1] * d[2] - v[2] * d[1], v[2] * d[0] - v[0] * d[2], v[0] * d[1] - v[1] * d[0]};
    return std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]) / std::max(1e-12, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
}

QString place_text(const Place &p) {
    return QStringLiteral("(%1; %2; %3)").arg(p[0], 0, 'f', 2).arg(p[1], 0, 'f', 2).arg(p[2], 0, 'f', 2);
}

} // namespace

void NgShell::connect_curve_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    NgViewer *viewer = doc->viewer;

    struct State {
        std::array<ConnectSide, 2> side;
        int active = 1;           // the field being filled: 0/1 point and curve of the first end, 2/3 of the second
        QString made;
        QJsonObject last_curve;
        QElapsedTimer since;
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
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Connect Curve Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(270);
    auto *layout = new QVBoxLayout(dialog);
    const auto button = [dialog](const QString &text) {
        auto *made = new QPushButton(text, dialog);
        made->setAutoDefault(false);
        return made;
    };
    std::array<QLineEdit *, 4> edits{};
    std::array<QComboBox *, 2> continuity{};
    std::array<QDoubleSpinBox *, 2> tension{};
    std::array<QPushButton *, 2> reverse{};
    for (int i = 0; i < 2; ++i) {
        auto *box = new QGroupBox(i == 0 ? QCoreApplication::translate("cadcat", "First Curve") : QCoreApplication::translate("cadcat", "Second Curve"), dialog);
        auto *form = new QFormLayout(box);
        for (int k = 0; k < 2; ++k) {
            auto *edit = new QLineEdit(box);
            edit->setReadOnly(true);
            edit->setPlaceholderText(k == 0 ? QCoreApplication::translate("cadcat", "An end, or click a point") : QCoreApplication::translate("cadcat", "Click a curve near an end"));
            edits[2 * i + k] = edit;
            form->addRow(k == 0 ? QCoreApplication::translate("cadcat", "Point:") : QCoreApplication::translate("cadcat", "Curve:"), edit);
        }
        continuity[i] = new QComboBox(box);
        continuity[i]->addItems({QCoreApplication::translate("cadcat", "Point"), QCoreApplication::translate("cadcat", "Tangency"), QCoreApplication::translate("cadcat", "Curvature")});
        continuity[i]->setCurrentIndex(1);
        form->addRow(QCoreApplication::translate("cadcat", "Continuity:"), continuity[i]);
        tension[i] = new QDoubleSpinBox(box);
        tension[i]->setRange(0.001, 1000.0);
        tension[i]->setDecimals(3);
        tension[i]->setSingleStep(0.1);
        tension[i]->setValue(1.0);
        tension[i]->setKeyboardTracking(false);
        form->addRow(QCoreApplication::translate("cadcat", "Tension:"), tension[i]);
        reverse[i] = button(QCoreApplication::translate("cadcat", "Reverse Direction"));
        form->addRow(reverse[i]);
        layout->addWidget(box);
    }
    auto *trim = new QCheckBox(QCoreApplication::translate("cadcat", "Trim elements"), dialog);
    trim->setEnabled(false);
    trim->setToolTip(QCoreApplication::translate("cadcat", "Not made yet"));
    layout->addWidget(trim);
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

    const auto show = [state, edits, continuity, tension, reverse] {
        for (int i = 0; i < 2; ++i) {
            edits[2 * i]->setText(state->side[i].point_label);
            edits[2 * i + 1]->setText(state->side[i].curve_label);
            tension[i]->setEnabled(continuity[i]->currentIndex() != 0);
            reverse[i]->setEnabled(continuity[i]->currentIndex() != 0);
        }
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < 4; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    for (int i = 0; i < 4; ++i) {
        edits[i]->installEventFilter(new ConnectFieldFilter(dialog, [set_active, i] { set_active(i); }));
    }
    const auto complete = [state] {
        return std::all_of(state->side.begin(), state->side.end(), [](const ConnectSide &s) { return !s.curve.isEmpty() && !s.at.isUndefined() && !s.at.isNull(); });
    };

    // ---- The curve as the dialog stands, drawn at once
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
    const auto apply = [this, doc, state, continuity, tension, alive, take_back, complete, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (!complete()) {
            return QCoreApplication::translate("cadcat", "Pick the two curves");
        }
        static const char *const kinds[3] = {"point", "tangency", "curvature"};
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("connect_curve")}};
        for (int i = 0; i < 2; ++i) {
            const ConnectSide &side = state->side[i];
            const bool kept = !side.tension.isUndefined() && !side.tension.isNull() && std::abs(tension[i]->value() - side.shown) < 1e-9;
            QJsonObject end{{QStringLiteral("curve"), side.curve}, {QStringLiteral("at"), side.at},
                            {QStringLiteral("continuity"), QLatin1String(kinds[continuity[i]->currentIndex()])},
                            {QStringLiteral("tension"), kept ? side.tension : QJsonValue(tension[i]->value())}};
            if (side.reversed) {
                end.insert(QStringLiteral("reversed"), true);
            }
            def.insert(i == 0 ? QStringLiteral("first") : QStringLiteral("second"), end);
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
    const auto draw = [state, apply, status, complete, show] {
        state->dirty = true;
        show();
        status->setStyleSheet(QString());
        status->clear();
        if (!complete()) {
            return;
        }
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

    // ---- Curves and points
    // A curve for the end being filled (the other one when this is taken), with the end the click was nearest to.
    const auto give_curve = [state, viewer, set_active, draw, say](const QJsonObject &curve, const QString &label, const std::vector<Place> &ends,
                                                                   const std::function<QJsonValue(int, const Place &)> &reference) {
        int which = state->active / 2;
        if (state->active % 2 == 0 && !state->side[which].curve.isEmpty()) {
            which = 1 - which;
        }
        ConnectSide &side = state->side[which];
        const ConnectSide &other = state->side[1 - which];
        if (side.curve == curve && !side.curve.isEmpty()) {
            return;   // held already
        }
        // one curve for both ends (its end joined back to its start): a second telling of the same click must not count as the second
        if (state->last_curve == curve && state->since.isValid() && state->since.elapsed() < 250) {
            return;
        }
        state->last_curve = curve;
        state->since.start();
        side.curve = curve;
        side.curve_label = label;
        side.ends = ends;
        side.reversed = false;
        if (ends.empty()) {
            say(QCoreApplication::translate("cadcat", "%1: click a point of it").arg(label));
            set_active(2 * which);
            draw();
            return;
        }
        // the end nearest the click; from the tree the end nearest the other point
        double ray_o[3], ray_d[3];
        const bool clicked = viewer->take_click_ray(ray_o, ray_d);
        int best = static_cast<int>(ends.size()) - 1;
        double nearest = std::numeric_limits<double>::max();
        for (int k = 0; k < static_cast<int>(ends.size()); ++k) {
            if (other.curve == curve && other.placed && apart(ends[k], other.place) < 1e-6 && ends.size() > 1) {
                continue;   // the same curve again: its other end
            }
            double distance = 1e300;
            if (clicked) {
                distance = off_ray(ends[k], ray_o, ray_d);
            } else if (other.placed) {
                distance = apart(ends[k], other.place);
            }
            if (distance < nearest) {
                nearest = distance;
                best = k;
            }
        }
        // a point set before the curve stays
        if (side.at.isUndefined() || side.at.isNull()) {
            side.at = reference(best, ends[best]);
            side.point_label = QCoreApplication::translate("cadcat", "%1 end %2").arg(label, place_text(ends[best]));
            side.place = ends[best];
            side.placed = true;
        }
        set_active(2 * (state->side[1 - which].curve.isEmpty() ? 1 - which : which) + 1);
        draw();
    };
    const auto give_point = [state, set_active, draw](const QJsonValue &point, const QString &label, const Place *place) {
        const int which = state->active / 2;
        ConnectSide &side = state->side[which];
        side.at = point;
        side.point_label = label;
        side.placed = place != nullptr;
        if (place != nullptr) {
            side.place = *place;
        }
        set_active(2 * which + 1);
        draw();
    };
    const auto take_datum = [state, query, feature_of, give_curve, give_point, say](const QString &uid) {
        const QString id = uid.section(QLatin1Char(':'), 0, 0);
        if (!state->made.isEmpty() && id == state->made) {
            return;   // the preview's own curve
        }
        try {
            // a point (of its own, or a curve's end)
            try {
                const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
                if (datum.value(QStringLiteral("type")).toString() == QLatin1String("point")) {
                    const QJsonArray at = datum.value(QStringLiteral("point")).toArray();
                    const Place place{at.at(0).toDouble(), at.at(1).toDouble(), at.at(2).toDouble()};
                    give_point(uid, datum.value(QStringLiteral("name")).toString(uid), at.size() == 3 ? &place : nullptr);
                    return;
                }
            } catch (const KernelError &) {
                // a curve has no datum
            }
            if (!id.startsWith(QLatin1Char('F'))) {
                say(QCoreApplication::translate("cadcat", "Click a curve, a line or a point"));
                return;
            }
            const QJsonObject feature = feature_of(id);
            const QString type = feature.value(QStringLiteral("type")).toString();
            if (type != QLatin1String("line") && !is_feature_curve(type)) {
                say(QCoreApplication::translate("cadcat", "Click a curve, a line or a point"));
                return;
            }
            std::vector<Place> ends;
            for (const QJsonValue &value : query(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
                const QJsonObject curve = value.toObject();
                const QJsonArray points = curve.value(QStringLiteral("points")).toArray();
                if (curve.value(QStringLiteral("uid")).toString() != id || points.size() < 2) {
                    continue;
                }
                for (const QJsonValue &p : {points.first(), points.last()}) {
                    const QJsonArray a = p.toArray();
                    ends.push_back(Place{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()});
                }
                break;
            }
            if (ends.empty()) {   // a line: its ends are datum points
                for (const char *which : {"start", "end"}) {
                    try {
                        const QJsonArray a = query(QStringLiteral(R"({"query":"datum","uid":"%1:%2"})").arg(id, QLatin1String(which)))
                                                 .object().value(QStringLiteral("point")).toArray();
                        if (a.size() == 3) {
                            ends.push_back(Place{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()});
                        }
                    } catch (const KernelError &) {
                    }
                }
            }
            give_curve(QJsonObject{{QStringLiteral("feature"), id}}, feature.value(QStringLiteral("name")).toString(id), ends,
                       [query, id](int end, const Place &place) -> QJsonValue {
                           // the curve's own end where it has one (it follows the curve), else the place itself
                           const QString own = id + (end == 0 ? QStringLiteral(":start") : QStringLiteral(":end"));
                           try {
                               const QJsonArray a = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(own)).object().value(QStringLiteral("point")).toArray();
                               if (a.size() == 3 && apart(Place{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()}, place) < 1e-6) {
                                   return own;
                               }
                           } catch (const KernelError &) {
                           }
                           return QJsonObject{{QStringLiteral("point"), QJsonArray{place[0], place[1], place[2]}}};
                       });
        } catch (const KernelError &error) {
            say(QString::fromStdString(error.what()));
        }
    };
    const auto take_picks = [viewer, give_curve, give_point] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        if (last.kind == QLatin1String("vertex")) {
            give_point(QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("vertex"), last.name}},
                       QCoreApplication::translate("cadcat", "Vertex %1").arg(short_name(last.name)), nullptr);
        } else if (last.kind == QLatin1String("edge")) {
            const NgViewer::PickInfo pick = viewer->last_pick();
            std::vector<Place> ends;
            if (pick.has_ends) {
                for (const auto &end : pick.ends) {
                    ends.push_back(Place{end[0], end[1], end[2]});
                }
            }
            give_curve(QJsonObject{{QStringLiteral("body"), last.body}, {QStringLiteral("edges"), QJsonArray{last.name}}},
                       QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(last.name)), ends,
                       [](int, const Place &place) -> QJsonValue { return QJsonObject{{QStringLiteral("point"), QJsonArray{place[0], place[1], place[2]}}}; });
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;

    // ---- Controls
    for (int i = 0; i < 2; ++i) {
        connect(continuity[i], &QComboBox::currentIndexChanged, dialog, [draw] { draw(); });
        connect(tension[i], &QDoubleSpinBox::valueChanged, dialog, [draw] { draw(); });
        connect(reverse[i], &QPushButton::clicked, dialog, [state, draw, i] {
            state->side[i].reversed = !state->side[i].reversed;
            draw();
        });
    }
    connect(preview, &QPushButton::clicked, dialog, [draw] { draw(); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, status, alive, edit_uid] {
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
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Connect curve added") : QCoreApplication::translate("cadcat", "Connect curve edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });

    // ---- What the dialog opens on
    viewer->set_chain_picking(false);
    set_active(1);
    show();
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            for (int i = 0; i < 2; ++i) {
                const QJsonObject end = def.value(i == 0 ? QStringLiteral("first") : QStringLiteral("second")).toObject();
                ConnectSide &side = state->side[i];
                side.curve = end.value(QStringLiteral("curve")).toObject();
                const QString id = side.curve.value(QStringLiteral("feature")).toString();
                side.curve_label = !id.isEmpty() ? feature_of(id).value(QStringLiteral("name")).toString(id)
                                   : side.curve.contains(QStringLiteral("edges"))
                                       ? QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(side.curve.value(QStringLiteral("edges")).toArray().at(0).toString()))
                                       : QCoreApplication::translate("cadcat", "(as defined)");
                side.at = end.value(QStringLiteral("at"));
                side.point_label = side.at.isString() ? side.at.toString() : QCoreApplication::translate("cadcat", "(as defined)");
                side.reversed = end.value(QStringLiteral("reversed")).toBool(false);
                const QString kind = end.value(QStringLiteral("continuity")).toString(QStringLiteral("tangency"));
                const QSignalBlocker block_kind(continuity[i]);
                continuity[i]->setCurrentIndex(kind == QLatin1String("point") ? 0 : kind == QLatin1String("curvature") ? 2 : 1);
                side.tension = end.value(QStringLiteral("tension"));
                double number = side.tension.toDouble(1.0);
                if (side.tension.isString()) {
                    for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == side.tension.toString()) {
                            number = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                const QSignalBlocker block_tension(tension[i]);
                tension[i]->setValue(number);
                side.shown = tension[i]->value();
            }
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
    dialog->show();   // not modal: the curves are clicked in the view and the tree meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Connect Curve: click two curves near the ends to be joined"));
}

// Diagnostics (CADCAT_DEBUG_CONNECT=<log file>): connects two curves of the opened file through the window, as clicks in the tree
// do. CADCAT_DEBUG_CONNECT_SPEC: JSON {"curves": [name, name], "continuity": [0..2, 0..2], "tension": [t, t], "reversed": [bool, bool]}.
void NgShell::debug_connect() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_CONNECT"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_CONNECT_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    QHash<QString, QString> uids;
    QStringList names;
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
        const QJsonObject row = value.toObject();
        uids.insert(row.value(QStringLiteral("name")).toString(), row.value(QStringLiteral("uid")).toString());
        names << row.value(QStringLiteral("name")).toString() + QLatin1Char(':') + row.value(QStringLiteral("type")).toString();
    }
    say(QStringLiteral("features: %1").arg(names.join(QStringLiteral(", "))));
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Connect Curve Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto depth = [&](const QString &when) {
        say(QStringLiteral("%1: undo depth %2, curves %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(ask(QStringLiteral(R"({"query":"feature_curves"})")).array().size()));
    };
    depth(QStringLiteral("start"));
    connect_curve_dialog(*doc, QString());
    QDialog *dialog = window();
    if (dialog == nullptr) {
        say(QStringLiteral("no window"));
        return;
    }
    const auto combos = dialog->findChildren<QComboBox *>();
    const auto spins = dialog->findChildren<QDoubleSpinBox *>();
    for (int i = 0; i < 2; ++i) {
        combos.at(i)->setCurrentIndex(spec.value(QStringLiteral("continuity")).toArray().at(i).toInt(1));
        spins.at(i)->setValue(spec.value(QStringLiteral("tension")).toArray().at(i).toDouble(1.0));
    }
    for (const QJsonValue &name : spec.value(QStringLiteral("curves")).toArray()) {
        if (doc->construction_listener) {
            doc->construction_listener(uids.value(name.toString(), name.toString()));
            QThread::msleep(300);
        }
    }
    int turned = 0;
    for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
        if (shown_as(button->text(), QStringLiteral("Reverse Direction")) && spec.value(QStringLiteral("reversed")).toArray().at(turned++).toBool()) {
            button->click();
        }
    }
    QStringList shown;
    for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
        if (edit->isReadOnly() && !edit->placeholderText().isEmpty()) {
            shown << edit->text();
        }
    }
    say(QStringLiteral("fields: %1").arg(shown.join(QStringLiteral(" | "))));
    for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
        if (shown_as(button->text(), QStringLiteral("OK"))) {
            button->click();
        }
    }
    QCoreApplication::processEvents();
    if (window() != nullptr) {
        for (QLabel *label : window()->findChildren<QLabel *>()) {
            if (!label->text().isEmpty()) {
                say(QStringLiteral("says: %1").arg(label->text()));
            }
        }
        window()->reject();
    }
    depth(QStringLiteral("made"));
    doc->document->command(R"({"cmd":"undo"})");
    depth(QStringLiteral("undone"));
    doc->document->command(R"({"cmd":"redo"})");
    depth(QStringLiteral("redone"));
    QString made;
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
        if (value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("connect_curve")) {
            made = value.toObject().value(QStringLiteral("uid")).toString();
        }
    }
    if (!made.isEmpty()) {
        const auto def = [&] {
            return QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(made)).object().value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact));
        };
        say(QStringLiteral("def: %1").arg(def()));
        connect_curve_dialog(*doc, made);
        if (QDialog *again = window()) {
            for (QPushButton *button : again->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), QStringLiteral("OK"))) {
                    button->click();
                }
            }
        }
        QCoreApplication::processEvents();
        say(QStringLiteral("def after edit: %1").arg(def()));
        depth(QStringLiteral("edited"));
    }
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"feature_curves"})")).array()) {
        const QJsonObject curve = value.toObject();
        say(QStringLiteral("curve %1 %2").arg(uids.key(curve.value(QStringLiteral("uid")).toString(), curve.value(QStringLiteral("uid")).toString()),
                                              QString::fromUtf8(QJsonDocument(curve.value(QStringLiteral("points")).toArray()).toJson(QJsonDocument::Compact))));
    }
    doc->viewer->fit_all();
    QCoreApplication::processEvents();
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CONNECT_SHOT")) {
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_CONNECT_SHOT"));
    }
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
