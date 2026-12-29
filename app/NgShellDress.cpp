// SPDX-License-Identifier: MIT
// Edge Fillet (constant, variable, chordal; docs/ZAOBLENI.md) and Chamfer: the panel on the right with a live preview. The
// whole command is one Undo step and Cancel leaves no trace: the panel works inside a checkpoint of the document, and
// every preview starts again from it.
#include "NgShell.hpp"
#include "NgDocument.hpp"
#include "NgDressPanel.hpp"
#include "NgSketcher.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDockWidget>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace cadcat {

// An edge or a face the panel holds.
struct NgDressElement {
    QString name;
    bool edge = true;
    bool placed = false;   // where it was picked: its number is drawn there
    std::array<double, 3> middle{};
};

// What the panel works on, while it is shown.
struct NgDressSession {
    NgShell::Doc *doc = nullptr;
    QString uid;       // the feature; empty while a new one has nothing to stand on
    QString token;     // the document's checkpoint: every preview and Cancel restore it
    int depth = 0;     // the Undo steps before the command
    bool is_new = false;
    bool chamfer = false;
    QString body;
    QList<NgDressElement> elements;
    QJsonObject old_def;
    NgDressSettings start;
    // A value the feature keeps as a parameter's name stays that name until it is changed in this panel.
    QJsonValue radius_value, start_value, end_value, length1_value, length2_value, angle_value;
    bool radius_changed = false, start_changed = false, end_changed = false;
    bool length1_changed = false, length2_changed = false, angle_changed = false;
    // The chain of a variable fillet's edge, sampled while the edge is still there: where its start and end are drawn.
    NgViewer::ChainInfo chain;
    std::vector<std::array<double, 3>> samples;
    bool swapped = false;   // the start is the chain's last end
    QString old_start_vertex;
    QJsonArray own_points;   // the points as the person gave them (kept beside a variable fillet)
    bool pending = false;    // a preview is due
    QMetaObject::Connection picked;
};

namespace {

constexpr double kPi = 3.14159265358979323846;

QString words(const char *source) { return QCoreApplication::translate("cadcat", source); }

QString json_of(const QJsonObject &object) { return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)); }

bool same(double a, double b) { return std::abs(a - b) < 1e-9; }

// The kernel runs a smooth curve through the radii it is given. Points on the straight line between the person's points
// make that curve the straight one (the radius changes evenly along the edge).
QJsonArray straight_points(const NgDressSettings &now, const QVector<QPair<double, double>> &own) {
    QVector<QPair<double, double>> chain;
    chain.append({0.0, now.start_radius});
    chain += own;
    chain.append({1.0, now.end_radius});
    constexpr int kPieces = 8;
    QJsonArray out;
    for (int i = 0; i + 1 < chain.size(); ++i) {
        const QPair<double, double> a = chain.at(i), b = chain.at(i + 1);
        for (int k = 1; k < kPieces; ++k) {
            const double t = double(k) / kPieces;
            out.append(QJsonObject{{QStringLiteral("position"), a.first + (b.first - a.first) * t},
                                   {QStringLiteral("radius"), a.second + (b.second - a.second) * t}});
        }
        if (i + 1 < chain.size() - 1) {
            out.append(QJsonObject{{QStringLiteral("position"), b.first}, {QStringLiteral("radius"), b.second}});
        }
    }
    return out;
}

