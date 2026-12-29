// SPDX-License-Identifier: MIT

// The diagnostics a CADCAT_DEBUG_* variable starts (see NgShell.hpp): hand-driven checks that write the log and, for some, a
// picture of the window. They are members of NgShell, kept here so that NgShell.cpp holds the application itself.
#include "NgShell.hpp"
#include "NgShellRoles.hpp"
#include "NgAppearancePanel.hpp"
#include "NgMovePanel.hpp"

#include "NgDialogPlace.hpp"
#include "NgDrawingStage.hpp"
#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgFilePoints.hpp"
#include "NgLog.hpp"
#include "MeasurePanel.hpp"
#include "Analysis.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgIcons.hpp"
#include "NgMeasure.hpp"
#include "NgInertia.hpp"
#include "NgSaveManagement.hpp"
#include "NgOptionsDialog.hpp"
#include "NgGeneralSettings.hpp"
#include "NgPartSettings.hpp"
#include "NgTreeSettings.hpp"
#include "NgSketcherSettings.hpp"
#include "NgPadDialog.hpp"
#include "NgPropertiesDialog.hpp"
#include "NgSketcher.hpp"
#include "NgViewer.hpp"
#include "NgWorkbench.hpp"

#include <set>
#include <QCoreApplication>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QDialog>
#include <QColorDialog>
#include <QComboBox>
#include <QGridLayout>
#include <QWidgetAction>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QDockWidget>
#include <math_Matrix.hxx>
#include <math_Jacobi.hxx>
#include <QScreen>
#include <QFileInfo>
#include <QFont>
#include <QKeyEvent>
#include <QFormLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QCheckBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStandardPaths>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QCloseEvent>
#include <QSet>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include <QRadioButton>
#include <QStackedWidget>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <mitcad/geometry/shape.hpp>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>
#include <QVBoxLayout>
#include <QVariant>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <functional>
#include <array>
#include <memory>
#include <initializer_list>

