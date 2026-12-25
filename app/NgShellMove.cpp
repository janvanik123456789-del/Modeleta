// SPDX-License-Identifier: MIT
//
// Move (NgMovePanel.hpp), after Mitcad's Move/Copy without the copy: copying is the tree's (Copy, Paste Special). Only what has free degrees of freedom moves: in a part the
// bodies that no modelling made (imported ones and copies), in an assembly its components that are not fixed; a component
// held by joints or constraints is dragged within what they leave free.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgLog.hpp"
#include "NgMovePanel.hpp"
#include "NgPartSettings.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDockWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QLabel>
#include <QMenu>
#include <QTimer>

#include <BRep_Tool.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Circ.hxx>
#include <gp_Lin.hxx>
#include <gp_Vec.hxx>

namespace cadcat {

namespace {

QString say(const char *source) { return QCoreApplication::translate("cadcat", source); }

QJsonDocument ask(NgDocument &document, const QJsonObject &query) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(
        document.query(QString::fromUtf8(QJsonDocument(query).toJson(QJsonDocument::Compact)).toStdString())));
}

QJsonArray point_row(const gp_Pnt &p) { return QJsonArray{p.X(), p.Y(), p.Z()}; }

gp_Trsf trsf_of(const QJsonArray &rows) {
    gp_Trsf out;
    if (rows.size() >= 3) {
        const auto at = [&rows](int r, int c) { return rows.at(r).toArray().at(c).toDouble(); };
        out.SetValues(at(0, 0), at(0, 1), at(0, 2), at(0, 3), at(1, 0), at(1, 1), at(1, 2), at(1, 3), at(2, 0), at(2, 1), at(2, 2), at(2, 3));
    }
    return out;
}

// A body's placement as the kernel writes it: {"linear": rows, "translation": [x, y, z]}; none: where its data puts it.
gp_Trsf placement_of(const QJsonObject &placement) {
    gp_Trsf out;
    const QJsonArray linear = placement.value(QStringLiteral("linear")).toArray();
    const QJsonArray translation = placement.value(QStringLiteral("translation")).toArray();
    if (linear.size() == 3 && translation.size() == 3) {
        const auto at = [&linear](int r, int c) { return linear.at(r).toArray().at(c).toDouble(); };
        out.SetValues(at(0, 0), at(0, 1), at(0, 2), translation.at(0).toDouble(), at(1, 0), at(1, 1), at(1, 2), translation.at(1).toDouble(),
                      at(2, 0), at(2, 1), at(2, 2), translation.at(2).toDouble());
    }
    return out;
}

QJsonObject placement_json(const gp_Trsf &motion) {
    QJsonArray linear, translation;
    for (int r = 1; r <= 3; ++r) {
        linear.append(QJsonArray{motion.Value(r, 1), motion.Value(r, 2), motion.Value(r, 3)});
        translation.append(motion.Value(r, 4));
    }
    return {{QStringLiteral("linear"), linear}, {QStringLiteral("translation"), translation}};
}

// The joint units of the assembly holding this component: whether any of them ties it, and whether it can move at all.
void held_by(NgDocument &document, const QString &uid, const QString &name, bool &constrained, bool &locked) {
    const QJsonObject joints = ask(document, {{QStringLiteral("query"), QStringLiteral("joints")}}).object();
    for (const QJsonValue &component : joints.value(QStringLiteral("dof")).toArray()) {
        for (const QJsonValue &value : component.toObject().value(QStringLiteral("units")).toArray()) {
            const QJsonObject unit = value.toObject();
            bool holds = false;
            for (const QJsonValue &occurrence : unit.value(QStringLiteral("occurrences")).toArray()) {
                holds = holds || occurrence.toString() == uid;
            }
            for (const QJsonValue &each : unit.value(QStringLiteral("names")).toArray()) {
                holds = holds || each.toString() == name;
            }
            if (!holds || unit.value(QStringLiteral("joints")).toArray().isEmpty()) {
                continue;
            }
            constrained = true;
            locked = locked || unit.value(QStringLiteral("grounded")).toBool() || unit.value(QStringLiteral("dof")).toInt(1) == 0;
        }
    }
}

}  // namespace

