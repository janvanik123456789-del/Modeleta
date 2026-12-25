// Constraint check of an assembly (Degrees of freedom), in a panel on the right: the components that can still move and how many
// freedoms they have left. The chosen one gets the manipulator with only the arrows and rings it can really follow.
#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgLog.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>

#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

QString say(const char *source) { return QCoreApplication::translate("cadcat", source); }

QJsonObject ask(NgDocument &document, const QJsonObject &query) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(
        document.query(QString::fromUtf8(QJsonDocument(query).toJson(QJsonDocument::Compact)).toStdString()))).object();
}

gp_Trsf trsf_of(const QJsonArray &rows) {
    gp_Trsf out;
    if (rows.size() >= 3) {
        const auto at = [&rows](int r, int c) { return rows.at(r).toArray().at(c).toDouble(); };
        out.SetValues(at(0, 0), at(0, 1), at(0, 2), at(0, 3), at(1, 0), at(1, 1), at(1, 2), at(1, 3), at(2, 0), at(2, 1), at(2, 2), at(2, 3));
    }
    return out;
}

QJsonArray rows_of(const gp_Trsf &t) {
    QJsonArray rows;
    for (int r = 1; r <= 3; ++r) {
        rows.append(QJsonArray{t.Value(r, 1), t.Value(r, 2), t.Value(r, 3), t.Value(r, 4)});
    }
    return rows;
}

// A small motion: the turn (scaled by the component's size, so that it compares with a shift) and the shift of its middle.
struct Twist {
    gp_Vec turn, shift;
    void take(const Twist &o, double k) {
        turn -= o.turn * k;
        shift -= o.shift * k;
    }
};

// The freedoms the component has, out of the free motions the solver reports.
struct Freedoms {
    std::vector<gp_Vec> shifts;                                  // unit directions it can slide along
    std::vector<gp_Vec> turns;                                   // unit axis directions it can turn about
    std::vector<gp_Pnt> axes;                                    // a point of each of those axes, the nearest to its middle
};

gp_Vec unit_of(gp_Vec v) {
    v.Normalize();
    return v;
}

Freedoms freedoms(const QJsonObject &dof, const gp_Pnt &middle, double reach) {
    const auto at = [](const QJsonArray &a, int i) { return a.at(i).toDouble(); };
    const QJsonArray c = dof.value(QStringLiteral("centre")).toArray();
    const gp_Pnt centre(at(c, 0), at(c, 1), at(c, 2));
    std::vector<Twist> basis;
    for (const QJsonValue &value : dof.value(QStringLiteral("free")).toArray()) {
        const QJsonArray m = value.toArray();
        const gp_Vec shift(at(m, 0), at(m, 1), at(m, 2)), omega(at(m, 3), at(m, 4), at(m, 5));
        basis.push_back({omega * reach, shift + omega.Crossed(gp_Vec(centre, middle))});
    }
    // Elimination on the turning part: what has no turn left is a slide, the others are turns about an axis.
    Freedoms out;
    std::vector<Twist> turning;
    while (!basis.empty()) {
        const auto most = std::max_element(basis.begin(), basis.end(), [](const Twist &a, const Twist &b) {
            return a.turn.SquareMagnitude() < b.turn.SquareMagnitude();
        });
        if (most->turn.Magnitude() < 1e-4 * most->shift.Magnitude() + 1e-9) {
            break;
        }
        const Twist pivot = *most;
        basis.erase(most);
        for (Twist &other : basis) {
            other.take(pivot, other.turn.Dot(pivot.turn) / pivot.turn.SquareMagnitude());
        }
        turning.push_back(pivot);
    }
    for (const Twist &slide : basis) {
        gp_Vec way = slide.shift;
        for (const gp_Vec &known : out.shifts) {
            way -= known * way.Dot(known);
        }
        if (way.Magnitude() > 1e-6) {
            out.shifts.push_back(unit_of(way));
        }
    }
    for (const Twist &turn : turning) {
        gp_Vec shift = turn.shift;
        for (const gp_Vec &known : out.shifts) {
            shift -= known * shift.Dot(known);
        }
        const gp_Vec omega = turn.turn / reach;
        out.turns.push_back(unit_of(omega));
        out.axes.push_back(middle.Translated(omega.Crossed(shift) / omega.SquareMagnitude()));
    }
    return out;
}