// The definition the panel describes, on top of the feature's own.
QJsonObject dress_def(NgDressSession &session, const NgDressSettings &now) {
    const auto kept = [](const QJsonValue &original, bool changed, double value) {
        return !changed && !original.isUndefined() && !original.isNull() ? original : QJsonValue(value);
    };
    QJsonObject size;
    if (now.kind == NgDressSettings::Chamfer) {
        if (now.two_lengths) {
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("two_distances")},
                               {QStringLiteral("distance1"), kept(session.length1_value, session.length1_changed, now.length1)},
                               {QStringLiteral("distance2"), kept(session.length2_value, session.length2_changed, now.length2)}};
        } else {
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("distance_angle")},
                               {QStringLiteral("distance"), kept(session.length1_value, session.length1_changed, now.length1)},
                               {QStringLiteral("angle"), kept(session.angle_value, session.angle_changed, now.angle * kPi / 180.0)}};
        }
    } else if (now.kind == NgDressSettings::Variable) {
        QVector<QPair<double, double>> own = now.points;
        std::sort(own.begin(), own.end());
        session.own_points = QJsonArray();
        for (const QPair<double, double> &point : own) {
            session.own_points.append(QJsonObject{{QStringLiteral("position"), point.first}, {QStringLiteral("radius"), point.second}});
        }
        size = QJsonObject{{QStringLiteral("type"), QStringLiteral("variable")},
                           {QStringLiteral("start"), kept(session.start_value, session.start_changed, now.start_radius)},
                           {QStringLiteral("end"), kept(session.end_value, session.end_changed, now.end_radius)}};
        const QJsonArray mid = now.cubic ? session.own_points : straight_points(now, own);
        if (!mid.isEmpty()) {
            size.insert(QStringLiteral("mid"), mid);
        }
        // The kernel counts the positions from the start the person sees marked.
        if (session.chain.ok && session.chain.open && !session.chain.first_vertex.isEmpty()) {
            size.insert(QStringLiteral("start_vertex"), session.swapped ? session.chain.last_vertex : session.chain.first_vertex);
        } else if (!session.old_start_vertex.isEmpty()) {
            size.insert(QStringLiteral("start_vertex"), session.old_start_vertex);
        }
    } else {
        const bool chordal = now.kind == NgDressSettings::Chordal;
        size = QJsonObject{{QStringLiteral("type"), chordal ? QStringLiteral("chord_length") : QStringLiteral("constant")},
                           {chordal ? QStringLiteral("length") : QStringLiteral("radius"), kept(session.radius_value, session.radius_changed, now.radius)}};
    }
    QJsonArray edges, faces;
    for (const NgDressElement &element : session.elements) {
        (element.edge ? edges : faces).append(element.name);
        if (now.kind == NgDressSettings::Variable && element.edge) {
            break;   // a variable fillet takes one edge
        }
    }
    QJsonObject set{{QStringLiteral("size"), size}, {QStringLiteral("tangent_chain"), now.tangency}};
    if (now.kind == NgDressSettings::Chamfer) {
        set.insert(QStringLiteral("flip"), now.reverse);
    }
    if (!edges.isEmpty()) {
        set.insert(QStringLiteral("edges"), edges);
    }
    if (!faces.isEmpty() && now.kind != NgDressSettings::Variable) {
        set.insert(QStringLiteral("faces"), faces);
    }
    QJsonObject def = session.old_def;
    for (const QString &key : {QStringLiteral("edges"), QStringLiteral("size"), QStringLiteral("flip"), QStringLiteral("radius")}) {
        def.remove(key);   // the short form's own fields: the set says it all
    }
    QJsonArray sets = session.old_def.value(QStringLiteral("sets")).toArray();   // further sets of a file stay
    if (sets.isEmpty()) {
        sets.append(set);
    } else {
        sets.replace(0, set);
    }
    def.insert(QStringLiteral("type"), session.chamfer ? QStringLiteral("chamfer") : QStringLiteral("fillet"));
    def.insert(QStringLiteral("body"), session.body);
    def.insert(QStringLiteral("sets"), sets);
    return def;
}

QStringList labels_of(const NgDressSession &session) {
    QStringList out;
    int edges = 0, faces = 0;
    for (const NgDressElement &element : session.elements) {
        out << (element.edge ? words("Edge %1").arg(++edges) : words("Face %1").arg(++faces));
    }
    return out;
}

}  // namespace