namespace cadcat {

namespace {

// The command as the text NgDocument takes (the same helper as in NgShell.cpp).
QString command_json(const QJsonObject &command) {
    return QString::fromUtf8(QJsonDocument(command).toJson(QJsonDocument::Compact));
}

} // namespace

// Diagnostics (CADCAT_DEBUG_MEASURE=<log>): opens Measure Between and picks the first two bodies as the tree would.
void NgShell::debug_measure() {
    static bool once = false;   // a file the check opens schedules the check again: it runs for the first one only
    if (once) {
        return;
    }
    once = true;
    Doc *doc = active_doc();
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_MEASURE"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    if (doc == nullptr) {
        say(QStringLiteral("no document"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_CLICKS")) {
        // A check: the Measure tool, and clicks at points of the model ("x,y,z;x,y,z"); what got picked and measured is said.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        open_measure();   // Modeleta's Measure panel
        pause(1000);
        for (const QString &text : qEnvironmentVariable("MODELETA_DEBUG_CLICKS").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            if (text == QLatin1String("_")) {
                finish_plane();   // Ctrl let go, nothing clicked
                continue;
            }
            const bool ctrl = text.startsWith(QLatin1Char('^'));   // with Ctrl held: a point of a plane
            const QStringList c = text.mid(ctrl ? 1 : 0).split(QLatin1Char(','));
            if (!ctrl) {
                finish_plane();   // as Ctrl let go
            }
            const QPoint at = doc->viewer->window_of(c.value(0).toDouble(), c.value(1).toDouble(), c.value(2).toDouble());
            for (const QEvent::Type type : {QEvent::MouseMove, QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                const bool press = type == QEvent::MouseButtonPress;
                QMouseEvent event(type, at, doc->viewer->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                                  press ? Qt::LeftButton : Qt::NoButton, ctrl ? Qt::ControlModifier : Qt::NoModifier);
                QApplication::sendEvent(doc->viewer, &event);
                if (plane_timer_ != nullptr) {
                    plane_timer_->stop();   // no key is really held here
                }
                pause(300);
            }
        }
        say(QStringLiteral("picked %1").arg(doc->viewer->picked_shapes().size()));
        for (const modeleta::MeasureRow &row : measured_) {
            say(row.name + QStringLiteral(" = ") + row.value);
        }
        for (int i = 0; i < qEnvironmentVariableIntValue("MODELETA_DEBUG_ESCAPES"); ++i) {
            // As the Esc shortcut does it.
            escape_measure();
            say(QStringLiteral("esc %1: picked %2, rows %3, panel %4").arg(i + 1).arg(doc->viewer->picked_shapes().size())
                    .arg(measured_.size()).arg(measure_dock_->isVisible() ? 1 : 0));
        }
        if (qEnvironmentVariableIsSet("MODELETA_DEBUG_BOX")) {
            measure_box_on_ = true;   // as choosing in the panel's Envelope
            measure_panel_->set_around(qEnvironmentVariable("MODELETA_DEBUG_BOX") == QLatin1String("cylinder")
                                           ? modeleta::MeasurePanel::Around::Cylinder
                                       : qEnvironmentVariable("MODELETA_DEBUG_BOX") == QLatin1String("arc")
                                           ? modeleta::MeasurePanel::Around::Arc
                                           : modeleta::MeasurePanel::Around::Best);
            measure_panel_->set_around_see_through(qEnvironmentVariableIsSet("MODELETA_DEBUG_SEETHROUGH"));
            measure_box_update();
            if (qEnvironmentVariableIsSet("MODELETA_DEBUG_CLOSE")) {
                close_measure();   // nothing of the envelope may stay in the view
            }
            say(QStringLiteral("box"));
            for (const modeleta::MeasureRow &row : measured_) {
                say(row.name + QStringLiteral(" = ") + row.value);
            }
        }
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_PERF")) {
        // A large design: what a turn of the view, a look under the cursor and the tree take.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(3000);
        say(doc->viewer->debug_timing());
        QElapsedTimer watch;
        watch.start();
        doc->tree->relayout();
        const qint64 laid = watch.restart();
        doc->tree->repaint();
        const qint64 painted = watch.restart();
        QModelIndex leaf = doc->tree_model->index(0, 0);
        int rows = 1;
        std::function<void(const QModelIndex &)> count = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex child = doc->tree_model->index(r, 0, parent);
                ++rows;
                leaf = child;
                count(child);
            }
        };
        count(leaf);
        watch.restart();
        doc->tree->hover_by_data(UidRole, leaf.data(UidRole).toString());
        const qint64 hovered = watch.restart();
        doc->tree->select_row(leaf);
        const qint64 selected = watch.restart();
        say(QStringLiteral("tree: %1 rows, laid out %2 ms, painted %3 ms, hover %4 ms, select %5 ms").arg(rows).arg(laid).arg(painted).arg(hovered).arg(selected));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_LAZY")) {
        // An assembly left in one piece: a part is opened from it, then the assembly saved (MODELETA_DEBUG_SAVE_AS).
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object();
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            const QJsonObject component = value.toObject();
            if (component.value(QStringLiteral("name")).toString() == qEnvironmentVariable("MODELETA_DEBUG_LAZY")) {
                open_component_in_new_window(*doc, component.value(QStringLiteral("uid")).toString(), component.value(QStringLiteral("name")).toString(),
                                             component.value(QStringLiteral("link")).toString());
                break;
            }
        }
        pause(2000);
        say(QStringLiteral("windows: %1, assembly %2 (%3)").arg(docs_.size()).arg(doc->base_name, QString::fromStdString(doc->document->path())));
        if (active_doc() != nullptr) {
            say(QStringLiteral("active: %1").arg(QString::fromStdString(active_doc()->document->path())));
        }
        say(QStringLiteral("saved: %1").arg(save_doc(*doc, false)));
        say(QStringLiteral("files: %1").arg(QFileInfo(qEnvironmentVariable("MODELETA_DEBUG_SAVE_AS")).absoluteDir().entryList(QDir::Files).join(QLatin1String(", "))));
        for (const NgBody &body : doc->document->shown_bodies(false)) {
            say(QStringLiteral("body %1").arg(QString::fromStdString(body.name)));
        }
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_MOVE")) {
        // Move on what is open: chosen, dragged by a handle with real mouse events, typed, committed.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const QString base = qEnvironmentVariable("MODELETA_DEBUG_DUMP");
        const auto where = [&](const char *when) {
            for (const NgBody &body : doc->document->shown_bodies(false)) {
                say(QStringLiteral("%1: %2 %3 %4 at %5 %6 %7").arg(QLatin1String(when), QString::fromStdString(body.uid), QString::fromStdString(body.name),
                        QString::fromStdString(body.path))
                        .arg(body.transform[3], 0, 'f', 2).arg(body.transform[7], 0, 'f', 2).arg(body.transform[11], 0, 'f', 2));
            }
        };
        const auto shot = [&](const char *name) {
            pause(400);
            const QString stem = base + QLatin1Char('_') + QLatin1String(name);
            say(QStringLiteral("%1: pictures %2").arg(QLatin1String(name)).arg(doc->viewer->dump_to(stem + QStringLiteral(".png"))
                                                                    && move_panel_->grab().save(stem + QStringLiteral("_panel.png"))));
        };
        const auto drag = [&](const QPointF &from, const QPointF &to) {
            const auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent event(type, at, doc->viewer->mapToGlobal(at), button, buttons, Qt::NoModifier);
                QApplication::sendEvent(doc->viewer, &event);
                pause(100);
            };
            send(QEvent::MouseMove, from, Qt::NoButton, Qt::NoButton);
            send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, (from + to) / 2, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        };
        const auto steps = [&](const char *when) {
            const QJsonObject d = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})"))).object();
            say(QStringLiteral("%1: features %2, undo %3 '%4'").arg(QLatin1String(when)).arg(QString::fromUtf8(QJsonDocument(QJsonArray{d.value(QStringLiteral("features"))}).toJson(QJsonDocument::Compact)))
                    .arg(d.value(QStringLiteral("undo_depth")).toInt()).arg(d.value(QStringLiteral("undo")).toString()));
        };
        pause(2000);
        where("before");
        steps("before");
        if (qEnvironmentVariable("MODELETA_DEBUG_MOVE") == QLatin1String("nested")) {
            // A body moved in a part's own window reaches the sub-assembly and the assembly; every window has its tree.
            const auto reach = [&](const char *when) {
                for (Doc *d : docs_) {
                    const QJsonObject box = QJsonDocument::fromJson(QByteArray::fromStdString(d->document->query(R"({"query":"properties"})"))).object()
                                                .value(QStringLiteral("total")).toObject().value(QStringLiteral("bbox")).toObject();
                    say(QStringLiteral("%1: %2 size %3, tree %4").arg(QLatin1String(when), d->base_name,
                            QString::fromUtf8(QJsonDocument(box.value(QStringLiteral("size")).toArray()).toJson(QJsonDocument::Compact)))
                            .arg(d->tree->isVisible()));
                }
            };
            const QString folder = QFileInfo(QString::fromStdString(doc->document->path())).absolutePath();
            openPath(folder + QStringLiteral("/PODSESTAVA.mlasm"));
            openPath(folder + QStringLiteral("/Valec.mlpart"));
            pause(1500);
            if (auto *area = findChild<QMdiArea *>()) {
                area->tileSubWindows();
            }
            pause(800);
            reach("opened");
            Doc *part = active_doc();
            open_move();
            part->viewer->light_many({QString::fromStdString(part->document->shown_bodies(false).front().uid)}, {});
            move_retarget();
            move_panel_->findChildren<QDoubleSpinBox *>().at(0)->setValue(150);
            emit move_panel_->accepted();
            pause(1500);
            reach("moved");
            say(QStringLiteral("window: %1").arg(screen()->grabWindow(0, x(), y(), width(), height()).save(base + QStringLiteral("_nested.png"))));
            if (auto *area = findChild<QMdiArea *>()) {
                area->cascadeSubWindows();   // overlapping windows: a tree stays inside what is seen of its window
                pause(1500);
                say(QStringLiteral("cascade: %1").arg(screen()->grabWindow(0, x(), y(), width(), height()).save(base + QStringLiteral("_cascade.png"))));
            }
            undo_redo(false);   // the part's window: the move taken back reaches the assemblies too
            pause(1500);
            reach("undone");
            say(QStringLiteral("done"));
            return;
        }
        if (qEnvironmentVariable("MODELETA_DEBUG_MOVE") == QLatin1String("limits")) {
            // Every body chosen in turn: what may move and why not; a constrained one dragged by X, then by Z.
            for (const NgBody &body : doc->document->shown_bodies(false)) {
                close_move();
                open_move();
                doc->viewer->drop_picks();
                doc->viewer->light_many({QString::fromStdString(body.uid)}, {});
                move_retarget();
                QString note;
                for (const QLabel *label : move_panel_->findChildren<QLabel *>()) {
                    note = label->wordWrap() ? label->text() : note;
                }
                say(QStringLiteral("%1: objects %2%3 constrained %4 note [%5]").arg(QString::fromStdString(body.uid), move_bodies_.join(QLatin1Char(',')),
                        move_tops_.join(QLatin1Char(','))).arg(move_constrained_).arg(note));
                if (!move_constrained_) {
                    continue;
                }
                for (int axis = 0; axis < 3; axis += 2) {
                    const gp_Pnt middle = doc->viewer->move_pivot();
                    const QPointF centre = doc->viewer->move_on_screen(middle);
                    QPointF way = doc->viewer->move_on_screen(middle.Translated(axis == 0 ? gp_Vec(10, 0, 0) : gp_Vec(0, 0, 10))) - centre;
                    way /= std::hypot(way.x(), way.y());
                    drag(centre + way * 45, centre + way * 135);
                    say(QStringLiteral("dragged along %1").arg(QLatin1String(axis == 0 ? "X" : "Z")));
                    where("now");
                }
                shot("constrained");
            }
            say(QStringLiteral("done"));
            return;
        }
        if (qEnvironmentVariable("MODELETA_DEBUG_MOVE") == QLatin1String("base")) {
            // The base of an assembly: fixed after the import; its tree row releases and fixes, deleting it passes the base on.
            const std::function<void(const QJsonArray &, int)> list = [&](const QJsonArray &rows, int level) {
                for (const QJsonValue &value : rows) {
                    const QJsonObject o = value.toObject();
                    say(QStringLiteral("%1%2 %3 fixed %4").arg(QString(2 * level, QLatin1Char(' ')), o.value(QStringLiteral("uid")).toString(),
                            o.value(QStringLiteral("name")).toString()).arg(o.value(QStringLiteral("grounded")).toBool()));
                    list(o.value(QStringLiteral("children")).toArray(), level + 1);
                }
            };
            const auto state = [&](const char *when) {
                say(QLatin1String(when));
                list(QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object()
                         .value(QStringLiteral("occurrences")).toArray(), 1);
            };
            // The menu of the tree row whose text begins with `name`; `choose`: the entry taken.
            const auto menu_of = [&](const QString &name, const QString &choose) {
                std::function<QModelIndex(const QModelIndex &)> find = [&](const QModelIndex &parent) {
                    for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                        const QModelIndex index = doc->tree_model->index(r, 0, parent);
                        if (index.data(Qt::DisplayRole).toString().startsWith(name)) {
                            return index;
                        }
                        if (const QModelIndex deeper = find(index); deeper.isValid()) {
                            return deeper;
                        }
                    }
                    return QModelIndex();
                };
                const QModelIndex row = find(QModelIndex());
                if (!row.isValid()) {
                    say(QStringLiteral("no row %1").arg(name));
                    return;
                }
                doc->tree->select_row(row);
                pause(300);
                QTimer::singleShot(600, this, [&say, choose, name] {
                    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                    if (menu == nullptr) {
                        say(QStringLiteral("no menu"));
                        return;
                    }
                    QStringList entries;
                    QAction *wanted = nullptr;
                    for (QAction *action : menu->actions()) {
                        if (!action->isSeparator()) {
                            entries << action->text() + (action->isEnabled() ? QString() : QStringLiteral(" (off)"));
                            wanted = action->text() == choose && action->isEnabled() ? action : wanted;
                        }
                    }
                    say(QStringLiteral("menu of %1: %2").arg(name, entries.join(QLatin1String(" | "))));
                    if (wanted != nullptr) {
                        menu->setActiveAction(wanted);
                        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                        QApplication::sendEvent(menu, &press);
                    } else {
                        menu->close();
                    }
                });
                emit doc->tree->context_requested(row, doc->tree->mapToGlobal(QPoint(60, 60)));
                pause(900);
            };
            state("after import");
            say(QStringLiteral("window: %1").arg(grab().save(base + QStringLiteral("_window.png"))));
            menu_of(QStringLiteral("Kvadr"), QStringLiteral("Release"));
            state("released");
            menu_of(QStringLiteral("PODSESTAVA"), QStringLiteral("Fix in place"));
            state("the sub-assembly fixed");
            menu_of(QStringLiteral("PODSESTAVA"), QStringLiteral("Delete"));
            state("after Delete");
            say(QStringLiteral("hint: %1").arg(hint_->text()));
            say(QStringLiteral("done"));
            return;
        }
        if (qEnvironmentVariable("MODELETA_DEBUG_MOVE") == QLatin1String("still")) {
            // The picture stands still while the panel comes and goes and a move is confirmed; a component is deleted.
            const auto where_is = [&](const char *when) {
                pause(700);
                const QPointF a = doc->viewer->move_on_screen(gp_Pnt(0, 0, 0)), b = doc->viewer->move_on_screen(gp_Pnt(100, 0, 0));
                say(QStringLiteral("%1: origin %2 %3, x100 %4 %5, view %6x%7").arg(QLatin1String(when)).arg(a.x()).arg(a.y()).arg(b.x()).arg(b.y())
                        .arg(doc->viewer->width()).arg(doc->viewer->height()));
            };
            const auto top = [&] {
                QString fixed;
                const QStringList uids = doc->document->top_occurrences(&fixed);
                say(QStringLiteral("components %1, fixed %2, bodies %3").arg(uids.join(QLatin1Char(' ')), fixed).arg(doc->document->shown_bodies(false).size()));
            };
            where_is("start"); say(QStringLiteral("picture %1").arg(doc->viewer->dump_to(base + QStringLiteral("_start.png"))));
            open_move();
            where_is("panel open");
            doc->viewer->light_many({QString::fromStdString(doc->document->shown_bodies(false).back().uid)}, {});
            move_retarget();
            move_panel_->findChildren<QDoubleSpinBox *>().at(0)->setValue(80);
            where_is("typed");
            emit move_panel_->accepted();
            steps("confirmed");
            where("confirmed");
            where_is("confirmed"); say(QStringLiteral("picture %1").arg(doc->viewer->dump_to(base + QStringLiteral("_confirmed.png"))));
            open_measure();
            where_is("measure open");
            close_measure();
            where_is("measure closed");
            // Delete: the fixed base, chosen in the tree, by the key.
            const auto press_delete = [&](const QString &name) {
                std::function<QModelIndex(const QModelIndex &)> find = [&](const QModelIndex &parent) {
                    for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                        const QModelIndex index = doc->tree_model->index(r, 0, parent);
                        if (index.data(Qt::DisplayRole).toString().startsWith(name)) {
                            return index;
                        }
                        if (const QModelIndex deeper = find(index); deeper.isValid()) {
                            return deeper;
                        }
                    }
                    return QModelIndex();
                };
                const QModelIndex row = find(QModelIndex());
                if (!row.isValid()) {
                    say(QStringLiteral("no row %1").arg(name));
                    return;
                }
                doc->tree->select_row(row);
                pause(300);
                QTimer::singleShot(700, this, [&say] {
                    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                        say(QStringLiteral("asked: %1").arg(box->text()));
                        box->button(QMessageBox::Yes)->click();
                    }
                });
                delete_pressed();
                pause(900);
            };
            top();
            press_delete(QStringLiteral("Kvadr"));
            say(QStringLiteral("hint: %1").arg(hint_->text()));
            top();
            where_is("deleted");
            say(QStringLiteral("picture %1").arg(doc->viewer->dump_to(base + QStringLiteral("_end.png"))));
            doc->document->command(R"({"cmd":"undo"})");
            refresh_document(*doc, false);
            say(QStringLiteral("after one undo"));
            top();
            say(QStringLiteral("done"));
            return;
        }
        if (qEnvironmentVariable("MODELETA_DEBUG_MOVE") == QLatin1String("planes")) {
            // Measure to the base planes: a corner under them, then points of the planes' squares, by real clicks.
            open_measure();
            const auto click = [&](const QPointF &at) {
                drag(at, at);
                pause(400);
                QStringList rows;
                for (const auto &row : measured_) {
                    rows << row.name + QLatin1Char(' ') + row.value;
                }
                QStringList picked;
                for (const TopoDS_Shape &shape : doc->viewer->picked_shapes()) {
                    picked << modeleta::describe(shape);
                }
                say(QStringLiteral("at %1 %2: [%3] %4").arg(at.x()).arg(at.y()).arg(picked.join(QLatin1String("; ")), rows.join(QLatin1String("; "))));
            };
            const QPointF origin = doc->viewer->move_on_screen(gp_Pnt(0, 0, 0));
            const QPointF low = doc->viewer->move_on_screen(gp_Pnt(0, 0, -30));
            click(origin);                        // the corner in the middle of the three squares
            click(origin);
            click(low);                           // the corner below it
            click(origin + QPointF(-22, 4));      // left of the model: a plane
            say(QStringLiteral("picture %1").arg(doc->viewer->dump_to(base + QStringLiteral("_a.png"))));
            click(origin + QPointF(-4, -26));
            click(origin + QPointF(18, -14));
            click(doc->viewer->move_on_screen(gp_Pnt(100, 0, 0)));   // 100 mm from the YZ plane
            click(origin + QPointF(-22, 4));
            say(QStringLiteral("picture %1").arg(doc->viewer->dump_to(base + QStringLiteral("_b.png"))));
            say(QStringLiteral("done"));
            return;
        }
        if (qEnvironmentVariable("MODELETA_DEBUG_MOVE") == QLatin1String("types")) {
            // The other move types of a part, with real clicks on a vertex and on edges of the first body.
            const NgBody body = doc->document->shown_bodies(false).front();
            Bnd_Box box;
            for (const TopoDS_Shape &shape : doc->viewer->box_shapes()) {
                BRepBndLib::Add(shape, box);
            }
            double x0, y0, z0, x1, y1, z1;
            box.Get(x0, y0, z0, x1, y1, z1);
            const auto click = [&](const gp_Pnt &at) {
                const QPointF p = doc->viewer->move_on_screen(at);
                drag(p, p);
                pause(300);
            };
            const char *names[] = {"", "along", "rotate", "p2p", "p2pos"};
            for (int type = 1; type <= 4; ++type) {
                close_move();
                open_move();
                doc->viewer->drop_picks();
                doc->viewer->light_many({QString::fromStdString(body.uid)}, {});
                move_retarget();
                move_panel_->findChild<QComboBox *>()->setCurrentIndex(type);
                pause(300);
                if (type <= 2) {
                    click(gp_Pnt((x0 + x1) / 2, y0, z1));   // the front top edge, along X
                } else {
                    click(gp_Pnt(x1, y0, z1));   // not the corner under the base planes
                    if (type == 3) {
                        click(gp_Pnt(x1, y1, z1));
                    }
                }
                const QList<QDoubleSpinBox *> boxes = move_panel_->findChildren<QDoubleSpinBox *>();
                for (QDoubleSpinBox *spin : boxes) {
                    if (type <= 2 && spin->isVisibleTo(move_panel_)) {
                        spin->setValue(25);
                    } else if (type == 4 && spin->isVisibleTo(move_panel_)) {
                        spin->setValue(spin->value() + 5);
                    }
                }
                QStringList picks;
                for (const QPushButton *button : move_panel_->findChildren<QPushButton *>()) {
                    if (button->isCheckable() && button->isVisibleTo(move_panel_)) {
                        picks << button->text();
                    }
                }
                const gp_XYZ t = move_total_.TranslationPart();
                say(QStringLiteral("%1: %2 | moved %3 %4 %5").arg(QLatin1String(names[type]), picks.join(QLatin1String("; "))).arg(t.X()).arg(t.Y()).arg(t.Z()));
                shot(names[type]);
                emit move_panel_->rejected();
            }
            say(QStringLiteral("box %1 %2 %3 .. %4 %5 %6").arg(x0).arg(y0).arg(z0).arg(x1).arg(y1).arg(z1));
            say(QStringLiteral("done"));
            return;
        }
        open_move();
        const std::vector<NgBody> bodies = doc->document->shown_bodies(false);
        doc->viewer->light_many({QString::fromStdString(bodies.front().uid)}, {});
        move_retarget();
        say(QStringLiteral("objects %1 / %2").arg(move_bodies_.join(QLatin1Char(',')), move_tops_.join(QLatin1Char(','))));
        shot("chosen");
        say(QStringLiteral("window: %1").arg(grab().save(base + QStringLiteral("_window.png"))));
        // The Z arrow: straight up from the middle on the screen; pressed near its tip and pulled further.
        const gp_Pnt middle = doc->viewer->move_pivot();
        const QPointF centre = doc->viewer->move_on_screen(middle);
        QPointF up = doc->viewer->move_on_screen(middle.Translated(gp_Vec(0, 0, 10))) - centre;
        up /= std::hypot(up.x(), up.y());
        drag(centre + up * 45, centre + up * 135);
        say(QStringLiteral("after drag: moved by %1 %2 %3").arg(move_total_.TranslationPart().X()).arg(move_total_.TranslationPart().Y()).arg(move_total_.TranslationPart().Z()));
        shot("dragged");
        emit move_panel_->accepted();
        pause(500);
        where("committed");
        steps("committed");
        // Typed: a turn of 30 degrees about Z and a distance in X, as a copy where copies are made.
        open_move();
        doc->viewer->light_many({QString::fromStdString(bodies.front().uid)}, {});
        move_retarget();
        const QList<QDoubleSpinBox *> boxes = move_panel_->findChildren<QDoubleSpinBox *>();
        boxes.at(0)->setValue(60);
        boxes.at(5)->setValue(30);
        for (QCheckBox *box : move_panel_->findChildren<QCheckBox *>()) {
            box->setChecked(box->isVisibleTo(move_panel_));
        }
        shot("typed");
        emit move_panel_->accepted();
        pause(500);
        where("typed");
        steps("typed");
        say(QStringLiteral("view: %1").arg(doc->viewer->dump_to(base + QStringLiteral("_end.png"))));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_SAVE_TABLE")) {
        // Save Management of what is open, pictured; then saved into the folder given, with the default actions.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        const QString picture = qEnvironmentVariable("MODELETA_DEBUG_DUMP") + QStringLiteral("_table.png");
        QTimer::singleShot(1500, this, [this, picture] {
            if (auto *window = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                log_line(QStringLiteral("check: table pictured %1").arg(window->grab().save(picture)));
                window->reject();
            }
        });
        save_management();
        const QString folder = qEnvironmentVariable("MODELETA_DEBUG_SAVE_TABLE");
        save_management(folder);
        say(QStringLiteral("files: %1").arg(QDir(folder).entryList(QDir::Files).join(QLatin1String(", "))));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_APPEARANCE")) {
        // The Appearance panel on whatever is open: a body glassy, a face under the cursor, the rest seen through, all taken back.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const QString base = qEnvironmentVariable("MODELETA_DEBUG_DUMP");
        const auto shot = [&](const char *name) {
            pause(400);
            const QString stem = base + QLatin1Char('_') + QLatin1String(name);
            say(QStringLiteral("%1: pictures %2").arg(QLatin1String(name))
                    .arg(doc->viewer->dump_to(stem + QStringLiteral(".png")) && appearance_panel_->grab().save(stem + QStringLiteral("_panel.png"))
                             ? QStringLiteral("saved") : QStringLiteral("not saved")));
        };
        pause(2000);
        open_appearance();
        QStringList bodies;
        for (const NgBody &body : doc->document->shown_bodies(false)) {
            bodies << QString::fromStdString(body.uid);
        }
        say(QStringLiteral("bodies %1").arg(bodies.size()));
        doc->viewer->light_many({bodies.first()}, {});
        appearance_feed();
        emit appearance_panel_->opacity_chosen(25);
        emit appearance_panel_->color_chosen(QColor(220, 60, 50));
        shot("body");
        // A real click in the middle of the view picks a face; the wheel with Ctrl over it changes that face.
        doc->viewer->drop_picks();
        const QPointF middle(doc->viewer->width() / 2.0, doc->viewer->height() / 2.0);
        const QPointF global = doc->viewer->mapToGlobal(middle);
        QMouseEvent move(QEvent::MouseMove, middle, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(doc->viewer, &move);
        QMouseEvent press(QEvent::MouseButtonPress, middle, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(doc->viewer, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, middle, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(doc->viewer, &release);
        pause(500);
        say(QStringLiteral("picked %1").arg(doc->viewer->picked_names().size()));
        appearance_panel_->set_scope(NgAppearancePanel::Scope::Face);
        emit appearance_panel_->color_chosen(QColor(110, 180, 80));
        shot("face_color");
        for (int i = 0; i < 6; ++i) {
            QWheelEvent wheel(middle, global, QPoint(), QPoint(0, -120), Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(doc->viewer, &wheel);
        }
        shot("face_wheel");
        doc->viewer->drop_picks();
        shot("face_unpicked");
        doc->viewer->light_many({bodies.last()}, {});
        doc->viewer->set_see_through({bodies.last()});
        appearance_feed();
        shot("see_through");
        doc->viewer->set_see_through({});
        for (auto it = doc->graphics.cbegin(); it != doc->graphics.cend(); ++it) {
            say(QStringLiteral("held %1 opacity %2 color %3").arg(it.key()).arg(it.value().opacity).arg(it.value().color.name()));
        }
        appearance_save();
        say(QStringLiteral("state %1").arg(doc->state_written));
        emit appearance_panel_->all_dropped();
        say(QStringLiteral("after take back: %1").arg(doc->graphics.size()));
        shot("dropped");
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_HIDDEN")) {
        // A piece hidden and shown in the hidden space must stand where it stood.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        const auto where = [&](const char *when, bool hidden) {
            for (const NgBody &body : doc->document->shown_bodies(hidden)) {
                Bnd_Box box;
                if (body.shape) {
                    gp_Trsf at;
                    at.SetValues(body.transform[0], body.transform[1], body.transform[2], body.transform[3], body.transform[4], body.transform[5],
                                 body.transform[6], body.transform[7], body.transform[8], body.transform[9], body.transform[10], body.transform[11]);
                    BRepBndLib::Add(body.shape->occt().Moved(TopLoc_Location(at)), box);
                }
                double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
                if (!box.IsVoid()) {
                    box.Get(x0, y0, z0, x1, y1, z1);
                }
                say(QStringLiteral("%1: %2 at %3 %4 %5").arg(QLatin1String(when), QString::fromStdString(body.name)).arg(x0, 0, 'f', 1).arg(y0, 0, 'f', 1).arg(z0, 0, 'f', 1));
            }
        };
        where("shown", false);
        const std::vector<Piece> all = pieces_of(*doc->document);
        for (const Piece &piece : all) {
            if (piece.name == QLatin1String("Koule_R40") || piece.name == QLatin1String("Valec_2")) {
                doc->document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), piece.uid},
                                                                {QStringLiteral("visible"), false}}).toStdString());
            }
        }
        refresh_document(*doc, false);
        where("hidden", true);
        swap_action_->setEnabled(true);
        swap_action_->trigger();
        pause(1000);
        say(QStringLiteral("view: %1").arg(doc->viewer->dump_to(qEnvironmentVariable("MODELETA_DEBUG_DUMP") + QStringLiteral("_hidden.png"))));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_LIMITS")) {
        // What each menu offers (a * = can be used) and the settings window's pictured.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        const std::function<void(QMenu *, int)> walk = [&](QMenu *menu, int depth) {
            for (QAction *action : menu->actions()) {
                if (!action->isSeparator()) {
                    say(QStringLiteral("menu %1%2 %3").arg(QString(depth * 2, QLatin1Char(' ')), action->isEnabled() ? QStringLiteral("*") : QStringLiteral("-"), action->text()));
                    if (action->menu() != nullptr && depth < 2) {
                        walk(action->menu(), depth + 1);
                    }
                }
            }
        };
        for (QAction *top : menuBar()->actions()) {
            if (top->menu() != nullptr && top->menu() != view_menu_ && top->menu() != window_menu_) {
                limit_menu(top->menu());
                say(QStringLiteral("menu == %1").arg(top->text()));
                walk(top->menu(), 1);
            }
        }
        NgOptionsDialog options(this);
        options.show();
        pause(800);
        options.grab().save(qEnvironmentVariable("MODELETA_DEBUG_DUMP") + QStringLiteral("_options.png"));
        options.close();
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_UNDO")) {
        // Sketch on a face of the part, then Undo: the sketch must be left without an error.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        start_sketch(*doc, QStringLiteral("xy"));
        pause(1500);
        say(QStringLiteral("sketching before undo: %1").arg(doc->sketcher != nullptr && doc->sketcher->active()));
        undo_redo(false);
        pause(1000);
        say(QStringLiteral("sketching after undo: %1").arg(doc->sketcher != nullptr && doc->sketcher->active()));
        say(QStringLiteral("undo depth: %1").arg(QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt()));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_AXES")) {
        // A part of an imported assembly gets an axis system in its own window; back in the assembly it must show and
        // Measure must offer it.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        Doc *assembly = doc;
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly->document->query(R"({"query":"components"})"))).object();
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            const QJsonObject c = value.toObject();
            if (!c.value(QStringLiteral("link")).toString().isEmpty()) {
                open_component_in_new_window(*assembly, c.value(QStringLiteral("uid")).toString(), c.value(QStringLiteral("name")).toString(),
                                             c.value(QStringLiteral("link")).toString());
                break;
            }
        }
        pause(1500);
        Doc *part = active_doc();
        say(QStringLiteral("part window: %1").arg(part->window->windowTitle()));
        say(QStringLiteral("new axis button in part: %1").arg(new_axis_action_->isEnabled()));
        try {
            part->document->command(R"({"cmd":"add_feature","def":{"type":"coordinate_system","origin":{"point":[10,20,30]}}})");
        } catch (const KernelError &error) {
            say(QStringLiteral("axis system: %1").arg(QString::fromStdString(error.what())));
        }
        refresh_document(*part, false);
        pause(1000);
        mdi_->setActiveSubWindow(assembly->window);
        pause(1500);
        say(QStringLiteral("new axis button in assembly: %1").arg(new_axis_action_->isEnabled()));
        int frames = 0;
        for (const NgViewer::ConstructionItem &item : assembly->viewer->construction_items()) {
            frames += item.kind == QLatin1String("frame") ? 1 : 0;
        }
        say(QStringLiteral("frames drawn in the assembly: %1").arg(frames));
        open_measure();
        pause(500);
        for (const auto &[name, frame] : measure_frames_) {
            say(QStringLiteral("measure offers '%1' at %2 %3 %4").arg(name).arg(frame.Location().X()).arg(frame.Location().Y()).arg(frame.Location().Z()));
        }
        measure_panel_->set_frame(0);
        emit measure_panel_->box_requested();
        pause(800);
        for (const modeleta::MeasureRow &row : measured_) {
            say(QStringLiteral("%1: %2").arg(row.name, row.value));
        }
        const QString dump = qEnvironmentVariable("MODELETA_DEBUG_DUMP");
        say(QStringLiteral("view: %1").arg(assembly->viewer->dump_to(dump + QStringLiteral("_axes.png"))));
        grab().save(dump + QStringLiteral("_window.png"));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_PIECES")) {
        // Mass properties row by row of the tree, one copy and every copy, with the box of the same rows.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(2000);
        open_measure();
        measure_panel_->set_analysis(modeleta::MeasurePanel::Analysis::Inertia);
        const auto value = [this](const char *name) {
            for (const modeleta::MeasureRow &row : measured_) {
                if (row.name == QCoreApplication::translate("ui", name)) {
                    return row.value;
                }
            }
            return QString();
        };
        std::function<void(const QModelIndex &, int)> rows = [&](const QModelIndex &parent, int depth) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                const QString kind = index.data(KindRole).toString();
                if (kind == QLatin1String("root") || kind == QLatin1String("occurrence") || kind == QLatin1String("body") || kind == QLatin1String("part_body")) {
                    for (bool copies : {false, true}) {
                        measure_panel_->set_all_copies(copies);
                        doc->tree->select_row(index);
                        emit doc->tree->selection_changed(index);
                        pause(500);
                        say(QStringLiteral("pieces %1%2 '%3' copies=%4: %5 piece(s) %6").arg(QString(depth * 2, QLatin1Char(' ')), kind,
                                index.data(Qt::DisplayRole).toString()).arg(copies).arg(value("Pieces"), value("Mass")));
                        say(QStringLiteral("  centre %1; %2; %3  moments %4; %5; %6").arg(value("Centre of gravity X"), value("Centre of gravity Y"),
                                value("Centre of gravity Z"), value("Principal moment 1"), value("Principal moment 2"), value("Principal moment 3")));
                    }
                }
                rows(index, depth + 1);
            }
        };
        rows(QModelIndex(), 0);
        // The box of each occurrence: its sizes and where it starts.
        emit measure_panel_->box_requested();
        std::function<void(const QModelIndex &)> boxes = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                if (index.data(KindRole).toString() == QLatin1String("occurrence")) {
                    measure_box_on_ = true;
                    doc->tree->select_row(index);
                    emit doc->tree->selection_changed(index);
                    pause(500);
                    QStringList sizes;
                    for (const modeleta::MeasureRow &row : measured_) {
                        sizes << row.value;
                    }
                    say(QStringLiteral("box '%1': size %2 min %3").arg(index.data(Qt::DisplayRole).toString(), sizes.mid(0, 3).join(QStringLiteral(" x ")), sizes.mid(3, 3).join(QStringLiteral(", "))));
                }
                boxes(index);
            }
        };
        boxes(QModelIndex());
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_PARTBOX")) {
        // The box around one body of a part, chosen by its row.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        pause(1500);
        open_measure();
        emit measure_panel_->box_requested();
        std::function<void(const QModelIndex &)> rows = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                const QString kind = index.data(KindRole).toString();
                if (kind == QLatin1String("body") || kind == QLatin1String("part_body")) {
                    doc->tree->select_by_data(Qt::DisplayRole, index.data(Qt::DisplayRole).toString());
                    emit doc->tree->selection_changed(doc->tree->selected_indexes().value(0));
                    pause(700);
                    QStringList sizes;
                    for (std::size_t i = 0; i < 3 && i < measured_.size(); ++i) {
                        sizes << measured_[i].value;
                    }
                    say(QStringLiteral("box '%1' (%2): %3").arg(index.data(Qt::DisplayRole).toString(), kind, sizes.join(QStringLiteral(" x "))));
                }
                rows(index);
            }
        };
        rows(QModelIndex());
        // Mass properties of the part, then a material of the basic list given to it.
        doc->tree->select_by_data(Qt::DisplayRole, doc->tree_model->index(0, 0).data(Qt::DisplayRole).toString());
        emit doc->tree->selection_changed(doc->tree->selected_indexes().value(0));
        pause(500);
        measure_panel_->set_analysis(modeleta::MeasurePanel::Analysis::Inertia);
        pause(500);
        const auto report = [&](const char *when) {
            for (const modeleta::MeasureRow &row : measured_) {
                say(QStringLiteral("%1 %2: %3").arg(QLatin1String(when), row.name, row.value));
            }
        };
        report("as it is");
        measure_panel_->set_material(QStringLiteral("modeleta_reinforced"));
        pause(500);
        report("chosen");
        measure_assign_material();
        pause(500);
        report("assigned");
        for (const NgBody &body : doc->document->shown_bodies()) {
            say(QStringLiteral("after assigning: body %1 faces coloured %2").arg(QString::fromStdString(body.name)).arg(body.face_colors.size()));
        }
        say(QStringLiteral("view: %1").arg(doc->viewer->dump_to(qEnvironmentVariable("MODELETA_DEBUG_DUMP") + QStringLiteral("_mass.png"))));
        measure_panel_->grab().save(qEnvironmentVariable("MODELETA_DEBUG_DUMP") + QStringLiteral("_masspanel.png"));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_SESSION")) {
        // An imported STEP assembly in the session: where it stands, its links, its colours, a part opened in a window of
        // its own, then Save out of the session (MODELETA_DEBUG_SESSION = the assembly's new path).
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const QString dump = qEnvironmentVariable("MODELETA_DEBUG_DUMP");
        pause(1500);
        Doc *assembly = doc;
        say(QStringLiteral("assembly: %1 in session %2, title %3").arg(QString::fromStdString(assembly->document->path()))
                .arg(in_session(QString::fromStdString(assembly->document->path()))).arg(assembly->window->windowTitle()));
        QString first_uid, first_name, first_link;
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly->document->query(R"({"query":"components"})"))).object();
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            const QJsonObject c = value.toObject();
            say(QStringLiteral("component %1 %2 link %3").arg(c.value(QStringLiteral("uid")).toString(), c.value(QStringLiteral("name")).toString(),
                                                              c.value(QStringLiteral("link")).toString()));
            if (first_link.isEmpty() && !c.value(QStringLiteral("link")).toString().isEmpty()) {
                first_uid = c.value(QStringLiteral("uid")).toString();
                first_name = c.value(QStringLiteral("name")).toString();
                first_link = c.value(QStringLiteral("link")).toString();
            }
        }
        for (const NgBody &body : assembly->document->shown_bodies()) {
            say(QStringLiteral("body %1 colour %2 faces coloured %3").arg(QString::fromStdString(body.name)).arg(body.color.has_value())
                    .arg(body.face_colors.size()));
        }
        std::function<void(const QModelIndex &, int)> rows = [&](const QModelIndex &parent, int depth) {
            for (int r = 0; r < assembly->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = assembly->tree_model->index(r, 0, parent);
                say(QStringLiteral("tree %1%2").arg(QString(depth * 2, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString()));
                rows(index, depth + 1);
            }
        };
        rows(QModelIndex(), 0);
        if (qEnvironmentVariableIsSet("MODELETA_DEBUG_BOXES")) {
            // The box around parts chosen in the tree: one body of a part, a whole part, the sub-assembly, all.
            open_measure();
            emit measure_panel_->box_requested();
            const auto box_of = [&](int role, const QString &value, const QString &tag) {
                assembly->tree->select_by_data(role, value);
                const QModelIndexList chosen = assembly->tree->selected_indexes();
                emit assembly->tree->selection_changed(chosen.isEmpty() ? QModelIndex() : chosen.first());   // as a click tells it
                pause(700);
                QStringList sizes;
                for (std::size_t i = 0; i < 3 && i < measured_.size(); ++i) {
                    sizes << measured_[i].value;
                }
                say(QStringLiteral("box '%1': %2").arg(value, sizes.join(QStringLiteral(" x "))));
                say(QStringLiteral("box view: %1").arg(assembly->viewer->dump_to(dump + QStringLiteral("_box_") + tag + QStringLiteral(".png"))));
            };
            box_of(ContextKeyRole, QStringLiteral("ctxbody:Valec_1"), QStringLiteral("valec1"));
            box_of(ContextKeyRole, QStringLiteral("ctxbody:Valec_2"), QStringLiteral("valec2"));
            box_of(Qt::DisplayRole, QStringLiteral("Koule (Koule.1)"), QStringLiteral("koule"));
            box_of(Qt::DisplayRole, QStringLiteral("PODSESTAVA (PODSESTAVA.1)"), QStringLiteral("sub"));
            box_of(Qt::DisplayRole, assembly->tree_model->index(0, 0).data(Qt::DisplayRole).toString(), QStringLiteral("all"));
            close_measure();
        }
        say(QStringLiteral("view: %1").arg(assembly->viewer->dump_to(dump + QStringLiteral("_imported.png"))));
        if (!first_link.isEmpty()) {
            open_component_in_new_window(*assembly, first_uid, first_name, first_link);
            pause(2500);
            Doc *part = active_doc();
            say(QStringLiteral("opened: %1 part %2 title %3").arg(part != nullptr ? QString::fromStdString(part->document->path()) : QStringLiteral("none"))
                    .arg(part != nullptr && !part->document->is_product()).arg(part != nullptr ? part->window->windowTitle() : QString()));
            if (part != nullptr && part != assembly) {
                say(QStringLiteral("part view: %1").arg(part->viewer->dump_to(dump + QStringLiteral("_part.png"))));
                say(QStringLiteral("assembly has work before: %1").arg(session_unsaved(*assembly)));
                say(QStringLiteral("part saved: %1, assembly has work after: %2").arg(save_doc(*part, false)).arg(session_unsaved(*assembly)));
            }
        }
        const QString target = qEnvironmentVariable("MODELETA_DEBUG_SESSION");
        if (qEnvironmentVariableIsSet("MODELETA_DEBUG_MANAGEMENT")) {
            save_management(QFileInfo(target).absolutePath());   // Save Management's default actions, one folder
            say(QStringLiteral("saved by management"));
        } else {
            qputenv("MODELETA_DEBUG_SAVE_AS", target.toUtf8());
            say(QStringLiteral("saved: %1").arg(save_doc(*assembly, false)));
        }
        say(QStringLiteral("assembly has work after its save: %1").arg(session_unsaved(*assembly)));
        say(QStringLiteral("now: %1 in session %2, title %3").arg(QString::fromStdString(assembly->document->path()))
                .arg(in_session(QString::fromStdString(assembly->document->path()))).arg(assembly->window->windowTitle()));
        for (const QString &file : QFileInfo(target).absoluteDir().entryList(QDir::Files)) {
            say(QStringLiteral("file %1").arg(file));
        }
        pause(800);
        say(QStringLiteral("saved view: %1").arg(assembly->viewer->dump_to(dump + QStringLiteral("_saved.png"))));
        // The saved assembly as a fresh open shows it, beside the window that saved it.
        const std::function<void(Doc *, const QModelIndex &, int)> tree_of = [&](Doc *of, const QModelIndex &parent, int depth) {
            for (int r = 0; r < of->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = of->tree_model->index(r, 0, parent);
                say(QStringLiteral("tree %1%2").arg(QString(depth * 2, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString()));
                tree_of(of, index, depth + 1);
            }
        };
        say(QStringLiteral("-- tree after the save"));
        tree_of(assembly, QModelIndex(), 0);
        std::unique_ptr<NgDocument> fresh = NgDocument::open(target.toStdString());
        add_document(std::move(fresh), QFileInfo(target).fileName(), QStringLiteral("check"));
        pause(1500);
        say(QStringLiteral("-- tree of a fresh open"));
        tree_of(active_doc(), QModelIndex(), 0);
        for (const NgBody &body : active_doc()->document->shown_bodies()) {
            say(QStringLiteral("fresh body %1 faces coloured %2").arg(QString::fromStdString(body.name)).arg(body.face_colors.size()));
        }
        say(QStringLiteral("fresh view: %1").arg(active_doc()->viewer->dump_to(dump + QStringLiteral("_fresh.png"))));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_SAVE_AS")) {
        // Save As without the dialog, the view dumped before and after, then the saved file opened again and dumped.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const QString dump = qEnvironmentVariable("MODELETA_DEBUG_DUMP");
        pause(1500);
        say(QStringLiteral("before: %1").arg(doc->viewer->dump_to(dump + QStringLiteral("_before.png"))));
        say(QStringLiteral("saved: %1").arg(save_doc(*doc, true)));
        pause(1500);
        say(QStringLiteral("after: %1").arg(active_doc()->viewer->dump_to(dump + QStringLiteral("_after.png"))));
        openPath(qEnvironmentVariable("MODELETA_DEBUG_SAVE_AS"));
        pause(3000);
        say(QStringLiteral("reopened: %1 %2").arg(active_doc() != nullptr ? QString::fromStdString(active_doc()->document->path()) : QStringLiteral("none"))
                .arg(active_doc() != nullptr && active_doc()->viewer->dump_to(dump + QStringLiteral("_reopened.png"))));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_MEASURE")) {
        // Modeleta's Measure: the panel opens, then clicks at the places given as fractions of the view
        // ("0.6,0.4;0.6,0.8"), after a pause that leaves the window time to be placed; the results go to the log.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        open_measure();
        measure_panel_->set_ideal(qEnvironmentVariableIsSet("MODELETA_DEBUG_IDEAL"));   // planes, axes, centres
        if (const QString analysis = qEnvironmentVariable("MODELETA_DEBUG_ANALYSIS"); !analysis.isEmpty()) {
            using A = modeleta::MeasurePanel::Analysis;
            const QHash<QString, A> named = {{QStringLiteral("draft"), A::Draft},          {QStringLiteral("curvature"), A::Curvature},
                                             {QStringLiteral("zebra"), A::Zebra},          {QStringLiteral("map"), A::CurvatureMap},
                                             {QStringLiteral("iso"), A::Isocurves},        {QStringLiteral("radius"), A::MinRadius},
                                             {QStringLiteral("inertia"), A::Inertia}};
            measure_panel_->set_analysis(named.value(analysis, A::None));
        }
        pause(qEnvironmentVariableIntValue("MODELETA_DEBUG_WAIT"));
        QWidget *target = doc->viewer;
        for (const QString &place : qEnvironmentVariable("MODELETA_DEBUG_MEASURE").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const QStringList xy = place.split(QLatin1Char(','));
            const QPoint at(int(xy.value(0).toDouble() * target->width()), int(xy.value(1).toDouble() * target->height()));
            QMouseEvent move(QEvent::MouseMove, at, target->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target, &move);
            pause(300);
            QMouseEvent press(QEvent::MouseButtonPress, at, target->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(target, &press);
            pause(150);
            QMouseEvent release(QEvent::MouseButtonRelease, at, target->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target, &release);
            pause(600);
        }
        if (qEnvironmentVariableIsSet("MODELETA_DEBUG_EDGE")) {
            // The first circular edge of the first body, measured as a pick of it would be (a click rarely hits one).
            const std::vector<TopoDS_Shape> bodies = doc->viewer->box_shapes();
            for (TopExp_Explorer e(bodies.empty() ? TopoDS_Shape() : bodies.front(), TopAbs_EDGE); e.More(); e.Next()) {
                if (BRepAdaptor_Curve(TopoDS::Edge(e.Current())).GetType() == GeomAbs_Circle) {
                    measured_ = modeleta::measure({e.Current()});
                    measure_panel_->show_results({modeleta::describe(e.Current())}, measured_);
                    pause(300);
                    break;
                }
            }
        }
        if (qEnvironmentVariableIsSet("MODELETA_DEBUG_BOX")) {
            emit measure_panel_->box_requested();
            pause(300);
        }
        for (const modeleta::MeasureRow &row : measured_) {
            say(row.name + QStringLiteral(": ") + row.value);
        }
        if (!measured_.empty() && !qEnvironmentVariableIsSet("MODELETA_DEBUG_BOX")) {
            measure_row_ = 0;
            measure_show_marks();
        }
        if (const QString dump = qEnvironmentVariable("MODELETA_DEBUG_DUMP"); !dump.isEmpty()) {
            // The view as the view draws it (off the screen: nothing of other windows) and the panel beside it.
            pause(500);
            say(QStringLiteral("view dump: %1").arg(doc->viewer->dump_to(dump + QStringLiteral("_view.png"))));
            measure_panel_->grab().save(dump + QStringLiteral("_panel.png"));
        }
        say(QStringLiteral("window %1 x %2, view %3 x %4, panel at %5 width %6, screen %7")
                .arg(width()).arg(height()).arg(target->width()).arg(target->height())
                .arg(measure_dock_->x()).arg(measure_dock_->width()).arg(screen()->availableGeometry().width()));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MENUS")) {
        // The menu bar as it stands: every menu, its entries and which of them are enabled.
        for (QAction *top : menuBar()->actions()) {
            if (top->menu() == nullptr) {
                continue;
            }
            say(QStringLiteral("%1 %2").arg(top->text(), top->isVisible() ? QString() : QStringLiteral("(hidden)")));
            const std::function<void(QMenu *, int)> walk = [&](QMenu *menu, int depth) {
                emit menu->aboutToShow();   // (menus that fill themselves when they open)
                for (QAction *entry : menu->actions()) {
                    if (entry->isSeparator()) {
                        continue;
                    }
                    say(QStringLiteral("%1%2 %3").arg(QString(depth * 2 + 2, QLatin1Char(' ')), entry->text(), entry->isEnabled() ? QString() : QStringLiteral("[grey]")));
                    if (entry->menu() != nullptr) {
                        walk(entry->menu(), depth + 1);
                    }
                }
            };
            walk(top->menu(), 0);
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_EXPORT")) {
        // The STEP file written in both versions: what the file says its schema is
        for (const QString schema : {QStringLiteral("ap214"), QStringLiteral("ap242")}) {
            const QString file = qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_") + schema + QStringLiteral(".stp");
            const QString error = export_step_file(*doc, file, schema, QStringLiteral("mm"));
            QFile written(file);
            QString schema_line;
            if (written.open(QIODevice::ReadOnly)) {
                for (const QByteArray &line : written.readAll().split(char(10))) {
                    if (line.contains("FILE_SCHEMA")) {
                        schema_line = QString::fromLatin1(line).left(120);
                        break;
                    }
                }
            }
            say(QStringLiteral("%1: error [%2], %3 bytes, %4").arg(schema, error).arg(QFileInfo(file).size()).arg(schema_line));
            QFile again(file);
            if (again.open(QIODevice::ReadOnly)) {
                const QByteArray text = again.readAll();
                say(QStringLiteral("   products %1, assembly usages %2, solids %3, open shells %4").arg(text.count("= PRODUCT(")).arg(text.count("NEXT_ASSEMBLY_USAGE_OCCURRENCE("))
                        .arg(text.count("MANIFOLD_SOLID_BREP(")).arg(text.count("OPEN_SHELL(")));
            }
        }
        {
            const QString file = qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".igs");
            const QString error = export_file(*doc, file, QStringLiteral("iges"), QStringLiteral("ap214"), QStringLiteral("mm"), true);
            QFile written(file);
            written.open(QIODevice::ReadOnly);
            const QByteArray text = written.readAll();
            say(QStringLiteral("iges: error [%1], %2 bytes, first line [%3]").arg(error).arg(text.size()).arg(QString::fromLatin1(text.left(72))));
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SPLINE")) {
        // Is a line a spline of two points in the kernel's 3D sketch?
        const auto run = [&](const QJsonObject &command) {
            try {
                return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(command_json(command).toStdString()))).object();
            } catch (const KernelError &error) {
                return QJsonObject{{QStringLiteral("refused"), QString::fromStdString(error.what()).left(300)}};
            }
        };
        const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch3d.create")}, {QStringLiteral("support"), QStringLiteral("xy")}});
        const QString sketch = made.value(QStringLiteral("uid")).toString();
        say(QStringLiteral("3D sketch: %1").arg(QString::fromUtf8(QJsonDocument(made).toJson(QJsonDocument::Compact)).left(200)));
        const auto show = [&](const QString &label, const QJsonObject &answer) {
            say(QStringLiteral("%1: %2").arg(label, QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact)).left(260)));
        };
        show(QStringLiteral("line"), run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch3d.add_line")}, {QStringLiteral("sketch"), sketch},
                                                      {QStringLiteral("start"), QJsonArray{0, 0, 0}}, {QStringLiteral("end"), QJsonArray{10, 20, 30}}}));
        show(QStringLiteral("spline, two points, cubic fit"), run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch3d.add_spline")}, {QStringLiteral("sketch"), sketch},
                                                                              {QStringLiteral("points"), QJsonArray{QJsonArray{0, 5, 5}, QJsonArray{10, 25, 35}}}}));
        show(QStringLiteral("spline, two points, degree 1"), run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch3d.add_spline")}, {QStringLiteral("sketch"), sketch},
                                                                             {QStringLiteral("points"), QJsonArray{QJsonArray{0, 10, 5}, QJsonArray{10, 30, 35}}}, {QStringLiteral("degree"), 1}}));
        show(QStringLiteral("spline, three points, cubic fit"), run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch3d.add_spline")}, {QStringLiteral("sketch"), sketch},
                                                                                {QStringLiteral("points"), QJsonArray{QJsonArray{0, 15, 5}, QJsonArray{5, 20, 20}, QJsonArray{10, 35, 35}}}}));
        const QJsonObject detail = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"sketch3d","uid":"%1"})").arg(sketch).toUtf8().constData()))).object();
        for (const QJsonValue &curve : detail.value(QStringLiteral("curves")).toArray()) {
            say(QStringLiteral("curve: %1").arg(QString::fromUtf8(QJsonDocument(curve.toObject()).toJson(QJsonDocument::Compact)).left(330)));
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SURF")) {
        // What the kernel makes of a surface extrusion of a sketch's curves (a rectangle on xy), and how the timeline names it.
        const auto ask = [&](const QString &json) { return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString()))); };
        const auto run = [&](const QJsonObject &command) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(command_json(command).toStdString()))).object();
        };
        const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.create")}, {QStringLiteral("plane"), QStringLiteral("xy")}});
        const QString sketch = made.value(QStringLiteral("uid")).toString();
        const QJsonObject rectangle = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.rectangle")}, {QStringLiteral("sketch"), sketch}, {QStringLiteral("mode"), QStringLiteral("two_point")},
                                                      {QStringLiteral("a"), QJsonArray{0, 0}}, {QStringLiteral("b"), QJsonArray{40, 30}}});
        say(QStringLiteral("sketch %1, rectangle: %2").arg(sketch, QString::fromUtf8(QJsonDocument(rectangle).toJson(QJsonDocument::Compact)).left(300)));
        const QJsonDocument detail = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch));
        Q_UNUSED(detail);
        const auto surface = [&](const QJsonObject &extent, const QString &label) {
            const QJsonObject answer = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                                       {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("extrude")}, {QStringLiteral("surface"), true}, {QStringLiteral("operation"), QStringLiteral("new_body")},
                                                                                           {QStringLiteral("curves"), QJsonObject{{QStringLiteral("sketch"), sketch}, {QStringLiteral("curves"), QJsonArray{QStringLiteral("c1"), QStringLiteral("c2"), QStringLiteral("c3"), QStringLiteral("c4")}}}},
                                                                                           {QStringLiteral("extent"), extent}}}});
            say(QStringLiteral("%1: %2").arg(label, QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact)).left(300)));
            return answer.value(QStringLiteral("uid")).toString();
        };
        const QString first = surface(QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("distance"), 20.0}}, QStringLiteral("distance 20"));
        surface(QJsonObject{{QStringLiteral("type"), QStringLiteral("two_sides")}, {QStringLiteral("side1"), QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("distance"), 20.0}}},
                            {QStringLiteral("side2"), QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("distance"), 0.0}}}, {QStringLiteral("signed"), true}}, QStringLiteral("two sides 20/0"));
        surface(QJsonObject{{QStringLiteral("type"), QStringLiteral("symmetric")}, {QStringLiteral("distance"), 10.0}}, QStringLiteral("symmetric 10"));
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            if (row.toObject().value(QStringLiteral("uid")).toString() == first) {
                say(QStringLiteral("timeline row: %1").arg(QString::fromUtf8(QJsonDocument(row.toObject()).toJson(QJsonDocument::Compact)).left(400)));
            }
        }
        const QJsonObject props = ask(QStringLiteral(R"({"query":"properties"})")).object();
        QStringList bodies;
        for (const QJsonValue &b : props.value(QStringLiteral("bodies")).toArray()) {
            bodies << QStringLiteral("%1 area %2 vol %3").arg(b.toObject().value(QStringLiteral("uid")).toString()).arg(b.toObject().value(QStringLiteral("area")).toDouble()).arg(b.toObject().value(QStringLiteral("volume")).toDouble());
        }
        say(QStringLiteral("bodies: %1").arg(bodies.join(QStringLiteral(" | "))));
        // ruled surface from an edge of the block: 15 mm along a fixed direction
        const QStringList block = body_uids_in(*doc->document);
        const QJsonArray edges = ask(QStringLiteral(R"({"query":"edges","body":"%1"})").arg(block.value(0)).toUtf8().constData()).array();
        const QJsonObject ruled = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                                  {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("ruled_surface")}, {QStringLiteral("body"), block.value(0)},
                                                                                      {QStringLiteral("edges"), QJsonArray{edges.at(0).toObject().value(QStringLiteral("name"))}}, {QStringLiteral("distance"), 15.0},
                                                                                      {QStringLiteral("mode"), QStringLiteral("direction")}, {QStringLiteral("direction"), QJsonArray{0, 1, 0}},
                                                                                      {QStringLiteral("face"), QStringLiteral("F1:import(0)")}}}});
        say(QStringLiteral("ruled surface (edge between faces): %1").arg(QString::fromUtf8(QJsonDocument(ruled).toJson(QJsonDocument::Compact)).left(160)));
        // the dialog: a sketch clicked in the tree as the profile, OK, the tree, and the dialog opened on the surface
        insert_surface_extrude();
        QEventLoop wait;
        QTimer::singleShot(500, &wait, &QEventLoop::quit);
        wait.exec();
        if (doc->sketch_listener) {
            doc->sketch_listener(sketch);
        }
        QWidget *dialog = nullptr;
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Extruded Surface Definition"))) {
                dialog = top;
            }
        }
        if (dialog == nullptr) {
            say(QStringLiteral("no dialog"));
            return;
        }
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (shown_as(button->text(), QStringLiteral("OK"))) {
                button->click();
            }
        }
        QEventLoop settle;
        QTimer::singleShot(700, &settle, &QEventLoop::quit);
        settle.exec();
        for (QLabel *label : dialog->findChildren<QLabel *>()) {
            if (label->text().size() > 12) {
                say(QStringLiteral("dialog says: %1").arg(label->text()));
            }
        }
        for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
            say(QStringLiteral("dialog field: [%1] enabled %2").arg(edit->text()).arg(edit->isEnabled()));
        }
        std::function<void(const QModelIndex &, int)> dump = [&](const QModelIndex &parent, int depth) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                say(QStringLiteral("row: %1%2 [%3]").arg(QString(depth * 2, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString(), index.data(KindRole).toString()));
                dump(index, depth + 1);
            }
        };
        {
            const QString file = qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_part.stp");
            const QString error = export_step_file(*doc, file, QStringLiteral("ap214"), QStringLiteral("mm"));
            QFile written(file);
            written.open(QIODevice::ReadOnly);
            const QByteArray text = written.readAll();
            say(QStringLiteral("part export: error [%1], products %2, assembly usages %3, solids %4, open shells %5").arg(error).arg(text.count("= PRODUCT(")).arg(text.count("NEXT_ASSEMBLY_USAGE_OCCURRENCE("))
                    .arg(text.count("MANIFOLD_SOLID_BREP(")).arg(text.count("OPEN_SHELL(")));
        }
        {
            // a point, a line and a plane of the part beside the bodies
            const auto add = [&](const QJsonObject &def) {
                run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}});
            };
            const auto fixed_point = [](double x, double y, double z) { return QJsonObject{{QStringLiteral("point"), QJsonArray{x, y, z}}}; };
            add(QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_point")}, {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("point"), QJsonArray{20, 20, 20}}}}});
            add(QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_axis")}, {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")},
                                                                                                                                {QStringLiteral("point1"), fixed_point(0, 0, 0)}, {QStringLiteral("point2"), fixed_point(50, 0, 0)}}}});
            add(QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_plane")}, {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("offset")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("distance"), 15.0}}}});
            say(QStringLiteral("wireframe items: %1").arg(wireframe_items(*doc).size()));
            {
                const QString step_file = qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_wire.stp");
                const QString step_error = export_file(*doc, step_file, QStringLiteral("step"), QStringLiteral("ap214"), QStringLiteral("mm"), true);
                say(QStringLiteral("STEP with wireframe: error [%1]").arg(step_error));
            }
            const QString file = qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_part.igs");
            const QString error = export_file(*doc, file, QStringLiteral("iges"), QStringLiteral("ap214"), QStringLiteral("mm"), true);
            QFile written(file);
            written.open(QIODevice::ReadOnly);
            QMap<QString, int> kinds;
            for (const QByteArray &line : written.readAll().split(char(10))) {
                if (line.size() >= 73 && line.at(72) == 'D') {
                    const QString type = QString::fromLatin1(line.left(8)).trimmed();
                    if (!type.isEmpty() && type.at(0).isDigit()) {
                        kinds[type] += 1;
                    }
                }
            }
            QStringList counted;
            for (auto it = kinds.begin(); it != kinds.end(); ++it) {
                counted << QStringLiteral("%1 x%2").arg(it.key()).arg(it.value());
            }
            say(QStringLiteral("part IGES: error [%1], directory entries by type: %2").arg(error, counted.join(QStringLiteral(", "))));
        }
        dump(QModelIndex(), 0);
        say(QStringLiteral("geo sets: %1").arg(QString::fromUtf8(QJsonDocument(geo_sets(*doc)).toJson(QJsonDocument::Compact)).left(300)));
        doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_view.png"));
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_AXISSYS")) {
        // An axis system at a corner with Z along an edge and X along another (as the dialog sends it), the view, and the dialog opened on it.
        const QStringList bodies = body_uids_in(*doc->document);
        const QJsonArray edges = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"edges","body":"%1"})").arg(bodies.value(0)).toUtf8().constData()))).array();
        const auto ref = [&](int k) { return QJsonObject{{QStringLiteral("body"), bodies.value(0)}, {QStringLiteral("edge"), edges.at(k).toObject().value(QStringLiteral("name")).toString()}}; };
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coordinate_system")},
                                                                         {QStringLiteral("origin"), QJsonObject{{QStringLiteral("point"), QJsonArray{100, 0, 0}}}},
                                                                         {QStringLiteral("z_axis"), ref(1)}, {QStringLiteral("x_axis"), ref(2)},
                                                                         {QStringLiteral("flip_z"), false}, {QStringLiteral("flip_x"), false}}}}).toStdString()))).object();
        const QString uid = answer.value(QStringLiteral("uid")).toString();
        const QJsonObject datum = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toUtf8().constData()))).object();
        say(QStringLiteral("answer: %1").arg(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact)).left(120)));
        say(QStringLiteral("datum: %1").arg(QString::fromUtf8(QJsonDocument(datum).toJson(QJsonDocument::Compact)).left(260)));
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        QEventLoop settle;
        QTimer::singleShot(700, &settle, &QEventLoop::quit);
        settle.exec();
        doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_view.png"));
        axis_system_dialog(*doc, uid);
        QEventLoop reopen;
        QTimer::singleShot(600, &reopen, &QEventLoop::quit);
        reopen.exec();
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Axis System Definition"))) {
                QStringList fields;
                for (QLineEdit *edit : top->findChildren<QLineEdit *>()) {
                    fields << QStringLiteral("[%1]").arg(edit->text());
                }
                say(QStringLiteral("dialog fields: %1").arg(fields.join(QLatin1Char(' '))));
                top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_dlg.png"));
            }
        }
        // A point 10, 20, 30 in that axis system, then the point edited: the coordinates must come back as typed
        point_dialog();
        QEventLoop point_wait;
        QTimer::singleShot(600, &point_wait, &QEventLoop::quit);
        point_wait.exec();
        QWidget *point_box = nullptr;
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Point Definition"))) {
                point_box = top;
            }
        }
        if (point_box != nullptr) {
            QList<QDoubleSpinBox *> spins;
            for (QDoubleSpinBox *box : point_box->findChildren<QDoubleSpinBox *>()) {
                if (box->isVisibleTo(point_box)) {
                    spins << box;
                }
            }
            const double values[3] = {10, 20, 30};
            for (int i = 0; i < 3 && i < spins.size(); ++i) {
                spins[i]->setValue(values[i]);
            }
            for (QComboBox *combo : point_box->findChildren<QComboBox *>()) {
                const int at = combo->findData(uid);
                if (at >= 0) {
                    combo->setCurrentIndex(at);
                }
            }
            for (QPushButton *button : point_box->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), QStringLiteral("OK"))) {
                    button->click();
                }
            }
            QEventLoop made_wait;
            QTimer::singleShot(600, &made_wait, &QEventLoop::quit);
            made_wait.exec();
            for (auto it = doc->point_meta.begin(); it != doc->point_meta.end(); ++it) {
                const QJsonObject datum2 = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(it.key()).toUtf8().constData()))).object();
                say(QStringLiteral("point %1 absolute: %2").arg(it.key(), QString::fromUtf8(QJsonDocument(datum2.value(QStringLiteral("point")).toArray()).toJson(QJsonDocument::Compact))));
                edit_construction(*doc, it.key());
                QEventLoop again;
                QTimer::singleShot(600, &again, &QEventLoop::quit);
                again.exec();
                for (QWidget *top : QApplication::topLevelWidgets()) {
                    if (shown_as(top->windowTitle(), QStringLiteral("Point Definition")) && top != point_box) {
                        QStringList shown;
                        for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                            if (box->isVisibleTo(top)) {
                                shown << QString::number(box->value());
                            }
                        }
                        QStringList combos;
                        for (QComboBox *combo : top->findChildren<QComboBox *>()) {
                            combos << combo->currentText();
                        }
                        say(QStringLiteral("point edit shows: %1 | %2").arg(shown.join(QStringLiteral(", ")), combos.join(QStringLiteral(" | "))));
                    }
                }
            }
            // The axis system moved (its origin to 0, 0, 0): the point must follow, in one undo step with the move
            const auto depth_and_label = [&] {
                const QJsonObject d = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})"))).object();
                return QStringLiteral("undo depth %1, label %2").arg(d.value(QStringLiteral("undo_depth")).toInt()).arg(d.value(QStringLiteral("undo")).toString());
            };
            say(QStringLiteral("before the move: %1").arg(depth_and_label()));
            doc->document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), uid},
                                                            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("coordinate_system")},
                                                                                                {QStringLiteral("origin"), QJsonObject{{QStringLiteral("point"), QJsonArray{0, 0, 0}}}},
                                                                                                {QStringLiteral("z_axis"), ref(1)}, {QStringLiteral("x_axis"), ref(2)}}}}).toStdString());
            say(QStringLiteral("after the move: %1").arg(depth_and_label()));
            refresh_document(*doc, false);
            for (auto it = doc->point_meta.begin(); it != doc->point_meta.end(); ++it) {
                const QJsonObject datum3 = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(it.key()).toUtf8().constData()))).object();
                say(QStringLiteral("point %1 after the move: %2").arg(it.key(), QString::fromUtf8(QJsonDocument(datum3.value(QStringLiteral("point")).toArray()).toJson(QJsonDocument::Compact))));
            }
            say(QStringLiteral("after the follow: %1").arg(depth_and_label()));
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_POINTLINE")) {
        // A line of the part (a segment 0,0,0 to 100,0,0 with its range) picked as the curve of a point 30 mm along it.
        const auto point = [](double x, double y, double z) { return QJsonObject{{QStringLiteral("point"), QJsonArray{x, y, z}}}; };
        const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_axis")},
                                                                         {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")}, {QStringLiteral("point1"), point(0, 0, 0)}, {QStringLiteral("point2"), point(100, 0, 0)}}}}}}).toStdString()))).object();
        const QString uid = made.value(QStringLiteral("uid")).toString();
        doc->line_meta.insert(uid, QJsonObject{{QStringLiteral("length"), true}, {QStringLiteral("start"), 0}, {QStringLiteral("end"), 0},
                                               {QStringLiteral("points"), QJsonArray{point(0, 0, 0), point(100, 0, 0)}}});
        const auto segment = line_segment(*doc, uid);
        say(QStringLiteral("line %1 segment: %2").arg(uid, segment ? QStringLiteral("(%1,%2,%3)-(%4,%5,%6)").arg(segment->first[0]).arg(segment->first[1]).arg(segment->first[2]).arg(segment->second[0]).arg(segment->second[1]).arg(segment->second[2]) : QStringLiteral("none")));
        point_dialog();
        QEventLoop wait;
        QTimer::singleShot(500, &wait, &QEventLoop::quit);
        wait.exec();
        QWidget *dialog = nullptr;
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Point Definition"))) {
                dialog = top;
            }
        }
        if (dialog == nullptr || !doc->construction_listener) {
            say(QStringLiteral("no dialog or no listener"));
            return;
        }
        {
            // The kernel's centre of a circular edge, and a point 10 mm along a straight edge both ways
            const QStringList bodies = body_uids_in(*doc->document);
            const QJsonArray edges = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                         QStringLiteral(R"({"query":"edges","body":"%1"})").arg(bodies.value(0)).toUtf8().constData()))).array();
            QString circle, straight;
            for (const QJsonValue &value : edges) {
                const QJsonObject edge = value.toObject();
                if (circle.isEmpty() && edge.value(QStringLiteral("curve")).toString() == QLatin1String("circle")) {
                    circle = edge.value(QStringLiteral("name")).toString();
                }
                if (straight.isEmpty() && edge.value(QStringLiteral("curve")).toString() == QLatin1String("line")) {
                    straight = edge.value(QStringLiteral("name")).toString();
                }
            }
            const auto make_point = [&](const QJsonObject &definition, const QString &label) {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
                    command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                             {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_point")}, {QStringLiteral("definition"), definition}}}}).toStdString()))).object();
                const QJsonObject datum = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                              QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(answer.value(QStringLiteral("uid")).toString()).toUtf8().constData()))).object();
                say(QStringLiteral("%1: error %2 point %3").arg(label, answer.value(QStringLiteral("error")).toString(), QString::fromUtf8(QJsonDocument(datum.value(QStringLiteral("point")).toArray()).toJson(QJsonDocument::Compact))));
            };
            make_point(QJsonObject{{QStringLiteral("type"), QStringLiteral("center")}, {QStringLiteral("entity"), QJsonObject{{QStringLiteral("body"), bodies.value(0)}, {QStringLiteral("edge"), circle}}}}, QStringLiteral("circle centre"));
            make_point(QJsonObject{{QStringLiteral("type"), QStringLiteral("along_path")}, {QStringLiteral("path"), QJsonObject{{QStringLiteral("body"), bodies.value(0)}, {QStringLiteral("edges"), QJsonArray{straight}}}},
                                   {QStringLiteral("distance"), 10.0}, {QStringLiteral("physical"), true}}, QStringLiteral("along edge"));
        }
        doc->construction_listener(uid);
        for (QDoubleSpinBox *box : dialog->findChildren<QDoubleSpinBox *>()) {
            if (box->suffix() == QLatin1String(" mm") && box->maximum() > 1000 && box->isVisibleTo(dialog) && box->decimals() == 3 && box->minimum() == 0.0) {
                box->setValue(30.0);
            }
        }
        say(QStringLiteral("curve field: %1").arg(dialog->findChildren<QLineEdit *>().value(0) ? dialog->findChildren<QLineEdit *>().value(0)->text() : QString()));
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (shown_as(button->text(), QStringLiteral("OK"))) {
                button->click();
            }
        }
        QEventLoop settle;
        QTimer::singleShot(600, &settle, &QEventLoop::quit);
        settle.exec();
        const QJsonArray datums = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"datums"})"))).array();
        for (const QJsonValue &value : datums) {
            const QJsonObject datum = value.toObject();
            if (datum.value(QStringLiteral("type")).toString() == QLatin1String("point")) {
                say(QStringLiteral("point %1: %2").arg(datum.value(QStringLiteral("uid")).toString(), QString::fromUtf8(QJsonDocument(datum.value(QStringLiteral("point")).toArray()).toJson(QJsonDocument::Compact))));
            }
        }
        say(QStringLiteral("point_meta: %1").arg(QString::fromUtf8(QJsonDocument(doc->point_meta).toJson(QJsonDocument::Compact)).left(200)));
        for (auto it = doc->point_meta.begin(); it != doc->point_meta.end(); ++it) {
            edit_construction(*doc, it.key());   // a double click on the point in the tree
            QEventLoop reopen;
            QTimer::singleShot(600, &reopen, &QEventLoop::quit);
            reopen.exec();
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (shown_as(top->windowTitle(), QStringLiteral("Point Definition")) && top != dialog) {
                    QStringList fields;
                    for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                        if (box->isVisibleTo(top)) {
                            fields << QStringLiteral("%1%2").arg(box->value()).arg(box->isEnabled() ? QString() : QStringLiteral(" (grey)"));
                        }
                    }
                    say(QStringLiteral("edit opens on: %1 | lengths: %2").arg(top->findChild<QComboBox *>()->currentText(), fields.join(QStringLiteral(", "))));
                }
            }
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_LINEKERNEL")) {
        // The Line dialog from its fields to the kernel's `line`: Point-Point with an End and Point-Direction turned round, each confirmed, the
        // first reopened; then what the part holds, the wireframe as it is exported, and the view.
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const auto ask = [doc](const QString &json) { return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString()))); };
        const auto add_point = [doc](double x, double y, double z) {
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_point")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("point"), QJsonArray{x, y, z}}}}};
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
                                               command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toStdString())))
                .object().value(QStringLiteral("uid")).toString();
        };
        const QString p1 = add_point(-60, -60, 40), p2 = add_point(60, 60, 40);
        refresh_document(*doc, false);
        const auto find_dialog = []() -> QWidget * {
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (shown_as(top->windowTitle(), QStringLiteral("Line Definition")) && top->isVisible()) {
                    return top;
                }
            }
            return nullptr;
        };
        const auto press = [](QWidget *dialog, const QString &text) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), text) && button->isVisibleTo(dialog)) {
                    button->click();
                    return;
                }
            }
        };
        const auto lengths = [](QWidget *dialog) {
            QList<QDoubleSpinBox *> shown;
            for (QDoubleSpinBox *box : dialog->findChildren<QDoubleSpinBox *>()) {
                if (box->isEnabled() && box->isVisibleTo(dialog)) {
                    shown << box;
                }
            }
            return shown;
        };
        const auto report = [&] {
            for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
                const QString uid = row.toObject().value(QStringLiteral("uid")).toString();
                if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("line")) {
                    const QJsonObject feature = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object();
                    const auto segment = line_segment(*doc, uid);
                    say(QStringLiteral("  %1 %2: (%3) def %4").arg(uid, feature.value(QStringLiteral("name")).toString(),
                        segment ? QStringLiteral("%1,%2,%3 - %4,%5,%6").arg(segment->first[0]).arg(segment->first[1]).arg(segment->first[2]).arg(segment->second[0]).arg(segment->second[1]).arg(segment->second[2]) : QStringLiteral("none"),
                        QString::fromUtf8(QJsonDocument(feature.value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact))));
                }
            }
            say(QStringLiteral("  wireframe items: %1").arg(wireframe_items(*doc).size()));
        };
        const auto confirm = [&](const QString &what) {
            if (QWidget *open = find_dialog()) {
                press(open, QStringLiteral("OK"));
            }
            pause(700);
            QStringList texts;
            if (QWidget *open = find_dialog()) {
                for (QLabel *label : open->findChildren<QLabel *>()) {
                    if (label->wordWrap()) {
                        texts << label->text();
                    }
                }
                open->close();
            }
            say(QStringLiteral("%1: %2").arg(what, texts.isEmpty() ? QStringLiteral("confirmed") : texts.join(QLatin1Char(' '))));
        };
        line_dialog(*doc);
        pause(400);
        QWidget *dialog = find_dialog();
        if (dialog == nullptr || !doc->construction_listener) {
            say(QStringLiteral("no dialog or no listener"));
            return;
        }
        doc->construction_listener(p1);
        doc->construction_listener(p2);
        if (!lengths(dialog).isEmpty()) {
            lengths(dialog).last()->setValue(15.0);   // End
        }
        confirm(QStringLiteral("Point-Point, End 15"));
        report();
        line_dialog(*doc);
        pause(400);
        dialog = find_dialog();
        dialog->findChild<QComboBox *>()->setCurrentIndex(1);
        pause(200);
        doc->construction_listener(p1);
        press(dialog, QStringLiteral("Z"));
        press(dialog, QStringLiteral("Reverse Direction"));
        confirm(QStringLiteral("Point-Direction Z turned"));
        report();
        QString first_line;
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            if (first_line.isEmpty() && row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("line")) {
                first_line = row.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        edit_construction(*doc, first_line);
        pause(600);
        if ((dialog = find_dialog()) != nullptr) {
            QStringList shown;
            for (QDoubleSpinBox *box : lengths(dialog)) {
                shown << QString::number(box->value());
            }
            say(QStringLiteral("edit opens with lengths %1").arg(shown.join(QStringLiteral(", "))));
            if (!lengths(dialog).isEmpty()) {
                lengths(dialog).first()->setValue(10.0);   // Start
            }
            confirm(QStringLiteral("edit, Start 10"));
        } else {
            say(QStringLiteral("edit dialog did not open"));
        }
        report();
        // The Extruded Surface from a line: the line as the profile, the Z axis the direction; confirmed, reopened and changed.
        {
            const auto surface_window = []() -> QWidget * {
                for (QWidget *top : QApplication::topLevelWidgets()) {
                    if (shown_as(top->windowTitle(), QStringLiteral("Extruded Surface Definition")) && top->isVisible()) {
                        return top;
                    }
                }
                return nullptr;
            };
            const auto surfaces = [&](const QString &what) {
                QStringList defs;
                for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
                    if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("curve_extrude")) {
                        defs << QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(row.toObject().value(QStringLiteral("uid")).toString())).object().value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact));
                    }
                }
                QStringList areas;
                for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
                    areas << QStringLiteral("%1 area %2").arg(body.toObject().value(QStringLiteral("uid")).toString()).arg(body.toObject().value(QStringLiteral("area")).toDouble());
                }
                say(QStringLiteral("%1: %2 | %3").arg(what, defs.join(QLatin1Char(' ')), areas.join(QStringLiteral(", "))));
            };
            surface_extrude_dialog(*doc);
            pause(400);
            if (QWidget *open = surface_window()) {
                doc->construction_listener(first_line);
                press(open, QStringLiteral("X"));
                press(open, QStringLiteral("OK"));
                pause(900);
                say(QStringLiteral("surface dialog after OK: %1").arg(surface_window() == nullptr ? QStringLiteral("closed") : surface_window()->findChildren<QLabel *>().last()->text()));
            }
            surfaces(QStringLiteral("surface"));
            QString made;
            for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
                if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("curve_extrude")) {
                    made = row.toObject().value(QStringLiteral("uid")).toString();
                }
            }
            if (!made.isEmpty()) {
                surface_extrude_dialog(*doc, made);
                pause(500);
                if (QWidget *open = surface_window()) {
                    QStringList fields;
                    for (QLineEdit *edit : open->findChildren<QLineEdit *>()) {
                        fields << edit->text();
                    }
                    say(QStringLiteral("surface edit opens on: %1").arg(fields.join(QStringLiteral(" | "))));
                    for (QCheckBox *box : open->findChildren<QCheckBox *>()) {
                        box->setChecked(true);   // Mirrored Extent
                    }
                    press(open, QStringLiteral("OK"));
                    pause(900);
                }
                surfaces(QStringLiteral("surface mirrored"));
            }
        }
        pause(500);
        doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_view.png"));
        grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_window.png"));
        say(QStringLiteral("done"));
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_LINEPICK")) {
        // The Line dialog driven with mouse events on the view: a vertex for the point, then an edge for the direction.
        line_dialog(*doc);
        QEventLoop wait;
        QTimer::singleShot(500, &wait, &QEventLoop::quit);
        wait.exec();
        QWidget *dialog = nullptr;
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Line Definition"))) {
                dialog = top;
            }
        }
        if (dialog == nullptr) {
            say(QStringLiteral("no dialog"));
            return;
        }
        dialog->findChild<QComboBox *>()->setCurrentIndex(1);
        const auto pause = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const auto click = [&](QWidget *target, const QPoint &at) {
            QMouseEvent move(QEvent::MouseMove, at, target->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target, &move);   // the view finds what lies under the cursor on the move, the click takes it
            pause(300);
            QMouseEvent press(QEvent::MouseButtonPress, at, target->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(target, &press);
            pause(150);
            QMouseEvent release(QEvent::MouseButtonRelease, at, target->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target, &release);
            pause(400);
        };
        const QSize size = doc->viewer->size();
        say(QStringLiteral("view %1 x %2").arg(size.width()).arg(size.height()));
        const auto scaled = [&](double x, double y) { return QPoint(int(x * size.width() / 1493.0), int(y * size.height() / 860.0)); };
        const auto report = [&](const QString &what) {
            QStringList fields;
            for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                if (edit->isEnabled() && edit->isVisibleTo(dialog)) {
                    fields << QStringLiteral("[%1|%2]").arg(edit->placeholderText().left(14), edit->text());
                }
            }
            QString status;
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (label->text().size() > 3 && !label->text().endsWith(QLatin1Char(':'))) {
                    status = label->text();
                }
            }
            QStringList picks;
            for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
                picks << name.kind + QLatin1Char(' ') + name.name.left(24);
            }
            say(QStringLiteral("%1: %2 status: %3 | picks: %4").arg(what, fields.join(QLatin1Char(' ')), status, picks.join(QStringLiteral("; "))));
        };
        if (qEnvironmentVariable("CADCAT_DEBUG_LINEPICK") == QLatin1String("2")) {
            // Point-Point between two corners of the top face, 5 mm beyond the first, a Preview, and the view
            dialog->findChild<QComboBox *>()->setCurrentIndex(0);
            click(doc->viewer, scaled(1313, 332));
            click(doc->viewer, scaled(745, 657));
            report(QStringLiteral("two vertices"));
            QList<QDoubleSpinBox *> boxes = dialog->findChildren<QDoubleSpinBox *>();
            QList<QDoubleSpinBox *> enabled;
            for (QDoubleSpinBox *box : boxes) {
                if (box->isEnabled() && box->isVisibleTo(dialog)) {
                    enabled << box;
                }
            }
            say(QStringLiteral("editable lengths on the page: %1").arg(enabled.size()));
            if (!enabled.isEmpty()) {
                enabled.first()->setValue(5.0);
            }
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), QStringLiteral("Preview"))) {
                    button->click();
                }
            }
            pause(800);
            report(QStringLiteral("after the preview"));
            say(QStringLiteral("line_meta: %1").arg(QString::fromUtf8(QJsonDocument(doc->line_meta).toJson(QJsonDocument::Compact))));
            doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_pp.png"));
            // OK, then the line opened again as a double click would, and where its points lie according to the references
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), QStringLiteral("OK"))) {
                    button->click();
                }
            }
            pause(600);
            for (auto it = doc->line_meta.begin(); it != doc->line_meta.end(); ++it) {
                for (const QJsonValue &ref : it.value().toObject().value(QStringLiteral("points")).toArray()) {
                    const auto at = point_of_reference(*doc->document, ref);
                    say(QStringLiteral("line %1 point %2: %3").arg(it.key(), QString::fromUtf8(QJsonDocument(ref.toObject()).toJson(QJsonDocument::Compact)).left(60),
                                                                  at ? QStringLiteral("%1, %2, %3").arg((*at)[0]).arg((*at)[1]).arg((*at)[2]) : QStringLiteral("not found")));
                }
                edit_construction(*doc, it.key());
                pause(600);
                for (QWidget *top : QApplication::topLevelWidgets()) {
                    if (shown_as(top->windowTitle(), QStringLiteral("Line Definition")) && top != dialog) {
                        QStringList fields;
                        for (QLineEdit *edit : top->findChildren<QLineEdit *>()) {
                            if (edit->isEnabled() && edit->isVisibleTo(top)) {
                                fields << edit->text();
                            }
                        }
                        say(QStringLiteral("edit dialog fields: %1").arg(fields.join(QStringLiteral(" | "))));
                        for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                            if (box->isEnabled() && box->isVisibleTo(top)) {
                                say(QStringLiteral("  length field %1").arg(box->value()));
                            }
                        }
                    }
                }
            }
            return;
        }
        report(QStringLiteral("start"));
        click(doc->viewer, scaled(1313, 332));   // the right corner of the top face
        report(QStringLiteral("after the vertex"));
        click(doc->viewer, scaled(1029, 494));   // the top front-right edge
        report(QStringLiteral("after the edge"));
        click(doc->viewer, scaled(1029, 600));   // the front-right face
        report(QStringLiteral("after the face"));
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_LINE")) {
        // The kernel's axes as the Line dialog sends them, then the dialog's six forms grabbed one by one.
        const QStringList bodies = body_uids_in(*doc->document);
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"normal":[0,0,1],"normal_tolerance":0.001})").arg(bodies.value(0)).toUtf8().constData()))).object().value(QStringLiteral("faces")).toArray();
        const QJsonValue face = faces.at(0).toObject().value(QStringLiteral("names")).toArray().at(0);
        const auto point = [](double x, double y, double z) { return QJsonObject{{QStringLiteral("point"), QJsonArray{x, y, z}}}; };
        const QJsonObject definitions[] = {
            {{QStringLiteral("type"), QStringLiteral("two_points")}, {QStringLiteral("point1"), point(0, 0, 0)}, {QStringLiteral("point2"), point(10, 20, 30)}},
            {{QStringLiteral("type"), QStringLiteral("normal_to_face_at_point")}, {QStringLiteral("face"), QJsonObject{{QStringLiteral("body"), bodies.value(0)}, {QStringLiteral("face"), face}}}, {QStringLiteral("point"), point(50, 50, 0)}},
            {{QStringLiteral("type"), QStringLiteral("normal_to_face_at_point")}, {QStringLiteral("face"), QStringLiteral("xy")}, {QStringLiteral("point"), point(5, 5, 5)}},
            {{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("origin"), QJsonArray{1, 2, 3}}, {QStringLiteral("direction"), QJsonArray{0, 0, -1}}},
            {{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("origin"), QJsonArray{20, 20, -15}}, {QStringLiteral("direction"), QJsonArray{0.6, 0.3, 1}}},
            {{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("origin"), QJsonArray{30, 80, -15}}, {QStringLiteral("direction"), QJsonArray{1, 0, 0.1}}}};
        for (const QJsonObject &definition : definitions) {
            try {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
                    command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                             {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_axis")}, {QStringLiteral("definition"), definition}}}}).toStdString()))).object();
                const QString uid = answer.value(QStringLiteral("uid")).toString();
                const QJsonObject datum = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toUtf8().constData()))).object();
                say(QStringLiteral("%1: error %2 datum %3").arg(definition.value(QStringLiteral("type")).toString(), answer.value(QStringLiteral("error")).toString(),
                                                                 QString::fromUtf8(QJsonDocument(datum).toJson(QJsonDocument::Compact)).left(160)));
            } catch (const KernelError &error) {
                say(QStringLiteral("refused: %1").arg(QString::fromStdString(error.what()).left(200)));
            }
        }
        refresh_document(*doc, false);
        {
            QEventLoop show_axes;
            QTimer::singleShot(600, &show_axes, &QEventLoop::quit);
            show_axes.exec();
        }
        doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_view.png"));   // the axes seen through the body?
        doc->viewer->select_body(QStringLiteral("construct:F6"));
        {
            QEventLoop show_selected;
            QTimer::singleShot(600, &show_selected, &QEventLoop::quit);
            show_selected.exec();
        }
        doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_sel.png"));   // a selected line seen through the body?
        line_dialog(*doc);
        QEventLoop wait;
        QTimer::singleShot(400, &wait, &QEventLoop::quit);
        wait.exec();
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Line Definition"))) {
                QComboBox *type = top->findChild<QComboBox *>();
                for (int i = 0; i < 6 && type != nullptr; ++i) {   // every form
                    type->setCurrentIndex(i);
                    QEventLoop settle;
                    QTimer::singleShot(150, &settle, &QEventLoop::quit);
                    settle.exec();
                    top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_%1.png").arg(i));
                }
            }
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SHELL")) {
        // A shell as the Shell dialog sends it (the top face removed, 3 mm inside), then the dialog opened on it.
        const QStringList bodies = body_uids_in(*doc->document);
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"normal":[0,0,1],"normal_tolerance":0.001})").arg(bodies.value(0)).toUtf8().constData()))).object().value(QStringLiteral("faces")).toArray();
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("shell")}, {QStringLiteral("body"), bodies.value(0)},
                                                                         {QStringLiteral("faces"), QJsonArray{faces.at(0).toObject().value(QStringLiteral("names")).toArray().at(0)}},
                                                                         {QStringLiteral("inside"), 3.0}, {QStringLiteral("outside"), 0.0}, {QStringLiteral("tangent_chain"), true}}}}).toStdString()))).object();
        say(QStringLiteral("answer: %1").arg(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact))));
        doc->feature_body.insert(answer.value(QStringLiteral("uid")).toString(), bodies.value(0));
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        shell_dialog(*doc, answer.value(QStringLiteral("uid")).toString());
        QEventLoop wait;
        QTimer::singleShot(400, &wait, &QEventLoop::quit);
        wait.exec();
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Shell Definition"))) {
                top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".png"));
                for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                    say(QStringLiteral("field: %1").arg(box->value()));
                }
            }
        }
        const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"properties"})"))).object();
        say(QStringLiteral("volume: %1").arg(properties.value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble(), 0, 'f', 2));
        return;
    }
    if (qEnvironmentVariable("CADCAT_DEBUG_DRAFT") == QLatin1String("split")) {
        // A plane half-way up the block, then the side face drafted about it: whole, on one side (angle2 0), on the other (flip), on both.
        const QStringList bodies = body_uids_in(*doc->document);
        const auto volume = [&] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"properties"})"))).object()
                .value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble();
        };
        const auto name_of = [&](const QJsonObject &o) { return o.value(QStringLiteral("name")).toString(); };
        const QJsonObject plane_answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_plane")},
                                                                         {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("offset")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("distance"), -15.0}}}}}}).toStdString()))).object();
        say(QStringLiteral("plane: %1").arg(QString::fromUtf8(QJsonDocument(plane_answer).toJson(QJsonDocument::Compact))));
        const QString plane = plane_answer.value(QStringLiteral("uid")).toString();
        const double before = volume();
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"normal":[1,0,0],"normal_tolerance":0.001})").arg(bodies.value(0)).toUtf8().constData()))).object().value(QStringLiteral("faces")).toArray();
        const QJsonValue face = faces.at(0).toObject().value(QStringLiteral("names")).toArray().at(0);
        say(QStringLiteral("volume before %1").arg(before, 0, 'f', 2));
        struct Case { const char *label; bool symmetric; QJsonValue angle2; bool flip; };
        const Case cases[] = {{"whole", false, QJsonValue(), false}, {"angle2 1e-4", false, 1e-4, false}, {"angle2 1e-4 flip", false, 1e-4, true},
                              {"angle2 1e-7", false, 1e-7, false}, {"angle2 1e-10", false, 1e-10, false}};
        for (const Case &c : cases) {
            QJsonObject def{{QStringLiteral("type"), QStringLiteral("draft")}, {QStringLiteral("body"), bodies.value(0)}, {QStringLiteral("faces"), QJsonArray{face}},
                            {QStringLiteral("plane"), plane}, {QStringLiteral("angle"), 5.0 * M_PI / 180.0}, {QStringLiteral("symmetric"), c.symmetric},
                            {QStringLiteral("flip"), c.flip}, {QStringLiteral("tangent_chain"), true}};
            if (!c.angle2.isNull()) {
                def.insert(QStringLiteral("angle2"), c.angle2);
            }
            try {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
                    command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toStdString()))).object();
                say(QStringLiteral("%1: error %2, volume change %3").arg(QString::fromLatin1(c.label), answer.value(QStringLiteral("error")).toString(), QString::number(volume() - before, 'f', 1)));
                const QJsonArray after = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                             QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"max_area":4000})").arg(bodies.value(0)).toUtf8().constData()))).object().value(QStringLiteral("faces")).toArray();
                for (const QJsonValue &f : after) {
                    const QJsonObject fo = f.toObject();
                    const QJsonArray n = fo.value(QStringLiteral("normal")).toArray();
                    const QJsonObject bb = fo.value(QStringLiteral("bbox")).toObject();
                    if (n.size() == 3 && std::abs(n.at(0).toDouble() - 1.0) < 0.2 && std::abs(n.at(2).toDouble()) > 1e-9) {
                        say(QStringLiteral("   face %1 normal z %2 z from %3 to %4").arg(fo.value(QStringLiteral("names")).toArray().at(0).toString()).arg(n.at(2).toDouble(), 0, 'g', 4)
                                .arg(bb.value(QStringLiteral("min")).toArray().at(2).toDouble()).arg(bb.value(QStringLiteral("max")).toArray().at(2).toDouble()));
                    }
                }
                doc->document->command(R"({"cmd":"undo"})");
            } catch (const KernelError &error) {
                say(QStringLiteral("%1: refused: %2").arg(QString::fromLatin1(c.label), QString::fromStdString(error.what()).left(200)));
            }
        }
        (void)name_of;
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_DRAFT")) {
        // A draft as the Draft dialog sends it (the face looking along +x, about the xy plane), then the dialog opened on it.
        const QStringList bodies = body_uids_in(*doc->document);
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"normal":[1,0,0],"normal_tolerance":0.001})").arg(bodies.value(0)).toUtf8().constData()))).object().value(QStringLiteral("faces")).toArray();
        say(QStringLiteral("faces looking along x: %1 %2").arg(faces.size()).arg(QString::fromStdString(doc->document->query(
            QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"normal":[1,0,0],"normal_tolerance":0.001})").arg(bodies.value(0)).toUtf8().constData()).substr(0, 300))));
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("draft")}, {QStringLiteral("body"), bodies.value(0)},
                                                                         {QStringLiteral("faces"), QJsonArray{faces.at(0).toObject().value(QStringLiteral("names")).toArray().at(0)}},
                                                                         {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("angle"), 5.0 * M_PI / 180.0},
                                                                         {QStringLiteral("symmetric"), false}, {QStringLiteral("flip"), false}, {QStringLiteral("tangent_chain"), true}}}}).toStdString()))).object();
        say(QStringLiteral("answer: %1").arg(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact))));
        doc->feature_body.insert(answer.value(QStringLiteral("uid")).toString(), bodies.value(0));
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        draft_dialog(*doc, answer.value(QStringLiteral("uid")).toString());
        QEventLoop wait;
        QTimer::singleShot(400, &wait, &QEventLoop::quit);
        wait.exec();
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Draft Definition"))) {
                top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".png"));
                for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                    say(QStringLiteral("angle field: %1").arg(box->value()));
                }
                for (QComboBox *combo : top->findChildren<QComboBox *>()) {
                    say(QStringLiteral("combo: %1").arg(combo->currentText()));
                }
            }
        }
        const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"properties"})"))).object();
        say(QStringLiteral("volume: %1").arg(properties.value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble(), 0, 'f', 2));
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CHAMFER")) {
        // A chamfer as the Chamfer dialog sends it (angle mode, or lengths with CADCAT_DEBUG_CHAMFER=2), then the dialog opened on it.
        const QStringList bodies = body_uids_in(*doc->document);
        const QJsonArray edges = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"edges","body":"%1"})").arg(bodies.value(0)).toUtf8().constData()))).array();
        const bool two = qEnvironmentVariable("CADCAT_DEBUG_CHAMFER") == QLatin1String("2");
        const QJsonObject size = two ? QJsonObject{{QStringLiteral("type"), QStringLiteral("two_distances")}, {QStringLiteral("distance1"), 4.0}, {QStringLiteral("distance2"), 2.0}}
                                     : QJsonObject{{QStringLiteral("type"), QStringLiteral("distance_angle")}, {QStringLiteral("distance"), 3.0}, {QStringLiteral("angle"), M_PI / 4.0}};
        const QJsonObject set{{QStringLiteral("size"), size}, {QStringLiteral("tangent_chain"), true}, {QStringLiteral("flip"), false},
                              {QStringLiteral("edges"), QJsonArray{edges.at(0).toObject().value(QStringLiteral("name"))}}};
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("chamfer")}, {QStringLiteral("body"), bodies.value(0)},
                                                                         {QStringLiteral("sets"), QJsonArray{set}}}}}).toStdString()))).object();
        say(QStringLiteral("answer: %1").arg(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact))));
        doc->feature_body.insert(answer.value(QStringLiteral("uid")).toString(), bodies.value(0));
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        open_dress_panel(*doc, answer.value(QStringLiteral("uid")).toString(), 3);
        QEventLoop wait;
        QTimer::singleShot(400, &wait, &QEventLoop::quit);
        wait.exec();
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (shown_as(top->windowTitle(), QStringLiteral("Chamfer Definition"))) {
                top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".png"));
                for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                    say(QStringLiteral("field: %1 visible %2").arg(box->value()).arg(box->isVisibleTo(top)));
                }
            }
        }
        const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"properties"})"))).object();
        say(QStringLiteral("volume: %1").arg(properties.value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble(), 0, 'f', 2));
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_FILLET")) {
        // A fillet as the Edge Fillet dialog sends it, then its row in the tree, then the dialog opened on it again.
        const QStringList bodies = body_uids_in(*doc->document);
        const QJsonArray edges = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"edges","body":"%1"})").arg(bodies.value(0)).toUtf8().constData()))).array();
        say(QStringLiteral("body %1, %2 edges").arg(bodies.value(0)).arg(edges.size()));
        for (int k = 0; k < edges.size() && k < 18; ++k) {
            const NgViewer::ChainInfo chain = doc->viewer->chain_of(bodies.value(0), edges.at(k).toObject().value(QStringLiteral("name")).toString(), {0.0, 0.5, 1.0});
            say(QStringLiteral("edge %1 (%2, %3): chain ok %4 open %5 length %6 first (%7,%8,%9) last (%10,%11,%12) vertices %13 | %14")
                    .arg(k).arg(edges.at(k).toObject().value(QStringLiteral("curve")).toString()).arg(edges.at(k).toObject().value(QStringLiteral("length")).toDouble(), 0, 'f', 1)
                    .arg(chain.ok).arg(chain.open).arg(chain.length, 0, 'f', 2)
                    .arg(chain.first[0], 0, 'f', 1).arg(chain.first[1], 0, 'f', 1).arg(chain.first[2], 0, 'f', 1)
                    .arg(chain.last[0], 0, 'f', 1).arg(chain.last[1], 0, 'f', 1).arg(chain.last[2], 0, 'f', 1)
                    .arg(chain.first_vertex.isEmpty() ? QStringLiteral("-") : QStringLiteral("named")).arg(chain.last_vertex.isEmpty() ? QStringLiteral("-") : QStringLiteral("named")));
        }
        QJsonObject size_def{{QStringLiteral("type"), QStringLiteral("constant")}, {QStringLiteral("radius"), 3.0}};
        if (qEnvironmentVariableIsSet("CADCAT_DEBUG_FILLET_KIND")) {
            size_def = QJsonObject{{QStringLiteral("type"), QStringLiteral("variable")}, {QStringLiteral("start"), 2.0}, {QStringLiteral("end"), 6.0},
                                   {QStringLiteral("mid"), QJsonArray{QJsonObject{{QStringLiteral("position"), 0.5}, {QStringLiteral("radius"), 4.0}}}}};
        }
        QJsonObject set{{QStringLiteral("size"), size_def},
                        {QStringLiteral("tangent_chain"), true}, {QStringLiteral("edges"), QJsonArray{edges.at(0).toObject().value(QStringLiteral("name"))}}};
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fillet")}, {QStringLiteral("body"), bodies.value(0)},
                                                                         {QStringLiteral("sets"), QJsonArray{set}}}}}).toStdString()))).object();
        say(QStringLiteral("answer: %1").arg(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact))));
        doc->feature_body.insert(answer.value(QStringLiteral("uid")).toString(), bodies.value(0));
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        std::function<void(const QModelIndex &)> dump = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                say(QStringLiteral("row: %1 [%2]").arg(index.data(Qt::DisplayRole).toString(), index.data(KindRole).toString()));
                dump(index);
            }
        };
        dump(QModelIndex());
        open_dress_panel(*doc, answer.value(QStringLiteral("uid")).toString(), 0);
        QEventLoop wait;
        QTimer::singleShot(400, &wait, &QEventLoop::quit);
        wait.exec();
        if (qEnvironmentVariableIsSet("CADCAT_DEBUG_FILLET_FAIL")) {
            // a radius the body cannot take: Preview must say why and draw the places red
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (shown_as(top->windowTitle(), QStringLiteral("Edge Fillet Definition"))) {
                    top->findChildren<QDoubleSpinBox *>().first()->setValue(80.0);
                    for (QPushButton *button : top->findChildren<QPushButton *>()) {
                        if (shown_as(button->text(), QStringLiteral("Preview"))) {
                            button->click();
                        }
                    }
                    QEventLoop settle;
                    QTimer::singleShot(500, &settle, &QEventLoop::quit);
                    settle.exec();
                    for (QLabel *label : top->findChildren<QLabel *>()) {
                        if (!label->text().isEmpty()) {
                            say(QStringLiteral("status: %1").arg(label->text()));
                        }
                    }
                    top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".png"));
                    doc->viewer->dump_to(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_view.png"));
                }
            }
            return;
        }
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (top->windowTitle().endsWith(QLatin1String("Fillet Definition"))) {
                top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".png"));
                for (QDoubleSpinBox *box : top->findChildren<QDoubleSpinBox *>()) {
                    say(QStringLiteral("radius field: %1").arg(box->value()));
                }
                if (qEnvironmentVariableIsSet("CADCAT_DEBUG_FILLET_KIND")) {
                    for (QComboBox *combo : top->findChildren<QComboBox *>()) {
                        if (combo->itemText(0) == QLatin1String("Linear")) {
                            combo->setCurrentIndex(0);   // Linear
                        }
                    }
                    for (QPushButton *button : top->findChildren<QPushButton *>()) {
                        if (shown_as(button->text(), QStringLiteral("Preview"))) {
                            button->click();
                        }
                    }
                    QEventLoop settle;
                    QTimer::singleShot(500, &settle, &QEventLoop::quit);
                    settle.exec();
                    say(QStringLiteral("title: %1").arg(top->windowTitle()));
                    {
                        const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"properties"})"))).object();
                        say(QStringLiteral("volume after the linear preview: %1").arg(properties.value(QStringLiteral("bodies")).toArray().at(0).toObject().value(QStringLiteral("volume")).toDouble(), 0, 'f', 2));
                    }
                    for (QLabel *label : top->findChildren<QLabel *>()) {
                        if (label->text().size() > 12) {
                            say(QStringLiteral("status: %1").arg(label->text()));
                        }
                    }
                    top->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_var.png"));
                }
            }
        }
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_HIDE")) {
        // A part inside a sub-assembly: which bodies it has in the assembly, hidden, and its rows greyed.
        const QString dir = QFileInfo(QString::fromStdString(doc->document->path())).absolutePath();
        for (const QString &name : {QStringLiteral("Valec.mitpart"), QStringLiteral("Koule.mitpart"), QStringLiteral("Kvadr_s_dirou.mitpart")}) {
            say(QStringLiteral("%1 -> %2").arg(name, bodies_of_file(*doc->document, dir + QLatin1Char('/') + name).join(QLatin1Char(' '))));
        }
        for (const QString &body : bodies_of_file(*doc->document, dir + QStringLiteral("/Valec.mitpart"))) {
            doc->document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body}, {QStringLiteral("visible"), false}}).toStdString());
        }
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        std::function<void(const QModelIndex &, int)> dump = [&](const QModelIndex &parent, int depth) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                const QString kind = index.data(KindRole).toString();
                if (kind == QLatin1String("occurrence") || kind == QLatin1String("component")) {
                    say(QStringLiteral("row %1 %2 dim=%3").arg(QString(depth * 2, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString()).arg(index.data(NgTreeOverlay::DimRole).toBool()));
                }
                dump(index, depth + 1);
            }
        };
        dump(QModelIndex(), 0);
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MEASURE_INERTIA")) {
        open_measure_inertia();
        QEventLoop settle;
        QTimer::singleShot(300, &settle, &QEventLoop::quit);
        settle.exec();
        inertia_dialog_->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_all.png"));
        const QStringList some = body_uids_in(*doc->document).mid(0, 1);
        doc->viewer->select_bodies(some);
        emit doc->viewer->body_picked(some.value(0));
        QEventLoop wait;
        QTimer::singleShot(300, &wait, &QEventLoop::quit);
        wait.exec();
        inertia_dialog_->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral("_one.png"));
        return;
    }
    open_measure_between(qEnvironmentVariableIsSet("CADCAT_DEBUG_MEASURE_ITEM"));
    QCoreApplication::processEvents();
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MEASURE_MODE")) {
        for (QComboBox *combo : measure_dialog_->findChildren<QComboBox *>()) {
            if (combo->count() > 10) {
                combo->setCurrentIndex(qEnvironmentVariable("CADCAT_DEBUG_MEASURE_MODE").toInt());
            }
        }
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MEASURE_KEEP")) {
        for (QCheckBox *box : measure_dialog_->findChildren<QCheckBox *>()) {
            if (shown_as(box->text(), QStringLiteral("Keep measure"))) {
                box->setChecked(true);
            }
        }
    }
    const QStringList bodies = body_uids_in(*doc->document);
    say(QStringLiteral("bodies: %1").arg(bodies.join(QLatin1Char(' '))));
    for (int i = 0; i < 2 && i < bodies.size(); ++i) {
        doc->viewer->select_body(bodies.at(i));
        emit doc->viewer->body_picked(bodies.at(i));
        QCoreApplication::processEvents();
        QTimer timer;
        QEventLoop wait;
        QTimer::singleShot(200, &wait, &QEventLoop::quit);
        wait.exec();
    }
    // then two origin planes of different parts of the assembly, as clicks on them would pick
    QStringList planes;
    for (const NgViewer::ConstructionItem &element : doc->viewer->construction_items()) {
        if (element.uid.startsWith(QLatin1String("ctx:")) && element.uid.endsWith(QLatin1String("datum:xy"))) {
            planes << element.uid;
        }
    }
    say(QStringLiteral("xy planes: %1").arg(planes.join(QStringLiteral("  "))));
    for (int i = 0; i < 2 && i < planes.size(); ++i) {
        doc->viewer->select_body(QStringLiteral("construct:") + planes.at(i));
        emit doc->viewer->body_picked(QStringLiteral("construct:") + planes.at(i));
        QEventLoop wait;
        QTimer::singleShot(200, &wait, &QEventLoop::quit);
        wait.exec();
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MEASURE_KEEP")) {
        say(QStringLiteral("kept: %1").arg(doc->measures.size()));
        save_part_state(*doc);
        doc->measures = QJsonArray();
        load_part_state(*doc);
        say(QStringLiteral("after reading the file's state again: %1").arg(doc->measures.size()));
        rebuild_tree(*doc);
        std::function<void(const QModelIndex &, int)> dump = [&](const QModelIndex &parent, int depth) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                if (depth >= 1 && (index.data(KindRole).toString().startsWith(QLatin1String("measure")))) {
                    say(QStringLiteral("tree: %1 [%2]").arg(index.data(Qt::DisplayRole).toString(), index.data(KindRole).toString()));
                }
                dump(index, depth + 1);
            }
        };
        dump(QModelIndex(), 0);
    }
    for (QLineEdit *edit : measure_dialog_->findChildren<QLineEdit *>()) {
        say(QStringLiteral("field: %1").arg(edit->text()));
    }
    for (QLabel *label : measure_dialog_->findChildren<QLabel *>()) {
        say(QStringLiteral("label: %1").arg(label->text()));
    }
    measure_dialog_->grab().save(qEnvironmentVariable("CADCAT_DEBUG_MEASURE") + QStringLiteral(".png"));
}