// The manipulator's frame and which of its arrows and rings stay, for these freedoms.
NgViewer::MoveLimit limit_of(const Freedoms &f, const gp_Pnt &middle) {
    gp_Vec main = !f.turns.empty() ? f.turns.front() : (!f.shifts.empty() ? f.shifts.front() : gp_Vec(0, 0, 1));
    // Where a freedom lies along a world axis the handles stay parallel to the world.
    gp_Vec side;
    std::vector<gp_Vec> others = f.shifts;
    others.insert(others.end(), f.turns.begin(), f.turns.end());
    others.insert(others.end(), {gp_Vec(1, 0, 0), gp_Vec(0, 1, 0), gp_Vec(0, 0, 1)});
    for (const gp_Vec &v : others) {
        const gp_Vec across = v - main * v.Dot(main);
        if (across.Magnitude() > 0.5) {
            side = unit_of(across);
            break;
        }
    }
    NgViewer::MoveLimit limit;
    limit.frame = gp_Ax2(f.axes.size() == 1 ? f.axes.front() : middle, gp_Dir(main), gp_Dir(side));
    const gp_Vec frame_axes[3] = {gp_Vec(limit.frame.XDirection()), gp_Vec(limit.frame.YDirection()), gp_Vec(limit.frame.Direction())};
    const auto allow = [&frame_axes](const std::vector<gp_Vec> &ways, std::array<bool, 3> &parts) {
        for (int i = 0; i < 3; ++i) {
            double inside = 0;
            for (const gp_Vec &way : ways) {
                inside += std::pow(frame_axes[i].Dot(way), 2);
            }
            parts[size_t(i)] = inside > 0.98;
        }
        // a direction askew to the frame: the nearest handle stands for it, the constraints keep the motion true
        for (const gp_Vec &way : ways) {
            int nearest = 0;
            for (int i = 1; i < 3; ++i) {
                nearest = std::abs(frame_axes[i].Dot(way)) > std::abs(frame_axes[nearest].Dot(way)) ? i : nearest;
            }
            parts[size_t(nearest)] = true;
        }
    };
    allow(f.shifts, limit.arrows);
    allow(f.turns, limit.rings);
    return limit;
}

// Where the handles of this component stand and which of them it has. The move under way is ended.
NgViewer::MoveLimit limit_for(NgDocument &document, NgViewer &viewer, const QStringList &data, int count) {
    viewer.move_begin({}, QSet<QString>(data.begin() + 1, data.end()));   // gives the middle and the size
    const gp_Pnt middle = viewer.move_pivot();
    const double reach = viewer.move_reach();
    viewer.move_end();
    NgViewer::MoveLimit limit;
    if (count >= 6) {
        limit.frame = gp_Ax2(middle, gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
        limit.arrows = limit.rings = {true, true, true};
        return limit;
    }
    const QJsonObject dof = ask(document, {{QStringLiteral("query"), QStringLiteral("joint_dof")}, {QStringLiteral("occurrence"), data.first()}});
    return limit_of(freedoms(dof, middle, reach), middle);
}

}  // namespace

void NgShell::close_dof() {
    if (dof_dock_ == nullptr) {
        return;
    }
    if (dof_viewer_ != nullptr) {
        dof_viewer_->clear_freedom_marks();
        dof_viewer_->move_end();
        dof_viewer_->select_body(QString());
    }
    removeDockWidget(dof_dock_);
    dof_dock_->deleteLater();
    dof_dock_ = nullptr;
    dof_viewer_ = nullptr;
}