void NgShell::insert_fillet(int kind) {
    if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
        open_dress_panel(*doc, QString(), kind);
    }
}

void NgShell::insert_chamfer() {
    if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
        open_dress_panel(*doc, QString(), NgDressSettings::Chamfer);
    }
}

// The panel for a new fillet or chamfer (`edit_uid` empty; `kind` of NgDressSettings) or for one that stands.
void NgShell::open_dress_panel(Doc &doc, const QString &edit_uid, int kind) {
    close_extrude();   // one command at a time
    close_hole();
    close_form();
    if (doc.sketcher != nullptr && doc.sketcher->active()) {
        return;
    }
    const auto ask = [&doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    auto session = std::make_shared<NgDressSession>();
    session->doc = &doc;
    session->uid = edit_uid;
    session->is_new = edit_uid.isEmpty();
    NgDressSettings &start = session->start;
    start.kind = static_cast<NgDressSettings::Kind>(kind);
    try {
        if (!edit_uid.isEmpty()) {
            session->old_def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
            QHash<QString, double> parameters;
            for (const QJsonValue &p : ask(QStringLiteral(R"({"query":"parameters"})")).array()) {
                parameters.insert(p.toObject().value(QStringLiteral("name")).toString(), p.toObject().value(QStringLiteral("value")).toDouble());
            }
            const auto number = [&parameters](const QJsonValue &value, double fallback) {
                return value.isString() ? parameters.value(value.toString(), fallback) : value.isDouble() ? value.toDouble() : fallback;
            };
            const QJsonObject &def = session->old_def;
            QJsonObject set = def.value(QStringLiteral("sets")).toArray().at(0).toObject();
            if (set.isEmpty()) {
                set = def;   // the short form
            }
            session->body = def.value(QStringLiteral("body")).toString();
            for (const bool edge : {true, false}) {
                for (const QJsonValue &name : set.value(edge ? QStringLiteral("edges") : QStringLiteral("faces")).toArray()) {
                    session->elements.append({name.toString(), edge, false, {}});
                }
            }
            start.tangency = set.value(QStringLiteral("tangent_chain")).toBool(true);
            start.reverse = set.value(QStringLiteral("flip")).toBool(false);
            const QJsonObject size = set.value(QStringLiteral("size")).toObject();
            const QString type = size.value(QStringLiteral("type")).toString();
            session->chamfer = def.value(QStringLiteral("type")).toString() == QLatin1String("chamfer");
            if (session->chamfer) {
                start.kind = NgDressSettings::Chamfer;
                if (type == QLatin1String("distance_angle")) {
                    session->length1_value = size.value(QStringLiteral("distance"));
                    session->angle_value = size.value(QStringLiteral("angle"));
                    start.length1 = number(session->length1_value, 1.0);
                    start.angle = number(session->angle_value, kPi / 4.0) * 180.0 / kPi;
                } else {
                    start.two_lengths = true;
                    const bool equal = type != QLatin1String("two_distances");
                    session->length1_value = size.value(equal ? QStringLiteral("distance") : QStringLiteral("distance1"));
                    session->length2_value = size.value(equal ? QStringLiteral("distance") : QStringLiteral("distance2"));
                    start.length1 = number(session->length1_value, 1.0);
                    start.length2 = number(session->length2_value, 1.0);
                }
            } else if (type == QLatin1String("variable")) {
                start.kind = NgDressSettings::Variable;
                session->old_start_vertex = size.value(QStringLiteral("start_vertex")).toString();
                session->start_value = size.value(QStringLiteral("start"));
                session->end_value = size.value(QStringLiteral("end"));
                start.start_radius = number(session->start_value, 5.0);
                start.end_radius = number(session->end_value, 5.0);
                // The points the person gave and the variation they chose are kept apart (a linear one is sent as many points).
                const QJsonObject meta = doc.fillet_meta.value(edit_uid).toObject();
                start.cubic = meta.value(QStringLiteral("variation")).toString(QStringLiteral("cubic")) == QLatin1String("cubic");
                const QJsonArray points = meta.contains(QStringLiteral("mids")) ? meta.value(QStringLiteral("mids")).toArray()
                                                                                : size.value(QStringLiteral("mid")).toArray();
                for (const QJsonValue &point : points) {
                    start.points.append({point.toObject().value(QStringLiteral("position")).toDouble(0.5),
                                         number(point.toObject().value(QStringLiteral("radius")), 5.0)});
                }
            } else if (type == QLatin1String("chord_length")) {
                start.kind = NgDressSettings::Chordal;
                session->radius_value = size.value(QStringLiteral("length"));
                start.radius = number(session->radius_value, 5.0);
            } else if (type == QLatin1String("constant") || !set.contains(QStringLiteral("size"))) {
                start.kind = NgDressSettings::Constant;
                session->radius_value = size.contains(QStringLiteral("radius")) ? size.value(QStringLiteral("radius")) : def.value(QStringLiteral("radius"));
                start.radius = number(session->radius_value, 5.0);
            } else {
                report_error(words("This fillet has a size the dialog does not edit yet (%1)").arg(type));
                return;
            }
        } else {
            session->chamfer = start.kind == NgDressSettings::Chamfer;
        }
        session->depth = undo_depth_of(doc);
        session->token = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(R"({"cmd":"begin_command"})")))
                             .object().value(QStringLiteral("token")).toString();
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }

    if (dress_dock_ == nullptr) {
        dress_panel_ = new NgDressPanel(this);
        dress_dock_ = new QDockWidget(this);
        dress_dock_->setObjectName(QStringLiteral("dress_panel"));
        dress_dock_->setTitleBarWidget(new QWidget(dress_dock_));
        dress_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        dress_dock_->setWidget(dress_panel_);
        addDockWidget(Qt::RightDockWidgetArea, dress_dock_);
        connect(dress_panel_, &NgDressPanel::changed, this, [this] { dress_apply(); });
        connect(dress_panel_, &NgDressPanel::accepted, this, [this] { dress_accept(); });
        connect(dress_panel_, &NgDressPanel::rejected, this, [this] { close_dress(); });
        connect(dress_panel_, &NgDressPanel::remove_wanted, this, [this](int row) {
            if (dress_ != nullptr && row >= 0 && row < dress_->elements.size()) {
                dress_->elements.removeAt(row);
                if (dress_->elements.isEmpty() && dress_->is_new) {
                    dress_->body.clear();
                }
                dress_->chain = {};
                dress_->swapped = false;
                dress_apply();
            }
        });
        connect(dress_panel_, &NgDressPanel::clear_wanted, this, [this] {
            if (dress_ != nullptr) {
                dress_->elements.clear();
                if (dress_->is_new) {
                    dress_->body.clear();
                }
                dress_->chain = {};
                dress_->swapped = false;
                dress_apply();
            }
        });
        connect(dress_panel_, &NgDressPanel::swap_wanted, this, [this] {
            if (dress_ == nullptr) {
                return;
            }
            if (dress_->chain.ok && dress_->chain.open) {
                dress_->swapped = !dress_->swapped;   // the other end of the edge is the start now: its mark says so
            } else {
                NgDressSettings now = dress_panel_->settings();   // the edge is not known in the view: the values change places
                std::swap(now.start_radius, now.end_radius);
                for (QPair<double, double> &point : now.points) {
                    point.first = 1.0 - point.first;
                }
                dress_panel_->set_points(now);
            }
            dress_apply();
        });
    }
    dress_ = session;
    dress_panel_->start(start);
    start = dress_panel_->settings();   // as the fields round it
    dress_panel_->show_elements(labels_of(*session));
    dress_dock_->show();
    NgViewer *viewer = doc.viewer;
    session->picked = connect(viewer, &NgViewer::element_picked, this, [this](const QString &, const QString &, int, const QString &) { dress_take_picks(); });
    if (session->is_new) {
        dress_take_picks();   // what is picked when the command starts goes straight in
    }
    viewer->drop_picks();
    viewer->set_chain_picking(true);   // every click adds: no Ctrl needed for the next edge
    if (session->elements.isEmpty()) {
        dress_panel_->show_note(words("Click edges or faces in the view"), false);
    }
    hint_->setText(session->chamfer ? words("Chamfer") : words("Edge Fillet"));
}