void NgShell::debug_multi() {
    // Diagnostics (CADCAT_DEBUG_MULTI=<log file>): several rows of the tree selected, then coloured, given a point symbol,
    // hidden, undone, deleted and undone, and each time what the document holds said.
    Doc *doc = active_doc();
    if (doc == nullptr || doc->tree == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_MULTI"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto timeline = [doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray();
    };
    QStringList features;
    for (const QJsonValue &value : timeline()) {
        features << value.toObject().value(QStringLiteral("uid")).toString();
    }
    doc->tree->expand_all();
    doc->tree->select_many_by_data(UidRole, features);
    const auto state = [&](const QString &when) {
        int visible = 0;
        for (const QString &uid : features) {
            visible += any_element_shown(*doc, QStringList{uid}) ? 1 : 0;
        }
        say(QStringLiteral("%1: %2 features, %3 shown, %4 rows selected, undo depth %5").arg(when).arg(timeline().size()).arg(visible)
                .arg(doc->tree->selected_indexes().size())
                .arg(QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt()));
    };
    state(QStringLiteral("start"));
    const auto looks = [&](const QString &when) {
        QStringList lines;
        for (const GraphicTarget &target : graphic_targets(*doc)) {
            const NgGraphic made = doc->graphics.value(target.key);
            lines << QStringLiteral("%1 %2 %3 symbol %4").arg(target.kind, target.key, made.color.isValid() ? made.color.name() : QStringLiteral("-")).arg(made.symbol);
        }
        say(QStringLiteral("%1 (%2 targets): %3").arg(when).arg(lines.size()).arg(lines.join(QStringLiteral("; "))));
    };
    apply_graphic(NgGraphicField::Color, QVariant::fromValue(QColor(10, 200, 30)));
    QCoreApplication::processEvents();
    looks(QStringLiteral("after colour"));
    apply_graphic(NgGraphicField::Symbol, 4);
    QCoreApplication::processEvents();
    looks(QStringLiteral("after symbol"));
    const QModelIndex row = doc->tree->selected_indexes().value(0);
    set_selection_visible(*doc, row, false);
    state(QStringLiteral("hidden"));
    doc->document->command(R"({"cmd":"undo"})");
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    state(QStringLiteral("hide undone"));
    change_features(*doc, selected_features(*doc, doc->tree->selected_indexes().value(0)), QStringLiteral("delete_feature"), QJsonObject(), QStringLiteral("Delete"));
    state(QStringLiteral("deleted"));
    doc->document->command(R"({"cmd":"undo"})");
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    state(QStringLiteral("delete undone"));

    // Copy of the selection and the three ways of pasting it, each taken back.
    doc->tree->select_many_by_data(UidRole, features);
    copy_selection(*doc, QModelIndex());
    say(QStringLiteral("copied %1 elements").arg(body_clip_.features.size()));
    const char *ways[] = {"history", "result", "link"};
    for (int way = 0; way < 3; ++way) {
        paste_body(*doc, QStringLiteral("root"), QString(), true, way + 1);   // (PasteKind: history, result, link)
        state(QStringLiteral("pasted %1").arg(QLatin1String(ways[way])));
        doc->document->command(R"({"cmd":"undo"})");
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        state(QStringLiteral("paste undone"));
    }
    // Two points out of the sets and back.
    const auto in_sets = [this, doc] {
        QStringList out;
        for (const QJsonValue &set : geo_sets(*doc).value(QStringLiteral("sets")).toArray()) {
            QStringList members;
            for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
                members << member.toString();
            }
            out << set.toObject().value(QStringLiteral("id")).toString() + QStringLiteral(": ") + members.join(QLatin1Char(' '));
        }
        return out.join(QStringLiteral(" | "));
    };
    say(QStringLiteral("sets before: %1").arg(in_sets()));
    doc->tree->select_many_by_data(UidRole, features.mid(0, 2));
    const QStringList two = selected_elements(*doc, QModelIndex(), false, nullptr);
    move_to_set(*doc, two, QString());
    say(QStringLiteral("out of the sets (%1): %2").arg(two.join(QLatin1Char(' ')), in_sets()));
    const QString first_set = geo_sets(*doc).value(QStringLiteral("sets")).toArray().first().toObject().value(QStringLiteral("id")).toString();
    move_to_set(*doc, two, first_set);
    say(QStringLiteral("moved back: %1").arg(in_sets()));
    doc->document->command(R"({"cmd":"undo"})");
    refresh_document(*doc, false);
    say(QStringLiteral("one undo: %1").arg(in_sets()));
}