void NgShell::delete_components(Doc &doc, const QStringList &occurrences) {
    if (occurrences.isEmpty()) {
        return;
    }
    try {
        QStringList names;
        const QJsonObject components = ask(*doc.document, {{QStringLiteral("query"), QStringLiteral("components")}}).object();
        for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
            if (occurrences.contains(value.toObject().value(QStringLiteral("uid")).toString())) {
                names << value.toObject().value(QStringLiteral("name")).toString();
            }
        }
        if (NgPartSettings::load().confirm_delete
            && QMessageBox::question(this, say("Delete"), say("Delete %1?").arg(names.join(QStringLiteral(", ")))) != QMessageBox::Yes) {
            return;
        }
        const auto depth = [&doc] {
            return ask(*doc.document, {{QStringLiteral("query"), QStringLiteral("document")}}).object().value(QStringLiteral("undo_depth")).toInt();
        };
        const auto run = [&doc](const QJsonObject &command) {
            doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        };
        close_move();
        const int before = depth();
        QString base;
        doc.document->top_occurrences(&base);
        for (const QString &uid : occurrences) {
            run({{QStringLiteral("cmd"), QStringLiteral("delete_occurrence")}, {QStringLiteral("occurrence"), uid}});
        }
        const QString next = occurrences.contains(base) ? doc.document->fix_base() : QString();
        if (depth() > before + 1) {
            run({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before}, {QStringLiteral("label"), QStringLiteral("Delete")}});
        }
        doc.viewer->drop_picks();
        doc.sel_uid.clear();
        doc.sel_kind.clear();
        refresh_document(doc, false);
        rebuild_tree(doc);
        activate_workbench(&doc);
        update_titles();
        if (!next.isEmpty()) {
            hint_->setText(say("The base was deleted: %1 is fixed in its place").arg(next));
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    keep_session(doc);
}

void NgShell::hold_pictures() {
    for (Doc *doc : docs_) {
        if (doc->viewer != nullptr) {
            doc->viewer->hold_picture();
        }
    }
}

void NgShell::open_move() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        hint_->setText(say("Move: open a part or an assembly first"));
        return;
    }
    hold_pictures();
    close_measure();
    close_appearance();
    close_insert();
    close_constraint();   // the other panels of the right side go with it
    if (move_dock_ == nullptr) {
        move_panel_ = new NgMovePanel(this);
        move_dock_ = new QDockWidget(this);
        move_dock_->setObjectName(QStringLiteral("move_panel"));
        move_dock_->setTitleBarWidget(new QWidget(move_dock_));
        move_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        move_dock_->setWidget(move_panel_);
        addDockWidget(Qt::RightDockWidgetArea, move_dock_);
        connect(move_panel_, &NgMovePanel::changed, this, [this] { move_preview(); });
        connect(move_panel_, &NgMovePanel::type_changed, this, [this] {
            move_preview();
            if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
                doc->viewer->move_handles(move_panel_->type() == NgMovePanel::Type::Free);
            }
        });
        connect(move_panel_, &NgMovePanel::accepted, this, [this] { move_commit(); });
        connect(move_panel_, &NgMovePanel::asking, this, [this](bool on) {
            if (move_viewer_ != nullptr) {
                move_viewer_->set_point_first(on);
            }
        });
        connect(move_panel_, &NgMovePanel::rejected, this, [this] { close_move(); });
    }
    NgViewer *viewer = doc->viewer;
    if (!viewer->property("move_wired").toBool()) {
        viewer->setProperty("move_wired", true);
        const auto mine = [this, viewer] { return move_viewer_ == viewer && move_dock_->isVisible(); };
        connect(viewer, &NgViewer::move_dragged, this, [this, mine](const gp_Trsf &delta) {
            if (mine()) {
                move_drag(delta, false);
            }
        });
        connect(viewer, &NgViewer::move_released, this, [this, mine](const gp_Trsf &delta) {
            if (mine()) {
                move_drag(delta, true);
            }
        });
        connect(viewer, &NgViewer::move_cancelled, this, [this, mine] {
            if (mine() && !move_refreshing_) {
                close_move();
            }
        });
    }
    move_viewer_ = viewer;
    move_bodies_.clear();
    move_tops_.clear();
    move_total_ = gp_Trsf();   // the last move is history, and so is a point that was being asked for
    move_panel_->reset(gp_Pnt());
    move_panel_->show_objects({}, say("Pick what moves, in the view or in the tree"));
    move_dock_->show();
    move_retarget();
}