// What is picked in the view joins the list (edges and faces of one body), and the preview follows.
void NgShell::dress_take_picks() {
    if (dress_ == nullptr) {
        return;
    }
    NgDressSession &session = *dress_;
    bool added = false;
    QString refused;
    for (const NgViewer::PickedName &name : session.doc->viewer->picked_names()) {
        const bool edge = name.kind == QLatin1String("edge");
        if (!edge && name.kind != QLatin1String("face")) {
            continue;
        }
        if (!session.uid.isEmpty() && name.name.contains(session.uid + QLatin1Char(':'))) {
            refused = words("That edge or face is made by this feature itself");
            continue;
        }
        if (!session.body.isEmpty() && session.body != name.body) {
            refused = words("One body only: that element belongs to another one");
            continue;
        }
        const bool have = std::any_of(session.elements.cbegin(), session.elements.cend(),
                                      [&name](const NgDressElement &element) { return element.name == name.name; });
        if (have) {
            continue;
        }
        session.body = name.body;
        session.elements.append({name.name, edge, edge, name.middle});
        added = true;
    }
    if (added) {
        // The chain is sampled now, while the edge is still there.
        if (!session.chain.ok && !session.body.isEmpty()) {
            for (const NgDressElement &element : session.elements) {
                if (element.edge) {
                    std::vector<double> fractions;
                    for (int i = 0; i <= 100; ++i) {
                        fractions.push_back(i / 100.0);
                    }
                    session.chain = session.doc->viewer->chain_of(session.body, element.name, fractions);
                    session.samples = session.chain.at;
                    break;
                }
            }
        }
        dress_panel_->show_elements(labels_of(session));
        if (!session.pending) {   // after the click's own handling: the preview draws the bodies again
            session.pending = true;
            QTimer::singleShot(0, this, [this] { dress_apply(); });
        }
    } else if (!refused.isEmpty()) {
        dress_panel_->show_note(refused, false);
    }
}