void NgShell::debug_graphics() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_GRAPHICS_APPLY")) {
        // What a person does with the bar: selects a body, picks a colour, an opacity, a line thickness and a type; then the design is saved.
        QFile log(qEnvironmentVariable("CADCAT_DEBUG_GRAPHICS_APPLY"));
        log.open(QIODevice::WriteOnly | QIODevice::Text);
        const auto say = [&log](const QString &text) {
            log.write(text.toUtf8() + '\n');
            log.flush();
        };
        const QStringList bodies = body_uids_in(*doc->document);
        {
            // The row of the body in the tree, picked as a person picks it.
            QModelIndex row;
            const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
                for (int r = 0; r < doc->tree_model->rowCount(parent) && !row.isValid(); ++r) {
                    const QModelIndex index = doc->tree_model->index(r, 0, parent);
                    if (index.data(UidRole).toString() == bodies.first() && (index.data(KindRole).toString() == QLatin1String("body") || index.data(KindRole).toString() == QLatin1String("part_body"))) {
                        row = index;
                    }
                    walk(index);
                }
            };
            walk(QModelIndex());
            doc->tree->select_by_data(UidRole, bodies.first());
            emit doc->tree->selection_changed(row);
            QCoreApplication::processEvents();
            say(QStringLiteral("the tree row of the body: %1").arg(row.isValid() ? row.data(Qt::DisplayRole).toString() : QStringLiteral("none")));
        }
        say(QStringLiteral("enabled: color %1, opacity %2, width %3, type %4, symbol %5").arg(graphic_color_->isEnabled()).arg(graphic_opacity_->isEnabled())
                .arg(graphic_width_->isEnabled()).arg(graphic_type_->isEnabled()).arg(graphic_symbol_->isEnabled()));
        apply_graphic(NgGraphicField::Color, QVariant::fromValue(QColor(10, 200, 30)));
        apply_graphic(NgGraphicField::Opacity, 60);
        apply_graphic(NgGraphicField::Width, 3);
        apply_graphic(NgGraphicField::LineType, 4);
        const NgGraphic made = doc->graphics.value(body_key(bodies.first()));
        say(QStringLiteral("body %1: color %2 opacity %3 width %4 type %5").arg(bodies.first(), made.color.name()).arg(made.opacity).arg(made.width).arg(made.line_type));
        update_graphic_bar();
        say(QStringLiteral("bar shows opacity %1, width %2, type %3, modified %4").arg(graphic_opacity_->currentText()).arg(graphic_width_->currentData().toInt())
                .arg(graphic_type_->currentData().toInt()).arg(doc->document->modified() ? 1 : 0));
        doc->document->save_as(qEnvironmentVariable("CADCAT_DEBUG_GRAPHICS_SAVE").toStdString());
        say(QStringLiteral("saved"));
        if (qEnvironmentVariable("CADCAT_DEBUG_GRAPHICS").endsWith(QLatin1String(".png")) && graphic_bar_ != nullptr) {
            graphic_bar_->grab().save(qEnvironmentVariable("CADCAT_DEBUG_GRAPHICS"));   // with a body selected
        }
        return;
    }
    const QStringList bodies = body_uids_in(*doc->document);
    if (bodies.isEmpty()) {
        return;
    }
    set_graphic_field(doc->graphics, body_key(bodies.first()), NgGraphicField::Color, QVariant::fromValue(QColor(70, 140, 230)));
    set_graphic_field(doc->graphics, body_key(bodies.first()), NgGraphicField::Width, 4);
    set_graphic_field(doc->graphics, body_key(bodies.first()), NgGraphicField::LineType, 2);
    set_graphic_field(doc->graphics, body_key(bodies.first()), NgGraphicField::Opacity, 70);
    try {
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1"})").arg(bodies.first()).toUtf8().constData()))).array();
        if (!faces.isEmpty()) {
            set_graphic_field(doc->graphics, face_key(bodies.first(), faces.first().toObject().value(QStringLiteral("name")).toString()),
                              NgGraphicField::Color, QVariant::fromValue(QColor(230, 90, 60)));
        }
    } catch (const KernelError &) {
    }
    set_graphic_field(doc->graphics, construction_key(QStringLiteral("F3")), NgGraphicField::Symbol, 6);
    set_graphic_field(doc->graphics, construction_key(QStringLiteral("F3")), NgGraphicField::Color, QVariant::fromValue(QColor(220, 40, 40)));
    set_graphic_field(doc->graphics, construction_key(QStringLiteral("F2")), NgGraphicField::Opacity, 30);
    refresh_document(*doc, false);
    update_graphic_bar();
    const QString bar_picture = qEnvironmentVariable("CADCAT_DEBUG_GRAPHICS");
    if (bar_picture.endsWith(QLatin1String(".png")) && graphic_bar_ != nullptr) {
        graphic_bar_->grab().save(bar_picture);   // the toolbar as it stands, for a look
    }
}