// The tree's way into Move. Grey: a modelled body, a fixed or fully constrained component, a part inside a sub-assembly.
void NgShell::add_move_entry(QMenu &menu, Doc &doc, const QString &kind, const QString &uid) {
    const bool assembly = doc.document->is_product();
    bool free = false;
    try {
        if (assembly) {
            const QJsonObject components = ask(*doc.document, {{QStringLiteral("query"), QStringLiteral("components")}}).object();
            for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
                const QJsonObject occurrence = value.toObject();
                if (kind != QLatin1String("occurrence") || occurrence.value(QStringLiteral("uid")).toString() != uid) {
                    continue;
                }
                bool locked = occurrence.value(QStringLiteral("grounded")).toBool();
                bool tied = false;
                held_by(*doc.document, uid, occurrence.value(QStringLiteral("name")).toString(), tied, locked);
                free = !locked;
            }
        } else if (!uid.isEmpty() && !doc.empty_bodies.contains(uid)) {
            const QJsonObject made = ask(*doc.document, {{QStringLiteral("query"), QStringLiteral("feature")},
                                                         {QStringLiteral("uid"), uid.section(QLatin1Char('.'), 0, 0)}}).object();
            free = made.value(QStringLiteral("type")).toString() == QLatin1String("base");
        }
    } catch (const KernelError &) {
        free = false;   // a row the kernel knows nothing about does not move
    }
    QAction *action = menu.addAction(say("Move..."), this, [this, &doc, assembly, uid] {
        open_move();
        if (move_viewer_ == nullptr || move_viewer_ != doc.viewer) {
            return;
        }
        doc.viewer->drop_picks();
        if (assembly) {
            doc.viewer->select_body(QString());
            doc.sel_kind = QStringLiteral("occurrence");
            doc.sel_uid = uid;
        } else {
            doc.viewer->light_many({uid}, {});
        }
        move_retarget();
    });
    action->setEnabled(free);
}

void NgShell::close_move() {
    if (move_dock_ == nullptr || !move_dock_->isVisible()) {
        return;
    }
    hold_pictures();
    move_dock_->hide();
    if (move_viewer_ != nullptr) {
        move_viewer_->set_point_first(false);
    }
    for (Doc *doc : docs_) {
        if (doc->viewer != nullptr) {
            doc->viewer->move_end();
        }
    }
    if (move_viewer_ != nullptr) {
        // The move is over: nothing stays chosen, or the moved body would stand there in the colour of the selection.
        move_viewer_->select_body(QString());
        move_viewer_->drop_picks();
    }
    move_viewer_ = nullptr;
}