// The numbers of the picked edges, and a variable fillet's radii where they stand on its edge.
void NgShell::dress_marks() {
    if (dress_ == nullptr) {
        return;
    }
    const NgDressSession &session = *dress_;
    const NgDressSettings now = dress_panel_->settings();
    std::vector<NgViewer::MeasureMark> marks;
    const auto mark = [&marks](const std::array<double, 3> &p, const QString &text) {
        NgViewer::MeasureMark m;
        for (int k = 0; k < 3; ++k) {
            m.a[k] = m.b[k] = p[k];
        }
        m.text = text;
        marks.push_back(m);
    };
    if (now.kind == NgDressSettings::Variable && session.chain.ok && session.chain.open && session.samples.size() == 101) {
        const auto place = [&session](double from_start) {
            const double q = std::clamp(session.swapped ? 1.0 - from_start : from_start, 0.0, 1.0) * 100.0;
            const int i = std::min(99, int(q));
            const double t = q - i;
            std::array<double, 3> p;
            for (int k = 0; k < 3; ++k) {
                p[k] = session.samples[i][k] * (1.0 - t) + session.samples[i + 1][k] * t;
            }
            return p;
        };
        mark(place(0.0), words("Start R%1").arg(now.start_radius, 0, 'g', 4));
        mark(place(1.0), words("End R%1").arg(now.end_radius, 0, 'g', 4));
        for (const QPair<double, double> &point : now.points) {
            mark(place(point.first), QStringLiteral("R%1").arg(point.second, 0, 'g', 4));
        }
    } else {
        const QStringList labels = labels_of(session);
        for (qsizetype i = 0; i < session.elements.size(); ++i) {
            if (session.elements.at(i).placed) {
                mark(session.elements.at(i).middle, labels.at(i));
            }
        }
    }
    session.doc->viewer->set_measure_marks(std::move(marks));
}