void NgShell::open_dof() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || !doc->document->is_product()) {
        return;
    }
    hold_pictures();
    close_move();
    close_constraint();   // and with it the other panels of the right side
    close_measure();
    close_appearance();
    close_insert();

    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    auto *heading = new QLabel(say(QT_TRANSLATE_NOOP("cadcat", "Degrees of Freedom")), panel);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    layout->addWidget(heading);
    auto *summary = new QLabel(panel);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *list = new QListWidget(panel);
    list->setWordWrap(true);
    list->setTextElideMode(Qt::ElideNone);
    layout->addWidget(list, 1);
    auto *all = new QCheckBox(say(QT_TRANSLATE_NOOP("cadcat", "Show all")), panel);
    layout->addWidget(all);
    auto *buttons = new QHBoxLayout;
    auto *again = new QPushButton(say(QT_TRANSLATE_NOOP("cadcat", "Check Again")), panel);
    auto *close = new QPushButton(say(QT_TRANSLATE_NOOP("cadcat", "Close")), panel);
    buttons->addWidget(again);
    buttons->addWidget(close);
    layout->addLayout(buttons);
    panel->setMinimumWidth(230);

    dof_dock_ = new QDockWidget(this);
    dof_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    dof_dock_->setTitleBarWidget(new QWidget(dof_dock_));
    dof_dock_->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, dof_dock_);
    NgViewer *viewer = doc->viewer;
    dof_viewer_ = viewer;

    // The rows: one for every component, or rigid group, that can still move.
    const auto fill = [doc, viewer, summary, list] {
        const QString chosen = list->currentItem() != nullptr ? list->currentItem()->data(Qt::UserRole).toStringList().value(0) : QString();
        list->blockSignals(true);
        list->clear();
        viewer->clear_freedom_marks();
        viewer->move_end();
        int held = 0, fixed = 0;
        QStringList seen;
        try {
            const QJsonArray all = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("components")}}).value(QStringLiteral("occurrences")).toArray();
            QHash<QString, QString> names;
            QString root;
            for (const QJsonValue &value : all) {
                names.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("name")).toString());
            }
            QStringList tops;
            doc->document->top_occurrences(&root);
            for (const QString &uid : doc->document->top_occurrences()) {
                tops << uid;
            }
            for (const QString &uid : std::as_const(tops)) {
                if (seen.contains(uid)) {
                    continue;
                }
                const QJsonObject dof = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("joint_dof")}, {QStringLiteral("occurrence"), uid}});
                QStringList group, shown;
                for (const QJsonValue &each : dof.value(QStringLiteral("group")).toArray()) {
                    group << each.toString();
                    shown << QString(names.value(each.toString())).replace(QLatin1Char(':'), QLatin1Char('.'));
                }
                seen << group;
                const int count = dof.value(QStringLiteral("dof")).toInt();
                if (dof.value(QStringLiteral("grounded")).toBool()) {
                    fixed += group.size();
                } else if (count == 0) {
                    held += group.size();
                } else {
                    auto *item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(shown.join(QStringLiteral(" + ")),
                        say(QT_TRANSLATE_NOOP("cadcat", "free degrees: %1")).arg(count)), list);
                    item->setData(Qt::UserRole, QStringList{uid} + group);
                    item->setData(Qt::UserRole + 1, count);
                    if (uid == chosen) {
                        list->setCurrentItem(item);
                    }
                }
            }
            summary->setText(say(QT_TRANSLATE_NOOP("cadcat", "Can still move: %1. Fully held: %2. Fixed: %3.")).arg(list->count()).arg(held).arg(fixed));
            log_line(QStringLiteral("dof: %1 can move, %2 held, %3 fixed").arg(list->count()).arg(held).arg(fixed));
        } catch (const KernelError &error) {
            summary->setText(QString::fromStdString(error.what()));
        }
        list->blockSignals(false);
    };

    const auto show = [this, doc, viewer, list, all] {
        viewer->clear_freedom_marks();
        viewer->move_end();
        viewer->select_body(QString());
        try {
            if (all->isChecked()) {
                std::vector<NgViewer::MoveLimit> limits;
                for (int row = 0; row < list->count(); ++row) {
                    const QListWidgetItem *item = list->item(row);
                    limits.push_back(limit_for(*doc->document, *viewer, item->data(Qt::UserRole).toStringList(), item->data(Qt::UserRole + 1).toInt()));
                }
                viewer->show_freedom_marks(limits);
                log_line(QStringLiteral("dof: handles of %1 component(s) shown").arg(limits.size()));
                return;
            }
            const QListWidgetItem *item = list->currentItem();
            if (item == nullptr) {
                return;
            }
            const QStringList data = item->data(Qt::UserRole).toStringList();
            const NgViewer::MoveLimit limit = limit_for(*doc->document, *viewer, data, item->data(Qt::UserRole + 1).toInt());
            viewer->move_begin({}, QSet<QString>(data.begin() + 1, data.end()), &limit);
            log_line(QStringLiteral("dof: %1: arrows %2%3%4, rings %5%6%7").arg(data.first())
                         .arg(limit.arrows[0]).arg(limit.arrows[1]).arg(limit.arrows[2])
                         .arg(limit.rings[0]).arg(limit.rings[1]).arg(limit.rings[2]));
        } catch (const KernelError &error) {
            hint_->setText(QString::fromStdString(error.what()));
        }
    };
    // Choosing one row turns "all" off.
    const auto one = [all, show] {
        if (all->isChecked()) {
            all->setChecked(false);   // shows the chosen one
        } else {
            show();
        }
    };
    connect(list, &QListWidget::itemClicked, panel, one);
    connect(list, &QListWidget::currentItemChanged, panel, [all, show] {
        if (!all->isChecked()) {
            show();
        }
    });
    connect(all, &QCheckBox::toggled, panel, show);

    const auto run = [fill, show] {
        fill();
        show();
    };

    // A released handle moves the component (and its rigid group) by exactly what the handle did: only free handles stand there.
    connect(viewer, &NgViewer::move_released, panel, [this, doc, viewer, list, run, panel](const gp_Trsf &delta) {
        QListWidgetItem *item = list->currentItem();
        // a closed panel stays alive until the event loop takes it: it must not answer any more
        if (item == nullptr || dof_viewer_ != viewer || dof_dock_ == nullptr || dof_dock_->widget() != panel) {
            return;
        }
        const QStringList group = item->data(Qt::UserRole).toStringList().mid(1);
        // not from inside the viewer's own mouse event: the redisplay takes the handles away
        QTimer::singleShot(0, list, [this, doc, viewer, group, delta, run] {
            try {
                const auto command = [doc](const QJsonObject &c) {
                    doc->document->command(QJsonDocument(c).toJson(QJsonDocument::Compact).toStdString());
                };
                const auto depth = [doc] {
                    return ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("document")}}).value(QStringLiteral("undo_depth")).toInt();
                };
                const int before = depth();
                const QJsonArray all = ask(*doc->document, {{QStringLiteral("query"), QStringLiteral("components")}}).value(QStringLiteral("occurrences")).toArray();
                for (const QJsonValue &value : all) {
                    const QString uid = value.toObject().value(QStringLiteral("uid")).toString();
                    if (group.contains(uid)) {
                        command({{QStringLiteral("cmd"), QStringLiteral("set_occurrence_transform")}, {QStringLiteral("occurrence"), uid},
                                 {QStringLiteral("transform"), rows_of(delta * trsf_of(value.toObject().value(QStringLiteral("transform")).toArray()))}});
                    }
                }
                if (depth() > before + 1) {
                    command({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before}, {QStringLiteral("label"), QStringLiteral("Move")}});
                }
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
            viewer->move_end();
            refresh_document(*doc, false);
            keep_session(*doc);
            update_titles();
            run();
        });
    });
    connect(again, &QPushButton::clicked, panel, run);
    connect(close, &QPushButton::clicked, this, [this] { close_dof(); });
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), panel), &QShortcut::activated, this, [this] { close_dof(); });
    run();
}

}  // namespace cadcat