// What the selection stands for, put under the handles. While nothing has been moved yet, the selection may change.
void NgShell::move_retarget() {
    if (move_dock_ == nullptr || !move_dock_->isVisible()) {
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || doc->viewer != move_viewer_) {
        close_move();   // another document is in front
        return;
    }
    NgViewer *viewer = doc->viewer;
    if (move_panel_->armed() != NgMovePanel::Pick::None) {
        move_take_pick(*doc);
        return;
    }
    if (move_total_.Form() != gp_Identity) {
        return;   // a move under way keeps its objects
    }
    const bool assembly = doc->document->is_product();
    QSet<QString> bodies, tops;
    for (const NgViewer::PickedName &pick : viewer->picked_names()) {
        bodies.insert(pick.body);
        if (!pick.path.isEmpty()) {
            tops.insert(pick.path.section(QLatin1Char('/'), 0, 0));
        }
    }
    if (bodies.isEmpty()) {
        for (const QString &selected : viewer->selected_bodies()) {
            if (!selected.startsWith(QLatin1String("construct:")) && !selected.startsWith(QLatin1String("datum:"))) {
                bodies.insert(selected);
                tops += viewer->tops_of_body(selected);
            }
        }
    }
    if (doc->sel_kind == QLatin1String("occurrence") && !doc->sel_uid.isEmpty() && viewer->picked_names().empty()) {
        tops = {doc->sel_uid.section(QLatin1Char('/'), 0, 0)};
    }
    if (bodies.isEmpty() && tops.isEmpty()) {
        if (move_bodies_.isEmpty() && move_tops_.isEmpty()) {
            viewer->move_end();
            move_panel_->reset(gp_Pnt());
            move_panel_->show_objects({}, say("Pick what moves, in the view or in the tree"));
        }
        return;   // a click beside keeps what was chosen
    }
    if ((!move_bodies_.isEmpty() && !assembly && QSet<QString>(move_bodies_.begin(), move_bodies_.end()) == bodies)
        || (!move_tops_.isEmpty() && assembly && QSet<QString>(move_tops_.begin(), move_tops_.end()) == tops)) {
        return;   // the same choice again: what is typed stays
    }
    QStringList names;
    QString note;
    bool constrained = false;
    move_bodies_.clear();
    move_tops_.clear();
    try {
        if (assembly) {
            const QJsonObject components = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("components")}}).object();
            for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
                const QJsonObject occurrence = value.toObject();
                const QString uid = occurrence.value(QStringLiteral("uid")).toString();
                if (!tops.contains(uid)) {
                    continue;
                }
                const QString name = occurrence.value(QStringLiteral("name")).toString();
                bool locked = occurrence.value(QStringLiteral("grounded")).toBool();
                bool tied = false;
                held_by(*doc->document, uid, name, tied, locked);
                if (locked) {
                    note = say("%1 is fixed: it has no free degree of freedom").arg(name);
                    continue;
                }
                constrained = constrained || tied;
                names << name;
                move_tops_ << uid;
            }
            // A rigid group moves whole: its other members come along, and one that is fixed holds them all.
            const QJsonArray groups = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("joints")}}).object().value(QStringLiteral("rigid_groups")).toArray();
            for (const QJsonValue &group_value : groups) {
                QStringList members;
                for (const QJsonValue &member : group_value.toObject().value(QStringLiteral("occurrences")).toArray()) {
                    members << member.toString();
                }
                if (!group_value.toObject().value(QStringLiteral("active")).toBool(true)
                    || std::none_of(members.cbegin(), members.cend(), [this](const QString &m) { return move_tops_.contains(m); })) {
                    continue;
                }
                for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
                    const QJsonObject other = value.toObject();
                    const QString uid = other.value(QStringLiteral("uid")).toString();
                    if (!members.contains(uid) || move_tops_.contains(uid)) {
                        continue;
                    }
                    if (other.value(QStringLiteral("grounded")).toBool()) {
                        note = say("%1 is fixed: it has no free degree of freedom").arg(other.value(QStringLiteral("name")).toString());
                        move_tops_.clear();
                        names.clear();
                        break;
                    }
                    move_tops_ << uid;
                    names << other.value(QStringLiteral("name")).toString();
                }
            }
            if (constrained && move_tops_.size() > 1) {
                note = say("A constrained component moves alone");
                names = names.mid(0, 1);
                move_tops_ = move_tops_.mid(0, 1);
            }
        } else {
            QStringList sorted = bodies.values();
            sorted.sort();
            for (const QString &body : sorted) {
                const QString feature = body.section(QLatin1Char('.'), 0, 0);
                const QJsonObject made = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("feature")}, {QStringLiteral("uid"), feature}}).object();
                const QString type = made.value(QStringLiteral("type")).toString();
                if (type != QLatin1String("base")) {
                    note = say("%1 is driven by the model: only imported and copied bodies move").arg(viewer->body_name(body));
                    continue;
                }
                names << viewer->body_name(body);
                move_bodies_ << body;
            }
        }
    } catch (const KernelError &error) {
        note = QString::fromStdString(error.what());
    }
    if (constrained) {
        note = say("Held by constraints: drag the handles, it moves as far as they let it");
    }
    move_constrained_ = constrained;
    viewer->move_begin(QSet<QString>(move_bodies_.begin(), move_bodies_.end()), QSet<QString>(move_tops_.begin(), move_tops_.end()));
    move_total_ = gp_Trsf();
    move_base_ = gp_Trsf();
    move_panel_->reset(viewer->move_pivot());
    move_panel_->set_constrained(constrained);
    move_panel_->show_objects(names, note);
    log_line(QStringLiteral("move: %1 object(s)%2").arg(names.size()).arg(constrained ? QStringLiteral(", constrained") : QString()));
}