void NgShell::debug_paste() {
    // Diagnostics (CADCAT_DEBUG_PASTE=<log file>): in the assembly's window, edit Valec, copy the block (Kvadr_s_dirou) out of the
    // assembly and paste it into Valec in each way, then say where the pasted bodies lie. Where the assembly has the block, seen
    // from Valec, is (-50, -50, 30) away from where the block's own file has it.
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_PASTE"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    Doc *doc = active_doc();
    if (doc == nullptr || !doc->document->is_product()) {
        say(QStringLiteral("no assembly"));
        return;
    }
    const QString home = QFileInfo(QString::fromStdString(doc->document->path())).dir().absolutePath();
    const QString block_file = home + QStringLiteral("/Kvadr_s_dirou.mitpart");
    const QString valec_file = home + QStringLiteral("/Valec.mitpart");
    // Edit Valec (it stands in PODSESTAVA, which is a file of its own: the row is found by its file).
    const std::function<QModelIndex(const QModelIndex &, const QString &)> find = [&](const QModelIndex &parent, const QString &file) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            if (!index.data(LinkRole).toString().isEmpty() && link_file(*doc, index.data(LinkRole).toString()) == file) {
                return index;
            }
            const QModelIndex deeper = find(index, file);
            if (deeper.isValid()) {
                return deeper;
            }
        }
        return QModelIndex();
    };
    on_tree_double_click(*doc, find(QModelIndex(), valec_file));
    QCoreApplication::processEvents();
    say(QStringLiteral("editing %1, context %2").arg(doc->base_name, doc->context != nullptr ? QStringLiteral("yes") : QStringLiteral("no")));
    if (doc->context == nullptr) {
        return;
    }
    const auto centre_of = [](NgDocument &d, const QString &body) {
        for (const QJsonValue &row : QJsonDocument::fromJson(QByteArray::fromStdString(d.query(R"({"query":"properties"})"))).object().value(QStringLiteral("bodies")).toArray()) {
            if (row.toObject().value(QStringLiteral("uid")).toString() == body) {
                const QJsonArray c = row.toObject().value(QStringLiteral("center_of_mass")).toArray();
                return QStringLiteral("%1 %2 %3").arg(c.at(0).toDouble(), 0, 'f', 2).arg(c.at(1).toDouble(), 0, 'f', 2).arg(c.at(2).toDouble(), 0, 'f', 2);
            }
        }
        return QStringLiteral("?");
    };
    {
        std::unique_ptr<NgDocument> holder;
        NgDocument *block = source_for(block_file, holder);
        say(QStringLiteral("the block in its own file: body %1 centre %2").arg(body_uids_in(*block).value(0), centre_of(*block, body_uids_in(*block).value(0))));
    }
    // Copy the block as a part (a row of the assembly), paste three ways.
    const QString block_link = QStringLiteral("Kvadr_s_dirou.mitpart");
    copy_component(*doc->context, QStringLiteral("C1"), QStringLiteral("Kvadr_s_dirou"), block_link);
    for (int way = 0; way < 3; ++way) {   // 0 history, 1 result, 2 result with link
        const QStringList before = body_uids_in(*doc->document);
        paste_part_clip(*doc, way == 0, way == 2);
        QCoreApplication::processEvents();
        for (const QString &uid : body_uids_in(*doc->document)) {
            if (!before.contains(uid)) {
                say(QStringLiteral("  pasted %1: body %2 centre %3").arg(way == 0 ? QStringLiteral("with history") : way == 1 ? QStringLiteral("as result") : QStringLiteral("with link"),
                                                                        uid, centre_of(*doc->document, uid)));
            }
        }
    }
    // Elements: the plane and the point of the block (made in its file), copied while the block is edited in the assembly, pasted
    // into Valec in each way. In the assembly the block lies (-50, -50, 30) from Valec's frame, so the plane (0, 0, 50 in its file) is
    // expected at (-50, -50, 80) and the point (10, 10, 10) at (-40, -40, 40).
    const QString block_row_file = block_file;
    on_tree_double_click(*doc, find(QModelIndex(), block_row_file));
    QCoreApplication::processEvents();
    say(QStringLiteral("editing %1").arg(doc->base_name));
    if (doc->base_name == QLatin1String("Kvadr_s_dirou.mitpart")) {
        copy_element(*doc, QStringLiteral("F2"));   // the plane
        on_tree_double_click(*doc, find(QModelIndex(), valec_file));
        QCoreApplication::processEvents();
        say(QStringLiteral("editing %1").arg(doc->base_name));
        const auto where = [&](const QString &uid) {
            const QJsonObject datum = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toUtf8().constData()))).object();
            const QJsonArray o = datum.contains(QStringLiteral("origin")) ? datum.value(QStringLiteral("origin")).toArray() : datum.value(QStringLiteral("point")).toArray();
            return QStringLiteral("%1 %2 %3").arg(o.at(0).toDouble(), 0, 'f', 1).arg(o.at(1).toDouble(), 0, 'f', 1).arg(o.at(2).toDouble(), 0, 'f', 1);
        };
        for (int way = 1; way <= 3; ++way) {   // 1 history (plain Paste), 2 result, 3 link
            const QStringList before_features = [&]() {
                QStringList uids;
                for (const QJsonValue &row : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray()) {
                    uids.append(row.toObject().value(QStringLiteral("uid")).toString());
                }
                return uids;
            }();
            paste_body(*doc, QStringLiteral("root"), QString(), way != 1, way);
            QCoreApplication::processEvents();
            for (const QJsonValue &row : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray()) {
                const QString uid = row.toObject().value(QStringLiteral("uid")).toString();
                if (!before_features.contains(uid) && row.toObject().value(QStringLiteral("type")).toString().startsWith(QLatin1String("construction_"))) {
                    say(QStringLiteral("  pasted plane %1: %2 at %3").arg(way == 1 ? QStringLiteral("with history") : way == 2 ? QStringLiteral("as result") : QStringLiteral("with link"), uid, where(uid)));
                }
            }
        }
    }
    // Links go one way: Valec points at the block now (a part pasted With Link), so the block may not be given Valec With Link.
    {
        on_tree_double_click(*doc, find(QModelIndex(), block_file));
        QCoreApplication::processEvents();
        copy_component(*doc->context, QString(), QStringLiteral("Valec"), valec_file);
        const int links_before = doc->ext_links.size();
        paste_part_clip(*doc, false, true);   // With Link: must be refused
        say(QStringLiteral("block <- Valec With Link: %1 new links (refused when 0)").arg(doc->ext_links.size() - links_before));
        const QStringList bodies_now = body_uids_in(*doc->document);
        paste_part_clip(*doc, false, false);   // As Result: no link, allowed
        say(QStringLiteral("block <- Valec As Result: %1 new bodies (allowed when more than 0)").arg(body_uids_in(*doc->document).size() - bodies_now.size()));
        on_tree_double_click(*doc, find(QModelIndex(), valec_file));
        QCoreApplication::processEvents();
    }
    // The part (with what was pasted into it, not saved) goes to a window of its own.
    const int documents = int(docs_.size());
    open_component_in_new_window(*doc, QString(), QStringLiteral("Valec"), valec_file);
    QCoreApplication::processEvents();
    say(QStringLiteral("windows %1 -> %2").arg(documents).arg(docs_.size()));
    if (docs_.size() > size_t(documents)) {
        Doc *own = docs_.back();
        say(QStringLiteral("  own window of %1: %2 bodies, %3 features, modified %4, assembly window shows %5").arg(own->base_name)
                .arg(body_uids_in(*own->document).size())
                .arg(QJsonDocument::fromJson(QByteArray::fromStdString(own->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().size())
                .arg(own->document->modified() ? QStringLiteral("yes") : QStringLiteral("no"), docs_.front()->base_name));
    }
    say(QStringLiteral("done"));
    QTimer::singleShot(300, qApp, &QCoreApplication::quit);
}

void NgShell::debug_walk() {
    // Diagnostics (CADCAT_DEBUG_WALK=<log file>): what a person does with the mouse - a double-click on each part of the open
    // assembly, then on the assembly - done by the program, so that a crash leaves its call stack (CADCAT_CRASH_LOG).
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_WALK"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    Doc *doc = active_doc();
    if (doc == nullptr) {
        say(QStringLiteral("no document"));
        return;
    }
    const auto linked_rows = [doc]() {
        QList<QModelIndex> rows;
        const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                const QString kind = index.data(KindRole).toString();
                if ((kind == QLatin1String("occurrence") || kind == QLatin1String("component")) && !index.data(LinkRole).toString().isEmpty()) {
                    rows.append(index);
                }
                walk(index);
            }
        };
        walk(QModelIndex());
        return rows;
    };
    {
        const std::function<void(const QModelIndex &, const QString &)> keys = [&](const QModelIndex &parent, const QString &path) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                const QString here = path + QLatin1Char('/') + index.data(Qt::DisplayRole).toString();
                const QString key = index.data(ContextKeyRole).toString();
                if (!key.isEmpty()) {
                    say(QStringLiteral("  row %1 -> %2").arg(here, key));
                }
                keys(index, here);
            }
        };
        keys(QModelIndex(), QString());
    }
    {
        // What a click on a plane in the picture does, and what a click on its row does (the same, by the program).
        const QString koule = QStringLiteral("construct:ctx:") + QFileInfo(QString::fromStdString(doc->document->path())).dir().filePath(QStringLiteral("Koule.mitpart")) + QStringLiteral("|datum:xy");
        emit doc->viewer->body_picked(koule);
        const QModelIndex row = doc->tree->selected_index();
        say(QStringLiteral("  picked Koule xy in the picture: tree row %1 (%2), picture selects %3")
                .arg(row.data(Qt::DisplayRole).toString(), row.parent().parent().data(Qt::DisplayRole).toString(), doc->viewer->selected_body().section(QLatin1Char('/'), -1)));
        const QModelIndex valec = [&]() {
            QModelIndex found;
            const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
                for (int r = 0; r < doc->tree_model->rowCount(parent) && !found.isValid(); ++r) {
                    const QModelIndex index = doc->tree_model->index(r, 0, parent);
                    if (index.data(ContextKeyRole).toString().endsWith(QLatin1String("Valec.mitpart|datum:xz"))) {
                        found = index;
                    }
                    walk(index);
                }
            };
            walk(QModelIndex());
            return found;
        }();
        doc->tree->select_by_data(ContextKeyRole, valec.data(ContextKeyRole).toString());
        emit doc->tree->selection_changed(valec);
        say(QStringLiteral("  clicked the row %1 of Valec: picture selects %2").arg(valec.data(Qt::DisplayRole).toString(), doc->viewer->selected_body().section(QLatin1Char('/'), -1)));
    }
    const int count = linked_rows().size();
    say(QStringLiteral("%1 linked rows, %2 documents, the shown one is %3, %4 wireframe elements").arg(count).arg(docs_.size()).arg(doc->base_name).arg(doc->viewer->construction_count()));
    for (const NgViewer::ConstructionItem &item : doc->viewer->construction_items()) {
        say(QStringLiteral("   %1 %2 at %3 %4 %5").arg(item.kind, item.uid.section(QLatin1Char('/'), -1)).arg(item.a[0]).arg(item.a[1]).arg(item.a[2]));
    }
    for (int k = 0; k < count; ++k) {
        const QList<QModelIndex> rows = linked_rows();
        if (k >= rows.size()) {
            break;
        }
        say(QStringLiteral("double-click %1: %2").arg(k).arg(rows.at(k).data(Qt::DisplayRole).toString()));
        on_tree_double_click(*doc, rows.at(k));
        QCoreApplication::processEvents();
        say(QStringLiteral("  now %1, context %2, %3 wireframe elements").arg(doc->base_name, doc->context != nullptr ? QStringLiteral("yes") : QStringLiteral("no")).arg(doc->viewer->construction_count()));
        for (const NgBody &body : doc->viewer->context_bodies()) {
            say(QStringLiteral("     around: %1 at %2 %3 %4").arg(QString::fromStdString(body.name)).arg(body.transform[3]).arg(body.transform[7]).arg(body.transform[11]));
        }
        const QList<QModelIndex> again = linked_rows();
        if (again.size() > 1 && k + 1 < count) {
            // straight to the next part, as a person does
            on_tree_double_click(*doc, again.at(qMin(k + 1, int(again.size()) - 1)));
            QCoreApplication::processEvents();
            say(QStringLiteral("  next %1").arg(doc->base_name));
        }
        on_tree_double_click(*doc, doc->tree_model->index(0, 0));   // the root: back to the assembly
        QCoreApplication::processEvents();
        say(QStringLiteral("  back %1, context %2").arg(doc->base_name, doc->context != nullptr ? QStringLiteral("yes") : QStringLiteral("no")));
    }
    say(QStringLiteral("done"));
    QTimer::singleShot(300, qApp, &QCoreApplication::quit);
}