// The panel's values as a feature, made again from the checkpoint.
void NgShell::dress_apply() {
    if (dress_ == nullptr || std::find(docs_.begin(), docs_.end(), dress_->doc) == docs_.end()) {
        return;
    }
    NgDressSession &session = *dress_;
    session.pending = false;
    Doc &doc = *session.doc;
    const NgDressSettings now = dress_panel_->settings();
    session.radius_changed = session.radius_changed || !same(now.radius, session.start.radius);
    session.start_changed = session.start_changed || !same(now.start_radius, session.start.start_radius);
    session.end_changed = session.end_changed || !same(now.end_radius, session.start.end_radius);
    session.length1_changed = session.length1_changed || !same(now.length1, session.start.length1);
    session.length2_changed = session.length2_changed || !same(now.length2, session.start.length2);
    session.angle_changed = session.angle_changed || !same(now.angle, session.start.angle);

    const auto restore = [&doc, &session] {
        doc.document->command(json_of(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("restore_command")},
                                                  {QStringLiteral("token"), session.token}}).toStdString());
    };
    QString problem;
    std::vector<NgViewer::Place> places;
    try {
        restore();
        if (!session.elements.isEmpty()) {
            const bool variable_ok = now.kind != NgDressSettings::Variable || (now.start_radius > 0.0 && now.end_radius > 0.0);
            if (!variable_ok) {
                problem = words("The radii must be more than zero");
            } else {
                QJsonObject command{{QStringLiteral("cmd"), session.is_new ? QStringLiteral("add_feature") : QStringLiteral("edit_feature")},
                                    {QStringLiteral("def"), dress_def(session, now)}};
                if (!session.is_new) {
                    command.insert(QStringLiteral("uid"), session.uid);
                }
                const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(json_of(command).toStdString()))).object();
                if (session.is_new) {
                    session.uid = result.value(QStringLiteral("uid")).toString();
                }
                const QString error = result.value(QStringLiteral("error")).toString();
                if (!error.isEmpty()) {
                    const QJsonObject notice = result.value(QStringLiteral("error_notice")).toObject();
                    problem = notice.value(QStringLiteral("message")).toString(error);
                    for (const QJsonValue &value : notice.value(QStringLiteral("places")).toArray()) {
                        const QJsonObject place = value.toObject();
                        places.push_back({place.value(QStringLiteral("kind")).toString(), place.value(QStringLiteral("body")).toString(),
                                          place.value(QStringLiteral("name")).toString()});
                    }
                    restore();   // a failed preview leaves nothing behind
                }
            }
        }
    } catch (const KernelError &error) {
        // a refusal ends in a line [placed: ...] for programs: the person reads the text before it
        problem = QString::fromStdString(error.what());
        problem = problem.left(problem.indexOf(QLatin1String("\n[placed:")));
        try {
            restore();
        } catch (const KernelError &) {
        }
    }
    if (!problem.isEmpty()) {
        if (!places.empty()) {
            problem += words("\n(The elements it is about are red in the view.)");
        }
        problem += QLatin1Char('\n');
        if (session.chamfer) {
            problem += words("Try smaller lengths, or the other Propagation (Tangency or Minimal).");
        } else if (now.kind == NgDressSettings::Chordal && problem.contains(QLatin1String("constant angle"))) {
            problem += words("A chordal fillet needs faces that meet at a constant angle along the edge.");
        } else {
            problem += words("Try a smaller radius, or the other Propagation (Tangency or Minimal).");
        }
    }
    dress_panel_->show_note(problem.isEmpty() && session.elements.isEmpty() ? words("Click edges or faces in the view") : problem, !problem.isEmpty());
    doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), false);
    doc.viewer->set_places(places);
    dress_marks();
}