// A point or an axis picked for the move types that ask for one.
void NgShell::move_take_pick(Doc &doc) {
    const std::vector<TopoDS_Shape> picked = doc.viewer->picked_shapes();
    if (picked.empty()) {
        return;
    }
    const TopoDS_Shape shape = picked.back();
    doc.viewer->drop_picks();   // one click gives one point or axis, however often the selection is announced
    const bool axis = move_panel_->armed() == NgMovePanel::Pick::Axis;
    if (shape.ShapeType() == TopAbs_VERTEX && !axis) {
        move_panel_->take_point(BRep_Tool::Pnt(TopoDS::Vertex(shape)), say("vertex"));
    } else if (shape.ShapeType() == TopAbs_EDGE) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Circle) {
            if (axis) {
                move_panel_->take_axis(curve.Circle().Axis(), say("axis of a circle"));
            } else {
                move_panel_->take_point(curve.Circle().Location(), say("centre of a circle"));
            }
        } else if (curve.GetType() == GeomAbs_Line && axis) {
            move_panel_->take_axis(curve.Line().Position(), say("straight edge"));
        }
    }
}

void NgShell::move_preview() {
    if (move_viewer_ == nullptr || move_constrained_) {
        return;
    }
    const std::optional<gp_Trsf> motion = move_panel_->motion();
    move_total_ = motion.value_or(gp_Trsf());
    move_base_ = move_total_;
    move_viewer_->move_place(move_total_);
}

// A drag of a handle: `delta` is the motion since the button went down.
void NgShell::move_drag(const gp_Trsf &delta, bool released) {
    Doc *doc = active_doc();
    if (doc == nullptr || move_viewer_ == nullptr) {
        return;
    }
    if (!move_constrained_) {
        move_total_ = delta * move_base_;
        move_panel_->show_motion(move_total_);
        if (released) {
            move_base_ = move_total_;
            move_viewer_->move_place(move_total_);
        }
        return;
    }
    // Held by constraints: a point of the component is pulled where the handle went; the kernel says where it can get.
    if (move_tops_.isEmpty()) {
        return;
    }
    gp_Pnt point = move_viewer_->move_pivot();
    const gp_XYZ turned_axis(delta.Value(3, 2) - delta.Value(2, 3), delta.Value(1, 3) - delta.Value(3, 1), delta.Value(2, 1) - delta.Value(1, 2));
    if (turned_axis.Modulus() > 1e-9) {
        // A turn: the pulled point stands off the axis, or it would not notice.
        gp_Vec side = gp_Vec(turned_axis).Crossed(gp_Vec(0, 0, 1));
        if (side.Magnitude() < 1e-9) {
            side = gp_Vec(turned_axis).Crossed(gp_Vec(1, 0, 0));
        }
        side.Normalize();
        point.Translate(side * move_viewer_->move_reach());
    }
    const gp_Pnt target = point.Transformed(delta);
    const QJsonObject drag{{QStringLiteral("occurrence"), move_tops_.first()}, {QStringLiteral("point"), point_row(point)},
                           {QStringLiteral("target"), point_row(target)}};
    try {
        if (released) {
            QJsonObject command = drag;
            command.insert(QStringLiteral("cmd"), QStringLiteral("drag_occurrence"));
            doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
            const QStringList tops = move_tops_;
            move_refreshing_ = true;   // the redisplay is the drag's own
            refresh_document(*doc, false);
            move_refreshing_ = false;
            move_viewer_->move_begin({}, QSet<QString>(tops.begin(), tops.end()));
            keep_session(*doc);
            update_titles();
            return;
        }
        QJsonObject query = drag;
        query.insert(QStringLiteral("query"), QStringLiteral("joint_drag"));
        const QJsonObject answer = ask(*doc->document, query).object();
        const QJsonObject components = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("components")}}).object();
        QHash<QString, gp_Trsf> now;
        for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
            now.insert(value.toObject().value(QStringLiteral("uid")).toString(), trsf_of(value.toObject().value(QStringLiteral("transform")).toArray()));
        }
        QHash<QString, gp_Trsf> moves;
        for (const QJsonValue &value : answer.value(QStringLiteral("placements")).toArray()) {
            const QJsonObject placement = value.toObject();
            const QString uid = placement.value(QStringLiteral("occurrence")).toString();
            moves.insert(uid, trsf_of(placement.value(QStringLiteral("transform")).toArray()) * now.value(uid).Inverted());
        }
        move_viewer_->move_place_each(moves);
    } catch (const KernelError &error) {
        hint_->setText(QString::fromStdString(error.what()));
    }
}