// Diagnostics (CADCAT_DEBUG_ASMUPDATE=<log file>): Update in the assembly opened, then what its parts' files and the assembly hold.
void NgShell::debug_assembly_update() {
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_ASMUPDATE"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    Doc *doc = active_doc();
    if (doc == nullptr || !doc->document->is_product()) {
        say(QStringLiteral("no assembly open"));
        QCoreApplication::exit(0);
        return;
    }
    const auto bodies = [doc] {
        QStringList out;
        for (const QJsonValue &body : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies","properties":true})"))).array()) {
            const QJsonObject box = body.toObject().value(QStringLiteral("bbox")).toObject();
            out << QStringLiteral("%1 %2..%3").arg(body.toObject().value(QStringLiteral("name")).toString(),
                                                    QString::fromUtf8(QJsonDocument(box.value(QStringLiteral("min")).toArray()).toJson(QJsonDocument::Compact)),
                                                    QString::fromUtf8(QJsonDocument(box.value(QStringLiteral("max")).toArray()).toJson(QJsonDocument::Compact)));
        }
        return out.join(QStringLiteral(" | "));
    };
    // CADCAT_DEBUG_ASMUPDATE_EDIT = "<component name>|<feature uid>|<feature definition JSON>": that part is edited in this
    // window first and left unsaved, as a skeleton edited in its assembly.
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_ASMUPDATE_EDIT")) {
        const QStringList edit = qEnvironmentVariable("CADCAT_DEBUG_ASMUPDATE_EDIT").split(QLatin1Char('|'));
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object();
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            const QJsonObject component = value.toObject();
            if (component.value(QStringLiteral("name")).toString() != edit.value(0)) {
                continue;
            }
            QString occurrence;
            for (const QJsonValue &row : components.value(QStringLiteral("occurrences")).toArray()) {
                if (row.toObject().value(QStringLiteral("component")).toString() == component.value(QStringLiteral("uid")).toString()) {
                    occurrence = row.toObject().value(QStringLiteral("uid")).toString();
                }
            }
            enter_part(*doc, component.value(QStringLiteral("uid")).toString(), edit.value(0), component.value(QStringLiteral("link")).toString(), occurrence);
            try {
                doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit.value(1)},
                                                                 {QStringLiteral("def"), QJsonDocument::fromJson(edit.value(2).toUtf8()).object()}})
                                           .toJson(QJsonDocument::Compact).toStdString());
                say(QStringLiteral("edited %1 in the window, modified %2").arg(edit.value(0)).arg(doc->document->modified()));
            } catch (const KernelError &error) {
                say(QStringLiteral("edit refused: %1").arg(QString::fromStdString(error.what())));
            }
            leave_part(*doc, true);
        }
    }
    say(QStringLiteral("before: %1").arg(bodies()));
    say(QStringLiteral("update enabled: %1").arg(update_action_->isEnabled()));
    update_assembly(*doc);
    say(QStringLiteral("hint: %1").arg(hint_->text()));
    say(QStringLiteral("after: %1").arg(bodies()));
    say(QStringLiteral("window shows: %1, modified %2").arg(QString::fromStdString(doc->document->path())).arg(doc->document->modified()));
    QCoreApplication::exit(0);
}

} // namespace cadcat