// OK: the feature stays as shown, the whole command one Undo step. False while something stands in the way.
bool NgShell::dress_accept() {
    if (dress_ == nullptr) {
        return true;
    }
    dress_apply();
    if (dress_->elements.isEmpty()) {
        dress_panel_->show_note(words("Pick the edges or the faces in the view first"), true);
        return false;
    }
    if (dress_panel_->has_fault()) {
        return false;   // what stands in the way is written in the panel, which keeps what was typed
    }
    const std::shared_ptr<NgDressSession> session = dress_;
    Doc &doc = *session->doc;
    const NgDressSettings now = dress_panel_->settings();
    end_dress_panel();
    end_checkpoint(doc, session->token, false);
    if (now.kind == NgDressSettings::Variable) {
        // the person's points and the variation stay with the design, so that Edit shows them as they were given
        doc.fillet_meta.insert(session->uid, QJsonObject{{QStringLiteral("variation"), now.cubic ? QStringLiteral("cubic") : QStringLiteral("linear")},
                                                         {QStringLiteral("mids"), session->own_points}});
    } else {
        doc.fillet_meta.remove(session->uid);
    }
    if (session->is_new) {
        doc.feature_body.insert(session->uid, session->body);   // the body the tree files it under
    }
    save_part_state(doc);   // what the program writes beside the design belongs to the feature's Undo step
    const QString name = session->chamfer ? QStringLiteral("Chamfer") : QStringLiteral("Fillet");
    merge_steps(doc, session->depth, (session->is_new ? QStringLiteral("Add ") : QStringLiteral("Edit ")) + name);
    refresh_document(doc, false);
    activate_workbench(&doc);
    hint_->setText(session->chamfer ? (session->is_new ? words("Chamfer added") : words("Chamfer edited"))
                                    : words("Edge Fillet") + (session->is_new ? words(" added") : words(" edited")));
    return true;
}

NgShell::Doc *NgShell::dress_doc() const {
    return dress_ != nullptr ? dress_->doc : nullptr;
}

// The panel goes; what it did stays or goes is the caller's to say.
void NgShell::end_dress_panel() {
    disconnect(dress_->picked);
    Doc *doc = dress_->doc;
    dress_.reset();
    dress_dock_->hide();
    if (std::find(docs_.begin(), docs_.end(), doc) != docs_.end() && doc->viewer != nullptr) {
        doc->viewer->set_chain_picking(false);
        doc->viewer->set_places({});
        doc->viewer->set_measure_marks({});
        doc->viewer->drop_picks();
    }
}

// Cancel, and another command taking over: nothing of the command stays.
void NgShell::close_dress() {
    if (dress_ == nullptr) {
        return;
    }
    const std::shared_ptr<NgDressSession> session = dress_;
    Doc *doc = session->doc;
    end_dress_panel();
    if (std::find(docs_.begin(), docs_.end(), doc) == docs_.end()) {
        return;
    }
    end_checkpoint(*doc, session->token, true);
    refresh_document(*doc, false);
}

// The window tests pick by name, as a click in the view does.
void NgShell::dress_pick(const QString &body, const QString &name, bool edge) {
    if (dress_ == nullptr) {
        return;
    }
    dress_->body = body;
    dress_->elements.append({name, edge, false, {}});
    dress_panel_->show_elements(labels_of(*dress_));
    dress_apply();
}

void NgShell::dress_edit(const QString &uid) {
    if (Doc *doc = active_doc(); doc != nullptr) {
        open_dress_panel(*doc, uid, NgDressSettings::Constant);
    }
}

} // namespace cadcat