void NgShell::move_commit() {
    Doc *doc = active_doc();
    if (doc == nullptr || move_viewer_ == nullptr || doc->viewer != move_viewer_) {
        close_move();
        return;
    }
    const bool assembly = doc->document->is_product();
    const std::optional<gp_Trsf> motion = move_panel_->motion();
    // A drag of constrained components is in the design already; a move of nothing is nothing to write.
    if (move_constrained_ || !motion || move_total_.Form() == gp_Identity || (move_bodies_.isEmpty() && move_tops_.isEmpty())) {
        close_move();
        return;
    }
    // A free move leaves no step in the tree: a component takes its new placement, an imported body its own.
    const gp_Trsf by = move_total_;
    const QStringList tops = move_tops_, bodies = move_bodies_;
    close_move();
    try {
        const auto run = [doc](const QJsonObject &command) {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            if (const QString error = answer.value(QStringLiteral("error")).toString(); !error.isEmpty()) {
                throw KernelError(error.toStdString());
            }
        };
        const auto depth = [doc] {
            return ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("document")}}).object().value(QStringLiteral("undo_depth")).toInt();
        };
        const int before = depth();
        if (assembly) {
            const QJsonObject components = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("components")}}).object();
            for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
                const QJsonObject occurrence = value.toObject();
                const QString uid = occurrence.value(QStringLiteral("uid")).toString();
                if (tops.contains(uid)) {
                    run({{QStringLiteral("cmd"), QStringLiteral("set_occurrence_transform")}, {QStringLiteral("occurrence"), uid},
                         {QStringLiteral("transform"), matrix_rows(by * trsf_of(occurrence.value(QStringLiteral("transform")).toArray()))}});
                }
            }
        } else {
            QHash<QString, QList<int>> chosen;   // the features that made the bodies, and the bodies' numbers in them
            for (const QString &body : bodies) {
                chosen[body.section(QLatin1Char('.'), 0, 0)] << body.section(QStringLiteral(".b"), 1).toInt();
            }
            for (auto it = chosen.cbegin(); it != chosen.cend(); ++it) {
                QJsonObject def = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("feature")}, {QStringLiteral("uid"), it.key()}})
                                      .object().value(QStringLiteral("def")).toObject();
                QJsonArray rows = def.value(QStringLiteral("bodies")).toArray();
                for (int i = 0; i < rows.size(); ++i) {
                    QJsonObject row = rows.at(i).toObject();
                    if (!it.value().contains(row.value(QStringLiteral("number")).toInt(i))) {
                        continue;
                    }
                    const gp_Trsf at = by * placement_of(row.value(QStringLiteral("placement")).toObject());
                    row.insert(QStringLiteral("placement"), placement_json(at));
                    rows.replace(i, row);
                }
                def.insert(QStringLiteral("bodies"), rows);
                run({{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), it.key()}, {QStringLiteral("def"), def}});
            }
        }
        if (depth() > before + 1) {
            run({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before}, {QStringLiteral("label"), QStringLiteral("Move")}});
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    doc->viewer->select_body(QString());
    keep_session(*doc);
    update_titles();
}

}  // namespace cadcat
