// SPDX-License-Identifier: MIT

#include "NgShell.hpp"
#include "NgShellRoles.hpp"
#include "NgAppearancePanel.hpp"
#include "NgMovePanel.hpp"

#include "NgDialogPlace.hpp"
#include "NgDrawingStage.hpp"
#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgFilePoints.hpp"
#include "NgImport.hpp"
#include "NgLog.hpp"
#include "Envelope.hpp"
#include "MeasurePanel.hpp"
#include "Analysis.hpp"
#include "NgTreeAnswers.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgIcons.hpp"
#include "NgIconLibrary.hpp"
#include "NgMeasure.hpp"
#include "NgInertia.hpp"
#include "NgSaveManagement.hpp"
#include "NgOptionsDialog.hpp"
#include "NgCommandSearch.hpp"
#include "NgRibbon.hpp"
#include "NgGeneralSettings.hpp"
#include "NgPartSettings.hpp"
#include "NgTreeSettings.hpp"
#include "NgSketcherSettings.hpp"
#include "NgExtrudePanel.hpp"
#include "NgPadDialog.hpp"
#include "NgPropertiesDialog.hpp"
#include "NgSketcher.hpp"
#include "NgViewSketch.hpp"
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
#include <QTableWidget>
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
#include <QTemporaryDir>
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

// A `line` feature is drawn from end to end: its datum's origin is the start, the drawn segment says how long it is.
void finite_line(const QJsonObject &datum, NgViewer::ConstructionItem &item) {
    const QJsonObject drawn = datum.value(QStringLiteral("drawn")).toObject();
    if (drawn.contains(QStringLiteral("length"))) {
        item.finite = true;
        item.t0 = 0.0;
        item.t1 = drawn.value(QStringLiteral("length")).toDouble();
    }
}

// The axis of a hole, a cylinder or a cone (a `construction_axis` of a round face) is drawn through the face, 3 mm past each end: the
// kernel's drawn segment says where it runs, its margin is 5 % of the face (3 mm at least), so a long face would leave more than that.
void finite_axis(const QJsonObject &datum, NgViewer::ConstructionItem &item) {
    const QJsonObject segment = datum.value(QStringLiteral("drawn")).toObject().value(QStringLiteral("segment")).toObject();
    const QJsonArray start = segment.value(QStringLiteral("start")).toArray(), end = segment.value(QStringLiteral("end")).toArray();
    const double length_b = std::sqrt(item.b[0] * item.b[0] + item.b[1] * item.b[1] + item.b[2] * item.b[2]);
    if (start.size() != 3 || end.size() != 3 || length_b < 1e-12) {
        return;
    }
    double t0 = 0.0, t1 = 0.0;
    for (int k = 0; k < 3; ++k) {
        t0 += (start.at(k).toDouble() - item.a[k]) * item.b[k] / length_b;
        t1 += (end.at(k).toDouble() - item.a[k]) * item.b[k] / length_b;
    }
    const double drawn = t1 - t0;
    const double face = drawn - 6.0 <= 60.0 ? drawn - 6.0 : drawn / 1.1;   // the face's own extent (the kernel's margin: 5 %, 3 mm at least)
    const double margin = std::max(0.05 * face, 3.0);
    item.finite = true;
    item.t0 = t0 + (margin - 3.0);
    item.t1 = t1 - (margin - 3.0);
}

} // namespace
namespace {

// How many files the start page and the File menu keep, as the classic one
// numbered list does.

// "1  Kvadr_s_dirou.mlpart" - the numbered name both lists show.
QString numbered(int index, const QString &name) {
    return QStringLiteral("%1  %2").arg(index + 1).arg(name);
}

// An entry the workbench menu shows but cannot run yet: classic CAD lists a
// command of the environment even when nothing on screen lets it run,
// and greys it; the greyed row here wakes when its kernel path comes.
QAction *greyed(QMenu *menu, const QString &text) {
    QAction *action = menu->addAction(text);
    action->setEnabled(false);
    return action;
}

// The greyed rows of a workbench menu in one line of the source.
void grey_all(QMenu *menu, std::initializer_list<const char *> texts) {
    for (const char *text : texts) {
        greyed(menu, QCoreApplication::translate("cadcat::NgShell", text));
    }
}

// A kernel command object from its name and text or flag fields, so
// every right-click and dialog builds its JSON the same way
// (commands.md, Commands).
QJsonObject kernel_command(const QString &name,
                           const std::initializer_list<std::pair<QString, QVariant>> &fields) {
    QJsonObject command;
    command.insert(QStringLiteral("cmd"), name);
    for (const std::pair<QString, QVariant> &field : fields) {
        if (field.second.typeId() == QMetaType::Bool) {
            command.insert(field.first, field.second.toBool());
        } else {
            command.insert(field.first, field.second.toString());
        }
    }
    return command;
}

// The command as the text NgDocument takes.
QString command_json(const QJsonObject &command) {
    return QString::fromUtf8(QJsonDocument(command).toJson(QJsonDocument::Compact));
}

constexpr int kToolbarsVersion = 1;   // raise it when a toolbar is added or renamed

} // namespace

void NgShell::closeEvent(QCloseEvent *event) {
    // An imported assembly's window last: what its parts' windows keep in the session is work it asks about.
    std::vector<Doc *> order(docs_.begin(), docs_.end());
    std::stable_partition(order.begin(), order.end(), [this](const Doc *d) {
        const NgDocument *assembly = d->context != nullptr ? d->context->document.get() : d->document.get();
        return !is_session_root(QString::fromStdString(assembly->path()));
    });
    order.insert(order.begin(), drawing_docs_.begin(), drawing_docs_.end());
    for (Doc *doc : order) {
        if (!confirm_close(*doc)) {
            event->ignore();   // the user cancelled: the program stays
            return;
        }
    }
    closing_all_ = true;
    QSettings state;
    state.setValue(QStringLiteral("window/toolbars"), saveState(kToolbarsVersion));
    QMainWindow::closeEvent(event);
    // The session's files (imported assemblies never saved) go with the program.
    QDir(session_root()).removeRecursively();
}

NgShell::NgShell(QWidget *parent) : QMainWindow(parent) {
    ribbon_ = new NgRibbon(this);
    QTimer::singleShot(0, this, [this] { ribbon_->apply(); });   // once every toolbar stands
    new NgDialogPlace(this);   // every command's form opens at the lower right
    // While a command's form is open, what its definition names stays lit in the view.
    NgDocument::before_command = [this](const std::string &json) {
        if (json.find("_feature\"") == std::string::npos) {
            return;
        }
        const QJsonObject command = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
        const QString kind = command.value(QStringLiteral("cmd")).toString();
        Doc *doc = active_doc();
        if ((kind != QLatin1String("add_feature") && kind != QLatin1String("edit_feature")) || doc == nullptr || doc->viewer == nullptr) {
            return;
        }
        if (handing_over_) {
            doc->viewer->set_held(command.value(QStringLiteral("def")));
            return;
        }
        for (const QDialog *form : findChildren<QDialog *>()) {
            if (form->isVisible() && !form->isModal() && form->windowTitle().contains(QCoreApplication::translate("cadcat", "Definition"))) {   // a command's window, in any language
                doc->viewer->set_held(command.value(QStringLiteral("def")));
                return;
            }
        }
    };
    // Undo and Redo follow every command, whichever dialog or tool sent it.
    NgDocument::after_command = [this] {
        if (!undo_state_due_) {
            undo_state_due_ = true;
            QTimer::singleShot(0, this, [this] {
                undo_state_due_ = false;
                if (undo_action_ != nullptr && redo_action_ != nullptr) {
                    update_undo_state(working_doc());
                }
            });
        }
    };
    // The classic names, given once when a feature is made ("Point.3"): they stay whatever moves in the timeline or is deleted.
    NgDocument::names_to_give = [](const NgDocument &document) {
        const auto ask = [&document](const QString &json) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(json.toStdString()))).object();
        };
        try {
            return classic_labels(ask(QStringLiteral(R"({"query":"timeline"})")).value(QStringLiteral("features")).toArray(), [&ask, &document](const QJsonObject &row) {
                const QString type = row.value(QStringLiteral("type")).toString();
                if (type == QLatin1String("base")) {
                    // a ready surface is named Surface, not Solid
                    const QString uid = row.value(QStringLiteral("uid")).toString();
                    const QJsonArray bodies = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies","volumes":true})"))).array();
                    int own = 0, flat = 0;
                    for (const QJsonValue &value : bodies.size() <= 40 ? bodies : QJsonArray()) {
                        const QJsonObject body = value.toObject();
                        if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) == uid) {
                            ++own;
                            flat += body.contains(QStringLiteral("volume")) && body.value(QStringLiteral("volume")).toDouble(1.0) <= 1e-9;
                        }
                    }
                    return own > 0 && own == flat ? QStringLiteral("surface") : QString();
                }
                if (type != QLatin1String("extrude") && type != QLatin1String("revolve") && type != QLatin1String("combine") && type != QLatin1String("move")
                    && type != QLatin1String("curve_move") && type != QLatin1String("sweep")) {
                    return QString();
                }
                const QJsonObject def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(row.value(QStringLiteral("uid")).toString()))
                                            .value(QStringLiteral("def")).toObject();
                if (type == QLatin1String("move") || type == QLatin1String("curve_move")) {
                    // a move along a direction or between points is the classic Translate (a pasted link is not: it moves nothing)
                    const QString how = def.value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
                    if (how == QLatin1String("symmetry") || how == QLatin1String("rotate") || how == QLatin1String("scaling") || how == QLatin1String("affinity")) {
                        return how;
                    }
                    return how == QLatin1String("translate_along") || how == QLatin1String("point_to_point") ? QStringLiteral("translate") : QString();
                }
                return def.value(QStringLiteral("surface")).toBool(false) ? QStringLiteral("surface") : def.value(QStringLiteral("operation")).toString();
            });
        } catch (const KernelError &) {
            return QHash<QString, QString>();
        }
    };
    setWindowTitle(QStringLiteral("Modeleta %1").arg(QCoreApplication::applicationVersion()));
    resize(1280, 800);

    QSettings settings;
    recent_ = settings.value(QStringLiteral("recent/files")).toStringList();

    // The two faces of the window: the start page the program opens on,
    // and the MDI area a document takes - one subwindow with one 3D
    // view each, so two parts can stand side by side.
    central_ = new QStackedWidget(this);
    start_page_ = build_start_page();
    mdi_ = new QMdiArea;
    mdi_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mdi_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    central_->addWidget(start_page_);
    central_->addWidget(mdi_);
    setCentralWidget(central_);
    connect(mdi_, &QMdiArea::subWindowActivated, this, &NgShell::on_activation);

    // The specification tree is not a dock of the shell: it belongs to
    // the part and the assembly window themselves (P1), so the shell
    // keeps no tree of its own.

    auto *file_menu = menuBar()->addMenu(tr("&File"));

    // File > New: a part, an assembly or a drawing straight away (Modeleta, 2026-12-13: no Mechanical Design level
    // between, docs/NAZVOSLOVI.md), then the numbered recent files, Exit at the bottom.
    auto *mechanical = file_menu->addMenu(tr("&New"));
    new_action_ = mechanical->addAction(tr("&Part"), QKeySequence::New, this,
                                        [this] { new_document(false); });
    QAction *new_assembly = mechanical->addAction(tr("&Assembly"), this,
                          [this] { new_document(true); });
    (void)new_assembly;
    // Drawing sits under Assembly Design (a drawing belongs to the part or product in focus).
    drawing_menu_ = mechanical->addMenu(tr("&Drawing"));
    connect(drawing_menu_, &QMenu::aboutToShow, this, [this] { rebuild_drawing_menu(); });
    file_menu->addSeparator();
    open_action_ = file_menu->addAction(tr("&Open..."), QKeySequence::Open, this,
                                        &NgShell::open_document);
    save_action_ = file_menu->addAction(tr("&Save"), QKeySequence::Save, this,
                                        [this] { save_document(false); });
    file_menu->addAction(tr("&Import..."), this, &NgShell::import_document);
    file_menu->addAction(tr("Save &as..."), this,
                         [this] { save_document(true); });
    QAction *into_model = file_menu->addAction(QCoreApplication::translate("cadcat", "Save into the &Model"), this, [this] { merge_drawings_back(); });
    into_model->setVisible(false);
    connect(file_menu, &QMenu::aboutToShow, this, [this, into_model] {
        const Doc *doc = working_doc();
        into_model->setVisible(doc != nullptr && doc->document->drawing_file());
        into_model->setEnabled(doc != nullptr && !doc->document->model_path().empty());
    });
    file_menu->addAction(tr("Save A&ll"), this, [this] { save_all(); });
    file_menu->addAction(tr("Save Mana&gement..."), this, [this] { save_management(); });
    file_menu->addAction(tr("E&xport..."), this, [this] { export_step(); });
    file_menu->addSeparator();
    file_menu->addAction(tr("&Desk..."), this, [this] { show_desk(); });   // the documents a document points at, and their links
    file_menu->addSeparator();
    for (int index = 0; index < NgGeneralSettings::kRecentMax; ++index) {
        QAction *action = file_menu->addAction(QString(), this, [this, index] {
            if (index < recent_.size()) {
                openPath(recent_.at(index));
            }
        });
        action->setVisible(false);
        recent_actions_.push_back(action);
    }
    rebuild_recent_menus();
    file_menu->addSeparator();
    file_menu->addAction(tr("E&xit"), QKeySequence::Quit, qApp,
                         &QApplication::closeAllWindows);

    add_edit_actions();
    add_standard_bar();
    build_graphic_bar();
    add_view_actions();
    add_modeleta_view_bar();
    add_modeleta_axis_bar();
    add_drawing_actions();
    add_window_actions();
    apply_icon_size();   // the bars made after the View menu take the chosen size too
    // Where the user left the toolbars (side, row, floating, hidden) comes back with the window.
    // The state is read only when it names the same bars, so a stale one cannot hide them.
    {
        QSettings state;
        restoreState(state.value(QStringLiteral("window/toolbars")).toByteArray(), kToolbarsVersion);
    }

    hint_ = new QLabel(QStringLiteral(
        "Middle: pan | Middle + left or right held: rotate | Middle, click left or right, drag: zoom | Middle click: centre | Wheel: zoom"));
    statusBar()->addPermanentWidget(hint_, 1);

    // The command line of the classic status bar, speaking the kernel's own
    // language: one JSON command or query from commands.md, so that
    // what no dialog offers yet is still a keystroke away (P2).
    command_line_ = new QLineEdit;
    command_line_->setPlaceholderText(
        QStringLiteral("Command: {\"cmd\": ...}  or  {\"query\": ...}"));
    command_line_->setMinimumWidth(320);
    connect(command_line_, &QLineEdit::returnPressed, this, &NgShell::run_command_line);
    statusBar()->addPermanentWidget(command_line_);

    add_help_menu();
    apply_version_limits();
    show_start_page(true);
    if (const QString wanted = qEnvironmentVariable("MODELETA_DEBUG_RECENT"); !wanted.isEmpty()) {
        // A check: a file opened from the File menu's recent files, as a click does (CADCAT_DEBUG_MEASURE then runs).
        QTimer::singleShot(1500, this, [this, wanted] {
            for (int i = 0; i < int(recent_actions_.size()) && i < recent_.size(); ++i) {
                if (recent_.at(i).contains(wanted, Qt::CaseInsensitive)) {
                    recent_actions_.at(i)->trigger();
                    return;
                }
            }
        });
    }
}

QWidget *NgShell::build_start_page() {
    // The page the program opens on: a new part or assembly,
    // the numbered recent files, Exit at the bottom. Classic CAD puts the
    // same list in the File menu - both are here.
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(56, 48, 56, 32);
    box->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("Modeleta %1").arg(QCoreApplication::applicationVersion()));
    QFont big = title->font();
    big.setPointSize(big.pointSize() + 10);
    title->setFont(big);
    box->addWidget(title);

    auto *part = new QPushButton(QCoreApplication::translate("cadcat", "New &Part"));
    auto *product = new QPushButton(QCoreApplication::translate("cadcat", "New &Assembly"));
    auto *line = new QHBoxLayout;
    line->addWidget(part);
    line->addWidget(product);
    auto *drawing = new QPushButton(QCoreApplication::translate("cadcat", "&Drawing"));
    connect(drawing, &QPushButton::clicked, this, [this] { new_sheet(); });
    line->addWidget(drawing);
    line->addStretch(1);
    box->addLayout(line);
    connect(part, &QPushButton::clicked, this, [this] { new_document(false); });
    connect(product, &QPushButton::clicked, this, [this] { new_document(true); });

    box->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Recently opened")));
    recent_list_ = new QListWidget;
    box->addWidget(recent_list_, 1);
    connect(recent_list_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString path = item->data(Qt::UserRole).toString();
        if (!path.isEmpty()) {
            openPath(path);
        }
    });

    auto *exit = new QPushButton(QCoreApplication::translate("cadcat", "E&xit"));
    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(exit);
    box->addLayout(bottom);
    connect(exit, &QPushButton::clicked, qApp, &QApplication::closeAllWindows);

    rebuild_start_page();
    return page;
}

void NgShell::rebuild_start_page() {
    recent_list_->clear();
    int index = 0;
    const int shown = NgGeneralSettings::load().recent_count;
    for (const QString &path : recent_) {
        if (index >= shown) {
            break;
        }
        auto *item = new QListWidgetItem(numbered(index++, QFileInfo(path).fileName()),
                                         recent_list_);
        item->setData(Qt::UserRole, path);
    }
    recent_list_->setEnabled(index > 0);
}

void NgShell::rebuild_recent_menus() {
    for (size_t index = 0; index < recent_actions_.size(); ++index) {
        QAction *action = recent_actions_[index];
        if (index < static_cast<size_t>(std::min(recent_.size(), static_cast<qsizetype>(NgGeneralSettings::load().recent_count)))) {
            action->setText(numbered(static_cast<int>(index),
                                     QFileInfo(recent_.at(index)).fileName()));
            action->setVisible(true);
        } else {
            action->setVisible(false);
        }
    }
}

void NgShell::add_edit_actions() {
    // The classic Edit. Undo and Redo follow the focused document (P1):
    // their labels come from the kernel's document query and say what
    // step goes or comes back ("Undo Add Box1"). The rest waits for
    // the selection, the way it is greyed in classic CAD over an empty one.
    auto *edit = menuBar()->addMenu(tr("&Edit"));
    undo_action_ = edit->addAction(tr("&Undo Select element"), QKeySequence::Undo,
                                   this, [this] { undo_redo(false); });
    undo_action_->setEnabled(false);
    redo_action_ = edit->addAction(tr("&Redo"), QKeySequence::Redo,
                                   this, [this] { undo_redo(true); });
    redo_action_->setEnabled(false);
    edit->addSeparator();
    edit->addAction(tr("&Update"), QKeySequence(QStringLiteral("Ctrl+U")), this, [this] {
        if (Doc *doc = active_doc()) {
            if (doc->document->is_product()) {
                update_assembly(*doc);   // every part's linked copies, then the assembly takes its parts again
            }
            if (!doc->document->is_product() || !doc->measures.isEmpty()) {
                update_all(*doc);
            }
        }
    });
    edit->addSeparator();
    edit->addAction(tr("Cu&t"), QKeySequence::Cut)->setEnabled(false);
    copy_action_ = edit->addAction(tr("&Copy"), QKeySequence::Copy, this, [this] {
        if (NgSketcher *current = focused_sketcher(); current != nullptr && current->active()) {
            current->copy_selection();
        } else if (active_drawing() != nullptr) {
            return;
        } else if (Doc *part = active_doc(); part != nullptr && !part->document->is_product()) {
            if (copy_selection(*part, QModelIndex())) {
                return;
            }
            if (part->sel_kind == QLatin1String("geoset")) {
                copy_set(*part, part->sel_uid.mid(QStringLiteral("geoset:").size()));
            } else if (part->sel_kind == QLatin1String("feature")) {
                copy_element(*part, part->sel_uid);
            } else {
                copy_body(*part, part->sel_uid);   // the body selected in the tree
            }
        }
    });
    paste_action_ = edit->addAction(tr("&Paste"), QKeySequence::Paste, this, [this] {
        // Over a drawing with no tool in hand, Ctrl+V takes Select up first.
        const bool take_up = active_drawing() != nullptr && focused_sketcher() == nullptr && NgSketcher::something_copied();
        if (NgSketcher *current = focused_sketcher(take_up); current != nullptr && current->active()) {
            if (take_up) {
                current->set_tool(NgSketcher::Tool::Select);
            }
            current->paste_at_mouse();
        } else if (active_drawing() != nullptr) {
            return;
        } else if (Doc *part = active_doc(); part != nullptr && !part->document->is_product()) {
            paste_body(*part, part->sel_kind.isEmpty() ? QStringLiteral("root") : part->sel_kind, part->sel_uid, false);
        }
    });
    paste_special_action_ = edit->addAction(tr("Paste &Special..."), this, [this] {
        if (Doc *part = active_doc(); part != nullptr && !part->document->is_product()
                                       && !(part->sketcher != nullptr && part->sketcher->active())) {
            paste_body(*part, part->sel_kind.isEmpty() ? QStringLiteral("root") : part->sel_kind, part->sel_uid, true);
        }
    });
    edit->addSeparator();
    edit->addAction(tr("Lin&ks..."), this, [this] { show_desk(); });   // the classic Edit > Links: the same window as File > Desk
    edit->addAction(tr("&Delete	Del"), this, [this] { delete_pressed(); });   // the key itself is the window's shortcut below
    sketch_delete_ = new QShortcut(QKeySequence(Qt::Key_Delete), this, [this] { delete_pressed(); });
    auto *space = new QShortcut(QKeySequence(Qt::Key_Space), this, [this] { hide_show_pressed(); });
    space->setAutoRepeat(false);   // a held key must not blink the part
    edit->addSeparator();
    edit->addAction(tr("&Search..."), QKeySequence::Find)->setEnabled(false);
    edit->addSeparator();
    edit->addAction(tr("&Properties"), QKeySequence(QStringLiteral("Alt+Enter")))
        ->setEnabled(false);

    // What Assembly Design adds to Edit (the R19 guide's Edit Menu
    // page): moving components and the component commands. They join
    // the bar only over an assembly window.
    assembly_edit_actions_.append(edit->addSeparator());
    auto *move = edit->addMenu(tr("&Move"));
    grey_all(move, {QT_TR_NOOP("Manipulate..."), QT_TR_NOOP("Snap"), QT_TR_NOOP("Smart Move"), QT_TR_NOOP("Explode in Assembly Design")});
    assembly_edit_actions_.append(move->menuAction());
    assembly_edit_actions_.append(
        greyed(edit, tr("Compone&nt Constraints")));
    auto *components = edit->addMenu(tr("Compon&ents"));
    grey_all(components, {QT_TR_NOOP("Replace Components")});
    assembly_edit_actions_.append(components->menuAction());
    for (QAction *action : assembly_edit_actions_) {
        action->setVisible(false);   // the part and the start page lack them
    }
}

void NgShell::add_standard_bar() {
    // Modeleta's File bar at the bottom (2026-12-13): only the commands that work - New, Open, Save, Undo, Redo; print and
    // the clipboard come back with their commands.
    standard_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "File"), this);
    addToolBar(Qt::BottomToolBarArea, standard_bar_);
    standard_bar_->setObjectName(QStringLiteral("StandardBar"));
    standard_bar_->setMovable(true);
    standard_bar_->setFloatable(true);
    standard_bar_->setAllowedAreas(Qt::AllToolBarAreas);
    standard_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    standard_bar_->setIconSize(QSize(24, 24));

    const auto add = [this](QAction *action, const char *key, const QString &tip) {
        action->setIcon(toolbar_icon(QString::fromLatin1(key)));
        action->setToolTip(tip);
        standard_bar_->addAction(action);
    };
    add(new_action_, "new", tr("New Part"));
    add(open_action_, "open", tr("Open"));
    add(save_action_, "save", tr("Save"));
    standard_bar_->addSeparator();
    add(undo_action_, "undo", tr("Undo"));
    add(redo_action_, "redo", tr("Redo"));
}

namespace {
QIcon sketch_icon(const QString &key);
} // namespace

void NgShell::build_part_bar() {
    // The classic vertical Part Design toolbar, as one bar: Sketch and Body, the sketch-based features, the
    // dress-up ones, patterns and Boolean operations. An icon is greyed while nothing could take it
    // (a new part: no sketch to raise, no body to cut); update_part_bar() decides after every command.
    part_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Part Design"), this);
    part_bar_->setObjectName(QStringLiteral("PartDesignBar"));
    part_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    part_bar_->setMovable(true);
    addToolBar(Qt::RightToolBarArea, part_bar_);

    const auto add = [this](const char *key, const QString &tip, const std::function<void()> &run) {
        QAction *action = part_bar_->addAction(toolbar_icon(QString::fromLatin1(key)), tip);
        action->setToolTip(tip);
        if (run) {
            connect(action, &QAction::triggered, this, [run] { run(); });
        } else {
            action->setEnabled(false);   // the kernel can do it, the dialog is not here yet
        }
        return action;
    };
    bar_body_ = add("body_new", tr("Body"), [this] { insert_body(); });   // above Sketch: far from Pad's like icon
    bar_sketch_ = add("sketch", tr("Sketch"), [this] { begin_sketch(); });
    part_bar_->addSeparator();
    bar_pad_ = add("pad", tr("Extrude"), [this] { insert_pad(); });
    bar_pocket_ = add("pocket", tr("Extruded Cut"), [this] { insert_pocket(); });
    bar_shaft_ = add("shaft", tr("Revolve"), [this] { insert_shaft(); });
    bar_groove_ = add("groove", tr("Revolved Cut"), [this] { insert_groove(); });
    bar_rib_ = add("rib", tr("Rib"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { rib_dialog(*doc, QString(), false); } });
    bar_slot_ = add("slot", tr("Slot"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { rib_dialog(*doc, QString(), true); } });
    bar_hole_ = add("hole", tr("Hole"), [this] { insert_hole(); });
    part_bar_->addSeparator();
    bar_fillet_ = add("fillet", tr("Edge Fillet"), [this] { insert_fillet(0); });
    if (auto *button = qobject_cast<QToolButton *>(part_bar_->widgetForAction(bar_fillet_))) {
        // The classic Fillets sub-toolbar: the last used one stays on the button, the drop-down offers the others
        auto *menu = new QMenu(button);
        menu->addAction(tr("Edge Fillet"), this, [this] { insert_fillet(0); });
        menu->addAction(tr("Variable Radius Fillet"), this, [this] { insert_fillet(1); });
        menu->addAction(tr("Chordal Fillet"), this, [this] { insert_fillet(2); });
        button->setMenu(menu);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    bar_chamfer_ = add("chamfer", tr("Chamfer"), [this] { insert_chamfer(); });
    bar_mirror_ = add("mirror", tr("Mirror"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { mirror_dialog(*doc, QString()); } });
    bar_pattern_ = add("pattern", tr("Rectangular Pattern"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { pattern_dialog(*doc, QString()); } });
    if (auto *button = qobject_cast<QToolButton *>(part_bar_->widgetForAction(bar_pattern_))) {
        // The patterns' sub-toolbar: the drop-down offers the circular one.
        auto *menu = new QMenu(button);
        menu->addAction(toolbar_icon(QStringLiteral("pattern")), QCoreApplication::translate("cadcat", "Rectangular Pattern"), this,
                        [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { pattern_dialog(*doc, QString(), false); } });
        menu->addAction(toolbar_icon(QStringLiteral("pattern")), QCoreApplication::translate("cadcat", "Circular Pattern"), this,
                        [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { pattern_dialog(*doc, QString(), true); } });
        button->setMenu(menu);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    bar_draft_ = add("draft", tr("Draft Angle"), [this] { insert_draft(); });
    bar_shell_ = add("shell", tr("Shell"), [this] { insert_shell(); });
    bar_move_face_ = add("move_face", tr("Move Face"), [this] { insert_move_face(); });
    bar_thickness_ = add("thickness", tr("Thickness"), [this] { insert_thickness(); });
    bar_remove_face_ = add("remove_face", tr("Remove Face"), [this] { insert_remove_face(); });
    part_bar_->addSeparator();
    {
        // The classic Surface-Based Features sub-toolbar (Split is in the Transformations bar, shared with surfaces): the last used one
        // stays on the button, the drop-down offers the other.
        const auto current = std::make_shared<std::function<void()>>([this] {
            if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                thick_dialog(*doc, QString());
            }
        });
        QAction *surface_based = part_bar_->addAction(toolbar_icon(QStringLiteral("thick_surface")), QCoreApplication::translate("cadcat", "Thick Surface"));
        surface_based->setToolTip(QCoreApplication::translate("cadcat", "Thick Surface"));
        connect(surface_based, &QAction::triggered, this, [current] { (*current)(); });
        if (auto *button = qobject_cast<QToolButton *>(part_bar_->widgetForAction(surface_based))) {
            auto *menu = new QMenu(button);
            const auto item = [this, menu, surface_based, current](const char *key, const QString &text, const std::function<void()> &run) {
                QAction *entry = menu->addAction(toolbar_icon(QString::fromLatin1(key)), text);
                connect(entry, &QAction::triggered, this, [entry, surface_based, current, run] {
                    surface_based->setIcon(entry->icon());
                    surface_based->setToolTip(entry->text());
                    *current = run;
                    run();
                });
            };
            item("thick_surface", QCoreApplication::translate("cadcat", "Thick Surface"), [this] {
                if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                    thick_dialog(*doc, QString());
                }
            });
            item("close_surface", QCoreApplication::translate("cadcat", "Close Surface"), [this] {
                if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                    close_surface_dialog(*doc, QString());
                }
            });
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
    }
    part_bar_->addSeparator();
    {
        // The classic Boolean Operations sub-toolbar: the last used one stays on the button, the drop-down offers the others.
        const auto operation = [this](const QString &op) { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { boolean_dialog(*doc, QString(), op); } };
        const auto current = std::make_shared<QString>(QStringLiteral("join"));
        QAction *boolean = part_bar_->addAction(toolbar_icon(QStringLiteral("bool_add")), QCoreApplication::translate("cadcat", "Add"));
        boolean->setToolTip(QCoreApplication::translate("cadcat", "Add: the body picked joins the work object"));
        connect(boolean, &QAction::triggered, this, [operation, current] { operation(*current); });
        if (auto *button = qobject_cast<QToolButton *>(part_bar_->widgetForAction(boolean))) {
            auto *menu = new QMenu(button);
            const auto item = [this, menu, boolean, current, operation](const char *icon, const QString &text, const QString &op) {
                QAction *entry = menu->addAction(toolbar_icon(QString::fromLatin1(icon)), text);
                connect(entry, &QAction::triggered, this, [entry, boolean, current, operation, op] {
                    boolean->setIcon(entry->icon());
                    boolean->setToolTip(entry->text());
                    *current = op;
                    operation(op);
                });
            };
            item("bool_add", QCoreApplication::translate("cadcat", "Add"), QStringLiteral("join"));
            item("bool_remove", QCoreApplication::translate("cadcat", "Remove"), QStringLiteral("cut"));
            item("bool_intersect", QCoreApplication::translate("cadcat", "Intersect"), QStringLiteral("intersect"));
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
        bar_boolean_ = boolean;
        bar_split_ = add("gs_split", tr("Split"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { split_dialog(*doc); } });
        bar_trim_ = add("gs_trim", tr("Trim"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { trim_dialog(*doc); } });
        bar_check_ = add("gs_check", tr("Check Geometry"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { check_dialog(*doc); } });
        bar_heal_ = add("gs_heal", tr("Healing"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { heal_dialog(*doc); } });
        bar_join_ = add("gs_join", tr("Join"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { join_dialog(*doc); } });
        bar_solid_ = add("close_surface", tr("Solid from Surfaces"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { close_surface_dialog(*doc, QString()); } });
    }
    // What this version has not made over yet is not shown (docs/DIL-0.3.md): the commands come back one by one.
    for (QAction *action : part_bar_->actions()) {
        action->setVisible(action == bar_body_ || action == bar_boolean_ || action == bar_split_ || action == bar_trim_ || action == bar_check_ || action == bar_heal_ || action == bar_join_ || action == bar_solid_ || action == bar_sketch_ || action == bar_pad_ || action == bar_pocket_ || action == bar_shaft_ || action == bar_groove_ || action == bar_hole_
                           || action == bar_fillet_ || action == bar_chamfer_ || action == bar_mirror_ || action == bar_pattern_
                           || action == bar_draft_ || action == bar_shell_ || action == bar_remove_face_ || action == bar_thickness_ || action == bar_move_face_);
    }
    build_common_bar();   // under the solid bar, in its column
    build_geo_bar();
    // Three bars by subject: what joins and heals surfaces goes to the curves and surfaces, what serves solids and surfaces alike to
    // the common bar. A button moved keeps its drop-down.
    const auto move = [this](QAction *action, QToolBar *to) {
        QMenu *menu = nullptr;
        if (auto *button = qobject_cast<QToolButton *>(part_bar_->widgetForAction(action)); button != nullptr && button->menu() != nullptr) {
            menu = button->menu();
            menu->setParent(to, menu->windowFlags());
        }
        part_bar_->removeAction(action);
        to->addAction(action);
        if (auto *button = qobject_cast<QToolButton *>(to->widgetForAction(action)); button != nullptr && menu != nullptr) {
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
    };
    geo_bar_->addSeparator();
    move(bar_join_, geo_bar_);
    move(bar_heal_, geo_bar_);
    for (QAction *action : {bar_split_, bar_trim_, bar_mirror_, bar_pattern_, bar_check_}) {
        move(action, common_bar_);
    }
    build_tools_bar();
    {
        // The assembly's bar, on the right: Insert Part, the four constraints, Ground and Rigid Group.
        assembly_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Constraints"), this);
        assembly_bar_->setObjectName(QStringLiteral("ConstraintsBar"));
        assembly_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
        assembly_bar_->setMovable(true);
        assembly_bar_->setFloatable(true);
        assembly_bar_->setAllowedAreas(Qt::AllToolBarAreas);
        addToolBar(Qt::RightToolBarArea, assembly_bar_);
        const auto constraint = [this](const char *icon, const QString &tip, const std::function<void()> &run) {
            QAction *action = assembly_bar_->addAction(toolbar_icon(QString::fromLatin1(icon)), tip);
            action->setToolTip(tip);
            connect(action, &QAction::triggered, this, [run] { run(); });
        };
        constraint("asm_insert", QCoreApplication::translate("cadcat", "Insert Part"), [this] { open_insert(); });
        assembly_bar_->addSeparator();
        constraint("asm_coincidence", QCoreApplication::translate("cadcat", "Coincidence Constraint: planes coplanar, axes concentric, points together"), [this] { insert_constraint(QStringLiteral("coincidence")); });
        constraint("asm_contact", QCoreApplication::translate("cadcat", "Contact Constraint: faces touching"), [this] { insert_constraint(QStringLiteral("contact")); });
        constraint("asm_offset", QCoreApplication::translate("cadcat", "Offset Constraint: elements at a distance"), [this] { insert_constraint(QStringLiteral("offset")); });
        constraint("asm_angle", QCoreApplication::translate("cadcat", "Angle Constraint"), [this] { insert_constraint(QStringLiteral("angle")); });
        assembly_bar_->addSeparator();
        constraint("asm_fix", QCoreApplication::translate("cadcat", "Ground / Release: the chosen component stays in place (again: free)"), [this] { fix_component(); });
        constraint("asm_fix_together", QCoreApplication::translate("cadcat", "Rigid Group: the chosen components move as one"), [this] { fix_together(); });
        constraint("asm_clash", QCoreApplication::translate("cadcat", "Interference Check: find the parts that run into each other"), [this] { open_clash(); });
        constraint("asm_dof", QCoreApplication::translate("cadcat", "Degrees of Freedom: what moves"), [this] { open_dof(); });
        if (QAction *marks = findChild<QAction *>(QStringLiteral("ShowConstraintMarks"))) {
            assembly_bar_->addSeparator();
            assembly_bar_->addAction(marks);
        }
        assembly_bar_->setVisible(false);
    }
    apply_icon_size();
    update_part_bar();
}

void NgShell::build_common_bar() {
    // The commands that serve solids, surfaces and curves alike (the classic Transformations and Operations): one bar for both
    // worlds, below the solid bar. The patterns join it here.
    common_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Common"), this);
    common_bar_->setObjectName(QStringLiteral("TransformationsBar"));
    common_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    common_bar_->setMovable(true);
    addToolBar(Qt::RightToolBarArea, common_bar_);
    const auto add = [this](const char *key, const QString &tip, const std::function<void()> &run) {
        QAction *action = common_bar_->addAction(toolbar_icon(QString::fromLatin1(key)), tip);
        action->setToolTip(tip);
        if (run) {
            connect(action, &QAction::triggered, this, [run] { run(); });
        } else {
            action->setEnabled(false);
        }
    };
    add("gs_translate", tr("Translate"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString()); } });
    add("gs_rotate", tr("Rotate"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_ROTATE); } });
    add("gs_symmetry", tr("Symmetry"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_SYMMETRY); } });
    add("gs_scaling", tr("Scaling"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_SCALING); } });
    add("gs_affinity", tr("Affinity"), [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_AFFINITY); } });
    // What this version has not made over yet is not shown.
    for (QAction *action : common_bar_->actions()) {
        action->setVisible(false);
    }
}

void NgShell::build_tools_bar() {
    // The classic Tools toolbar. Update comes first: it brings the copies pasted With Link from other files up to date
    // (Synchronize All), and it is grey while every link is in step.
    tools_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Tools"), this);
    retire_bar(tools_bar_);
    tools_bar_->setObjectName(QStringLiteral("ToolsBar"));
    tools_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tools_bar_->setMovable(true);
    tools_bar_->setFloatable(true);
    tools_bar_->setAllowedAreas(Qt::AllToolBarAreas);
    addToolBar(Qt::BottomToolBarArea, tools_bar_);
    update_action_ = tools_bar_->addAction(toolbar_icon(QStringLiteral("update")), QCoreApplication::translate("cadcat", "Update"));
    update_action_->setToolTip(QCoreApplication::translate("cadcat", "Update: bring the copies pasted With Link up to date (grey when they all are)"));
    update_action_->setEnabled(false);
    connect(update_action_, &QAction::triggered, this, [this] {
        Doc *doc = active_doc();
        if (doc == nullptr) {
            return;
        }
        if (!doc->document->is_product()) {
            synchronize_all(*doc);
            return;
        }
        update_assembly(*doc);
    });
    QAction *axis_system = tools_bar_->addAction(toolbar_icon(QStringLiteral("axis_system")), QCoreApplication::translate("cadcat", "Axis System"));
    axis_system->setToolTip(QCoreApplication::translate("cadcat", "Axis System: a local axis system at a point, along edges, axes or faces"));
    connect(axis_system, &QAction::triggered, this, [this] { insert_axis_system(); });
    // The classic Measure toolbar, common to every environment: Measure Between (Item and Inertia follow).
    tools_bar_->addSeparator();
    QAction *between = tools_bar_->addAction(toolbar_icon(QStringLiteral("measure_between")), QCoreApplication::translate("cadcat", "Measure Between"));
    between->setToolTip(QCoreApplication::translate("cadcat", "Measure Between: the distance and the angle between two elements"));
    connect(between, &QAction::triggered, this, [this] { open_measure_between(false); });
    QAction *item = tools_bar_->addAction(toolbar_icon(QStringLiteral("measure_item")), QCoreApplication::translate("cadcat", "Measure Item"));
    item->setToolTip(QCoreApplication::translate("cadcat", "Measure Item: the length, radius, area or volume of one element"));
    connect(item, &QAction::triggered, this, [this] { open_measure_between(true); });
    QAction *inertia = tools_bar_->addAction(toolbar_icon(QStringLiteral("measure_inertia")), QCoreApplication::translate("cadcat", "Measure Inertia"));
    inertia->setToolTip(QCoreApplication::translate("cadcat", "Measure Inertia: the volume and the mass of a body or of the whole design, with a material's density"));
    connect(inertia, &QAction::triggered, this, [this] { open_inertia_analysis(); });
}

// Create geometry: points at the places a measure found, in the active Geometrical Set of the part (a new one when there is none).
void NgShell::create_points_at(const std::vector<std::array<double, 3>> &places, const QString &what) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Create geometry: open the part the points belong to (an assembly keeps no geometry of its own yet)"));
        return;
    }
    try {
        ensure_geo_set(*doc);
        for (const std::array<double, 3> &place : places) {
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_point")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")},
                                                                              {QStringLiteral("point"), QJsonArray{place[0], place[1], place[2]}}}}};
            doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})
                                       .toJson(QJsonDocument::Compact).toStdString());
            add_to_active_set(*doc);
            hoist_construction(*doc, QString());
        }
        refresh_document(*doc, false);
        update_part_bar();
        hint_->setText(QCoreApplication::translate("cadcat", "Create geometry: %1 point(s) made at %2").arg(places.size()).arg(what));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// Surfaces that came from a file stand in a Geometrical Set, not as bodies (the classic way). The kernel gives every surface a base
// feature of its own; those whose bodies are all surfaces join the set, as part of the import's step.
void NgShell::surfaces_into_set(Doc &doc) {
    try {
        const auto ask = [&doc](const char *json) { return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json))); };
        const QJsonArray bodies = ask(R"({"query":"bodies","properties":true})").array();
        QJsonArray members;
        for (const QJsonValue &row : ask(R"({"query":"timeline"})").object().value(QStringLiteral("features")).toArray()) {
            const QString uid = row.toObject().value(QStringLiteral("uid")).toString();
            if (row.toObject().value(QStringLiteral("type")).toString() != QLatin1String("base")) {
                continue;
            }
            int own = 0, sheets = 0;
            for (const QJsonValue &value : bodies) {
                const QJsonObject body = value.toObject();
                if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) == uid) {
                    ++own;
                    sheets += body.value(QStringLiteral("kind")).toString() == QLatin1String("sheet");
                }
            }
            if (own > 0 && own == sheets) {
                members.append(uid);
            }
        }
        if (members.isEmpty()) {
            return;
        }
        const QJsonObject sets{{QStringLiteral("active"), QString()},
                               {QStringLiteral("counter"), 1},
                               {QStringLiteral("sets"), QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("GS1")},
                                                                               {QStringLiteral("name"), QStringLiteral("Geometry Folder.1")},
                                                                               {QStringLiteral("parent"), QStringLiteral("root")},
                                                                               {QStringLiteral("members"), members}}}}};
        into_last_step(doc, [this, &doc, &sets] { write_geo_sets(doc, sets); });
        refresh_document(doc, false);
        rebuild_tree(doc);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// The points of an imported file become Point features of the part, with the file's names, as one step.
void NgShell::import_points(Doc &doc, const QVector<FilePoint> &points, const QVector<FilePlane> &planes, const QVector<FileCurve> &curves) {
    try {
        const int depth = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})")))
                              .object().value(QStringLiteral("undo_depth")).toInt();
        ensure_geo_set(doc);
        for (const FilePoint &point : points) {
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_point")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")},
                                                                              {QStringLiteral("point"), QJsonArray{point.at[0], point.at[1], point.at[2]}}}}};
            const QString uid = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                                    QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})
                                        .toJson(QJsonDocument::Compact).toStdString())))
                                    .object().value(QStringLiteral("uid")).toString();
            if (!point.name.isEmpty() && !uid.isEmpty()) {
                try {
                    doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("rename_feature")},
                                                                    {QStringLiteral("uid"), uid}, {QStringLiteral("name"), point.name}})
                                              .toJson(QJsonDocument::Compact).toStdString());
                } catch (const KernelError &) {
                    // a name the kernel will not take (given twice): the point keeps its own
                }
            }
            add_to_active_set(doc);
            doc.dead_elements.append(uid);   // came ready: no history behind it
        }
        for (const FilePlane &plane : planes) {
            const auto vec = [](const std::array<double, 3> &v) { return QJsonArray{v[0], v[1], v[2]}; };
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_plane")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("origin"), vec(plane.origin)},
                                                                              {QStringLiteral("x_axis"), vec(plane.x_axis)}, {QStringLiteral("y_axis"), vec(plane.y_axis)}}}};
            const QString uid = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                                    QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})
                                        .toJson(QJsonDocument::Compact).toStdString())))
                                    .object().value(QStringLiteral("uid")).toString();
            if (!plane.name.isEmpty() && !uid.isEmpty()) {
                try {
                    doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("rename_feature")},
                                                                    {QStringLiteral("uid"), uid}, {QStringLiteral("name"), plane.name}})
                                              .toJson(QJsonDocument::Compact).toStdString());
                } catch (const KernelError &) {
                }
            }
            add_to_active_set(doc);
            doc.dead_elements.append(uid);
        }
        // The curves: a single straight one is a Line (an axis and a direction to the commands), the others curves.
        for (const FileCurve &curve : curves) {
            QJsonObject def{{QStringLiteral("type"), QStringLiteral("curve_copy")}, {QStringLiteral("curves"), curve.pieces}};
            const QJsonObject first = curve.pieces.first().toObject();
            if (curve.pieces.size() == 1 && first.value(QStringLiteral("type")).toString() == QLatin1String("line")) {
                const auto end = [&first](const char *key) { return QJsonObject{{QStringLiteral("point"), first.value(QLatin1String(key))}}; };
                def = QJsonObject{{QStringLiteral("type"), QStringLiteral("line")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")},
                                                                              {QStringLiteral("point1"), end("start")}, {QStringLiteral("point2"), end("end")}}}};
            }
            QString uid;
            try {
                uid = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                          QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}})
                              .toJson(QJsonDocument::Compact).toStdString())))
                          .object().value(QStringLiteral("uid")).toString();
            } catch (const KernelError &error) {
                log_line(QStringLiteral("import: the curve %1 is left out: %2").arg(curve.name, QString::fromStdString(error.what())));
                continue;
            }
            if (!curve.name.isEmpty() && !uid.isEmpty()) {
                try {
                    doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("rename_feature")},
                                                                    {QStringLiteral("uid"), uid}, {QStringLiteral("name"), curve.name}})
                                              .toJson(QJsonDocument::Compact).toStdString());
                } catch (const KernelError &) {
                }
            }
            add_to_active_set(doc);
            doc.dead_elements.append(uid);
        }
        into_last_step(doc, [this, &doc] { save_part_state(doc); });
        const int now = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})")))
                            .object().value(QStringLiteral("undo_depth")).toInt();
        if (now > depth + 1) {
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                            {QStringLiteral("label"), QCoreApplication::translate("cadcat", "Import Wireframe")}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        }
        refresh_document(doc, false);
        update_part_bar();
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// Keep measure: the record joins the design's measures (a row under Measures; the lines and marks are as they were measured).
void NgShell::keep_measure(const QJsonObject &record_in) {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QJsonObject record = record_in;
    int number = 0, id = 0;
    const QString type = record.value(QStringLiteral("type")).toString();
    for (const QJsonValue &value : doc->measures) {
        const QJsonObject other = value.toObject();
        id = qMax(id, other.value(QStringLiteral("id")).toString().mid(1).toInt());
        if (other.value(QStringLiteral("type")).toString() == type) {
            number = qMax(number, other.value(QStringLiteral("label")).toString().section(QLatin1Char('.'), -1).toInt());
        }
    }
    const QString name = type == QLatin1String("between") ? QCoreApplication::translate("cadcat", "Measure Between") : type == QLatin1String("inertia") ? QCoreApplication::translate("cadcat", "Measure Inertia")
                                                                                                                                   : QCoreApplication::translate("cadcat", "Measure Item");
    record.insert(QStringLiteral("id"), QStringLiteral("M%1").arg(id + 1));
    record.insert(QStringLiteral("label"), QStringLiteral("%1.%2").arg(name).arg(number + 1));
    doc->measures.append(record);
    save_part_state(*doc);   // (a change of the design: it is asked for at closing)
    rebuild_tree(*doc);
    refresh_measure_marks(*doc);
    hint_->setText(QCoreApplication::translate("cadcat", "%1 kept under Measures").arg(record.value(QStringLiteral("label")).toString()));
}

void NgShell::refresh_measure_marks(Doc &doc) {
    if (doc.viewer == nullptr) {
        return;
    }
    std::vector<NgViewer::MeasureMark> marks;
    for (const QJsonValue &value : doc.measures) {
        const QJsonObject record = value.toObject();
        if (!record.value(QStringLiteral("visible")).toBool(true)) {
            continue;
        }
        for (const QJsonValue &entry : record.value(QStringLiteral("marks")).toArray()) {
            const QJsonObject mark = entry.toObject();
            const QJsonArray a = mark.value(QStringLiteral("a")).toArray(), b = mark.value(QStringLiteral("b")).toArray();
            if (a.size() != 3 || b.size() != 3) {
                continue;
            }
            NgViewer::MeasureMark drawn;
            for (int i = 0; i < 3; ++i) {
                drawn.a[i] = a.at(i).toDouble();
                drawn.b[i] = b.at(i).toDouble();
            }
            drawn.text = mark.value(QStringLiteral("text")).toString();
            drawn.strong = !doc.selected_measure.isEmpty() && record.value(QStringLiteral("id")).toString() == doc.selected_measure;
            marks.push_back(drawn);
        }
    }
    doc.viewer->set_kept_marks(std::move(marks));
}

// A kept measure picked in the tree: its figure is drawn strong and the elements it measured are lit, so it is seen where it belongs.
void NgShell::highlight_measure(Doc &doc) {
    refresh_measure_marks(doc);
    if (doc.viewer == nullptr || doc.selected_measure.isEmpty()) {
        return;
    }
    for (const QJsonValue &value : doc.measures) {
        const QJsonObject record = value.toObject();
        if (record.value(QStringLiteral("id")).toString() != doc.selected_measure) {
            continue;
        }
        QStringList lit;
        for (const char *key : {"a", "b"}) {
            const QJsonObject item = record.value(QLatin1String(key)).toObject();
            const QString kind = item.value(QStringLiteral("kind")).toString();
            const QString body = item.value(QStringLiteral("body")).toString();
            if (body.isEmpty()) {
                continue;
            }
            if (kind == QLatin1String("datum")) {
                const bool origin = body == QLatin1String("xy") || body == QLatin1String("yz") || body == QLatin1String("xz");
                lit << (origin ? QStringLiteral("datum:") + body : QStringLiteral("construct:") + body);
            } else if (kind == QLatin1String("body") || kind == QLatin1String("face") || kind == QLatin1String("edge") || kind == QLatin1String("vertex")
                       || kind == QLatin1String("component")) {
                if (kind != QLatin1String("component")) {
                    lit << body;
                }
            }
        }
        if (!lit.isEmpty()) {
            doc.viewer->select_bodies(lit);
        }
        return;
    }
}

// Edit > Update: the copies pasted With Link are brought up to date, then the kept measures the kernel can ask again.
void NgShell::update_all(Doc &doc) {
    if (!doc.document->is_product() && !doc.ext_links.isEmpty()) {
        synchronize_all(doc);
    }
    int measures = 0;
    for (const QJsonValue &value : doc.measures) {
        const QString id = value.toObject().value(QStringLiteral("id")).toString();
        update_measure(doc, id);
        ++measures;
    }
    if (doc.ext_links.isEmpty() && measures == 0) {
        hint_->setText(QCoreApplication::translate("cadcat", "Update: nothing to bring up to date"));
    }
}

bool NgShell::any_element_shown(Doc &doc, const QStringList &uids) {
    try {
        const QJsonArray features = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object()
                                        .value(QStringLiteral("features")).toArray();
        const QJsonArray bodies = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})"))).array();
        for (const QJsonValue &value : features) {
            const QJsonObject row = value.toObject();
            const QString uid = row.value(QStringLiteral("uid")).toString();
            if (!uids.contains(uid)) {
                continue;
            }
            bool surface = false;
            for (const QJsonValue &body : bodies) {
                if (body.toObject().value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) == uid) {
                    surface = true;
                    if (body.toObject().value(QStringLiteral("visible")).toBool(true)) {
                        return true;
                    }
                }
            }
            if (!surface && row.contains(QStringLiteral("visible")) && row.value(QStringLiteral("visible")).toBool(true)) {
                return true;
            }
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    return false;
}

void NgShell::set_elements_visible(Doc &doc, const QStringList &uids, bool visible) {
    const auto depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
    };
    try {
        const int before = depth();
        const QJsonArray features = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object()
                                        .value(QStringLiteral("features")).toArray();
        for (const QJsonValue &value : features) {
            const QJsonObject row = value.toObject();
            const QString uid = row.value(QStringLiteral("uid")).toString();
            if (!uids.contains(uid)) {
                continue;
            }
            const QStringList bodies = bodies_of_feature(*doc.document, uid);
            for (const QString &body : bodies) {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body},
                                                               {QStringLiteral("visible"), visible}}).toStdString());
            }
            if (bodies.isEmpty() && row.contains(QStringLiteral("visible"))) {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")}, {QStringLiteral("uid"), uid},
                                                               {QStringLiteral("visible"), visible}}).toStdString());
            }
        }
        if (depth() > before + 1) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                                                           {QStringLiteral("label"), visible ? QStringLiteral("Show") : QStringLiteral("Hide")}}).toStdString());
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    refresh_document(doc, false);
    rebuild_tree(doc);
}

bool NgShell::set_selection_visible(Doc &doc, const QModelIndex &at, bool visible) {
    if (doc.tree == nullptr) {
        return false;
    }
    const QModelIndexList rows = doc.tree->selected_indexes();
    if (rows.size() < 2 || (at.isValid() && !rows.contains(at))) {
        return false;
    }
    // Read the rows first: everything below rebuilds the tree.
    QStringList elements;      // features, also those of a selected Geometrical Set
    QStringList bodies;
    QStringList occurrences;
    QStringList measures;
    const QJsonArray sets = doc.document->is_product() ? QJsonArray() : geo_sets(doc).value(QStringLiteral("sets")).toArray();
    for (const QModelIndex &row : rows) {
        const QString kind = row.data(KindRole).toString();
        const QString uid = row.data(UidRole).toString();
        if (kind == QLatin1String("feature") && feature_number(uid) > 0) {
            elements << uid;
        } else if (kind == QLatin1String("geoset")) {
            for (const QJsonValue &set : sets) {
                if (QStringLiteral("geoset:") + set.toObject().value(QStringLiteral("id")).toString() == uid) {
                    for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
                        elements << member.toString();
                    }
                }
            }
        } else if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && uid != kEmptyPartBody
                   && !doc.empty_bodies.contains(uid)) {
            bodies << uid;
        } else if (kind == QLatin1String("occurrence") && !uid.isEmpty()) {
            occurrences << uid;
        } else if (kind == QLatin1String("component") && doc.document->is_product() && !row.data(LinkRole).toString().isEmpty()) {
            bodies += bodies_of_file(*doc.document, QFileInfo(row.data(LinkRole).toString()).absoluteFilePath());
        } else if (kind == QLatin1String("measure")) {
            measures << uid;
        }
    }
    elements.removeDuplicates();
    bodies.removeDuplicates();
    if (!measures.isEmpty()) {
        for (int i = 0; i < doc.measures.size(); ++i) {
            QJsonObject record = doc.measures.at(i).toObject();
            if (measures.contains(record.value(QStringLiteral("id")).toString())) {
                record.insert(QStringLiteral("visible"), visible);
                doc.measures[i] = record;
            }
        }
        save_part_state(doc);
        refresh_measure_marks(doc);
    }
    const auto depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
    };
    try {
        const int before = depth();
        for (const QString &body : bodies) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body},
                                                           {QStringLiteral("visible"), visible}}).toStdString());
        }
        for (const QString &occurrence : occurrences) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_occurrence_visible")},
                                                           {QStringLiteral("occurrence"), occurrence}, {QStringLiteral("visible"), visible}}).toStdString());
        }
        if (!elements.isEmpty()) {
            set_elements_visible(doc, elements, visible);
        }
        if (depth() > before + 1) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                                                           {QStringLiteral("label"), visible ? QStringLiteral("Show") : QStringLiteral("Hide")}}).toStdString());
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    log_line(QStringLiteral("%1 %2 selected rows").arg(visible ? QStringLiteral("show") : QStringLiteral("hide")).arg(rows.size()));
    refresh_document(doc, false);
    activate_workbench(&doc);   // the Undo label names the new step
    rebuild_tree(doc);
    return true;
}


namespace {

// What an assembly says about hiding: its hidden bodies, and each top placement with its bodies and whether it is shown.
struct NgAssemblyVisibility {
    QSet<QString> hidden_bodies;
    QHash<QString, QStringList> bodies_of_top;
    QSet<QString> hidden_tops;
};

NgAssemblyVisibility assembly_visibility(NgDocument &document) {
    NgAssemblyVisibility out;
    const QJsonDocument bodies = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})")));
    for (const QJsonValue &row : (bodies.isArray() ? bodies.array() : bodies.object().value(QStringLiteral("bodies")).toArray())) {
        if (!row.toObject().value(QStringLiteral("visible")).toBool(true)) {
            out.hidden_bodies.insert(row.toObject().value(QStringLiteral("uid")).toString());
        }
    }
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"components"})"))).object();
    QHash<QString, QStringList> own;
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        QStringList list;
        for (const QJsonValue &body : value.toObject().value(QStringLiteral("bodies")).toArray()) {
            list << body.toString();
        }
        own.insert(value.toObject().value(QStringLiteral("uid")).toString(), list);
    }
    const std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &occurrences) {
        for (const QJsonValue &value : occurrences) {
            const QJsonObject occurrence = value.toObject();
            if (occurrence.value(QStringLiteral("component")).toString() == QLatin1String("C0")) {
                walk(occurrence.value(QStringLiteral("children")).toArray());
                continue;
            }
            const QString uid = occurrence.value(QStringLiteral("uid")).toString();
            out.bodies_of_top.insert(uid, own.value(occurrence.value(QStringLiteral("component")).toString()));
            if (!occurrence.value(QStringLiteral("visible")).toBool(true)) {
                out.hidden_tops.insert(uid);
            }
        }
    };
    walk(components.value(QStringLiteral("occurrences")).toArray());
    return out;
}

}  // namespace

// A part in an assembly can be hidden two ways - its placement, or its bodies - and the tree shows one thing: grey.
void NgShell::mark_assembly_rows(Doc &doc) {
    if (!doc.document->is_product() || doc.tree_model == nullptr) {
        return;
    }
    const NgAssemblyVisibility state = assembly_visibility(*doc.document);
    const QDir home = QFileInfo(QString::fromStdString(doc.document->path())).dir();
    const std::function<void(QStandardItem *, QString, QStringList, bool)> walk = [&](QStandardItem *item, QString top, QStringList scope, bool hidden) {
        const QString kind = item->data(KindRole).toString();
        const QString uid = item->data(UidRole).toString();
        const QString link = item->data(LinkRole).toString();
        if (top.isEmpty()) {
            if (kind == QLatin1String("occurrence") && state.bodies_of_top.contains(uid)) {
                top = uid;
                scope = state.bodies_of_top.value(uid);
                hidden = state.hidden_tops.contains(uid);
            }
        } else if ((kind == QLatin1String("occurrence") || kind == QLatin1String("component"))
                   && item->data(ComponentRole).toString().isEmpty() && !link.isEmpty()) {
            QStringList inside;
            for (const QString &body : bodies_of_file(*doc.document, QFileInfo(home.filePath(link)).absoluteFilePath())) {
                if (scope.contains(body)) {
                    inside << body;
                }
            }
            if (!inside.isEmpty()) {
                scope = inside;
            }
        }
        if (!top.isEmpty()) {
            hidden = hidden || (!scope.isEmpty()
                                && std::all_of(scope.cbegin(), scope.cend(), [&state](const QString &body) { return state.hidden_bodies.contains(body); }));
            item->setData(top, AssemblyTopRole);
            item->setData(scope, AssemblyBodiesRole);
            if (hidden) {
                item->setForeground(QColor(158, 164, 175));
                item->setData(true, NgTreeOverlay::DimRole);
            }
        }
        QList<QStandardItem *> body_rows;
        for (int r = 0; r < item->rowCount(); ++r) {
            const QString child = item->child(r)->data(KindRole).toString();
            if (child == QLatin1String("body") || child == QLatin1String("part_body")) {
                body_rows << item->child(r);
            }
        }
        for (int r = 0; r < item->rowCount(); ++r) {
            QStringList below = scope;
            const int k = int(body_rows.indexOf(item->child(r)));
            if (k >= 0 && !top.isEmpty()) {
                const QString own = item->child(r)->data(UidRole).toString();
                if (scope.contains(own)) {
                    below = {own};
                } else if (body_rows.size() == scope.size()) {
                    below = {scope.at(k)};   // a linked part's rows carry no ids: its bodies stand in the file's order
                }
            }
            walk(item->child(r), top, below, hidden);
        }
    };
    for (int r = 0; r < doc.tree_model->rowCount(); ++r) {
        walk(doc.tree_model->item(r), QString(), {}, false);
    }
}

bool NgShell::set_assembly_rows_visible(Doc &doc, const QModelIndex &at, bool visible) {
    if (!doc.document->is_product() || doc.tree == nullptr || !at.isValid() || at.data(AssemblyTopRole).toString().isEmpty()) {
        return false;
    }
    QModelIndexList rows = doc.tree->selected_indexes();
    if (!rows.contains(at)) {
        rows = {at};
    }
    const NgAssemblyVisibility state = assembly_visibility(*doc.document);
    QStringList bodies, occurrences;
    for (const QModelIndex &row : rows) {
        const QString top = row.data(AssemblyTopRole).toString();
        if (top.isEmpty()) {
            continue;
        }
        const bool placement = row.data(KindRole).toString() == QLatin1String("occurrence") && row.data(UidRole).toString() == top;
        if (visible) {
            if (state.hidden_tops.contains(top)) {
                occurrences << top;
            }
            for (const QString &body : row.data(AssemblyBodiesRole).toStringList()) {
                if (state.hidden_bodies.contains(body)) {
                    bodies << body;
                }
            }
        } else if (placement) {
            occurrences << top;
        } else {
            for (const QString &body : row.data(AssemblyBodiesRole).toStringList()) {
                if (!state.hidden_bodies.contains(body)) {
                    bodies << body;
                }
            }
        }
    }
    bodies.removeDuplicates();
    occurrences.removeDuplicates();
    const auto run = [&doc](const QJsonObject &command) {
        doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
    };
    const auto depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
    };
    try {
        const int before = depth();
        for (const QString &body : bodies) {
            run({{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body}, {QStringLiteral("visible"), visible}});
        }
        for (const QString &occurrence : occurrences) {
            run({{QStringLiteral("cmd"), QStringLiteral("set_occurrence_visible")}, {QStringLiteral("occurrence"), occurrence}, {QStringLiteral("visible"), visible}});
        }
        if (depth() > before + 1) {
            run({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                 {QStringLiteral("label"), visible ? QStringLiteral("Show") : QStringLiteral("Hide")}});
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    refresh_document(doc, false);
    activate_workbench(&doc);
    rebuild_tree(doc);
    return true;
}

// Show what is picked in the hidden space (Swap visible space brings it back to the visible one).
void NgShell::show_selected(Doc &doc) {
    if (doc.document->is_product() && hide_picked_parts(doc)) {
        return;   // a part comes back whichever way it was hidden
    }
    if (set_selection_visible(doc, QModelIndex(), true)) {
        return;
    }
    QStringList uids;
    for (const QString &selected : doc.viewer->selected_bodies()) {
        if (!selected.startsWith(QLatin1String("construct:")) && !selected.startsWith(QLatin1String("datum:")) && !selected.startsWith(QLatin1String("ctxbody:"))) {
            uids << selected;
        }
    }
    if (uids.isEmpty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Show: pick a hidden element first"));
        return;
    }
    try {
        for (const QString &uid : uids) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), uid},
                                                           {QStringLiteral("visible"), true}}).toStdString());
        }
    } catch (const KernelError &error) {
        hint_->setText(QString::fromStdString(error.what()));
    }
    refresh_document(doc, false);
    rebuild_tree(doc);
}
// View > Hide/Show > Hide: the bodies picked (in the view or in the tree) go to the No Show space.
void NgShell::hide_selected(Doc &doc) {
    if (set_selection_visible(doc, QModelIndex(), false)) {
        return;
    }
    QStringList uids;
    for (const QString &selected : doc.viewer->selected_bodies()) {
        if (!selected.startsWith(QLatin1String("construct:")) && !selected.startsWith(QLatin1String("datum:")) && !selected.startsWith(QLatin1String("ctxbody:"))) {
            uids << selected;
        }
    }
    for (const NgViewer::PickedName &name : doc.viewer->picked_names()) {
        if (!uids.contains(name.body)) {
            uids << name.body;
        }
    }
    // An element or a Geometrical Set picked in the tree.
    if (uids.isEmpty() && !doc.document->is_product()) {
        QStringList elements;
        if (doc.sel_kind == QLatin1String("feature") && feature_number(doc.sel_uid) > 0) {
            elements << doc.sel_uid;
        } else if (doc.sel_kind == QLatin1String("geoset")) {
            for (const QJsonValue &set : geo_sets(doc).value(QStringLiteral("sets")).toArray()) {
                if (QStringLiteral("geoset:") + set.toObject().value(QStringLiteral("id")).toString() == doc.sel_uid) {
                    for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
                        elements << member.toString();
                    }
                }
            }
        }
        if (!elements.isEmpty()) {
            set_elements_visible(doc, elements, false);
            return;
        }
    }
    if (uids.isEmpty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Hide: pick a body, an element or a Geometry Folder first"));
        return;
    }
    try {
        for (const QString &uid : uids) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), uid},
                                                           {QStringLiteral("visible"), false}}).toStdString());
        }
        refresh_document(doc, false);
        rebuild_tree(doc);
        hint_->setText(QCoreApplication::translate("cadcat", "%1 body(ies) hidden").arg(uids.size()));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// View > Hide/Show > Show All: every hidden body and every hidden placement comes back.
void NgShell::show_all(Doc &doc) {
    int shown = 0;
    try {
        const QJsonDocument bodies = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})")));
        for (const QJsonValue &row : (bodies.isArray() ? bodies.array() : bodies.object().value(QStringLiteral("bodies")).toArray())) {
            if (!row.toObject().value(QStringLiteral("visible")).toBool(true)) {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")},
                                                               {QStringLiteral("uid"), row.toObject().value(QStringLiteral("uid")).toString()},
                                                               {QStringLiteral("visible"), true}}).toStdString());
                ++shown;
            }
        }
        if (doc.document->is_product()) {
            const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"components"})"))).object();
            const std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &occurrences) {
                for (const QJsonValue &value : occurrences) {
                    const QJsonObject occurrence = value.toObject();
                    if (!occurrence.value(QStringLiteral("visible")).toBool(true)) {
                        doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_occurrence_visible")},
                                                                       {QStringLiteral("occurrence"), occurrence.value(QStringLiteral("uid")).toString()},
                                                                       {QStringLiteral("visible"), true}}).toStdString());
                        ++shown;
                    }
                    walk(occurrence.value(QStringLiteral("children")).toArray());
                }
            };
            walk(components.value(QStringLiteral("occurrences")).toArray());
        }
        if (shown > 0) {
            refresh_document(doc, false);
            rebuild_tree(doc);
        }
        hint_->setText(shown > 0 ? QCoreApplication::translate("cadcat", "%1 hidden element(s) shown").arg(shown) : QCoreApplication::translate("cadcat", "Nothing is hidden"));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// Update: a kept Measure Between whose two elements the kernel knows is asked again; the others stay as they were measured.
void NgShell::update_measure(Doc &doc, const QString &id) {
    for (int i = 0; i < doc.measures.size(); ++i) {
        QJsonObject record = doc.measures.at(i).toObject();
        if (record.value(QStringLiteral("id")).toString() != id) {
            continue;
        }
        const QJsonObject a = record.value(QStringLiteral("a")).toObject(), b = record.value(QStringLiteral("b")).toObject();
        if (record.value(QStringLiteral("type")).toString() != QLatin1String("between") || !a.value(QStringLiteral("assoc")).toBool()
            || !b.value(QStringLiteral("assoc")).toBool()) {
            hint_->setText(QCoreApplication::translate("cadcat", "This measure was made on elements the design does not name: it stays as it was measured"));
            return;
        }
        const auto selection = [](const QJsonObject &item) {
            NgMeasureItem element;
            element.kind = item.value(QStringLiteral("kind")).toString();
            element.body = item.value(QStringLiteral("body")).toString();
            element.name = item.value(QStringLiteral("name")).toString();
            element.occurrence = item.value(QStringLiteral("occurrence")).toString();
            return element.selection();
        };
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                           QJsonDocument(QJsonObject{{QStringLiteral("query"), QStringLiteral("measure")}, {QStringLiteral("a"), selection(a)},
                                                                     {QStringLiteral("b"), selection(b)}}).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QJsonObject between = answer.value(QStringLiteral("between")).toObject();
            const double distance = between.value(QStringLiteral("distance")).toDouble();
            const QJsonArray on_a = between.value(QStringLiteral("on_a")).toArray(), on_b = between.value(QStringLiteral("on_b")).toArray();
            record.insert(QStringLiteral("result"), QJsonObject{{QStringLiteral("distance"), distance}, {QStringLiteral("angle"), between.value(QStringLiteral("angle"))},
                                                                {QStringLiteral("on_a"), on_a}, {QStringLiteral("on_b"), on_b}});
            record.insert(QStringLiteral("lines"), QJsonArray{QCoreApplication::translate("cadcat", "Selection 1: %1").arg(a.value(QStringLiteral("label")).toString()),
                                                              QCoreApplication::translate("cadcat", "Selection 2: %1").arg(b.value(QStringLiteral("label")).toString()),
                                                              QCoreApplication::translate("cadcat", "Minimum distance: %1 mm").arg(distance, 0, 'f', 3)});
            record.insert(QStringLiteral("marks"), QJsonArray{QJsonObject{{QStringLiteral("a"), on_a}, {QStringLiteral("b"), on_b},
                                                                          {QStringLiteral("text"), QCoreApplication::translate("cadcat", "%1 mm").arg(distance, 0, 'f', 3)}}});
            doc.measures[i] = record;
            save_part_state(doc);
            refresh_measure_marks(doc);
            hint_->setText(QCoreApplication::translate("cadcat", "%1 updated: %2 mm").arg(record.value(QStringLiteral("label")).toString()).arg(distance, 0, 'f', 3));
        } catch (const KernelError &error) {
            hint_->setText(QCoreApplication::translate("cadcat", "The measure is no longer valid: %1").arg(QString::fromStdString(error.what())));
        }
        return;
    }
}

QStringList NgShell::bodies_of_file(NgDocument &assembly, const QString &file, int depth) {
    QStringList out;
    if (depth > 6 || assembly.path().empty()) {
        return out;
    }
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    const QDir home = QFileInfo(QString::fromStdString(assembly.path())).dir();
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        const QJsonObject component = value.toObject();
        const QString link = component.value(QStringLiteral("link")).toString();
        if (link.isEmpty()) {
            continue;
        }
        const QString linked = QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath();
        QStringList own;
        for (const QJsonValue &body : component.value(QStringLiteral("bodies")).toArray()) {
            own << body.toString();
        }
        if (linked == file) {
            out << own;
        } else if (NgDocument *sub = read_part(linked); sub != nullptr && sub->is_product()) {
            // The assembly keeps the sub-assembly's bodies merged, in the order the sub-assembly lists them.
            QStringList sub_all;
            const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(sub->query(R"({"query":"bodies"})")));
            for (const QJsonValue &row : (answer.isArray() ? answer.array() : answer.object().value(QStringLiteral("bodies")).toArray())) {
                sub_all << row.toObject().value(QStringLiteral("uid")).toString();
            }
            const QStringList inside = bodies_of_file(*sub, file, depth + 1);
            for (int k = 0; k < sub_all.size() && k < own.size(); ++k) {
                if (inside.contains(sub_all.at(k))) {
                    out << own.at(k);
                }
            }
        }
    }
    return out;
}

void NgShell::open_measure_inertia() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Measure Inertia: open a part or an assembly first"));
        return;
    }
    const bool first = inertia_dialog_ == nullptr;
    if (first) {
        inertia_dialog_ = new NgInertiaDialog(this);
        NgTreeOverlay::keep_above(inertia_dialog_);
        inertia_dialog_->changed = [this] {
            if (Doc *shown = active_doc()) {
                refresh_document(*shown, false);
            }
        };
        inertia_dialog_->keep_record = [this](const QJsonObject &record) { keep_measure(record); };
        inertia_dialog_->create_point = [this](double x, double y, double z) {
            create_points_at({{x, y, z}}, QStringLiteral("the center of gravity"));
        };
    }
    inertia_dialog_->bind(doc->document.get(), doc->viewer);
    if (!inertia_dialog_->isVisible()) {
        inertia_dialog_->show();
        if (first) {
            inertia_dialog_->move(mapToGlobal(QPoint(24, height() - inertia_dialog_->height() - 90)));
        }
    }
    inertia_dialog_->raise();
    inertia_feed();
}

void NgShell::inertia_feed() {
    if (inertia_dialog_ == nullptr || !inertia_dialog_->isVisible()) {
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        return;
    }
    QStringList uids;
    for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
        if (!uids.contains(name.body)) {
            uids << name.body;
        }
    }
    if (uids.isEmpty()) {
        for (const QString &selected : doc->viewer->selected_bodies()) {
            if (!selected.startsWith(QLatin1String("construct:")) && !selected.startsWith(QLatin1String("datum:")) && !selected.startsWith(QLatin1String("ctxbody:"))) {
                uids << selected;
            }
        }
    }
    QStringList names;
    try {
        const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies"})")));
        const QJsonArray rows = answer.isArray() ? answer.array() : answer.object().value(QStringLiteral("bodies")).toArray();
        for (const QJsonValue &value : rows) {
            if (uids.contains(value.toObject().value(QStringLiteral("uid")).toString())) {
                names << value.toObject().value(QStringLiteral("name")).toString();
            }
        }
    } catch (const KernelError &) {
    }
    inertia_dialog_->select(uids, names.isEmpty() ? QString() : names.join(QStringLiteral(", ")), doc->document.get());
}

QStringList NgShell::tree_features(const Doc &doc) const {
    QStringList features;
    if (doc.tree != nullptr) {
        for (const QString &uid : doc.tree->selected_values(UidRole)) {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':')) && !uid.contains(QLatin1Char('.'))) {
                features << uid;
            }
        }
    }
    return features;
}

void NgShell::replay_preselection(Doc &doc, const NgViewer::Preselection &held) {
    const QScopedValueRollback<bool> handing(handing_over_, true);
    const auto give = [&doc](const QString &uid) {
        const bool plane = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("xz");
        const auto listener = plane && doc.plane_listener ? doc.plane_listener : doc.construction_listener;
        if (listener) {
            listener(uid);
        }
    };
    const QStringList rows = tree_features(doc);
    if (rows.size() > 1 && tree_multi_) {
        for (const QString &uid : rows) {   // several rows selected in the tree: all of them, once
            give(uid);
        }
        for (const NgViewer::PickedName &pick : held.picks) {
            if (!rows.contains(pick.body.section(QLatin1Char('.'), 0, 0))) {
                doc.viewer->replay(pick);
            }
        }
        doc.sel_kind.clear();
        doc.sel_uid.clear();
        return;
    }
    for (const QString &uid : held.constructions) {
        give(uid);
    }
    for (const NgViewer::PickedName &pick : held.picks) {
        doc.viewer->replay(pick);
    }
    // Nothing selected in the view: an element picked in the tree.
    if (held.constructions.isEmpty() && held.picks.empty() && doc.sel_kind == QLatin1String("feature") && !doc.sel_uid.isEmpty()) {
        try {
            const QString type = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                     QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(doc.sel_uid).toStdString())))
                                     .object().value(QStringLiteral("type")).toString();
            if (type == QLatin1String("sketch") && doc.sketch_listener) {
                doc.sketch_listener(doc.sel_uid);
            } else {
                give(doc.sel_uid);
            }
        } catch (const KernelError &) {
        }
    }
    doc.sel_kind.clear();   // taken by this command: the next one does not get it again
    doc.sel_uid.clear();
}

QString NgShell::preselected_construction(Doc &doc) {
    const QString selected = doc.viewer != nullptr ? doc.viewer->selected_body() : QString();
    if (selected.startsWith(QLatin1String("datum:"))) {
        return selected.mid(6);
    }
    if (selected.startsWith(QLatin1String("construct:")) && !selected.startsWith(QLatin1String("construct:ctx:"))) {
        return selected.mid(10);
    }
    return QString();
}

void NgShell::open_measure() {
    close_section(true);   // the cut stays, so that it can be measured
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Measure: open a part or an assembly first"));
        return;
    }
    close_appearance();   // one command panel on the right at a time
    close_move();
    close_extrude();
    close_insert();
    close_constraint();
    if (measure_dock_ == nullptr) {
        // The narrow panel on the right a command opens (docs/PROHLIZEC.md), Modeleta's own Measure tool.
        measure_panel_ = new modeleta::MeasurePanel(this);
        measure_panel_->set_filter_shown(false);   // the view picks faces, edges and vertices as it does for every command
        measure_dock_ = new QDockWidget(this);
        measure_dock_->setObjectName(QStringLiteral("measure_panel"));
        measure_dock_->setTitleBarWidget(new QWidget(measure_dock_));
        measure_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        measure_dock_->setWidget(measure_panel_);
        addDockWidget(Qt::RightDockWidgetArea, measure_dock_);
        connect(measure_panel_, &modeleta::MeasurePanel::closed, this, [this] { close_measure(); });
        connect(measure_panel_, &modeleta::MeasurePanel::projection_changed, this, [this] { measure_feed(); });
        connect(measure_panel_, &modeleta::MeasurePanel::options_changed, this, [this] { measure_feed(); });
        connect(measure_panel_, &modeleta::MeasurePanel::analysis_changed, this, [this] {
            if (measure_panel_->analysis() == modeleta::MeasurePanel::Analysis::Inertia) {
                measure_box_on_ = false;
            }
            measure_feed();
        });
        connect(measure_panel_, &modeleta::MeasurePanel::assign_requested, this, [this] { measure_assign_material(); });
        connect(measure_panel_, &modeleta::MeasurePanel::look_changed, this, [this] { measure_show_marks(); });
        connect(measure_panel_, &modeleta::MeasurePanel::export_requested, this, [this] { export_envelope(); });
        connect(measure_panel_, &modeleta::MeasurePanel::box_requested, this, [this] {
            if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
                // The box from now on, around what the tree has chosen; bodies picked in the picture first choose it, then
                // the picks go so that the tree chooses.
                if (measure_panel_->around() == modeleta::MeasurePanel::Around::None) {
                    // no envelope: its lines, its body and its rows go
                    measure_box_on_ = false;
                    measure_box_.clear();
                    measured_.clear();
                    measure_panel_->show_results({}, measured_);
                    measure_show_marks();
                    return;
                }
                measure_box_on_ = true;
                measure_box_update();
                if (!doc->viewer->picked_shapes().empty()) {
                    doc->viewer->drop_picks();
                }
            }
        });
        connect(measure_panel_, &modeleta::MeasurePanel::row_chosen, this, [this](int row) {
            measure_row_ = row;
            measure_show_marks();
        });
        connect(measure_panel_, &modeleta::MeasurePanel::pin_requested, this, [this] {
            if (measure_row_ < 0 || measure_row_ >= int(measured_.size()) || !measured_[measure_row_].from || !measured_[measure_row_].to) {
                return;
            }
            const modeleta::MeasureRow &row = measured_[measure_row_];
            NgViewer::MeasureMark mark;
            for (int k = 0; k < 3; ++k) {
                mark.a[k] = row.from->Coord(k + 1);
                mark.b[k] = row.to->Coord(k + 1);
            }
            mark.text = row.name + QStringLiteral("  ") + row.value;
            for (const gp_Pnt &p : row.along) {
                mark.along.push_back({p.X(), p.Y(), p.Z()});
            }
            measure_pins_.push_back(mark);
            QStringList texts;
            for (const NgViewer::MeasureMark &pin : measure_pins_) {
                texts << pin.text;
            }
            measure_panel_->show_pinned(texts);
            measure_show_marks();
        });
        connect(measure_panel_, &modeleta::MeasurePanel::unpin_requested, this, [this](int index) {
            if (index >= 0 && index < int(measure_pins_.size())) {
                measure_pins_.erase(measure_pins_.begin() + index);
                QStringList texts;
                for (const NgViewer::MeasureMark &pin : measure_pins_) {
                    texts << pin.text;
                }
                measure_panel_->show_pinned(texts);
                measure_show_marks();
            }
        });
    }
    hold_pictures();
    measure_dock_->show();
    if (measure_escape_ == nullptr) {
        measure_escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        // In a sketch both shortcuts want the key: Qt calls it ambiguous, and measuring is the one to end first.
        connect(measure_escape_, &QShortcut::activated, this, [this] { escape_measure(); });
        connect(measure_escape_, &QShortcut::activatedAmbiguously, this, [this] { escape_measure(); });
    }
    measure_escape_->setEnabled(true);
    measure_refresh_frames();
    doc->viewer->set_measure_picking(true);   // a click picks an element of any kind, up to two stay lit
    log_line(QStringLiteral("measure: on"));
    measure_feed();   // what is picked already counts
}

void NgShell::measure_refresh_frames() {
    // The axis systems the part holds (Insert > Axis System), by their names in the tree, where the kernel places them.
    measure_frames_.clear();
    Doc *doc = active_doc();
    if (doc != nullptr && doc->viewer != nullptr) {
        QHash<QString, QString> names;
        try {
            const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object();
            for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
                names.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("name")).toString());
            }
        } catch (const KernelError &) {
        }
        for (const NgViewer::ConstructionItem &item : doc->viewer->construction_items()) {
            if (item.kind != QLatin1String("frame")) {
                continue;
            }
            const gp_Dir x(item.b[0], item.b[1], item.b[2]);
            const gp_Dir y(item.c[0], item.c[1], item.c[2]);
            const gp_Ax3 frame(gp_Pnt(item.a[0], item.a[1], item.a[2]), x.Crossed(y), x);
            QString label = names.value(item.uid, item.uid);
            if (item.uid.startsWith(QLatin1String("ctx:"))) {
                // A part's axis system in the assembly: "Part: name", read from the part.
                const QString file = item.uid.mid(4, item.uid.lastIndexOf(QLatin1Char('|')) - 4);
                const QString uid = item.uid.mid(item.uid.lastIndexOf(QLatin1Char('|')) + 1);
                label = uid;
                if (NgDocument *part = read_part(file)) {
                    try {
                        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(part->query(R"({"query":"timeline"})")))
                                                           .object().value(QStringLiteral("features")).toArray()) {
                            if (value.toObject().value(QStringLiteral("uid")).toString() == uid) {
                                label = value.toObject().value(QStringLiteral("name")).toString();
                            }
                        }
                    } catch (const KernelError &) {
                    }
                }
                label = QFileInfo(file).completeBaseName() + QStringLiteral(": ") + label;
            }
            int copies = 1;
            for (const auto &[taken, at] : measure_frames_) {
                copies += taken == label || taken.startsWith(label + QStringLiteral(" (")) ? 1 : 0;
            }
            if (copies > 1) {
                label += QStringLiteral(" (%1)").arg(copies);
            }
            measure_frames_.emplace_back(label, frame);
        }
    }
    QStringList list;
    for (const auto &[name, frame] : measure_frames_) {
        list << name;
    }
    measure_panel_->set_frames(list);
}

void NgShell::measure_analyse() {
    // The analysis the panel asks for, drawn over the model; its figures join the results.
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || measure_panel_ == nullptr) {
        return;
    }
    using Analysis = modeleta::MeasurePanel::Analysis;
    switch (measure_panel_->analysis()) {
    case Analysis::Draft: {
        const std::optional<gp_Ax3> frame = measure_frame();
        const gp_Dir pull = frame ? frame->Direction() : gp::DZ();
        const modeleta::DraftResult draft = modeleta::draft_analysis(doc->viewer->box_shapes(), pull, measure_panel_->draft_angle());
        const auto area = [](double value) { return QStringLiteral("%1 mm²").arg(QLocale().toString(value, 'f', 1)); };
        measured_.push_back({QCoreApplication::translate("cadcat", "Draft along the pull (green)"), area(draft.area_along), std::nullopt, std::nullopt});
        measured_.push_back({QCoreApplication::translate("cadcat", "Not enough draft (yellow)"), area(draft.area_short), std::nullopt, std::nullopt});
        measured_.push_back({QCoreApplication::translate("cadcat", "Draft against the pull (red)"), area(draft.area_against), std::nullopt, std::nullopt});
        doc->viewer->set_analysis(draft.objects, true);
        break;
    }
    case Analysis::Curvature: {
        const modeleta::CurvatureResult comb = modeleta::curvature_comb(doc->viewer->picked_shapes());
        measured_.insert(measured_.end(), comb.rows.begin(), comb.rows.end());
        doc->viewer->set_analysis(comb.objects);
        break;
    }
    case Analysis::Zebra:
    case Analysis::CurvatureMap:
    case Analysis::Isocurves:
    case Analysis::MinRadius: {
        // Taken from MitCad 0.82 (ui/mitcad): the bodies picked, all shown when none is.
        const std::vector<TopoDS_Shape> bodies = doc->viewer->box_shapes();
        const std::optional<gp_Ax3> frame = measure_frame();
        const double value = measure_panel_->analysis_value();
        modeleta::AnalysisResult found;
        switch (measure_panel_->analysis()) {
        case Analysis::Zebra: found = modeleta::zebra_analysis(bodies, frame ? frame->Direction() : gp::DZ(), int(value)); break;
        case Analysis::CurvatureMap: found = modeleta::curvature_map(bodies, measure_panel_->curvature_kind(), value); break;
        case Analysis::Isocurves: found = modeleta::isocurve_analysis(bodies, int(value)); break;
        default: found = modeleta::min_radius_analysis(bodies, value); break;
        }
        measured_.insert(measured_.end(), found.rows.begin(), found.rows.end());
        const Analysis shown = measure_panel_->analysis();
        doc->viewer->set_analysis(found.objects, shown == Analysis::Zebra || shown == Analysis::CurvatureMap);
        break;
    }
    default:
        doc->viewer->set_analysis({});
        break;
    }
}

std::optional<gp_Ax3> NgShell::measure_frame() const {
    const int index = measure_panel_ != nullptr ? measure_panel_->frame() : -1;
    if (index >= 0 && index < int(measure_frames_.size())) {
        return measure_frames_[index].second;
    }
    return std::nullopt;
}

void NgShell::open_appearance() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Appearance: open a part or an assembly first"));
        return;
    }
    close_measure();
    close_move();
    close_extrude();
    close_insert();
    close_constraint();
    if (appearance_dock_ == nullptr) {
        appearance_panel_ = new NgAppearancePanel(this);
        appearance_dock_ = new QDockWidget(this);
        appearance_dock_->setObjectName(QStringLiteral("appearance_panel"));
        appearance_dock_->setTitleBarWidget(new QWidget(appearance_dock_));
        appearance_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        appearance_dock_->setWidget(appearance_panel_);
        addDockWidget(Qt::RightDockWidgetArea, appearance_dock_);
        appearance_timer_ = new QTimer(this);
        appearance_timer_->setSingleShot(true);
        appearance_timer_->setInterval(600);
        connect(appearance_timer_, &QTimer::timeout, this, [this] { appearance_save(); });
        // The keys the selection stands for, in the panel's scope, given one attribute.
        const auto give = [this](NgGraphicField field, const QVariant &value) {
            Doc *doc = active_doc();
            if (doc == nullptr || doc->viewer == nullptr) {
                return;
            }
            QStringList faces;
            for (const NgViewer::PickedName &pick : doc->viewer->picked_names()) {
                if (pick.kind == QLatin1String("face")) {
                    faces << face_key(pick.body, pick.name);
                }
            }
            const QStringList keys = appearance_keys(*doc, appearance_bodies(*doc), faces);
            appearance_set(*doc, keys, field, value);
        };
        connect(appearance_panel_, &NgAppearancePanel::opacity_chosen, this, [this, give](int percent) {
            // Solid again is a body's own look; a face keeps the number (it may differ from its body).
            const bool face = appearance_panel_->scope() == NgAppearancePanel::Scope::Face;
            give(NgGraphicField::Opacity, percent >= 100 && !face ? QVariant() : QVariant(percent));
        });
        connect(appearance_panel_, &NgAppearancePanel::color_chosen, this, [give](const QColor &color) {
            give(NgGraphicField::Color, color.isValid() ? QVariant::fromValue(color) : QVariant());
        });
        connect(appearance_panel_, &NgAppearancePanel::scope_changed, this, [this] { appearance_feed(); });
        connect(appearance_panel_, &NgAppearancePanel::see_through_toggled, this, [this](bool on) {
            Doc *doc = active_doc();
            if (doc == nullptr || doc->viewer == nullptr) {
                return;
            }
            const QSet<QString> kept = on ? appearance_bodies(*doc) : QSet<QString>();
            if (on && kept.isEmpty()) {
                appearance_panel_->set_see_through(false);
                hint_->setText(QCoreApplication::translate("cadcat", "Pick what is to stay solid first"));
                return;
            }
            doc->viewer->set_see_through(kept);
        });
        connect(appearance_panel_, &NgAppearancePanel::change_picked, this, [this](const QString &key) {
            if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
                if (key.startsWith(QLatin1String("b:")) || key.startsWith(QLatin1String("f:"))) {
                    doc->viewer->light_many({key.mid(2).section(QLatin1Char('|'), 0, 0)}, {});
                } else if (key.startsWith(QLatin1String("p:"))) {
                    doc->viewer->hold_feature_faces(key.section(QLatin1Char('|'), 1));
                }
                appearance_feed();
            }
        });
        const auto take_back = [this](const QStringList &keys) {
            if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
                appearance_apply(*doc, [keys](NgGraphics &graphics) {
                    for (const QString &key : keys) {
                        clear_graphic(graphics, key);
                    }
                });
            }
        };
        connect(appearance_panel_, &NgAppearancePanel::change_dropped, this, [take_back](const QString &key) { take_back({key}); });
        connect(appearance_panel_, &NgAppearancePanel::all_dropped, this, [this, take_back] {
            Doc *doc = active_doc();
            if (doc == nullptr) {
                return;
            }
            take_back(doc->graphics.keys());
        });
        connect(appearance_panel_, &NgAppearancePanel::closed, this, [this] { close_appearance(); });
    }
    for (Doc *each : docs_) {
        if (each->viewer != nullptr) {
            each->viewer->set_appearance_wheel(true);
            if (!each->viewer->property("appearance_wired").toBool()) {
                each->viewer->setProperty("appearance_wired", true);
                connect(each->viewer, &NgViewer::face_wheel, this, [this, viewer = each->viewer](const QString &body, const QString &face, int steps) {
                    if (Doc *doc = active_doc(); doc != nullptr && doc->viewer == viewer) {
                        appearance_wheel(*doc, body, face, steps);
                    }
                });
            }
        }
    }
    hold_pictures();
    appearance_dock_->show();
    appearance_feed();
}

void NgShell::close_appearance() {
    if (appearance_dock_ == nullptr) {
        return;
    }
    appearance_save();
    hold_pictures();
    appearance_dock_->hide();
    appearance_panel_->set_see_through(false);
    for (Doc *doc : docs_) {
        if (doc->viewer != nullptr) {
            doc->viewer->set_appearance_wheel(false);
            doc->viewer->set_see_through({});
        }
    }
}

QSet<QString> NgShell::appearance_bodies(Doc &doc) {
    QSet<QString> bodies;
    for (const NgViewer::PickedName &pick : doc.viewer->picked_names()) {
        bodies.insert(pick.body);
    }
    if (!bodies.isEmpty()) {
        return bodies;
    }
    for (const GraphicTarget &target : graphic_targets(doc)) {
        if (target.kind == QLatin1String("body")) {
            bodies.insert(target.key.mid(2));
        }
    }
    for (const QString &selected : doc.viewer->selected_bodies()) {
        if (!selected.startsWith(QLatin1String("construct:")) && !selected.startsWith(QLatin1String("datum:"))) {
            bodies.insert(selected);
        }
    }
    return bodies;
}

QStringList NgShell::appearance_keys(Doc &doc, const QSet<QString> &bodies, const QStringList &faces) {
    const NgAppearancePanel::Scope scope = appearance_panel_->scope();
    if (scope == NgAppearancePanel::Scope::Face && !faces.isEmpty()) {
        return faces;
    }
    QSet<QString> wanted = bodies;
    if (scope == NgAppearancePanel::Scope::Part && !bodies.isEmpty() && !doc.document->is_product()) {
        return {part_key()};
    }
    if (scope == NgAppearancePanel::Scope::Part && !bodies.isEmpty()) {
        // Every body of the same component: wherever the part stands, its bodies are these.
        try {
            const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})")));
            const QJsonArray rows = answer.isArray() ? answer.array() : answer.object().value(QStringLiteral("bodies")).toArray();
            QSet<QString> parts;
            for (const QJsonValue &row : rows) {
                if (bodies.contains(row.toObject().value(QStringLiteral("uid")).toString())) {
                    parts.insert(row.toObject().value(QStringLiteral("component")).toString(QStringLiteral("C0")));
                }
            }
            for (const QJsonValue &row : rows) {
                if (parts.contains(row.toObject().value(QStringLiteral("component")).toString(QStringLiteral("C0")))) {
                    wanted.insert(row.toObject().value(QStringLiteral("uid")).toString());
                }
            }
        } catch (const KernelError &) {
        }
    }
    QStringList keys;
    for (const QString &body : wanted) {
        keys << body_key(body);
    }
    return keys;
}

void NgShell::appearance_set(Doc &doc, const QStringList &keys, NgGraphicField field, const QVariant &value) {
    if (keys.isEmpty() || doc.viewer == nullptr) {
        return;
    }
    QStringList changed = keys;
    QSet<QString> bodies;
    for (const QString &key : keys) {
        bodies.insert(key.mid(2).section(QLatin1Char('|'), 0, 0));
        set_graphic_field(doc.graphics, key, field, value);
        if (key == part_key()) {
            for (const NgViewer::PickedName &pick : doc.viewer->picked_names()) {
                bodies.insert(pick.body);
            }
            for (const QString &body : appearance_bodies(doc)) {
                bodies.insert(body);
            }
        }
    }
    NgGraphics shown = doc.viewer->graphics();
    for (const QString &key : changed) {
        if (doc.graphics.contains(key)) {
            shown.insert(key, doc.graphics.value(key));
        } else {
            shown.remove(key);
        }
    }
    doc.viewer->set_graphics(shown);
    doc.viewer->relook(bodies);
    if (appearance_dirty_ != nullptr && appearance_dirty_ != doc.window) {
        appearance_save();
    }
    appearance_dirty_ = doc.window;
    appearance_timer_->start();
    appearance_feed();
}

void NgShell::appearance_save() {
    if (appearance_timer_ == nullptr) {
        return;
    }
    appearance_timer_->stop();
    for (Doc *doc : docs_) {
        if (doc->window == appearance_dirty_) {
            save_part_state(*doc);
            update_titles();
        }
    }
    appearance_dirty_ = nullptr;
}

void NgShell::appearance_wheel(Doc &doc, const QString &body, const QString &face, int steps) {
    if (appearance_panel_ == nullptr) {
        return;
    }
    const QStringList keys = appearance_keys(doc, {body}, {face_key(body, face)});
    if (keys.isEmpty()) {
        return;
    }
    const int now = doc.viewer->graphics().value(keys.first()).opacity;
    const int next = qBound(5, (now < 0 ? 100 : now) + steps * 10, 100);
    const bool one_face = appearance_panel_->scope() == NgAppearancePanel::Scope::Face;
    appearance_set(doc, keys, NgGraphicField::Opacity, next >= 100 && !one_face ? QVariant() : QVariant(next));
    hint_->setText(QCoreApplication::translate("cadcat", "Opacity %1 %").arg(next));
}

void NgShell::appearance_feed() {
    if (appearance_dock_ == nullptr || !appearance_dock_->isVisible()) {
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        appearance_panel_->show_selection(QString(), false, false, 100, QColor());
        appearance_panel_->show_changes({});
        return;
    }
    const auto name_of = [doc](const QString &body) {
        const int places = doc->viewer->body_places(body);
        return places > 1 ? QStringLiteral("%1 \u00d7%2").arg(doc->viewer->body_name(body)).arg(places) : doc->viewer->body_name(body);
    };
    QStringList faces;
    for (const NgViewer::PickedName &pick : doc->viewer->picked_names()) {
        if (pick.kind == QLatin1String("face")) {
            faces << face_key(pick.body, pick.name);
        }
    }
    if (faces.isEmpty() && appearance_panel_->scope() == NgAppearancePanel::Scope::Face) {
        appearance_panel_->set_scope(NgAppearancePanel::Scope::Body);
    }
    const QSet<QString> bodies = appearance_bodies(*doc);
    const QStringList keys = appearance_keys(*doc, bodies, faces);
    QString what;
    if (!bodies.isEmpty()) {
        what = bodies.size() == 1 ? name_of(*bodies.cbegin()) : QCoreApplication::translate("cadcat", "%1 bodies").arg(bodies.size());
        if (!faces.isEmpty()) {
            what = QCoreApplication::translate("cadcat", "Faces picked: %1").arg(faces.size()) + QStringLiteral(" \u00b7 ") + what;
        }
    }
    const NgGraphic first = keys.isEmpty() ? NgGraphic() : doc->viewer->graphics().value(keys.first());
    appearance_panel_->show_selection(what, !keys.isEmpty(), !faces.isEmpty(), first.opacity < 0 ? 100 : first.opacity, first.color);
    QVector<NgAppearancePanel::Change> changes;
    QStringList held = doc->graphics.keys();
    held.sort();
    for (const QString &key : held) {
        const NgGraphic look = doc->graphics.value(key);
        if (look.empty()) {
            continue;
        }
        const QString rest = key.mid(2);
        const QString uid = rest.section(QLatin1Char('|'), 0, 0);
        const auto feature_name = [doc](const QString &feature) {
            try {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object();
                for (const QJsonValue &value : answer.value(QStringLiteral("features")).toArray()) {
                    if (value.toObject().value(QStringLiteral("uid")).toString() == feature) {
                        return value.toObject().value(QStringLiteral("name")).toString(feature);
                    }
                }
            } catch (const KernelError &) {
            }
            return feature;
        };
        QString label;
        if (key.startsWith(QLatin1String("b:"))) {
            label = QCoreApplication::translate("cadcat", "Body") + QStringLiteral(" \u00b7 ") + name_of(uid);
        } else if (key.startsWith(QLatin1String("f:"))) {
            label = QCoreApplication::translate("cadcat", "Face") + QStringLiteral(" \u00b7 ") + name_of(uid);
        } else if (key.startsWith(QLatin1String("p:"))) {
            label = QCoreApplication::translate("cadcat", "Feature") + QStringLiteral(" \u00b7 ") + feature_name(rest.section(QLatin1Char('|'), 1));
        } else if (key.startsWith(QLatin1String("c:"))) {
            label = QCoreApplication::translate("cadcat", "Element") + QStringLiteral(" \u00b7 ") + feature_name(rest);
        } else if (key == part_key()) {
            label = QCoreApplication::translate("cadcat", "Part");
        } else if (key.startsWith(QLatin1String("o:"))) {
            label = QCoreApplication::translate("cadcat", "Part in this assembly") + QStringLiteral(" \u00b7 ") + rest;
        } else {
            continue;
        }
        changes.append({key, label, look.opacity < 0 ? QString() : QStringLiteral("%1 %").arg(look.opacity), look.color.isValid() ? look.color : look.edge_color});
    }
    appearance_panel_->show_changes(changes);
}

// Esc while measuring: first what is measured goes, the next Esc closes the panel.
void NgShell::escape_measure() {
    Doc *doc = active_doc();
    NgViewer *viewer = doc != nullptr ? doc->viewer : nullptr;
    const bool planes = !planes_.empty() || !plane_points_.empty();
    const bool picks = viewer != nullptr && !viewer->picked_shapes().empty();
    if (!planes && !picks && measure_box_.empty() && !measure_box_on_) {
        close_measure();
        return;
    }
    drop_planes();
    measure_box_.clear();
    measure_box_on_ = false;
    measured_.clear();
    if (measure_panel_ != nullptr) {
        measure_panel_->set_around(modeleta::MeasurePanel::Around::None);
        measure_panel_->show_results({}, measured_);
    }
    if (viewer != nullptr) {
        viewer->drop_picks();
        viewer->set_analysis({});
    }
    measure_show_marks();
}

void NgShell::close_measure() {
    if (measure_escape_ != nullptr) {
        measure_escape_->setEnabled(false);
    }
    if (measure_dock_ != nullptr) {
        hold_pictures();
        measure_dock_->hide();
    }
    measure_pins_.clear();
    measure_box_.clear();
    measure_box_on_ = false;
    drop_planes();
    if (measure_panel_ != nullptr) {
        measure_panel_->set_around(modeleta::MeasurePanel::Around::None);
        measure_panel_->show_pinned({});
    }
    for (Doc *doc : docs_) {
        if (doc->viewer != nullptr) {
            doc->viewer->set_measure_picking(false);
            doc->viewer->set_measure_marks({});
            doc->viewer->set_envelope_body({});   // the see-through envelope goes with the measuring
            doc->viewer->set_plane_body({});
            doc->viewer->set_analysis({});
        }
    }
    log_line(QStringLiteral("measure: off"));
}

std::vector<NgShell::Piece> NgShell::pieces_of(NgDocument &document, int depth) {
    const auto ask = [&document](const char *query) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(query)));
    };
    const QDir home = QFileInfo(QString::fromStdString(document.path())).dir();
    // The components: the bodies of each in their order, and the file a linked one reads.
    QHash<QString, QStringList> held;
    QHash<QString, QString> links;
    for (const QJsonValue &value : ask(R"({"query":"components"})").object().value(QStringLiteral("components")).toArray()) {
        const QJsonObject component = value.toObject();
        const QString uid = component.value(QStringLiteral("uid")).toString();
        for (const QJsonValue &body : component.value(QStringLiteral("bodies")).toArray()) {
            held[uid] << body.toString();
        }
        const QString link = component.value(QStringLiteral("link")).toString();
        if (!link.isEmpty()) {
            links.insert(uid, QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath());
        }
    }
    QHash<QString, std::vector<Piece>> inside;   // each linked file's own pieces, in the order the assembly keeps its bodies
    std::vector<Piece> pieces;
    for (const QJsonValue &value : ask(R"({"query":"instances"})").array()) {
        const QJsonObject instance = value.toObject();
        Piece piece;
        piece.uid = instance.value(QStringLiteral("body")).toString();
        QStringList path;
        for (const QJsonValue &step : instance.value(QStringLiteral("path")).toArray()) {
            path << step.toString();
        }
        piece.path = path.join(QLatin1Char('/'));
        piece.path_name = instance.value(QStringLiteral("occurrence")).toString();
        piece.chain = piece.path_name.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        piece.name = instance.value(QStringLiteral("name")).toString();
        piece.file = QString::fromStdString(document.path());
        const QString component = instance.value(QStringLiteral("component")).toString();
        if (const QString file = links.value(component); !file.isEmpty() && depth < 6) {
            if (!inside.contains(file)) {
                NgDocument *sub = read_part(file);
                inside.insert(file, sub != nullptr ? pieces_of(*sub, depth + 1) : std::vector<Piece>{});
            }
            const std::vector<Piece> &subs = inside[file];
            const int at = held.value(component).indexOf(piece.uid);
            if (at >= 0 && at < int(subs.size())) {
                const Piece &deeper = subs[std::size_t(at)];
                piece.chain += deeper.chain;
                piece.name = deeper.name;
                piece.file = deeper.file;
            }
        }
        pieces.push_back(piece);
    }
    return pieces;
}

std::vector<NgShell::Piece> NgShell::tree_pieces(Doc &doc, QStringList &names, bool *nothing) {
    if (nothing != nullptr) {
        *nothing = false;
    }
    names.clear();
    std::vector<Piece> chosen;
    if (doc.tree == nullptr) {
        return chosen;
    }
    // An occurrence row says "Part (Part.2)": the occurrence is "Part:2".
    const auto occurrence_of = [](const QString &label) {
        const int open = label.lastIndexOf(QLatin1Char('('));
        if (open < 0 || !label.endsWith(QLatin1Char(')'))) {
            return QString();
        }
        QString name = label.mid(open + 1, label.size() - open - 2);
        const int dot = name.lastIndexOf(QLatin1Char('.'));
        if (dot >= 0) {
            name[dot] = QLatin1Char(':');
        }
        return name;
    };
    const std::vector<Piece> all = pieces_of(*doc.document);
    QSet<int> taken;
    for (QModelIndex row : doc.tree->selected_indexes()) {
        // A feature, a plane ... stands for the body or the component it is under.
        while (row.isValid()) {
            const QString kind = row.data(KindRole).toString();
            if (kind == QLatin1String("root") || kind == QLatin1String("body") || kind == QLatin1String("part_body")
                || kind == QLatin1String("occurrence") || kind == QLatin1String("component")) {
                break;
            }
            row = row.parent();
        }
        if (!row.isValid()) {
            continue;
        }
        const QString kind = row.data(KindRole).toString();
        if (kind == QLatin1String("root")) {
            names.clear();
            return {};   // the top row: everything
        }
        const bool body = kind == QLatin1String("body") || kind == QLatin1String("part_body");
        const QString uid = body ? row.data(UidRole).toString() : QString();
        const QString key = body ? row.data(ContextKeyRole).toString() : QString();
        QStringList chain;
        for (QModelIndex up = row; up.isValid(); up = up.parent()) {
            if (up.data(KindRole).toString() == QLatin1String("occurrence")) {
                chain.prepend(occurrence_of(up.data(Qt::DisplayRole).toString()));
            }
        }
        bool any = false;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const Piece &piece = all[i];
            bool wanted = piece.chain.size() >= chain.size() && piece.chain.mid(0, chain.size()) == chain;
            if (body) {
                wanted = wanted && (!uid.isEmpty() ? piece.uid == uid : key.startsWith(QLatin1String("ctxbody:")) && piece.name == key.mid(8));
            }
            if (wanted && !taken.contains(int(i))) {
                taken.insert(int(i));
                chosen.push_back(piece);
                any = true;
            }
        }
        if (any) {
            names << row.data(Qt::DisplayRole).toString();
        }
    }
    if (nothing != nullptr && chosen.empty()) {
        // A row was chosen (not the top one, which returned above) and no piece stands under it.
        for (const QModelIndex &row : doc.tree->selected_indexes()) {
            const QString kind = row.data(KindRole).toString();
            *nothing = *nothing || kind == QLatin1String("body") || kind == QLatin1String("part_body") || kind == QLatin1String("occurrence")
                       || kind == QLatin1String("component");
        }
    }
    return chosen;
}

void NgShell::measure_box_update() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || measure_panel_ == nullptr) {
        return;
    }
    if (!planes_.empty() || !plane_points_.empty()) {
        drop_planes();
    }
    QStringList names;
    bool nothing = false;
    const std::vector<Piece> chosen = tree_pieces(*doc, names, &nothing);
    std::vector<TopoDS_Shape> shapes;
    if (nothing) {
        // nothing to box
    } else if (!chosen.empty()) {
        QSet<QString> keys;
        for (const Piece &piece : chosen) {
            keys.insert(piece.uid + QLatin1Char('|') + piece.path);
        }
        shapes = doc->viewer->box_shapes(keys);
    } else {
        shapes = doc->viewer->box_shapes();   // the picked bodies, else every body shown
    }
    using Around = modeleta::MeasurePanel::Around;
    Around around = measure_panel_->around();
    if (around == Around::None) {
        around = Around::Best;
        measure_panel_->set_around(around);
    }
    if (around != Around::Axes) {
        // The smallest box or cylinder, however the part lies.
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const modeleta::Envelope envelope =
            around == Around::Arc ? modeleta::arc_envelope(modeleta::envelope_mesh(shapes))
                                  : modeleta::best_envelope(modeleta::envelope_mesh(shapes), around == Around::Cylinder);
        QApplication::restoreOverrideCursor();
        measure_envelope_ = envelope;
        measured_ = modeleta::envelope_rows(envelope);
        const QString what = names.isEmpty() ? QCoreApplication::translate("cadcat", "Envelope of the bodies")
                                             : QCoreApplication::translate("cadcat", "Envelope of %1").arg(names.join(QStringLiteral(", ")));
        measure_box_.clear();
        const auto lines = modeleta::envelope_lines(envelope);
        const auto mark_of = [](const gp_Pnt &a, const gp_Pnt &b) {
            NgViewer::MeasureMark mark;
            for (int k = 0; k < 3; ++k) {
                mark.a[k] = a.Coord(k + 1);
                mark.b[k] = b.Coord(k + 1);
            }
            mark.ends = false;
            return mark;
        };
        if (envelope.cylinder && lines.size() > 4 && measured_.size() >= 2) {
            // The two end circles (their segments come in turn) as one outline each, then the side lines; the rows'
            // order: the diameter on the first circle, the length on the first side line.
            std::vector<NgViewer::MeasureMark> ends;
            for (std::size_t circle = 0; circle < 2; ++circle) {
                NgViewer::MeasureMark mark = mark_of(lines[circle][0], lines[circle][0]);
                for (std::size_t e = circle; e + 4 < lines.size(); e += 2) {
                    mark.along.push_back({lines[e][0].X(), lines[e][0].Y(), lines[e][0].Z()});
                }
                mark.along.push_back(mark.along.front());
                ends.push_back(mark);
            }
            ends[0].text = QStringLiteral("\u00D8 %1").arg(measured_[0].value);
            measure_box_.push_back(ends[0]);
            for (std::size_t e = lines.size() - 4; e < lines.size(); ++e) {
                measure_box_.push_back(mark_of(lines[e][0], lines[e][1]));
            }
            measure_box_[1].text = QStringLiteral("L %1").arg(measured_[1].value);
            measure_box_.push_back(ends[1]);
        } else if (!measured_.empty()) {
            for (std::size_t e = 0; e < lines.size(); ++e) {
                NgViewer::MeasureMark mark = mark_of(lines[e][0], lines[e][1]);
                mark.ends = true;
                if (e < 3) {
                    mark.text = measured_[e].value;
                }
                measure_box_.push_back(mark);
            }
        }
        measure_panel_->show_results({what}, measured_);
        measure_analyse();
        measure_show_marks();
        log_line(QStringLiteral("measure: envelope of %1 shape(s), %2 rows").arg(shapes.size()).arg(measured_.size()));
        return;
    }
    std::vector<gp_Pnt> corners;
    measured_ = modeleta::bounding_box(shapes, measure_frame(), &corners);
    const QString what = names.isEmpty() ? QCoreApplication::translate("cadcat", "Box of the bodies")
                                         : QCoreApplication::translate("cadcat", "Box of %1").arg(names.join(QStringLiteral(", ")));
    // The box's twelve edges, with its three sizes written on the edges along X, Y and Z.
    measure_box_.clear();
    measure_envelope_ = modeleta::Envelope();
    if (corners.size() == 8) {
        // The same box as an envelope, for the see-through look and the STL.
        gp_XYZ middle(0, 0, 0);
        for (const gp_Pnt &p : corners) {
            middle += p.XYZ() / 8.0;
        }
        measure_envelope_.center = gp_Pnt(middle);
        for (int k = 0; k < 3; ++k) {
            const gp_Vec edge(corners[0], corners[std::size_t(1) << k]);
            measure_envelope_.size[k] = edge.Magnitude();
            if (edge.Magnitude() > 1e-9) {
                measure_envelope_.axes[k] = gp_Dir(edge);
            }
        }
    }
    if (corners.size() == 8 && measured_.size() >= 3) {
        const int edges[12][2] = {{0, 1}, {1, 3}, {3, 7}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}};
        for (int e = 0; e < 12; ++e) {
            NgViewer::MeasureMark mark;
            for (int k = 0; k < 3; ++k) {
                mark.a[k] = corners[edges[e][0]].Coord(k + 1);
                mark.b[k] = corners[edges[e][1]].Coord(k + 1);
            }
            if (e < 3) {   // the edges along X, Y, Z (front, right, back right of the isometric view)
                const char *axis[3] = {"X", "Y", "Z"};
                mark.text = QStringLiteral("%1 %2").arg(QLatin1String(axis[e]), measured_[e].value);
            }
            measure_box_.push_back(mark);
        }
    }
    measure_panel_->show_results({what}, measured_);
    measure_analyse();
    measure_show_marks();
    log_line(QStringLiteral("measure: box of %1 shape(s), %2 rows").arg(shapes.size()).arg(measured_.size()));
}

void NgShell::open_inertia_analysis() {
    open_measure();
    if (measure_panel_ != nullptr && measure_dock_ != nullptr && measure_dock_->isVisible()) {
        measure_panel_->set_analysis(modeleta::MeasurePanel::Analysis::Inertia);
    }
}

void NgShell::measure_inertia_update() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || measure_panel_ == nullptr) {
        return;
    }
    measured_.clear();
    measure_box_.clear();
    doc->viewer->set_analysis({});
    QStringList names;
    measure_panel_->set_assign_enabled(!doc->document->is_product());
    QString what = QCoreApplication::translate("cadcat", "Mass properties");
    try {
        // The pieces chosen in the tree (all when none); with every copy asked for, all pieces of the same parts.
        bool nothing = false;
        std::vector<Piece> pieces = tree_pieces(*doc, names, &nothing);
        if (nothing) {
            measure_panel_->show_results({QCoreApplication::translate("cadcat", "No body in the chosen row")}, measured_);
            measure_show_marks();
            return;
        }
        const std::vector<Piece> all = pieces_of(*doc->document);
        const bool whole = pieces.empty();
        if (whole) {
            pieces = all;
        } else if (measure_panel_->all_copies()) {
            QSet<QString> parts;
            for (const Piece &piece : pieces) {
                parts.insert(piece.file + QLatin1Char('|') + piece.name);
            }
            pieces.clear();
            for (const Piece &piece : all) {
                if (parts.contains(piece.file + QLatin1Char('|') + piece.name)) {
                    pieces.push_back(piece);
                }
            }
        }
        QSet<QString> keys;
        QStringList uids;
        for (const Piece &piece : pieces) {
            keys.insert(piece.uid + QLatin1Char('|') + piece.path_name);
            if (!uids.contains(piece.uid)) {
                uids << piece.uid;
            }
        }
        if (uids.isEmpty()) {
            measure_panel_->show_results({what}, measured_);
            return;
        }
        QJsonObject query{{QStringLiteral("query"), QStringLiteral("properties")}, {QStringLiteral("bodies"), QJsonArray::fromStringList(uids)}};
        const double typed = measure_panel_->analysis_value();
        if (typed > 0) {
            QJsonObject densities;
            for (const QString &uid : uids) {
                densities.insert(uid, typed);
            }
            query.insert(QStringLiteral("densities"), densities);
        } else {
            query.insert(QStringLiteral("density"), 1.0);   // a body without a material
        }
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                       QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString()))).object();
        // The kernel answers each placement of each body; the pieces wanted are added up here (the parallel axis
        // theorem): a body placed twice counts only where it was asked for.
        double volume = 0, area = 0, mass = 0;
        gp_XYZ weighted(0, 0, 0);
        std::vector<QJsonObject> taken;
        QSet<double> densities;
        for (const QJsonValue &value : answer.value(QStringLiteral("bodies")).toArray()) {
            const QJsonObject body = value.toObject();
            const QString key = body.value(QStringLiteral("uid")).toString() + QLatin1Char('|') + body.value(QStringLiteral("occurrence")).toString();
            if (!keys.contains(key)) {
                continue;
            }
            volume += body.value(QStringLiteral("volume")).toDouble();
            area += body.value(QStringLiteral("area")).toDouble();
            densities.insert(body.value(QStringLiteral("density")).toDouble());
            const double m = body.value(QStringLiteral("mass")).toDouble();
            const QJsonArray c = body.value(QStringLiteral("center_of_mass")).toArray();
            mass += m;
            weighted += gp_XYZ(c.at(0).toDouble(), c.at(1).toDouble(), c.at(2).toDouble()) * m;
            taken.push_back(body);
        }
        const gp_XYZ centre_xyz = mass > 0 ? weighted / mass : gp_XYZ(0, 0, 0);
        double inertia_sum[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
        for (const QJsonObject &body : taken) {
            const double m = body.value(QStringLiteral("mass")).toDouble();
            const QJsonArray c = body.value(QStringLiteral("center_of_mass")).toArray();
            const QJsonArray own = body.value(QStringLiteral("inertia")).toArray();
            if (own.size() != 3) {
                continue;
            }
            const gp_XYZ d = gp_XYZ(c.at(0).toDouble(), c.at(1).toDouble(), c.at(2).toDouble()) - centre_xyz;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    inertia_sum[i][j] += own.at(i).toArray().at(j).toDouble() + m * ((i == j ? d.SquareModulus() : 0.0) - d.Coord(i + 1) * d.Coord(j + 1));
                }
            }
        }
        what = whole ? QCoreApplication::translate("cadcat", "Mass properties: the whole design (%1 bodies)").arg(int(taken.size()))
                     : QCoreApplication::translate("cadcat", "Mass properties of %1").arg(names.join(QStringLiteral(", ")));
        const auto figure = [](double value, int decimals) { return QLocale().toString(value, 'f', decimals); };
        const auto row = [this](const char *name, const QString &value, std::optional<gp_Pnt> at = std::nullopt) {
            measured_.push_back({QCoreApplication::translate("ui", name), value, at, at});
        };
        row("Pieces", QString::number(taken.size()));
        row("Mass", QStringLiteral("%1 kg").arg(figure(mass, 4)));
        row("Volume", QStringLiteral("%1 cm³").arg(figure(volume / 1000.0, 3)));
        row("Area", QStringLiteral("%1 mm²").arg(figure(area, 1)));
        row("Density", densities.size() == 1 ? QStringLiteral("%1 g/cm³").arg(figure(*densities.begin(), 3)) : QCoreApplication::translate("ui", "not uniform"));
        if (mass > 0) {
            const gp_Pnt at(centre_xyz);
            gp_Pnt local = at;
            if (const std::optional<gp_Ax3> frame = measure_frame()) {
                gp_Trsf to;
                to.SetTransformation(*frame);
                local.Transform(to);
            }
            row("Centre of gravity X", modeleta::mm(local.X()), at);
            row("Centre of gravity Y", modeleta::mm(local.Y()), at);
            row("Centre of gravity Z", modeleta::mm(local.Z()), at);
            NgViewer::MeasureMark mark;   // the centre of gravity over the model
            for (int k = 0; k < 3; ++k) {
                mark.a[k] = mark.b[k] = at.Coord(k + 1);
            }
            mark.text = QStringLiteral("T");
            measure_box_.push_back(mark);
        }
        if (mass > 0) {
            math_Matrix symmetric(1, 3, 1, 3);
            for (int i = 1; i <= 3; ++i) {
                for (int j = 1; j <= 3; ++j) {
                    symmetric(i, j) = inertia_sum[i - 1][j - 1];
                }
            }
            const math_Jacobi solver(symmetric);
            if (solver.IsDone()) {
                std::array<double, 3> moments{solver.Value(1), solver.Value(2), solver.Value(3)};
                std::sort(moments.begin(), moments.end());
                const char *labels[3] = {"Principal moment 1", "Principal moment 2", "Principal moment 3"};
                for (int i = 0; i < 3; ++i) {
                    row(labels[i], QStringLiteral("%1 kg·mm²").arg(QLocale().toString(moments[std::size_t(i)], 'g', 5)));
                }
            }
        }
    } catch (const KernelError &error) {
        measured_.push_back({QCoreApplication::translate("cadcat", "Mass properties"), QString::fromUtf8(error.what()), std::nullopt, std::nullopt});
    }
    measure_panel_->show_results({what}, measured_);
    measure_show_marks();
    log_line(QStringLiteral("measure: mass properties, %1 rows").arg(measured_.size()));
}

void NgShell::measure_assign_material() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product() || measure_panel_ == nullptr || measure_panel_->material_id().isEmpty()) {
        return;
    }
    const QString id = measure_panel_->material_id();
    try {
        const QJsonArray known = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"materials"})"))).array();
        const bool here = std::any_of(known.begin(), known.end(), [&id](const QJsonValue &m) { return m.toObject().value(QStringLiteral("id")).toString() == id; });
        std::vector<QJsonObject> commands;
        if (!here) {
            commands.push_back(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("create_material")}, {QStringLiteral("id"), id},
                                           {QStringLiteral("name"), measure_panel_->material_name()},
                                           {QStringLiteral("density"), measure_panel_->material_density()},
                                           {QStringLiteral("class"), QStringLiteral("other")}});
        }
        QStringList names, uids;
        bool nothing = false;
        const std::vector<Piece> pieces = tree_pieces(*doc, names, &nothing);
        if (nothing) {
            return;
        }
        for (const Piece &piece : pieces.empty() ? pieces_of(*doc->document) : pieces) {
            if (!uids.contains(piece.uid)) {
                uids << piece.uid;
            }
        }
        for (const QString &uid : uids) {
            commands.push_back(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_material")}, {QStringLiteral("uid"), uid},
                                           {QStringLiteral("material"), id}});
        }
        if (commands.empty()) {
            return;
        }
        // One assignment, one step of Undo.
        doc->document->command(command_json(commands.front()).toStdString());
        into_last_step(*doc, [&] {
            for (std::size_t i = 1; i < commands.size(); ++i) {
                doc->document->command(command_json(commands[i]).toStdString());
            }
        });
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    refresh_document(*doc, false);
    update_titles();
    measure_inertia_update();
}

void NgShell::measure_show_marks() {
    // The chosen result's line with its value, and the pinned ones, drawn as Measure Between drew its lines.
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        return;
    }
    std::vector<NgViewer::MeasureMark> marks = measure_pins_;
    marks.insert(marks.end(), measure_box_.begin(), measure_box_.end());
    if (!measure_box_.empty()) {
        // The box carries its sizes on its own edges; the chosen size's edge is the strong one.
        const int strong = measure_row_ >= 0 && measure_row_ < 3 ? int(measure_pins_.size()) + measure_row_ : -1;
        if (strong >= 0 && strong < int(marks.size())) {
            marks[std::size_t(strong)].strong = true;
        }
    } else if (measure_row_ >= 0 && measure_row_ < int(measured_.size()) && measured_[measure_row_].from && measured_[measure_row_].to) {
        NgViewer::MeasureMark mark;
        for (int k = 0; k < 3; ++k) {
            mark.a[k] = measured_[measure_row_].from->Coord(k + 1);
            mark.b[k] = measured_[measure_row_].to->Coord(k + 1);
        }
        mark.text = measured_[measure_row_].value;
        mark.strong = true;
        for (const gp_Pnt &p : measured_[measure_row_].along) {
            mark.along.push_back({p.X(), p.Y(), p.Z()});
        }
        marks.push_back(mark);
    }
    // The points of the planes (and of the one being collected), as dots.
    if (doc->viewer == plane_viewer_) {
        std::vector<gp_Pnt> dots = plane_points_;
        for (const modeleta::FittedPlane &plane : planes_) {
            dots.insert(dots.end(), plane.points.begin(), plane.points.end());
        }
        for (const gp_Pnt &p : dots) {
            NgViewer::MeasureMark mark;
            for (int k = 0; k < 3; ++k) {
                mark.a[k] = mark.b[k] = p.Coord(k + 1);
            }
            marks.push_back(mark);
        }
        for (const modeleta::FittedPlane &plane : planes_) {
            for (const gp_Pnt &p : plane.left_out) {
                NgViewer::MeasureMark mark;
                for (int k = 0; k < 3; ++k) {
                    mark.a[k] = mark.b[k] = p.Coord(k + 1);
                }
                mark.refused = true;
                marks.push_back(mark);
            }
        }
    }
    // The envelope as a see-through body: its own edges then, the marks only say the sizes.
    const bool see_through = !measure_box_.empty() && measure_panel_ != nullptr && measure_panel_->around_see_through();
    if (see_through) {
        for (std::size_t i = measure_pins_.size(); i < marks.size(); ++i) {
            marks[i].line = false;
        }
    }
    doc->viewer->set_envelope_body(see_through ? modeleta::envelope_solid(measure_envelope_) : TopoDS_Shape());
    doc->viewer->set_measure_marks(marks);
}

void NgShell::export_envelope() {
    if (measure_box_.empty()) {
        return;
    }
    const QString path = QFileDialog::getSaveFileName(this, QCoreApplication::translate("cadcat", "Export the envelope"),
                                                      QCoreApplication::translate("cadcat", "envelope") + QStringLiteral(".stl"),
                                                      QStringLiteral("STL (*.stl)"));
    if (path.isEmpty()) {
        return;
    }
    hint_->setText(modeleta::write_envelope_stl(measure_envelope_, path)
                       ? QCoreApplication::translate("cadcat", "Envelope written to %1").arg(QDir::toNativeSeparators(path))
                       : QCoreApplication::translate("cadcat", "The envelope could not be written to %1").arg(QDir::toNativeSeparators(path)));
}

void NgShell::open_measure_between(bool item) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Measure Between: open a part or an assembly first"));
        return;
    }
    const bool first = measure_dialog_ == nullptr;
    if (first) {
        measure_dialog_ = new NgMeasureDialog(this);
        NgTreeOverlay::keep_above(measure_dialog_);
        measure_dialog_->keep_record = [this](const QJsonObject &record) { keep_measure(record); };
        measure_dialog_->create_points = [this](const std::vector<std::array<double, 3>> &places) {
            create_points_at(places, QStringLiteral("the measured place"));
        };
    }
    measure_dialog_->bind(doc->document.get(), doc->viewer);
    if (!measure_dialog_->isVisible()) {
        measure_dialog_->show();
        if (first) {
            // beside the bottom toolbar, where the person's eyes already are
            measure_dialog_->move(mapToGlobal(QPoint(24, height() - measure_dialog_->height() - 90)));
        }
    }
    measure_dialog_->set_caliper(item);
    measure_dialog_->raise();
    measure_feed();   // what is picked already counts
}

void NgShell::measure_rebind() {
    if (measure_dock_ != nullptr && measure_dock_->isVisible()) {
        measure_refresh_frames();   // another document: its own axis systems
    }
    if (inertia_dialog_ != nullptr && inertia_dialog_->isVisible()) {
        if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
            inertia_dialog_->bind(doc->document.get(), doc->viewer);
            inertia_feed();
        } else {
            inertia_dialog_->close();
        }
    }
    if (measure_dialog_ == nullptr || !measure_dialog_->isVisible()) {
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        measure_dialog_->close();
        return;
    }
    measure_dialog_->bind(doc->document.get(), doc->viewer);
}

void NgShell::measure_feed() {
    if (inertia_dialog_ != nullptr && inertia_dialog_->isVisible()) {
        inertia_feed();
    }
    if (measure_dock_ != nullptr && measure_dock_->isVisible()) {
        // Modeleta's Measure: what is picked, measured as ui/Measure measures it.
        Doc *doc = active_doc();
        const std::vector<TopoDS_Shape> picked = doc != nullptr && doc->viewer != nullptr ? doc->viewer->picked_shapes() : std::vector<TopoDS_Shape>{};
        if (measure_box_on_ && picked.empty()) {
            measure_box_update();   // the box follows the rows chosen in the tree
            return;
        }
        measure_box_on_ = false;   // a pick in the picture measures again
        if (measure_panel_->analysis() == modeleta::MeasurePanel::Analysis::Inertia) {
            measure_inertia_update();
            return;
        }
        QStringList names;
        for (const TopoDS_Shape &shape : picked) {
            names << modeleta::describe(shape);
        }
        modeleta::MeasureOptions options;
        options.onto = measure_panel_->projection();
        options.ideal = measure_panel_->ideal();
        options.frame = measure_frame();
        if (!plane_points_.empty()) {
            finish_plane();
        }
        if (!measure_box_.empty()) {
            measure_box_.clear();   // a new pick ends the box shown
            measure_panel_->set_around(modeleta::MeasurePanel::Around::None);
        }
        if (measure_plane_results(picked)) {
            return;
        }
        measured_ = modeleta::measure(picked, options);
        measure_analyse();
        measure_panel_->show_results(names, measured_);
        log_line(QStringLiteral("measure: %1 picked, %2 results").arg(picked.size()).arg(measured_.size()));
    }
    if (measure_dialog_ == nullptr || !measure_dialog_->isVisible()) {
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        return;
    }
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    // Which occurrence of the assembly places a body (a body of a part is placed by nothing: no occurrence).
    const auto place = [&](const QString &body, QString &occurrence, QString &name, const QString &picked = QString()) {
        occurrence.clear();
        name = body;
        try {
            for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"instances"})")).array()) {
                const QJsonObject instance = value.toObject();
                if (instance.value(QStringLiteral("body")).toString() != body) {
                    continue;
                }
                QStringList path;
                for (const QJsonValue &step : instance.value(QStringLiteral("path")).toArray()) {
                    path << step.toString();
                }
                if (!picked.isEmpty() && path.join(QLatin1Char('/')) != picked) {
                    continue;   // another placement of the same body
                }
                occurrence = path.join(QLatin1Char('/'));
                name = instance.value(QStringLiteral("name")).toString();
                return;
            }
        } catch (const KernelError &) {
        }
    };
    // Where a point, axis or plane the view draws stands (in the coordinates of the document shown).
    const auto datum_geometry = [doc](const QString &uid, NgMeasureItem &target) {
        for (const NgViewer::ConstructionItem &element : doc->viewer->construction_items()) {
            if (element.uid != uid) {
                continue;
            }
            target.name = element.kind;
            NgViewer::Geometry &g = target.geometry;
            g.type = element.kind == QLatin1String("axis") ? QStringLiteral("line") : element.kind;
            for (int i = 0; i < 3; ++i) {
                g.o[i] = element.a[i];
            }
            if (element.kind == QLatin1String("plane")) {
                g.d[0] = element.b[1] * element.c[2] - element.b[2] * element.c[1];
                g.d[1] = element.b[2] * element.c[0] - element.b[0] * element.c[2];
                g.d[2] = element.b[0] * element.c[1] - element.b[1] * element.c[0];
            } else if (element.kind == QLatin1String("axis")) {
                for (int i = 0; i < 3; ++i) {
                    g.d[i] = element.b[i];
                }
            }
            return true;
        }
        return false;
    };
    NgMeasureItem item;
    const std::vector<NgViewer::PickedName> names = doc->viewer->picked_names();
    if (!names.empty()) {
        const NgViewer::PickedName &last = names.back();
        item.kind = last.kind;
        item.body = last.body;
        item.name = last.name;
        QString body_name;
        place(last.body, item.occurrence, body_name, last.path);
        item.label = QCoreApplication::translate("cadcat", "%1 of %2").arg(last.kind.left(1).toUpper() + last.kind.mid(1), body_name);
        item.extras = doc->viewer->last_pick();
        item.handle = item.extras.handle;
        item.geometry = item.extras.geometry;
    } else {
        const QString selected = doc->viewer->selected_body();
        if (selected.isEmpty() || selected.startsWith(QLatin1String("ctxbody:"))) {
            return;
        }
        if (selected.startsWith(QLatin1String("construct:ctx:"))) {
            // A point, axis or plane of another part of the assembly (its origin planes too): only the view knows where it stands.
            const QString key = selected.mid(10);
            if (!datum_geometry(key, item)) {
                return;
            }
            item.kind = QStringLiteral("datum");
            item.body = key;
            item.outside_kernel = true;
            const QStringList parts = key.mid(4).split(QLatin1Char('|'));
            const QString file = QFileInfo(parts.value(0)).completeBaseName();
            item.label = item.name == QLatin1String("plane") && parts.value(1).startsWith(QLatin1String("datum:"))
                             ? QCoreApplication::translate("cadcat", "%1 plane of %2").arg(parts.value(1).mid(6), file)
                             : QCoreApplication::translate("cadcat", "%1 of %2").arg(item.name, file);
            measure_dialog_->feed(item, doc->document.get());
            return;
        }
        if (selected.startsWith(QLatin1String("construct:")) || selected.startsWith(QLatin1String("datum:"))) {
            const bool origin = selected.startsWith(QLatin1String("datum:"));
            item.kind = QStringLiteral("datum");
            item.body = origin ? selected.mid(6) : selected.mid(10);
            if (origin) {
                item.name = QStringLiteral("plane");
                item.label = item.body + QStringLiteral(" plane");
                item.geometry.type = QStringLiteral("plane");   // the part's own origin planes: normals X, Y and Z
                item.geometry.d[0] = item.body == QLatin1String("yz") ? 1 : 0;
                item.geometry.d[1] = item.body == QLatin1String("xz") ? 1 : 0;
                item.geometry.d[2] = item.body == QLatin1String("xy") ? 1 : 0;
            } else {
                datum_geometry(item.body, item);
                try {
                    const bool end = item.body.contains(QLatin1Char(':'));
                    const QJsonObject feature = ask(QStringLiteral(R"({"query":"%1","uid":"%2"})").arg(end ? QStringLiteral("datum") : QStringLiteral("feature"), item.body)).object();
                    const QString type = end ? QStringLiteral("construction_point") : feature.value(QStringLiteral("type")).toString();
                    if (is_feature_curve(type)) {
                        // Not a datum of the kernel: measured as the shape it is (its length, its distances).
                        item.name = QStringLiteral("axis");   // an edge to the modes
                        item.label = feature.value(QStringLiteral("name")).toString();
                        item.geometry = NgViewer::Geometry();
                        item.outside_kernel = true;
                        item.handle = doc->viewer->curve_handle(item.body);
                        measure_dialog_->feed(item, doc->document.get());
                        return;
                    }
                    item.name = type == QLatin1String("construction_point") ? QStringLiteral("point")
                                : type == QLatin1String("construction_plane") ? QStringLiteral("plane")
                                : type == QLatin1String("construction_axis") || type == QLatin1String("line") ? QStringLiteral("axis") : QString();
                    item.label = feature.value(QStringLiteral("name")).toString();
                } catch (const KernelError &) {
                }
                if (item.label.isEmpty()) {
                    item.label = item.body;
                }
            }
        } else {
            item.kind = QStringLiteral("body");
            item.body = selected;
            place(selected, item.occurrence, item.label);
            item.handle = doc->viewer->body_handle(selected);
            item.geometry = NgViewer::Geometry();
        }
    }
    if (item.kind != QLatin1String("datum")) {
        // The product (the outermost component) and the part (the innermost) the element belongs to, as shapes the view keeps.
        QStringList product_bodies, part_bodies;
        QString product_label, part_label;
        QString own_path_first;   // the outermost occurrence of the element's placement
        try {
            const QJsonArray instances = ask(QStringLiteral(R"({"query":"instances"})")).array();
            QStringList own_path;
            for (const QJsonValue &value : instances) {
                const QJsonObject instance = value.toObject();
                if (instance.value(QStringLiteral("body")).toString() == item.body) {
                    QStringList steps;
                    for (const QJsonValue &step : instance.value(QStringLiteral("path")).toArray()) {
                        steps << step.toString();
                    }
                    if (!item.occurrence.isEmpty() && steps.join(QLatin1Char('/')) != item.occurrence) {
                        continue;
                    }
                    own_path = steps;
                    part_label = instance.value(QStringLiteral("component_name")).toString();
                    product_label = instance.value(QStringLiteral("occurrence")).toString().split(QLatin1Char('/')).value(0);
                    own_path_first = own_path.value(0);
                    break;
                }
            }
            for (const QJsonValue &value : instances) {
                const QJsonObject instance = value.toObject();
                QStringList path;
                for (const QJsonValue &step : instance.value(QStringLiteral("path")).toArray()) {
                    path << step.toString();
                }
                const QString body = instance.value(QStringLiteral("body")).toString();
                if (own_path.isEmpty() || (path.value(0) == own_path.value(0) && !path.isEmpty())) {
                    product_bodies << body;
                }
                if (path == own_path) {
                    part_bodies << body;
                }
            }
        } catch (const KernelError &) {
        }
        if (product_label.isEmpty()) {
            product_label = part_label = QFileInfo(QString::fromStdString(doc->document->path())).completeBaseName();
        }
        item.product_handle = doc->viewer->compound_handle(product_bodies, own_path_first);
        item.part_handle = doc->viewer->compound_handle(part_bodies, item.occurrence);
        item.product_label = product_label;
        item.part_label = part_label;
    }
    measure_dialog_->feed(item, doc->document.get());
}

void NgShell::build_geo_bar() {
    // Wireframe and Surface (the classic Generative Shape Design) kept inside Part Design: reference elements, curves,
    // surfaces and their operations, in one more vertical bar. What the kernel can do and the dialogs do not yet reach
    // stands grey; points and planes work.
    geo_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Curves and Surfaces"), this);
    geo_bar_->setObjectName(QStringLiteral("GeometryBar"));
    geo_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    geo_bar_->setMovable(true);
    addToolBarBreak(Qt::RightToolBarArea);   // its own column
    addToolBar(Qt::RightToolBarArea, geo_bar_);

    struct Entry {
        const char *text;
        const char *icon;
        std::function<void()> run;   // empty: grey
    };
    // A button with a drop-down; the last one used stays on it. The first entry that can run is the start.
    const auto flyout = [this](const std::vector<Entry> &entries) {
        auto *menu = new QMenu(geo_bar_);
        auto *button = new QToolButton(geo_bar_);
        button->setPopupMode(QToolButton::MenuButtonPopup);
        button->setMenu(menu);
        std::function<void()> *current = new std::function<void()>();
        bool first = true;
        for (const Entry &entry : entries) {
            QAction *item = menu->addAction(toolbar_icon(QString::fromLatin1(entry.icon)), QCoreApplication::translate("cadcat", entry.text));
            item->setEnabled(static_cast<bool>(entry.run));
            if (!entry.run) {
                continue;
            }
            const auto run = entry.run;
            connect(item, &QAction::triggered, this, [button, item, current, run] {
                button->setIcon(item->icon());
                button->setToolTip(item->text());
                *current = run;
                run();
            });
            if (first) {
                button->setIcon(item->icon());
                button->setToolTip(item->text());
                *current = run;
                first = false;
            }
        }
        if (first) {
            button->setIcon(toolbar_icon(QString::fromLatin1(entries.front().icon)));
            button->setToolTip(QCoreApplication::translate("cadcat", entries.front().text));
            button->setEnabled(false);
        }
        connect(button, &QToolButton::clicked, this, [current] {
            if (*current) {
                (*current)();
            }
        });
        geo_bar_->addWidget(button);
    };
    const auto grey = [this](const char *icon, const char *text) {
        QAction *action = geo_bar_->addAction(toolbar_icon(QString::fromLatin1(icon)), QCoreApplication::translate("cadcat", text));
        action->setToolTip(QCoreApplication::translate("cadcat", text));
        action->setEnabled(false);
    };
    const std::function<void()> none;

    flyout({{QT_TRANSLATE_NOOP("cadcat", "Point"), "gs_point", [this] { point_dialog(); }}, {QT_TRANSLATE_NOOP("cadcat", "Points and planes repetition"), "gs_points_repeat", none}});
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Line"), "gs_line", [this] { insert_line(); }}, {QT_TRANSLATE_NOOP("cadcat", "Axis"), "gs_axis", [this] { insert_axis(); }}, {QT_TRANSLATE_NOOP("cadcat", "Polyline"), "gs_polyline", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { polyline_dialog(*doc, QString()); } }}});
    // The plane types as the classic dialog lists them; the grey ones come later.
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Plane (offset from a plane)"), "plane", [this] { plane_dialog(QString(), 0); }},
            {QT_TRANSLATE_NOOP("cadcat", "Plane (parallel through a point)"), "plane", [this] { plane_dialog(QString(), 1); }},
            {QT_TRANSLATE_NOOP("cadcat", "Plane (angle or normal to a plane)"), "plane", [this] { plane_dialog(QString(), 2); }},
            {QT_TRANSLATE_NOOP("cadcat", "Plane (through a planar curve)"), "plane", [this] { plane_dialog(QString(), 6); }},
            {QT_TRANSLATE_NOOP("cadcat", "Plane (normal to a curve)"), "plane", [this] { plane_dialog(QString(), 7); }},
            {QT_TRANSLATE_NOOP("cadcat", "Plane (through three points)"), "plane", none}, {QT_TRANSLATE_NOOP("cadcat", "Plane (through two lines)"), "plane", none},
            {QT_TRANSLATE_NOOP("cadcat", "Plane (through a point and a line)"), "plane", none}, {QT_TRANSLATE_NOOP("cadcat", "Plane (tangent to a surface)"), "plane", none}});
    geo_bar_->addSeparator();
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Boundary"), "gs_boundary", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { boundary_dialog(*doc); } }}});
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Extract"), "gs_extract", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { extract_dialog(*doc); } }}});
    geo_bar_->addSeparator();
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Circle"), "gs_circle", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { circle_dialog(*doc, QString()); } }}, {QT_TRANSLATE_NOOP("cadcat", "Corner"), "gs_corner", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { corner_dialog(*doc, QString()); } }}, {QT_TRANSLATE_NOOP("cadcat", "Connect curve"), "gs_connect", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { connect_curve_dialog(*doc, QString()); } }}, {QT_TRANSLATE_NOOP("cadcat", "Conic"), "gs_conic", none}});
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Spline"), "gs_spline", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { spline_dialog(*doc, QString()); } }},
            {QT_TRANSLATE_NOOP("cadcat", "Helix"), "gs_helix", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { helix_dialog(*doc, QString()); } }}, {QT_TRANSLATE_NOOP("cadcat", "Spiral"), "gs_spiral", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { spiral_dialog(*doc, QString()); } }}, {QT_TRANSLATE_NOOP("cadcat", "Spine"), "gs_spine", none}});
    geo_bar_->addSeparator();
    {
        QAction *extrude = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_extrude")), QCoreApplication::translate("cadcat", "Extrude Surface"));
        extrude->setToolTip(QCoreApplication::translate("cadcat", "Extrude: a surface from a sketch or an edge"));
        connect(extrude, &QAction::triggered, this, [this] { insert_surface_extrude(); });
        bar_surface_extrude_ = extrude;
    }
    {
        QAction *revolve = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_revolve")), QCoreApplication::translate("cadcat", "Revolve Surface"));
        bar_surface_revolve_ = revolve;
        revolve->setToolTip(QCoreApplication::translate("cadcat", "Revolve: a surface from a sketch or a curve turned about an axis"));
        connect(revolve, &QAction::triggered, this, [this] {
            if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                revolve_surface_dialog(*doc);
            } else {
                hint_->setText(QCoreApplication::translate("cadcat", "Revolve: open the part the surface belongs to"));
            }
        });
    }
    grey("gs_sphere", QT_TRANSLATE_NOOP("cadcat", "Sphere"));
    grey("gs_cylinder", QT_TRANSLATE_NOOP("cadcat", "Cylinder"));
    {
        QAction *offset = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_offset")), QCoreApplication::translate("cadcat", "Offset"));
        offset->setToolTip(QCoreApplication::translate("cadcat", "Offset: a surface at a distance from another"));
        connect(offset, &QAction::triggered, this, [this] {
            if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                offset_dialog(*doc);
            } else {
                hint_->setText(QCoreApplication::translate("cadcat", "Offset: open the part the surface belongs to"));
            }
        });
    }
    {
        QAction *sweep = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_sweep")), QCoreApplication::translate("cadcat", "Sweep Surface"));
        sweep->setToolTip(QCoreApplication::translate("cadcat", "Sweep: a profile carried along a guide curve"));
        connect(sweep, &QAction::triggered, this, [this] {
            if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                sweep_dialog(*doc);
            } else {
                hint_->setText(QCoreApplication::translate("cadcat", "Sweep: open the part the surface belongs to"));
            }
        });
    }
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Fill"), "gs_fill", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { fill_dialog(*doc); } }}});
    {
        QAction *loft = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_loft")), QCoreApplication::translate("cadcat", "Multi-sections surface"));
        loft->setToolTip(QCoreApplication::translate("cadcat", "Multi-sections surface: through section curves, along guides"));
        connect(loft, &QAction::triggered, this, [this] {
            if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) {
                loft_dialog(*doc);
            } else {
                hint_->setText(QCoreApplication::translate("cadcat", "Multi-sections surface: open the part the curves belong to"));
            }
        });
    }
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Blend"), "gs_blend", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { blend_dialog(*doc); } }}});
    geo_bar_->addSeparator();
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Join"), "gs_join", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { join_dialog(*doc); } }}, {QT_TRANSLATE_NOOP("cadcat", "Healing"), "gs_heal", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { heal_dialog(*doc); } }}, {QT_TRANSLATE_NOOP("cadcat", "Curve smooth"), "gs_curve_smooth", none}, {QT_TRANSLATE_NOOP("cadcat", "Untrim"), "gs_untrim", none}});
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Trim"), "gs_trim", none}});
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Shape fillet"), "gs_fillet", none}, {QT_TRANSLATE_NOOP("cadcat", "Edge fillet"), "gs_edge_fillet", none}, {QT_TRANSLATE_NOOP("cadcat", "Variable fillet"), "gs_var_fillet", none}});
    flyout({{QT_TRANSLATE_NOOP("cadcat", "Extrapolate"), "gs_extrapolate", [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { extrapolate_dialog(*doc); } }}});
    // Only what this version has made over shows here (docs/DIL-0.3.md, docs/PLAN-0.6.md): points, lines, circles, planes and the axis.
    for (QAction *action : geo_bar_->actions()) {
        action->setVisible(false);
    }
    const auto part_doc = [this]() -> Doc * {
        Doc *doc = active_doc();
        return doc != nullptr && !doc->document->is_product() ? doc : nullptr;
    };
    bar_point_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_point")), tr("Point"), this, [this] { point_dialog(); });
    bar_line_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_line")), tr("Line"), this, [this] { insert_line(); });
    if (auto *button = qobject_cast<QToolButton *>(geo_bar_->widgetForAction(bar_line_))) {
        auto *menu = new QMenu(button);
        menu->addAction(toolbar_icon(QStringLiteral("gs_line")), tr("Line"), this, [this] { insert_line(); });
        menu->addAction(toolbar_icon(QStringLiteral("gs_polyline")), tr("Polyline"), this, [this, part_doc] { if (Doc *doc = part_doc()) { polyline_dialog(*doc, QString()); } });
        button->setMenu(menu);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    bar_circle_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_circle")), tr("Circle"), this, [this, part_doc] { if (Doc *doc = part_doc()) { circle_dialog(*doc, QString()); } });
    bar_spline_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_spline")), tr("Spline"), this, [this, part_doc] { if (Doc *doc = part_doc()) { spline_dialog(*doc, QString()); } });
    const auto make_helix = [this, part_doc] { if (Doc *doc = part_doc()) { helix_dialog(*doc, QString()); } };
    bar_helix_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_helix")), tr("Helix"), this, make_helix);
    if (auto *button = qobject_cast<QToolButton *>(geo_bar_->widgetForAction(bar_helix_))) {
        auto *menu = new QMenu(button);
        menu->addAction(toolbar_icon(QStringLiteral("gs_helix")), tr("Helix"), this, make_helix);
        menu->addAction(toolbar_icon(QStringLiteral("gs_spiral")), tr("Spiral"), this, [this, part_doc] { if (Doc *doc = part_doc()) { spiral_dialog(*doc, QString()); } });
        button->setMenu(menu);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    const auto two = [this, part_doc](const char *icon, const QString &name, void (NgShell::*first)(Doc &, const QString &), const char *icon2, const QString &name2,
                                      void (NgShell::*second)(Doc &, const QString &)) {
        const auto run = [this, part_doc](void (NgShell::*form)(Doc &, const QString &)) {
            return [this, part_doc, form] { if (Doc *doc = part_doc()) { (this->*form)(*doc, QString()); } };
        };
        QAction *made = geo_bar_->addAction(toolbar_icon(QString::fromLatin1(icon)), name, this, run(first));
        if (auto *button = qobject_cast<QToolButton *>(geo_bar_->widgetForAction(made))) {
            auto *menu = new QMenu(button);
            menu->addAction(toolbar_icon(QString::fromLatin1(icon)), name, this, run(first));
            menu->addAction(toolbar_icon(QString::fromLatin1(icon2)), name2, this, run(second));
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
        return made;
    };
    const auto form_button = [this, part_doc](const char *icon, const QString &name, void (NgShell::*form)(Doc &, const QString &)) {
        return geo_bar_->addAction(toolbar_icon(QString::fromLatin1(icon)), name, this, [this, part_doc, form] { if (Doc *doc = part_doc()) { (this->*form)(*doc, QString()); } });
    };
    bar_projection_ = form_button("gs_project", tr("Projection"), &NgShell::project_dialog);
    bar_intersect_ = form_button("gs_intersect", tr("Intersection"), &NgShell::intersect_dialog);
    bar_boundary_ = two("gs_boundary", tr("Boundary"), &NgShell::boundary_dialog, "gs_extract", tr("Extract"), &NgShell::extract_dialog);
    bar_fill_ = form_button("gs_fill", tr("Fill"), &NgShell::fill_dialog);
    geo_bar_->addSeparator();
    // The surfaces pulled and turned are from the older bar: moved behind the curves and shown.
    for (QAction *surface : {bar_surface_extrude_, bar_surface_revolve_, bar_fill_}) {
        geo_bar_->removeAction(surface);
        geo_bar_->addAction(surface);
        surface->setVisible(true);
    }
    for (QAction *action : {bar_point_, bar_line_, bar_circle_, bar_spline_, bar_helix_, bar_projection_, bar_intersect_, bar_boundary_, bar_surface_extrude_, bar_surface_revolve_, bar_fill_}) {
        action->setToolTip(action->text());
    }
    geo_bar_->addSeparator();
    bar_plane_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("plane")), tr("Plane"), this, [this] { plane_dialog(QString(), 0); });
    if (auto *button = qobject_cast<QToolButton *>(geo_bar_->widgetForAction(bar_plane_))) {
        auto *menu = new QMenu(button);
        const std::pair<const char *, int> kinds[] = {{QT_TRANSLATE_NOOP("cadcat", "Plane (offset from a plane)"), 0},
                                                      {QT_TRANSLATE_NOOP("cadcat", "Plane (parallel through a point)"), 1},
                                                      {QT_TRANSLATE_NOOP("cadcat", "Plane (angle or normal to a plane)"), 2},
                                                      {QT_TRANSLATE_NOOP("cadcat", "Plane (through three points)"), 3},
                                                      {QT_TRANSLATE_NOOP("cadcat", "Plane (through a planar curve)"), 6},
                                                      {QT_TRANSLATE_NOOP("cadcat", "Plane (normal to a curve)"), 7}};
        for (const auto &[text, type] : kinds) {
            menu->addAction(QCoreApplication::translate("cadcat", text), this, [this, type = type] { plane_dialog(QString(), type); });
        }
        button->setMenu(menu);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    bar_axis_ = geo_bar_->addAction(toolbar_icon(QStringLiteral("gs_axis")), tr("Axis"), this, [this] { insert_axis(); });
    bar_plane_->setToolTip(bar_plane_->text());
    bar_axis_->setToolTip(bar_axis_->text());
}


QJsonObject NgShell::geo_sets(Doc &doc) const {
    // The sets are the comment of a user parameter: the file keeps them and the kernel's undo covers them.
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String("cadcat_geometrical_sets")) {
                return QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
    } catch (const KernelError &) {
    }
    return QJsonObject();
}

void NgShell::edit_parameters(Doc &doc) {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Edit parameters"));
    QVBoxLayout layout(&dialog);
    QTableWidget table(0, 2, &dialog);
    table.setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "Name"), QCoreApplication::translate("cadcat", "Expression")});
    table.horizontalHeader()->setStretchLastSection(true);
    QStringList before;
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"parameters"})"))).array();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            const QString name = row.value(QStringLiteral("name")).toString();
            if (name.startsWith(QLatin1String("cadcat_"))) {
                continue;   // the program's own
            }
            const int at = table.rowCount();
            table.insertRow(at);
            auto *label = new QTableWidgetItem(name);
            label->setFlags(label->flags() & ~Qt::ItemIsEditable);
            table.setItem(at, 0, label);
            before.append(row.value(QStringLiteral("expression")).toString());
            table.setItem(at, 1, new QTableWidgetItem(before.last()));
        }
    } catch (const KernelError &failure) {
        statusBar()->showMessage(QString::fromStdString(failure.what()), 8000);
        return;
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout.addWidget(&table);
    layout.addWidget(&buttons);
    dialog.resize(420, 360);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    for (int i = 0; i < table.rowCount(); ++i) {
        const QString now = table.item(i, 1)->text();
        if (now == before.value(i)) {
            continue;
        }
        try {
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_parameter")},
                                                            {QStringLiteral("name"), table.item(i, 0)->text()},
                                                            {QStringLiteral("expression"), now}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        } catch (const KernelError &failure) {
            statusBar()->showMessage(QString::fromStdString(failure.what()), 8000);
        }
    }
    if (doc.sketcher != nullptr && doc.sketcher->active()) {
        doc.sketcher->refresh();
    }
}

void NgShell::write_geo_sets(Doc &doc, const QJsonObject &sets) {
    if (replaying_) {
        return;
    }
    const QString text = QString::fromUtf8(QJsonDocument(sets).toJson(QJsonDocument::Compact));
    const bool known = !geo_sets(doc).isEmpty();
    QJsonObject command{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                        {QStringLiteral("name"), QStringLiteral("cadcat_geometrical_sets")},
                        {QStringLiteral("value"), 0},
                        {QStringLiteral("comment"), text}};
    doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
}

void NgShell::ensure_geo_set(Doc &doc) {
    if (!geo_sets(doc).value(QStringLiteral("sets")).toArray().isEmpty()) {
        return;
    }
    QJsonObject sets;
    sets.insert(QStringLiteral("sets"), QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("GS1")}, {QStringLiteral("name"), QStringLiteral("Geometry Folder.1")},
                                                              {QStringLiteral("parent"), QStringLiteral("root")}, {QStringLiteral("members"), QJsonArray()}}});
    sets.insert(QStringLiteral("counter"), 1);
    sets.insert(QStringLiteral("active"), QStringLiteral("GS1"));
    try {
        write_geo_sets(doc, sets);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::insert_geo_set() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    // The classic Insert > Geometrical Set: under the PartBody when the body (or something in it) is picked, else at the part's level.
    QJsonObject sets = geo_sets(*doc);
    QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
    const int counter = sets.value(QStringLiteral("counter")).toInt(0) + 1;
    const QString id = QStringLiteral("GS%1").arg(counter);
    const bool in_body = doc->sel_kind == QLatin1String("part_body") || doc->sel_kind == QLatin1String("body");
    list.append(QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), QStringLiteral("Geometry Folder.%1").arg(list.size() + 1)},
                            {QStringLiteral("parent"), in_body ? QStringLiteral("body") : QStringLiteral("root")},
                            {QStringLiteral("members"), QJsonArray()}});
    sets.insert(QStringLiteral("sets"), list);
    sets.insert(QStringLiteral("counter"), counter);
    sets.insert(QStringLiteral("active"), id);   // the new set is where the next point or plane goes
    try {
        write_geo_sets(*doc, sets);
        refresh_document(*doc, false);
        hint_->setText(QCoreApplication::translate("cadcat", "A new Geometry Folder is the one the next point or plane is made in"));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

int NgShell::undo_depth_of(Doc &doc) {
    try {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})")))
            .object().value(QStringLiteral("undo_depth")).toInt(-1);
    } catch (const KernelError &) {
        return -1;
    }
}

void NgShell::into_last_step(Doc &doc, const std::function<void()> &action) {
    const auto state = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object();
    };
    try {
        const QJsonObject before = state();
        const int depth = before.value(QStringLiteral("undo_depth")).toInt();
        action();
        if (depth > 0 && state().value(QStringLiteral("undo_depth")).toInt() > depth) {
            const QString label = before.value(QStringLiteral("undo")).toString();
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth - 1},
                                                            {QStringLiteral("label"), label.isEmpty() ? QStringLiteral("Change") : label}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        }
    } catch (const KernelError &) {
    }
}

// The feature made last: the one with the highest number (the timeline's last row is the newest only when the marker stands at its
// end - with a body as the work object a new feature is inserted where the marker stands).
static QString newest_feature_uid(const QJsonArray &features) {
    QString best;
    int best_number = -1;
    for (const QJsonValue &value : features) {
        const QString uid = value.toObject().value(QStringLiteral("uid")).toString();
        bool ok = false;
        const int number = uid.mid(1).toInt(&ok);
        if (ok && number > best_number) {
            best_number = number;
            best = uid;
        }
    }
    return best;
}

void NgShell::hoist_construction(Doc &doc, const QString &given, bool with_last_step) {
    if (with_last_step) {
        into_last_step(doc, [this, &doc, &given] { hoist_construction(doc, given, false); });
        return;
    }
    // An empty uid means the feature made last.
    try {
        const QJsonArray features = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                        .object().value(QStringLiteral("features")).toArray();
        const QString uid = !given.isEmpty() ? given : newest_feature_uid(features);
        if (uid.isEmpty()) {
            return;
        }
        QHash<QString, int> index;
        for (int i = 0; i < features.size(); ++i) {
            index.insert(features.at(i).toObject().value(QStringLiteral("uid")).toString(), i);
        }
        if (!index.contains(uid)) {
            return;
        }
        const QJsonObject feature = QJsonDocument::fromJson(QByteArray::fromStdString(
                                        doc.document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())))
                                        .object();
        if (!is_wire_element(feature.value(QStringLiteral("type")).toString())) {
            return;
        }
        // Just after the last feature it refers to; where a body it lies on (or anything else) stands against that, the first
        // place the kernel allows.
        const auto ask = [&doc](const QJsonObject &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        int earliest = 0;
        for (const QJsonValue &on : ask({{QStringLiteral("query"), QStringLiteral("feature_references")}, {QStringLiteral("def"), feature.value(QStringLiteral("def"))}})
                                        .value(QStringLiteral("features")).toArray()) {
            earliest = std::max(earliest, index.value(on.toString(), -1) + 1);
        }
        {
            // A body the element lies on may be moved (Translate, Symmetry ...) by a later feature: the element was picked where the
            // body stands then, so it goes after the last move of that body, not before it.
            QSet<QString> lies_on;
            static const QRegularExpression body_name(QStringLiteral("F[0-9]+[.]b[0-9]+"));
            const QString text = QString::fromUtf8(QJsonDocument(feature.value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact));
            for (auto match = body_name.globalMatch(text); match.hasNext();) {
                lies_on.insert(match.next().captured(0));
            }
            for (int i = 0; i < features.size() && !lies_on.isEmpty(); ++i) {
                const QJsonObject row = features.at(i).toObject();
                if (row.value(QStringLiteral("type")).toString() != QLatin1String("move") || row.value(QStringLiteral("uid")).toString() == uid) {
                    continue;
                }
                const QJsonObject moved = ask({{QStringLiteral("query"), QStringLiteral("feature")}, {QStringLiteral("uid"), row.value(QStringLiteral("uid"))}})
                                              .value(QStringLiteral("def")).toObject();
                for (const QJsonValue &body : moved.value(QStringLiteral("bodies")).toArray()) {
                    if (lies_on.contains(body.toString())) {
                        earliest = std::max(earliest, i + 1);
                    }
                }
            }
        }
        if (earliest > index.value(uid)) {
            // The element stands before a move of its body (the work object put it there): after the move.
            const int to = earliest - 1;
            if (ask({{QStringLiteral("query"), QStringLiteral("can_reorder")}, {QStringLiteral("uid"), uid}, {QStringLiteral("index"), to}})
                    .value(QStringLiteral("ok")).toBool(false)) {
                doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("reorder_feature")},
                                                                {QStringLiteral("uid"), uid}, {QStringLiteral("index"), to}})
                                          .toJson(QJsonDocument::Compact).toStdString());
            }
            return;
        }
        for (int to = earliest; to < index.value(uid); ++to) {
            if (ask({{QStringLiteral("query"), QStringLiteral("can_reorder")}, {QStringLiteral("uid"), uid}, {QStringLiteral("index"), to}})
                    .value(QStringLiteral("ok")).toBool(false)) {
                doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("reorder_feature")},
                                                                {QStringLiteral("uid"), uid}, {QStringLiteral("index"), to}})
                                          .toJson(QJsonDocument::Compact).toStdString());
                break;
            }
        }
    } catch (const KernelError &) {
    }
}

void NgShell::leave_geometrical_set(Doc &doc) {
    QJsonObject sets = geo_sets(doc);
    if (sets.value(QStringLiteral("active")).toString().isEmpty()) {
        return;
    }
    sets.insert(QStringLiteral("active"), QString());
    try {
        into_last_step(doc, [this, &doc, &sets] { write_geo_sets(doc, sets); });
    } catch (const KernelError &) {
    }
}

void NgShell::add_to_active_set(Doc &doc) {
    // The element just made (the last feature of the timeline) joins the active Geometrical Set. With a body as the work object no
    // set is active: wireframe and surfaces still go into one - the last set, a new one where the part has none - for no element
    // stands loose between the bodies and the sets; a sketch stays with its body.
    QJsonObject sets = geo_sets(doc);
    QString active = sets.value(QStringLiteral("active")).toString();
    try {
        const QJsonArray features = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                        .object().value(QStringLiteral("features")).toArray();
        if (features.isEmpty()) {
            return;
        }
        const QString uid = newest_feature_uid(features);
        if (uid.isEmpty()) {
            return;
        }
        if (active.isEmpty()) {
            const QJsonObject feature = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                            QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData()))).object();
            const QString type = feature.value(QStringLiteral("type")).toString();
            const bool surface = type == QLatin1String("curve_extrude") || type == QLatin1String("ruled_surface") || type == QLatin1String("curve_sweep") || type == QLatin1String("join") || type == QLatin1String("trim") || type == QLatin1String("fill") || type == QLatin1String("extrapolate") || type == QLatin1String("heal") || type == QLatin1String("blend")
                                 || (type == QLatin1String("split") && !bodies_of_feature(*doc.document, uid).isEmpty())
                                 || type == QLatin1String("curve_revolve") || type == QLatin1String("extract") || type == QLatin1String("offset_surface") || type == QLatin1String("multi_loft")
                                 || ((type == QLatin1String("extrude") || type == QLatin1String("revolve"))
                                     && feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("surface")).toBool(false));
            if (!surface && !is_wire_element(type)) {
                return;
            }
            QJsonArray held = sets.value(QStringLiteral("sets")).toArray();
            if (held.isEmpty()) {
                held.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("GS1")}, {QStringLiteral("name"), QStringLiteral("Geometry Folder.1")},
                                        {QStringLiteral("parent"), QStringLiteral("root")}, {QStringLiteral("members"), QJsonArray()}});
                sets.insert(QStringLiteral("sets"), held);
                sets.insert(QStringLiteral("counter"), 1);
            }
            active = held.last().toObject().value(QStringLiteral("id")).toString();   // not made the work object: the body stays that
        }
        QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
        for (int i = 0; i < list.size(); ++i) {
            QJsonObject set = list.at(i).toObject();
            if (set.value(QStringLiteral("id")).toString() == active) {
                QJsonArray members = set.value(QStringLiteral("members")).toArray();
                for (const QJsonValue &known : members) {
                    if (known.toString() == uid) {
                        return;   // already held
                    }
                }
                members.append(uid);
                set.insert(QStringLiteral("members"), members);
                list[i] = set;
            }
        }
        sets.insert(QStringLiteral("sets"), list);
        into_last_step(doc, [this, &doc, &sets] { write_geo_sets(doc, sets); });
    } catch (const KernelError &) {
    }
}

void NgShell::honor_toolbar_choices() {
    const QList<QToolBar *> bars = {standard_bar_, view_modeleta_bar_, axis_bar_, view_bar_, graphic_bar_, tools_bar_, part_bar_, common_bar_, geo_bar_};
    for (QToolBar *bar : bars) {
        if (bar != nullptr && !QSettings().value(QStringLiteral("toolbars/") + bar->objectName(), true).toBool()) {
            bar->setVisible(false);
        }
    }
}

void NgShell::add_modeleta_view_bar() {
    view_modeleta_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "View"), this);
    view_modeleta_bar_->setObjectName(QStringLiteral("modeleta_view_bar"));
    view_modeleta_bar_->setIconSize(QSize(24, 24));
    addToolBar(Qt::BottomToolBarArea, view_modeleta_bar_);
    const auto on_view = [this](auto &&use) {
        if (NgViewer *viewer = active_viewer()) {
            use(*viewer);
        }
    };
    const auto button = [this](QAction *action, const char *icon, const QString &tip) {
        action->setIcon(toolbar_icon(QString::fromLatin1(icon)));
        action->setToolTip(tip);
        view_modeleta_bar_->addAction(action);
        return action;
    };
    connect(button(new QAction(QCoreApplication::translate("cadcat", "Show all"), this), "modeleta_fit", QCoreApplication::translate("cadcat", "Show all")),
            &QAction::triggered, this, [on_view] { on_view([](NgViewer &v) { v.fit_all(); }); });
    const auto menu_button = [this](const char *icon, const QString &tip, QMenu *menu) {
        auto *tool = new QToolButton(view_modeleta_bar_);
        tool->setIcon(toolbar_icon(QString::fromLatin1(icon)));
        tool->setToolTip(tip);
        tool->setMenu(menu);
        tool->setPopupMode(QToolButton::InstantPopup);
        view_modeleta_bar_->addWidget(tool);
        return tool;
    };
    // View: the standard views and square to a face picked.
    auto *views = new QMenu(view_modeleta_bar_);
    const struct {
        const char *text;
        NgViewer::Direction direction;
    } named[] = {{QT_TR_NOOP("Front"), NgViewer::Direction::Front}, {QT_TR_NOOP("Back"), NgViewer::Direction::Back},
                 {QT_TR_NOOP("Left"), NgViewer::Direction::Left},   {QT_TR_NOOP("Right"), NgViewer::Direction::Right},
                 {QT_TR_NOOP("Top"), NgViewer::Direction::Top},     {QT_TR_NOOP("Bottom"), NgViewer::Direction::Bottom},
                 {QT_TR_NOOP("Isometric"), NgViewer::Direction::Iso}};
    for (const auto &item : named) {
        const NgViewer::Direction direction = item.direction;
        views->addAction(tr(item.text), this, [on_view, direction] { on_view([direction](NgViewer &v) { v.set_direction(direction); }); });
    }
    views->addSeparator();
    views->addAction(toolbar_icon(QStringLiteral("modeleta_normal")), QCoreApplication::translate("cadcat", "Square to the picked face"), this,
                     [this] { view_square_to_pick(); });
    menu_button("modeleta_views", QCoreApplication::translate("cadcat", "Views"), views);
    // Look: how the model is drawn.
    auto *looks = new QMenu(view_modeleta_bar_);
    const struct {
        const char *text;
        NgViewer::Style style;
    } styles[] = {{QT_TR_NOOP("Shaded"), NgViewer::Style::Shading}, {QT_TR_NOOP("Shaded with edges"), NgViewer::Style::HiddenLines},
                  {QT_TR_NOOP("Wireframe"), NgViewer::Style::Wireframe}};
    for (const auto &item : styles) {
        const NgViewer::Style style = item.style;
        looks->addAction(tr(item.text), this, [on_view, style] { on_view([style](NgViewer &v) { v.set_style(style); }); });
    }
    looks->addSeparator();
    QAction *perspective = looks->addAction(tr("Perspective"));
    perspective->setCheckable(true);
    connect(perspective, &QAction::toggled, this, [on_view](bool on) { on_view([on](NgViewer &v) { v.set_perspective(on); }); });
    menu_button("modeleta_look", QCoreApplication::translate("cadcat", "Look"), looks);
    connect(button(new QAction(QCoreApplication::translate("cadcat", "Appearance"), this), "modeleta_appearance",
                   QCoreApplication::translate("cadcat", "Appearance: opacity and color of faces, bodies and parts")),
            &QAction::triggered, this, [this] { open_appearance(); });
    view_modeleta_bar_->addSeparator();
    // Hide and the hidden elements: the same actions the menu and the keys use, with Modeleta's icons.
    hide_action_->setIcon(toolbar_icon(QStringLiteral("modeleta_hide")));
    hide_action_->setText(QCoreApplication::translate("cadcat", "Hide or show the picked elements"));
    view_modeleta_bar_->addAction(hide_action_);
    swap_action_->setIcon(toolbar_icon(QStringLiteral("modeleta_hidden")));
    swap_action_->setText(QCoreApplication::translate("cadcat", "Hidden elements"));
    view_modeleta_bar_->addAction(swap_action_);
}

void NgShell::view_square_to_pick() {
    NgViewer *viewer = active_viewer();
    if (viewer == nullptr) {
        return;
    }
    for (const TopoDS_Shape &shape : viewer->picked_shapes()) {
        if (shape.ShapeType() != TopAbs_FACE) {
            continue;
        }
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        if (surface.GetType() != GeomAbs_Plane) {
            continue;
        }
        gp_Dir normal = surface.Plane().Axis().Direction();
        if (shape.Orientation() == TopAbs_REVERSED) {
            normal.Reverse();
        }
        viewer->view_along(normal.X(), normal.Y(), normal.Z());
        return;
    }
    hint_->setText(QCoreApplication::translate("cadcat", "Pick a flat face first"));
}

void NgShell::add_modeleta_axis_bar() {
    axis_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Axis systems"), this);
    axis_bar_->setObjectName(QStringLiteral("modeleta_axis_bar"));
    axis_bar_->setIconSize(QSize(24, 24));
    addToolBar(Qt::BottomToolBarArea, axis_bar_);
    new_axis_action_ = axis_bar_->addAction(toolbar_icon(QStringLiteral("modeleta_axis_new")), QCoreApplication::translate("cadcat", "New axis system"));
    new_axis_action_->setToolTip(QCoreApplication::translate("cadcat", "New axis system: at a point, along edges, axes or faces (in a part's window)"));
    connect(new_axis_action_, &QAction::triggered, this, [this] { insert_axis_system(); });
    frames_action_toggle_ = axis_bar_->addAction(toolbar_icon(QStringLiteral("modeleta_axis_show")), QCoreApplication::translate("cadcat", "Show axis systems"));
    frames_action_toggle_->setCheckable(true);
    frames_action_toggle_->setChecked(true);
    frames_action_toggle_->setToolTip(QCoreApplication::translate("cadcat", "Axis systems shown in the view"));
    connect(frames_action_toggle_, &QAction::toggled, this, [this](bool shown) {
        for (Doc *doc : docs_) {
            if (doc->viewer != nullptr) {
                doc->viewer->set_frames_shown(shown);
            }
        }
    });
}

void NgShell::refresh_from_part_windows(Doc &assembly) {
    bool parts = false;
    for (Doc *other : docs_) {
        if (other == &assembly || other->document == nullptr || other->document->is_product()) {
            continue;
        }
        const QString path = QString::fromStdString(other->document->path());
        parts = parts || !path.isEmpty();
        if (in_session(path) && other->document->modified()) {
            try {
                save_part_state(*other, path);
                other->document->save_as(path.toStdString());
                mark_session_edited(path);
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
        }
    }
    if (!parts) {
        return;
    }
    try {
        assembly.document->command(R"({"cmd":"update_link"})");
    } catch (const KernelError &) {
    }
    refresh_document(assembly, false);
}

bool NgShell::limit_menu(QMenu *menu) {
    // The View and Window menus are wholly of viewing; the drawing submenu wholly of drawings.
    QStringList live = {tr("&Import..."), tr("E&xport..."), tr("Save &as..."), tr("Save A&ll"), tr("Save Mana&gement..."), tr("E&xit"), tr("&Drawing"), tr("&Options..."),
                        tr("&Assembly"), tr("Insert &Part..."), tr("&Ground / Release"), tr("Rigid Grou&p"), tr("&Interference Check..."), tr("Degrees of &freedom..."), tr("&Coincidence..."), tr("Co&ntact..."), tr("&Offset..."), tr("An&gle..."), tr("&Delete\tDel"), tr("&Measure"), tr("Measure &Inertia..."), tr("Measure I&nertia..."), tr("&Axis System..."), tr("Sketch"), tr("Extrude"), tr("Extruded Cut"), tr("Revolve"), tr("Revolved Cut"), tr("Plane"), tr("Axis"), tr("Hole"),
                        tr("Edge Fillet..."), tr("Variable Radius Fillet..."), tr("Chordal Fillet..."), tr("Chamfer..."),
                        tr("Mirror..."), tr("Rectangular Pattern..."), tr("Circular Pattern..."),
                        tr("Draft Angle..."), tr("Shell..."),
                        tr("&Body"), tr("Add..."), tr("Remove..."), tr("Intersect..."), tr("Split..."),
                        tr("&Copy"), tr("&Paste"), tr("Paste &Special..."),
                        tr("&Update"), tr("Lin&ks..."), tr("Check &Geometry..."), tr("Healing..."), tr("Join..."), tr("Solid from Surfaces..."),
                        tr("&Point..."), tr("&Line..."), tr("Pol&yline..."), tr("&Circle..."), tr("&Spline..."), tr("&Helix..."), tr("Spi&ral..."), tr("Pro&jection..."), tr("&Intersection..."), tr("&Boundary..."), tr("E&xtract..."), tr("Extruded S&urface..."), tr("Revol&ved Surface..."), tr("&Fill..."), tr("&Join..."), tr("S&plit..."), tr("&Trim...")};
    bool any = false;
    for (QAction *action : menu->actions()) {
        if (action->isSeparator()) {
            continue;
        }
        const bool kept = action == new_action_ || action == open_action_ || action == save_action_ || action == undo_action_ || action == redo_action_
                          || std::find(recent_actions_.begin(), recent_actions_.end(), action) != recent_actions_.end()
                          || (drawing_menu_ != nullptr && action == drawing_menu_->menuAction())
                          || live.contains(action->text());
        if (action->menu() != nullptr && !(drawing_menu_ != nullptr && action->menu() == drawing_menu_)) {
            const bool inside = limit_menu(action->menu());
            action->setEnabled(inside);
            any = any || inside;
        } else if (!kept) {
            action->setEnabled(false);
        } else {
            any = true;   // whether it is enabled now is for the program's own state (nothing to undo ...)
        }
    }
    return any;
}

void NgShell::apply_version_limits() {
    for (QAction *top : menuBar()->actions()) {
        QMenu *menu = top->menu();
        if (menu == nullptr || menu == view_menu_ || menu == window_menu_ || menu == app_tools_menu_ || menu == help_menu_) {
            continue;
        }
        limit_menu(menu);
        if (!menu->property("modeleta_limited").toBool()) {
            menu->setProperty("modeleta_limited", true);
            connect(menu, &QMenu::aboutToShow, this, [this, menu] { limit_menu(menu); });
        }
    }
}

void NgShell::retire_bar(QToolBar *bar) {
    // No room, so nothing shows whatever the environment asks of it; not offered in the bars' menu either.
    bar->setMaximumSize(0, 0);
    bar->setMovable(false);
    bar->toggleViewAction()->setVisible(false);
}

void NgShell::update_part_bar() {
    if (part_bar_ == nullptr) {
        return;
    }
    Doc *doc = active_doc();
    const bool part = doc != nullptr && !doc->document->is_product();
    // In a sketch the bars of solids and of surfaces are put away: their icons look like the sketcher's own.
    const bool sketching = part && doc->sketcher != nullptr && doc->sketcher->active();
    if (assembly_bar_ != nullptr) {
        assembly_bar_->setVisible(doc != nullptr && doc->document->is_product());
    }
    if (geo_bar_ != nullptr) {
        geo_bar_->setVisible(part && !sketching);
    }
    part_bar_->setVisible(part && !sketching);
    if (common_bar_ != nullptr) {
        common_bar_->setVisible(part && !sketching);
    }
    if (tools_bar_ != nullptr) {
        tools_bar_->setVisible(doc != nullptr);   // common to every environment (the measure icons will join it)
        bool out_of_date = false;   // a source that changed after the copy was made or synchronized
        for (int at = 0; part && !out_of_date && at < doc->ext_links.size(); ++at) {
            out_of_date = link_state(*doc, doc->ext_links.at(at)) == QLatin1String("extstale");
        }
        // An assembly's Update goes through all its parts (it says when every link is up to date), as the classic one does.
        if (doc != nullptr && doc->document->is_product() && doc->context == nullptr) {
            out_of_date = true;
        }
        update_action_->setEnabled(out_of_date);
    }
    if (!part) {
        return;
    }
    // What can be used now: a sketch no feature uses is what a Pad or a Pocket raises, a body is what a Pocket cuts.
    bool unused_sketch = false;
    bool has_body = false;
    try {
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                         R"({"query":"timeline"})"))).object();
        QSet<QString> used;
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            for (const QJsonValue &s : value.toObject().value(QStringLiteral("sketches")).toArray()) {
                used.insert(s.toString());
            }
        }
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("type")).toString() == QLatin1String("sketch")
                && !used.contains(row.value(QStringLiteral("uid")).toString())) {
                unused_sketch = true;
            }
        }
        has_body = !bodies_of(QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                 R"({"query":"bodies"})")))).isEmpty();
    } catch (const KernelError &) {
    }
    bar_sketch_->setEnabled(!sketching);
    bar_body_->setEnabled(!sketching);
    bar_pad_->setEnabled(!sketching && unused_sketch);
    bar_pocket_->setEnabled(!sketching && unused_sketch && has_body);
    bar_shaft_->setEnabled(!sketching && unused_sketch);
    bar_groove_->setEnabled(!sketching && unused_sketch && has_body);
    bar_rib_->setEnabled(!sketching && unused_sketch);
    bar_slot_->setEnabled(!sketching && unused_sketch && has_body);
    bar_hole_->setEnabled(!sketching && has_body);
    for (QAction *curve : {bar_point_, bar_line_, bar_circle_, bar_spline_, bar_helix_, bar_projection_, bar_intersect_, bar_boundary_, bar_surface_extrude_, bar_surface_revolve_, bar_fill_}) {
        if (curve != nullptr) {
            curve->setEnabled(!sketching);
        }
    }
    if (bar_plane_ != nullptr) {
        bar_plane_->setEnabled(!sketching);
    }
    if (bar_axis_ != nullptr) {
        bar_axis_->setEnabled(!sketching && has_body);
    }
    bar_fillet_->setEnabled(!sketching && has_body);
    bar_chamfer_->setEnabled(!sketching && has_body);
    bar_mirror_->setEnabled(!sketching && has_body);
    bar_pattern_->setEnabled(!sketching && has_body);
    bar_draft_->setEnabled(!sketching && has_body);
    bar_shell_->setEnabled(!sketching && has_body);
    bar_thickness_->setEnabled(!sketching && has_body);
    bar_move_face_->setEnabled(!sketching && has_body);
    bar_remove_face_->setEnabled(!sketching && has_body);
    bar_boolean_->setEnabled(!sketching && has_body);
    bar_split_->setEnabled(!sketching && has_body);
    bar_trim_->setEnabled(!sketching);   // curves alone can be trimmed too
    bar_solid_->setEnabled(!sketching);
}

void NgShell::apply_icon_size() {
    // Toolbar icons are drawn on a 24 grid: 16, 20 (a fifth smaller than the old 24) and 24 pixels.
    // The tree's icons follow at 12, 14 and 16.
    static constexpr int kToolbar[3] = {16, 20, 24};
    static constexpr int kTree[3] = {12, 14, 16};
    if (standard_bar_ != nullptr) {
        standard_bar_->setIconSize(QSize(kToolbar[icon_level_], kToolbar[icon_level_]));
    }
    if (view_bar_ != nullptr) {
        view_bar_->setIconSize(QSize(kToolbar[icon_level_], kToolbar[icon_level_]));
    }
    for (QToolBar *bar : {part_bar_, common_bar_, sketcher_bar_, geo_bar_, tools_bar_, assembly_bar_, view_modeleta_bar_, axis_bar_, measure_bar_,
                          drawing_bar_, drawing_frame_bar_}) {
        if (bar != nullptr) {
            bar->setIconSize(QSize(kToolbar[icon_level_], kToolbar[icon_level_]));
        }
    }
    for (Doc *doc : docs_) {
        if (doc->tree != nullptr) {
            doc->tree->set_icon_size(kTree[icon_level_]);
        }
    }
}

void NgShell::add_view_actions() {
    // The View menu the way classic CAD lays it out over an open part; the
    // named directions live on the toolbar, as they do there. Every
    // entry that touches a window takes the one that has the focus.
    auto *view_menu = menuBar()->addMenu(tr("&View"));
    view_menu_ = view_menu;
    view_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "View"), this);
    retire_bar(view_bar_);
    addToolBar(Qt::BottomToolBarArea, view_bar_);
    // Modeleta's own bar at the bottom, where the measuring icon stood (the classic layout, docs/PROHLIZEC.md);
    // its icons come back one by one.
    measure_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Measure"), this);
    measure_bar_->setObjectName(QStringLiteral("modeleta_measure_bar"));
    measure_bar_->setIconSize(QSize(24, 24));
    addToolBar(Qt::BottomToolBarArea, measure_bar_);
    {
        QAction *measure = measure_bar_->addAction(toolbar_icon(QStringLiteral("modeleta_measure")), QCoreApplication::translate("cadcat", "Measure"));
        measure->setToolTip(QCoreApplication::translate("cadcat", "Measure: pick faces, edges or points; one is measured on its own, two against each other (M)"));
        connect(measure, &QAction::triggered, this, [this] { open_measure(); });
        QAction *section = measure_bar_->addAction(toolbar_icon(QStringLiteral("modeleta_section")), QCoreApplication::translate("cadcat", "Section Analysis"));
        section->setToolTip(QCoreApplication::translate("cadcat", "Section Analysis: cut the view at a plane and read the cross section"));
        connect(section, &QAction::triggered, this, [this] { open_section(); });
        QAction *chat = measure_bar_->addAction(QStringLiteral("AI"));
        chat->setToolTip(QCoreApplication::translate("cadcat", "AI chat") + QStringLiteral(" (Ctrl+Shift+L)"));
        connect(chat, &QAction::triggered, this, [this] { open_chat(); });
        view_menu->addAction(QCoreApplication::translate("cadcat", "AI chat"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L), this, [this] { open_chat(); });
    }
    view_bar_->setObjectName(QStringLiteral("ViewBar"));
    // The classic toolbars stand at the bottom of the window and can be pulled off and moved freely.
    view_bar_->setMovable(true);
    view_bar_->setFloatable(true);
    view_bar_->setAllowedAreas(Qt::AllToolBarAreas);
    view_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    view_bar_->setIconSize(QSize(24, 24));

    auto *toolbars = view_menu->addMenu(tr("&Toolbars"));
    // Every toolbar the program has, as classic CAD lists them (the ones made later - the Sketcher's - join when the menu opens).
    connect(toolbars, &QMenu::aboutToShow, this, [this, toolbars] {
        toolbars->clear();
        const QList<QToolBar *> bars = {standard_bar_, view_modeleta_bar_, axis_bar_, measure_bar_, view_bar_, graphic_bar_, tools_bar_, part_bar_, common_bar_, geo_bar_, sketcher_bar_};
        for (QToolBar *bar : bars) {
            if (bar == nullptr) {
                continue;
            }
            QAction *action = bar->toggleViewAction();
            action->setText(bar->windowTitle());
            toolbars->addAction(action);
            if (!toolbar_choice_connected_.contains(bar)) {
                toolbar_choice_connected_.insert(bar);
                // only the person's own click counts as a choice: a window changing the bars shows and hides them too
                connect(action, &QAction::triggered, this, [bar](bool shown) {
                    QSettings().setValue(QStringLiteral("toolbars/") + bar->objectName(), shown);
                });
            }
        }
    });

    // The size of the icons - the toolbars' and the tree's - three steps, medium by default.
    {
        QSettings stored;
        icon_level_ = qBound(0, stored.value(QStringLiteral("window/iconSize"), 1).toInt(), 2);
    }
    auto *sizes = view_menu->addMenu(tr("&Icon Size"));
    auto *size_group = new QActionGroup(sizes);
    const char *size_names[] = {QT_TRANSLATE_NOOP("cadcat", "&Small"), QT_TRANSLATE_NOOP("cadcat", "&Medium"), QT_TRANSLATE_NOOP("cadcat", "&Large")};
    for (int level = 0; level < 3; ++level) {
        QAction *action = sizes->addAction(QCoreApplication::translate("cadcat", size_names[level]));
        action->setCheckable(true);
        action->setChecked(level == icon_level_);
        size_group->addAction(action);
        connect(action, &QAction::triggered, this, [this, level] {
            icon_level_ = level;
            QSettings stored;
            stored.setValue(QStringLiteral("window/iconSize"), level);
            apply_icon_size();
            if (ribbon_ != nullptr) {
                ribbon_->apply();   // the ribbon's buttons take the step too
            }
        });
    }
    apply_icon_size();
    view_menu->addAction(tr("Commands List..."))->setEnabled(false);  // P1
    {
        auto *find = view_menu->addAction(QCoreApplication::translate("cadcat", "Find Command..."));
        find->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
        find->setShortcutContext(Qt::WindowShortcut);
        connect(find, &QAction::triggered, this, [this] { ng_open_command_search(this); });
    }
    view_menu->addSeparator();

    geometry_action_ = new QAction(QCoreApplication::translate("cadcat", "&Geometry"), view_menu);
    geometry_action_->setCheckable(true);
    geometry_action_->setChecked(true);
    connect(geometry_action_, &QAction::toggled, this, [this](bool on) {
        if (NgViewer *viewer = active_viewer()) {
            viewer->setVisible(on);
        }
    });
    view_menu->addAction(geometry_action_);

    // Specifications (F3) hides or shows the focused window's own
    // specification tree (P1); the state belongs to the window, so
    // switching windows shows the switch as that window has it.
    specs_action_ = new QAction(QCoreApplication::translate("cadcat", "S&pecifications"), view_menu);
    specs_action_->setShortcut(QKeySequence(QStringLiteral("F3")));
    specs_action_->setCheckable(true);
    specs_action_->setChecked(true);
    connect(specs_action_, &QAction::toggled, this, [this](bool on) {
        if (Doc *doc = active_doc()) {
            doc->tree->setVisible(on);
        }
    });
    specs_action_->setEnabled(false);   // until a document window has the focus
    view_menu->addAction(specs_action_);

    view_menu->addAction(tr("&Sub-Trees"))->setEnabled(false);  // waits for sub-assemblies (P3)
    view_menu->addSeparator();

    compass_action_ = new QAction(QCoreApplication::translate("cadcat", "&Compass"), view_menu);
    compass_action_->setCheckable(true);
    compass_action_->setChecked(true);
    connect(compass_action_, &QAction::toggled, this, [this](bool on) {
        if (NgViewer *viewer = active_viewer()) {
            viewer->set_compass(on);
        }
    });
    view_menu->addAction(compass_action_);
    {
        // Every plane, the wireframe or the surfaces of the picture at once; not remembered for the next start.
        auto *kinds = view_menu->addMenu(QCoreApplication::translate("cadcat", "Show / Hide"));
        const std::pair<const char *, int> entries[] = {{QT_TRANSLATE_NOOP("cadcat", "Origin Planes"), NgViewer::HideOriginPlanes},
                                                        {QT_TRANSLATE_NOOP("cadcat", "Planes"), NgViewer::HidePlanes},
                                                        {QT_TRANSLATE_NOOP("cadcat", "Wireframe Geometry"), NgViewer::HideWireframe},
                                                        {QT_TRANSLATE_NOOP("cadcat", "Surface Geometry"), NgViewer::HideSurfaces},
                                                        {QT_TRANSLATE_NOOP("cadcat", "Constraint Marks"), NgViewer::HideConstraintMarks}};
        for (const auto &[text, kind] : entries) {
            QAction *action = kinds->addAction(QCoreApplication::translate("cadcat", text));
            action->setCheckable(true);
            action->setChecked(true);
            if (kind == NgViewer::HideConstraintMarks) {
                // also a button of the assembly's bar, put there when the bar is built
                action->setObjectName(QStringLiteral("ShowConstraintMarks"));
                action->setIcon(toolbar_icon(QStringLiteral("asm_marks")));
            }
            connect(action, &QAction::toggled, this, [this, kind](bool shown) {
                hidden_kinds_ = shown ? hidden_kinds_ & ~kind : hidden_kinds_ | kind;
                for (Doc *doc : docs_) {
                    if (doc->viewer != nullptr) {
                        doc->viewer->set_hidden_kinds(hidden_kinds_);
                        rebuild_tree(*doc);
                    }
                }
            });
        }
    }
    view_menu->addAction(tr("Res&et Compass"), this, [this] {
        if (NgViewer *viewer = active_viewer()) {
            viewer->reset_compass();
        }
    });
    view_menu->addSeparator();

    // The classic View > Tree Expansion (there are no F7 / F8 in classic CAD). The tree of the focused window.
    auto *expansion = view_menu->addMenu(tr("&Tree Expansion"));
    const auto expansion_item = [this, expansion](const QString &text, auto &&use) {
        QAction *action = expansion->addAction(text);
        action->setEnabled(false);   // until a window with a tree has the focus
        connect(action, &QAction::triggered, this, [this, use] {
            if (Doc *doc = active_doc()) {
                use(*doc->tree);
            }
        });
        tree_expansion_actions_.append(action);
    };
    expansion_item(QCoreApplication::translate("cadcat", "Expand &First Level"), [](NgTreeOverlay &t) { t.expand_to_depth(1); });
    expansion_item(QCoreApplication::translate("cadcat", "Expand &Second Level"), [](NgTreeOverlay &t) { t.expand_to_depth(2); });
    expansion_item(QCoreApplication::translate("cadcat", "Expand &All"), [](NgTreeOverlay &t) { t.expand_all(); });
    expansion_item(QCoreApplication::translate("cadcat", "Expand &Selection"), [](NgTreeOverlay &t) { t.expand_selection(); });
    expansion_item(QCoreApplication::translate("cadcat", "&Collapse All"), [](NgTreeOverlay &t) { t.collapse_all(); });

    view_menu
        ->addAction(tr("S&pecifications Overview"),
                    QKeySequence(QStringLiteral("Shift+F2")))
        ->setEnabled(false);  // P1
    view_menu->addAction(tr("&Geometry Overview"))->setEnabled(false);  // P1
    view_menu->addSeparator();

    view_menu
        ->addAction(tr("&Fit All In"), QKeySequence(QStringLiteral("Shift+F")),
                    this, [this] {
                        if (NgViewer *viewer = active_viewer()) {
                            viewer->fit_all();
                        }
                    });

    // The left button tools: one of them holds the button at a time,
    // Esc gives it back (the viewer says so with tool_done).
    const struct {
        const char *text;
        NgViewer::Tool tool;
    } tools[] = {{"Zoom &Area", NgViewer::Tool::ZoomArea},
                 {"Zoom &In Out", NgViewer::Tool::ZoomInOut},
                 {"&Pan", NgViewer::Tool::Pan},
                 {"&Rotate", NgViewer::Tool::Rotate}};
    for (const auto &item : tools) {
        const NgViewer::Tool tool = item.tool;
        QAction *action = view_menu->addAction(QString::fromUtf8(item.text));
        action->setCheckable(true);
        connect(action, &QAction::toggled, this, [this, tool, action](bool on) {
            for (QAction *other : tool_actions_) {
                if (other != action) {
                    other->setChecked(false);
                }
            }
            if (NgViewer *viewer = active_viewer()) {
                viewer->set_tool(on ? tool : NgViewer::Tool::Navigate);
            }
        });
        tool_actions_.push_back(action);
    }
    view_menu->addAction(tr("&Modify"))->setEnabled(false);  // P2
    view_menu->addSeparator();

    // Render Style: the classic three, Shading the view opens with.
    auto *render = view_menu->addMenu(tr("&Render Style"));
    auto *render_group = new QActionGroup(render);
    const struct {
        const char *text;
        NgViewer::Style style;
    } styles[] = {{"Hi&dden Lines", NgViewer::Style::HiddenLines},
                  {"&Wireframe", NgViewer::Style::Wireframe},
                  {"&Shading", NgViewer::Style::Shading}};
    for (const auto &item : styles) {
        const NgViewer::Style style = item.style;
        QAction *action = render->addAction(QString::fromUtf8(item.text));
        action->setCheckable(true);
        action->setChecked(style == NgViewer::Style::HiddenLines);
        render_group->addAction(action);
        connect(action, &QAction::triggered, this, [this, style] {
            if (NgViewer *viewer = active_viewer()) {
                viewer->set_style(style);
            }
        });
    }

    auto *navigation = view_menu->addMenu(tr("&Navigation Mode"));
    auto *six_dof = navigation->addAction(tr("&3D 6-DOF"));
    six_dof->setCheckable(true);
    six_dof->setChecked(true);   // the one navigation this view knows
    for (const char *stub : {"&Flythrough", "&6-DOF MSP", "Tou&ch"}) {
        navigation->addAction(QString::fromUtf8(stub))->setEnabled(false);
    }
    view_menu->addSeparator();

    auto *hide_show = view_menu->addMenu(tr("&Hide/Show"));
    hide_show->addAction(tr("&Hide"), this, [this] {
        if (Doc *doc = active_doc()) {
            hide_selected(*doc);
        }
    });
    hide_show->addAction(tr("Show &All"), this, [this] {
        if (Doc *doc = active_doc()) {
            show_all(*doc);
        }
    });

    view_menu->addAction(tr("F&ull Screen"), QKeySequence(Qt::Key_F11), this,
                         [this] { setWindowState(windowState() ^ Qt::WindowFullScreen); });

    // The View toolbar the way classic CAD lays it out: navigation first, then the standard views and
    // the look of the picture. Pan and Rotate are the same left button tools the View menu has
    // (one holds the button at a time); the standard views and the render styles are drop-downs.
    const auto on_view = [this](auto &&use) {
        if (NgViewer *viewer = active_viewer()) {
            use(*viewer);
        }
    };
    const auto bar_action = [this](const char *key, const QString &tip) {
        auto *action = new QAction(tip, this);
        action->setIcon(toolbar_icon(QString::fromLatin1(key)));
        action->setToolTip(tip);
        view_bar_->addAction(action);
        return action;
    };
    connect(bar_action("fit", QCoreApplication::translate("cadcat", "Fit All In")), &QAction::triggered, this,
            [on_view] { on_view([](NgViewer &v) { v.fit_all(); }); });
    connect(bar_action("zoom_in", QCoreApplication::translate("cadcat", "Zoom In")), &QAction::triggered, this,
            [on_view] { on_view([](NgViewer &v) { v.zoom_step(1.25); }); });
    connect(bar_action("zoom_out", QCoreApplication::translate("cadcat", "Zoom Out")), &QAction::triggered, this,
            [on_view] { on_view([](NgViewer &v) { v.zoom_step(0.8); }); });
    bar_action("normal", QCoreApplication::translate("cadcat", "Normal View (needs a selected plane)"))->setEnabled(false);
    view_bar_->addSeparator();
    bar_action("multiview", QCoreApplication::translate("cadcat", "Create Multi-View"))->setEnabled(false);

    // A drop-down button: the icon, a small arrow, the menu under it.
    const auto drop_down = [this](const char *key, const QString &tip, QMenu *menu) {
        auto *button = new QToolButton(view_bar_);
        button->setIcon(toolbar_icon(QString::fromLatin1(key)));
        button->setToolTip(tip);
        button->setMenu(menu);
        button->setPopupMode(QToolButton::MenuButtonPopup);
        view_bar_->addWidget(button);
        return button;
    };
    auto *directions = new QMenu(view_bar_);
    const struct {
        const char *text;
        NgViewer::Direction direction;
    } named[] = {{"Isometric View", NgViewer::Direction::Iso},
                 {"Front View", NgViewer::Direction::Front},
                 {"Back View", NgViewer::Direction::Back},
                 {"Left View", NgViewer::Direction::Left},
                 {"Right View", NgViewer::Direction::Right},
                 {"Top View", NgViewer::Direction::Top},
                 {"Bottom View", NgViewer::Direction::Bottom}};
    for (const auto &item : named) {
        const NgViewer::Direction direction = item.direction;
        directions->addAction(QString::fromUtf8(item.text), this, [on_view, direction] {
            on_view([direction](NgViewer &v) { v.set_direction(direction); });
        });
    }
    QToolButton *iso = drop_down("iso", QCoreApplication::translate("cadcat", "Isometric View"), directions);
    connect(iso, &QToolButton::clicked, this, [on_view] {
        on_view([](NgViewer &v) { v.set_direction(NgViewer::Direction::Iso); });
    });

    auto *modes = new QMenu(view_bar_);
    const struct {
        const char *text;
        NgViewer::Style style;
    } modes_table[] = {{"Shading", NgViewer::Style::Shading},
                       {"Shading with Edges", NgViewer::Style::HiddenLines},
                       {"Wireframe", NgViewer::Style::Wireframe}};
    for (const auto &item : modes_table) {
        const NgViewer::Style style = item.style;
        modes->addAction(QString::fromUtf8(item.text), this, [on_view, style] {
            on_view([style](NgViewer &v) { v.set_style(style); });
        });
    }
    modes->addSeparator();
    auto *perspective = modes->addAction(tr("Perspective"));
    perspective->setCheckable(true);
    connect(perspective, &QAction::toggled, this,
            [on_view](bool on) { on_view([on](NgViewer &v) { v.set_perspective(on); }); });
    QToolButton *mode_button = drop_down("viewmode", QCoreApplication::translate("cadcat", "View Mode"), modes);
    connect(mode_button, &QToolButton::clicked, this, [on_view] {
        on_view([](NgViewer &v) { v.set_style(NgViewer::Style::HiddenLines); });
    });

    view_bar_->addSeparator();
    hide_action_ = bar_action("hide", QCoreApplication::translate("cadcat", "Hide/Show: the picked elements go to the hidden space, or (in the swapped space) come back"));
    hide_action_->setEnabled(false);
    connect(hide_action_, &QAction::triggered, this, [this] { hide_show_pressed(); });   // the icon is Space
    swap_action_ = bar_action("swap", QCoreApplication::translate("cadcat", "Swap visible space: show the hidden elements instead of the visible ones"));
    swap_action_->setCheckable(true);
    swap_action_->setEnabled(false);
    connect(swap_action_, &QAction::triggered, this, [this](bool on) {
        if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
            drawing->content->set_swapped(on);
        } else if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
            doc->swapped = on;
            doc->viewer->set_hidden_space(on);
            if (doc->tree != nullptr) {
                doc->tree->set_dark_ink(on);
            }
            refresh_document(*doc, false);
            hint_->setText(on ? QCoreApplication::translate("cadcat", "The hidden space: pick an element and press Hide/Show to bring it back") : QString());
        }
    });
}

void NgShell::add_window_actions() {
    // The Window menu: the arrangements classic CAD offers and, at the
    // bottom, the list of the open documents rebuilt every time the
    // menu opens.
    window_menu_ = menuBar()->addMenu(tr("&Window"));
    window_menu_->addAction(tr("&Cascade"), mdi_, &QMdiArea::cascadeSubWindows);
    window_menu_->addAction(tr("&Tile"), mdi_, &QMdiArea::tileSubWindows);
    window_menu_->addAction(tr("Tile &Side by Side"), this,
                            [this] { tile_side_by_side(); });
    window_menu_->addSeparator();
    connect(window_menu_, &QMenu::aboutToShow, this, &NgShell::update_window_menu);
}

void NgShell::tile_side_by_side() {
    // The two parts next to each other, the picture the user asks for:
    // every window back from maximized, then the viewport cut into as
    // many columns as there are windows.
    const auto windows = mdi_->subWindowList();
    if (windows.isEmpty()) {
        return;
    }
    for (QMdiSubWindow *window : windows) {
        if (window->isHidden()) {
            continue;
        }
        window->showNormal();
    }
    const QRect area = mdi_->viewport()->rect();
    const int column = area.width() / windows.size();
    for (int index = 0; index < windows.size(); ++index) {
        const int left = index * column;
        const int width = index + 1 == windows.size() ? area.width() - left : column;
        windows[index]->setGeometry(QRect(left, 0, width, area.height()));
    }
}

void NgShell::update_window_menu() {
    // The menu's tail: one line per open document, the focused one
    // checked, clicking it raises its window.
    for (QAction *action : window_list_actions_) {
        window_menu_->removeAction(action);
        delete action;
    }
    window_list_actions_.clear();

    const auto windows = mdi_->subWindowList();
    for (QMdiSubWindow *window : windows) {
        if (window->isHidden()) {
            continue;   // the model behind a drawing file
        }
        QAction *action = window_menu_->addAction(window->windowTitle());
        action->setCheckable(true);
        action->setChecked(window == mdi_->activeSubWindow());
        connect(action, &QAction::triggered, this, [this, window] {
            mdi_->setActiveSubWindow(window);
        });
        window_list_actions_.push_back(action);
    }
}

NgShell::Doc *NgShell::active_doc() const {
    QMdiSubWindow *window = mdi_->activeSubWindow();
    if (window == nullptr) {
        return nullptr;
    }
    for (Doc *doc : docs_) {
        if (doc->window == window) {
            return doc;
        }
    }
    return nullptr;
}

NgViewer *NgShell::active_viewer() const {
    const Doc *doc = active_doc();
    return doc == nullptr ? nullptr : doc->viewer;
}

void NgShell::show_start_page(bool on) {
    central_->setCurrentWidget(on ? start_page_ : mdi_);
    if (on) {
        rebuild_start_page();
    }
}

NgShell::~NgShell() {
    if (mdi_ != nullptr) {
        mdi_->disconnect(this);   // the windows go one by one while the shell is torn down: nothing answers them
    }
}

void NgShell::on_activation(QMdiSubWindow *window) {
    if (Doc *now = active_doc(); insert_dock_ != nullptr && (now == nullptr || now->viewer != insert_viewer_)) {
        close_insert();   // another document is in front
    }
    if (Doc *now = active_doc(); constraint_dock_ != nullptr && (now == nullptr || now->viewer != constraint_viewer_)) {
        close_constraint();
    }
    if (Doc *now = active_doc(); form_dock_ != nullptr && form_dock_->isVisible() && now != form_doc_) {
        close_form();
    }
    if (Doc *now = active_doc(); hole_ != nullptr && now != hole_doc()) {
        close_hole();
    }
    if (Doc *now = active_doc(); dress_ != nullptr && now != dress_doc()) {
        close_dress();
    }
    if (Doc *now = active_doc(); revolve_doc_ != nullptr && now != revolve_doc_) {
        close_revolve();
    }
    if (Doc *now = active_doc(); extrude_doc_ != nullptr && now != extrude_doc_) {
        close_extrude();
    }
    Q_UNUSED(window);
    NgViewer *viewer = active_viewer();

    // The View menu speaks of the focused window only: its compass and
    // geometry decide what the entries show, its tools start fresh.
    geometry_action_->blockSignals(true);
    geometry_action_->setChecked(viewer == nullptr || viewer->isVisible());
    geometry_action_->blockSignals(false);
    compass_action_->blockSignals(true);
    compass_action_->setChecked(viewer == nullptr || viewer->compass());
    compass_action_->blockSignals(false);
    uncheck_tools();
    show_document_name();
    update_graphic_bar();
    update_titles();   // a drawing coming to the front says whether its model was saved meanwhile
    if (const DrawingWindow *drawing = active_drawing(); drawing != nullptr && drawing->owner->document->model_stale()) {
        hint_->setText(QCoreApplication::translate("cadcat", "The model was changed: Update reads it again."));
    }
    if (Doc *shown = active_doc(); shown != nullptr && shown->document->is_product() && shown->context == nullptr) {
        refresh_from_part_windows(*shown);
    }
    if (new_axis_action_ != nullptr) {
        new_axis_action_->setEnabled(active_doc() != nullptr && !active_doc()->document->is_product());
    }
    if (viewer != nullptr && frames_action_toggle_ != nullptr) {
        viewer->set_frames_shown(frames_action_toggle_->isChecked());
    }
    measure_rebind();
    if (Doc *shown = active_doc(); shown != nullptr && shown->context != nullptr) {
        refresh_context(*shown);   // the assembly may have moved while the part was away
        rebuild_tree(*shown);
    }
    if (Doc *shown = active_doc(); shown != nullptr && !shown->document->is_product() && !shown->ext_links.isEmpty()) {
        auto_synchronize(*shown);
        rebuild_tree(*shown);   // a source changed in the window left behind shows as an out-of-date copy
    }
    activate_workbench(active_doc());
    update_drawing_bar();
    if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
        cancel_orientation();   // back on the sheet without picking: the wish for a direction is dropped
        drawing->content->refresh();   // the model may have changed while its sheet was away
    }
    update_undo_state(working_doc());

    // Every document window wears its own tree. The layer is a window of its own, so it is cut to the part of its
    // view no other document window covers - which changes with the window brought forward.
    for (Doc *doc : docs_) {
        if (doc->tree != nullptr) {
            doc->tree->relayout();
        }
    }
}

void NgShell::uncheck_tools() {
    for (QAction *action : tool_actions_) {
        action->setChecked(false);
    }
}

void NgShell::place_tree(Doc &doc) {
    // The tree is a drawing layer over the view (NgTreeOverlay): the
    // layer sits its own window on the view's face, lays out its rows
    // and cuts its window to the painted strips, so the model goes on
    // behind it and a click begun between the strips lands on the view.
    // Whatever reshapes the face, the shell asks the layer to settle on
    // it again.
    doc.tree->relayout();
}

bool NgShell::eventFilter(QObject *watched, QEvent *event) {
    // The tree floats on the view's face: whatever reshapes that face,
    // the card keeps its ground on it.
    if (event->type() == QEvent::Close && !closing_all_) {
        // A drawing file is its drawings: closing the last of them asks to save the file.
        for (const DrawingWindow &drawing : drawings_) {
            if (drawing.window != watched || !drawing.owner->document->drawing_file()) {
                continue;
            }
            const auto open = std::count_if(drawings_.begin(), drawings_.end(),
                                            [&drawing](const DrawingWindow &other) { return other.owner == drawing.owner; });
            if (open == 1 && !confirm_close(*drawing.owner)) {
                event->ignore();
                return true;
            }
            break;
        }
        for (Doc *doc : docs_) {
            if (doc->window == watched && !confirm_close(*doc)) {
                event->ignore();
                return true;
            }
        }
    }
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
        for (Doc *doc : docs_) {
            if (doc->viewer == watched) {
                place_tree(*doc);
                break;
            }
        }
    }
    // A document window moved, sized, shown or hidden covers or uncovers the others' trees.
    if ((event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::Hide)
        && qobject_cast<QMdiSubWindow *>(watched) != nullptr) {
        QTimer::singleShot(0, this, [this] {
            for (Doc *doc : docs_) {
                if (doc->tree != nullptr) {
                    doc->tree->relayout();
                }
            }
        });
    }
    return QMainWindow::eventFilter(watched, event);
}

void NgShell::wire_sketcher(Doc *doc, NgSketcher *sketcher) {
        connect(sketcher, &NgSketcher::items_picked, this, [doc](const QStringList &ids) {
            // An element picked in the sketch selects its row in the tree (a constraint's too).
            QStringList values;
            for (const QString &id : ids) {
                values.append(doc->sketcher->sketch_uid() + QLatin1Char('/') + id);
            }
            doc->tree->select_many_by_data(SketchItemRole, values);
        });
        connect(sketcher, &NgSketcher::tool_changed, this, [this](int tool) {
            if (QAction *action = sketch_tool_actions_.value(tool)) {
                action->setChecked(true);   // Esc ended the command: the tool bar shows Select again
            }
        });
        connect(sketcher, &NgSketcher::chain_menu_requested, this, [this, doc](const QPoint &pos) {
            // The right-click menu of a drawing tool: for a line in flight how the chain goes on (a line, a tangent
            // arc, an arc through three points), and the Construction switch for what is drawn next.
            QMenu menu(this);
            QAction *line = nullptr;
            QAction *tangent = nullptr;
            QAction *three = nullptr;
            if (doc->sketcher->chain_in_flight()) {
                const NgSketcher::ChainArc now = doc->sketcher->chain_arc();
                line = menu.addAction(tr("Continue with a line"));
                line->setCheckable(true);
                line->setChecked(now == NgSketcher::ChainArc::None);
                tangent = menu.addAction(tr("Continue with a tangent arc"));
                tangent->setCheckable(true);
                tangent->setChecked(now == NgSketcher::ChainArc::Tangent);
                tangent->setEnabled(doc->sketcher->tangent_possible());
                three = menu.addAction(tr("Continue with an arc through three points"));
                three->setCheckable(true);
                three->setChecked(now == NgSketcher::ChainArc::ThreePoint);
                menu.addSeparator();
            }
            QAction *construction = menu.addAction(tr("Construction element"));
            construction->setCheckable(true);
            construction->setChecked(doc->sketcher->construction());
            QAction *chosen = menu.exec(pos);
            if (chosen == nullptr) {
                return;
            }
            if (chosen == construction) {
                if (sketch_construction_action_ != nullptr) {
                    sketch_construction_action_->setChecked(construction->isChecked());   // the tool bar follows
                } else {
                    doc->sketcher->set_construction(construction->isChecked());
                }
            } else if (chosen == line) {
                doc->sketcher->continue_chain(NgSketcher::ChainArc::None);
            } else if (chosen == tangent) {
                doc->sketcher->continue_chain(NgSketcher::ChainArc::Tangent);
            } else if (chosen == three) {
                doc->sketcher->continue_chain(NgSketcher::ChainArc::ThreePoint);
            }
        });
        connect(sketcher, &NgSketcher::context_requested, this,
                [this, doc](const QPoint &pos, const QString &name, const QString &kind, bool construction, const QString &info) {
                    // The classic menu of an element of a sketch: the common part, then "<Name> object" with what
                    // the element can be made (Fix, Horizontal, Vertical, Construction Element ...).
                    QMenu menu(this);
                    const auto grey = [&menu](const QString &text, const QKeySequence &keys = QKeySequence()) {
                        QAction *action = menu.addAction(text);
                        action->setEnabled(false);
                        if (!keys.isEmpty()) {
                            action->setShortcut(keys);
                        }
                        return action;
                    };
                    grey(QCoreApplication::translate("cadcat", "Center graph"));
                    grey(QCoreApplication::translate("cadcat", "Reframe On"));
                    grey(QCoreApplication::translate("cadcat", "Hide/Show"), QKeySequence(Qt::Key_Space));
                    menu.addAction(tr("Properties"), QKeySequence(Qt::ALT | Qt::Key_Return), this,
                                   [this, name, info] { QMessageBox::information(this, QStringLiteral("Properties"), name + QStringLiteral("\n\n") + info); });
                    grey(QCoreApplication::translate("cadcat", "Other Selection..."));
                    grey(QCoreApplication::translate("cadcat", "Parents/Children..."));
                    menu.addSeparator();
                    grey(QCoreApplication::translate("cadcat", "Cut"), QKeySequence::Cut);
                    menu.addAction(QCoreApplication::translate("cadcat", "Copy"), QKeySequence::Copy, this,
                                   [doc] { doc->sketcher->copy_selection(); });
                    menu.addAction(QCoreApplication::translate("cadcat", "Paste"), QKeySequence::Paste, this,
                                   [doc] { doc->sketcher->paste_selection(); })
                        ->setEnabled(doc->sketcher->can_paste());
                    menu.addAction(QCoreApplication::translate("cadcat", "Show the selected"), this,
                                   [doc] { doc->sketcher->show_selection(); });
                    grey(QCoreApplication::translate("cadcat", "Paste Special..."));
                    menu.addSeparator();
                    menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, [doc] { doc->sketcher->delete_selection(); });
                    menu.addSeparator();
                    QMenu *object = menu.addMenu(name + QStringLiteral(" object"));
                    object->addAction(tr("Definition..."))->setEnabled(false);
                    object->addSeparator();
                    object->addAction(tr("Fix"), this, [doc] { doc->sketcher->apply_constraint(QStringLiteral("fix")); });
                    if (kind == QLatin1String("point")) {
                        object->addAction(tr("Anchor to origin"), this,
                                          [doc] { doc->sketcher->apply_constraint(QStringLiteral("origin")); });
                    }
                    QAction *horizontal = object->addAction(tr("Horizontal"), this,
                                                            [doc] { doc->sketcher->apply_constraint(QStringLiteral("horizontal")); });
                    QAction *vertical = object->addAction(tr("Vertical"), this,
                                                          [doc] { doc->sketcher->apply_constraint(QStringLiteral("vertical")); });
                    horizontal->setEnabled(kind == QLatin1String("line") || kind == QLatin1String("selection"));
                    vertical->setEnabled(kind == QLatin1String("line") || kind == QLatin1String("selection"));
                    object->addAction(tr("Auto Search"))->setEnabled(false);
                    object->addSeparator();
                    object->addAction(tr("3D Plane"))->setEnabled(false);
                    object->addSeparator();
                    QAction *construction_action = object->addAction(tr("Construction Element"));
                    construction_action->setCheckable(true);
                    construction_action->setChecked(construction);
                    construction_action->setEnabled(kind != QLatin1String("point"));
                    connect(construction_action, &QAction::triggered, this,
                            [doc](bool on) { doc->sketcher->set_selection_construction(on); });
                    menu.exec(pos);
                });
        connect(sketcher, &NgSketcher::status, this, [this](const QString &text) {
            hint_->setText(QCoreApplication::translate("cadcat", "Sketch: ") + text);
        });
        sketcher->set_prompt([this](const QString &title, double &value, bool allow_negative) {
            bool ok = false;
            const double typed = QInputDialog::getDouble(this, QCoreApplication::translate("cadcat", "Constraint Definition"), title, value,
                                                         allow_negative ? -100000.0 : 0.0001, 100000.0, 4, &ok);
            if (ok) {
                value = typed;
            }
            return ok;
        });
        connect(sketcher, &NgSketcher::changed, this, [this, doc] {
            refresh_document(*doc, false);
            update_undo_state(doc);   // a line drawn in the sketch can be taken back
        });
        connect(sketcher, &NgSketcher::error, this, [this](const QString &what) {
            // The kernel's answer carries its details after the first line: the person gets the sentence.
            report_error(what.section(QLatin1Char('\n'), 0, 0).trimmed());
        });
        connect(sketcher, &NgSketcher::left, this, [this, doc] { leave_sketch(*doc); });
}

namespace {

using Placement = std::array<double, 16>;

Placement placement_of_rows(const QJsonArray &rows) {
    Placement m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int row = 0; row < 3 && row < rows.size(); ++row) {
        const QJsonArray values = rows.at(row).toArray();
        for (int column = 0; column < 4 && column < values.size(); ++column) {
            m[size_t(row) * 4 + size_t(column)] = values.at(column).toDouble();
        }
    }
    return m;
}

Placement times(const Placement &a, const Placement &b) {
    Placement out{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) {
                sum += a[size_t(i) * 4 + size_t(k)] * b[size_t(k) * 4 + size_t(j)];
            }
            out[size_t(i) * 4 + size_t(j)] = sum;
        }
    }
    return out;
}

void move_triple(const Placement &m, const double in[3], double out[3], bool translate) {
    for (int row = 0; row < 3; ++row) {
        out[row] = m[size_t(row) * 4] * in[0] + m[size_t(row) * 4 + 1] * in[1] + m[size_t(row) * 4 + 2] * in[2]
                   + (translate ? m[size_t(row) * 4 + 3] : 0.0);
    }
}

} // namespace

NgDocument *NgShell::read_part(const QString &absolute_file) {
    if (NgDocument *open = open_document_at(absolute_file)) {
        return open;   // with what is not saved yet
    }
    const qint64 modified = QFileInfo(absolute_file).lastModified().toMSecsSinceEpoch();
    const auto found = read_cache_.find(absolute_file);
    if (found != read_cache_.end() && found->second.first == modified) {
        return found->second.second.get();
    }
    try {
        std::shared_ptr<NgDocument> document = NgDocument::open(absolute_file.toStdString());
        NgDocument *raw = document.get();
        read_cache_[absolute_file] = {modified, std::move(document)};
        return raw;
    } catch (const KernelError &error) {
        // Remembered too, until the file changes: a sub-assembly placed hundreds of times was tried hundreds of times.
        log_line(QStringLiteral("read on the side failed: %1: %2").arg(absolute_file, QString::fromStdString(error.what())));
        read_cache_[absolute_file] = {modified, nullptr};
        return nullptr;
    }
}

void NgShell::append_assembly_wireframe(NgDocument &assembly, const std::array<double, 16> &base, const QString &skip_file,
                                        std::vector<NgViewer::ConstructionItem> &items, int depth,
                                        const std::function<bool(const QString &)> *file_hidden, bool hidden_space, bool inherited,
                                        const QString &skip_only, const QString &above) {
    if (depth > 6) {   // (an imported assembly has no file yet: its parts' planes are drawn all the same)
        return;
    }
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    QHash<QString, QString> links;   // component -> its file
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        links.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("link")).toString());
    }
    const QDir home = QFileInfo(QString::fromStdString(assembly.path())).dir();
    // The three origin planes of a part (xy blue, yz red, zx green), as the part's own window draws them.
    const auto add_origins = [&items](const Placement &world, const QString &key, const QString &path) {
        struct Origin { const char *name; double x[3]; double y[3]; double rgb[3]; };
        const Origin origins[] = {{"xy", {1, 0, 0}, {0, 1, 0}, {0.27, 0.51, 0.92}},
                                  {"yz", {0, 1, 0}, {0, 0, 1}, {0.88, 0.27, 0.23}},
                                  {"xz", {1, 0, 0}, {0, 0, 1}, {0.27, 0.69, 0.33}}};
        for (const Origin &origin : origins) {
            NgViewer::ConstructionItem plane;
            plane.uid = QStringLiteral("ctx:%1|datum:%2").arg(key, QString::fromLatin1(origin.name));
            plane.kind = QStringLiteral("plane");
            plane.occurrence = path;
            const double zero[3] = {0, 0, 0};
            move_triple(world, zero, plane.a, true);
            move_triple(world, origin.x, plane.b, false);
            move_triple(world, origin.y, plane.c, false);
            plane.colored = true;
            plane.rgb[0] = origin.rgb[0];
            plane.rgb[1] = origin.rgb[1];
            plane.rgb[2] = origin.rgb[2];
            items.push_back(plane);
        }
    };
    // The parts of an imported assembly that have no file yet: their planes are drawn all the same.
    QSet<QString> ready, unsplit;
    for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"timeline"})"))).object()
             .value(QStringLiteral("features")).toArray()) {
        if (value.toObject().value(QStringLiteral("type")).toString() == QLatin1String("base")) {
            ready.insert(value.toObject().value(QStringLiteral("uid")).toString());
        }
    }
    for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"bodies"})"))).array()) {
        const QJsonObject body = value.toObject();
        const QString component = body.value(QStringLiteral("component")).toString();
        if (!component.isEmpty() && links.value(component).isEmpty()
            && ready.contains(body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0))) {
            unsplit.insert(component);
        }
    }
    const std::function<void(const QJsonArray &, const Placement &)> walk = [&](const QJsonArray &occurrences, const Placement &parent) {
        for (const QJsonValue &value : occurrences) {
            const QJsonObject occurrence = value.toObject();
            const Placement world = times(parent, placement_of_rows(occurrence.value(QStringLiteral("transform")).toArray()));
            const QString link = links.value(occurrence.value(QStringLiteral("component")).toString());
            const bool hidden = inherited || (file_hidden != nullptr && !occurrence.value(QStringLiteral("visible")).toBool(true));
            const QString component = occurrence.value(QStringLiteral("component")).toString();
            const QString path = above + occurrence.value(QStringLiteral("path")).toString();
            if (link.isEmpty() && unsplit.contains(component) && occurrence.value(QStringLiteral("children")).toArray().isEmpty()) {
                const QString key = QStringLiteral("comp:") + component;
                if (file_hidden == nullptr || (hidden || (*file_hidden)(key)) == hidden_space) {
                    add_origins(world, key, path);
                }
            }
            if (!link.isEmpty()) {
                const QString file = QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath();
                const bool edited = file == skip_file && (skip_only.isEmpty() || (depth == 0 && occurrence.value(QStringLiteral("uid")).toString() == skip_only));
                if (!edited) {
                    if (NgDocument *part = read_part(file)) {
                        if (part->is_product()) {
                            append_assembly_wireframe(*part, world, skip_file, items, depth + 1, file_hidden, hidden_space, hidden, skip_only, path + QLatin1Char('/'));
                        } else if (file_hidden == nullptr || (hidden || (*file_hidden)(file)) == hidden_space) {
                            // The part's construction elements, moved to where the assembly puts the part.
                            const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(part->query(R"({"query":"timeline"})"))).object();
                            QHash<QString, QJsonObject> rows;
                            for (const QJsonValue &row : timeline.value(QStringLiteral("features")).toArray()) {
                                rows.insert(row.toObject().value(QStringLiteral("uid")).toString(), row.toObject());
                            }
                            add_origins(world, file, path);
                            for (const QJsonValue &datum_value : QJsonDocument::fromJson(QByteArray::fromStdString(part->query(R"({"query":"datums"})"))).array()) {
                                const QJsonObject datum = datum_value.toObject();
                                const QJsonObject row = rows.value(datum.value(QStringLiteral("uid")).toString());
                                const QString datum_type = row.value(QStringLiteral("type")).toString();
                                if (!(is_wire_element(datum_type) || datum_type == QLatin1String("coordinate_system"))
                                    || !row.value(QStringLiteral("visible")).toBool(true) || row.value(QStringLiteral("suppressed")).toBool(false)) {
                                    continue;
                                }
                                NgViewer::ConstructionItem item;
                                item.uid = QStringLiteral("ctx:%1|%2").arg(file, datum.value(QStringLiteral("uid")).toString());
                                item.kind = datum.value(QStringLiteral("type")).toString();
                                const auto triple = [&datum](const char *key, double *out) {
                                    const QJsonArray a = datum.value(QLatin1String(key)).toArray();
                                    if (a.size() != 3) {
                                        return false;
                                    }
                                    out[0] = a.at(0).toDouble();
                                    out[1] = a.at(1).toDouble();
                                    out[2] = a.at(2).toDouble();
                                    return true;
                                };
                                double a[3], b[3], c[3];
                                bool ok = false;
                                if (datum_type == QLatin1String("coordinate_system")) {
                                    // An axis system of the part, where the assembly puts it (Measure reads it too).
                                    item.kind = QStringLiteral("frame");
                                    ok = triple("origin", a) && triple("x_axis", b) && triple("y_axis", c);
                                    move_triple(world, a, item.a, true);
                                    move_triple(world, b, item.b, false);
                                    move_triple(world, c, item.c, false);
                                } else if (item.kind == QLatin1String("point")) {
                                    ok = triple("point", a);
                                    move_triple(world, a, item.a, true);
                                } else if (item.kind == QLatin1String("plane")) {
                                    ok = triple("origin", a) && triple("x_axis", b) && triple("y_axis", c);
                                    const QJsonArray centre = datum.value(QStringLiteral("drawn")).toObject().value(QStringLiteral("rect")).toObject().value(QStringLiteral("center")).toArray();
                                    for (int k = 0; ok && centre.size() == 3 && k < 3; ++k) {
                                        a[k] = centre.at(k).toDouble();   // drawn where the plane belongs
                                    }
                                    move_triple(world, a, item.a, true);
                                    move_triple(world, b, item.b, false);
                                    move_triple(world, c, item.c, false);
                                } else if (item.kind == QLatin1String("axis")) {
                                    ok = triple("origin", a) && triple("direction", b);
                                    move_triple(world, a, item.a, true);
                                    move_triple(world, b, item.b, false);
                                }
                                if (ok && row.value(QStringLiteral("type")).toString() == QLatin1String("line")) {
                                    finite_line(datum, item);
                                }
                                if (ok) {
                                    items.push_back(item);
                                }
                            }
                        }
                    }
                }
            }
            walk(occurrence.value(QStringLiteral("children")).toArray(), world);
        }
    };
    if (depth > 0) {
        walk(components.value(QStringLiteral("occurrences")).toArray(), base);
    } else {
        // Everything a component at the top brings is marked as its own, however deep it stands.
        for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
            const size_t from = items.size();
            walk(QJsonArray{value}, base);
            const QString top = value.toObject().value(QStringLiteral("uid")).toString();
            for (size_t k = from; k < items.size(); ++k) {
                items[k].top = top;
            }
        }
    }
}

namespace {

Placement inverse_rigid(const Placement &m) {
    Placement out = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            out[size_t(i) * 4 + size_t(j)] = m[size_t(j) * 4 + size_t(i)];
        }
    }
    for (int i = 0; i < 3; ++i) {
        out[size_t(i) * 4 + 3] = -(out[size_t(i) * 4] * m[3] + out[size_t(i) * 4 + 1] * m[7] + out[size_t(i) * 4 + 2] * m[11]);
    }
    return out;
}

} // namespace

bool NgShell::part_world(NgDocument &assembly, const QString &file, const std::array<double, 16> &base, std::array<double, 16> &out, int depth) {
    if (depth > 6 || assembly.path().empty()) {
        return false;
    }
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    QHash<QString, QString> links;
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        links.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("link")).toString());
    }
    const QDir home = QFileInfo(QString::fromStdString(assembly.path())).dir();
    bool found = false;
    const std::function<void(const QJsonArray &, const Placement &)> walk = [&](const QJsonArray &occurrences, const Placement &parent) {
        for (const QJsonValue &value : occurrences) {
            if (found) {
                return;
            }
            const QJsonObject occurrence = value.toObject();
            const Placement world = times(parent, placement_of_rows(occurrence.value(QStringLiteral("transform")).toArray()));
            const QString link = links.value(occurrence.value(QStringLiteral("component")).toString());
            if (!link.isEmpty()) {
                const QString linked = QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath();
                if (linked == file) {
                    out = world;
                    found = true;
                    return;
                }
                if (NgDocument *sub = read_part(linked); sub != nullptr && sub->is_product() && part_world(*sub, file, world, out, depth + 1)) {
                    found = true;
                    return;
                }
            }
            walk(occurrence.value(QStringLiteral("children")).toArray(), world);
        }
    };
    walk(components.value(QStringLiteral("occurrences")).toArray(), base);
    return found;
}

NgGraphics NgShell::assembly_graphics(NgDocument &assembly, int depth) {
    NgGraphics out;
    if (depth > 6 || assembly.path().empty()) {
        return out;
    }
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    QHash<QString, QString> links;
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        links.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("link")).toString());
    }
    const QDir home = QFileInfo(QString::fromStdString(assembly.path())).dir();
    // A body is known by what it is - counts of its faces, edges and vertices, its volume and area - not by where it stands in a list:
    // the part's body and the assembly's copy of it measure the same.
    struct Signature { int faces = 0, edges = 0, vertices = 0; double volume = 0, area = 0; };
    const auto signatures = [](NgDocument &document) {
        std::vector<std::pair<QString, Signature>> list;
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"properties"})"))).object();
            for (const QJsonValue &row : answer.value(QStringLiteral("bodies")).toArray()) {
                const QJsonObject body = row.toObject();
                Signature sig;
                sig.faces = body.value(QStringLiteral("faces")).toInt();
                sig.edges = body.value(QStringLiteral("edges")).toInt();
                sig.vertices = body.value(QStringLiteral("vertices")).toInt();
                sig.volume = body.value(QStringLiteral("volume")).toDouble();
                sig.area = body.value(QStringLiteral("area")).toDouble();
                list.emplace_back(body.value(QStringLiteral("uid")).toString(), sig);
            }
        } catch (const KernelError &) {
        }
        return list;
    };
    const auto same = [](const Signature &a, const Signature &b) {
        const auto close = [](double x, double y) { return std::abs(x - y) <= 1e-5 * std::max({1.0, std::abs(x), std::abs(y)}); };
        return a.faces == b.faces && a.edges == b.edges && a.vertices == b.vertices && close(a.volume, b.volume) && close(a.area, b.area);
    };
    // Measuring every body takes many seconds on a big assembly, so it waits for a linked part that has a look to hand over.
    std::optional<std::vector<std::pair<QString, Signature>>> own_signatures;
    QHash<QString, NgGraphics> given;                                              // each linked file's graphics, by the file's own bodies
    QHash<QString, std::vector<std::pair<QString, Signature>>> file_bodies;        // and what its bodies are
    QHash<QString, QSet<QString>> taken;                                           // the file's bodies an occurrence has been matched with
    std::set<std::string> seen;
    for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"instances"})"))).array()) {
        const QJsonObject instance = value.toObject();
        if (!instance.value(QStringLiteral("visible")).toBool(true)) {
            continue;
        }
        const std::string uid = instance.value(QStringLiteral("body")).toString().toStdString();
        if (uid.empty() || !seen.insert(uid).second) {
            continue;
        }
        const QString component = instance.value(QStringLiteral("component")).toString();
        const QString link = links.value(component);
        if (link.isEmpty()) {
            continue;
        }
        const QString file = QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath();
        if (!given.contains(file)) {
            NgDocument *part = read_part(file);
            NgGraphics graphics;
            std::vector<std::pair<QString, Signature>> shown;
            if (part != nullptr) {
                if (part->is_product()) {
                    // a sub-assembly: its parts' looks, and over them its own
                    const NgGraphics sub = assembly_graphics(*part, depth + 1);
                    for (auto it = sub.cbegin(); it != sub.cend(); ++it) {
                        if (it.key().startsWith(QLatin1Char('~'))) {
                            graphics.insert(it.key().mid(1), it.value());
                        }
                    }
                    for (auto it = sub.cbegin(); it != sub.cend(); ++it) {
                        if (!it.key().startsWith(QLatin1Char('~'))) {
                            graphics.insert(it.key(), it.value());
                        }
                    }
                }
                // what the part itself carries (its window's unsaved state is in the property already)
                try {
                    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(part->query(
                                                   R"({"query":"property_sets","component":"C0"})"))).object();
                    for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
                        for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                            if (set.toObject().value(QStringLiteral("name")).toString() != QLatin1String("CADCAT")) {
                                continue;
                            }
                            for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                                if (property.toObject().value(QStringLiteral("key")).toString() == QLatin1String("part_state")) {
                                    const QJsonObject state = QJsonDocument::fromJson(
                                        property.toObject().value(QStringLiteral("value")).toString().toUtf8()).object();
                                    const NgGraphics own = graphics_from_json(state.value(QStringLiteral("graphics")).toObject());
                                    for (auto it = own.cbegin(); it != own.cend(); ++it) {
                                        graphics.insert(it.key(), it.value());
                                    }
                                }
                            }
                        }
                    }
                } catch (const KernelError &) {
                }
            }
            if (part != nullptr && !graphics.isEmpty()) {
                shown = signatures(*part);
            }
            given.insert(file, graphics);
            file_bodies.insert(file, shown);
        }
        if (given[file].isEmpty()) {
            continue;   // nothing to hand over
        }
        if (!own_signatures) {
            own_signatures = signatures(assembly);
        }
        const QString to = QString::fromStdString(uid);
        const Signature *mine = nullptr;
        for (const auto &entry : *own_signatures) {
            if (entry.first == to) {
                mine = &entry.second;
            }
        }
        if (mine == nullptr) {
            continue;
        }
        QSet<QString> &used = taken[instance.value(QStringLiteral("occurrence")).toString() + QLatin1Char('|') + file];
        QString from;
        for (const auto &entry : file_bodies[file]) {
            if (!used.contains(entry.first) && same(entry.second, *mine)) {
                from = entry.first;   // two identical bodies are told apart by their order
                used.insert(from);
                break;
            }
        }
        if (from.isEmpty()) {
            continue;
        }
        const NgGraphics &part_graphics = given[file];
        for (auto it = part_graphics.cbegin(); it != part_graphics.cend(); ++it) {
            const QString &key = it.key();
            if (key == body_key(from)) {
                out.insert(QLatin1Char('~') + body_key(to), it.value());
            } else if (key == part_key() || key == QStringLiteral("a:") + from) {
                out.insert(QStringLiteral("~a:") + to, it.value());
            } else if (key.startsWith(QStringLiteral("f:") + from + QLatin1Char('|')) || key.startsWith(QStringLiteral("p:") + from + QLatin1Char('|'))) {
                out.insert(QLatin1Char('~') + key.left(2) + to + key.mid(2 + from.size()), it.value());
            }
        }
    }
    return out;
}

std::vector<bool> NgShell::part_flags(NgDocument &assembly, const QString &file, int depth) {
    std::vector<bool> flags;
    if (depth > 6 || assembly.path().empty()) {
        return flags;
    }
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    QHash<QString, QString> links;
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        links.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("link")).toString());
    }
    const QDir home = QFileInfo(QString::fromStdString(assembly.path())).dir();
    QHash<QString, int> met;                         // how many bodies of a component were met so far
    QHash<QString, std::vector<bool>> inside;        // a sub-assembly's own flags
    for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"instances"})"))).array()) {
        const QJsonObject instance = value.toObject();
        if (!instance.value(QStringLiteral("visible")).toBool(true)) {
            continue;
        }
        const QString component = instance.value(QStringLiteral("component")).toString();
        const QString link = links.value(component);
        bool belongs = false;
        if (!link.isEmpty()) {
            const QString linked = QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath();
            if (linked == file) {
                belongs = true;
            } else if (NgDocument *sub = read_part(linked); sub != nullptr && sub->is_product()) {
                // The assembly keeps the sub-assembly's bodies merged, in the order the sub-assembly lists them.
                if (!inside.contains(component)) {
                    inside.insert(component, part_flags(*sub, file, depth + 1));
                }
                const int j = met[component]++;
                belongs = j < int(inside[component].size()) && inside[component][size_t(j)];
            }
        }
        flags.push_back(belongs);
    }
    return flags;
}

QStringList NgShell::linked_files_of(const QString &absolute_file) {
    QStringList files;
    for (Doc *doc : docs_) {
        if (QFileInfo(QString::fromStdString(doc->document->path())).absoluteFilePath() == absolute_file) {
            for (const Doc::ExtLink &link : doc->ext_links) {
                files.append(QFileInfo(link.path).absoluteFilePath());   // what the window shows now, saved or not
            }
            return files;
        }
    }
    NgDocument *part = read_part(absolute_file);   // a part waiting in a window, or the file: its links are in its state
    if (part == nullptr || part->is_product()) {
        return files;
    }
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(part->query(R"({"query":"property_sets","component":"C0"})"))).object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                if (set.toObject().value(QStringLiteral("name")).toString() != QLatin1String("CADCAT")) {
                    continue;
                }
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString() != QLatin1String("part_state")) {
                        continue;
                    }
                    const QJsonObject state = QJsonDocument::fromJson(property.toObject().value(QStringLiteral("value")).toString().toUtf8()).object();
                    for (const QJsonValue &link : state.value(QStringLiteral("xlinks")).toArray()) {
                        files.append(QFileInfo(link.toObject().value(QStringLiteral("path")).toString()).absoluteFilePath());
                    }
                }
            }
        }
    } catch (const KernelError &) {
    }
    return files;
}

QString NgShell::circle_through(const QString &target, const QString &source) {
    // Pointing `target` at `source` closes a circle when `source` already points at `target`, however many parts lie between.
    const QString from = QFileInfo(source).absoluteFilePath();
    const QString to = QFileInfo(target).absoluteFilePath();
    if (from == to) {
        return from;
    }
    QStringList todo{from};
    QSet<QString> seen{from};
    while (!todo.isEmpty()) {
        const QString file = todo.takeFirst();
        for (const QString &next : linked_files_of(file)) {
            if (next == to) {
                return file;
            }
            if (!seen.contains(next)) {
                seen.insert(next);
                todo.append(next);
            }
        }
    }
    return QString();
}

std::array<double, 16> NgShell::frame_of(Doc &part) {
    std::array<double, 16> world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const QString own = QFileInfo(QString::fromStdString(part.document->path())).absoluteFilePath();
    if (const QString clicked = clicked_instance(part); !clicked.isEmpty()) {
        const NgPartRef ref{part.context_component.toStdString(), clicked.toStdString(), {}};
        return part.context->document->placement_of(ref);   // the one clicked, not the first placement of the file
    }
    if (part_world(*part.context->document, own, world, world)) {
        return world;
    }
    return part.context->document->placement_of(context_ref(part));   // an internal component of the assembly
}

QString NgShell::clicked_instance(Doc &part) {
    if (part.context == nullptr || part.context_occurrence.isEmpty()) {
        return QString();
    }
    NgDocument &assembly = *part.context->document;
    const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    const QDir home = QFileInfo(QString::fromStdString(assembly.path())).dir();
    const QString own = QFileInfo(QString::fromStdString(part.document->path())).absoluteFilePath();
    for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
        const QJsonObject occurrence = value.toObject();
        if (occurrence.value(QStringLiteral("uid")).toString() != part.context_occurrence) {
            continue;
        }
        for (const QJsonValue &component : components.value(QStringLiteral("components")).toArray()) {
            if (component.toObject().value(QStringLiteral("uid")) == occurrence.value(QStringLiteral("component"))) {
                const QString link = component.toObject().value(QStringLiteral("link")).toString();
                const QString file = QFileInfo(QDir::isRelativePath(link) ? home.filePath(link) : link).absoluteFilePath();
                return !link.isEmpty() && file == own ? part.context_occurrence : QString();
            }
        }
    }
    return QString();
}

std::array<double, 16> NgShell::placement_between_files(Doc &part, const QString &source_file, const NgPartRef &fallback) {
    const std::array<double, 16> frame = frame_of(part);
    std::array<double, 16> source = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!source_file.isEmpty() && part_world(*part.context->document, source_file, source, source)) {
        return times(inverse_rigid(frame), source);
    }
    return part.context->document->placement_between(context_ref(part), fallback);
}

void NgShell::select_assembly_row_of(Doc &doc, const QString &file) {
    // The row of the part (its placement in the tree) a wireframe element of the assembly belongs to.
    const std::function<QModelIndex(const QModelIndex &)> find = [&](const QModelIndex &parent) -> QModelIndex {
        for (int row = 0; row < doc.tree_model->rowCount(parent); ++row) {
            const QModelIndex index = doc.tree_model->index(row, 0, parent);
            const QString kind = index.data(KindRole).toString();
            const QString link = index.data(LinkRole).toString();
            const Doc &assembly = doc.context != nullptr ? *doc.context : doc;
            if ((kind == QLatin1String("occurrence") || kind == QLatin1String("component")) && !link.isEmpty()
                && link_file(assembly, link) == file) {
                return index;
            }
            const QModelIndex deeper = find(index);
            if (deeper.isValid()) {
                return deeper;
            }
        }
        return QModelIndex();
    };
    const QModelIndex found = find(QModelIndex());
    if (found.isValid()) {
        doc.tree->select_by_data(Qt::DisplayRole, found.data(Qt::DisplayRole).toString());
    }
}

namespace {

// The colours to pick from, for the bar of a drawing and for Look in the right-click menu: the pure basic ones first
// (black, white, red, green, blue, yellow ...), then their darker and lighter kin.
const QColor kPalette[] = {QColor(255, 255, 255), QColor(0, 0, 0),     QColor(255, 0, 0),     QColor(0, 255, 0),
                           QColor(0, 0, 255),     QColor(255, 255, 0), QColor(0, 255, 255),   QColor(255, 0, 255),
                           QColor(200, 200, 204), QColor(120, 120, 128), QColor(255, 128, 0), QColor(0, 128, 0),
                           QColor(0, 0, 128),     QColor(128, 0, 128), QColor(150, 110, 70),  QColor(180, 210, 240)};

QPixmap color_swatch(const QColor &color, const QSize &size = QSize(34, 16), bool active = true) {
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setPen(active ? QColor(90, 90, 100) : QColor(190, 190, 196));
    if (!active) {
        painter.setBrush(QColor(236, 236, 240));
        painter.drawRect(QRect(0, 0, size.width() - 1, size.height() - 1));   // an empty grey field
    } else if (color.isValid()) {
        painter.setBrush(color);
        painter.drawRect(QRect(0, 0, size.width() - 1, size.height() - 1));
    } else {
        painter.setBrush(QColor(236, 236, 240));
        painter.drawRect(QRect(0, 0, size.width() - 1, size.height() - 1));
        painter.setPen(QColor(120, 120, 130));
        painter.drawText(QRect(0, 0, size.width(), size.height()), Qt::AlignCenter, QStringLiteral("Auto"));
    }
    return pixmap;
}

// A sample of a line of a thickness and a type, as the lists of the classic Graphic Properties show them.
QIcon line_sample(int width, int type) {
    QPixmap pixmap(64, 16);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    QPen pen(Qt::black, width > 0 ? width : 1.0);
    switch (type) {
    case 2: pen.setDashPattern({6, 4}); break;
    case 3: pen.setDashPattern({10, 3}); break;
    case 4: pen.setDashPattern({8, 3, 2, 3}); break;
    case 5: pen.setDashPattern({10, 3, 4, 3}); break;
    case 6: pen.setDashPattern({1, 3}); break;
    case 7: pen.setDashPattern({2, 3, 12, 0}); break;
    default: break;
    }
    painter.setPen(pen);
    painter.drawLine(2, 8, 62, 8);
    return QIcon(pixmap);
}

QIcon symbol_sample(int symbol) {
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(Qt::black, 1.3));
    painter.setBrush(Qt::NoBrush);
    const QPointF c(10, 10);
    switch (symbol) {
    case 1: painter.setBrush(Qt::black); painter.drawEllipse(c, 1.6, 1.6); break;
    case 2: painter.drawLine(QPointF(4, 4), QPointF(16, 16)); painter.drawLine(QPointF(16, 4), QPointF(4, 16)); break;
    case 3: painter.drawLine(QPointF(10, 3), QPointF(10, 17)); painter.drawLine(QPointF(3, 10), QPointF(17, 10)); break;
    case 4: painter.drawEllipse(c, 6.0, 6.0); break;
    case 5: painter.drawRect(QRectF(4, 4, 12, 12)); break;
    case 6:
        for (int i = 0; i < 3; ++i) {
            painter.drawLine(QPointF(10, 3), QPointF(10, 17));
            painter.rotate(60);
        }
        break;
    default: break;
    }
    return QIcon(pixmap);
}

QIcon brush_sample(bool erase) {
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(110, 80, 40), 1.6));
    painter.setBrush(QColor(236, 190, 90));
    painter.drawPolygon(QPolygonF() << QPointF(13, 3) << QPointF(21, 11) << QPointF(12, 20) << QPointF(4, 12));
    painter.setBrush(QColor(80, 120, 200));
    painter.drawEllipse(QPointF(7, 18), 3.4, 3.4);
    if (erase) {
        painter.setPen(QPen(QColor(200, 40, 40), 2.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(3, 3), QPointF(21, 21));
    }
    return QIcon(pixmap);
}

} // namespace

void NgShell::build_graphic_bar() {
    // The classic Graphic Properties: fill colour, opacity, thickness and type of the lines of the edges, a point's mark, the brush that
    // copies a look and the one that takes it off. The same for parts and assemblies, at the top left.
    graphic_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Graphic Properties"), this);
    retire_bar(graphic_bar_);
    graphic_bar_->setObjectName(QStringLiteral("GraphicBar"));
    graphic_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    graphic_bar_->setMovable(true);
    graphic_bar_->setFloatable(true);
    graphic_bar_->setAllowedAreas(Qt::AllToolBarAreas);
    addToolBar(Qt::TopToolBarArea, graphic_bar_);

    // Fill colour: a swatch with a list of colours.
    graphic_color_ = new QToolButton(graphic_bar_);
    graphic_color_->setPopupMode(QToolButton::MenuButtonPopup);
    graphic_color_->setIcon(QIcon(color_swatch(QColor())));
    graphic_color_->setIconSize(QSize(34, 16));
    graphic_color_->setToolTip(QCoreApplication::translate("cadcat", "Fill color: the color of a body or of the faces picked"));
    auto *palette_menu = new QMenu(graphic_color_);
    auto *palette_widget = new QWidget(palette_menu);
    auto *grid = new QGridLayout(palette_widget);
    grid->setContentsMargins(6, 6, 6, 6);
    grid->setSpacing(3);
    for (int i = 0; i < 16; ++i) {
        auto *chip = new QToolButton(palette_widget);
        chip->setIcon(QIcon(color_swatch(kPalette[i], QSize(18, 18))));
        chip->setIconSize(QSize(18, 18));
        chip->setAutoRaise(true);
        connect(chip, &QToolButton::clicked, this, [this, palette_menu, color = kPalette[i]] {
            palette_menu->close();
            apply_graphic(NgGraphicField::Color, QVariant::fromValue(color));
        });
        grid->addWidget(chip, i / 4, i % 4);
    }
    auto *palette_action = new QWidgetAction(palette_menu);
    palette_action->setDefaultWidget(palette_widget);
    palette_menu->addAction(palette_action);
    palette_menu->addAction(tr("Automatic"), this, [this] { apply_graphic(NgGraphicField::Color, QVariant()); });
    palette_menu->addAction(tr("More Colors..."), this, [this] {
        const QColor chosen = QColorDialog::getColor(Qt::lightGray, this, QCoreApplication::translate("cadcat", "Fill color"));
        if (chosen.isValid()) {
            apply_graphic(NgGraphicField::Color, QVariant::fromValue(chosen));
        }
    });
    graphic_color_->setMenu(palette_menu);
    connect(graphic_color_, &QToolButton::clicked, this, [this, palette_menu] { palette_menu->exec(QCursor::pos()); });
    graphic_color_->setFixedSize(52, 24);
    graphic_bar_->addWidget(graphic_color_);

    // Opacity (100 % is solid).
    graphic_opacity_ = new QComboBox(graphic_bar_);
    graphic_opacity_->setToolTip(QCoreApplication::translate("cadcat", "Opacity: 100 % solid, 0 % clear"));
    for (int percent = 100; percent >= 0; percent -= 10) {
        graphic_opacity_->addItem(QStringLiteral("%1%").arg(percent), percent);
    }
    graphic_opacity_->setFixedSize(64, 24);
    graphic_bar_->addWidget(graphic_opacity_);

    // Thickness and type of the lines (the edges of a body, an axis, the border of a plane).
    graphic_width_ = new QComboBox(graphic_bar_);
    graphic_width_->setToolTip(QCoreApplication::translate("cadcat", "Line thickness"));
    graphic_width_->setIconSize(QSize(64, 16));
    graphic_width_->addItem(QCoreApplication::translate("cadcat", "Auto"), 0);
    for (int width = 1; width <= 8; ++width) {
        graphic_width_->addItem(line_sample(width, 1), QString(), width);
    }
    graphic_width_->setFixedSize(84, 24);
    graphic_bar_->addWidget(graphic_width_);
    graphic_type_ = new QComboBox(graphic_bar_);
    graphic_type_->setToolTip(QCoreApplication::translate("cadcat", "Line type"));
    graphic_type_->setIconSize(QSize(64, 16));
    graphic_type_->addItem(QCoreApplication::translate("cadcat", "Auto"), 0);
    for (int type = 1; type <= 7; ++type) {
        graphic_type_->addItem(line_sample(1, type), QString::number(type), type);
    }
    graphic_type_->setFixedSize(84, 24);
    graphic_bar_->addWidget(graphic_type_);

    // The mark of a point.
    graphic_symbol_ = new QComboBox(graphic_bar_);
    graphic_symbol_->setToolTip(QCoreApplication::translate("cadcat", "Point symbol"));
    graphic_symbol_->setIconSize(QSize(20, 20));
    graphic_symbol_->addItem(QCoreApplication::translate("cadcat", "Auto"), 0);
    const char *symbol_names[] = {"dot", "cross", "plus", "circle", "square", "star"};
    for (int symbol = 1; symbol <= 6; ++symbol) {
        graphic_symbol_->addItem(symbol_sample(symbol), QString::fromLatin1(symbol_names[symbol - 1]), symbol);
    }
    graphic_symbol_->setFixedSize(56, 24);
    graphic_bar_->addWidget(graphic_symbol_);

    graphic_brush_ = new QToolButton(graphic_bar_);
    graphic_brush_->setCheckable(true);
    graphic_brush_->setIcon(brush_sample(false));
    graphic_brush_->setToolTip(QCoreApplication::translate("cadcat", "Copy graphic format: pick what has the look, click here, pick what should get it"));
    graphic_bar_->addWidget(graphic_brush_);

    connect(graphic_opacity_, &QComboBox::activated, this, [this](int index) {
        apply_graphic(NgGraphicField::Opacity, graphic_opacity_->itemData(index));
    });
    connect(graphic_width_, &QComboBox::activated, this, [this](int index) {
        const int width = graphic_width_->itemData(index).toInt();
        apply_graphic(NgGraphicField::Width, width > 0 ? QVariant(width) : QVariant());
    });
    connect(graphic_type_, &QComboBox::activated, this, [this](int index) {
        const int type = graphic_type_->itemData(index).toInt();
        apply_graphic(NgGraphicField::LineType, type > 0 ? QVariant(type) : QVariant());
    });
    connect(graphic_symbol_, &QComboBox::activated, this, [this](int index) {
        const int symbol = graphic_symbol_->itemData(index).toInt();
        apply_graphic(NgGraphicField::Symbol, symbol > 0 ? QVariant(symbol) : QVariant());
    });
    connect(graphic_brush_, &QToolButton::toggled, this, [this](bool on) {
        Doc *doc = active_doc();
        if (!on || doc == nullptr) {
            return;
        }
        brush_targets_ = graphic_targets(*doc);   // the look is taken from the first of what is selected now
        brush_look_ = brush_targets_.isEmpty() ? NgGraphic() : doc->graphics.value(brush_targets_.first().key);
        if (brush_targets_.isEmpty()) {
            graphic_brush_->setChecked(false);
            hint_->setText(QCoreApplication::translate("cadcat", "Copy graphic format: select the element that has the look first"));
        } else {
            hint_->setText(QCoreApplication::translate("cadcat", "Copy graphic format: select what should get the look"));
        }
    });
    update_graphic_bar();
}

// What a wireframe element is for Graphic Properties: point, plane or axis (lines and curves); "" for anything else.
QString NgShell::graphic_element_kind(Doc &doc, const QString &feature) {
    try {
        const QString type = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                 QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(feature).toUtf8().constData()))).object()
                                 .value(QStringLiteral("type")).toString();
        return type == QLatin1String("construction_point") ? QStringLiteral("point")
               : type == QLatin1String("construction_plane") ? QStringLiteral("plane")
               : type == QLatin1String("construction_axis") || type == QLatin1String("line") || is_feature_curve(type) ? QStringLiteral("axis") : QString();
    } catch (const KernelError &) {
        return QString();
    }
}

QStringList NgShell::selected_features(Doc &doc, const QModelIndex &at) const {
    if (doc.tree == nullptr) {
        return {};
    }
    const QModelIndexList rows = doc.tree->selected_indexes();
    if (rows.size() < 2 || !rows.contains(at)) {
        return {};
    }
    QStringList features;
    for (const QModelIndex &row : rows) {
        const QString uid = row.data(UidRole).toString();
        if (row.data(KindRole).toString() == QLatin1String("feature") && feature_number(uid) > 0 && !features.contains(uid)) {
            features << uid;
        }
    }
    return features.size() > 1 ? features : QStringList();
}

// Delete or (de)activate several features as one Undo step. The newest go first; one the kernel refuses (something not
// selected still stands on it) is tried again after the others, and stays if it is refused then.
void NgShell::change_features(Doc &doc, QStringList features, const QString &command, const QJsonObject &extra, const QString &label) {
    const auto depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
    };
    std::sort(features.begin(), features.end(), [](const QString &a, const QString &b) { return feature_number(a) > feature_number(b); });
    const qsizetype asked = features.size();
    QString refusal;
    try {
        const int before = depth();
        for (bool progress = true; progress && !features.isEmpty();) {
            progress = false;
            for (int i = 0; i < features.size();) {
                QJsonObject order = extra;
                order.insert(QStringLiteral("cmd"), command);
                order.insert(QStringLiteral("uid"), features.at(i));
                try {
                    doc.document->command(command_json(order).toStdString());
                    if (command == QLatin1String("delete_feature")) {
                        doc.feature_body.remove(features.at(i));
                    }
                    features.removeAt(i);
                    progress = true;
                } catch (const KernelError &error) {
                    refusal = QString::fromStdString(error.what());
                    ++i;
                }
            }
        }
        if (depth() > before + 1) {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                                                           {QStringLiteral("label"), label}}).toStdString());
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    log_line(QStringLiteral("%1: %2 of %3 selected features").arg(label).arg(asked - features.size()).arg(asked));
    refresh_document(doc, false);
    activate_workbench(&doc);
    rebuild_tree(doc);
    if (!features.isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "%1: %2 of %3 element(s) stay. %4").arg(label).arg(features.size()).arg(asked).arg(refusal));
    }
}

QVector<NgShell::LookLevel> NgShell::look_levels(Doc &doc, const QModelIndex &at, bool from_view) {
    QVector<LookLevel> levels;
    if (doc.viewer == nullptr) {
        return levels;
    }
    const auto tr_ = [](const char *text) { return QCoreApplication::translate("cadcat", text); };
    const bool assembly = doc.document->is_product();
    const auto feature_names = [&doc] {
        QHash<QString, QString> names;
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object();
            for (const QJsonValue &value : answer.value(QStringLiteral("features")).toArray()) {
                names.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("name")).toString());
            }
        } catch (const KernelError &) {
        }
        return names;
    };
    if (from_view) {
        // Faces picked in the picture: the face itself, the feature that made it, its body, the part.
        QStringList faces, features, bodies, paths, tops;
        QString feature;
        for (const NgViewer::PickedName &pick : doc.viewer->picked_names()) {
            if (pick.kind != QLatin1String("face")) {
                continue;
            }
            faces << face_key(pick.body, pick.name);
            const QStringList made = features_of_face_name(pick.name);
            if (!made.isEmpty()) {
                features << feature_key(pick.body, made.first());
                feature = made.first();
            }
            bodies << body_key(pick.body);
            if (!pick.path.isEmpty()) {
                paths << occurrence_key(pick.path);
                tops << occurrence_key(pick.path.section(QLatin1Char('/'), 0, 0));
            }
        }
        for (QStringList *list : {&faces, &features, &bodies, &paths, &tops}) {
            list->removeDuplicates();
        }
        if (!faces.isEmpty()) {
            levels.append({faces.size() == 1 ? tr_("This face") : tr_("Faces picked: %1").arg(faces.size()), QStringLiteral("face"), faces,
                           features.isEmpty() ? tr_("As the body") : tr_("As the feature")});
            if (!features.isEmpty()) {
                const QString name = assembly || features.size() > 1 ? QString() : feature_names().value(feature);
                levels.append({name.isEmpty() ? tr_("Feature") : tr_("Feature: %1").arg(name), QStringLiteral("feature"), features, tr_("As the body")});
            }
            const QString body_uid = bodies.first().mid(2);
            levels.append({bodies.size() == 1 ? tr_("Body: %1").arg(doc.viewer->body_name(body_uid)) : tr_("%1 bodies").arg(bodies.size()),
                           QStringLiteral("body"), bodies, tr_("As the part")});
            if (!assembly) {
                levels.append({tr_("Part"), QStringLiteral("part"), {part_key()}, tr_("Automatic")});
            } else if (!paths.isEmpty()) {
                levels.append({tr_("Part in this assembly"), QStringLiteral("part"), paths, tr_("As in the part's file")});
                if (tops != paths) {
                    levels.append({tr_("Sub-assembly in this assembly"), QStringLiteral("part"), tops, tr_("As in its file")});
                }
            }
            return levels;
        }
    }
    if (!at.isValid() || doc.tree == nullptr) {
        return levels;
    }
    // Rows of the tree: what stands for the same level as the clicked row goes together.
    QModelIndexList rows = doc.tree->selected_indexes();
    if (rows.size() < 2 || !rows.contains(at)) {
        rows = {at};
    } else {
        rows.removeAll(at);
        rows.prepend(at);
    }
    const auto path_of = [](QModelIndex row) {
        QStringList steps;
        for (; row.isValid(); row = row.parent()) {
            if (row.data(KindRole).toString() == QLatin1String("occurrence") && !row.data(UidRole).toString().isEmpty()) {
                steps.prepend(row.data(UidRole).toString());
            }
        }
        return steps.join(QLatin1Char('/'));
    };
    const auto add = [&levels](const QString &kind, const QString &reset, const QStringList &keys) {
        if (keys.isEmpty()) {
            return;
        }
        if (levels.isEmpty()) {
            levels.append({QString(), kind, keys, reset});
            return;
        }
        if (levels.first().kind != kind) {
            return;
        }
        for (const QString &key : keys) {
            if (!levels.first().keys.contains(key)) {
                levels.first().keys << key;
            }
        }
    };
    const auto add_feature = [&](const QString &feature) {
        const QString element = graphic_element_kind(doc, feature);
        if (!element.isEmpty()) {
            add(element, tr_("Automatic"), {construction_key(feature)});
            return;
        }
        QStringList keys;
        for (const QString &body : doc.viewer->bodies_with_feature_faces(feature)) {
            keys << feature_key(body, feature);
        }
        add(QStringLiteral("feature"), tr_("As the body"), keys);
    };
    for (const QModelIndex &row : rows) {
        const QString kind = row.data(KindRole).toString();
        const QString uid = row.data(UidRole).toString();
        if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && uid != kEmptyPartBody
            && !doc.empty_bodies.contains(uid)) {
            add(QStringLiteral("body"), tr_("As the part"), {body_key(uid)});
        } else if (assembly && (kind == QLatin1String("occurrence") || kind == QLatin1String("body") || kind == QLatin1String("part_body"))) {
            const QString path = path_of(row);
            if (!path.isEmpty()) {
                add(QStringLiteral("part"), tr_("As in the part's file"), {occurrence_key(path)});
            }
        } else if (kind == QLatin1String("root") && !assembly && doc.context == nullptr) {
            add(QStringLiteral("part"), tr_("Automatic"), {part_key()});
        } else if (kind == QLatin1String("feature") && !assembly && feature_number(uid) > 0) {
            add_feature(uid);
        } else if (kind == QLatin1String("geoset") && !assembly) {
            for (const QJsonValue &set : geo_sets(doc).value(QStringLiteral("sets")).toArray()) {
                if (QStringLiteral("geoset:") + set.toObject().value(QStringLiteral("id")).toString() != uid) {
                    continue;
                }
                for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
                    add_feature(member.toString());
                }
            }
        }
    }
    return levels;
}

void NgShell::appearance_apply(Doc &doc, const std::function<void(NgGraphics &)> &edit) {
    appearance_save();   // what the panel still holds is a step of its own, before this one
    NgGraphics next = doc.graphics;
    edit(next);
    if (next == doc.graphics) {
        return;
    }
    doc.graphics = next;
    save_part_state(doc);
    doc.viewer->drop_picks();   // the highlight of the selection would hide the colour just given
    refresh_document(doc, false);
    activate_workbench(&doc);   // the Undo label names the new step
    update_titles();
    appearance_feed();
}

void NgShell::fill_look_menu(QMenu &menu, QMenu &root, Doc &doc, const LookLevel &level) {
    const auto tr_ = [](const char *text) { return QCoreApplication::translate("cadcat", text); };
    Doc *target = &doc;
    const QStringList keys = level.keys;
    const auto give = [this, target, keys](NgGraphicField field, const QVariant &value) {
        appearance_apply(*target, [keys, field, value](NgGraphics &graphics) {
            for (const QString &key : keys) {
                set_graphic_field(graphics, key, field, value);
            }
        });
    };
    auto *chips = new QWidget(&menu);
    auto *grid = new QGridLayout(chips);
    grid->setContentsMargins(8, 6, 8, 4);
    grid->setSpacing(3);
    for (int i = 0; i < 16; ++i) {
        auto *chip = new QToolButton(chips);
        chip->setIcon(QIcon(color_swatch(kPalette[i], QSize(18, 18))));
        chip->setIconSize(QSize(18, 18));
        chip->setAutoRaise(true);
        chip->setObjectName(QStringLiteral("look_chip_%1").arg(i));
        QMenu *top = &root;
        QMenu *own = &menu;
        connect(chip, &QToolButton::clicked, this, [give, top, own, color = kPalette[i]] {
            own->close();
            top->close();
            give(NgGraphicField::Color, QVariant::fromValue(color));
        });
        grid->addWidget(chip, i / 8, i % 8);
    }
    auto *chips_action = new QWidgetAction(&menu);
    chips_action->setDefaultWidget(chips);
    menu.addAction(chips_action);
    menu.addAction(tr_("Other colour..."), this, [this, give] {
        const QColor chosen = QColorDialog::getColor(Qt::lightGray, this, QCoreApplication::translate("cadcat", "Colour"));
        if (chosen.isValid()) {
            give(NgGraphicField::Color, QVariant::fromValue(chosen));
        }
    });
    const QString &kind = level.kind;
    if (kind != QLatin1String("point") && kind != QLatin1String("axis")) {
        QMenu *opacity = menu.addMenu(tr_("Opacity"));
        for (const int percent : {100, 75, 50, 25}) {
            opacity->addAction(QStringLiteral("%1 %").arg(percent), this, [give, percent] { give(NgGraphicField::Opacity, percent); });
        }
    }
    if (kind == QLatin1String("body") || kind == QLatin1String("part")) {
        QMenu *edges = menu.addMenu(tr_("Edges"));
        for (const QColor &color : {QColor(30, 30, 34), QColor(120, 120, 128), QColor(255, 255, 255), QColor(220, 60, 50), QColor(70, 140, 230)}) {
            edges->addAction(QIcon(color_swatch(color, QSize(28, 14))), QString(), this, [give, color] { give(NgGraphicField::EdgeColor, QVariant::fromValue(color)); });
        }
        edges->addAction(tr_("Other colour..."), this, [this, give] {
            const QColor chosen = QColorDialog::getColor(Qt::darkGray, this, QCoreApplication::translate("cadcat", "Colour"));
            if (chosen.isValid()) {
                give(NgGraphicField::EdgeColor, QVariant::fromValue(chosen));
            }
        });
    }
    if (kind == QLatin1String("axis") || kind == QLatin1String("plane")) {
        QMenu *width = menu.addMenu(tr_("Line width"));
        for (int w = 1; w <= 6; ++w) {
            width->addAction(line_sample(w, 1), QString::number(w), this, [give, w] { give(NgGraphicField::Width, w); });
        }
        QMenu *type = menu.addMenu(tr_("Line type"));
        for (int t = 1; t <= 7; ++t) {
            type->addAction(line_sample(1, t), QString(), this, [give, t] { give(NgGraphicField::LineType, t); });
        }
    }
    if (kind == QLatin1String("point")) {
        QMenu *symbol = menu.addMenu(tr_("Symbol"));
        for (int s = 1; s <= 6; ++s) {
            symbol->addAction(symbol_sample(s), QString(), this, [give, s] { give(NgGraphicField::Symbol, s); });
        }
    }
    menu.addSeparator();
    NgGraphic held;
    bool any = false;
    for (const QString &key : keys) {
        if (doc.graphics.contains(key)) {
            held = any ? held : doc.graphics.value(key);
            any = true;
        }
    }
    menu.addAction(level.reset, this, [this, target, keys] {
        appearance_apply(*target, [keys](NgGraphics &graphics) {
            for (const QString &key : keys) {
                clear_graphic(graphics, key);
            }
        });
    })->setEnabled(any);
    menu.addSeparator();
    menu.addAction(tr_("Copy appearance"), this, [this, held] { look_clip_ = held; })->setEnabled(any);
    menu.addAction(tr_("Paste appearance"), this, [this, target, keys, kind] {
        // What of the copied look the target has: a point no opacity, a face no edges.
        NgGraphic look = look_clip_;
        const bool lines = kind == QLatin1String("axis") || kind == QLatin1String("plane");
        if (kind == QLatin1String("point") || kind == QLatin1String("axis")) {
            look.opacity = -1;
        }
        if (kind != QLatin1String("body") && kind != QLatin1String("part")) {
            look.edge_color = QColor();
        }
        if (!lines) {
            look.width = 0;
            look.line_type = 0;
        }
        if (kind != QLatin1String("point")) {
            look.symbol = 0;
        }
        appearance_apply(*target, [keys, look](NgGraphics &graphics) {
            for (const QString &key : keys) {
                if (look.empty()) {
                    graphics.remove(key);
                } else {
                    graphics.insert(key, look);
                }
            }
        });
    })->setEnabled(!look_clip_.empty());
}

void NgShell::add_appearance_menu(QMenu &menu, Doc &doc, const QModelIndex &at, bool from_view) {
    const QVector<LookLevel> levels = look_levels(doc, at, from_view);
    if (levels.isEmpty()) {
        return;
    }
    if (!menu.isEmpty()) {
        menu.addSeparator();
    }
    QMenu *appearance = menu.addMenu(QCoreApplication::translate("cadcat", "Appearance"));
    appearance->setObjectName(QStringLiteral("appearance_menu"));
    if (levels.size() == 1) {
        fill_look_menu(*appearance, menu, doc, levels.first());
        return;
    }
    for (const LookLevel &level : levels) {
        QMenu *one = appearance->addMenu(level.title);
        one->menuAction()->setData(level.keys);
        if (level.kind == QLatin1String("feature")) {
            appearance->setDefaultAction(one->menuAction());
        }
        fill_look_menu(*one, menu, doc, level);
    }
    // The level under the cursor lights up in the picture: what it would colour.
    NgViewer *viewer = doc.viewer;
    auto lit = std::make_shared<bool>(false);
    connect(appearance, &QMenu::hovered, viewer, [viewer, lit](QAction *action) {
        const QStringList keys = action->data().toStringList();
        if (!keys.isEmpty()) {
            viewer->preview_look(keys);
            *lit = true;
        }
    });
    connect(&menu, &QMenu::aboutToHide, viewer, [viewer, lit] {
        if (*lit) {
            viewer->preview_look({});
            *lit = false;
        }
    });
}

QVector<NgShell::GraphicTarget> NgShell::graphic_targets(Doc &doc) {
    QVector<GraphicTarget> targets;
    if (doc.viewer == nullptr) {
        return targets;
    }
    // Faces and edges picked in the picture: a face has its own colour, the lines of the edges belong to the body.
    for (const NgViewer::PickedName &name : doc.viewer->picked_names()) {
        if (name.kind == QLatin1String("face")) {
            targets.append({face_key(name.body, name.name), QStringLiteral("face")});
        } else if (name.kind == QLatin1String("edge")) {
            targets.append({body_key(name.body), QStringLiteral("body")});
        }
    }
    if (!targets.isEmpty()) {
        return targets;
    }
    // Several rows selected in the tree: each of them takes the look.
    if (doc.tree != nullptr) {
        const QModelIndexList rows = doc.tree->selected_indexes();
        // One row of a feature whose faces are lit (no body selected in the view) takes the look as several rows do.
        if (rows.size() > 1 || (rows.size() == 1 && doc.viewer->selected_bodies().isEmpty())) {
            QStringList seen;
            const auto add = [&targets, &seen](const QString &key, const QString &kind) {
                if (!seen.contains(key)) {
                    seen << key;
                    targets.append({key, kind});
                }
            };
            const QJsonArray sets = doc.document->is_product() ? QJsonArray() : geo_sets(doc).value(QStringLiteral("sets")).toArray();
            QStringList features;
            for (const QModelIndex &row : rows) {
                const QString kind = row.data(KindRole).toString();
                const QString uid = row.data(UidRole).toString();
                if (kind == QLatin1String("feature") && feature_number(uid) > 0) {
                    features << uid;
                } else if (kind == QLatin1String("geoset")) {
                    for (const QJsonValue &set : sets) {
                        if (QStringLiteral("geoset:") + set.toObject().value(QStringLiteral("id")).toString() == uid) {
                            for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
                                features << member.toString();
                            }
                        }
                    }
                } else if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && uid != kEmptyPartBody
                           && !doc.empty_bodies.contains(uid)) {
                    add(body_key(uid), QStringLiteral("body"));
                }
            }
            for (const QString &feature : features) {
                const QString element = graphic_element_kind(doc, feature);
                if (!element.isEmpty()) {
                    add(construction_key(feature), element);
                    continue;
                }
                try {
                    for (const QString &body : bodies_of_feature(*doc.document, feature)) {
                        add(body_key(body), QStringLiteral("body"));
                    }
                } catch (const KernelError &) {
                }
            }
            return targets;
        }
    }
    for (const QString &selected : doc.viewer->selected_bodies()) {
        if (selected.startsWith(QLatin1String("construct:"))) {
            const QString feature = selected.mid(10);
            if (feature.startsWith(QLatin1String("ctx:"))) {
                continue;   // an element of another part: its look is that part's own
            }
            QString kind;
            try {
                const QString type = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                         QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(feature).toUtf8().constData()))).object()
                                         .value(QStringLiteral("type")).toString();
                kind = type == QLatin1String("construction_point") ? QStringLiteral("point")
                       : type == QLatin1String("construction_plane") ? QStringLiteral("plane")
                       : type == QLatin1String("construction_axis") || type == QLatin1String("line") || is_feature_curve(type) ? QStringLiteral("axis") : QString();
            } catch (const KernelError &) {
            }
            if (!kind.isEmpty()) {
                targets.append({construction_key(feature), kind});
            }
        } else if (!selected.startsWith(QLatin1String("datum:")) && !selected.startsWith(QLatin1String("ctxbody:"))) {
            targets.append({body_key(selected), QStringLiteral("body")});
        }
    }
    return targets;
}

void NgShell::update_graphic_bar() {
    if (move_dock_ != nullptr && move_dock_->isVisible()) {
        QTimer::singleShot(0, this, [this] { move_retarget(); });   // once the selection has settled
    }
    if (appearance_dock_ != nullptr && appearance_dock_->isVisible() && !graphic_busy_) {
        QTimer::singleShot(0, this, [this] { appearance_feed(); });   // once the selection has settled
    }
    if (graphic_bar_ == nullptr || graphic_busy_) {
        return;
    }
    {
        // The bar is the pen of a drawing. In 3D the appearance is in the right-click menu, and the bar is not there.
        const bool pen = active_drawing() != nullptr;
        graphic_bar_->setMaximumSize(pen ? QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX) : QSize(0, 0));
        graphic_bar_->setVisible(pen);
        for (QAction *action : graphic_bar_->actions()) {
            QWidget *widget = graphic_bar_->widgetForAction(action);
            action->setVisible(widget != graphic_opacity_ && widget != graphic_symbol_ && widget != graphic_brush_);
        }
    }
    if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
        // In a drawing the bar sets the pen: the colour, thickness and type of what the next tool draws, and of the drawn line or arc
        // that is selected. The opacity, the point symbol and the brush have nothing to act on here.
        const QSignalBlocker block_width(graphic_width_), block_type(graphic_type_);
        graphic_color_->setEnabled(true);
        graphic_color_->setIcon(QIcon(color_swatch(drawing->content->pen_color(), QSize(34, 16), true)));
        graphic_opacity_->setEnabled(false);
        graphic_symbol_->setEnabled(false);
        graphic_brush_->setEnabled(false);
        graphic_width_->setEnabled(true);
        graphic_type_->setEnabled(true);
        const QString width = drawing->content->pen_width();
        const QString pattern = drawing->content->pen_pattern();
        graphic_width_->setCurrentIndex(graphic_width_->findData(width == QLatin1String("thin") ? 2 : width == QLatin1String("thick") ? 4 : 7));
        graphic_type_->setCurrentIndex(graphic_type_->findData(pattern == QLatin1String("dashed") ? 2 : pattern == QLatin1String("chain") ? 4
                                                               : pattern == QLatin1String("phantom") ? 7 : 1));
        return;
    }
    Doc *doc = active_doc();
    const QVector<GraphicTarget> targets = doc != nullptr ? graphic_targets(*doc) : QVector<GraphicTarget>();
    if (graphic_brush_->isChecked() && !targets.isEmpty() && doc != nullptr) {
        // The brush: what was picked after it takes the look it copied.
        bool same = targets.size() == brush_targets_.size();
        for (int i = 0; same && i < targets.size(); ++i) {
            same = targets.at(i).key == brush_targets_.at(i).key;
        }
        if (!same) {
            for (const GraphicTarget &target : targets) {
                const auto allowed = [&](NgGraphicField field) {
                    const bool body = target.kind == QLatin1String("body");
                    const bool face = target.kind == QLatin1String("face");
                    switch (field) {
                    case NgGraphicField::Color: return true;
                    case NgGraphicField::Opacity: return body || face || target.kind == QLatin1String("plane");
                    case NgGraphicField::Width:
                    case NgGraphicField::LineType: return body || target.kind == QLatin1String("axis") || target.kind == QLatin1String("plane");
                    case NgGraphicField::Symbol: return target.kind == QLatin1String("point");
                    }
                    return false;
                };
                if (brush_look_.color.isValid() && allowed(NgGraphicField::Color)) {
                    set_graphic_field(doc->graphics, target.key, NgGraphicField::Color, QVariant::fromValue(brush_look_.color));
                }
                if (brush_look_.opacity >= 0 && allowed(NgGraphicField::Opacity)) {
                    set_graphic_field(doc->graphics, target.key, NgGraphicField::Opacity, brush_look_.opacity);
                }
                if (brush_look_.width > 0 && allowed(NgGraphicField::Width)) {
                    set_graphic_field(doc->graphics, target.key, NgGraphicField::Width, brush_look_.width);
                }
                if (brush_look_.line_type > 0 && allowed(NgGraphicField::LineType)) {
                    set_graphic_field(doc->graphics, target.key, NgGraphicField::LineType, brush_look_.line_type);
                }
                if (brush_look_.symbol > 0 && allowed(NgGraphicField::Symbol)) {
                    set_graphic_field(doc->graphics, target.key, NgGraphicField::Symbol, brush_look_.symbol);
                }
            }
            graphic_brush_->setChecked(false);
            graphic_busy_ = true;
            save_part_state(*doc);
            refresh_document(*doc, false);
            graphic_busy_ = false;
            hint_->setText(QCoreApplication::translate("cadcat", "Graphic format copied"));
        }
    }
    // What each control is for: the colour fits everything, the opacity bodies, faces and planes, the lines bodies, axes and planes'
    // borders, the symbol points.
    bool any_body = false, any_face = false, any_point = false, any_plane = false, any_axis = false;
    for (const GraphicTarget &target : targets) {
        any_body = any_body || target.kind == QLatin1String("body");
        any_face = any_face || target.kind == QLatin1String("face");
        any_point = any_point || target.kind == QLatin1String("point");
        any_plane = any_plane || target.kind == QLatin1String("plane");
        any_axis = any_axis || target.kind == QLatin1String("axis");
    }
    const bool any = !targets.isEmpty();
    graphic_color_->setEnabled(any);
    graphic_opacity_->setEnabled(any_body || any_face || any_plane);
    graphic_width_->setEnabled(any_body || any_axis || any_plane);
    graphic_type_->setEnabled(any_body || any_axis || any_plane);
    graphic_symbol_->setEnabled(any_point);
    graphic_brush_->setEnabled(any || graphic_brush_->isChecked());
    // The first of the selection shows its values.
    NgGraphic shown;
    if (any && doc != nullptr) {
        shown = doc->graphics.value(targets.first().key);
    }
    // What does not apply to the selection is empty and inactive, as in classic CAD (nothing selected: the whole bar).
    const QSignalBlocker block_opacity(graphic_opacity_), block_width(graphic_width_), block_type(graphic_type_), block_symbol(graphic_symbol_);
    graphic_color_->setIcon(QIcon(color_swatch(shown.color, QSize(34, 16), graphic_color_->isEnabled())));
    graphic_opacity_->setCurrentIndex(!graphic_opacity_->isEnabled() ? -1
                                      : shown.opacity >= 0 ? qMax(0, graphic_opacity_->findData(qRound(shown.opacity / 10.0) * 10)) : 0);
    graphic_width_->setCurrentIndex(!graphic_width_->isEnabled() ? -1 : qMax(0, graphic_width_->findData(shown.width)));
    graphic_type_->setCurrentIndex(!graphic_type_->isEnabled() ? -1 : qMax(0, graphic_type_->findData(shown.line_type)));
    graphic_symbol_->setCurrentIndex(!graphic_symbol_->isEnabled() ? -1 : qMax(0, graphic_symbol_->findData(shown.symbol)));
}

void NgShell::apply_graphic(NgGraphicField field, const QVariant &value) {
    if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
        // What the sketcher draws next on the sheet takes the pen chosen here.
        const auto follow = qScopeGuard([drawing, field] {
            if (drawing->view_sketch != nullptr) {
                drawing->view_sketch->pen_changed();
                drawing->view_sketch->pen_to_selection(field == NgGraphicField::Color   ? NgViewSketch::Pen::Color
                                                       : field == NgGraphicField::Width ? NgViewSketch::Pen::Width
                                                                                        : NgViewSketch::Pen::Pattern);
            }
        });
        if (field == NgGraphicField::Color) {
            drawing->content->set_color(value.value<QColor>());
            return;
        }
        // The thickness numbers 1 to 8 are the three ISO widths, the types 1 to 7 the four patterns (the others are the nearest).
        if (field == NgGraphicField::Width) {
            const int width = value.toInt();
            drawing->content->set_pen(width <= 0 ? QString() : width <= 2 ? QStringLiteral("thin") : width <= 5 ? QStringLiteral("thick") : QStringLiteral("extra_thick"), QString());
        } else if (field == NgGraphicField::LineType) {
            const int type = value.toInt();
            drawing->content->set_pen(QString(), type <= 1 ? QStringLiteral("continuous") : (type == 2 || type == 3 || type == 6) ? QStringLiteral("dashed")
                                                 : type == 7 ? QStringLiteral("phantom") : QStringLiteral("chain"));
        }
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    const QVector<GraphicTarget> targets = graphic_targets(*doc);
    if (targets.isEmpty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Graphic properties: select a body, a face or an element first"));
        return;
    }
    for (const GraphicTarget &target : targets) {
        const bool body = target.kind == QLatin1String("body");
        const bool face = target.kind == QLatin1String("face");
        const bool fits = field == NgGraphicField::Color
                          || (field == NgGraphicField::Opacity && (body || face || target.kind == QLatin1String("plane")))
                          || ((field == NgGraphicField::Width || field == NgGraphicField::LineType)
                              && (body || target.kind == QLatin1String("axis") || target.kind == QLatin1String("plane")))
                          || (field == NgGraphicField::Symbol && target.kind == QLatin1String("point"));
        if (fits) {
            set_graphic_field(doc->graphics, target.key, field, value);
        }
    }
    graphic_busy_ = true;   // the redisplay clears the picked faces; the bar keeps showing what was set
    save_part_state(*doc);  // (a change of the design: it is asked for at closing)
    refresh_document(*doc, false);
    graphic_busy_ = false;
}

void NgShell::reset_graphic() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    for (const GraphicTarget &target : graphic_targets(*doc)) {
        clear_graphic(doc->graphics, target.key);
    }
    graphic_busy_ = true;
    save_part_state(*doc);
    refresh_document(*doc, false);
    graphic_busy_ = false;
    update_graphic_bar();
}

NgShell::Doc *NgShell::add_document(std::unique_ptr<NgDocument> document,
                                    const QString &name, const QString &hint) {
    auto *doc = new Doc;
    doc->document = std::move(document);
    doc->viewer = new NgViewer;
    doc->viewer->setMinimumSize(320, 200);
    // Classic CAD frames a part with its three origin planes; a product
    // window shows none of them.
    doc->viewer->set_datum_planes(
        !doc->document->is_product());
    doc->viewer->set_hidden_kinds(hidden_kinds_);
    connect(doc->viewer, &NgViewer::tool_done, this, &NgShell::uncheck_tools);
    // Graphic Properties follows what is selected, in the picture or in the tree.
    connect(doc->viewer, &NgViewer::body_picked, this, [this](const QString &) { QTimer::singleShot(0, this, [this] { update_graphic_bar(); measure_feed(); }); });
    connect(doc->viewer, &NgViewer::element_picked, this, [this](const QString &, const QString &, int, const QString &) {
        QTimer::singleShot(0, this, [this] { update_graphic_bar(); });
    });
    if (!doc->document->is_product()) {
        doc->sketcher = new NgSketcher(*doc->document, *doc->viewer, doc->viewer);
        wire_sketcher(doc, doc->sketcher);
    }

    // The document window: the 3D view fills the whole workspace and
    // the specification tree is painted over it - mitcad's Browser
    // rather than a dock, the way the classic tree stands on the viewport's
    // gradient (VZORY/04_CAT.jpg), with the view's picture showing
    // through the rows. The tree belongs to this document: two parts
    // side by side have two trees, and the one in focus is the one that
    // shows. It mirrors the kernel's timeline (rebuild_tree), read back
    // after every command.
    doc->tree = new NgTreeOverlay(doc->viewer);
    doc->tree->apply_placement();   // where the person wants it (Options > Look)
    connect(doc->viewer, &NgViewer::sketch_wheel, doc->tree, &NgTreeOverlay::scroll_by);   // the wheel in a sketch scrolls the tree
    {
        static constexpr int kTree[3] = {12, 14, 16};
        doc->tree->set_icon_size(kTree[icon_level_]);
    }
    doc->tree_model = new QStandardItemModel(doc->tree);
    doc->tree->set_model(doc->tree_model);
    // The layer answers with its rows: a double-click on a component
    // activates it the classic way (P3), a right-click asks for the
    // element's menu at the cursor.
    connect(doc->tree, &NgTreeOverlay::context_requested, this,
            [this, doc](const QModelIndex &index, const QPoint &at) {
                on_tree_menu(*doc, index, at);
            });
    connect(doc->tree, &NgTreeOverlay::activated, this,
            [this, doc](const QModelIndex &index) { on_tree_double_click(*doc, index); });
    // Selection goes both ways: a row selects its body in the picture, a body picked in the picture
    // selects its row (the kernel's body uid is the link: a body row carries it, a feature's body
    // is `<feature uid>.b0`).
    connect(doc->tree, &NgTreeOverlay::selection_changed, this,
            [this, doc](const QModelIndex &index) {
                if (doc->sketcher != nullptr && doc->sketcher->active()) {
                    // A row of the sketch being edited lights up its element in the picture (and what holds it).
                    const QString item = index.isValid() ? index.data(SketchItemRole).toString() : QString();
                    const int slash = item.indexOf(QLatin1Char('/'));
                    if (slash > 0 && item.left(slash) == doc->sketcher->sketch_uid()) {
                        doc->sketcher->select_items({item.mid(slash + 1)});
                    } else if (index.isValid()) {
                        doc->sketcher->select_items({});
                    }
                }
                doc->sel_kind = index.isValid() ? index.data(KindRole).toString() : QString();
                doc->sel_uid = index.isValid() ? index.data(UidRole).toString() : QString();
                doc->sel_label = index.isValid() ? index.data(Qt::DisplayRole).toString() : QString();
                doc->sel_component = index.isValid() ? index.data(ComponentRole).toString() : QString();
                doc->sel_component_name = index.isValid() ? index.data(ComponentNameRole).toString() : QString();
                log_line(QStringLiteral("tree %1 %2 '%3'").arg(doc->sel_kind, doc->sel_uid, doc->sel_label));
                if (move_dock_ != nullptr && move_dock_->isVisible()) {
                    QTimer::singleShot(0, this, [this] { move_retarget(); });
                }
                if (appearance_dock_ != nullptr && appearance_dock_->isVisible()) {
                    QTimer::singleShot(0, this, [this] { appearance_feed(); });
                }
                QString sketch_plane;
                QString construct_uid;   // the row is a plane, axis or point of the part: the picture lights it
                if (index.isValid() && index.data(KindRole).toString() == QLatin1String("datum")) {
                    sketch_plane = index.data(PlaneRole).toString();
                } else if (index.isValid() && index.data(KindRole).toString() == QLatin1String("feature") && !doc->document->is_product()
                           && !index.data(UidRole).toString().isEmpty()) {
                    // A plane made with the Wireframe bar is a plane for a sketch too (the kernel names it by its feature).
                    try {
                        const QJsonObject feature = QJsonDocument::fromJson(QByteArray::fromStdString(
                                                        doc->document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})")
                                                                                 .arg(index.data(UidRole).toString()).toUtf8().constData())))
                                                        .object();
                        if (feature.value(QStringLiteral("type")).toString() == QLatin1String("construction_plane")) {
                            sketch_plane = index.data(UidRole).toString();
                        }
                        if (is_wire_element(feature.value(QStringLiteral("type")).toString()) || feature.value(QStringLiteral("type")).toString() == QLatin1String("coordinate_system")) {
                            construct_uid = index.data(UidRole).toString();
                        }
                    } catch (const KernelError &) {
                    }
                }
                QString clicked_sketch;
                if (doc->sketch_listener && index.isValid() && index.data(KindRole).toString() == QLatin1String("feature") && !index.data(UidRole).toString().isEmpty()) {
                    try {
                        const QString clicked_type = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                                         QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(index.data(UidRole).toString()).toUtf8().constData())))
                                                         .object().value(QStringLiteral("type")).toString();
                        if (clicked_type == QLatin1String("sketch")) {
                            clicked_sketch = index.data(UidRole).toString();
                        }
                    } catch (const KernelError &) {
                    }
                }
                // The command waiting for the element hears of it once the click is over: its preview builds the tree anew,
                // and the row `index` points to - read below and by the next handler - would be gone.
                QTimer::singleShot(0, this, [this, doc, sketch_plane, construct_uid, clicked_sketch] {
                    if (std::find(docs_.begin(), docs_.end(), doc) == docs_.end()) {
                        return;
                    }
                    plane_selected(*doc, sketch_plane);
                    if (!construct_uid.isEmpty() && doc->construction_listener) {
                        doc->construction_listener(construct_uid);
                    }
                    if (!clicked_sketch.isEmpty() && doc->sketch_listener) {
                        doc->sketch_listener(clicked_sketch);
                    }
                });
                QString body;
                if (index.isValid() && (index.data(KindRole).toString() == QLatin1String("occurrence")
                                        || index.data(KindRole).toString() == QLatin1String("component"))) {
                    // A component or a sub-assembly: every body below it.
                    QStringList bodies;
                    const auto collect = [&bodies](auto &&self, const QModelIndex &node) -> void {
                        for (int r = 0; r < node.model()->rowCount(node); ++r) {
                            const QModelIndex child = node.model()->index(r, 0, node);
                            if (child.data(KindRole).toString() == QLatin1String("body")) {
                                bodies << child.data(UidRole).toString();
                            }
                            self(self, child);
                        }
                    };
                    collect(collect, index);
                    const bool placement = index.data(KindRole).toString() == QLatin1String("occurrence");
                    doc->viewer->select_bodies(bodies, placement ? index.data(UidRole).toString() : QString());
                    return;
                }
                if (index.isValid()) {
                    const QString kind = index.data(KindRole).toString();
                    const QString uid = index.data(UidRole).toString();
                    if (kind == QLatin1String("body") || kind == QLatin1String("part_body")) {
                        body = uid;
                    } else if (kind == QLatin1String("feature") && !construct_uid.isEmpty()) {
                        body = QStringLiteral("construct:") + construct_uid;
                    } else if (kind == QLatin1String("feature") && !uid.isEmpty()) {
                        body = uid + QStringLiteral(".b0");
                    } else if (kind == QLatin1String("datum")) {
                        body = QStringLiteral("datum:") + index.data(PlaneRole).toString();
                    }
                }
                if (index.isValid() && !index.data(ContextKeyRole).toString().isEmpty()) {
                    // A row inside another part of the assembly: its element is lit in the picture as well.
                    const QString key = index.data(ContextKeyRole).toString();
                    body = key.startsWith(QLatin1String("ctxbody:")) ? key : QStringLiteral("construct:") + key;
                }
                doc->viewer->select_body(body);
            });
    // A row picked in the tree (a body, a plane ...) unlocks Graphic Properties the same way a pick in the picture does; this is
    // connected after the handler above, so the picture's selection is there when the bar looks at it.
    connect(doc->tree, &NgTreeOverlay::selection_changed, this, [this, doc](const QModelIndex &row) {
        // A constraint picked in the tree: the elements it holds against each other are lit in the picture, and the two components.
        if (row.isValid() && row.data(KindRole).toString() == QLatin1String("constraint")) {
            const QString id = row.data(SketchItemRole).toString();
            const int slash = id.indexOf(QLatin1Char('/'));
            if (id.startsWith(QLatin1String("ground:"))) {
                QTimer::singleShot(0, this, [this, doc, occurrence = id.mid(7)] { light_fixed(*doc, occurrence); });
            } else if (slash > 0) {
                QTimer::singleShot(0, this, [this, doc, set = id.left(slash), number = id.mid(slash + 1).toInt()] { light_constraint(*doc, set, number); });
            }
        } else if (row.isValid() && doc->sketch_item_listener && row.data(SketchItemRole).toString().contains(QLatin1Char('/'))) {
            // A point row of a sketch, for a dialog that waits for one (User Pattern's anchor).
            QTimer::singleShot(0, this, [doc, item = row.data(SketchItemRole).toString()] {
                if (doc->sketch_item_listener) {
                    doc->sketch_item_listener(item);
                }
            });
        } else if (row.isValid() && row.data(KindRole).toString() == QLatin1String("feature") && !row.data(UidRole).toString().isEmpty()) {
            QTimer::singleShot(0, this, [this, doc, uid = row.data(UidRole).toString()] { light_feature_faces(*doc, uid); });
            if (doc->feature_listener) {
                QTimer::singleShot(0, this, [doc, uid = row.data(UidRole).toString()] {
                    if (doc->feature_listener) {
                        doc->feature_listener(uid);
                    }
                });
            }

        } else if (doc->constraint_lit) {
            doc->constraint_lit = false;
            QTimer::singleShot(0, this, [doc] { doc->viewer->drop_picks(); });
        }
        // A kept measure picked in the tree is shown strong, with the elements it measured lit; any other row lets it go.
        QString wanted;
        if (row.isValid() && row.data(KindRole).toString() == QLatin1String("measure")) {
            wanted = row.data(UidRole).toString();
        }
        if (wanted != doc->selected_measure) {
            doc->selected_measure = wanted;
            QTimer::singleShot(0, this, [this, doc] { highlight_measure(*doc); });
        }
        QTimer::singleShot(0, this, [this] { update_graphic_bar(); measure_feed(); });
    });
    connect(doc->viewer, &NgViewer::plane_point_picked, this,
            [this](double x, double y, double z) { measure_plane_point(gp_Pnt(x, y, z)); });
    connect(doc->viewer, &NgViewer::measure_dropped, this, [this] { drop_planes(); });
    connect(doc->viewer, &NgViewer::element_picked, this,
            [this](const QString &, const QString &, int, const QString &text) {
                hint_->setText(QCoreApplication::translate("cadcat", "Selected: %1").arg(text));
            });
    // The command Sketch waits for a plane: a planar face clicked in the view is one.
    connect(doc->viewer, &NgViewer::element_picked, this, [this, doc](const QString &, const QString &kind, int, const QString &) {
        if (kind != QLatin1String("face") || !doc->awaiting_plane || doc->sketcher == nullptr || doc->sketcher->active()) {
            return;
        }
        for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
            if (name.kind == QLatin1String("face") && name.planar) {
                const QString face = QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), name.body}, {QStringLiteral("face"), name.name}})
                                                           .toJson(QJsonDocument::Compact));
                doc->viewer->drop_picks();
                QTimer::singleShot(0, this, [this, doc, face] { start_sketch(*doc, face); });   // after the click is over
                return;
            }
        }
    });
    // A face of a feature picked in the view: its row in the tree is picked; a double click edits the feature.
    const auto row_of_feature = [doc](const QString &uid) -> QModelIndex {
        if (uid.isEmpty() || doc->tree_model == nullptr) {
            return QModelIndex();
        }
        const QModelIndexList rows = doc->tree_model->match(doc->tree_model->index(0, 0), UidRole, uid, 8, Qt::MatchRecursive | Qt::MatchExactly);
        for (const QModelIndex &row : rows) {
            if (row.data(KindRole).toString() == QLatin1String("feature")) {
                return row;
            }
        }
        return QModelIndex();
    };
    connect(doc->viewer, &NgViewer::element_picked, this, [doc, row_of_feature](const QString &, const QString &kind, int, const QString &) {
        if (kind != QLatin1String("face")) {
            return;
        }
        for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            const QString uid = NgViewer::feature_of_names(name.all_names);
            if (row_of_feature(uid).isValid()) {
                QTimer::singleShot(0, doc->tree, [doc, uid] { doc->tree->select_by_data(UidRole, uid); });   // after the body's own pick selected its row
            }
            return;
        }
    });
    // A double click on a part in an assembly (or on another part while one is edited in it) takes you into that part:
    // the first click selected its row, which is then double-clicked.
    const auto into_picked_part = [this, doc]() -> bool {
        const QModelIndex row = doc->tree->selected_index();
        const bool other_part = doc->context != nullptr && !row.data(ContextKeyRole).toString().isEmpty();
        if (!row.isValid() || (!doc->document->is_product() && !other_part)) {
            return false;
        }
        QTimer::singleShot(0, this, [this, doc, row = QPersistentModelIndex(row)] {
            if (row.isValid() && std::find(docs_.begin(), docs_.end(), doc) != docs_.end()) {
                on_tree_double_click(*doc, row);
            }
        });
        return true;
    };
    connect(doc->viewer, &NgViewer::body_double_clicked, this, [into_picked_part] { into_picked_part(); });
    connect(doc->viewer, &NgViewer::face_double_clicked, this, [this, doc, row_of_feature, into_picked_part](const QString &uid) {
        if (into_picked_part()) {
            return;
        }
        const QModelIndex row = row_of_feature(uid);
        if (row.isValid()) {
            QTimer::singleShot(0, this, [this, doc, row = QPersistentModelIndex(row)] {
                if (row.isValid()) {
                    on_tree_double_click(*doc, row);
                }
            });
        }
    });
    connect(doc->viewer, &NgViewer::construction_double_clicked, this, [this, doc](const QString &uid) {
        edit_construction(*doc, uid.startsWith(QLatin1String("ctx:")) ? uid : uid.section(QLatin1Char(':'), 0, 0));   // a line's end: the line
    });
    // What the cursor is over in the view is lit in the tree too.
    connect(doc->viewer, &NgViewer::construction_hovered, this, [doc](const QString &uid) {
        if (uid.startsWith(QLatin1String("ctx:"))) {
            doc->tree->hover_by_data(ContextKeyRole, uid);
        } else {
            doc->tree->hover_by_data(UidRole, uid.section(QLatin1Char(':'), 0, 0));
        }
    });
    // A click in the view lets go of the faces a row of the tree lit.
    connect(doc->viewer, &NgViewer::body_picked, this, [doc](const QString &) {
        if (doc->constraint_lit) {
            doc->constraint_lit = false;
            doc->viewer->drop_held();
        }
    });
    connect(doc->viewer, &NgViewer::body_picked, this, [](const QString &uid) {
        if (!uid.isEmpty()) {
            log_line(QStringLiteral("pick in view %1").arg(uid));
        }
    });
    connect(doc->viewer, &NgViewer::element_picked, this, [](const QString &body, const QString &kind, int, const QString &text) {
        log_line(QStringLiteral("pick in view %1 of %2: %3").arg(kind, body, text));
    });
    connect(doc->viewer, &NgViewer::body_picked, this, [this, doc](const QString &uid) {
        if (uid.startsWith(QLatin1String("ctxbody:"))) {
            // A body of another part of the assembly: lit here, its row lit in the tree.
            doc->viewer->select_body(uid);
            doc->tree->select_by_data(ContextKeyRole, uid);
            hint_->setText(QCoreApplication::translate("cadcat", "Selected: %1").arg(uid.mid(8)));
            return;
        }
        if (uid.startsWith(QLatin1String("construct:"))) {
            // A point, plane or axis the part holds: its row is selected, and a plane waits for a sketch.
            const QString element_uid = uid.mid(10);   // a feature, or an end of its curve ("F5:end")
            const QString feature_uid = element_uid.startsWith(QLatin1String("ctx:")) ? element_uid : element_uid.section(QLatin1Char(':'), 0, 0);
            if (feature_uid.startsWith(QLatin1String("ctx:"))) {
                // A plane, axis or point of another part of the assembly: its row in the tree is selected, its name told.
                const QStringList parts = feature_uid.mid(4).split(QLatin1Char('|'));
                doc->viewer->select_body(uid);
                doc->tree->select_by_data(ContextKeyRole, feature_uid);
                if (doc->tree->selected_index().data(ContextKeyRole).toString() != feature_uid) {
                    select_assembly_row_of(*doc, parts.value(0));   // (a row the tree does not carry: the part's own)
                }
                QString name = parts.value(1);
                if (name.startsWith(QLatin1String("datum:"))) {
                    name = name.mid(6) + QStringLiteral(" plane");
                } else if (NgDocument *part = read_part(parts.value(0))) {
                    try {
                        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(part->query(R"({"query":"timeline"})"))).object();
                        for (const QJsonValue &row : timeline.value(QStringLiteral("features")).toArray()) {
                            if (row.toObject().value(QStringLiteral("uid")).toString() == name) {
                                name = row.toObject().value(QStringLiteral("name")).toString();
                                break;
                            }
                        }
                    } catch (const KernelError &) {
                    }
                }
                hint_->setText(QCoreApplication::translate("cadcat", "Selected: %1 of %2").arg(name, QFileInfo(parts.value(0)).completeBaseName()));
                return;
            }
            QString sketch_plane;
            QString construct_listened;
            try {
                const QJsonObject feature = QJsonDocument::fromJson(QByteArray::fromStdString(
                                                doc->document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(feature_uid).toUtf8().constData())))
                                                .object();
                if (feature.value(QStringLiteral("type")).toString() == QLatin1String("construction_plane")) {
                    sketch_plane = feature_uid;
                }
                if (doc->construction_listener && (is_wire_element(feature.value(QStringLiteral("type")).toString()) || feature.value(QStringLiteral("type")).toString() == QLatin1String("coordinate_system"))) {
                    construct_listened = element_uid;
                }
            } catch (const KernelError &) {
            }
            doc->viewer->select_body(uid);   // lit, and held for whatever asks what is selected (Measure Between)
            doc->tree->select_by_data(UidRole, feature_uid);
            doc->sel_kind = QStringLiteral("feature");
            doc->sel_uid = feature_uid;
            plane_selected(*doc, sketch_plane);
            if (!construct_listened.isEmpty() && doc->construction_listener) {
                doc->construction_listener(construct_listened);
            }
            return;
        }
        plane_selected(*doc, uid.startsWith(QLatin1String("datum:")) ? uid.mid(6) : QString());
        if (uid.startsWith(QLatin1String("datum:"))) {
            doc->tree->select_by_data(PlaneRole, uid.mid(6));
        } else {
            doc->tree->select_placed(UidRole, KindRole, doc->viewer->clicked_path().split(QLatin1Char('/'), Qt::SkipEmptyParts), uid);
        }
    });
    // Several rows selected with Ctrl: all lit in the view (this runs after the one-row handling above).
    connect(doc->tree, &NgTreeOverlay::selection_changed, this, [this, doc](const QModelIndex &) {
        const QStringList rows = tree_features(*doc);
        if (rows.size() < 2 || doc->document->is_product()) {
            return;
        }
        QStringList bodies;
        QStringList wire;
        for (const QString &uid : rows) {
            const QStringList own = bodies_of_feature(*doc->document, uid);
            if (own.isEmpty()) {
                wire << uid;
            } else {
                bodies += own;
            }
        }
        tree_multi_ = true;
        doc->viewer->light_many(bodies, wire);
    });
    // Several elements picked with Ctrl in the view: all their rows lit.
    connect(doc->viewer, &NgViewer::body_picked, this, [this, doc](const QString &) {
        tree_multi_ = false;
        const NgViewer::Preselection held = doc->viewer->preselection();
        QStringList rows;
        for (const QString &uid : held.constructions) {
            rows << uid.section(QLatin1Char(':'), 0, 0);
        }
        for (const NgViewer::PickedName &pick : held.picks) {
            rows << pick.body.section(QLatin1Char('.'), 0, 0);
        }
        rows.removeDuplicates();
        if (rows.size() > 1) {
            doc->tree->select_many_by_data(UidRole, rows);
        }
    });
    connect(doc->viewer, &NgViewer::context_menu_requested, this, [this, doc](const QPoint &global) {
        // While a view's direction is waited for, the menu offers the view as the 3D window shows it.
        if (orientation_.active && orientation_.doc == doc && orientation_.menu) {
            const auto menu = orientation_.menu;   // choosing destroys the wait and this function with it
            menu(global);
            return;
        }
        // A right click on a body or a plane in the picture: the same menu as the tree row of that element.
        const QScopedValueRollback<bool> from_view(menu_from_view_, true);
        const QModelIndex index = doc->tree->selected_index();
        if (index.isValid()) {
            on_tree_menu(*doc, index, global);
        } else {
            QMenu menu(this);   // a face no row of the tree stands for still has its appearance
            add_appearance_menu(menu, *doc, QModelIndex(), true);
            if (!menu.isEmpty()) {
                menu.exec(global);
            }
        }
    });
    doc->viewer->installEventFilter(this);   // the tree follows its resizing
    place_tree(*doc);

    // The documents' area takes the start page's place before the window is made, so that the view is born at its full
    // size (made behind the start page it showed small first, the rest black, until something resized it).
    show_start_page(false);
    doc->window = mdi_->addSubWindow(doc->viewer);
    doc->base_name = name;
    doc->window->setWindowTitle(name);
    doc->window->installEventFilter(this);   // a changed document asks before it closes
    doc->window->resize(qMax(480, mdi_->viewport()->width() / 2),
                        qMax(320, mdi_->viewport()->height() / 2));
    doc->window->setAttribute(Qt::WA_DeleteOnClose);
    doc->window->showMaximized();   // the classic part window fills the MDI area
    QCoreApplication::sendPostedEvents(nullptr, QEvent::Resize);
    doc->viewer->sync_size();

    // Closing the subwindow retires the document with it; the last one
    // gives the program its start page back.
    QMdiSubWindow *window = doc->window;
    connect(doc->window, &QObject::destroyed, this, [this, window] {
        const auto found = std::find_if(docs_.begin(), docs_.end(),
                                        [window](const Doc *other) {
                                            return other->window == window;
                                        });
        if (found == docs_.end()) {
            return;
        }
        (*found)->window = nullptr;   // gone already
        close_drawings_of(*found);   // their sheets stand on this document's kernel
        delete (*found)->context;   // the assembly parked behind a part that was being edited
        delete *found;   // the view left with the window, the kernel's side goes here
        docs_.erase(found);
        if (docs_.empty() && drawings_.empty()) {
            show_start_page(true);
        }
        show_document_name();
    });

    log_line(QStringLiteral("step: window made"));
    load_part_state(*doc);
    log_line(QStringLiteral("step: part state read"));
    if (rename_key_ == nullptr) {
        rename_key_ = new QShortcut(QKeySequence(Qt::Key_F2), this, [this] { rename_selected(); });
    }
    docs_.push_back(doc);
    show_start_page(false);
    mdi_->setActiveSubWindow(doc->window);
    hint_->setText(hint);
    refresh_document(*doc, true);
    log_line(QStringLiteral("step: picture and tree built"));
    show_document_name();
    // Maximising the subwindow above can activate it before this
    // document joins docs_, and then the activation signal finds no
    // document and the later setActiveSubWindow stays silent.  Name
    // the workbench here, where the mapping is surely complete.
    activate_workbench(doc);
    // The new window is in focus now: its tree shows and the others' hide at once, not when the
    // activation signal gets round to it (the old window's tree floated over the new one for a moment).
    on_activation(doc->window);
    return doc;
}

void NgShell::new_document(bool product) {
    std::unique_ptr<NgDocument> document;
    try {
        document = product ? NgDocument::new_product() : NgDocument::new_part();
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    const QString name = product ? QStringLiteral("Product%1").arg(++product_counter_)
                                 : QStringLiteral("Part%1").arg(++part_counter_);
    add_document(std::move(document), name,
                 product ? QCoreApplication::translate("cadcat", "Empty product") : QCoreApplication::translate("cadcat", "Empty part"));
}

bool NgShell::openPath(const QString &requested) {
    // A copy: the File menu gives a reference into the recent files list, which opening changes (remember_recent), so
    // the path read after it was garbage - the window lost its name and a STEP assembly was not split into its parts.
    const QString path = requested;
    log_line(QStringLiteral("open file %1").arg(path));
    // The ring at once: left to itself Windows shows it only when the window has not answered for some seconds.
    QApplication::setOverrideCursor(Qt::WaitCursor);
    auto busy = qScopeGuard([] { QApplication::restoreOverrideCursor(); });
    // A drawing file whose model is not where it says: asked where it is now.
    if (is_drawing_file(path)) {
        return find_drawing_model(path) && open_drawing_file(path);
    }
    std::unique_ptr<NgDocument> document;
    // A neutral file's free points: the kernel reads bodies only, so they are read beside it.
    const bool cad = is_cad_import_file(path);   // another CAD system's design, replayed with its history
    const QVector<FilePoint> points = cad ? QVector<FilePoint>() : file_points(path);
    const QVector<FilePlane> planes = cad ? QVector<FilePlane>() : file_planes(path);
    const QVector<FileCurve> curves = cad ? QVector<FileCurve>() : file_curves(path);
    const QVector<FileFrame> frames = cad ? QVector<FileFrame>() : file_frames(path);
    QJsonObject import_report;
    const QTemporaryDir kernel_folder;   // a STEP assembly's copy without its point sets, while the kernel reads it
    try {
        // A neutral file is imported, a CADCAT file opened.
        const QString suffix = QFileInfo(path).suffix().toLower();
        const bool neutral = suffix == QLatin1String("stp") || suffix == QLatin1String("step")
                             || suffix == QLatin1String("igs") || suffix == QLatin1String("iges")
                             || suffix == QLatin1String("brep") || suffix == QLatin1String("brp") || suffix == QLatin1String("stl");
        try {
            document = cad       ? NgDocument::import_cad(path.toStdString(), &import_report)
                       : neutral ? NgDocument::import_file(kernel_input(path, kernel_folder.path()).toStdString())
                                 : NgDocument::open(path.toStdString());
            log_line(QStringLiteral("step: file read"));
        } catch (const KernelError &) {
            if (points.isEmpty() && planes.isEmpty() && curves.isEmpty() && frames.isEmpty()) {
                throw;
            }
            document = NgDocument::new_part();   // a file of points alone: a part to hold them
        }
    } catch (const KernelError &error) {
        busy.dismiss();
        QApplication::restoreOverrideCursor();   // the message has the usual arrow
        report_error(QString::fromUtf8(QFileInfo(path).fileName().toUtf8().constData()) +
                     QStringLiteral(": ") + QString::fromStdString(error.what()));
        return false;
    }
    remember_recent(path);
    QTimer::singleShot(0, this, [] { log_line(QStringLiteral("step: window answers again")); });
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_WALK")) {
        QTimer::singleShot(1500, this, [this] { debug_walk(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SKETCHPROJ")) {
        QTimer::singleShot(1500, this, [this] { debug_sketch_projection(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_SPIRAL")) {
        QTimer::singleShot(1500, this, [this] { debug_spiral(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_RIB")) {
        QTimer::singleShot(1500, this, [this] { debug_rib(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_HELIX")) {
        QTimer::singleShot(1500, this, [this] { debug_helix(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_REVOLVE")) {
        QTimer::singleShot(1500, this, [this] { debug_revolve(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_EXTRACT")) {
        QTimer::singleShot(1500, this, [this] { debug_extract(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_OFFSET")) {
        QTimer::singleShot(2500, this, [this] { debug_offset(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_INTERSECT")) {
        QTimer::singleShot(2500, this, [this] { debug_intersect(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_PROJECT")) {
        QTimer::singleShot(2500, this, [this] { debug_project(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_OPENPART")) {
        QTimer::singleShot(2500, this, [this] { debug_open_part(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_ASMAXIS")) {
        QTimer::singleShot(2500, this, [this] { debug_asm_axis(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_REGIONS")) {
        QTimer::singleShot(1500, this, [this] { debug_regions(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_WALL")) {
        QTimer::singleShot(1500, this, [this] { debug_wall(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_WORKOBJ")) {
        QTimer::singleShot(1500, this, [this] { debug_workobj(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_AXIS")) {
        QTimer::singleShot(2500, this, [this] { debug_axis(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_ASM")) {
        QTimer::singleShot(2500, this, [this] { debug_assembly(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_BOOLEAN")) {
        QTimer::singleShot(2500, this, [this] { debug_boolean(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_THICKNESS")) {
        QTimer::singleShot(2500, this, [this] { debug_thickness(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CLOSE")) {
        QTimer::singleShot(2500, this, [this] { debug_close(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_THICK")) {
        QTimer::singleShot(2500, this, [this] { debug_thick(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_PATTERN")) {
        QTimer::singleShot(2500, this, [this] { debug_pattern(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_USERPATTERN")) {
        QTimer::singleShot(2500, this, [this] { debug_user_pattern(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_ASMUPDATE")) {
        QTimer::singleShot(2500, this, [this] { debug_assembly_update(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CURVEPATTERN")) {
        QTimer::singleShot(2500, this, [this] { debug_curve_pattern(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MIRROR")) {
        QTimer::singleShot(2500, this, [this] { debug_mirror(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_TRANSLATE")) {
        QTimer::singleShot(2500, this, [this] { debug_translate(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_CONNECT")) {
        QTimer::singleShot(2500, this, [this] { debug_connect(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_LOFT")) {
        QTimer::singleShot(2500, this, [this] { debug_loft(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MULTI")) {
        QTimer::singleShot(1500, this, [this] { debug_multi(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_GRAPHICS")) {
        QTimer::singleShot(1200, this, [this] { debug_graphics(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_PASTE")) {
        QTimer::singleShot(1500, this, [this] { debug_paste(); });
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_MEASURE")) {
        QTimer::singleShot(1500, this, [this] { debug_measure(); });
    }
    // An imported neutral file is named after its product, without the extension (the classic way).
    const QString suffix_now = QFileInfo(path).suffix().toLower();
    const bool imported = !is_design_file(path);
    Doc *made = add_document(std::move(document), imported ? QFileInfo(path).completeBaseName() : QFileInfo(path).fileName(),
                             QStringLiteral("%1 %2").arg(imported ? QCoreApplication::translate("cadcat", "Imported") : QCoreApplication::translate("cadcat", "Opened"),
                                                         QFileInfo(path).fileName()));
    if (made != nullptr && is_drawing_file(path)) {
        open_first_drawing(*made);
    }
    if (made != nullptr && cad) {
        show_import_report(QFileInfo(path).fileName(), import_report);
    }
    if (imported && !cad && made != nullptr && !made->document->is_product()) {
        surfaces_into_set(*made);
    }
    if (imported && !cad && made != nullptr && made->document->is_product()) {
        // The window laid out at its full size and painted before the split takes its moment (no input meanwhile).
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        made->viewer->sync_size();
        log_line(QStringLiteral("view %1 x %2, picture %3 x %4 before the split").arg(made->viewer->width()).arg(made->viewer->height())
                     .arg(made->viewer->picture_size().width()).arg(made->viewer->picture_size().height()));
        // The parts as documents of their own; each gets the file's points, planes, curves and axis systems of its own.
        QVector<FilePoint> own_points = points;
        QVector<FilePlane> own_planes = planes;
        QVector<FileCurve> own_curves = curves;
        QVector<FileFrame> own_frames = frames;
        assign_parts(path, own_points, own_planes, own_curves, own_frames);
        split_into_session(*made, QFileInfo(path).completeBaseName(), [&](NgDocument &part, const QString &component) {
            const auto of = [&component](const auto &all) {
                std::decay_t<decltype(all)> own;
                for (const auto &element : all) {
                    if (element.part == component) {
                        own.append(element);
                    }
                }
                return own;
            };
            const auto p = of(own_points);
            const auto l = of(own_planes);
            const auto c = of(own_curves);
            const auto f = of(own_frames);
            if (p.isEmpty() && l.isEmpty() && c.isEmpty() && f.isEmpty()) {
                return false;
            }
            add_file_elements(part, p, l, c, f);
            log_line(QStringLiteral("import: %1 gets %2 points, %3 planes, %4 curves, %5 axis systems")
                         .arg(component).arg(p.size()).arg(l.size()).arg(c.size()).arg(f.size()));
            return true;
        });
    }
    if (imported && !cad && !(points.isEmpty() && planes.isEmpty() && curves.isEmpty() && frames.isEmpty()) && made != nullptr && !made->document->is_product()) {
        import_points(*made, points, planes, curves);
        if (!frames.isEmpty()) {
            add_file_elements(*made->document, {}, {}, {}, frames);
            rebuild_tree(*made);
        }
        hint_->setText(QCoreApplication::translate("cadcat", "Imported %1: %2 point(s), %3 curve(s), %4 plane(s)").arg(QFileInfo(path).fileName())
                           .arg(points.size()).arg(curves.size()).arg(planes.size()));
        // The view is not drawn yet: it takes the points in once it is.
        QTimer::singleShot(300, made->viewer, [viewer = made->viewer] { viewer->fit_all(); });
    }
    return true;
}

// What an import of another CAD system's design brought in and what it could not: the kernel's counts and notices. Said
// only when something is left out or wrong; a clean import is told on the hint line.
void NgShell::show_import_report(const QString &file, const QJsonObject &report) {
    QStringList lines;
    int worst = 0;   // 1 warning, 2 error
    for (const QJsonValue &value : report.value(QStringLiteral("notices")).toArray()) {
        const QJsonObject notice = value.toObject();
        const QString level = notice.value(QStringLiteral("level")).toString();
        if (level == QLatin1String("info")) {
            continue;
        }
        worst = std::max(worst, level == QLatin1String("error") ? 2 : 1);
        lines << QStringLiteral("- ") + notice.value(QStringLiteral("message")).toString();
    }
    const int items = report.value(QStringLiteral("items")).toInt();
    log_line(QStringLiteral("import %1: %2 items, %3 notices").arg(file).arg(items).arg(lines.size()));
    if (lines.isEmpty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Imported %1").arg(file));
        return;
    }
    QMessageBox box(worst == 2 ? QMessageBox::Critical : QMessageBox::Warning, QCoreApplication::translate("cadcat", "Import"),
                    QCoreApplication::translate("cadcat", "%1 was imported, but not everything came in as it was made:").arg(file), QMessageBox::Ok, this);
    box.setInformativeText(lines.join(QLatin1Char('\n')));
    box.exec();
}

void NgShell::open_document() {
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Open"), QString(),
        QCoreApplication::translate("cadcat", "Modeleta designs (*.mlpart *.mlasm *.mldrw *.mitpart *.mitproduct *.mitcad);;All files (*)"));
    if (!path.isEmpty()) {
        openPath(path);
    }
}

// File > Import: what other CAD systems made, built again here (the kernel replays the history of the parametric ones),
// and the neutral files. Open reads Modeleta's own files only.
void NgShell::import_document() {
    const QString path = QFileDialog::getOpenFileName(
        this, QCoreApplication::translate("cadcat", "Import"), QString(),
        QCoreApplication::translate("cadcat",
            "All importable files (*.f3d *.f3z *.ipt *.iam *.fcstd *.solidcraft *.solvecraft *.sc *.stp *.step *.igs *.iges *.brep *.brp *.stl);;"
            "Fusion 360 (*.f3d *.f3z);;Inventor (*.ipt *.iam);;FreeCAD (*.FCStd);;SolidCraft (*.solidcraft *.solvecraft *.sc);;"
            "STEP, IGES, BREP (*.stp *.step *.igs *.iges *.brep *.brp);;STL (*.stl);;All files (*)"));
    if (!path.isEmpty()) {
        openPath(path);
    }
}

bool NgShell::save_document(bool as) {
    Doc *doc = working_doc();
    if (doc == nullptr) {
        return false;   // nothing open: nothing to save (version 0.1 makes no new part for it)
    }
    return save_doc(*doc, as);
}

bool NgShell::save_doc(Doc &doc, bool as) {
    if (dress_ != nullptr && dress_doc() == &doc && !dress_accept()) {
        return false;
    }
    if (QDialog *form = previewing_form(doc)) {
        if (auto *ok = form->findChild<QPushButton *>(QStringLiteral("form_ok"))) {
            ok->click();
        }
        if (previewing_form(doc) != nullptr) {
            return false;   // the panel says why it could not finish
        }
    }
    if (hole_ != nullptr && hole_doc() == &doc && !hole_accept()) {
        return false;   // what is saved is what is seen
    }
    if (doc.document->drawing_file()) {
        return save_drawing(doc, as);
    }
    QString path = QString::fromStdString(doc.document->path());
    if (in_session(path)) {
        const bool root = is_session_root(path);
        if (!root && !as) {
            // A part or sub-assembly of an imported assembly not saved yet: kept in the session, where its assembly links it.
            try {
                save_part_state(doc, path);
                doc.document->save_as(path.toStdString());
                mark_session_edited(path);
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
                return false;
            }
            update_titles();
            hint_->setText(QCoreApplication::translate("cadcat", "%1 kept in the session: save its assembly to keep it on the disk").arg(doc.base_name));
            refresh_linking_products(&doc);
            return true;
        }
        if (root) {
            // The imported assembly leaves the session: asked where, its parts go with it.
            const QString start = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(QFileInfo(path).fileName());
            const QString chosen = qEnvironmentVariableIsSet("MODELETA_DEBUG_SAVE_AS")
                                       ? qEnvironmentVariable("MODELETA_DEBUG_SAVE_AS")
                                       : QFileDialog::getSaveFileName(this, QStringLiteral("Save"), start,
                                                                      QCoreApplication::translate("cadcat", "Assembly (*.mlasm)"));
            if (chosen.isEmpty()) {
                return false;
            }
            return save_out_of_session(doc, chosen);
        }
        path.clear();   // a session file saved as: a file of its own, wherever the user puts it
    }
    const QString previous_file = path;   // what the copies in other windows may point at
    if (as || path.isEmpty()) {
        // The name the root of the tree was given (its Part Number) is what the file is offered under.
        const QString proposed = suggested_file_name(doc);
        QString start = path;
        if (path.isEmpty()) {
            start = !proposed.isEmpty() ? proposed
                                        : QStringLiteral("untitled.") + design_suffix(doc.document->is_product());
        } else if (!proposed.isEmpty()) {
            start = QFileInfo(path).absoluteDir().filePath(proposed);   // the same folder, the new name
        } else {
            start = with_new_suffix(path);   // a CADCAT file is offered under Modeleta's extension
        }
        path = qEnvironmentVariableIsSet("MODELETA_DEBUG_SAVE_AS") ? qEnvironmentVariable("MODELETA_DEBUG_SAVE_AS")   // a check: no dialog
                                                                 : QFileDialog::getSaveFileName(
            this, QStringLiteral("Save"), start,
            doc.document->is_product() ? QCoreApplication::translate("cadcat", "Assembly (*.mlasm);;Part (*.mlpart);;Design (*.mitcad)")
                                       : QCoreApplication::translate("cadcat", "Part (*.mlpart);;Assembly (*.mlasm);;Design (*.mitcad)"));
        if (path.isEmpty()) {
            return false;
        }
    } else if (doc.document->is_product()) {
        // A product's Save saves its changed parts that stand open in windows of their own (the classic
        // Save All for the product): they go first, the product refers to their files.
        try {
            const QJsonObject components =
                QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"components"})")))
                    .object();
            for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
                const QString link = value.toObject().value(QStringLiteral("link")).toString();
                if (link.isEmpty()) {
                    continue;
                }
                const QString wanted = QFileInfo(QFileInfo(path).dir().filePath(link)).absoluteFilePath();
                for (Doc *other : docs_) {
                    if (other != &doc && other->document->modified()
                        && QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath() == wanted) {
                        save_doc(*other, false);
                    }
                }
            }
        } catch (const KernelError &) {
        }
    }
    if (doc.document->is_product() && !as) {
        // The parts of this assembly edited in its window: saved first, and the assembly takes their files again.
        for (auto &waiting : doc.parts) {
            try {
                if (waiting.second.document->modified() && !waiting.second.document->path().empty()) {
                    waiting.second.document->save_as(waiting.second.document->path());
                }
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
                return false;
            }
        }
        try {
            doc.document->command(R"({"cmd":"update_link"})");
        } catch (const KernelError &) {
        }
    }
    try {
        save_part_state(doc, path);
        doc.document->save_as(path.toStdString());
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return false;
    }
    doc.base_name = QFileInfo(path).fileName();
    remember_recent(path);
    hint_->setText(QCoreApplication::translate("cadcat", "Saved %1").arg(QFileInfo(path).fileName()));
    if (!previous_file.isEmpty() && QFileInfo(previous_file).absoluteFilePath() != QFileInfo(path).absoluteFilePath()) {
        // Classic CAD: a link points at a file. Saved under another name, the part leaves the links on the old file; they hold
        // while it is there and break when it goes. Desk points them at the new one.
        int pointing = 0;
        for (Doc *other : docs_) {
            for (const Doc::ExtLink &link : other->ext_links) {
                pointing += QFileInfo(link.path).absoluteFilePath() == QFileInfo(previous_file).absoluteFilePath() ? 1 : 0;
            }
        }
        if (pointing > 0) {
            hint_->setText(QCoreApplication::translate("cadcat", "Saved %1. %2 link(s) still point at %3: File > Desk... points them at the new file")
                               .arg(QFileInfo(path).fileName()).arg(pointing).arg(QFileInfo(previous_file).fileName()));
        }
    }
    update_titles();
    show_document_name();
    for (Doc *other : docs_) {
        if (other != &doc && !other->document->is_product() && !other->ext_links.isEmpty()) {
            auto_synchronize(*other);   // what points at this file and is automatic follows what was just saved
        }
    }
    refresh_linking_products(&doc);
    return true;
}

bool NgShell::is_session_root(const QString &path) const {
    return session_roots_.contains(QFileInfo(path).absoluteFilePath());
}

void NgShell::mark_session_edited(const QString &path) {
    if (in_session(path)) {
        session_edited_.insert(QFileInfo(path).absolutePath());
    }
}

void NgShell::keep_session(Doc &doc) {
    const QString path = QString::fromStdString(doc.document->path());
    if (in_session(path) && !is_session_root(path) && doc.document->modified()) {
        save_doc(doc, false);   // a temporary file: nothing of the user's is written
    }
}

void NgShell::refresh_session_files() {
    // An assembly takes a sub-assembly from the sub-assembly's file, which holds its parts as they were when it was
    // written: so the files of the session are read again from the bottom (a pass for each level of nesting).
    const auto open_one = [this](const QString &path) -> NgDocument * {
        const auto same = [&path](const NgDocument &d) { return QFileInfo(QString::fromStdString(d.path())) == QFileInfo(path); };
        for (Doc *doc : docs_) {
            if (same(*doc->document)) {
                return doc->document.get();
            }
            if (doc->context != nullptr && same(*doc->context->document)) {
                return doc->context->document.get();
            }
            for (const auto &waiting : doc->parts) {
                if (same(*waiting.second.document)) {
                    return waiting.second.document.get();
                }
            }
        }
        return nullptr;
    };
    QStringList files;
    // Only in a folder whose assembly is still a temporary one and where something was saved: elsewhere the files are
    // as the split wrote them, or nobody reads them any more (saved out), and each takes seconds to open.
    QSet<QString> stale;
    for (const QString &root : session_roots_) {
        const QString folder = QFileInfo(root).absolutePath();
        if (session_edited_.contains(folder)) {
            stale.insert(folder);
        }
    }
    QDirIterator found(session_root(), {QStringLiteral("*.mlasm")}, QDir::Files, QDirIterator::Subdirectories);
    while (found.hasNext()) {
        const QString path = found.next();
        if (!is_session_root(path) && stale.contains(QFileInfo(path).absolutePath())) {
            files << path;
        }
    }
    for (qsizetype pass = 0; pass < qMin<qsizetype>(files.size(), 4); ++pass) {
        for (const QString &path : files) {
            try {
                std::unique_ptr<NgDocument> closed;
                NgDocument *document = open_one(path);
                if (document == nullptr) {
                    closed = NgDocument::open(path.toStdString());
                    document = closed.get();
                }
                document->command(R"({"cmd":"update_link"})");
                if (closed != nullptr || document->modified()) {
                    document->save_as(path.toStdString());
                }
            } catch (const KernelError &error) {
                log_line(QStringLiteral("session: %1 not read again: %2").arg(path, QString::fromStdString(error.what())));
            }
        }
    }
}

bool NgShell::session_unsaved(const Doc &doc) const {
    const NgDocument *assembly = doc.context != nullptr ? doc.context->document.get()
                                 : doc.document->is_product() ? doc.document.get() : nullptr;
    if (assembly == nullptr) {
        return false;
    }
    const QString path = QString::fromStdString(assembly->path());
    return is_session_root(path) && session_edited_.contains(QFileInfo(path).absolutePath());
}

QString NgShell::session_root() const {
    return QDir(QDir::tempPath()).filePath(QStringLiteral("Modeleta-session-%1").arg(QCoreApplication::applicationPid()));
}

bool NgShell::in_session(const QString &path) const {
    if (path.isEmpty()) {
        return false;
    }
    const QString root = QDir::cleanPath(QFileInfo(session_root()).absoluteFilePath());
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(root + QLatin1Char('/'), Qt::CaseInsensitive);
}

namespace {

// The sub-assemblies the kernel does not make a file of: those that place a part more than once (screws), directly or
// below. Such a one stays inside its assembly; its parts are files of their own all the same.
QSet<QString> repeating_components(const QJsonArray &occurrences) {
    QSet<QString> repeating;
    const auto inside = [](auto &&self, const QJsonArray &nodes, QStringList &out) -> void {
        for (const QJsonValue &value : nodes) {
            out << value.toObject().value(QStringLiteral("component")).toString();
            self(self, value.toObject().value(QStringLiteral("children")).toArray(), out);
        }
    };
    const auto find = [&repeating, &inside](auto &&self, const QJsonArray &nodes) -> void {
        for (const QJsonValue &value : nodes) {
            const QJsonObject node = value.toObject();
            const QJsonArray children = node.value(QStringLiteral("children")).toArray();
            QStringList below;
            inside(inside, children, below);
            if (QSet<QString>(below.begin(), below.end()).size() < below.size()) {
                repeating.insert(node.value(QStringLiteral("component")).toString());
            }
            self(self, children);
        }
    };
    find(find, occurrences);
    return repeating;
}

// A component's name as a file name: a STEP may name one "=>[0:1:1:214]".
QString file_name_of(const QString &name) {
    QString out;
    for (const QChar &c : name) {
        out += c < QLatin1Char(' ') || QStringLiteral("<>:\"/\\|?*").contains(c) ? QLatin1Char('_') : c;
    }
    out = out.trimmed();
    while (out.endsWith(QLatin1Char('.'))) {
        out.chop(1);
    }
    return out.isEmpty() ? QStringLiteral("Part") : out.left(120);
}

// Above this many components an import is not split into files at once (minutes for a mould): a part is made a file when it is
// first opened or saved. The tree shows the same rows either way (NgTreeModel).
const int kSplitAtImport = qEnvironmentVariableIsSet("MODELETA_DEBUG_SPLIT_LIMIT") ? qEnvironmentVariableIntValue("MODELETA_DEBUG_SPLIT_LIMIT") : 60;

}  // namespace

void NgShell::split_into_session(Doc &doc, const QString &stem, const std::function<bool(NgDocument &, const QString &)> &fill) {
    // A folder of its own for this assembly (two imports of the same file do not meet).
    QDir root(session_root());
    root.mkpath(QStringLiteral("."));
    QString name = stem.isEmpty() ? QStringLiteral("Assembly") : file_name_of(stem);
    QString folder = root.filePath(name);
    for (int n = 2; QFileInfo::exists(folder); ++n) {
        folder = root.filePath(QStringLiteral("%1_%2").arg(name).arg(n));
    }
    QDir().mkpath(folder);
    const auto undo_depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})")))
            .object().value(QStringLiteral("undo_depth")).toInt();
    };
    int depth_before = -1;
    try {
        // The undo depth before the split: its steps become one with the import.
        depth_before = undo_depth();
        const QJsonObject components =
            QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"components"})"))).object();
        // As Save Management does: a component holding placements is a sub-assembly, the deepest written first so that a
        // sub-assembly's file links its parts' files.
        QSet<QString> holders;
        QHash<QString, int> depths;
        const auto walk = [&holders, &depths](auto &&self, const QJsonArray &nodes, int depth) -> void {
            for (const QJsonValue &value : nodes) {
                const QJsonObject node = value.toObject();
                const QString component = node.value(QStringLiteral("component")).toString();
                depths[component] = qMax(depths.value(component, 0), depth);
                if (!node.value(QStringLiteral("children")).toArray().isEmpty()) {
                    holders.insert(component);
                }
                self(self, node.value(QStringLiteral("children")).toArray(), depth + 1);
            }
        };
        walk(walk, components.value(QStringLiteral("occurrences")).toArray(), 0);
        // The kernel does not make a file of a sub-assembly that places a part in it more than once (screws): such a
        // sub-assembly stays inside the assembly, its parts are files of their own all the same.
        const QSet<QString> repeating = repeating_components(components.value(QStringLiteral("occurrences")).toArray());
        struct Row {
            QString uid, name, kind, component;
            int depth = 0;
        };
        QVector<Row> rows;
        QSet<QString> taken;
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            const QJsonObject component = value.toObject();
            const QString uid = component.value(QStringLiteral("uid")).toString();
            if (uid == QLatin1String("C0") || !component.value(QStringLiteral("link")).toString().isEmpty() || repeating.contains(uid)) {
                continue;   // the root is the assembly itself; a linked one has its file already
            }
            Row row;
            row.uid = uid;
            row.component = component.value(QStringLiteral("name")).toString();
            row.kind = holders.contains(uid) ? QStringLiteral("product") : QStringLiteral("part");
            row.depth = depths.value(uid, 0);
            const QString base = file_name_of(component.value(QStringLiteral("name")).toString());
            row.name = base + QLatin1Char('.') + design_suffix(row.kind == QLatin1String("product"));
            for (int n = 2; taken.contains(row.name.toLower()); ++n) {
                row.name = QStringLiteral("%1_%2.%3").arg(base).arg(n).arg(design_suffix(row.kind == QLatin1String("product")));
            }
            taken.insert(row.name.toLower());
            rows.append(row);
        }
        if (rows.size() > kSplitAtImport) {
            QDir().rmdir(folder);
            log_line(QStringLiteral("session: %1 not split, %2 components: a part gets its file when opened").arg(name).arg(rows.size()));
            return;
        }
        std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.depth > b.depth; });
        for (const Row &row : rows) {
            const QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("save_component_as_design")},
                                      {QStringLiteral("component"), row.uid},
                                      {QStringLiteral("path"), QDir(folder).filePath(row.name)},
                                      {QStringLiteral("replace"), true},
                                      {QStringLiteral("kind"), row.kind},
                                      {QStringLiteral("base"), folder}};
            doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
            if (fill && row.kind == QLatin1String("part")) {
                const QString part_file = QDir(folder).filePath(row.name);
                try {
                    const std::unique_ptr<NgDocument> part = NgDocument::open(part_file.toStdString());
                    if (fill(*part, row.component)) {
                        part->save_as(part_file.toStdString());
                    }
                } catch (const KernelError &error) {
                    log_line(QStringLiteral("import: elements of %1 are left out: %2").arg(row.component, QString::fromStdString(error.what())));
                }
            }
        }
        const QString file = QDir(folder).filePath(name + QLatin1Char('.') + design_suffix(true));
        if (depth_before > 0) {   // into the import's own step: nothing of the split to undo on its own
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")},
                                                           {QStringLiteral("depth"), depth_before - 1},
                                                           {QStringLiteral("label"), QStringLiteral("Import")}}).toStdString());
        }
        save_part_state(doc, file);
        doc.document->save_as(file.toStdString());
        doc.document->command(R"({"cmd":"update_link"})");   // the parts read from their files, as after a Save
        doc.base_name = name + QLatin1Char('.') + design_suffix(true);
        session_roots_.insert(QFileInfo(file).absoluteFilePath());
        log_line(QStringLiteral("session: %1 parts of %2 in %3").arg(rows.size()).arg(name, folder));
    } catch (const KernelError &error) {
        log_line(QStringLiteral("session: %1 stays one file: %2").arg(name, QString::fromStdString(error.what())));
        // Half split is worse than not at all (links into a folder that goes with the program): back to the import.
        try {
            for (int i = 0; depth_before >= 0 && i < 1000 && undo_depth() > depth_before; ++i) {
                doc.document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &undo_error) {
            log_line(QStringLiteral("session: %1 could not be taken back: %2").arg(name, QString::fromStdString(undo_error.what())));
        }
        refresh_document(doc, false);
        rebuild_tree(doc);
        return;
    }
    refresh_document(doc, false);
    rebuild_tree(doc);
    update_titles();
    QTimer::singleShot(0, this, [this] { update_titles(); });   // after the window's own title from opening the file
}

bool NgShell::save_out_of_session(Doc &doc, const QString &path) {
    // The session folder's files go beside the assembly under their names: the links (relative, as written there) find
    // them. A part open in a window is saved there from its window (what it holds now), the others copied.
    const QString from_path = QString::fromStdString(doc.document->path());
    const QDir from = QFileInfo(from_path).absoluteDir();
    const QDir to = QFileInfo(path).absoluteDir();
    QStringList files = from.entryList({QStringLiteral("*.") + design_suffix(false), QStringLiteral("*.") + design_suffix(true)}, QDir::Files);
    files.removeAll(QFileInfo(from_path).fileName());
    QStringList clashes;
    for (const QString &file : files) {
        if (QFileInfo::exists(to.filePath(file))) {
            clashes << file;
        }
    }
    if (!clashes.isEmpty() && !qEnvironmentVariableIsSet("MODELETA_DEBUG_SAVE_AS")
        && QMessageBox::question(this, QStringLiteral("Modeleta"),
                                 QCoreApplication::translate("cadcat", "%1 already has these files:\n%2\nReplace them with the assembly's parts?")
                                     .arg(QDir::toNativeSeparators(to.absolutePath()), clashes.join(QLatin1Char('\n'))))
               != QMessageBox::Yes) {
        return false;
    }
    for (const QString &file : files) {
        const QString was = from.filePath(file);
        const QString now = to.filePath(file);
        Doc *open = nullptr;
        for (Doc *other : docs_) {
            if (other != &doc && QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath() == QFileInfo(was).absoluteFilePath()) {
                open = other;
            }
        }
        try {
            if (open != nullptr) {
                save_part_state(*open, now);
                open->document->save_as(now.toStdString());
                open->base_name = file;
            } else {
                QFile::remove(now);
                if (!QFile::copy(was, now)) {
                    report_error(QCoreApplication::translate("cadcat", "%1 could not be written").arg(QDir::toNativeSeparators(now)));
                    return false;
                }
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return false;
        }
    }
    try {
        save_part_state(doc, path);
        doc.document->save_as(path.toStdString());
        doc.document->command(R"({"cmd":"update_link"})");   // the parts read from beside it now
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return false;
    }
    doc.base_name = QFileInfo(path).fileName();
    session_roots_.remove(from.absoluteFilePath(QFileInfo(from_path).fileName()));
    session_edited_.remove(from.absolutePath());
    remember_recent(path);
    refresh_document(doc, false);
    rebuild_tree(doc);
    update_titles();
    show_document_name();
    hint_->setText(QCoreApplication::translate("cadcat", "Saved %1 and its %2 part file(s)").arg(doc.base_name).arg(files.size()));
    log_line(QStringLiteral("session: %1 saved with %2 files").arg(path).arg(files.size()));
    return true;
}

void NgShell::refresh_linking_products(const Doc *saved) {
    // The classic session: a product that links a file shows what the file holds now. The trees read the
    // linked files from disk, so they are read again once a file is written.
    refresh_session_files();
    for (Doc *other : docs_) {
        // The assembly takes the part's file again: its bodies, its tree (classic CAD: Update after the part was saved). It may be
        // the window's own document or the one parked behind the part being edited there.
        NgDocument *assembly = other->document->is_product() ? other->document.get()
                               : other->context != nullptr   ? other->context->document.get() : nullptr;
        if (assembly == nullptr || assembly->path().empty() || (other == saved && assembly == other->document.get())) {
            continue;
        }
        try {
            assembly->command(R"({"cmd":"update_link"})");
        } catch (const KernelError &) {
        }
        if (assembly == other->document.get()) {
            refresh_document(*other, false);
        } else {
            refresh_context(*other);   // the part's window shows the assembly around it
            rebuild_tree(*other);
        }
    }
}

void NgShell::update_titles() {
    for (Doc *doc : docs_) {
        bool changed = doc->document->modified();
        if (doc->context != nullptr) {
            changed = changed || doc->context->document->modified();
        }
        for (const auto &waiting : doc->parts) {
            changed = changed || waiting.second.document->modified();
        }
        const bool session = in_session(QString::fromStdString(doc->document->path()));
        doc->window->setWindowTitle(doc->base_name + (session ? QCoreApplication::translate("cadcat", " (not saved)") : QString())
                                    + (changed ? QStringLiteral(" *") : QString()));
    }
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.owner->document->drawing_file()) {
            const bool unsaved = in_session(QString::fromStdString(drawing.owner->document->path()));
            drawing.window->setWindowTitle(QStringLiteral("%1 - %2%3").arg(drawing.owner->base_name
                                               + (unsaved ? QCoreApplication::translate("cadcat", " (not saved)") : QString())
                                               + (drawing.owner->document->model_stale()
                                                      ? QCoreApplication::translate("cadcat", " (model changed)") : QString()), drawing.content->name(),
                                           drawing.owner->document->modified() ? QStringLiteral(" *") : QString()));
        }
    }
}

bool NgShell::confirm_close(Doc &doc) {
    // What stands in this window: the document shown, the assembly parked behind it, and the parts opened in it earlier.
    QStringList changed_names;
    QVector<NgDocument *> others;   // the ones other than the document shown
    if (doc.document->modified()) {
        changed_names.append(doc.base_name);
    }
    if (doc.context != nullptr && doc.context->document->modified()) {
        changed_names.append(doc.context->base_name);
        others.append(doc.context->document.get());
    }
    for (const auto &waiting : doc.parts) {
        if (waiting.second.document->modified()) {
            changed_names.append(QFileInfo(waiting.first).fileName());
            others.append(waiting.second.document.get());
        }
    }
    if (session_unsaved(doc) && !doc.document->modified()) {
        changed_names.append(doc.context != nullptr ? doc.context->base_name : doc.base_name);
    }
    if (changed_names.isEmpty()) {
        return true;
    }
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, QStringLiteral("Modeleta"), QCoreApplication::translate("cadcat", "%1 has changed. Save it?").arg(changed_names.join(QStringLiteral(", "))),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
        return false;
    }
    if (answer == QMessageBox::Save) {
        (void)others;   // all of them, in order: the parts before the assembly that links them
        if (!save_window_session(doc)) {
            return false;
        }
        if (doc.context != nullptr && session_unsaved(doc)) {
            leave_part(doc);   // back to the assembly, which leaves the session with its parts
        }
        if ((doc.document->modified() || session_unsaved(doc)) && !save_doc(doc, false)) {
            return false;   // a document never saved: its file is asked for
        }
    }
    return true;   // Save done, or Discard
}

void NgShell::save_all() {
    for (Doc *doc : drawing_docs_) {
        if (doc->document->modified() && !save_drawing(*doc, false)) {
            return;
        }
    }
    // Parts first, in every window (also the parts of an assembly edited in its window), then the assemblies.
    for (Doc *doc : docs_) {
        if (!doc->document->is_product() && !save_window_session(*doc)) {
            return;
        }
    }
    for (Doc *doc : docs_) {
        if (doc->document->is_product() && !save_window_session(*doc)) {
            return;
        }
    }
    refresh_linking_products(nullptr);
}

namespace {

// Whether a part's saved state (part_state) holds copies With Link: only such parts are opened by an assembly's Update.
bool has_external_links(NgDocument &document) {
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"property_sets","component":"C0"})"))).object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString() == QLatin1String("part_state")) {
                        const QJsonObject state = QJsonDocument::fromJson(property.toObject().value(QStringLiteral("value")).toString().toUtf8()).object();
                        return !state.value(QStringLiteral("xlinks")).toArray().isEmpty();
                    }
                }
            }
        }
    } catch (const KernelError &) {
    }
    return false;
}

} // namespace

void NgShell::update_assembly(Doc &doc) {
    if (!doc.document->is_product() || doc.context != nullptr) {
        return;
    }
    // The parts the assembly places, by file: a component's link, its uid, name and one placement.
    struct Placed {
        QString component, name, link, occurrence;
    };
    QMap<QString, Placed> placed;
    try {
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"components"})"))).object();
        QHash<QString, QString> occurrence_of;
        const std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &rows) {
            for (const QJsonValue &value : rows) {
                const QJsonObject row = value.toObject();
                if (!occurrence_of.contains(row.value(QStringLiteral("component")).toString())) {
                    occurrence_of.insert(row.value(QStringLiteral("component")).toString(), row.value(QStringLiteral("uid")).toString());
                }
                walk(row.value(QStringLiteral("children")).toArray());
            }
        };
        walk(components.value(QStringLiteral("occurrences")).toArray());
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            const QJsonObject component = value.toObject();
            const QString link = component.value(QStringLiteral("link")).toString();
            const QString file = link.isEmpty() ? QString() : link_file(doc, link);
            if (!file.isEmpty() && !placed.contains(file)) {
                placed.insert(file, Placed{component.value(QStringLiteral("uid")).toString(), component.value(QStringLiteral("name")).toString(), link,
                                           occurrence_of.value(component.value(QStringLiteral("uid")).toString())});
            }
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    int done = 0;
    QStringList saved, left_unsaved;
    // A part may take its geometry from a part that itself follows another: a few rounds until nothing changes.
    for (int round = 0; round < 4; ++round) {
        int this_round = 0;
        for (auto it = placed.cbegin(); it != placed.cend(); ++it) {
            const QString &file = it.key();
            // A part standing open in a window of its own is updated there.
            Doc *own = nullptr;
            for (Doc *other : docs_) {
                if (other != &doc && !other->document->is_product()
                    && QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath() == file) {
                    own = other;
                }
            }
            if (own != nullptr) {
                int synced = 0;
                for (int at = 0; at < own->ext_links.size(); ++at) {
                    if (link_state(*own, own->ext_links.at(at)) == QLatin1String("extstale") && synchronize_link(*own, at)) {
                        ++synced;
                    }
                }
                if (synced > 0) {
                    refresh_document(*own, false);
                    done += synced;
                    this_round += synced;
                }
                continue;
            }
            // A part of this window (waiting in it, or read from its file): opened in the window as a double-click does.
            const auto waiting = doc.parts.find(file);
            NgDocument *peek = waiting != doc.parts.end() ? waiting->second.document.get() : read_part(file);
            if (peek == nullptr || peek->is_product() || !has_external_links(*peek)) {
                continue;
            }
            enter_part(doc, it.value().component, it.value().name, it.value().link, it.value().occurrence);
            if (doc.context == nullptr || QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath() != file) {
                continue;   // not entered (open elsewhere, or refused)
            }
            int synced = 0;
            for (int at = 0; at < doc.ext_links.size(); ++at) {
                if (link_state(doc, doc.ext_links.at(at)) == QLatin1String("extstale") && synchronize_link(doc, at)) {
                    ++synced;
                }
            }
            if (synced > 0) {
                done += synced;
                this_round += synced;
            }
            leave_part(doc, false);   // (its state is kept in it for the save below)
        }
        if (this_round == 0) {
            break;
        }
    }
    // The assembly shows its parts' files: every changed part of it is saved (the ones the update changed, and the sources they
    // followed, such as a skeleton edited in this window), then the assembly takes the files again.
    for (auto &waiting : doc.parts) {
        NgDocument &part = *waiting.second.document;
        if (placed.contains(waiting.first) && part.modified() && !part.path().empty()) {
            try {
                part.save_as(part.path());
                saved << QFileInfo(waiting.first).fileName();
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
                left_unsaved << QFileInfo(waiting.first).fileName();
            }
        }
    }
    for (Doc *other : docs_) {
        const QString file = QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath();
        if (other != &doc && !other->document->is_product() && placed.contains(file) && other->document->modified()) {
            if (save_doc(*other, false)) {
                saved << QFileInfo(file).fileName();
            } else {
                left_unsaved << QFileInfo(file).fileName();
            }
        }
    }
    try {
        doc.document->command(R"({"cmd":"update_link"})");   // the assembly takes its parts' files again
    } catch (const KernelError &) {
    }
    refresh_document(doc, true);
    activate_workbench(&doc);
    update_titles();
    update_part_bar();
    saved.removeDuplicates();
    left_unsaved.removeDuplicates();
    QString text = done == 0 ? QCoreApplication::translate("cadcat", "Update: every external reference of the assembly's parts is up to date")
                             : QCoreApplication::translate("cadcat", "Update: %1 external references followed their sources").arg(done);
    if (!saved.isEmpty()) {
        text += QCoreApplication::translate("cadcat", "; saved: %1").arg(saved.join(QStringLiteral(", ")));
    }
    if (!left_unsaved.isEmpty()) {
        text += QCoreApplication::translate("cadcat", "; not saved (the assembly shows them once they are): %1").arg(left_unsaved.join(QStringLiteral(", ")));
    }
    hint_->setText(text);
}

bool NgShell::save_window_session(Doc &doc) {
    const auto save_kernel = [this](NgDocument &document) {
        try {
            if (document.modified() && !document.path().empty()) {
                document.save_as(document.path());
                mark_session_edited(QString::fromStdString(document.path()));
            }
            return true;
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return false;
        }
    };
    for (auto &waiting : doc.parts) {
        if (!waiting.second.document->is_product() && !save_kernel(*waiting.second.document)) {
            return false;
        }
    }
    if (!doc.document->is_product() && doc.document->modified() && !save_doc(doc, false)) {
        return false;
    }
    for (auto &waiting : doc.parts) {
        if (waiting.second.document->is_product() && !save_kernel(*waiting.second.document)) {
            return false;
        }
    }
    // The assembly: parked behind the part shown, or shown itself. It takes its parts' files again before it is written.
    NgDocument *assembly = doc.context != nullptr ? doc.context->document.get() : doc.document->is_product() ? doc.document.get() : nullptr;
    if (assembly != nullptr && !assembly->path().empty()) {
        try {
            assembly->command(R"({"cmd":"update_link"})");
        } catch (const KernelError &) {
        }
        if (assembly == doc.document.get()) {
            if (assembly->modified() && !save_doc(doc, false)) {
                return false;
            }
        } else if (!save_kernel(*assembly)) {
            return false;
        }
    }
    update_titles();
    return true;
}

void NgShell::save_management(const QString &automatic_folder) {
    // Every file of the session in one table: the open documents, and the components of their products.
    QVector<NgSaveEntry> entries;
    // The folders of the imported assemblies whose root is open: their files go out with it (save_out_of_session).
    QSet<QString> session_held;
    for (Doc *doc : docs_) {
        const QString path = QString::fromStdString(doc->document->path());
        if (is_session_root(path)) {
            session_held.insert(QFileInfo(path).absolutePath());
        }
    }
    const auto goes_with_its_assembly = [this, &session_held](const QString &file) {
        return !file.isEmpty() && !is_session_root(file) && session_held.contains(QFileInfo(file).absolutePath());
    };
    for (int index = 0; index < int(docs_.size()); ++index) {
        Doc *doc = docs_[index];
        const QString path = QString::fromStdString(doc->document->path());
        if (goes_with_its_assembly(path)) {
            continue;   // a part of an imported assembly not saved yet
        }
        NgSaveEntry entry;
        entry.doc = index;
        entry.kind = doc->document->is_product() ? QStringLiteral("product") : QStringLiteral("part");
        // A new file is offered under the name the root of its tree was given (its Part Number), else the window's.
        const QString proposed = suggested_file_name(*doc);
        entry.name = path.isEmpty() ? (!proposed.isEmpty() ? proposed
                                                           : doc->base_name + QLatin1Char('.') + design_suffix(entry.kind == QLatin1String("product")))
                                    : QFileInfo(path).fileName();
        entry.location = path.isEmpty() ? QDir::currentPath() : QFileInfo(path).absolutePath();
        entry.state = path.isEmpty() ? QStringLiteral("New")
                                     : doc->document->modified() ? QStringLiteral("Modified") : QStringLiteral("Open");
        entry.access = path.isEmpty() || QFileInfo(path).isWritable() ? QCoreApplication::translate("cadcat", "Read Write")
                                                                      : QCoreApplication::translate("cadcat", "Read Only");
        if (in_session(path)) {
            // An imported assembly (or a file left of one) not saved yet: a new document, offered in Documents.
            entry.location = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            entry.state = QStringLiteral("New");
            entry.access = QCoreApplication::translate("cadcat", "Read Write");
        }
        entries.append(entry);
        if (is_session_root(path)) {
            // The parts of the imported assembly: listed each, written beside it (save_out_of_session copies this folder).
            const int root_row = int(entries.size()) - 1;
            const QStringList files = QFileInfo(path).absoluteDir().entryList(
                {QStringLiteral("*.") + design_suffix(false), QStringLiteral("*.") + design_suffix(true)}, QDir::Files, QDir::Name);
            QStringList unused;   // files of components deleted since the import
            for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})")))
                                               .object().value(QStringLiteral("components")).toArray()) {
                const QJsonObject component = value.toObject();
                const QJsonValue link = component.value(QStringLiteral("link"));
                const QString linked = link.isObject() ? link.toObject().value(QStringLiteral("path")).toString() : link.toString();
                if (!linked.isEmpty() && component.value(QStringLiteral("occurrences")).toInt() == 0) {
                    unused << QFileInfo(linked).fileName();
                }
            }
            for (const QString &file : files) {
                if (file == QFileInfo(path).fileName() || unused.contains(file, Qt::CaseInsensitive)) {
                    continue;
                }
                NgSaveEntry part;
                part.follows = root_row;
                part.state = QStringLiteral("New");
                part.name = file;
                part.location = entry.location;
                part.access = QCoreApplication::translate("cadcat", "Read Write");
                part.kind = file.endsWith(design_suffix(true)) ? QStringLiteral("product") : QStringLiteral("part");
                entries.append(part);
            }
        }
        if (!doc->document->is_product()) {
            continue;
        }
        try {
            const QJsonObject components =
                QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})")))
                    .object();
            // A component holds placements below it: it is a sub-assembly, else a part.
            QSet<QString> holders;
            QHash<QString, int> depths;   // how deep each component stands (a nested one is deeper)
            const auto walk = [&holders, &depths](auto &&self, const QJsonArray &nodes, int depth) -> void {
                for (const QJsonValue &value : nodes) {
                    const QJsonObject node = value.toObject();
                    const QString component = node.value(QStringLiteral("component")).toString();
                    depths[component] = qMax(depths.value(component, 0), depth);
                    if (!node.value(QStringLiteral("children")).toArray().isEmpty()) {
                        holders.insert(component);
                    }
                    self(self, node.value(QStringLiteral("children")).toArray(), depth + 1);
                }
            };
            walk(walk, components.value(QStringLiteral("occurrences")).toArray(), 0);
            for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
                const QJsonObject component = value.toObject();
                const QString uid = component.value(QStringLiteral("uid")).toString();
                if (uid == QLatin1String("C0")) {
                    continue;   // the root is the product itself
                }
                NgSaveEntry row;
                row.owner = index;
                row.component = uid;
                row.depth = depths.value(uid, 0);
                row.kind = holders.contains(uid) ? QStringLiteral("product") : QStringLiteral("part");
                const QString link = component.value(QStringLiteral("link")).toString();
                if (!link.isEmpty()) {
                    const QString file = QFileInfo(QFileInfo(path).dir().filePath(link)).absoluteFilePath();
                    if (goes_with_its_assembly(file)) {
                        continue;
                    }
                    row.name = QFileInfo(file).fileName();
                    row.location = QFileInfo(file).absolutePath();
                    row.state = QStringLiteral("Open");   // a linked file: its own window says if it changed
                    row.access = QFileInfo(file).isWritable() ? QCoreApplication::translate("cadcat", "Read Write") : QCoreApplication::translate("cadcat", "Read Only");
                    bool shown_elsewhere = false;
                    for (const NgSaveEntry &known : entries) {
                        shown_elsewhere = shown_elsewhere
                                          || QDir(known.location).filePath(known.name) == QDir(row.location).filePath(row.name);
                    }
                    if (shown_elsewhere) {
                        continue;   // already a row of an open document
                    }
                } else {
                    // Made inside the product (a STEP import): it has no file yet.
                    row.name = component.value(QStringLiteral("name")).toString() + QLatin1Char('.')
                               + design_suffix(row.kind == QLatin1String("product"));
                    row.location = path.isEmpty() ? QDir::currentPath() : QFileInfo(path).absolutePath();
                    row.state = QStringLiteral("New");
                    row.access = QCoreApplication::translate("cadcat", "Read Write");
                }
                entries.append(row);
            }
        } catch (const KernelError &) {
        }
    }
    if (!automatic_folder.isEmpty()) {
        // No dialog: the default action of every row, into one folder.
        for (NgSaveEntry &entry : entries) {
            entry.action = default_save_action(entry);
            if (!entry.action.isEmpty()) {
                entry.location = automatic_folder;
            }
        }
    } else if (entries.isEmpty() || !run_save_management(this, entries)) {
        return;
    }
    if (entries.isEmpty()) {
        return;
    }
    // Components first, the deepest first: a sub-assembly's file refers to the files of the parts below
    // it, so those must be written (and linked) before the sub-assembly takes their place. Then the
    // documents, each product last.
    QVector<NgSaveEntry> component_rows;
    for (const NgSaveEntry &entry : entries) {
        if (!entry.component.isEmpty() && entry.action == QLatin1String("Save as new")) {
            component_rows.append(entry);
        }
    }
    std::stable_sort(component_rows.begin(), component_rows.end(),
                     [](const NgSaveEntry &a, const NgSaveEntry &b) { return a.depth > b.depth; });
    // The view and the tree are drawn once, after all the files: a redraw after each took seconds per ten files.
    QHash<Doc *, QSet<QString>> stay;   // of each assembly, the sub-assemblies that cannot be files of their own
    QStringList kept, failed;
    QSet<Doc *> written;
    for (const NgSaveEntry &entry : component_rows) {
        Doc *owner = docs_[entry.owner];
        if (!stay.contains(owner)) {
            try {
                stay.insert(owner, repeating_components(QJsonDocument::fromJson(QByteArray::fromStdString(owner->document->query(
                                                            R"({"query":"components"})"))).object().value(QStringLiteral("occurrences")).toArray()));
            } catch (const KernelError &) {
                stay.insert(owner, {});
            }
        }
        if (stay.value(owner).contains(entry.component)) {
            kept << entry.name;
            continue;
        }
        // The links a written file holds are relative to the folder of the product that owns it.
        QString base = owner->document->path().empty()
                           ? QString()
                           : QFileInfo(QString::fromStdString(owner->document->path())).absolutePath();
        for (const NgSaveEntry &row : entries) {
            if (row.doc == entry.owner && row.action == QLatin1String("Save as new")) {
                base = row.location;   // the product itself goes to a new place
            }
        }
        try {
            QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("save_component_as_design")},
                                {QStringLiteral("component"), entry.component},
                                {QStringLiteral("path"), QDir(entry.location).filePath(entry.name)},
                                {QStringLiteral("replace"), true},
                                {QStringLiteral("kind"), entry.kind}};
            if (!base.isEmpty()) {
                command.insert(QStringLiteral("base"), base);
            }
            owner->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
            written.insert(owner);
        } catch (const KernelError &error) {
            failed << QString::fromStdString(error.what());   // the rest are saved all the same
        }
    }
    for (Doc *owner : written) {
        refresh_document(*owner, false);
    }
    for (const NgSaveEntry &entry : entries) {
        if (entry.doc < 0 || entry.action.isEmpty()) {
            continue;
        }
        Doc *doc = docs_[entry.doc];
        if (entry.action == QLatin1String("Save as new") && is_session_root(QString::fromStdString(doc->document->path()))) {
            // The imported assembly and its parts beside it.
            if (!save_out_of_session(*doc, QDir(entry.location).filePath(entry.name))) {
                return;
            }
        } else if (entry.action == QLatin1String("Save as new")) {
            try {
                save_part_state(*doc, QDir(entry.location).filePath(entry.name));
                doc->document->save_as(QDir(entry.location).filePath(entry.name).toStdString());
                doc->base_name = entry.name;
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
                return;
            }
        } else if (!save_doc(*doc, false)) {
            return;
        }
    }
    update_titles();
    show_document_name();
    refresh_linking_products(nullptr);
    hint_->setText(QCoreApplication::translate("cadcat", "Saved"));
    for (const QString &name : kept) {
        log_line(QStringLiteral("save management: %1 stays inside its assembly (a part placed more than once)").arg(name));
    }
    for (const QString &problem : failed) {
        log_line(QStringLiteral("save management: %1").arg(problem));
    }
    if (automatic_folder.isEmpty() && !(kept.isEmpty() && failed.isEmpty())) {
        QStringList said;
        if (!kept.isEmpty()) {
            said << QCoreApplication::translate("cadcat", "These sub-assemblies place a part more than once and stay inside their assembly:\n%1").arg(kept.join(QLatin1Char('\n')));
        }
        if (!failed.isEmpty()) {
            said << QCoreApplication::translate("cadcat", "Not saved as files of their own:\n%1").arg(failed.join(QLatin1Char('\n')));
        }
        QMessageBox::information(this, QCoreApplication::translate("cadcat", "Save Management"), said.join(QStringLiteral("\n\n")));
    }
}

void NgShell::set_document(std::unique_ptr<NgDocument> document, const QString &hint) {
    const std::string &path = document->path();
    const bool product = document->is_product();
    const QString name = !path.empty()
                             ? QFileInfo(QString::fromStdString(path)).fileName()
                             : product ? QStringLiteral("Product%1").arg(++product_counter_)
                                       : QStringLiteral("Part%1").arg(++part_counter_);
    add_document(std::move(document), name, hint);
}

bool NgShell::dump_view(const QString &path) {
    NgViewer *viewer = active_viewer();
    return viewer != nullptr && viewer->dump_to(path);
}

int NgShell::dump_dialogs(const QString &folder) {
    QDir().mkpath(folder);
    const auto settle = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    // A file read without the shell's own state has the empty PartBody as its work object, and Pocket, Groove and Slot
    // refuse to cut it: the last body that exists becomes the work object, as after a Pad.
    if (Doc *doc = active_doc(); doc != nullptr && doc->document != nullptr) {
        const QJsonArray bodies = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies"})"))).array();
        cadcat::log_line(QStringLiteral("dialog shots: %1 bodies, work body '%2'").arg(bodies.size()).arg(doc->work_body));
        if (!bodies.isEmpty()) {
            doc->work_body = bodies.last().toObject().value(QStringLiteral("uid")).toString();
            doc->empty_bodies.clear();
        }
    }
    QVector<QAction *> leaves;
    const std::function<void(QMenu *)> collect = [&](QMenu *menu) {
        if (menu == nullptr) {
            return;
        }
        for (QAction *action : menu->actions()) {
            if (action->isSeparator() || (!action->isEnabled() && action->text() != tr("Hole"))) {
                continue;   // (Hole waits for a face: its own refusal or window is what the picture is of)
            }
            if (action->menu() != nullptr) {
                collect(action->menu());
            } else {
                leaves.push_back(action);
            }
        }
    };
    collect(insert_menu_);
    collect(analyze_menu_);
    if (geo_bar_ != nullptr) {   // Wireframe and Surface live on a bar only
        for (QToolButton *button : geo_bar_->findChildren<QToolButton *>()) {
            collect(button->menu());   // the drop-downs
        }
        for (QAction *action : geo_bar_->actions()) {
            if (!action->isSeparator() && action->isEnabled() && action->menu() == nullptr) {
                leaves.push_back(action);
            }
        }
    }
    int written = 0;
    QStringList seen;
    for (QAction *action : leaves) {
        QString name = action->text().isEmpty() ? action->toolTip() : action->text();
        name.remove(QLatin1Char('&'));
        name.remove(QRegularExpression(QStringLiteral("\\.\\.\\.$")));
        name = name.trimmed();
        if (name.isEmpty() || seen.contains(name) || name == tr("&Drawing").remove(QLatin1Char('&')) || name == tr("Body")
            || name == tr("Geometry Folder")) {   // a drawing opens a window, not a dialog
            continue;
        }
        seen.push_back(name);
        cadcat::log_line(QStringLiteral("dialog shot: %1").arg(name));
        action->setEnabled(true);
        const QList<QWidget *> before = QApplication::topLevelWidgets();
        bool taken = false;
        // The dialog is looked for by a timer too: a modal one holds `trigger` until it closes.
        const auto capture = [&]() {
            QWidget *found = nullptr;
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                if (widget->isVisible() && !before.contains(widget) && qobject_cast<QDialog *>(widget) != nullptr) {
                    found = widget;
                }
            }
            if (found == nullptr || taken) {
                return;
            }
            taken = true;
            if (qobject_cast<QMessageBox *>(found) != nullptr) {
                cadcat::log_line(QStringLiteral("dialog shot refused %1: %2").arg(name, qobject_cast<QMessageBox *>(found)->text()));
                found->close();   // a refusal ("draw a sketch first"), not the command's own window
                return;
            }
            QString file = name.toLower();
            file.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral("-"));
            while (file.endsWith(QLatin1Char('-'))) {
                file.chop(1);
            }
            if (found->grab().save(QDir(folder).filePath(file + QStringLiteral(".png")))) {
                ++written;
            }
            found->close();
        };
        QTimer::singleShot(700, this, capture);
        action->trigger();
        settle(500);
        capture();
        if (!taken) {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(this, &press);
        }
        settle(150);
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (widget->isVisible() && !before.contains(widget) && qobject_cast<QDialog *>(widget) != nullptr) {
                widget->close();
            }
        }
    }
    return written;
}

bool NgShell::dump_tree(const QString &path) {
    const Doc *doc = active_doc();
    if (doc == nullptr || doc->tree == nullptr) {
        return false;
    }
    if (qEnvironmentVariableIsSet("CADCAT_EXPAND_ALL")) {
        doc->tree->expand_all();   // the picture of the fully opened tree
    }
    // The layer paints into a transparent window; on a dark ground the rows read as they do
    // over the view, and the image shows exactly what the widget draws.
    // Beside the image, the rows as text (`label [kind]`, two spaces per level): what a person or a
    // model can read without looking at pixels, and what NgTreeModelTests.cpp compares.
    {
        QString text;
        const std::function<void(const QStandardItem *, int)> walk =
            [&](const QStandardItem *item, int depth) {
                text += QString(depth * 2, QLatin1Char(' ')) + item->text() + QStringLiteral(" [")
                        + item->data(KindRole).toString() + QStringLiteral("]\n");
                for (int row = 0; row < item->rowCount(); ++row) {
                    walk(item->child(row), depth + 1);
                }
            };
        for (int row = 0; row < doc->tree_model->rowCount(); ++row) {
            walk(doc->tree_model->item(row), 0);
        }
        // How much of the layer's window exists at all (the mask): everything else is click-through.
        qint64 solid = 0;
        for (const QRect &rect : doc->tree->mask().rects()) {
            solid += qint64(rect.width()) * rect.height();
        }
        text += QStringLiteral("mask: %1 of %2 px exist (the rest is click-through)\n")
                    .arg(solid)
                    .arg(qint64(doc->tree->width()) * doc->tree->height());
        QFile file(path + QStringLiteral(".txt"));
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write(text.toUtf8());
        }
        // And the kernel's answers the tree was built from, to fill NgTreeAnswers in a test.
        QFile answers(path + QStringLiteral(".answers.json"));
        if (answers.open(QIODevice::WriteOnly | QIODevice::Text)) {
            try {
                answers.write("{\"timeline\":");
                answers.write(doc->document->query(R"({"query":"timeline"})").c_str());
                answers.write(",\n\"bodies\":");
                answers.write(doc->document->query(R"({"query":"bodies"})").c_str());
                answers.write(",\n\"components\":");
                answers.write(doc->document->query(R"({"query":"components"})").c_str());
                answers.write(",\n\"sketch\":");
                answers.write(doc->document->query(R"({"query":"sketch","uid":"F1"})").c_str());
                answers.write("}\n");
            } catch (const KernelError &) {
            }
        }
    }
    const QPixmap pixmap = doc->tree->grab();
    QImage image(pixmap.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(0x37, 0x37, 0x69));   // the view's gradient, at the height of the tree
    QPainter paint(&image);
    paint.drawPixmap(0, 0, pixmap);
    paint.end();
    return image.save(path);
}

void NgShell::remember_recent(const QString &path) {
    if (in_session(path)) {
        return;   // a file of the session goes when the program ends
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_FILE")) {
        return;   // a check's own files are not the user's recent ones
    }
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    recent_.removeAll(native);
    recent_.removeAll(path);
    recent_.prepend(native);
    while (recent_.size() > NgGeneralSettings::load().recent_count) {
        recent_.removeLast();
    }
    QSettings settings;
    settings.setValue(QStringLiteral("recent/files"), recent_);
    rebuild_recent_menus();
}

void NgShell::follow_section_projections(Doc &doc) {
    if (replaying_) {
        return;
    }
    // A sketch that holds the section of a body with a plane keeps the pieces it had: when the plane moves and the
    // section falls into more pieces (it runs across a hole), the new ones are not followed. They are projected again.
    if (doc.document->is_product()) {
        return;
    }
    try {
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object();
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
                continue;
            }
            const QString uid = row.value(QStringLiteral("uid")).toString();
            if (doc.sketcher != nullptr && doc.sketcher->active() && doc.sketcher->sketch_uid() == uid) {
                continue;   // the sketch being edited is left as the person has it
            }
            const QJsonObject sketch = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc.document->query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid).toUtf8().constData())))
                                           .object();
            const QJsonArray projections = sketch.value(QStringLiteral("projections")).toArray();
            for (int i = 0; i < projections.size(); ++i) {
                const QJsonObject projection = projections.at(i).toObject();
                if (projection.value(QStringLiteral("section")).toBool(false) && projection.value(QStringLiteral("unmatched")).toInt(0) > 0) {
                    doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.project_again")},
                                                                    {QStringLiteral("sketch"), uid}, {QStringLiteral("projection"), i}})
                                              .toJson(QJsonDocument::Compact).toStdString());
                }
            }
        }
    } catch (const KernelError &) {
        // A projection that cannot be projected again is left as it is.
    }
}

void NgShell::refresh_document(Doc &doc, bool fit) {
    follow_section_projections(doc);
    follow_point_frames(doc);
    try {
        NgGraphics shown_graphics = doc.document->is_product() ? assembly_graphics(*doc.document) : NgGraphics();
        for (auto it = doc.graphics.cbegin(); it != doc.graphics.cend(); ++it) {
            shown_graphics.insert(it.key(), it.value());   // the assembly's own look wins over the parts'
        }
        if (!doc.document->is_product()) {
            // Surfaces (bodies without volume) are drawn light green, apart from the solids' own colour, unless the person gave the body a colour.
            // (Asked of parts of a few bodies only: the volumes of a big design are not worth a question at every refresh.)
            try {
                const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies","volumes":true})"))).array();
                if (rows.size() <= 40) {
                    // A Blend's surface may close into a volume; it is a surface all the same, so it takes the surface colour too.
                    QStringList blends;
                    for (const QJsonValue &feature : QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray()) {
                        if (feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("blend")) {
                            blends << feature.toObject().value(QStringLiteral("uid")).toString();
                        }
                    }
                    for (const QJsonValue &value : rows) {
                        const QJsonObject row = value.toObject();
                        const bool blend = blends.contains(row.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0));
                        if (!row.contains(QStringLiteral("volume")) || row.value(QStringLiteral("mesh")).toBool(false)
                            || row.contains(QStringLiteral("appearance")) || row.contains(QStringLiteral("face_appearances"))   // the file's own colours
                            || (row.value(QStringLiteral("volume")).toDouble(1.0) > 1e-9 && !blend)) {
                            continue;
                        }
                        const QString key = body_key(row.value(QStringLiteral("uid")).toString());
                        if (!body_look(shown_graphics, row.value(QStringLiteral("uid")).toString(), QString()).color.isValid()) {
                            set_graphic_field(shown_graphics, key, NgGraphicField::Color, QVariant::fromValue(QColor(166, 226, 130)));
                        }
                    }
                }
            } catch (const KernelError &) {
            }
        }
        doc.viewer->set_graphics(shown_graphics);
        doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), fit);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    refresh_context(doc);
    refresh_measure_marks(doc);
    if (&doc == active_doc() && measure_dock_ != nullptr && measure_dock_->isVisible()) {
        QTimer::singleShot(0, this, [this] { measure_refresh_frames(); });   // once the view holds what was read
    }
    if (!doc.document->is_product()) {
        // The points, planes and axes the part holds (not the origin planes, not the axis systems), as the kernel gives them.
        try {
            std::vector<NgViewer::ConstructionItem> items;
            const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object();
            QHash<QString, QJsonObject> rows;
            for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
                rows.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject());
            }
            const QJsonArray datums = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"datums"})"))).array();
            const auto triple = [](const QJsonObject &o, const char *key, double *out) {
                const QJsonArray a = o.value(QLatin1String(key)).toArray();
                if (a.size() == 3) {
                    out[0] = a.at(0).toDouble();
                    out[1] = a.at(1).toDouble();
                    out[2] = a.at(2).toDouble();
                    return true;
                }
                return false;
            };
            for (const QJsonValue &value : datums) {
                const QJsonObject datum = value.toObject();
                const QJsonObject row = rows.value(datum.value(QStringLiteral("uid")).toString());
                const QString feature_type = row.value(QStringLiteral("type")).toString();
                if (!(is_wire_element(feature_type) || feature_type == QLatin1String("coordinate_system")) || row.value(QStringLiteral("visible")).toBool(true) == doc.swapped
                    || row.value(QStringLiteral("suppressed")).toBool(false)) {
                    continue;
                }
                NgViewer::ConstructionItem item;
                item.uid = datum.value(QStringLiteral("uid")).toString();
                item.kind = feature_type == QLatin1String("coordinate_system") ? QStringLiteral("frame") : datum.value(QStringLiteral("type")).toString();
                bool ok = false;
                if (item.kind == QLatin1String("frame")) {
                    ok = triple(datum, "origin", item.a) && triple(datum, "x_axis", item.b) && triple(datum, "y_axis", item.c);
                } else if (item.kind == QLatin1String("point")) {
                    ok = triple(datum, "point", item.a);
                } else if (item.kind == QLatin1String("plane")) {
                    ok = triple(datum, "origin", item.a) && triple(datum, "x_axis", item.b) && triple(datum, "y_axis", item.c);
                    // Its square stands where the plane belongs (over its face, at its line or point), not at its origin,
                    // which is the part's origin brought into the plane.
                    triple(datum.value(QStringLiteral("drawn")).toObject().value(QStringLiteral("rect")).toObject(), "center", item.a);
                } else if (item.kind == QLatin1String("axis")) {
                    ok = triple(datum, "origin", item.a) && triple(datum, "direction", item.b);
                    const QJsonObject range = doc.line_meta.value(item.uid).toObject();
                    if (ok && feature_type == QLatin1String("line")) {
                        finite_line(datum, item);
                    } else if (ok && feature_type == QLatin1String("construction_axis") && !range.contains(QStringLiteral("points"))
                               && QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(item.uid).toUtf8().constData())))
                                          .object().value(QStringLiteral("def")).toObject().value(QStringLiteral("definition")).toObject().value(QStringLiteral("type")).toString()
                                      == QLatin1String("circular_face")) {
                        finite_axis(datum, item);
                    } else if (ok && range.value(QStringLiteral("length")).toBool(false) && range.contains(QStringLiteral("points"))) {
                        // A line the Line command made with a length: drawn between its points (Start and End beyond them), worked out
                        // again here from where the points lie now, so that the line follows the part when it changes.
                        const double length_b = std::sqrt(item.b[0] * item.b[0] + item.b[1] * item.b[1] + item.b[2] * item.b[2]);
                        double lo = 0, hi = 0;
                        bool first = true, all = length_b > 1e-12;
                        for (const QJsonValue &ref : range.value(QStringLiteral("points")).toArray()) {
                            const auto at = all ? point_of_reference(*doc.document, ref) : std::nullopt;
                            if (!at) {
                                all = false;
                                break;
                            }
                            const double t = ((*at)[0] - item.a[0]) * item.b[0] / length_b + ((*at)[1] - item.a[1]) * item.b[1] / length_b
                                             + ((*at)[2] - item.a[2]) * item.b[2] / length_b;
                            lo = first ? t : std::min(lo, t);
                            hi = first ? t : std::max(hi, t);
                            first = false;
                        }
                        if (all && !first) {
                            item.finite = true;
                            item.t0 = lo - range.value(QStringLiteral("start")).toDouble();
                            item.t1 = hi + range.value(QStringLiteral("end")).toDouble();
                        }
                    }
                }
                if (ok) {
                    const NgGraphic look = doc.graphics.value(construction_key(item.uid));
                    item.symbol = look.symbol;
                    item.width = look.width;
                    item.line_type = look.line_type;
                    item.opacity = look.opacity;
                    if (look.color.isValid()) {
                        item.colored = true;
                        item.rgb[0] = look.color.redF();
                        item.rgb[1] = look.color.greenF();
                        item.rgb[2] = look.color.blueF();
                    }
                    items.push_back(item);
                    if (feature_type == QLatin1String("line") && item.finite) {
                        // The classic open wireframe is its body and its two ends: each end is a point of its own to point at.
                        const double length = std::sqrt(item.b[0] * item.b[0] + item.b[1] * item.b[1] + item.b[2] * item.b[2]);
                        for (int end = 0; end < 2 && length > 1e-12; ++end) {
                            NgViewer::ConstructionItem dot = item;
                            dot.uid = item.uid + (end == 0 ? QStringLiteral(":start") : QStringLiteral(":end"));
                            dot.kind = QStringLiteral("point");
                            dot.endpoint = true;
                            dot.finite = false;
                            const double t = end == 0 ? item.t0 : item.t1;
                            for (int k = 0; k < 3; ++k) {
                                dot.a[k] = item.a[k] + t * item.b[k] / length;
                            }
                            items.push_back(dot);
                        }
                    }
                }
            }
            // The splines: curves, which are no datums; the kernel gives each as a polyline.
            for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"feature_curves"})"))).array()) {
                const QJsonObject curve = value.toObject();
                const QJsonObject row = rows.value(curve.value(QStringLiteral("uid")).toString());
                if (!is_feature_curve(row.value(QStringLiteral("type")).toString()) || row.value(QStringLiteral("visible")).toBool(true) == doc.swapped
                    || row.value(QStringLiteral("suppressed")).toBool(false)) {
                    continue;
                }
                NgViewer::ConstructionItem item;
                item.uid = curve.value(QStringLiteral("uid")).toString();
                item.kind = QStringLiteral("curve");
                const QJsonArray runs = curve.value(QStringLiteral("runs")).toArray();
                for (const QJsonValue &run : runs.isEmpty() ? QJsonArray{curve.value(QStringLiteral("points"))} : runs) {
                    if (!item.polyline.empty()) {
                        item.breaks.push_back(item.polyline.size());
                    }
                    for (const QJsonValue &at : run.toArray()) {
                        const QJsonArray q = at.toArray();
                        item.polyline.push_back({q.at(0).toDouble(), q.at(1).toDouble(), q.at(2).toDouble()});
                    }
                }
                if (item.polyline.size() < 2) {
                    continue;
                }
                item.pieces = curve.value(QStringLiteral("pieces")).toArray();
                const QJsonObject exact = curve.value(QStringLiteral("bspline")).toObject();
                item.degree = exact.value(QStringLiteral("degree")).toInt();
                for (const QJsonValue &at : exact.value(QStringLiteral("poles")).toArray()) {
                    const QJsonArray q = at.toArray();
                    item.poles.push_back({q.at(0).toDouble(), q.at(1).toDouble(), q.at(2).toDouble()});
                }
                for (const QJsonValue &knot : exact.value(QStringLiteral("knots")).toArray()) {
                    item.knots.push_back(knot.toDouble());
                }
                const NgGraphic look = doc.graphics.value(construction_key(item.uid));
                item.width = look.width;
                item.line_type = look.line_type;
                if (look.color.isValid()) {
                    item.colored = true;
                    item.rgb[0] = look.color.redF();
                    item.rgb[1] = look.color.greenF();
                    item.rgb[2] = look.color.blueF();
                }
                items.push_back(item);
                const std::array<double, 3> first = item.polyline.front(), last = item.polyline.back();
                // (a closed one has no ends, and one of several separate runs no single pair of them)
                if (item.breaks.empty() && std::hypot(first[0] - last[0], first[1] - last[1], first[2] - last[2]) > 1e-6) {
                    for (int end = 0; end < 2; ++end) {
                        NgViewer::ConstructionItem dot = item;
                        dot.polyline.clear();
                        dot.uid = item.uid + (end == 0 ? QStringLiteral(":start") : QStringLiteral(":end"));
                        dot.kind = QStringLiteral("point");
                        dot.endpoint = true;
                        for (int k = 0; k < 3; ++k) {
                            dot.a[k] = end == 0 ? first[k] : last[k];
                        }
                        items.push_back(dot);
                    }
                }
            }
            if (doc.context != nullptr) {
                // A part edited in its assembly: the wireframe of the other parts is there to be seen and clicked as well.
                const std::array<double, 16> frame = inverse_rigid(frame_of(doc));
                append_assembly_wireframe(*doc.context->document, frame, QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath(), items, 0, nullptr,
                                          false, false, clicked_instance(doc));
            }
            doc.viewer->set_construction(std::move(items));
        } catch (const KernelError &) {
        }
    } else {
        try {
            show_assembly_wireframe(doc);
        } catch (const KernelError &) {
        }
    }
    log_line(QStringLiteral("step: picture built"));
    rebuild_tree(doc);
    log_line(QStringLiteral("step: tree built"));
    place_tree(doc);   // the card grows and shrinks with its rows
    log_line(QStringLiteral("step: tree placed"));
    update_titles();
    show_sketches(doc);
    if (&doc == active_doc()) {
        update_part_bar();
    }
}

void NgShell::show_sketches(Doc &doc) {
    // The visible sketches of the part stay in the picture (the one being drawn is the sketcher's own).
    if (doc.document->is_product()) {
        return;
    }
    std::vector<NgDisplayedSketch> shown;
    try {
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(
                                         doc.document->query(R"({"query":"timeline"})"))).object();
        const QString drawing = doc.sketcher != nullptr && doc.sketcher->active() ? doc.sketcher->sketch_uid() : QString();
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            const QString uid = row.value(QStringLiteral("uid")).toString();
            if (row.value(QStringLiteral("type")).toString() != QLatin1String("sketch")
                || row.value(QStringLiteral("visible")).toBool(false) == doc.swapped || uid == drawing) {
                continue;
            }
            NgDisplayedSketch sketch;
            if (read_sketch_display(*doc.document, uid, sketch)) {
                shown.push_back(sketch);
            }
        }
    } catch (const KernelError &) {
    }
    doc.viewer->set_displayed_sketches(shown);
}

// ---- The specification tree: kernel answers -> NgTreeModel (rules) -> items (here) -> NgTreeOverlay (pixels)
//
// What rows the tree has, their names, order and states are decided in NgTreeModel.cpp from
// the kernel's answers (tested without a window, docs/STROM.md). This file only turns that
// result into the overlay's item model: the roles the menus read, and the colours of the states.

namespace {

QStandardItem *make_item(const NgTreeNode &node, QVector<QStandardItem *> &closed) {
    auto *item = new QStandardItem(node.label);
    item->setEditable(false);
    item->setData(QString::fromLatin1(kind_name(node.kind)), KindRole);
    if (!node.icon.isEmpty()) {
        item->setData(node.icon, Qt::DecorationRole);   // the key; the tree layer draws it (NgIcons)
    }
    if (!node.tooltip.isEmpty()) {
        item->setToolTip(node.tooltip);
    }
    if (!node.uid.isEmpty()) {
        item->setData(node.uid, UidRole);
    }
    if (!node.plane.isEmpty()) {
        item->setData(node.plane, PlaneRole);
    }
    if (!node.item_id.isEmpty()) {
        item->setData(node.item_id, SketchItemRole);
    }
    if (!node.context_key.isEmpty()) {
        item->setData(node.context_key, ContextKeyRole);
    }
    if (node.kind == NgNodeKind::Feature) {
        item->setData(node.suppressed, SuppressedRole);
    }
    if (node.kind == NgNodeKind::Occurrence || node.kind == NgNodeKind::Component) {
        item->setData(node.component, ComponentRole);
        item->setData(node.component_name, ComponentNameRole);
        item->setData(node.link, LinkRole);
    }

    // The colour of a state: one table, so a state looks the same on every kind of row.
    switch (node.state) {
    case NgNodeState::Error:
        item->setForeground(QColor(255, 96, 96));
        break;
    case NgNodeState::Suppressed:
    case NgNodeState::Hidden:
        item->setForeground(QColor(158, 164, 175));
        item->setData(true, NgTreeOverlay::DimRole);
        break;
    case NgNodeState::RolledBack:
        item->setForeground(QColor(120, 126, 150));   // dimmer than suppressed: not built at all yet
        item->setData(true, NgTreeOverlay::DimRole);
        break;
    case NgNodeState::Warning:
        item->setForeground(QColor(235, 165, 60));
        break;
    case NgNodeState::Normal:
        if (node.kind == NgNodeKind::Datum) {
            item->setForeground(QColor(150, 175, 215));
        }
        break;
    }
    if (node.current) {
        // A body or a component is bold; the current feature (the work object) is underlined.
        QFont font = item->font();
        if (node.kind == NgNodeKind::Feature) {
            font.setUnderline(true);
        } else if (node.kind == NgNodeKind::PartBody || node.kind == NgNodeKind::Body) {
            // Classic CAD marks only the current object: the work body is underlined unless a feature inside it
            // is the current one (that feature then carries the mark).
            const std::function<bool(const NgTreeNode &)> has_current_feature = [&has_current_feature](const NgTreeNode &n) {
                if (n.kind == NgNodeKind::Feature && n.current) {
                    return true;
                }
                for (const NgTreeNode &child : n.children) {
                    if (has_current_feature(child)) {
                        return true;
                    }
                }
                return false;
            };
            font.setUnderline(!has_current_feature(node));
        } else {
            font.setBold(true);
        }
        item->setFont(font);
    }

    for (const NgTreeNode &child : node.children) {
        item->appendRow(make_item(child, closed));
    }
    // A closed branch shows the worst state inside it: an error (red) beats a warning (orange).
    if (node.state == NgNodeState::Normal && !node.children.isEmpty()) {
        const std::function<int(const NgTreeNode &)> worst = [&worst](const NgTreeNode &n) {
            int found = n.state == NgNodeState::Error ? 2 : n.state == NgNodeState::Warning ? 1 : 0;
            for (const NgTreeNode &child : n.children) {
                found = std::max(found, worst(child));
            }
            return found;
        };
        int below = 0;
        for (const NgTreeNode &child : node.children) {
            below = std::max(below, worst(child));
        }
        if (below > 0) {
            item->setData(below == 2 ? QColor(255, 96, 96) : QColor(235, 165, 60), NgTreeOverlay::BelowRole);
        }
    }
    if (node.collapsed_by_default) {
        closed.append(item);
    }
    return item;
}

} // namespace

void NgShell::apply_tree(Doc &doc, const NgTreeNode &tree) {
    doc.tree_model->clear();
    QVector<QStandardItem *> closed;
    doc.tree_model->appendRow(make_item(tree, closed));
    try {
        mark_assembly_rows(doc);
    } catch (const KernelError &) {
    }
    // Classic CAD opens such a row ("Axis Systems") closed; it stays where the user leaves it.
    for (QStandardItem *item : closed) {
        doc.tree->collapse_by_default(item->index());
    }
}

namespace {

// What a linked file answered, kept while neither it nor a file it links changes: a mould has over a hundred files, and
// opening them all again for every redraw of the tree took many seconds.
struct ReadFile {
    QVector<QPair<QString, QPair<qint64, qint64>>> stamps;   // the file and the files it links: when changed, how long
    cadcat::NgLinkedAnswers answers;
};

QPair<qint64, qint64> stamp_of(const QString &file) {
    const QFileInfo info(file);
    return {info.lastModified().toMSecsSinceEpoch(), info.size()};
}

// The files a file links, directly and below, with their stamps (from the answers already read).
void stamp_links(const QString &owner_file, const QJsonObject &components, const QHash<QString, ReadFile> &known,
                 QVector<QPair<QString, QPair<qint64, qint64>>> &stamps) {
    const QDir folder = QFileInfo(owner_file).absoluteDir();
    for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
        const QString link = value.toObject().value(QStringLiteral("link")).toString();
        if (link.isEmpty()) {
            continue;
        }
        const QString file = QFileInfo(folder.filePath(link)).absoluteFilePath();
        const auto below = known.constFind(file);
        if (below != known.constEnd()) {
            stamps += below->stamps;
        } else {
            stamps.append({file, stamp_of(file)});
        }
    }
}

// The classic session: every file a product links is a document of its own. The ones that hold
// placements are read on the side (opened without a window) so the product's tree can show what
// the kernel leaves out of a linked component. Each component gets `link_abs`, its file's absolute path.
void read_links(const QString &owner_file, QJsonObject &components,
                QHash<QString, cadcat::NgLinkedAnswers> &linked, int depth) {
    if (owner_file.isEmpty() || depth > 8) {
        return;
    }
    const QDir folder = QFileInfo(owner_file).absoluteDir();
    QJsonArray rows = components.value(QStringLiteral("components")).toArray();
    for (int i = 0; i < rows.size(); ++i) {
        QJsonObject row = rows.at(i).toObject();
        const QString link = row.value(QStringLiteral("link")).toString();
        if (link.isEmpty()) {
            continue;
        }
        const QString file = QFileInfo(folder.filePath(link)).absoluteFilePath();
        row.insert(QStringLiteral("link_abs"), file);
        rows[i] = row;
        if (linked.contains(file) || !QFileInfo::exists(file)) {
            continue;
        }
        static QHash<QString, ReadFile> known;
        const auto kept = known.constFind(file);
        if (kept != known.constEnd()
            && std::all_of(kept->stamps.begin(), kept->stamps.end(), [](const auto &one) { return stamp_of(one.first) == one.second; })) {
            cadcat::NgLinkedAnswers sub = kept->answers;
            linked.insert(file, sub);
            read_links(file, sub.components, linked, depth + 1);
            linked[file] = sub;
            continue;
        }
        try {
            const QPair<qint64, qint64> stamp = stamp_of(file);
            const std::unique_ptr<NgDocument> other = NgDocument::open(file.toStdString());
            const auto ask = [&other](const char *json) {
                return QJsonDocument::fromJson(QByteArray::fromStdString(other->query(json)));
            };
            cadcat::NgLinkedAnswers sub;
            sub.components = ask(R"({"query":"components"})").object();
            sub.bodies = cadcat::bodies_of(ask(R"({"query":"bodies"})"));
            if (!other->is_product()) {
                cadcat::fill_linked_part(sub, *other, file);
            }
            const cadcat::NgLinkedAnswers answered = sub;
            linked.insert(file, sub);   // before the recursion: a file that links itself ends here
            read_links(file, sub.components, linked, depth + 1);
            linked[file] = sub;
            ReadFile read{{{file, stamp}}, answered};
            stamp_links(file, answered.components, known, read.stamps);
            known.insert(file, read);
        } catch (const std::exception &) {
            // A file that does not open stays what the kernel shows: one component with its bodies.
        }
    }
    components.insert(QStringLiteral("components"), rows);
}

} // namespace

void NgShell::rebuild_tree(Doc &doc) {
    // A product window shows the Product tree instead of a timeline (P3): the assembly's
    // occurrences, the way the classic Product Structure window carries its tree.
    const bool product = doc.document->is_product();
    const QString file_title = doc.window->windowTitle();
    const QString number = part_number(doc);
    const QString title = number.isEmpty() ? file_title : number;
    const auto ask = [&doc](const char *json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json)));
    };

    NgTreeAnswers answers;
    try {
        answers.drawings = [&] {
            QJsonArray rows;
            for (const QJsonValue &value : ask(R"({"query":"drawings"})").array()) {
                const QJsonObject row = value.toObject();
                rows.append(QJsonObject{{"id", row.value("drawing")}, {"name", row.value("name")}});
            }
            return rows;
        }();
        answers.analyses = ask(R"({"query":"analyses"})").array();
        for (const QJsonValue &value : doc.measures) {
            const QJsonObject record = value.toObject();
            QString shown = record.value(QStringLiteral("label")).toString();
            {
                // the figure beside the name: what it measured, so the row says more than its number
                const QJsonArray marks = record.value(QStringLiteral("marks")).toArray();
                const QString figure = marks.isEmpty() ? QString() : marks.at(0).toObject().value(QStringLiteral("text")).toString();
                if (!figure.isEmpty()) {
                    shown += QStringLiteral("  (%1)").arg(figure);
                }
            }
            answers.measures.append(QJsonObject{{QStringLiteral("id"), record.value(QStringLiteral("id"))}, {QStringLiteral("label"), shown},
                                                {QStringLiteral("type"), record.value(QStringLiteral("type"))}, {QStringLiteral("visible"), record.value(QStringLiteral("visible"))}});
        }
        if (product) {
            answers.components = ask(R"({"query":"components"})").object();
            read_links(QString::fromStdString(doc.document->path()), answers.components, answers.linked, 0);
            answers.joints = ask(R"({"query":"joints"})").object();
            answers.timeline = ask(R"({"query":"timeline"})").object();   // which bodies came ready (they wear the padlock)
        } else {
            answers.timeline = ask(R"({"query":"timeline"})").object();
            // Classic CAD names an extrude that cuts a Pocket and a revolve that cuts a Groove; the
            // timeline does not say what a feature does to the material, the feature's own
            // definition does (`def.operation`), so those two kinds are asked one by one.
            for (const QJsonValue &value : answers.timeline.value(QStringLiteral("features")).toArray()) {
                const QJsonObject row = value.toObject();
                const QString type = row.value(QStringLiteral("type")).toString();
                const bool combine = type == QLatin1String("combine");
                {
                    // A copy pasted With Link from a part in another file: in step with its source, or out of date.
                    const QString linked_uid = row.value(QStringLiteral("uid")).toString();
                    bool external = false;
                    for (const Doc::ExtLink &link : doc.ext_links) {
                        if (link.uid == linked_uid) {
                            answers.operations.insert(linked_uid, link_state(doc, link));
                            external = true;
                        }
                    }
                    if (external && type != QLatin1String("sketch")) {
                        continue;   // (a sketch still hands its geometry to the tree below)
                    }
                }
                if (type == QLatin1String("sketch")) {
                    if (!answers.operations.contains(row.value(QStringLiteral("uid")).toString())) {
                        if (doc.dead_elements.contains(row.value(QStringLiteral("uid")).toString())) {
                            answers.operations.insert(row.value(QStringLiteral("uid")).toString(), QStringLiteral("dead"));
                        }
                    }
                    // What a sketch holds (axes, geometry, constraints) hangs under it in the tree.
                    const QString sketch_uid = row.value(QStringLiteral("uid")).toString();
                    QJsonObject sketch_answer = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch_uid).toUtf8().constData()).object();
                    QJsonArray helper_ids;   // hidden helper geometry: the tree does not list it
                    for (const QString &id : NgSketcher::helpers_of(*doc.document, sketch_uid)) {
                        helper_ids.append(id);
                    }
                    sketch_answer.insert(QStringLiteral("helpers"), helper_ids);
                    answers.sketches.insert(sketch_uid, sketch_answer);
                    continue;
                }
                if (type == QLatin1String("curve_move")) {
                    const QString how = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(row.value(QStringLiteral("uid")).toString()).toUtf8().constData())
                                            .object().value(QStringLiteral("def")).toObject().value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
                    if (how == QLatin1String("symmetry") || how == QLatin1String("rotate") || how == QLatin1String("scaling") || how == QLatin1String("affinity")) {
                        answers.operations.insert(row.value(QStringLiteral("uid")).toString(), how);
                        continue;
                    }
                }
                if (is_wire_element(type)) {
                    // A plane, axis or point pasted as a result is a dead element (the shell remembers which).
                    const QString datum_uid = row.value(QStringLiteral("uid")).toString();
                    if (type == QLatin1String("construction_axis") && !doc.dead_elements.contains(datum_uid) && !doc.linked_elements.contains(datum_uid)
                        && ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(datum_uid).toUtf8().constData()).object().value(QStringLiteral("def")).toObject()
                                   .value(QStringLiteral("definition")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("circular_face")) {
                        answers.operations.insert(datum_uid, QStringLiteral("revolution_axis"));   // classic CAD names it Axis.n, not Line.n
                    }
                    if (doc.dead_elements.contains(datum_uid)) {
                        answers.operations.insert(datum_uid, QStringLiteral("dead"));
                    } else if (doc.linked_elements.contains(datum_uid)) {
                        answers.operations.insert(datum_uid, QStringLiteral("link"));
                    }
                    continue;
                }
                if (type == QLatin1String("move")) {
                    // A move pasted With Link is a solid that follows its source; a move along a direction or between points is a Translate.
                    const QString move_uid = row.value(QStringLiteral("uid")).toString();
                    if (!doc.linked_elements.contains(move_uid)) {
                        const QString how = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(move_uid).toUtf8().constData()).object()
                                                .value(QStringLiteral("def")).toObject().value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
                        if (how == QLatin1String("translate_along") || how == QLatin1String("point_to_point")) {
                            answers.operations.insert(move_uid, QStringLiteral("translate"));
                        } else if (how == QLatin1String("symmetry") || how == QLatin1String("rotate") || how == QLatin1String("scaling") || how == QLatin1String("affinity")) {
                            answers.operations.insert(move_uid, how);
                        }
                    }
                    if (doc.linked_elements.contains(move_uid)) {
                        // a linked surface (a body without volume) is told from a linked solid
                        const QJsonArray rows = ask(R"({"query":"bodies","volumes":true})").array();
                        bool surface = false;
                        for (const QJsonValue &body_value : rows.size() <= 40 ? rows : QJsonArray()) {
                            const QJsonObject body = body_value.toObject();
                            if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) == move_uid) {
                                surface = body.contains(QStringLiteral("volume")) && body.value(QStringLiteral("volume")).toDouble(1.0) <= 1e-9;
                            }
                        }
                        answers.operations.insert(move_uid, surface ? QStringLiteral("surfacelink") : QStringLiteral("link"));
                    }
                    continue;
                }
                if (type == QLatin1String("base")) {
                    // Surfaces that came ready are told from solids by having no volume (asked of designs of a few bodies only).
                    const QString base_uid = row.value(QStringLiteral("uid")).toString();
                    const QJsonArray rows = answers.operations.contains(base_uid) ? QJsonArray()
                                                : ask(R"({"query":"bodies","volumes":true})").array();
                    int own = 0, flat = 0;
                    for (const QJsonValue &value : rows.size() <= 40 ? rows : QJsonArray()) {
                        const QJsonObject body = value.toObject();
                        if (body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0) != base_uid) {
                            continue;
                        }
                        ++own;
                        flat += body.contains(QStringLiteral("volume")) && !body.value(QStringLiteral("mesh")).toBool(false)
                                && body.value(QStringLiteral("volume")).toDouble(1.0) <= 1e-9;
                    }
                    if (own > 0 && own == flat) {
                        answers.operations.insert(base_uid, QStringLiteral("surface"));
                    }
                    continue;
                }
                if (type != QLatin1String("extrude") && type != QLatin1String("revolve") && type != QLatin1String("sweep") && !combine) {
                    continue;
                }
                const QString uid = row.value(QStringLiteral("uid")).toString();
                const QJsonObject feature =
                    ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())
                        .object();
                if (combine) {
                    // A Boolean operation names its target and tool bodies; the tree files them.
                    answers.combines.insert(uid, feature.value(QStringLiteral("def")).toObject());
                    continue;
                }
                answers.operations.insert(
                    uid, feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("surface")).toBool(false)
                             ? QStringLiteral("surface")
                             : feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("operation")).toString());
            }
        }
        answers.geo_sets = geo_sets(doc);
        answers.bodies = bodies_of(ask(R"({"query":"bodies"})"));
        answers.empty_bodies = doc.empty_bodies;
        answers.work_body = doc.work_body;
        answers.feature_body = doc.feature_body;
    } catch (const KernelError &error) {
        // The kernel is the only truth (P1): when it cannot answer, the tree shows the
        // part's name and its datums, not a guess.
        report_error(QString::fromStdString(error.what()));
        answers = NgTreeAnswers{};
    }

    NgTreeNode tree = product ? build_product_tree(title, answers) : build_part_tree(title, answers);
    if (product) {
        // A part inside a sub-assembly is greyed while all its bodies of the assembly are hidden (the rows come from its file).
        QHash<QString, bool> shown;
        try {
            const QJsonDocument rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})")));
            for (const QJsonValue &row : (rows.isArray() ? rows.array() : rows.object().value(QStringLiteral("bodies")).toArray())) {
                shown.insert(row.toObject().value(QStringLiteral("uid")).toString(), row.toObject().value(QStringLiteral("visible")).toBool(true));
            }
        } catch (const KernelError &) {
        }
        const std::function<void(NgTreeNode &)> grey = [&](NgTreeNode &node) {
            if ((node.kind == NgNodeKind::Occurrence || node.kind == NgNodeKind::Component) && node.uid.isEmpty() && !node.link.isEmpty()) {
                const QStringList bodies = bodies_of_file(*doc.document, QFileInfo(node.link).absoluteFilePath());
                bool any = false, all_hidden = true;
                for (const QString &body : bodies) {
                    any = true;
                    all_hidden = all_hidden && !shown.value(body, true);
                }
                if (any && all_hidden) {
                    node.state = NgNodeState::Hidden;
                }
            }
            for (NgTreeNode &child : node.children) {
                grey(child);
            }
        };
        grey(tree);
    }
    if (!product && doc.context != nullptr) {
        tree = context_tree(doc, tree);   // the part edited in its product: the product's tree, this part's tree in its place
    }
    if (hidden_kinds_ != 0 && doc.viewer != nullptr) {
        // What View > Show / Hide took out of the picture stands grey, like anything hidden.
        QSet<QString> names = doc.viewer->names_hidden_by_kind();
        if ((hidden_kinds_ & NgViewer::HideSurfaces) != 0) {
            // The picture knows an assembly's surfaces only as the assembly's bodies; a part's own rows are told from its file.
            for (auto part = answers.linked.cbegin(); part != answers.linked.cend(); ++part) {
                QHash<QString, bool> sheets;   // by the feature that made the bodies: all of them surfaces
                for (const QJsonValue &value : part.value().bodies) {
                    const QJsonObject body = value.toObject();
                    const QString feature = body.value(QStringLiteral("uid")).toString().section(QLatin1Char('.'), 0, 0);
                    sheets.insert(feature, sheets.value(feature, true) && body.value(QStringLiteral("kind")).toString() == QLatin1String("sheet"));
                }
                for (auto it = sheets.cbegin(); it != sheets.cend(); ++it) {
                    if (it.value()) {
                        names.insert(QStringLiteral("ctx:%1|%2").arg(part.key(), it.key()));
                    }
                }
            }
        }
        const std::function<void(NgTreeNode &)> dim = [&](NgTreeNode &node) {
            for (NgTreeNode &child : node.children) {
                dim(child);
            }
            bool hidden = node.kind == NgNodeKind::Datum && !node.plane.isEmpty() && (hidden_kinds_ & NgViewer::HideOriginPlanes) != 0;
            if (node.kind == NgNodeKind::Feature || node.kind == NgNodeKind::Body || node.kind == NgNodeKind::PartBody) {
                hidden = (!node.uid.isEmpty() && names.contains(node.uid)) || (!node.context_key.isEmpty() && names.contains(node.context_key));
            } else if (node.kind == NgNodeKind::GeoSet && !node.children.isEmpty()) {
                hidden = std::all_of(node.children.cbegin(), node.children.cend(), [](const NgTreeNode &child) { return child.state == NgNodeState::Hidden; });
            }
            if (hidden && (node.state == NgNodeState::Normal || node.state == NgNodeState::Warning)) {
                node.state = NgNodeState::Hidden;
            }
        };
        dim(tree);
    }
    {
        const std::function<void(NgTreeNode &)> dim_marks = [&](NgTreeNode &node) {
            for (NgTreeNode &child : node.children) {
                dim_marks(child);
            }
            if (node.kind == NgNodeKind::Constraint && !node.item_id.startsWith(QLatin1String("rigid:"))
                && (node.state == NgNodeState::Normal || node.state == NgNodeState::Warning)
                && ((hidden_kinds_ & NgViewer::HideConstraintMarks) != 0
                    || (node.item_id.startsWith(QLatin1String("ground:")) && doc.hidden_grounds.contains(node.item_id.mid(7))))) {
                node.state = NgNodeState::Hidden;
            }
        };
        dim_marks(tree);
    }
    const bool first_tree = doc.tree_model->rowCount() == 0;
    apply_tree(doc, tree);
    if (!product && doc.context != nullptr) {
        doc.tree->expand_all();
    }
    if (product && NgTreeSettings::load().expand_product) {
        doc.tree->expand_all();   // a new product opens to show its parts
    } else if (product && first_tree) {
        doc.tree->collapse_all();   // the parts listed, each closed; from then on the person's own folding stays
    }
    sync_section(doc);
}


void NgShell::edit_construction(Doc &doc, const QString &uid) {
    // A point, a plane or a line made with the Wireframe bar opens its definition again (a double click in the tree or on it in the 3D view).
    if (doc.document->is_product() || (doc.sketcher != nullptr && doc.sketcher->active())) {
        return;
    }
    try {
        const QString type = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())))
                                 .object().value(QStringLiteral("type")).toString();
        if (type == QLatin1String("construction_point")) {
            point_dialog(uid);
        } else if (type == QLatin1String("construction_plane")) {
            plane_dialog(uid);
        } else if (type == QLatin1String("construction_axis") && QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())))
                                                                    .object().value(QStringLiteral("def")).toObject().value(QStringLiteral("definition")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("circular_face")) {
            axis_dialog(doc, uid);
        } else if (type == QLatin1String("construction_axis") || type == QLatin1String("line")) {
            line_dialog(doc, uid);
        } else if (type == QLatin1String("spline")) {
            spline_dialog(doc, uid);
        } else if (type == QLatin1String("project_curve")) {
            project_dialog(doc, uid);
        } else if (type == QLatin1String("intersect")) {
            intersect_dialog(doc, uid);
        } else if (type == QLatin1String("boundary")) {
            boundary_dialog(doc, uid);
        } else if (type == QLatin1String("join_curve")) {
            join_dialog(doc, uid);
        } else if (type == QLatin1String("trim_curve")) {
            trim_dialog(doc, uid);
        } else if (type == QLatin1String("split_curve")) {
            split_dialog(doc, uid);
        } else if (type == QLatin1String("circle")) {
            circle_dialog(doc, uid);
        } else if (type == QLatin1String("spiral_curve")) {
            spiral_dialog(doc, uid);
        } else if (type == QLatin1String("helix_curve")) {
            helix_dialog(doc, uid);
        } else if (type == QLatin1String("corner")) {
            corner_dialog(doc, uid);
        } else if (type == QLatin1String("curve_move")) {
            const QString how = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())))
                                    .object().value(QStringLiteral("def")).toObject().value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
            translate_dialog(doc, uid, how == QLatin1String("symmetry")  ? TRANSFORM_SYMMETRY
                                    : how == QLatin1String("rotate")  ? TRANSFORM_ROTATE
                                    : how == QLatin1String("scaling") ? TRANSFORM_SCALING
                                    : how == QLatin1String("affinity") ? TRANSFORM_AFFINITY
                                                                      : TRANSFORM_TRANSLATE);
        } else if (type == QLatin1String("connect_curve")) {
            connect_curve_dialog(doc, uid);
        } else if (type == QLatin1String("polyline")) {
            polyline_dialog(doc, uid);
        } else if (type == QLatin1String("coordinate_system")) {
            axis_system_dialog(doc, uid);
        }
    } catch (const KernelError &) {
    }
}

void NgShell::on_tree_double_click(Doc &doc, const QModelIndex &index) {
    // The classic double-click works on a component: a linked one takes you
    // into its file - its window when it stands open, opened otherwise -
    // and an internal one becomes the document's active component, so
    // the next feature is built inside it (P3). It works on the
    // placement's row and on the definition's row alike (P3+).
    QStandardItem *item = doc.tree_model->itemFromIndex(index);
    if (item == nullptr) {
        return;
    }
    QString kind = item->data(KindRole).toString();
    if (kind == QLatin1String("drawing")) {
        open_drawing(doc, item->data(UidRole).toString());
        return;
    }
    if (kind == QLatin1String("analysis")) {
        open_section(item->data(UidRole).toString());
        return;
    }
    if (kind == QLatin1String("measure")) {
        // A kept measure tells what it measured (the lines are as they were measured; Update asks the kernel again).
        for (const QJsonValue &value : doc.measures) {
            const QJsonObject record = value.toObject();
            if (record.value(QStringLiteral("id")).toString() == item->data(UidRole).toString()) {
                QStringList lines;
                for (const QJsonValue &line : record.value(QStringLiteral("lines")).toArray()) {
                    lines << line.toString();
                }
                QMessageBox::information(this, record.value(QStringLiteral("label")).toString(), lines.join(QLatin1Char('\n')));
            }
        }
        return;
    }
    if (doc.context != nullptr && !doc.document->is_product() && item->data(UidRole).toString().isEmpty()
        && kind != QLatin1String("root") && kind != QLatin1String("occurrence") && kind != QLatin1String("component")
        && !(doc.sketcher != nullptr && doc.sketcher->active())) {
        // A row inside another part of the assembly (its planes, bodies, features): a double-click anywhere edits that part.
        QStandardItem *owner = item->parent();
        while (owner != nullptr && owner->data(KindRole).toString() != QLatin1String("occurrence")
               && owner->data(KindRole).toString() != QLatin1String("component")) {
            owner = owner->parent();
        }
        QString owner_link = owner != nullptr ? owner->data(LinkRole).toString() : QString();
        for (int row = 0; owner != nullptr && owner_link.isEmpty() && row < owner->rowCount(); ++row) {
            owner_link = owner->child(row)->data(LinkRole).toString();
        }
        const QString owner_file = link_file(*doc.context, owner_link);
        if (owner != nullptr && !owner_file.isEmpty()
            && owner_file != QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath()) {
            enter_part(doc, owner->data(ComponentRole).toString(), owner->data(ComponentNameRole).toString(), owner_link,
                       owner->data(UidRole).toString());
            return;
        }
    }
    if (doc.context != nullptr && !doc.document->is_product()
        && (kind == QLatin1String("root") || kind == QLatin1String("occurrence") || kind == QLatin1String("component"))
        && !(doc.sketcher != nullptr && doc.sketcher->active())) {
        // The part is edited in its product: a double-click on the product goes back to the assembly (Assembly Design),
        // on another part edits that one in the same way, on this part stays.
        if (kind == QLatin1String("root")) {
            leave_part(doc);   // back to the assembly (Assembly Design)
            return;
        }
        // Anywhere in the tree: a part is edited at once (no way back through the assembly), a sub-assembly takes you to the
        // assembly with that sub-assembly active.
        QString link = item->data(LinkRole).toString();
        for (int row = 0; link.isEmpty() && row < item->rowCount(); ++row) {
            link = item->child(row)->data(LinkRole).toString();   // (the definition's row under the placement carries it too)
        }
        bool sub_assembly = false;
        for (int row = 0; row < item->rowCount(); ++row) {
            sub_assembly = sub_assembly || item->child(row)->data(KindRole).toString() == QLatin1String("occurrence");
        }
        const QString file = link_file(*doc.context, link);
        const QString component = item->data(ComponentRole).toString();
        if (sub_assembly) {
            leave_part(doc);   // the assembly, with that sub-assembly the active one
            if (!component.isEmpty() && link.isEmpty()) {
                try {
                    doc.document->command(command_json(kernel_command(QStringLiteral("activate_component"),
                                                                      {{QStringLiteral("component"), component}}))
                                              .toStdString());
                    refresh_document(doc, false);
                    activate_workbench(&doc);
                } catch (const KernelError &error) {
                    report_error(QString::fromStdString(error.what()));
                }
            }   // (a sub-assembly that is a file of its own stays in this window: Open in New Window is the way to its file)
            return;
        }
        const QString own = QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath();
        if (!file.isEmpty() && file != own) {
            enter_part(doc, component, item->data(ComponentNameRole).toString(), link, item->data(UidRole).toString());
        }
        return;
    }
    if (kind == QLatin1String("feature") && !doc.document->is_product() && !item->data(UidRole).toString().isEmpty()
        && !(doc.sketcher != nullptr && doc.sketcher->active())) {
        // A point or a plane made with the Wireframe bar opens its definition again.
        const QString feature_uid = item->data(UidRole).toString();
        try {
            const QJsonObject feature = QJsonDocument::fromJson(QByteArray::fromStdString(
                                            doc.document->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(feature_uid).toUtf8().constData())))
                                            .object();
            const QString feature_type = feature.value(QStringLiteral("type")).toString();
            if (is_wire_element(feature_type) || feature_type == QLatin1String("coordinate_system")) {
                edit_construction(doc, feature_uid);
                return;
            }
        } catch (const KernelError &) {
        }
    }
    if (doc.sketcher != nullptr && doc.sketcher->active()) {
        // A pattern's row opens its definition again.
        const QString sketch_item = item->data(SketchItemRole).toString();
        const int slash = sketch_item.indexOf(QLatin1Char('/'));
        if (slash > 0 && sketch_item.left(slash) == doc.sketcher->sketch_uid() && doc.sketcher->edit_pattern(sketch_item.mid(slash + 1))) {
            return;
        }
    }
    if (kind == QLatin1String("feature") && !doc.document->is_product() && !item->data(UidRole).toString().isEmpty()
        && doc.sketcher != nullptr && doc.sketcher->active()) {
        return;   // a sketch is open: the tree waits
    }
    if (kind == QLatin1String("feature") && !doc.document->is_product() && !item->data(UidRole).toString().isEmpty()) {
        // A Pad opens its definition again for editing (the classic double-click on a feature).
        const QString uid = item->data(UidRole).toString();
        try {
            const QJsonObject feature = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                            QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())))
                                            .object();
            if (feature.value(QStringLiteral("type")).toString() == QLatin1String("extrude") && feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("surface")).toBool(false)) {
                surface_extrude_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("ruled_surface")
                       || feature.value(QStringLiteral("type")).toString() == QLatin1String("curve_extrude")) {
                surface_extrude_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("extrapolate")) {
                extrapolate_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("heal")) {
                heal_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("blend")) {
                blend_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("fill")) {
                fill_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("join")) {
                join_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("trim")) {
                trim_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("split")) {
                split_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("curve_revolve")
                       || (feature.value(QStringLiteral("type")).toString() == QLatin1String("revolve")
                           && feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("surface")).toBool(false))) {
                revolve_surface_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("move")
                       && QStringList{QStringLiteral("translate_along"), QStringLiteral("point_to_point"), QStringLiteral("symmetry"), QStringLiteral("rotate"), QStringLiteral("scaling"), QStringLiteral("affinity")}.contains(
                           feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString())) {
                const QString how = feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("transform")).toObject().value(QStringLiteral("type")).toString();
                translate_dialog(doc, uid, how == QLatin1String("symmetry")  ? TRANSFORM_SYMMETRY
                                    : how == QLatin1String("rotate")  ? TRANSFORM_ROTATE
                                    : how == QLatin1String("scaling") ? TRANSFORM_SCALING
                                    : how == QLatin1String("affinity") ? TRANSFORM_AFFINITY
                                                                      : TRANSFORM_TRANSLATE);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("close_surface")) {
                close_surface_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("thicken")) {
                thick_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("rectangular_pattern")) {
                pattern_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("circular_pattern")) {
                pattern_dialog(doc, uid, true);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("pattern_at_points")) {
                user_pattern_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("path_pattern")) {
                curve_pattern_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("mirror")) {
                mirror_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("multi_loft")) {
                loft_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("offset_surface")) {
                offset_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("extract")) {
                extract_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("curve_sweep")) {
                sweep_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("sweep")) {
                rib_dialog(doc, uid, false);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("extrude")) {
                pad_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("fillet")) {
                dress_edit(uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("chamfer")) {
                dress_edit(uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("draft")) {
                draft_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("combine")) {
                boolean_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("delete_face")) {
                remove_face_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("move_face")) {
                move_face_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("offset_face")) {
                thickness_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("shell")) {
                shell_dialog(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("revolve")) {
                revolve_dialog(doc, uid, false);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("hole")) {
                open_hole_panel(doc, uid);
            } else if (feature.value(QStringLiteral("type")).toString() == QLatin1String("sketch") && doc.sketcher != nullptr) {
                start_sketch(doc, QString(), uid);   // a sketch is taken up again for editing
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
        return;
    }
    if (doc.document->is_product() && kind != QLatin1String("occurrence") && kind != QLatin1String("component")) {
        // A row inside a part of the assembly (its planes, bodies, features): a double-click anywhere in it takes you into
        // that part, as on the part's own row.
        for (QStandardItem *owner = item->parent(); owner != nullptr; owner = owner->parent()) {
            const QString owner_kind = owner->data(KindRole).toString();
            if (owner_kind == QLatin1String("occurrence") || owner_kind == QLatin1String("component")) {
                item = owner;
                kind = owner_kind;
                break;
            }
        }
    }
    if (kind != QLatin1String("occurrence") && kind != QLatin1String("component")) {
        return;
    }
    const QString link = item->data(LinkRole).toString();
    // Read what is needed now: the rebuild below deletes the tree's items.
    const QString component_uid = item->data(ComponentRole).toString();
    const QString component_name = item->data(ComponentNameRole).toString();
    if (!link.isEmpty()) {
        edit_in_context(doc, component_uid, component_name, link, item->data(UidRole).toString());   // the part opens in Part Design with the assembly around it
        return;
    }
    if (component_uid.isEmpty()) {
        return;   // a row of a linked file without a file of its own: nothing of this product's to activate
    }
    try {
        doc.document->command(command_json(kernel_command(
                                  QStringLiteral("activate_component"),
                                  {{QStringLiteral("component"), component_uid}}))
                                  .toStdString());
        refresh_document(doc, false);
        activate_workbench(&doc);   // a part takes Part Design, a sub-assembly keeps Assembly Design
        statusBar()->showMessage(QCoreApplication::translate("cadcat", "%1 is the active component").arg(component_name), 3000);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

namespace {
QStringList body_names_of(NgDocument &document);   // (defined below)
std::vector<std::string> to_std(const QStringList &list);
} // namespace

void NgShell::edit_in_context(Doc &product, const QString &component, const QString &name, const QString &link,
                              const QString &occurrence) {
    enter_part(product, component, name, link, occurrence);   // in the same window: the assembly stays around the part
}

NgShell::Doc *NgShell::window_doc_of(Doc &any) {
    for (Doc *doc : docs_) {
        if (doc->window == any.window) {
            return doc;
        }
    }
    return nullptr;
}

void NgShell::clear_part_state(Doc &doc) {
    doc.empty_bodies.clear();
    doc.empty_counter = 0;
    doc.work_body.clear();
    doc.feature_body.clear();
    doc.dead_elements.clear();
    doc.linked_elements.clear();
    doc.ext_links.clear();
    doc.graphics.clear();
    doc.measures = QJsonArray();
    doc.drawing_hidden = QJsonObject();
    doc.line_meta = QJsonObject();
    doc.point_meta = QJsonObject();
    doc.fillet_meta = QJsonObject();
    doc.state_written.clear();
    doc.selected_plane.clear();
    doc.awaiting_plane = false;
    doc.sel_kind.clear();
    doc.sel_uid.clear();
    doc.sel_label.clear();
}

NgDocument *NgShell::open_document_at(const QString &absolute_file) {
    for (Doc *doc : docs_) {
        if (QFileInfo(QString::fromStdString(doc->document->path())).absoluteFilePath() == absolute_file) {
            return doc->document.get();
        }
        if (doc->context != nullptr && QFileInfo(QString::fromStdString(doc->context->document->path())).absoluteFilePath() == absolute_file) {
            return doc->context->document.get();   // the assembly parked behind the part being edited
        }
        for (auto &entry : doc->parts) {
            if (QFileInfo(QString::fromStdString(entry.second.document->path())).absoluteFilePath() == absolute_file) {
                return entry.second.document.get();   // a part opened in this window and waiting
            }
        }
    }
    return nullptr;
}

void NgShell::enter_part(Doc &window, const QString &component, const QString &name, const QString &link, const QString &occurrence) {
    // The classic double-click on a part: Part Design in the same window, the assembly stays around the part and its tree above.
    Doc *shown = window_doc_of(window);
    if (shown == nullptr) {
        return;
    }
    const Doc &assembly = shown->context != nullptr ? *shown->context : *shown;
    const QString file = link_file(assembly, link);
    if (file.isEmpty()) {
        return;
    }
    if (shown->context != nullptr && QFileInfo(QString::fromStdString(shown->document->path())).absoluteFilePath() == file) {
        return;   // this part is the one being edited
    }
    for (Doc *other : docs_) {
        if (other != shown && QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath() == file) {
            mdi_->setActiveSubWindow(other->window);   // it stands open in a window of its own: not opened twice
            statusBar()->showMessage(QCoreApplication::translate("cadcat", "%1 is open in its own window").arg(name), 4000);
            return;
        }
    }
    std::unique_ptr<NgDocument> part;
    NgSketcher *sketcher = nullptr;
    QStringList names;
    const auto waiting = shown->parts.find(file);
    if (waiting != shown->parts.end()) {
        part = std::move(waiting->second.document);
        sketcher = waiting->second.sketcher;
        names = waiting->second.names;
        shown->parts.erase(waiting);
    } else {
        try {
            part = NgDocument::open(file.toStdString());
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        names = body_names_of(*part);   // before anything is pasted into it
    }
    if (part->is_product()) {
        statusBar()->showMessage(QCoreApplication::translate("cadcat", "%1 is a sub-assembly: Open in New Window opens its file").arg(name), 4000);
        return;   // (the sub-assembly's rows are in this window's tree already)
    }
    if (shown->context != nullptr) {
        leave_part(*shown, false);   // from one part straight to the next: the assembly is back for an instant
    }
    auto *parked = new Doc;   // the assembly, put aside behind the part
    parked->document = std::move(shown->document);
    parked->window = shown->window;
    parked->viewer = shown->viewer;
    parked->tree = shown->tree;
    parked->tree_model = shown->tree_model;
    parked->base_name = shown->base_name;
    shown->document = std::move(part);
    shown->context = parked;
    shown->context_component = component;
    shown->context_occurrence = occurrence;
    shown->context_names = names;
    if (sketcher == nullptr) {
        sketcher = new NgSketcher(*shown->document, *shown->viewer, shown->viewer);
        wire_sketcher(shown, sketcher);
    }
    shown->sketcher = sketcher;
    shown->base_name = QFileInfo(file).fileName();
    clear_part_state(*shown);
    load_part_state(*shown);
    shown->viewer->set_datum_planes(true);
    // The part is drawn in its own coordinates, the assembly around it: the camera goes with them, so nothing moves on the
    // screen. The assembly's constraint marks are its own and step aside.
    shown->viewer->set_constraint_marks({});
    shown->viewer->carry_camera(inverse_rigid(frame_of(*shown)));
    refresh_document(*shown, false);
    activate_workbench(shown);
    update_titles();
    statusBar()->showMessage(QCoreApplication::translate("cadcat", "%1 is edited in %2").arg(name, parked->base_name), 4000);
}

void NgShell::leave_part(Doc &window, bool refresh) {
    Doc *shown = window_doc_of(window);
    if (shown == nullptr || shown->context == nullptr) {
        return;
    }
    if (shown->sketcher != nullptr && shown->sketcher->active()) {
        shown->sketcher->end();
    }
    save_part_state(*shown);
    shown->viewer->carry_camera(frame_of(*shown));   // back into the assembly's coordinates
    Doc::PartSession session;
    session.document = std::move(shown->document);
    session.sketcher = shown->sketcher;
    session.names = shown->context_names;
    const QString key = QFileInfo(QString::fromStdString(session.document->path())).absoluteFilePath();
    shown->parts[key] = std::move(session);
    Doc *parked = shown->context;
    shown->document = std::move(parked->document);
    shown->base_name = parked->base_name;
    shown->context = nullptr;
    shown->context_component.clear();
    shown->context_occurrence.clear();
    shown->context_names.clear();
    shown->sketcher = nullptr;
    delete parked;
    clear_part_state(*shown);
    load_part_state(*shown);   // the assembly's own (its graphic properties)
    shown->viewer->set_datum_planes(false);
    shown->viewer->set_context({});
    if (refresh) {
        refresh_document(*shown, false);
        activate_workbench(shown);
        update_titles();
    }
}

namespace {

QStringList body_names_of(NgDocument &document) {
    QStringList names;
    try {
        for (const QJsonValue &row : QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})"))).array()) {
            names.append(row.toObject().value(QStringLiteral("name")).toString());
        }
    } catch (const KernelError &) {
    }
    return names;
}

std::vector<std::string> to_std(const QStringList &list) {
    std::vector<std::string> out;
    for (const QString &item : list) {
        out.push_back(item.toStdString());
    }
    return out;
}

} // namespace

QString NgShell::link_file(const Doc &product, const QString &link) const {
    if (link.isEmpty()) {
        return QString();
    }
    QString file = link;
    if (QDir::isRelativePath(file) && !product.document->path().empty()) {
        file = QFileInfo(QString::fromStdString(product.document->path())).dir().filePath(file);
    }
    return QFileInfo(file).absoluteFilePath();
}

NgPartRef NgShell::context_ref(const Doc &part) const {
    return NgPartRef{part.context_component.toStdString(), part.context_occurrence.toStdString(), to_std(part.context_names)};
}

void NgShell::refresh_context(Doc &part) {
    if (part.document->is_product() || part.viewer == nullptr) {
        return;
    }
    try {
        std::vector<NgBody> around;
        if (part.context != nullptr) {
            const QString own = QFileInfo(QString::fromStdString(part.document->path())).absoluteFilePath();
            std::array<double, 16> world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            if (const QString clicked = clicked_instance(part); !clicked.isEmpty()) {
                // Only the clicked placement is left out: the other pieces of the same part stay around it.
                std::vector<bool> skip;
                const QJsonArray instances = QJsonDocument::fromJson(QByteArray::fromStdString(part.context->document->query(R"({"query":"instances"})"))).array();
                for (const QJsonValue &value : instances) {
                    if (value.toObject().value(QStringLiteral("visible")).toBool(true)) {
                        skip.push_back(value.toObject().value(QStringLiteral("occurrence")).toString() == clicked);
                    }
                }
                around = part.context->document->bodies_around_flags(skip, frame_of(part));
            } else if (part_world(*part.context->document, own, world, world)) {
                // Found by its file: also inside a sub-assembly linked from a file, where the bodies are merged.
                around = part.context->document->bodies_around_flags(part_flags(*part.context->document, own), world);
            } else {
                around = part.context->document->bodies_around(context_ref(part));   // an internal component
            }
        }
        part.viewer->set_context(std::move(around));
    } catch (const KernelError &) {
        part.viewer->set_context({});
    }
}

NgTreeNode NgShell::context_tree(Doc &part, const NgTreeNode &part_tree) {
    Doc *product = part.context;
    NgTreeAnswers answers;
    try {
        answers.components = QJsonDocument::fromJson(QByteArray::fromStdString(product->document->query(R"({"query":"components"})"))).object();
        read_links(QString::fromStdString(product->document->path()), answers.components, answers.linked, 0);
        answers.joints = QJsonDocument::fromJson(QByteArray::fromStdString(product->document->query(R"({"query":"joints"})"))).object();
    } catch (const KernelError &) {
        return part_tree;
    }
    NgTreeNode root = build_product_tree(product->base_name, answers);
    bool grafted = false;
    // The part's row is found by its file (a part inside a sub-product that was linked from a file has no component of the
    // product's own): the placement that is meant when the part stands twice, else the first one.
    const QString own = QFileInfo(QString::fromStdString(part.document->path())).absoluteFilePath();
    const auto graft_pass = [&](bool strict) {
        const std::function<void(NgTreeNode &)> graft = [&](NgTreeNode &node) {
            if (grafted) {
                return;
            }
            const bool row = node.kind == NgNodeKind::Occurrence || node.kind == NgNodeKind::Component;
            const bool same_file = row && !node.link.isEmpty() && !part.document->path().empty() && link_file(*product, node.link) == own;
            const bool same_component = row && !part.context_component.isEmpty() && node.component == part.context_component;
            const bool meant = !strict || part.context_occurrence.isEmpty() || node.uid == part.context_occurrence
                               || node.kind == NgNodeKind::Component;
            if ((same_file || (same_component && node.link.isEmpty())) && meant) {
                node.children = part_tree.children;   // what the part holds now, live, not what its file held
                node.current = true;                  // the object in work
                grafted = true;
                return;
            }
            for (NgTreeNode &child : node.children) {
                graft(child);
            }
        };
        graft(root);
    };
    graft_pass(true);
    if (!grafted) {
        graft_pass(false);
    }
    return grafted ? root : part_tree;
}

void NgShell::set_workbench_menu(const QString &id) {
    // Classic CAD gives every workbench the same menu bar and lets the work
    // arrive through Insert, the settings through Tools, and Assembly
    // Design analyses through Analyze. The R19 workbench descriptions
    // (prtugwd0101, asmugwd01xx) are the source of every entry; what
    // has no kernel path yet stands greyed, the way classic CAD greys a
    // command over a selection that cannot run it.
    const NgWorkbench *entry = workbench(id);
    if (insert_menu_ == nullptr) {
        struct { QMenu **menu; const char *title; } bar_entries[] = {
            {&insert_menu_, QT_TR_NOOP("&Insert")}, {&tools_menu_, QT_TR_NOOP("&Tools")},
            {&analyze_menu_, QT_TR_NOOP("A&nalyze")},
        };
        for (auto &bar_entry : bar_entries) {
            *bar_entry.menu = new QMenu(tr(bar_entry.title), this);
            menuBar()->insertMenu(window_menu_->menuAction(), *bar_entry.menu);
        }
    }
    const bool assembly = entry != nullptr && id == QLatin1String("product.assembly");
    insert_menu_->menuAction()->setVisible(entry != nullptr);
    tools_menu_->menuAction()->setVisible(false);   // its entries are not made yet; Options is in the menu bar's Tools
    analyze_menu_->menuAction()->setVisible(entry != nullptr);   // Part Design has its Analyze menu too (the measures)
    for (QAction *action : assembly_edit_actions_) {
        action->setVisible(assembly);
    }
    if (entry == nullptr) {
        if (part_bar_ != nullptr) {
            part_bar_->setVisible(false);
        }
        return;   // the start page, or a workbench this program lacks
    }

    if (part_bar_ == nullptr) {
        build_part_bar();
    }
    update_part_bar();
    insert_menu_->clear();
    tools_menu_->clear();
    analyze_menu_->clear();
    if (id == QLatin1String("part.solid")) {
        // The Part Design page of the bar. The sketcher is the next
        // P1 step and Pad and Pocket wait greyed with no profile to
        // rise from, as they do in classic CAD over an empty body.
        // The order of the classic Insert menu in Part Design, kept to what this program will build: what the
        // kernel cannot do yet stands greyed, what nobody asked for (annotations, knowledge templates,
        // instantiating from a document) is left out until it is needed (docs/PLAN-DALSI.md).
        insert_menu_->addAction(tr("&Body"), this, [this] { insert_body(); });
        insert_menu_->addAction(tr("&Geometry Folder"), this, [this] { insert_geo_set(); });
        grey_all(insert_menu_, {QT_TR_NOOP("&Ordered Geometry Folder")});
        insert_menu_->addSeparator();
        grey_all(insert_menu_->addMenu(tr("&Constraints")),
                 {QT_TR_NOOP("Constraint"), QT_TR_NOOP("Constraint Defined in Dialog Box...")});
        {
            QMenu *sketcher = insert_menu_->addMenu(tr("Ske&tcher"));
            sketcher->addAction(tr("Sketch"), this, [this] { begin_sketch(); });
            greyed(sketcher, tr("Positioned Sketch"));
        }
        insert_menu_->addAction(tr("&Axis System..."), this, [this] { insert_axis_system(); });
        insert_menu_->addAction(tr("Plane"), this, [this] { plane_dialog(QString(), 0); });
        insert_menu_->addAction(tr("Axis"), this, [this] { insert_axis(); });
        insert_menu_->addSeparator();
        {
            QMenu *based = insert_menu_->addMenu(tr("Sketch-&Based Features"));
            based->addAction(tr("Extrude"), this, [this] { insert_pad(); });
            based->addAction(tr("Extruded Cut"), this, [this] { insert_pocket(); });
            based->addAction(tr("Revolve"), this, [this] { insert_shaft(); });
            based->addAction(tr("Revolved Cut"), this, [this] { insert_groove(); });
            based->addAction(tr("Rib"), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { rib_dialog(*doc, QString(), false); } });
            based->addAction(tr("Slot"), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { rib_dialog(*doc, QString(), true); } });
            based->addAction(tr("Hole"), this, [this] { insert_hole(); });
        }
        {
            QMenu *dress_up = insert_menu_->addMenu(tr("&Dress-Up Features"));
            dress_up->addAction(tr("Edge Fillet..."), this, [this] { insert_fillet(0); });
            dress_up->addAction(tr("Variable Radius Fillet..."), this, [this] { insert_fillet(1); });
            dress_up->addAction(tr("Chordal Fillet..."), this, [this] { insert_fillet(2); });
            dress_up->addAction(tr("Chamfer..."), this, [this] { insert_chamfer(); });
            dress_up->addAction(tr("Draft Angle..."), this, [this] { insert_draft(); });
            dress_up->addAction(tr("Shell..."), this, [this] { insert_shell(); });
            dress_up->addAction(tr("Move Face..."), this, [this] { insert_move_face(); });
            dress_up->addAction(tr("Thickness..."), this, [this] { insert_thickness(); });
            dress_up->addAction(tr("Remove Face..."), this, [this] { insert_remove_face(); });
        }
        {
            QMenu *curves = insert_menu_->addMenu(tr("Cur&ves and Surfaces"));
            const auto part_doc = [this]() -> Doc * {
                Doc *doc = active_doc();
                return doc != nullptr && !doc->document->is_product() ? doc : nullptr;
            };
            curves->addAction(tr("&Point..."), this, [this, part_doc] { if (part_doc() != nullptr) { point_dialog(); } });
            curves->addAction(tr("&Line..."), this, [this] { insert_line(); });
            curves->addAction(tr("Pol&yline..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { polyline_dialog(*doc, QString()); } });
            curves->addAction(tr("&Circle..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { circle_dialog(*doc, QString()); } });
            curves->addAction(tr("&Spline..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { spline_dialog(*doc, QString()); } });
            curves->addAction(tr("&Helix..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { helix_dialog(*doc, QString()); } });
            curves->addAction(tr("Spi&ral..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { spiral_dialog(*doc, QString()); } });
            curves->addSeparator();
            curves->addAction(tr("Pro&jection..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { project_dialog(*doc, QString()); } });
            curves->addAction(tr("&Intersection..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { intersect_dialog(*doc, QString()); } });
            curves->addAction(tr("&Boundary..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { boundary_dialog(*doc, QString()); } });
            curves->addAction(tr("E&xtract..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { extract_dialog(*doc, QString()); } });
            curves->addSeparator();
            curves->addAction(tr("Extruded S&urface..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { surface_extrude_dialog(*doc, QString()); } });
            curves->addAction(tr("Revol&ved Surface..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { revolve_surface_dialog(*doc, QString()); } });
            curves->addAction(tr("&Fill..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { fill_dialog(*doc, QString()); } });
            curves->addSeparator();
            curves->addAction(tr("&Join..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { join_dialog(*doc, QString()); } });
            curves->addAction(tr("S&plit..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { split_dialog(*doc, QString()); } });
            curves->addAction(tr("&Trim..."), this, [this, part_doc] { if (Doc *doc = part_doc()) { trim_dialog(*doc, QString()); } });
        }
        QMenu *surface_based = insert_menu_->addMenu(tr("Surface-Ba&sed Features"));
        surface_based->addAction(tr("Split..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { split_dialog(*doc); } });
        surface_based->addAction(tr("Trim..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { trim_dialog(*doc); } });
        surface_based->addAction(tr("Healing..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { heal_dialog(*doc); } });
        surface_based->addAction(tr("Join..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { join_dialog(*doc); } });
        surface_based->addAction(tr("Solid from Surfaces..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { close_surface_dialog(*doc, QString()); } });
        surface_based->addAction(tr("Thick Surface..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { thick_dialog(*doc, QString()); } });
        QMenu *transforms = insert_menu_->addMenu(tr("T&ransformation Features"));
        transforms->addAction(tr("Translation..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString()); } });
        transforms->addAction(tr("Rotation..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_ROTATE); } });
        transforms->addAction(tr("Symmetry..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_SYMMETRY); } });
        transforms->addAction(tr("Mirror..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { mirror_dialog(*doc, QString()); } });
        transforms->addAction(tr("Circular Pattern..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { pattern_dialog(*doc, QString(), true); } });
        transforms->addAction(tr("Rectangular Pattern..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { pattern_dialog(*doc, QString()); } });
        transforms->addAction(tr("User Pattern..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { user_pattern_dialog(*doc, QString()); } });
        transforms->addAction(tr("Curve Pattern..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { curve_pattern_dialog(*doc, QString()); } });
        transforms->addAction(tr("Affinity..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_AFFINITY); } });
        transforms->addAction(tr("Scaling..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { translate_dialog(*doc, QString(), TRANSFORM_SCALING); } });
        {
            QMenu *boolean = insert_menu_->addMenu(tr("Boo&lean Operations"));
            const auto operation = [this](const QString &op) { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { boolean_dialog(*doc, QString(), op); } };
            boolean->addAction(tr("Add..."), this, [operation] { operation(QStringLiteral("join")); });
            boolean->addAction(tr("Remove..."), this, [operation] { operation(QStringLiteral("cut")); });
            boolean->addAction(tr("Intersect..."), this, [operation] { operation(QStringLiteral("intersect")); });
            grey_all(boolean, {QT_TR_NOOP("Assemble")});
        }
        {
            QMenu *analysis = insert_menu_->addMenu(tr("A&nalysis"));
            analysis->addAction(tr("&Measure"), QKeySequence(Qt::Key_M), this, [this] { open_measure(); });
            analysis->addAction(tr("Measure I&nertia..."), this, [this] { open_inertia_analysis(); });
        }
        insert_menu_->addSeparator();
        // Box is the one entry that runs the whole line already:
        // dialog, kernel, tree, view, Undo. The primitives toolbar of
        // the same command will sit beside the bar later.
        insert_menu_->addAction(tr("B&ox..."), this,
                                [this] { insert_box(); });

        grey_all(tools_menu_, {QT_TR_NOOP("&Parent/Children"), QT_TR_NOOP("Delete &Useless Elements..."),
                               QT_TR_NOOP("Publica&tion...")});
        tools_menu_->addSeparator();
        tools_menu_->addAction(tr("&Options..."), this, [this] { open_options(); });
    } else if (id == QLatin1String("product.assembly")) {
        // The Assembly Design page. P3 and P6 wake these entries; the
        // Product Structure toolbar will repeat Component later.
        insert_menu_->addAction(tr("Insert &Part..."), this, [this] { open_insert(); });
        auto *component_menu = insert_menu_->addMenu(tr("Co&mponent"));
        component_menu->addAction(tr("New Component..."), this, [this] { new_component(); });
        component_menu->addAction(tr("Existing Component..."), this,
                                  [this] { insert_existing_component(); });
        insert_menu_->addSeparator();
        insert_menu_->addAction(toolbar_icon(QStringLiteral("asm_coincidence")), tr("&Coincidence..."), this, [this] { insert_constraint(QStringLiteral("coincidence")); });
        insert_menu_->addAction(toolbar_icon(QStringLiteral("asm_contact")), tr("Co&ntact..."), this, [this] { insert_constraint(QStringLiteral("contact")); });
        insert_menu_->addAction(toolbar_icon(QStringLiteral("asm_offset")), tr("&Offset..."), this, [this] { insert_constraint(QStringLiteral("offset")); });
        insert_menu_->addAction(toolbar_icon(QStringLiteral("asm_angle")), tr("An&gle..."), this, [this] { insert_constraint(QStringLiteral("angle")); });
        insert_menu_->addAction(toolbar_icon(QStringLiteral("asm_fix")), tr("&Ground / Release"), this, [this] { fix_component(); });
        insert_menu_->addAction(toolbar_icon(QStringLiteral("asm_fix_together")), tr("Rigid Grou&p"), this, [this] { fix_together(); });
        grey_all(insert_menu_, {QT_TR_NOOP("&Quick Constraint")});
        insert_menu_->addSeparator();
        grey_all(insert_menu_, {QT_TR_NOOP("&Reuse Pattern..."), QT_TR_NOOP("Fast M&ulti-Instantiation"),
                                QT_TR_NOOP("De&fine Multi-Instantiation"), QT_TR_NOOP("Create Enhanced S&cene...")});
        grey_all(insert_menu_->addMenu(tr("&Annotations")),
                 {QT_TR_NOOP("Weld Feature"), QT_TR_NOOP("Text with Leader"), QT_TR_NOOP("Flag Note with Leader"),
                  QT_TR_NOOP("3D-Annotation-Query Switch On/Switch Off")});
        grey_all(insert_menu_->addMenu(tr("Assemb&ly Features")),
                 {QT_TR_NOOP("Split"), QT_TR_NOOP("Hole"), QT_TR_NOOP("Pocket"), QT_TR_NOOP("Remove"), QT_TR_NOOP("Add")});
        greyed(insert_menu_, tr("&Symmetry"));

        grey_all(tools_menu_, {QT_TR_NOOP("&Product Management..."), QT_TR_NOOP("Publica&tion..."),
                               QT_TR_NOOP("Merge Assembly into a &Part..."), QT_TR_NOOP("Scenes Browser"),
                               QT_TR_NOOP("Applicative Entities &Reordering...")});
        grey_all(tools_menu_->addMenu(tr("Mechanical &Standard Parts")),
                 {QT_TR_NOOP("EN catalogs"), QT_TR_NOOP("ISO catalogs"), QT_TR_NOOP("JIS catalogs"),
                  QT_TR_NOOP("ASME/ANSI metric catalogs"), QT_TR_NOOP("ASME/ANSI inch catalogs")});
        tools_menu_->addSeparator();
        tools_menu_->addAction(tr("&Options..."), this, [this] { open_options(); });

        analyze_menu_->addAction(toolbar_icon(QStringLiteral("asm_clash")), tr("&Interference Check..."), this, [this] { open_clash(); });
        analyze_menu_->addAction(toolbar_icon(QStringLiteral("asm_dof")), tr("Degrees of &freedom..."), this, [this] { open_dof(); });
        grey_all(analyze_menu_, {QT_TR_NOOP("Bill of Mate&rial..."), QT_TR_NOOP("&Update..."), QT_TR_NOOP("&Constraints..."),
                                 QT_TR_NOOP("Depe&ndencies..."),
                                 QT_TR_NOOP("&Mechanical Structure...")});
        analyze_menu_->addSeparator();
        analyze_menu_->addAction(tr("&Measure"), QKeySequence(Qt::Key_M), this, [this] { open_measure(); });
        analyze_menu_->addAction(tr("Measure &Inertia..."), this, [this] { open_inertia_analysis(); });
        analyze_menu_->addSeparator();
        grey_all(analyze_menu_, {QT_TR_NOOP("&Sectioning..."), QT_TR_NOOP("&Distance")});
    }
    if (id == QLatin1String("part.solid")) {
        // Part Design's Analyze menu: the measures (the rest of the classic analyses wait greyed).
        analyze_menu_->addAction(tr("Measure &Item..."), this, [this] { open_measure_between(true); });
        analyze_menu_->addAction(tr("Measure &Between..."), this, [this] { open_measure_between(false); });
        analyze_menu_->addAction(tr("Measure &Inertia..."), this, [this] { open_inertia_analysis(); });
        analyze_menu_->addAction(tr("Check &Geometry..."), this, [this] { if (Doc *doc = active_doc(); doc != nullptr && !doc->document->is_product()) { check_dialog(*doc); } });
        analyze_menu_->addSeparator();
        grey_all(analyze_menu_, {QT_TR_NOOP("&Sectioning..."), QT_TR_NOOP("&Distance"), QT_TR_NOOP("&Draft Analysis..."), QT_TR_NOOP("&Curvature Analysis...")});
    }
    if (id == QLatin1String("part.solid") || id == QLatin1String("product.assembly")) {
        // A drawing of the part or product in focus (also File > New > Drawing).
        if (!insert_menu_->actions().isEmpty()) {
            insert_menu_->addSeparator();
        }
        insert_menu_->addAction(tr("&Drawing"), this, [this] { add_drawing(); });
    }    statusBar()->showMessage(
        QStringLiteral("%1 (%2)").arg(QString::fromLatin1(entry->title), id), 3000);
}

void NgShell::activate_workbench(Doc *doc) {
    // One hook for every window's face: the workbench menu of the
    // registry, the tree's switches, the state of Undo and Redo.
    set_workbench_menu(doc == nullptr ? QString() : doc->document->workbench_id());
    honor_toolbar_choices();
    apply_version_limits();

    const bool open = doc != nullptr;
    specs_action_->setEnabled(open);
    for (QAction *action : tree_expansion_actions_) {
        action->setEnabled(open);
    }
    if (open) {
        specs_action_->blockSignals(true);
        specs_action_->setChecked(doc->tree->isVisible());
        specs_action_->blockSignals(false);
    }

    update_undo_state(doc);
}

void NgShell::update_undo_state(Doc *doc) {
    const bool open = doc != nullptr;
    // The classic Undo names the step it takes back; the kernel's document
    // query knows which steps there are ("Add Box1", "Rename ...").
    undo_action_->setEnabled(false);
    redo_action_->setEnabled(false);
    undo_action_->setText(QCoreApplication::translate("cadcat", "&Undo Select element"));
    redo_action_->setText(QCoreApplication::translate("cadcat", "&Redo"));
    if (open) {
        try {
            const QJsonObject state = QJsonDocument::fromJson(QByteArray::fromStdString(
                doc->document->query(R"({"query":"document"})"))).object();
            const QJsonValue undo = state.value(QStringLiteral("undo"));
            if (!undo.isNull()) {
                undo_action_->setText(QCoreApplication::translate("cadcat", "&Undo %1").arg(undo.toString()));
                undo_action_->setEnabled(true);
            }
            const QJsonValue redo = state.value(QStringLiteral("redo"));
            if (!redo.isNull()) {
                redo_action_->setText(QCoreApplication::translate("cadcat", "&Redo %1").arg(redo.toString()));
                redo_action_->setEnabled(true);
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
    }
}

// The tree's menus are built for a right click; Del builds the same one and takes its Delete (docs: Del deletes what is selected).
void NgShell::exec_tree_menu(QMenu &menu, const QPoint &global_pos) {
    if (delete_by_key_) {
        delete_by_key_ = false;
        for (QAction *action : menu.actions()) {
            if (QString(action->text()).remove(QLatin1Char('&')) == QLatin1String("Delete") && action->isEnabled()) {
                action->trigger();
                break;
            }
        }
        return;
    }
    if (visibility_by_key_) {
        visibility_by_key_ = false;
        const QStringList wanted{tr("Hide/Show"), QCoreApplication::translate("cadcat", "Hide/Show"),
                                 QCoreApplication::translate("cadcat", "Hide"), QCoreApplication::translate("cadcat", "Show")};
        for (QAction *action : menu.actions()) {
            if (wanted.contains(action->text()) && action->isEnabled()) {
                action->trigger();
                break;
            }
        }
        return;
    }
    if (menu_doc_ != nullptr && menu_at_.isValid()) {
        add_appearance_menu(menu, *menu_doc_, menu_at_, menu_from_view_);
    }
    // Folding the tree from the row itself; from the 3D view there is no row to fold.
    if (!menu_from_view_ && menu_doc_ != nullptr && menu_doc_->tree != nullptr && menu_at_.isValid()) {
        NgTreeOverlay *const tree = menu_doc_->tree;
        // The whole selection when the clicked row is one of several selected.
        QModelIndexList rows = tree->selected_indexes();
        const QModelIndex at = menu_at_;
        if (!rows.contains(at)) {
            rows = {at};
        }
        menu.addSeparator();
        if (menu_doc_->tree_model->hasChildren(at)) {
            menu.addAction(QCoreApplication::translate("cadcat", "Collapse Branch"), tree, [tree, rows] { tree->set_branches_open(rows, false); });
            menu.addAction(QCoreApplication::translate("cadcat", "Expand Branch"), tree, [tree, rows] { tree->set_branches_open(rows, true); });
        }
        menu.addAction(QCoreApplication::translate("cadcat", "Collapse All Parts"), tree, [tree] { tree->collapse_all(); });
        menu.addAction(QCoreApplication::translate("cadcat", "Expand Whole Tree"), tree, [tree] { tree->expand_all(); });
    }
    menu.exec(global_pos);
}

// Space with a face, an edge or a vertex picked in the view: the body it lies on (in an assembly the part) is hidden, or shown
// in the hidden space. The click has selected some row of the tree too (a feature, a sub-assembly); that row is not what is meant.
bool NgShell::hide_picked_parts(Doc &doc) {
    const std::vector<NgViewer::PickedName> picks = doc.viewer->picked_names();
    if (picks.empty()) {
        return false;
    }
    const bool visible = doc.swapped;
    QStringList bodies, occurrences;
    const bool assembly = doc.document->is_product();
    QHash<QString, bool> single;   // a top placement that is one part, not a sub-assembly
    if (assembly) {
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"components"})"))).object();
        for (const QJsonValue &value : components.value(QStringLiteral("occurrences")).toArray()) {
            const QJsonObject occurrence = value.toObject();
            single.insert(occurrence.value(QStringLiteral("uid")).toString(), occurrence.value(QStringLiteral("children")).toArray().isEmpty());
        }
        // A sub-assembly read from its own file has no children here: its row's link says what it is.
        const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc.tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc.tree_model->index(r, 0, parent);
                const QString link = index.data(LinkRole).toString();
                if (index.data(KindRole).toString() == QLatin1String("occurrence")
                    && (link.endsWith(QLatin1String(".mlasm"), Qt::CaseInsensitive) || link.endsWith(QLatin1String(".mitproduct"), Qt::CaseInsensitive))) {
                    single.insert(index.data(UidRole).toString(), false);
                }
                walk(index);
            }
        };
        walk(QModelIndex());
    }
    for (const NgViewer::PickedName &pick : picks) {
        const QString top = pick.path.section(QLatin1Char('/'), 0, 0);
        // A part inside a sub-assembly goes alone, by its bodies; a part standing in this assembly by its placement.
        const bool placement = assembly && single.value(top) && !pick.path.contains(QLatin1Char('/'));
        QStringList &list = placement ? occurrences : bodies;
        const QString uid = placement ? top : pick.body;
        if (!uid.isEmpty() && !list.contains(uid)) {
            list << uid;
        }
    }
    if (assembly && visible) {
        const NgAssemblyVisibility state = assembly_visibility(*doc.document);
        bodies.clear();
        occurrences.clear();
        for (const NgViewer::PickedName &pick : picks) {
            if (state.hidden_bodies.contains(pick.body) && !bodies.contains(pick.body)) {
                bodies << pick.body;
            }
            for (const QString &top : state.hidden_tops) {
                if (state.bodies_of_top.value(top).contains(pick.body) && !occurrences.contains(top)) {
                    occurrences << top;
                }
            }
        }
    }
    const auto run = [&doc](const QJsonObject &command) {
        doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
    };
    const auto depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
    };
    try {
        const int before = depth();
        for (const QString &body : bodies) {
            run({{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body}, {QStringLiteral("visible"), visible}});
        }
        for (const QString &occurrence : occurrences) {
            run({{QStringLiteral("cmd"), QStringLiteral("set_occurrence_visible")}, {QStringLiteral("occurrence"), occurrence}, {QStringLiteral("visible"), visible}});
        }
        if (depth() > before + 1) {
            run({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                 {QStringLiteral("label"), visible ? QStringLiteral("Show") : QStringLiteral("Hide")}});
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    doc.viewer->drop_picks();
    refresh_document(doc, false);
    activate_workbench(&doc);
    rebuild_tree(doc);
    // The row of what went is selected, so that the next Space brings it back.
    const QStringList gone = occurrences + bodies;
    std::function<QModelIndex(const QModelIndex &)> find = [&](const QModelIndex &parent) {
        for (int r = 0; r < doc.tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc.tree_model->index(r, 0, parent);
            const QString kind = index.data(KindRole).toString();
            if ((kind == QLatin1String("occurrence") || kind == QLatin1String("body") || kind == QLatin1String("part_body"))
                && gone.contains(index.data(UidRole).toString())) {
                return index;
            }
            if (assembly && kind == QLatin1String("component") && index.data(ComponentRole).toString().isEmpty()
                && !index.data(LinkRole).toString().isEmpty() && !index.data(LinkRole).toString().endsWith(QLatin1String(".mlasm"), Qt::CaseInsensitive)) {
                const QStringList its = bodies_of_file(*doc.document, QFileInfo(index.data(LinkRole).toString()).absoluteFilePath());
                if (!its.isEmpty() && std::any_of(bodies.begin(), bodies.end(), [&its](const QString &b) { return its.contains(b); })) {
                    return index;
                }
            }
            if (const QModelIndex deeper = find(index); deeper.isValid()) {
                return deeper;
            }
        }
        return QModelIndex();
    };
    if (const QModelIndex row = find(QModelIndex()); row.isValid()) {
        doc.tree->select_row(row);
    }
    return true;
}

// Space: what the row's own Hide/Show does; with no row selected, what is picked in the view.
void NgShell::hide_show_pressed() {
    if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
        drawing->content->hide_selected();
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->tree == nullptr || doc->viewer == nullptr) {
        return;
    }
    if (doc->sketcher != nullptr && doc->sketcher->active()) {
        return;
    }
    if (hide_picked_parts(*doc)) {
        return;
    }
    const QModelIndex row = doc->tree->selected_indexes().value(0);
    if (!row.isValid()) {
        if (doc->swapped) {
            show_selected(*doc);
        } else {
            hide_selected(*doc);
        }
        return;
    }
    if (row.data(KindRole).toString() == QLatin1String("constraints_folder")) {
        toggle_constraints(*doc, {});
        return;
    }
    if (row.data(KindRole).toString() == QLatin1String("constraint")) {
        const QString id = row.data(SketchItemRole).toString();
        const QStringList chosen = chosen_constraints(*doc);
        toggle_constraints(*doc, chosen.contains(id) ? chosen : QStringList{id});
        return;
    }
    if (set_assembly_rows_visible(*doc, row, row.data(NgTreeOverlay::DimRole).toBool())) {
        return;
    }
    static const QStringList kinds{QStringLiteral("feature"), QStringLiteral("body"), QStringLiteral("part_body"),
                                   QStringLiteral("geoset"), QStringLiteral("occurrence"), QStringLiteral("component")};
    if (!kinds.contains(row.data(KindRole).toString())) {
        return;   // the other rows have no Hide/Show, and some of their menus open at once
    }
    visibility_by_key_ = true;
    on_tree_menu(*doc, row, QCursor::pos());
    visibility_by_key_ = false;
}

// Del: in a sketch the picked elements, otherwise the selected row of the tree.
void NgShell::delete_pressed() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    if (doc->sketcher != nullptr && doc->sketcher->active()) {
        doc->sketcher->delete_selection();   // a picked element, or a picked constraint (that frees what it held)
        return;
    }
    if (doc->tree == nullptr) {
        return;
    }
    if (const QStringList constraints = chosen_constraints(*doc); !constraints.isEmpty()) {
        delete_constraints(*doc, constraints);
        return;
    }
    if (doc->document->is_product()) {
        // Components chosen in the tree, else those the picks in the view lie on.
        const QStringList top = doc->document->top_occurrences();
        QStringList chosen;
        for (const QModelIndex &row : doc->tree->selected_indexes()) {
            const QString uid = row.data(UidRole).toString();
            if (row.data(KindRole).toString() == QLatin1String("occurrence") && top.contains(uid) && !chosen.contains(uid)) {
                chosen << uid;
            }
        }
        if (chosen.isEmpty()) {
            for (const NgViewer::PickedName &pick : doc->viewer->picked_names()) {
                const QString uid = pick.path.section(QLatin1Char('/'), 0, 0);
                if (top.contains(uid) && !chosen.contains(uid)) {
                    chosen << uid;
                }
            }
        }
        if (!chosen.isEmpty()) {
            delete_components(*doc, chosen);
            return;
        }
    }
    const QModelIndex row = doc->tree->selected_indexes().value(0);
    if (!row.isValid()) {
        return;
    }
    delete_by_key_ = true;
    on_tree_menu(*doc, row, QCursor::pos());
    delete_by_key_ = false;
}

// "Do not cut in sections": a screw or a shaft stays whole in the section views of the drawings. It is for the part the
// right click means: the one whose face is picked in the view, else the body or the part of the row.
void NgShell::add_uncut_entry(QMenu &menu, Doc &doc, const QModelIndex &at) {
    const QString kind = at.data(KindRole).toString();
    const QString uid = at.data(UidRole).toString();
    const bool assembly = doc.document->is_product();
    // The part's material, from the part itself or a body of it: chosen in the mass properties, the one place for it.
    if (!assembly && (kind == QLatin1String("root") || kind == QLatin1String("body") || kind == QLatin1String("part_body"))) {
        menu.addSeparator();
        menu.addAction(QCoreApplication::translate("cadcat", "Material..."), this, [this] { open_inertia_analysis(); });
    }
    QStringList bodies;
    QSet<QString> uncut;
    try {
        const NgAssemblyVisibility state = assembly ? assembly_visibility(*doc.document) : NgAssemblyVisibility();
        const auto add = [&bodies](const QStringList &more) {
            for (const QString &body : more) {
                if (!body.isEmpty() && !bodies.contains(body)) {
                    bodies << body;
                }
            }
        };
        for (const NgViewer::PickedName &pick : doc.viewer->picked_names()) {
            add({pick.body});
        }
        if (bodies.isEmpty()) {
            const QString link = at.data(LinkRole).toString();
            const bool file = !link.isEmpty() && !link.endsWith(QLatin1String(".mlasm"), Qt::CaseInsensitive)
                              && !link.endsWith(QLatin1String(".mitproduct"), Qt::CaseInsensitive);
            if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && !doc.empty_bodies.contains(uid)) {
                add({uid});
            } else if (assembly && file && kind == QLatin1String("occurrence")) {
                add(state.bodies_of_top.value(uid));
            } else if (assembly && file && kind == QLatin1String("component")) {
                add(bodies_of_file(*doc.document, QFileInfo(link).absoluteFilePath()));
            }
        }
        if (bodies.isEmpty()) {
            return;
        }
        const QJsonDocument rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})")));
        QSet<QString> known;
        for (const QJsonValue &row : (rows.isArray() ? rows.array() : rows.object().value(QStringLiteral("bodies")).toArray())) {
            const QString body = row.toObject().value(QStringLiteral("uid")).toString();
            known.insert(body);
            if (row.toObject().value(QStringLiteral("uncut")).toBool()) {
                uncut.insert(body);
            }
        }
        bodies.erase(std::remove_if(bodies.begin(), bodies.end(), [&known](const QString &body) { return !known.contains(body); }), bodies.end());
    } catch (const KernelError &) {
        return;
    }
    if (bodies.isEmpty()) {
        return;
    }
    const bool on = std::all_of(bodies.begin(), bodies.end(), [&uncut](const QString &body) { return uncut.contains(body); });
    menu.addSeparator();
    QAction *action = menu.addAction(QCoreApplication::translate("cadcat", "Do not cut in sections"), this, [this, &doc, bodies, on] {
        const auto run = [&doc](const QJsonObject &command) {
            doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        };
        const auto depth = [&doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
        };
        try {
            const int before = depth();
            for (const QString &body : bodies) {
                run({{QStringLiteral("cmd"), QStringLiteral("set_body_uncut")}, {QStringLiteral("uid"), body}, {QStringLiteral("uncut"), !on}});
            }
            if (depth() > before + 1) {
                run({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                     {QStringLiteral("label"), on ? QStringLiteral("Section") : QStringLiteral("Do not section")}});
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        hint_->setText(on ? QCoreApplication::translate("cadcat", "Section views cut the part again")
                          : QCoreApplication::translate("cadcat", "Section views draw the part whole"));
    });
    action->setCheckable(true);
    action->setChecked(on);
}

void NgShell::on_tree_menu(Doc &doc, const QModelIndex &at, const QPoint &global_pos) {
    // The classic right-click: the element's type says which of the
    // workbench's commands it offers. Hide and Isolate wait for the
    // display commands of P2; the rest runs on the kernel now. The
    // layer has already selected the row before asking for the menu.
    if (!at.isValid()) {
        return;
    }
    QStandardItem *item = doc.tree_model->itemFromIndex(at);
    if (item == nullptr) {
        return;
    }
    const QScopedValueRollback<Doc *> menu_doc(menu_doc_, &doc);
    const QScopedValueRollback<QPersistentModelIndex> menu_at(menu_at_, QPersistentModelIndex(at));

    const QString kind = item->data(KindRole).toString();
    const QString uid = item->data(UidRole).toString();
    const bool suppressed = item->data(SuppressedRole).toBool();

    if (kind == QLatin1String("analysis")) {
        analysis_menu(doc, uid, global_pos);
        return;
    }
    if (kind == QLatin1String("analysis_folder")) {
        return;
    }
    if (kind == QLatin1String("drawing")) {
        QMenu menu(this);
        menu.addAction(tr("Open"), this, [this, &doc, uid] { open_drawing(doc, uid); });
        menu.addAction(tr("Delete"), this, [this, &doc, uid] {
            if (QMessageBox::question(this, QCoreApplication::translate("cadcat", "Delete Drawing"), QCoreApplication::translate("cadcat", "Delete this drawing with all its sheets?")) != QMessageBox::Yes) {
                return;
            }
            try {
                doc.document->command(QJsonDocument(QJsonObject{{"cmd", "delete_drawing"}, {"drawing", uid}}).toJson(QJsonDocument::Compact).toStdString());
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
                return;
            }
            close_drawings_of(&doc);
            rebuild_tree(doc);
        });
        menu.exec(global_pos);
        return;
    }
    if (kind == QLatin1String("measure") || kind == QLatin1String("measure_folder")) {
        // The kept measures (docs/MERENI.md): hide and show, update, details, delete.
        QMenu menu(this);
        const auto record_at = [&doc](const QString &id) {
            for (int i = 0; i < doc.measures.size(); ++i) {
                if (doc.measures.at(i).toObject().value(QStringLiteral("id")).toString() == id) {
                    return i;
                }
            }
            return -1;
        };
        const auto changed = [this, &doc] {
            save_part_state(doc);
            rebuild_tree(doc);
            refresh_measure_marks(doc);
        };
        if (kind == QLatin1String("measure_folder")) {
            menu.addAction(tr("Show All"), [&doc, changed] {
                for (int i = 0; i < doc.measures.size(); ++i) {
                    QJsonObject record = doc.measures.at(i).toObject();
                    record.insert(QStringLiteral("visible"), true);
                    doc.measures[i] = record;
                }
                changed();
            });
            menu.addAction(tr("Hide All"), [&doc, changed] {
                for (int i = 0; i < doc.measures.size(); ++i) {
                    QJsonObject record = doc.measures.at(i).toObject();
                    record.insert(QStringLiteral("visible"), false);
                    doc.measures[i] = record;
                }
                changed();
            });
            exec_tree_menu(menu, global_pos);
            return;
        }
        const int at_index = record_at(uid);
        if (at_index < 0) {
            return;
        }
        const bool shown = doc.measures.at(at_index).toObject().value(QStringLiteral("visible")).toBool(true);
        menu.addAction(shown ? QCoreApplication::translate("cadcat", "Hide") : QCoreApplication::translate("cadcat", "Show"), [this, &doc, at, at_index, shown, changed] {
            if (set_selection_visible(doc, at, !shown)) {
                return;
            }
            QJsonObject record = doc.measures.at(at_index).toObject();
            record.insert(QStringLiteral("visible"), !shown);
            doc.measures[at_index] = record;
            changed();
        });
        menu.addAction(tr("Show details..."), [this, &doc, at_index] {
            QStringList lines;
            for (const QJsonValue &line : doc.measures.at(at_index).toObject().value(QStringLiteral("lines")).toArray()) {
                lines << line.toString();
            }
            QMessageBox::information(this, doc.measures.at(at_index).toObject().value(QStringLiteral("label")).toString(), lines.join(QLatin1Char('\n')));
        });
        const QJsonObject record = doc.measures.at(at_index).toObject();
        QAction *update = menu.addAction(tr("Update"), [this, &doc, uid] { update_measure(doc, uid); });
        update->setEnabled(record.value(QStringLiteral("type")).toString() == QLatin1String("between")
                           && record.value(QStringLiteral("a")).toObject().value(QStringLiteral("assoc")).toBool()
                           && record.value(QStringLiteral("b")).toObject().value(QStringLiteral("assoc")).toBool());
        menu.addSeparator();
        menu.addAction(tr("Delete"), [&doc, at_index, changed] {
            doc.measures.removeAt(at_index);
            changed();
        });
        exec_tree_menu(menu, global_pos);
        return;
    }

    if (kind == QLatin1String("constraints_folder")) {
        QMenu menu(this);
        menu.addAction(QCoreApplication::translate("cadcat", "Hide/Show"), QKeySequence(Qt::Key_Space), this, [this, &doc] { toggle_constraints(doc, {}); });
        exec_tree_menu(menu, global_pos);
        return;
    }
    if (kind == QLatin1String("constraint")) {
        // The classic right-click on a constraint: what is held against what, the elements lit, and delete.
        const QString id = item->data(SketchItemRole).toString();
        const int slash = id.indexOf(QLatin1Char('/'));
        const QString set = slash > 0 ? id.left(slash) : uid;
        const int number = slash > 0 ? id.mid(slash + 1).toInt() : 1;
        QMenu menu(this);
        // Several rows chosen: the menu is about all of them.
        if (const QStringList chosen = chosen_constraints(doc); chosen.size() > 1 && chosen.contains(id)) {
            menu.addAction(QCoreApplication::translate("cadcat", "Hide/Show"), QKeySequence(Qt::Key_Space), this, [this, &doc, chosen] { toggle_constraints(doc, chosen); });
            menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, [this, &doc, chosen] { delete_constraints(doc, chosen); });
            exec_tree_menu(menu, global_pos);
            return;
        }
        if (id.startsWith(QLatin1String("rigid:"))) {
            // A Rigid Group row: deleting it lets the components move apart again.
            menu.addAction(tr("Delete"), [this, &doc, uid] {
                try {
                    doc.document->command(command_json(kernel_command(QStringLiteral("delete_feature"), {{QStringLiteral("uid"), uid}})).toStdString());
                    doc.viewer->drop_picks();
                    refresh_document(doc, false);
                    rebuild_tree(doc);
                    keep_session(doc);
                    update_titles();
                } catch (const KernelError &error) {
                    report_error(QString::fromStdString(error.what()));
                }
            });
        } else if (id.startsWith(QLatin1String("ground:"))) {
            // A Fix row: the component held in place; deleting the row frees it.
            const QString occurrence = id.mid(7);
            menu.addAction(QCoreApplication::translate("cadcat", "Hide/Show"), QKeySequence(Qt::Key_Space), this, [this, &doc, id] { toggle_constraints(doc, {id}); });
            menu.addAction(tr("Show Elements"), [this, &doc, occurrence] { light_fixed(doc, occurrence); });
            menu.addSeparator();
            menu.addAction(tr("Delete"), [this, &doc, occurrence] {
                try {
                    doc.document->command(command_json(kernel_command(QStringLiteral("ground_occurrence"),
                                                                       {{QStringLiteral("occurrence"), occurrence}, {QStringLiteral("grounded"), false}})).toStdString());
                    doc.viewer->drop_picks();
                    doc.constraint_lit = false;
                    refresh_document(doc, false);
                    activate_workbench(&doc);
                } catch (const KernelError &error) {
                    report_error(QString::fromStdString(error.what()));
                }
            });
            exec_tree_menu(menu, global_pos);
            return;
        }
        menu.addAction(tr("Definition..."), [this, &doc, set, number, label = item->text()] { edit_constraint(doc, set, number, label); });
        // The classic Define In Work Object: the next command is made below this constraint (what comes after it waits, rolled back, until the work
        // object is the last one again).
        menu.addAction(tr("Define In Work Object"), [this, &doc, set] {
            try {
                const QJsonArray features = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                                .object().value(QStringLiteral("features")).toArray();
                for (int i = 0; i < features.size(); ++i) {
                    if (features.at(i).toObject().value(QStringLiteral("uid")).toString() == set) {
                        doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), i + 1}}).toJson(QJsonDocument::Compact).toStdString());
                    }
                }
                refresh_document(doc, false);
                activate_workbench(&doc);
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
        });
        menu.addAction(QCoreApplication::translate("cadcat", "Hide/Show"), QKeySequence(Qt::Key_Space), this, [this, &doc, id] { toggle_constraints(doc, {id}); });
        menu.addAction(tr("Show Elements"), [this, &doc, set, number] { light_constraint(doc, set, number); });
        menu.addSeparator();
        menu.addAction(tr("Delete"), [this, &doc, set] {
            try {
                doc.document->command(command_json(kernel_command(QStringLiteral("delete_feature"), {{QStringLiteral("uid"), set}})).toStdString());
                doc.viewer->drop_picks();
                doc.constraint_lit = false;
                refresh_document(doc, false);
                activate_workbench(&doc);
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
        });
        exec_tree_menu(menu, global_pos);
        return;
    }

    // The command runs and the window reads itself back.
    const auto run = [this, &doc](const QJsonObject &command) {
        try {
            doc.document->command(command_json(command).toStdString());
            refresh_document(doc, false);
            activate_workbench(&doc);   // the Undo label names the new step
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
    };
    const auto rename = [this, item, &run](const QString &command_name) {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, QCoreApplication::translate("cadcat", "Rename"), QCoreApplication::translate("cadcat", "New name:"),
            QLineEdit::Normal, item->text(), &ok);
        if (ok && !name.isEmpty()) {
            run(kernel_command(command_name,
                               {{QStringLiteral("uid"), item->data(UidRole).toString()},
                                {QStringLiteral("name"), name}}));
        }
    };

    QMenu menu(this);
    // What the kernel says about a timeline row (its type, whether a sketch or plane is visible).
    const auto timeline_row = [&doc](const QString &row_uid, int *position) {
        QJsonObject found;
        try {
            const QJsonObject answer =
                QJsonDocument::fromJson(doc.document->query(R"({"query":"timeline"})").c_str()).object();
            int index = 0;
            for (const QJsonValue &value : answer.value(QStringLiteral("features")).toArray()) {
                ++index;
                if (value.toObject().value(QStringLiteral("uid")).toString() == row_uid) {
                    found = value.toObject();
                    if (position != nullptr) {
                        *position = index;
                    }
                    break;
                }
            }
        } catch (const KernelError &) {
        }
        return found;
    };
    if (doc.context != nullptr && !doc.document->is_product() && uid.isEmpty()
        && kind != QLatin1String("root") && kind != QLatin1String("occurrence") && kind != QLatin1String("component")
        && kind != QLatin1String("datum") && kind != QLatin1String("geoset")) {
        // A row inside another part of the assembly (its bodies, its features): it is read, not edited here. What can be done
        // with it is to copy the part it belongs to, which then lies where the assembly has it.
        QStandardItem *owner = item->parent();
        while (owner != nullptr && owner->data(KindRole).toString() != QLatin1String("occurrence")
               && owner->data(KindRole).toString() != QLatin1String("component")) {
            owner = owner->parent();
        }
        QString owner_link = owner != nullptr ? owner->data(LinkRole).toString() : QString();
        for (int row = 0; owner != nullptr && owner_link.isEmpty() && row < owner->rowCount(); ++row) {
            owner_link = owner->child(row)->data(LinkRole).toString();
        }
        if (owner != nullptr && !owner_link.isEmpty()) {
            const QString component = owner->data(ComponentRole).toString();
            const QString name = owner->data(ComponentNameRole).toString();
            const bool own_part = link_file(*doc.context, owner_link) == QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath();
            menu.addAction(tr("Copy"), QKeySequence::Copy, this,
                           [this, &doc, component, name, owner_link] { copy_component(*doc.context, component, name, owner_link); })
                ->setEnabled(!own_part);
            menu.addAction(tr("Edit in Context"), this,
                           [this, &doc, component, name, owner_link, occurrence = owner->data(UidRole).toString()] {
                               enter_part(doc, component, name, owner_link, occurrence);
                           })->setEnabled(!own_part);
            exec_tree_menu(menu, global_pos);
            return;
        }
    }
    if (doc.context != nullptr && !doc.document->is_product()
        && (kind == QLatin1String("root") || kind == QLatin1String("occurrence") || kind == QLatin1String("component"))) {
        // The rows of the product above the part being edited in context: they belong to the assembly, not to this part's
        // kernel document, so the only commands here are the ones that move between the two.
        const QString other = item->data(ComponentRole).toString();
        if (kind == QLatin1String("root")) {
            menu.addAction(tr("Assembly Design"), this, [this, &doc] { leave_part(doc); });
        } else {
            menu.addAction(tr("Edit in Context"), this,
                           [this, &doc, other, name = item->data(ComponentNameRole).toString(), link = item->data(LinkRole).toString(),
                            occurrence = item->data(UidRole).toString()] {
                               enter_part(doc, other, name, link, occurrence);
                           })->setEnabled(!item->data(LinkRole).toString().isEmpty() && (other.isEmpty() || other != doc.context_component));
            menu.addAction(tr("Copy"), QKeySequence::Copy, this,
                           [this, &doc, other, name = item->data(ComponentNameRole).toString(), link = item->data(LinkRole).toString()] {
                               copy_component(*doc.context, other, name, link);   // placed by the assembly when it is pasted here
                           })->setEnabled(!item->data(LinkRole).toString().isEmpty() && (other.isEmpty() || other != doc.context_component));
            menu.addAction(tr("Paste"), QKeySequence::Paste, this,
                           [this, &doc] { paste_body(doc, QStringLiteral("body"), QString(), false); })->setEnabled(!body_clip_.empty());
            menu.addAction(tr("Paste Special..."), this,
                           [this, &doc] { paste_body(doc, QStringLiteral("body"), QString(), true); })->setEnabled(!body_clip_.empty());
        }
        exec_tree_menu(menu, global_pos);
        return;
    }
    // A lean menu (docs/strom/KONTEXTOVA-MENU.md): what the kernel can do now, no classic CAD leftovers.
    const bool is_body = kind == QLatin1String("body") || kind == QLatin1String("part_body");
    if (is_body && uid.isEmpty() && doc.document->is_product() && !item->data(AssemblyTopRole).toString().isEmpty()) {
        // A body of a part, in the assembly's tree.
        const bool hidden = item->data(NgTreeOverlay::DimRole).toBool();
        menu.addAction(hidden ? QCoreApplication::translate("cadcat", "Show") : QCoreApplication::translate("cadcat", "Hide"), this,
                       [this, &doc, at, hidden] { set_assembly_rows_visible(doc, at, hidden); });
        add_uncut_entry(menu, doc, at);
        exec_tree_menu(menu, global_pos);
        return;
    }
    if (kind == QLatin1String("geoset")) {
        const QString set_id = uid.mid(QStringLiteral("geoset:").size());
        const auto change = [this, &doc, set_id](const std::function<void(QJsonObject &, QJsonArray &, int)> &edit) {
            QJsonObject sets = geo_sets(doc);
            QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
            for (int i = 0; i < list.size(); ++i) {
                if (list.at(i).toObject().value(QStringLiteral("id")).toString() == set_id) {
                    edit(sets, list, i);
                }
            }
            sets.insert(QStringLiteral("sets"), list);
            try {
                write_geo_sets(doc, sets);
                refresh_document(doc, false);
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
        };
        menu.addAction(tr("Define In Work Object"), [change, set_id] {
            change([set_id](QJsonObject &sets, QJsonArray &, int) { sets.insert(QStringLiteral("active"), set_id); });
        });
        menu.addAction(tr("Rename..."), [this, change, item] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, QCoreApplication::translate("cadcat", "Rename"), QCoreApplication::translate("cadcat", "New name:"),
                                                       QLineEdit::Normal, item->text(), &ok);
            if (ok && !name.isEmpty()) {
                change([name](QJsonObject &, QJsonArray &list, int i) {
                    QJsonObject set = list.at(i).toObject();
                    set.insert(QStringLiteral("name"), name);
                    list[i] = set;
                });
            }
        });
        // Hide or show every element of the set at once.
        const QJsonObject mine = [&] {
            const QJsonArray all = geo_sets(doc).value(QStringLiteral("sets")).toArray();
            for (const QJsonValue &value : all) {
                if (value.toObject().value(QStringLiteral("id")).toString() == set_id) {
                    return value.toObject();
                }
            }
            return QJsonObject();
        }();
        QStringList members;
        for (const QJsonValue &member : mine.value(QStringLiteral("members")).toArray()) {
            members << member.toString();
        }
        const bool any_visible = any_element_shown(doc, members);
        menu.addAction(any_visible ? QCoreApplication::translate("cadcat", "Hide") : QCoreApplication::translate("cadcat", "Show"), this,
                       [this, &doc, at, members, any_visible] {
                           if (!set_selection_visible(doc, at, !any_visible)) {
                               set_elements_visible(doc, members, !any_visible);
                           }
                       })->setEnabled(!members.isEmpty() || doc.tree->selected_indexes().size() > 1);
        menu.addSeparator();
        // The whole set is copied with Copy; what was copied (an element, a set, a body) goes in with Paste or Paste Special.
        menu.addAction(tr("Copy"), QKeySequence::Copy, this, [this, &doc, at, set_id] {
            if (!copy_selection(doc, at)) {
                copy_set(doc, set_id);
            }
        });
        menu.addAction(tr("Paste"), QKeySequence::Paste, this,
                       [this, &doc, uid] { paste_body(doc, QStringLiteral("geoset"), uid, false); })->setEnabled(!body_clip_.empty());
        menu.addAction(tr("Paste Special..."), this,
                       [this, &doc, uid] { paste_body(doc, QStringLiteral("geoset"), uid, true); })->setEnabled(!body_clip_.empty());
        menu.addSeparator();
        menu.addAction(tr("Delete (the elements stay)"), [change, set_id] {
            change([set_id](QJsonObject &sets, QJsonArray &list, int i) {
                list.removeAt(i);
                if (sets.value(QStringLiteral("active")).toString() == set_id) {
                    sets.insert(QStringLiteral("active"), QString());
                }
            });
        });
        add_uncut_entry(menu, doc, at);
        exec_tree_menu(menu, global_pos);
        return;
    }
    if (kind == QLatin1String("feature")) {
        // The classic menu of a row of the specification tree, in its order; what the user does not use is left out (Open Sub-Tree, Cut,
        // Parents/Children, Replace, Definition, Edit Parameters, Reset Properties, Upgrade) and the items of its "<name> object" submenu that
        // are used (Reorder, Deactivate) stand in the main menu.
        int position = 0;
        const QJsonObject row = timeline_row(uid, &position);
        const QString feature_type = row.value(QStringLiteral("type")).toString();
        const QStringList feature_bodies = bodies_of_feature(*doc.document, uid);
        QAction *center = menu.addAction(tr("Center graph"));
        center->setEnabled(false);   // the tree card has no scrolling to centre
        menu.addAction(tr("Reframe On"), [&doc, feature_bodies] {
            if (!feature_bodies.isEmpty()) {
                doc.viewer->reframe_on(feature_bodies.first());
            }
        })->setEnabled(!feature_bodies.isEmpty());
        if (row.contains(QStringLiteral("visible"))) {
            const bool visible = row.value(QStringLiteral("visible")).toBool(true);
            menu.addAction(tr("Hide/Show"), QKeySequence(Qt::Key_Space), this,
                           [this, &doc, at, run, uid, visible] {
                               if (set_selection_visible(doc, at, !visible)) {
                                   return;
                               }
                               run(kernel_command(QStringLiteral("set_feature_visible"),
                                                  {{QStringLiteral("uid"), uid},
                                                   {QStringLiteral("visible"), !visible}}));
                           });
        } else if (!feature_bodies.isEmpty() && item->parent() != nullptr && item->parent()->data(KindRole).toString() == QLatin1String("geoset")) {
            // A surface of a set: it is hidden with its bodies.
            const bool visible = any_element_shown(doc, QStringList{uid});
            menu.addAction(tr("Hide/Show"), QKeySequence(Qt::Key_Space), this,
                           [this, &doc, at, uid, visible] {
                               if (!set_selection_visible(doc, at, !visible)) {
                                   set_elements_visible(doc, QStringList{uid}, !visible);
                               }
                           });
        } else {
            // A row with no light bulb of its own (a Pad) still hides the whole selection it belongs to.
            menu.addAction(tr("Hide/Show"), QKeySequence(Qt::Key_Space), this, [this, &doc, at] { set_selection_visible(doc, at, false); })
                ->setEnabled(doc.tree->selected_indexes().size() > 1);
        }
        menu.addAction(tr("Properties"), QKeySequence(Qt::ALT | Qt::Key_Return), this,
                       [this, &doc, uid, label = item->text()] { show_properties(doc, QStringLiteral("feature"), uid, label); });
        menu.addSeparator();
        menu.addAction(tr("Define In Work Object"), [run, position] {
            run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), position}});   // a number: kernel_command would write it as text
        });
        menu.addSeparator();
        if (is_wire_element(feature_type) || selected_elements(doc, at, false, nullptr).contains(uid)) {
            // A point, a line or a plane can be moved into a Geometrical Set (or out of the sets).
            QMenu *into = menu.addMenu(tr("Move to Geometry Folder"));
            const QJsonObject all = geo_sets(doc);
            const QJsonArray list = all.value(QStringLiteral("sets")).toArray();
            const QStringList several = selected_elements(doc, at, false, nullptr);   // the whole selection moves with its row
            const auto move = [this, &doc, uid, several](const QString &target) {
                move_to_set(doc, several.isEmpty() ? QStringList{uid} : several, target);
            };
            for (const QJsonValue &value : list) {
                const QJsonObject set = value.toObject();
                const QString target = set.value(QStringLiteral("id")).toString();
                into->addAction(set.value(QStringLiteral("name")).toString(), [move, target] { move(target); });
            }
            into->addSeparator();
            into->addAction(tr("Out of the sets"), [move] { move(QString()); });
            into->setEnabled(!list.isEmpty());
            menu.addSeparator();
        }
        {
            // Elements (planes, axes, points ... in or out of a Geometrical Set) copy the way a body does: Paste brings the
            // parameters, Paste Special the result. The features of a body (a sketch, a Pad) go with their body.
            const bool element = is_wire_element(feature_type)
                                 || feature_type == QLatin1String("sketch")
                                 || feature_type == QLatin1String("curve_sweep")
                                 || feature_type == QLatin1String("curve_extrude")
                                 || feature_type == QLatin1String("curve_revolve")
                                 || feature_type == QLatin1String("extract")
                                 || feature_type == QLatin1String("offset_surface")
                                 || feature_type == QLatin1String("multi_loft")
                                 || feature_type == QLatin1String("ruled_surface")
                                 || feature_type == QLatin1String("split")
                                 || feature_type == QLatin1String("join")
                                 || feature_type == QLatin1String("trim")
                                 || feature_type == QLatin1String("fill")
                                 || feature_type == QLatin1String("blend")
                                 || feature_type == QLatin1String("heal")
                                 || feature_type == QLatin1String("extrapolate")
                                 || (item->parent() != nullptr && item->parent()->data(KindRole).toString() == QLatin1String("geoset"));
            QAction *copy = menu.addAction(tr("Copy"), QKeySequence::Copy, this, [this, &doc, at, uid] {
                if (!copy_selection(doc, at)) {
                    copy_element(doc, uid);
                }
            });
            copy->setEnabled(element);
            menu.addAction(tr("Paste"), QKeySequence::Paste, this,
                           [this, &doc, uid] { paste_body(doc, QStringLiteral("feature"), uid, false); })->setEnabled(element && !body_clip_.empty());
            menu.addAction(tr("Paste Special..."), this,
                           [this, &doc, uid] { paste_body(doc, QStringLiteral("feature"), uid, true); })->setEnabled(element && !body_clip_.empty());
            menu.addSeparator();
        }
        for (int at = 0; at < doc.ext_links.size(); ++at) {
            if (doc.ext_links.at(at).uid != uid) {
                continue;
            }
            // The classic commands of an external reference: Synchronize, Open Pointed Document, and the link let go.
            menu.addAction(tr("Synchronize"), this, [this, &doc, uid] {
                for (int i = 0; i < doc.ext_links.size(); ++i) {
                    if (doc.ext_links.at(i).uid == uid && synchronize_link(doc, i)) {
                        refresh_document(doc, false);
                        activate_workbench(&doc);
                        hint_->setText(QCoreApplication::translate("cadcat", "Synchronized with %1").arg(QFileInfo(doc.ext_links.at(i).path).fileName()));
                        break;
                    }
                }
            });
            menu.addAction(tr("Open Pointed Document"), this, [this, path = doc.ext_links.at(at).path] { openPath(path); });
            menu.addAction(tr("Break Link"), this, [this, &doc, uid] {
                for (int i = 0; i < doc.ext_links.size(); ++i) {
                    if (doc.ext_links.at(i).uid == uid) {
                        doc.ext_links.removeAt(i);   // the copy stays as a dead solid or element
                        break;
                    }
                }
                refresh_document(doc, false);
            });
            menu.addSeparator();
            break;
        }
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, [this, &doc, at, run, uid] {
            if (const QStringList several = selected_features(doc, at); !several.isEmpty()) {
                if (!NgPartSettings::load().confirm_delete
                    || QMessageBox::question(this, QCoreApplication::translate("cadcat", "Delete"), QCoreApplication::translate("cadcat", "Delete the %1 selected elements?").arg(several.size())) == QMessageBox::Yes) {
                    change_features(doc, several, QStringLiteral("delete_feature"), QJsonObject(), QStringLiteral("Delete"));
                }
                return;
            }
            run(kernel_command(QStringLiteral("delete_feature"),
                               {{QStringLiteral("uid"), uid}}));
        });
        menu.addSeparator();
        // The features are recomputed from where they were last up to date (the kernel keeps what is cached); a feature that fails says why.
        menu.addAction(tr("Local Update"), [run] { run(kernel_command(QStringLiteral("recompute"), {})); });
        menu.addSeparator();
        menu.addAction(tr("Reorder..."), [this, &doc, uid] { reorder_dialog(doc, uid); });
        menu.addAction(suppressed ? QCoreApplication::translate("cadcat", "Activate") : QCoreApplication::translate("cadcat", "Deactivate"),
                       [this, &doc, at, run, uid, suppressed] {
                           if (const QStringList several = selected_features(doc, at); !several.isEmpty()) {
                               change_features(doc, several, QStringLiteral("suppress_feature"), QJsonObject{{QStringLiteral("suppressed"), !suppressed}},
                                               suppressed ? QStringLiteral("Activate") : QStringLiteral("Deactivate"));
                               return;
                           }
                           run(kernel_command(
                               QStringLiteral("suppress_feature"),
                               {{QStringLiteral("uid"), uid},
                                {QStringLiteral("suppressed"), !suppressed}}));
                       });
        menu.addAction(tr("Rename..."), QKeySequence(Qt::Key_F2), this,
                       [rename] { rename(QStringLiteral("rename_feature")); });
    } else if (is_body && !doc.document->is_product()) {
        // The body of a part: the classic whole menu, in its order. What this program cannot do yet stands greyed.
        const bool empty_body = doc.empty_bodies.contains(uid);
        const bool real = !uid.isEmpty() && !empty_body && uid != kEmptyPartBody;
        const auto entry = [&menu](const QString &text, bool enabled, const QKeySequence &keys = QKeySequence()) {
            QAction *action = menu.addAction(text);
            action->setEnabled(enabled);
            if (!keys.isEmpty()) {
                action->setShortcut(keys);
            }
            return action;
        };
        const QString body_label = item->text();

        entry(QCoreApplication::translate("cadcat", "Center graph"), false);   // the tree card has no scrolling to centre
        connect(entry(QCoreApplication::translate("cadcat", "Reframe On"), real), &QAction::triggered, this,
                [&doc, uid] { doc.viewer->reframe_on(uid); });
        connect(entry(QCoreApplication::translate("cadcat", "Hide/Show"), real, QKeySequence(Qt::Key_Space)), &QAction::triggered, this,
                [this, &doc, at, run, uid, hidden = item->data(NgTreeOverlay::DimRole).toBool()] {
                    if (set_selection_visible(doc, at, hidden)) {
                        return;
                    }
                    run(kernel_command(QStringLiteral("set_body_visible"),
                                       {{QStringLiteral("uid"), uid}, {QStringLiteral("visible"), hidden}}));
                });
        add_move_entry(menu, doc, kind, uid);
        connect(entry(QCoreApplication::translate("cadcat", "Properties"), true, QKeySequence(Qt::ALT | Qt::Key_Return)), &QAction::triggered, this,
                [this, &doc, uid, body_label] { show_properties(doc, QStringLiteral("body"), uid, body_label); });
        entry(QCoreApplication::translate("cadcat", "Open Sub-Tree"), false);
        menu.addSeparator();
        connect(entry(QCoreApplication::translate("cadcat", "Define In Work Object"), !uid.isEmpty()), &QAction::triggered, this,
                [this, &doc, uid] {
                    // The classic Define In Work Object: the next Pad is made in this body, the next sketch waits in it.
                    doc.work_body = uid;
                    {
                        QJsonObject sets = geo_sets(doc);
                        if (!sets.value(QStringLiteral("active")).toString().isEmpty()) {
                            sets.insert(QStringLiteral("active"), QString());   // the body is the work object now, not a set
                            try {
                                write_geo_sets(doc, sets);
                            } catch (const KernelError &) {
                            }
                        }
                    }
                    refresh_document(doc, false);
                    hint_->setText(QCoreApplication::translate("cadcat", "The work object changed: the next Pad goes into it"));
                });
        menu.addSeparator();
        entry(QCoreApplication::translate("cadcat", "Cut"), false, QKeySequence::Cut);
        connect(entry(QCoreApplication::translate("cadcat", "Copy"), real, QKeySequence::Copy), &QAction::triggered, this,
                [this, &doc, uid] { copy_body(doc, uid); });
        connect(entry(QCoreApplication::translate("cadcat", "Paste"), !body_clip_.empty(), QKeySequence::Paste), &QAction::triggered, this,
                [this, &doc, uid] { paste_body(doc, QStringLiteral("body"), uid, false); });   // refused below the part's top
        connect(entry(QCoreApplication::translate("cadcat", "Paste Special..."), !body_clip_.empty()), &QAction::triggered, this,
                [this, &doc, uid] { paste_body(doc, QStringLiteral("body"), uid, true); });
        menu.addSeparator();
        QStringList feature_uids;   // what the body holds: its features, which go with it
        for (int row = 0; row < item->rowCount(); ++row) {
            const QStandardItem *child = item->child(row);
            if (child->data(KindRole).toString() == QLatin1String("feature") && !child->data(UidRole).toString().isEmpty()) {
                feature_uids.append(child->data(UidRole).toString());
            }
        }
        connect(entry(QCoreApplication::translate("cadcat", "Delete"), !uid.isEmpty(), QKeySequence(Qt::Key_Delete)), &QAction::triggered, this,
                [this, &doc, uid, empty_body, feature_uids, body_label] {
                    if (empty_body) {
                        doc.empty_bodies.removeAll(uid);
                    } else {
                        const auto answer = !NgPartSettings::load().confirm_delete
                            ? QMessageBox::Yes
                            : QMessageBox::question(
                                  this, QCoreApplication::translate("cadcat", "Delete"),
                                  QCoreApplication::translate("cadcat", "Delete %1 with its %2 feature(s)?").arg(body_label).arg(feature_uids.size()));
                        if (answer != QMessageBox::Yes) {
                            return;
                        }
                        try {
                            for (auto it = feature_uids.crbegin(); it != feature_uids.crend(); ++it) {
                                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("delete_feature")},
                                                                               {QStringLiteral("uid"), *it},
                                                                               {QStringLiteral("dependents"), true}}).toStdString());
                                doc.feature_body.remove(*it);
                            }
                        } catch (const KernelError &error) {
                            report_error(QString::fromStdString(error.what()));
                        }
                    }
                    if (doc.work_body == uid) {
                        doc.work_body.clear();
                    }
                    refresh_document(doc, false);
                    activate_workbench(&doc);
                });
        menu.addSeparator();
        entry(QCoreApplication::translate("cadcat", "Parents/Children..."), false);
        connect(entry(QCoreApplication::translate("cadcat", "Local Update"), true), &QAction::triggered, this, [run] {
            run(kernel_command(QStringLiteral("recompute"), {}));
        });
        entry(QCoreApplication::translate("cadcat", "Replace..."), false);
        menu.addSeparator();
        connect(entry(QCoreApplication::translate("cadcat", "Rename..."), real, QKeySequence(Qt::Key_F2)), &QAction::triggered, this,
                [rename] { rename(QStringLiteral("rename_body")); });
    } else if (is_body) {
        const bool hidden = item->data(NgTreeOverlay::DimRole).toBool();
        const bool empty_body = doc.empty_bodies.contains(uid);
        if (!doc.document->is_product() && !uid.isEmpty()) {
            // The classic Define In Work Object: the next Pad is made in this body, the next sketch waits in it.
            menu.addAction(tr("Define In Work Object"), [this, &doc, uid] {
                doc.work_body = uid;
                {
                    QJsonObject sets = geo_sets(doc);
                    if (!sets.value(QStringLiteral("active")).toString().isEmpty()) {
                        sets.insert(QStringLiteral("active"), QString());
                        try {
                            write_geo_sets(doc, sets);
                        } catch (const KernelError &) {
                        }
                    }
                }
                refresh_document(doc, false);
                hint_->setText(QCoreApplication::translate("cadcat", "The work object changed: the next Pad goes into it"));
            });
            menu.addSeparator();
        }
        if (empty_body) {
            menu.addAction(tr("Delete"), [this, &doc, uid] {
                doc.empty_bodies.removeAll(uid);
                if (doc.work_body == uid) {
                    doc.work_body.clear();
                }
                refresh_document(doc, false);
            });
        } else if (!uid.isEmpty() && uid != kEmptyPartBody) {
            menu.addAction(hidden ? QCoreApplication::translate("cadcat", "Show") : QCoreApplication::translate("cadcat", "Hide"), [this, &doc, at, run, uid, hidden] {
                if (set_selection_visible(doc, at, hidden)) {
                    return;
                }
                run(kernel_command(QStringLiteral("set_body_visible"),
                                   {{QStringLiteral("uid"), uid}, {QStringLiteral("visible"), hidden}}));
            });
            menu.addAction(tr("Rename..."),
                           [rename] { rename(QStringLiteral("rename_body")); });
        }
    } else if (kind == QLatin1String("occurrence") ||
               kind == QLatin1String("component")) {
        // A component of the Product tree (P3, P3+): the placement's row
        // and the definition's row both name the same component, both
        // rename it and both take you into its editing place. The name
        // offered for renaming is the component's, never the placement's
        // `Name (Name.1)`.
        // A row read from a linked file carries none of this product's ids: it is renamed and edited
        // in the file's own window, which the double-click and Open in New Window go to.
        const bool from_file = item->data(ComponentRole).toString().isEmpty();
        if (from_file && item->data(LinkRole).toString().isEmpty()) {
            menu.addAction(tr("Edit in its own file"))->setEnabled(false);
            add_uncut_entry(menu, doc, at);
            exec_tree_menu(menu, global_pos);
            return;
        }
        QAction *rename_component = menu.addAction(tr("Rename..."), [this, item, &run] {
            bool ok = false;
            const QString name = QInputDialog::getText(
                this, QCoreApplication::translate("cadcat", "Rename"), QCoreApplication::translate("cadcat", "New name:"),
                QLineEdit::Normal, item->data(ComponentNameRole).toString(), &ok);
            if (ok && !name.isEmpty()) {
                run(kernel_command(QStringLiteral("rename_component"),
                                   {{QStringLiteral("component"),
                                     item->data(ComponentRole).toString()},
                                    {QStringLiteral("name"), name}}));
            }
        });
        rename_component->setEnabled(!from_file);
        menu.addAction(tr("Activate Editing"), [this, &doc, item] {
            on_tree_double_click(doc, item->index());
        });
        menu.addAction(tr("Open in New Window"), [this, &doc, item] {
            open_component_in_new_window(doc, item->data(ComponentRole).toString(),
                                         item->data(ComponentNameRole).toString(),
                                         item->data(LinkRole).toString());
        });
        menu.addAction(tr("Copy"), QKeySequence::Copy, this,
                       [this, &doc, component = item->data(ComponentRole).toString(),
                        name = item->data(ComponentNameRole).toString(), link = item->data(LinkRole).toString()] {
                           copy_component(doc, component, name, link);   // the part with its placement in this assembly
                       })->setEnabled(!item->data(LinkRole).toString().isEmpty() && !from_file);
        if (from_file && doc.document->is_product() && !item->data(LinkRole).toString().isEmpty()) {
            // A part inside a sub-assembly: its bodies of the assembly are hidden and shown one by one.
            const QString file = QFileInfo(item->data(LinkRole).toString()).absoluteFilePath();
            const QStringList bodies = bodies_of_file(*doc.document, file);
            if (!bodies.isEmpty()) {
                const bool hidden = item->data(NgTreeOverlay::DimRole).toBool();
                menu.addAction(hidden ? QCoreApplication::translate("cadcat", "Show") : QCoreApplication::translate("cadcat", "Hide"), [this, &doc, at, bodies, hidden] {
                    if (set_assembly_rows_visible(doc, at, hidden) || set_selection_visible(doc, at, hidden)) {
                        return;
                    }
                    try {
                        for (const QString &body : bodies) {
                            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body},
                                                                           {QStringLiteral("visible"), hidden}}).toStdString());
                        }
                        refresh_document(doc, false);
                        rebuild_tree(doc);
                    } catch (const KernelError &error) {
                        report_error(QString::fromStdString(error.what()));
                    }
                });
            }
        }
        if (doc.document->is_product() && !uid.isEmpty()) {
            add_move_entry(menu, doc, kind, uid);
            QString base;
            if (doc.document->top_occurrences(&base).contains(uid)) {
                bool fixed = false;
                for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"components"})")))
                                                   .object().value(QStringLiteral("occurrences")).toArray()) {
                    fixed = fixed || (value.toObject().value(QStringLiteral("uid")).toString() == uid && value.toObject().value(QStringLiteral("grounded")).toBool());
                }
                menu.addAction(fixed ? QCoreApplication::translate("cadcat", "Release") : QCoreApplication::translate("cadcat", "Fix in place"), [this, uid, fixed, run] {
                    run(kernel_command(QStringLiteral("ground_occurrence"), {{QStringLiteral("occurrence"), uid}, {QStringLiteral("grounded"), !fixed}}));
                    hint_->setText(fixed ? QCoreApplication::translate("cadcat", "The component is free again") : QCoreApplication::translate("cadcat", "The component is fixed in space"));
                });
                if (chosen_components(doc).size() > 1) {
                    menu.addAction(toolbar_icon(QStringLiteral("asm_fix_together")), tr("Rigid Grou&p"), this, [this] { fix_together(); });
                }
                menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, [this, &doc, uid] { delete_components(doc, {uid}); });
            }
        }
        if (kind == QLatin1String("occurrence") && !uid.isEmpty()) {
            // Hide/Show moves the placement into or out of the No Show space (the classic way).
            const bool hidden = item->data(NgTreeOverlay::DimRole).toBool();
            menu.addAction(hidden ? QCoreApplication::translate("cadcat", "Show") : QCoreApplication::translate("cadcat", "Hide"), [this, &doc, at, run, uid, hidden] {
                if (set_assembly_rows_visible(doc, at, hidden) || set_selection_visible(doc, at, hidden)) {
                    return;
                }
                run(kernel_command(QStringLiteral("set_occurrence_visible"),
                                   {{QStringLiteral("occurrence"), uid}, {QStringLiteral("visible"), hidden}}));
            });
        }
    } else if (kind == QLatin1String("datum")) {
        // Classic CAD offers a datum plane Hide and Show in the tree; the
        // datum is chrome of the part window here, so only the
        // greyed promise of P2 stands.
        menu.addAction(tr("Hide"))->setEnabled(false);     // P2
        menu.addAction(tr("Isolate"))->setEnabled(false);  // P2
    } else {
        menu.addAction(tr("Fit All In"), [&doc] { doc.viewer->fit_all(); });
        if (kind == QLatin1String("root")) {
            if (doc.document->is_product()) {
                // The way back after Define In Work Object on an earlier constraint: the work object is the last one again.
                menu.addAction(tr("Define In Work Object: the end"), [this, &doc] {
                    try {
                        const int count = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                              .object().value(QStringLiteral("features")).toArray().size();
                        doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), count}}).toJson(QJsonDocument::Compact).toStdString());
                        refresh_document(doc, false);
                        activate_workbench(&doc);
                    } catch (const KernelError &error) {
                        report_error(QString::fromStdString(error.what()));
                    }
                });
                menu.addSeparator();
            }
            menu.addAction(tr("Rename..."), QKeySequence(Qt::Key_F2), this, [this] { rename_selected(); });
            menu.addAction(tr("Properties"), QKeySequence(Qt::ALT | Qt::Key_Return), this,
                           [this, &doc, label = item->text()] { show_properties(doc, QStringLiteral("root"), QString(), label); });
            if (!doc.document->is_product()) {
                // Classic CAD: a copied body goes in at the top of the part with Paste; Paste Special goes anywhere.
                menu.addSeparator();
                QAction *paste = menu.addAction(tr("Paste"), QKeySequence::Paste, this,
                                                [this, &doc] { paste_body(doc, QStringLiteral("root"), QString(), false); });
                paste->setEnabled(!body_clip_.empty());
                QAction *special = menu.addAction(tr("Paste Special..."), this,
                                                  [this, &doc] { paste_body(doc, QStringLiteral("root"), QString(), true); });
                special->setEnabled(!body_clip_.empty());
                menu.addAction(tr("Synchronize All"), this, [this, &doc] { synchronize_all(doc); })
                    ->setEnabled(!doc.ext_links.isEmpty());
            }
        }
    }
    add_uncut_entry(menu, doc, at);
    exec_tree_menu(menu, global_pos);
}

void NgShell::open_component_in_new_window(Doc &doc, const QString &component, const QString &name,
                                          const QString &link) {
    // A linked component is a file of its own: its window, opened if it is not open yet. An internal one
    // (one the STEP import made) is first written to a file the product then links to - the classic way
    // of giving a part its own document - and that file opens.
    if (!link.isEmpty()) {
        QString file = link;
        if (QDir::isRelativePath(file) && !doc.document->path().empty()) {
            file = QFileInfo(QString::fromStdString(doc.document->path())).dir().filePath(file);
        }
        const QString wanted = QFileInfo(file).absoluteFilePath();
        for (Doc *other : docs_) {
            if (other->context != nullptr && QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath() == wanted) {
                leave_part(*other);   // it stands in the assembly's window: that window goes back to the assembly
            }
            const auto waiting = other->parts.find(wanted);
            if (waiting != other->parts.end()) {
                // The part leaves the assembly's window for a window of its own, as it is - with what is pasted into it and not
                // saved yet - so that nothing has to be saved to see it there.
                std::unique_ptr<NgDocument> taken = std::move(waiting->second.document);
                delete waiting->second.sketcher;   // (the assembly window's sketcher of that part; the new window makes its own)
                other->parts.erase(waiting);
                add_document(std::move(taken), QFileInfo(wanted).fileName(),
                             QCoreApplication::translate("cadcat", "%1 in a window of its own").arg(QFileInfo(wanted).fileName()));
                refresh_document(*other, false);   // the assembly shows the part as it is saved, until it is saved
                return;
            }
        }
        for (Doc *other : docs_) {
            if (QFileInfo(QString::fromStdString(other->document->path())).absoluteFilePath() == wanted) {
                mdi_->setActiveSubWindow(other->window);
                return;
            }
        }
        openPath(wanted);
        return;
    }
    const QString folder = doc.document->path().empty()
                               ? QString()
                               : QFileInfo(QString::fromStdString(doc.document->path())).dir().absolutePath();
    // An assembly not saved yet keeps it in the session, without asking (nothing is written where the user keeps files):
    // the assembly moves there with it, so that its Save takes the parts along, as after a split at import.
    const bool unsaved = doc.document->path().empty() || in_session(QString::fromStdString(doc.document->path()));
    QString path, home, assembly_file;
    if (unsaved) {
        if (doc.document->path().empty()) {
            const QString stem = file_name_of(QFileInfo(doc.base_name).completeBaseName());
            home = QDir(session_root()).filePath(stem);
            for (int n = 2; QFileInfo::exists(home); ++n) {
                home = QDir(session_root()).filePath(QStringLiteral("%1_%2").arg(stem).arg(n));
            }
            QDir().mkpath(home);
            assembly_file = QDir(home).filePath(stem + QLatin1Char('.') + design_suffix(true));
        } else {
            home = folder;
        }
        path = QDir(home).filePath(file_name_of(name) + QStringLiteral(".mlpart"));
        for (int n = 2; QFileInfo::exists(path); ++n) {
            path = QDir(home).filePath(QStringLiteral("%1_%2.mlpart").arg(file_name_of(name)).arg(n));
        }
    } else {
        path = QFileDialog::getSaveFileName(
            this, QCoreApplication::translate("cadcat", "Save %1 as its own document").arg(name),
            folder + QLatin1Char('/') + file_name_of(name) + QStringLiteral(".mlpart"),
            QCoreApplication::translate("cadcat", "Part (*.mlpart);;Assembly (*.mlasm)"));
    }
    if (path.isEmpty()) {
        return;
    }
    try {
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("save_component_as_design")},
                            {QStringLiteral("component"), component},
                            {QStringLiteral("path"), path},
                            {QStringLiteral("replace"), true}};
        if (unsaved) {
            command.insert(QStringLiteral("base"), home);
        }
        doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        if (!assembly_file.isEmpty()) {
            save_part_state(doc, assembly_file);
            doc.document->save_as(assembly_file.toStdString());
            doc.base_name = QFileInfo(assembly_file).fileName();
            session_roots_.insert(QFileInfo(assembly_file).absoluteFilePath());
        }
        refresh_document(doc, false);
        activate_workbench(&doc);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    openPath(path);
}

void NgShell::new_component() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, QCoreApplication::translate("cadcat", "New Component"), QCoreApplication::translate("cadcat", "Name:"),
                                               QLineEdit::Normal, QStringLiteral("Part%1").arg(++part_counter_),
                                               &ok);
    if (!ok || name.isEmpty()) {
        return;
    }
    try {
        const bool first = doc->document->is_product() && doc->document->top_occurrences().isEmpty();
        doc->document->command(command_json(kernel_command(QStringLiteral("create_component"),
                                                           {{QStringLiteral("name"), name}}))
                                   .toStdString());
        if (first) {
            doc->document->fix_base();
        }
        refresh_document(*doc, false);
        activate_workbench(doc);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::insert_existing_component() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QCoreApplication::translate("cadcat", "Existing Component"), QString(),
        QCoreApplication::translate("cadcat", "Modeleta designs (*.mlpart *.mlasm *.mitpart *.mitproduct);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    try {
        // Linked: the component stays a file of its own, the product refers to it (the classic way).
        const bool first = doc->document->is_product() && doc->document->top_occurrences().isEmpty();
        doc->document->command(command_json(kernel_command(QStringLiteral("insert_component"),
                                                           {{QStringLiteral("path"), path},
                                                            {QStringLiteral("link"), true}}))
                                   .toStdString());
        if (first) {
            doc->document->fix_base();
        }
        refresh_document(*doc, true);
        activate_workbench(doc);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::undo_redo(bool redo) {
    Doc *doc = working_doc();
    if (doc == nullptr) {
        return;
    }
    if (dress_ != nullptr && dress_doc() == doc) {
        close_dress();
        return;
    }
    if (previewing_form(*doc) != nullptr) {
        close_form();   // its preview is a step of the document: Undo takes back what is being made, nothing more
        return;
    }
    if (hole_ != nullptr && hole_doc() == doc) {
        close_hole();   // Undo takes back what is being made first
        return;
    }
    if (doc->document->drawing_file()) {
        try {
            doc->document->command(redo ? R"({"cmd":"redo"})" : R"({"cmd":"undo"})");
            refresh_drawings(doc);
            for (DrawingWindow &drawing : drawings_) {
                if (drawing.owner == doc && drawing.view_sketch != nullptr) {
                    drawing.view_sketch->reload();
                }
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
        update_titles();
        update_undo_state(doc);
        return;
    }
    if (!redo && doc->sketcher != nullptr && doc->sketcher->active() && doc->sketch_floor >= 0 && undo_depth_of(*doc) <= doc->sketch_floor) {
        hint_->setText(QCoreApplication::translate("cadcat", "Nothing more to undo in this sketch"));
        return;
    }
    appearance_save();   // a colour the Appearance panel has not written yet is the step to take back
    // What the application keeps beside the design (a point's typed coordinates, a line's, colours ...) is a property of it,
    // and a step may have changed it: then it is read again, or it would stand against the design that came back.
    const auto kept = [doc] {
        try {
            return QString::fromStdString(doc->document->query(R"({"query":"property_sets","component":"C0"})"));
        } catch (const KernelError &) {
            return QString();
        }
    };
    try {
        const QString before = kept();
        doc->document->command(redo ? R"({"cmd":"redo"})" : R"({"cmd":"undo"})");
        if (kept() != before) {
            doc->empty_bodies.clear();
            doc->empty_counter = 0;
            doc->work_body.clear();
            doc->feature_body.clear();
            doc->dead_elements.clear();
            doc->linked_elements.clear();
            doc->ext_links.clear();
            doc->graphics.clear();
            doc->measures = QJsonArray();
            doc->drawing_hidden = QJsonObject();
            doc->line_meta = QJsonObject();
            doc->point_meta = QJsonObject();
            doc->fillet_meta = QJsonObject();
            doc->state_written.clear();
            load_part_state(*doc);
        }
        const QScopedValueRollback<bool> replay(replaying_, true);
        // The step taken back may be the open sketch itself (Undo right after Sketch): then the sketch is left first,
        // or reading it again said "a feature does not exist".
        if (doc->sketcher != nullptr && doc->sketcher->active()) {
            bool there = false;
            const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object();
            for (const QJsonValue &feature : timeline.value(QStringLiteral("features")).toArray()) {
                there = there || feature.toObject().value(QStringLiteral("uid")).toString() == doc->sketcher->sketch_uid();
            }
            if (!there) {
                log_line(QStringLiteral("undo: the open sketch %1 is gone, leaving it").arg(doc->sketcher->sketch_uid()));
                doc->sketcher->end();
            }
        }
        refresh_document(*doc, false);
        if (doc->sketcher != nullptr && doc->sketcher->active()) {
            doc->sketcher->refresh();   // the open sketch is read again: an Undo took back a line
        }
        if (active_doc() == doc) {
            activate_workbench(doc);
        }
        refresh_drawings(doc);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    keep_session(*doc);
}

void NgShell::run_command_line() {
    // The classic status-bar command line, here in the kernel's own tongue:
    // one JSON command (or an array of them) sent through NgDocument,
    // and a query answered into the message line (P2).
    const QString text = command_line_->text().trimmed();
    command_line_->clear();
    if (text.isEmpty()) {
        return;
    }
    if (!text.startsWith(QLatin1Char('{')) && !text.startsWith(QLatin1Char('['))) {
        hint_->setText(QStringLiteral(
            "The command line takes JSON: {\"cmd\": ...} or {\"query\": ...}"));
        return;
    }
    const QJsonDocument parsed = QJsonDocument::fromJson(text.toUtf8());
    if (parsed.isNull()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Command line: %1 is not JSON").arg(text));
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Command line: no document to command"));
        return;
    }
    try {
        if (parsed.isObject()
            && parsed.object().contains(QStringLiteral("query"))) {
            QString answer = QString::fromStdString(doc->document->query(text.toStdString()))
                                 .trimmed();
            if (answer.size() > 240) {
                answer = answer.left(240) + QStringLiteral(" ...");
            }
            hint_->setText(answer);
            return;
        }
        const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(
            doc->document->command(text.toStdString())));
        refresh_document(*doc, false);
        activate_workbench(doc);
        const QJsonObject result = answer.object();
        const QString error = result.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            hint_->setText(QCoreApplication::translate("cadcat", "Command line: ") + error);
            return;
        }
        QString note = result.value(QStringLiteral("name")).toString();
        const QJsonArray warnings = result.value(QStringLiteral("warnings")).toArray();
        if (!warnings.isEmpty()) {
            note += QStringLiteral(" (%1 warning(s))").arg(warnings.size());
        }
        hint_->setText(note.isEmpty() ? QCoreApplication::translate("cadcat", "Command applied") : note);
    } catch (const KernelError &error) {
        hint_->setText(QCoreApplication::translate("cadcat", "Command line: ")
                       + QString::fromStdString(error.what()));
    }
}

void NgShell::insert_box() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    // The definition's own dialog, the classic way: the parameters first,
    // the geometry only after OK (the live preview arrives with the
    // Pad and Pocket dialogs, whose shapes move as the numbers do).
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Box Definition"));
    auto *form = new QFormLayout(&dialog);
    const auto spin = [](double value) {
        auto *box = new QDoubleSpinBox;
        box->setRange(0.001, 100000.0);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        return box;
    };
    QDoubleSpinBox *length = spin(60.0);
    QDoubleSpinBox *width = spin(40.0);
    QDoubleSpinBox *height = spin(25.0);
    form->addRow(QCoreApplication::translate("cadcat", "Length:"), length);
    form->addRow(QCoreApplication::translate("cadcat", "Width:"), width);
    form->addRow(QCoreApplication::translate("cadcat", "Height:"), height);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    QJsonObject def;
    def.insert(QStringLiteral("type"), QStringLiteral("box"));
    def.insert(QStringLiteral("plane"), QStringLiteral("xy"));
    def.insert(QStringLiteral("corner"), QJsonArray{0.0, 0.0});
    def.insert(QStringLiteral("length"), length->value());
    def.insert(QStringLiteral("width"), width->value());
    def.insert(QStringLiteral("height"), height->value());
    def.insert(QStringLiteral("symmetric"), false);
    def.insert(QStringLiteral("operation"), QStringLiteral("new_body"));
    def.insert(QStringLiteral("participants"), QJsonArray{});
    QJsonObject command;
    command.insert(QStringLiteral("cmd"), QStringLiteral("add_feature"));
    command.insert(QStringLiteral("def"), def);
    try {
        const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
            doc->document->command(command_json(command).toStdString()))).object();
        const QString error = result.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            report_error(QCoreApplication::translate("cadcat", "Box: ") + error);
            return;
        }
        refresh_document(*doc, false);
        activate_workbench(doc);
        hint_->setText(QCoreApplication::translate("cadcat", "Box %1 x %2 x %3 mm added")
                           .arg(length->value())
                           .arg(width->value())
                           .arg(height->value()));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::load_part_state(Doc &doc) {
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                       R"({"query":"property_sets","component":"C0"})"))).object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                if (set.toObject().value(QStringLiteral("name")).toString() != QLatin1String("CADCAT")) {
                    continue;
                }
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString() != QLatin1String("part_state")) {
                        continue;
                    }
                    const QString text = property.toObject().value(QStringLiteral("value")).toString();
                    const QJsonObject state = QJsonDocument::fromJson(text.toUtf8()).object();
                    doc.state_written = text;
                    doc.work_body = state.value(QStringLiteral("work")).toString();
                    doc.empty_counter = state.value(QStringLiteral("counter")).toInt();
                    doc.empty_bodies.clear();
                    for (const QJsonValue &token : state.value(QStringLiteral("empty")).toArray()) {
                        doc.empty_bodies.append(token.toString());
                    }
                    doc.dead_elements.clear();
                    for (const QJsonValue &uid : state.value(QStringLiteral("dead")).toArray()) {
                        doc.dead_elements.append(uid.toString());
                    }
                    doc.linked_elements.clear();
                    for (const QJsonValue &uid : state.value(QStringLiteral("linked")).toArray()) {
                        doc.linked_elements.append(uid.toString());
                    }
                    doc.ext_links.clear();
                    for (const QJsonValue &value : state.value(QStringLiteral("xlinks")).toArray()) {
                        const QJsonObject o = value.toObject();
                        // The relative path first, from where this part is now; the absolute one when that finds nothing.
                        QString source_path = o.value(QStringLiteral("path")).toString();
                        const QString relative = o.value(QStringLiteral("rel")).toString();
                        if (!relative.isEmpty() && !doc.document->path().empty()) {
                            const QString beside = QFileInfo(QFileInfo(QString::fromStdString(doc.document->path())).absoluteDir().filePath(relative))
                                                     .absoluteFilePath();
                            if (QFileInfo::exists(beside) || !QFileInfo::exists(source_path)) {
                                source_path = beside;
                            }
                        }
                        doc.ext_links.append({o.value(QStringLiteral("uid")).toString(), source_path,
                                              o.value(QStringLiteral("ref")).toString(), o.value(QStringLiteral("kind")).toString(),
                                              o.value(QStringLiteral("stamp")).toString(), o.value(QStringLiteral("comp")).toString(),
                                              o.value(QStringLiteral("auto")).toBool()});
                    }
                    doc.graphics = graphics_from_json(state.value(QStringLiteral("graphics")).toObject());
                    doc.measures = state.value(QStringLiteral("measures")).toArray();
                    doc.drawing_hidden = state.value(QStringLiteral("drawing_hidden")).toObject();
                    doc.fillet_meta = state.value(QStringLiteral("fillet_meta")).toObject();
                    doc.line_meta = state.value(QStringLiteral("line_meta")).toObject();
                    doc.point_meta = state.value(QStringLiteral("point_meta")).toObject();
                    doc.feature_body.clear();
                    const QJsonObject members = state.value(QStringLiteral("feature_body")).toObject();
                    for (auto it = members.begin(); it != members.end(); ++it) {
                        doc.feature_body.insert(it.key(), it.value().toString());
                    }
                }
            }
        }
    } catch (const KernelError &) {
        // A file without the property (or a kernel that cannot answer) opens as a part with no remembered state.
    }
    harmonize_work_object(doc);
}

void NgShell::harmonize_work_object(Doc &doc) {
    // A set and a body cannot both be the work object. The saved state may say both (a Pad made while a set was active):
    // whichever was made last wins - here, a solid feature after the set's last element makes the body the work object.
    const QJsonObject sets = geo_sets(doc);
    const QString active = sets.value(QStringLiteral("active")).toString();
    if (active.isEmpty()) {
        return;
    }
    try {
        QStringList members;
        for (const QJsonValue &set : sets.value(QStringLiteral("sets")).toArray()) {
            if (set.toObject().value(QStringLiteral("id")).toString() == active) {
                for (const QJsonValue &uid : set.toObject().value(QStringLiteral("members")).toArray()) {
                    members << uid.toString();
                }
            }
        }
        const QJsonArray features = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                        .object().value(QStringLiteral("features")).toArray();
        int last_member = -1, last_solid = -1;
        for (int i = 0; i < features.size(); ++i) {
            const QJsonObject feature = features.at(i).toObject();
            const QString uid = feature.value(QStringLiteral("uid")).toString();
            const bool sketch = feature.value(QStringLiteral("type")).toString() == QLatin1String("sketch");
            if (members.contains(uid) && !sketch) {
                last_member = i;
            }
            if (doc.feature_body.contains(uid) && !sketch) {
                last_solid = i;
            }
        }
        if (last_solid > last_member) {
            QJsonObject changed = sets;
            changed.insert(QStringLiteral("active"), QString());
            write_geo_sets(doc, changed);
        }
    } catch (const KernelError &) {
    }
}

void NgShell::save_part_state(Doc &doc, const QString &save_to) {
    if (replaying_) {
        return;
    }
    QJsonObject state;
    if (!doc.graphics.isEmpty()) {
        state.insert(QStringLiteral("graphics"), graphics_to_json(doc.graphics));
    }
    if (!doc.drawing_hidden.isEmpty()) {
        state.insert(QStringLiteral("drawing_hidden"), doc.drawing_hidden);
    }
    if (!doc.measures.isEmpty()) {
        state.insert(QStringLiteral("measures"), doc.measures);
    }
    if (!doc.line_meta.isEmpty()) {
        state.insert(QStringLiteral("line_meta"), doc.line_meta);
    }
    if (!doc.point_meta.isEmpty()) {
        state.insert(QStringLiteral("point_meta"), doc.point_meta);
    }
    if (!doc.fillet_meta.isEmpty()) {
        state.insert(QStringLiteral("fillet_meta"), doc.fillet_meta);
    }
    if (!doc.work_body.isEmpty()) {
        state.insert(QStringLiteral("work"), doc.work_body);
    }
    if (!doc.empty_bodies.isEmpty()) {
        state.insert(QStringLiteral("empty"), QJsonArray::fromStringList(doc.empty_bodies));
    }
    if (doc.empty_counter > 0) {
        state.insert(QStringLiteral("counter"), doc.empty_counter);
    }
    if (!doc.dead_elements.isEmpty()) {
        state.insert(QStringLiteral("dead"), QJsonArray::fromStringList(doc.dead_elements));
    }
    if (!doc.linked_elements.isEmpty()) {
        state.insert(QStringLiteral("linked"), QJsonArray::fromStringList(doc.linked_elements));
    }
    if (!doc.ext_links.isEmpty()) {
        QJsonArray links;
        // The source's path relative to the part's folder too (`rel`): a folder of parts moved or copied as a whole keeps
        // its links, as a product's links to its parts do; `path` stays absolute for a source elsewhere (another drive).
        const QString own_file = save_to.isEmpty() ? QString::fromStdString(doc.document->path()) : save_to;
        for (const Doc::ExtLink &link : doc.ext_links) {
            QJsonObject entry{{QStringLiteral("uid"), link.uid}, {QStringLiteral("path"), link.path},
                              {QStringLiteral("ref"), link.ref}, {QStringLiteral("kind"), link.kind},
                              {QStringLiteral("stamp"), link.stamp}, {QStringLiteral("comp"), link.component},
                              {QStringLiteral("auto"), link.automatic}};
            if (!own_file.isEmpty() && !link.path.isEmpty()) {
                const QString relative = QFileInfo(own_file).absoluteDir().relativeFilePath(link.path);
                if (QDir::isRelativePath(relative)) {
                    entry.insert(QStringLiteral("rel"), relative);
                }
            }
            links.append(entry);
        }
        state.insert(QStringLiteral("xlinks"), links);
    }
    if (!doc.feature_body.isEmpty()) {
        QJsonObject members;
        for (auto it = doc.feature_body.cbegin(); it != doc.feature_body.cend(); ++it) {
            members.insert(it.key(), it.value());
        }
        state.insert(QStringLiteral("feature_body"), members);
    }
    const QString text = state.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact));
    if (text == doc.state_written || (text.isEmpty() && doc.state_written.isEmpty())) {
        return;   // nothing new to write: the file is not touched
    }
    try {
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("set_property")},
                            {QStringLiteral("owner"), QStringLiteral("C0")},
                            {QStringLiteral("set"), QStringLiteral("CADCAT")},
                            {QStringLiteral("key"), QStringLiteral("part_state")},
                            {QStringLiteral("type"), QStringLiteral("text")},
                            {QStringLiteral("value"), text.isEmpty() ? QStringLiteral("{}") : text}};
        doc.document->command(command_json(command).toStdString());
        doc.state_written = text;
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::begin_sketch() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->sketcher == nullptr) {
        return;
    }
    if (doc->sketcher->active()) {
        return;
    }
    // Classic CAD: a plane selected first starts the sketch on it, else the command waits for the plane.
    if (!doc->selected_plane.isEmpty()) {
        start_sketch(*doc, doc->selected_plane);
        return;
    }
    // A planar face of a body picked in the view is a plane too.
    for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
        if (name.kind == QLatin1String("face") && name.planar) {
            const QString face = QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), name.body}, {QStringLiteral("face"), name.name}})
                                                       .toJson(QJsonDocument::Compact));
            doc->viewer->drop_picks();
            start_sketch(*doc, face);
            return;
        }
    }
    doc->awaiting_plane = true;
    doc->viewer->set_plane_hover(true);   // the plane under the cursor lights up before the click
    hint_->setText(QCoreApplication::translate("cadcat", "Sketch: select a plane (in the tree or in the view)"));
}

void NgShell::begin_projection(int mode) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->sketcher == nullptr || !doc->sketcher->active()) {
        report_error(QCoreApplication::translate("cadcat", "Open a sketch first: the 3D elements are projected into it."));
        return;
    }
    NgViewer *viewer = doc->viewer;
    viewer->drop_picks();
    viewer->set_project_picking(true);   // a click picks the bodies' elements while the command waits
    if (mode == 2) {
        // Project Silhouette has no dialog: the click on a body projects it.
        hint_->setText(QCoreApplication::translate("cadcat", "Project Silhouette: click a body"));
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection = connect(viewer, &NgViewer::element_picked, this,
                              [this, doc, viewer, connection](const QString &body_uid, const QString &, int, const QString &) {
                                  disconnect(*connection);
                                  viewer->set_project_picking(false);
                                  if (doc->sketcher != nullptr && doc->sketcher->active() && !body_uid.isEmpty()) {
                                      doc->sketcher->project_silhouette(body_uid);
                                  }
                                  viewer->drop_picks();
                                  hint_->setText(QCoreApplication::translate("cadcat", "Sketch"));
                              });
        return;
    }
    const bool section = mode == 1;
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(section ? QCoreApplication::translate("cadcat", "Intersection") : QCoreApplication::translate("cadcat", "Projection"));
    auto *form = new QFormLayout(dialog);
    auto *shown = new QLineEdit(QCoreApplication::translate("cadcat", "No Selection"), dialog);
    shown->setReadOnly(true);
    shown->setMinimumWidth(240);
    form->addRow(section ? QCoreApplication::translate("cadcat", "Element(s) to intersect") : QCoreApplication::translate("cadcat", "Element(s) to project"), shown);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    form->addRow(buttons);
    hint_->setText(section ? QCoreApplication::translate("cadcat", "Intersect 3D Elements: pick faces, edges, bodies or elements of other sketches (Ctrl adds)")
                           : QCoreApplication::translate("cadcat", "Project 3D Elements: pick faces, edges, vertices or elements of other sketches (Ctrl adds)"));
    const auto refresh = [viewer, shown, buttons] {
        const std::vector<NgViewer::PickedName> picked = viewer->picked_names();
        QStringList words;
        for (const NgViewer::PickedName &name : picked) {
            words << name.kind + QLatin1Char(' ') + name.name;
        }
        for (const QString &wire : viewer->picked_wires()) {
            if (wire.startsWith(QLatin1String("sketch:"))) {
                const QString entity = wire.section(QLatin1Char(':'), 2, 2);
                words << (entity.isEmpty() ? QStringLiteral("sketch ")
                          : entity.startsWith(QLatin1Char('p')) ? QStringLiteral("sketch point ") : QStringLiteral("sketch curve "))
                             + wire.mid(7);
                continue;
            }
            words << viewer->construction_kind(wire) + QLatin1Char(' ') + wire;
        }
        shown->setText(words.isEmpty() ? QCoreApplication::translate("cadcat", "No Selection") : words.join(QStringLiteral(", ")));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!words.isEmpty());
    };
    connect(viewer, &NgViewer::element_picked, dialog, [refresh](const QString &, const QString &, int, const QString &) { refresh(); });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    // The tree gives elements too: a whole sketch (a hidden one as well) or a wireframe element.
    doc->sketch_listener = [doc, viewer](const QString &uid) {
        if (uid != doc->sketcher->sketch_uid()) {
            viewer->pick_wire(QStringLiteral("sketch:") + uid + QLatin1Char(':'), (QGuiApplication::keyboardModifiers() & Qt::ControlModifier) != 0);
        }
    };
    doc->construction_listener = [viewer](const QString &uid) {
        viewer->pick_wire(uid, (QGuiApplication::keyboardModifiers() & Qt::ControlModifier) != 0);
    };
    connect(dialog, &QDialog::accepted, this, [this, doc, viewer, section] {
        if (doc->sketcher == nullptr || !doc->sketcher->active()) {
            return;
        }
        std::vector<std::pair<QString, QString>> sources;
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            sources.push_back({name.body, name.name});
        }
        const QStringList wires = viewer->picked_wires();
        // However many elements: one step of Undo.
        const auto depth = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})")))
                .object().value(QStringLiteral("undo_depth")).toInt();
        };
        try {
            const int before = depth();
            if (!sources.empty()) {
                doc->sketcher->project_3d(sources, section);
            }
            for (const QString &wire : wires) {
                if (wire.startsWith(QLatin1String("ctx:"))) {
                    // Another part's plane, axis or point (the classic way): first an external reference in this part, then projected.
                    const QString kind = viewer->construction_kind(wire);
                    QString why;
                    const QString local = link_context_element(*doc, wire, why);
                    if (local.isEmpty()) {
                        report_error(QCoreApplication::translate("cadcat", "Project: ") + why);
                    } else {
                        doc->sketcher->project_wire(local, kind, section);
                    }
                } else if (wire.startsWith(QLatin1String("datum:"))) {
                    doc->sketcher->project_datum_plane(wire.mid(6));   // a base plane of the part
                } else if (wire.startsWith(QLatin1String("sketch:"))) {
                    doc->sketcher->project_sketch(wire, section);
                } else {
                    doc->sketcher->project_wire(wire, viewer->construction_kind(wire), section);
                }
            }
            if (depth() > before + 1) {
                doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                                                                 {QStringLiteral("label"), section ? QStringLiteral("Intersect") : QStringLiteral("Project")}})
                                           .toJson(QJsonDocument::Compact).toStdString());
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
    });
    connect(dialog, &QDialog::finished, this, [this, doc, viewer] {
        doc->sketch_listener = nullptr;
        doc->construction_listener = nullptr;
        viewer->set_project_picking(false);
        viewer->drop_picks();
        hint_->setText(QCoreApplication::translate("cadcat", "Sketch"));
    });
    dialog->show();   // not modal: the elements are picked in the view meanwhile
}

void NgShell::plane_selected(Doc &doc, const QString &plane) {
    doc.selected_plane = plane;
    if (doc.plane_listener && !plane.isEmpty()) {
        doc.plane_listener(plane);
        return;
    }
    if (doc.awaiting_plane && !plane.isEmpty() && doc.sketcher != nullptr && !doc.sketcher->active()) {
        // The tree is in the middle of its own click: the sketch starts when that is over.
        doc.awaiting_plane = false;
        doc.viewer->set_plane_hover(false);
        Doc *const target = &doc;
        QTimer::singleShot(0, this, [this, target, plane] {
            if (std::find(docs_.begin(), docs_.end(), target) != docs_.end()) {
                start_sketch(*target, plane);
            }
        });
    }
}

void NgShell::prepare_command_listing() {
    if (drawing_bar_ == nullptr) {
        build_drawing_bar();
    }
    if (sketcher_bar_ == nullptr) {
        if (Doc *doc = active_doc(); doc != nullptr && doc->sketcher != nullptr) {
            start_sketch(*doc, QStringLiteral("xy"), QString());
        }
    }
}

namespace {

// The sketcher draws with Mitcad's pictures (docs/DIL-0.3.md); a key Mitcad has no picture for keeps the program's own.
QIcon sketch_icon(const QString &key) {
    const QString name = ng_icon_counterpart(QStringLiteral("mitcad"), key);
    const QIcon icon = name.isEmpty() ? QIcon() : ng_library_icon(name);
    if (icon.isNull()) {
        return toolbar_icon(key);
    }
    name_toolbar_icon(icon, key);
    return icon;
}

} // namespace

bool NgShell::sketch_on(const QString &plane) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->sketcher == nullptr || doc->sketcher->active()) {
        return false;
    }
    start_sketch(*doc, plane, QString());
    return doc->sketcher->active();
}

void NgShell::build_sketcher_bar() {
    if (sketcher_bar_ == nullptr) {
        // One toolbar for the whole Sketcher (classic CAD scatters it over five), the tools of MitCad's sketch palette:
        // Create (Line, Rectangle, Circle, Arc, Point), Modify (Fillet, Trim), a dimension, the Constraints menu
        // with MitCad's shortcuts, Erase and the settings (Construction, Snap to grid).
        sketcher_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Sketcher"), this);
        sketcher_bar_->setObjectName(QStringLiteral("SketcherBar"));
        sketcher_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
        addToolBarBreak(Qt::RightToolBarArea);   // its own column, left of the Part Design one
        addToolBar(Qt::RightToolBarArea, sketcher_bar_);   // the classic vertical Sketcher toolbar, beside the Part Design one
        apply_icon_size();
        auto *group = new QActionGroup(sketcher_bar_);
        // The tools. A drop-down group is the classic: the button shows the tool used last, the menu lists the group, and
        // what the kernel or the sketcher cannot do yet stays grey.
        const auto add_tool = [&](const char *text, const char *icon, NgSketcher::Tool tool, bool separator_after) {
            QAction *action = sketcher_bar_->addAction(sketch_icon(QString::fromLatin1(icon)), QCoreApplication::translate("cadcat", text));
            action->setToolTip(QCoreApplication::translate("cadcat", text));
            action->setCheckable(true);
            action->setActionGroup(group);
            action->setChecked(tool == NgSketcher::Tool::Select);
            sketch_tool_actions_.insert(static_cast<int>(tool), action);
            connect(action, &QAction::triggered, this, [this, tool] {
                if (NgSketcher *current = focused_sketcher(true); current != nullptr) {
                    current->set_tool(tool);
                }
            });
            if (separator_after) {
                sketcher_bar_->addSeparator();
            }
        };
        struct FlyEntry {
            const char *text;
            const char *icon;
            int tool;      // an NgSketcher::Tool, or -1
            int command;   // 0 Translate, 1 Rotate, 2 Scale, or -1; with neither the entry is grey
        };
        const FlyEntry kSeparator{nullptr, nullptr, -1, -1};   // a line between two groups of a menu
        const auto add_flyout = [&](const std::vector<FlyEntry> &entries, bool checkable, bool separator_after) {
            QAction *main = new QAction(sketcher_bar_);
            main->setCheckable(checkable);
            if (checkable) {
                main->setActionGroup(group);
            }
            auto *menu = new QMenu(sketcher_bar_);
            const auto run_entry = [this](int tool, int command) {
                NgSketcher *current = focused_sketcher(true);
                if (current == nullptr) {
                    return;
                }
                if (command == 0) {
                    current->translate_selection();
                } else if (command == 1) {
                    current->rotate_selection();
                } else if (command == 2) {
                    current->scale_selection();
                } else if (tool >= 0) {
                    current->set_tool(static_cast<NgSketcher::Tool>(tool));
                }
            };
            bool first = true;
            for (const FlyEntry &entry : entries) {
                if (entry.text == nullptr) {
                    menu->addSeparator();
                    continue;
                }
                if (entry.tool < 0 && entry.command < 0) {
                    continue;
                }
                QAction *item = menu->addAction(sketch_icon(QString::fromLatin1(entry.icon)), QCoreApplication::translate("cadcat", entry.text));
                if (entry.tool >= 0) {
                    sketch_tool_actions_.insert(entry.tool, main);
                }
                const int data = entry.tool >= 0 ? entry.tool : 1000 + entry.command;
                if (first) {
                    main->setIcon(item->icon());
                    main->setText(QCoreApplication::translate("cadcat", entry.text));
                    main->setToolTip(QCoreApplication::translate("cadcat", entry.text));
                    main->setData(data);
                    first = false;
                }
                connect(item, &QAction::triggered, this, [=] {
                    main->setIcon(item->icon());
                    main->setText(QCoreApplication::translate("cadcat", entry.text));
                    main->setToolTip(QCoreApplication::translate("cadcat", entry.text));
                    main->setData(data);
                    if (checkable && entry.tool >= 0) {
                        main->setChecked(true);
                    }
                    run_entry(entry.tool, entry.command);
                });
            }
            connect(main, &QAction::triggered, this, [main, run_entry] {
                const int data = main->data().toInt();
                run_entry(data >= 1000 ? -1 : data, data >= 1000 ? data - 1000 : -1);
            });
            auto *button = new QToolButton(sketcher_bar_);
            button->setDefaultAction(main);
            button->setPopupMode(QToolButton::MenuButtonPopup);
            button->setMenu(menu);
            sketcher_bar_->addWidget(button);
            if (separator_after) {
                sketcher_bar_->addSeparator();
            }
        };
        using T = NgSketcher::Tool;
        const auto id = [](T tool) { return static_cast<int>(tool); };

        add_tool(QT_TRANSLATE_NOOP("cadcat", "Select"), "select", T::Select, true);
        add_tool(QT_TRANSLATE_NOOP("cadcat", "Line"), "line", T::Line, false);
        // The Line button keeps its command and offers the other way of drawing a line.
        if (auto *button = qobject_cast<QToolButton *>(sketcher_bar_->widgetForAction(sketcher_bar_->actions().last()))) {
            auto *menu = new QMenu(button);
            QAction *middle = menu->addAction(sketch_icon(QStringLiteral("sk_line_mid")),
                                              QCoreApplication::translate("cadcat", "Line from its middle"));
            middle->setIconVisibleInMenu(true);
            connect(middle, &QAction::triggered, this, [this] {
                if (NgSketcher *current = focused_sketcher(true); current != nullptr && current->active()) {
                    current->set_tool(NgSketcher::Tool::LineMid);
                }
            });
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
        add_flyout({
            {QT_TRANSLATE_NOOP("cadcat", "Rectangle"), "geo_rectangle", id(T::Rectangle), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Centered Rectangle"), "sk_rect_centered", id(T::RectCentered), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Oriented Rectangle"), "sk_rect_oriented", id(T::RectOriented), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Rounded Rectangle"), "sk_rect_round", id(T::RectRounded), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Parallelogram"), "sk_parallelogram", -1, -1},
            {QT_TRANSLATE_NOOP("cadcat", "Centered Parallelogram"), "sk_parallelogram_c", -1, -1},
            kSeparator,
            {QT_TRANSLATE_NOOP("cadcat", "Elongated Hole"), "sk_slot", id(T::Slot), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Elongated Hole from its centre"), "sk_slot_center", id(T::SlotCenter), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Elongated Hole by its overall length"), "sk_slot_overall", id(T::SlotOverall), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Cylindrical Elongated Hole"), "sk_slot_arc", id(T::SlotArc), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Cylindrical Elongated Hole by three points"), "sk_slot_arc3", id(T::Slot3Arc), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Keyhole Profile"), "sk_keyhole", -1, -1},
            kSeparator,
            {QT_TRANSLATE_NOOP("cadcat", "Hexagon"), "sk_hexagon", id(T::Hexagon), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Polygon (corners on the circle)"), "sk_polygon_in", id(T::PolygonIn), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Polygon (sides on the circle)"), "sk_polygon_out", id(T::PolygonOut), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Polygon by one side"), "sk_polygon_edge", id(T::PolygonEdge), -1},
        }, true, false);
        add_flyout({
            {QT_TRANSLATE_NOOP("cadcat", "Circle"), "geo_circle", id(T::Circle), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Two Point Circle"), "sk_circle2", id(T::Circle2), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Three Point Circle"), "sk_circle3", id(T::Circle3), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Circle tangent to two lines"), "sk_circle_tan2", id(T::CircleTan2), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Tri-Tangent Circle"), "sk_circle_tan3", id(T::CircleTan3), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Circle Using Coordinates"), "sk_circle_xy", -1, -1},
            kSeparator,
            {QT_TRANSLATE_NOOP("cadcat", "Three Point Arc"), "geo_arc", id(T::Arc), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Arc (center, start, end)"), "sk_arc_center", id(T::ArcCenter), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Tangent Arc"), "sk_arc_tangent", id(T::ArcTangent), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Three Point Arc Starting With Limits"), "sk_arc_limits", -1, -1},
        }, true, false);
        add_flyout({
            {QT_TRANSLATE_NOOP("cadcat", "Spline (double click or Esc ends it)"), "sk_spline", id(T::Spline), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Spline by control points"), "sk_spline_control", id(T::SplineControl), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Connect (tangent curve between two curves)"), "sk_connect", id(T::Connect), -1},
        }, true, false);
        add_flyout({
            {QT_TRANSLATE_NOOP("cadcat", "Ellipse"), "sk_ellipse", id(T::Ellipse), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Conic"), "sk_conic", id(T::Conic), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Parabola by Focus"), "sk_parabola", -1, -1},
            {QT_TRANSLATE_NOOP("cadcat", "Hyperbola by Focus"), "sk_hyperbola", -1, -1},
        }, true, false);
        add_tool(QT_TRANSLATE_NOOP("cadcat", "Point"), "point", T::Point, false);
        add_tool(QT_TRANSLATE_NOOP("cadcat", "Sketch text"), "sk_text", T::Text, true);
        sketch_part_only_.append(sketch_tool_actions_.value(id(T::Text)));   // a view's layer keeps curves only
        add_tool(QT_TRANSLATE_NOOP("cadcat", "Axis (the line a Revolve or a Revolve Cut turns about)"), "sk_axis", T::Axis, false);
        add_tool(QT_TRANSLATE_NOOP("cadcat", "Corner (round two lines)"), "sk_corner", T::Fillet, false);
        // The other way of treating a corner is under the same button.
        if (auto *button = qobject_cast<QToolButton *>(sketcher_bar_->widgetForAction(sketcher_bar_->actions().last()))) {
            auto *menu = new QMenu(button);
            QAction *chamfer = menu->addAction(sketch_icon(QStringLiteral("sk_chamfer")),
                                               QCoreApplication::translate("cadcat", "Chamfer (bevel two lines)"));
            chamfer->setIconVisibleInMenu(true);
            sketch_tool_actions_.insert(id(T::Chamfer), button->defaultAction());
            connect(chamfer, &QAction::triggered, this, [this] {
                if (NgSketcher *current = focused_sketcher(true); current != nullptr && current->active()) {
                    current->set_tool(NgSketcher::Tool::Chamfer);
                }
            });
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
        add_flyout({
            {QT_TRANSLATE_NOOP("cadcat", "Trim (cut a curve at the others)"), "trim", id(T::Trim), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Erase"), "erase", id(T::Erase), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Break at the crossings (split where other curves cross it)"), "sk_break", id(T::Break), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Split at a point"), "sk_split_point", id(T::SplitPoint), -1},
            kSeparator,
            {QT_TRANSLATE_NOOP("cadcat", "Extend (to the next curve)"), "sk_extend", id(T::Extend), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Extend two curves until they meet"), "sk_extend_meet", id(T::ExtendMeet), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Close arc"), "sk_close", -1, -1},
            {QT_TRANSLATE_NOOP("cadcat", "Complement of an arc"), "sk_complement", -1, -1},
        }, true, false);
        add_tool(QT_TRANSLATE_NOOP("cadcat", "Dimension (double-click a value to change it)"), "dimension", T::Dimension, false);
        add_flyout({
            {QT_TRANSLATE_NOOP("cadcat", "Mirror (pick the elements, then the axis)"), "sk_mirror", id(T::Mirror), -1},
            {QT_TRANSLATE_NOOP("cadcat", "Symmetry (mirror, the original becomes auxiliary)"), "sk_symmetry", id(T::Symmetry), -1},
            kSeparator,
            {QT_TRANSLATE_NOOP("cadcat", "Translate (the picked elements)"), "sk_translate", -1, 0},
            {QT_TRANSLATE_NOOP("cadcat", "Rotate (the picked elements)"), "sk_rotate", -1, 1},
            {QT_TRANSLATE_NOOP("cadcat", "Scale (the picked elements, or all)"), "sk_scale", -1, 2},
            kSeparator,
            {QT_TRANSLATE_NOOP("cadcat", "Offset (pick a curve)"), "sk_offset", id(T::Offset), -1},
        }, false, false);

        // The classic Operation toolbar: Project 3D Elements, Intersect 3D Elements and Project Silhouette as one
        // drop-down icon (the last used stays on the button).
        {
            auto *project_menu = new QMenu(sketcher_bar_);
            const struct { const char *text; const char *icon; int mode; } projects[] = {
                {QT_TRANSLATE_NOOP("cadcat", "Project 3D Elements"), "sk_project", 0},
                {QT_TRANSLATE_NOOP("cadcat", "Intersect 3D Elements"), "sk_intersect", 1},
                {QT_TRANSLATE_NOOP("cadcat", "Project Silhouette"), "sk_silhouette", 2},
            };
            auto *project_button = new QToolButton(sketcher_bar_);
            project_button->setPopupMode(QToolButton::MenuButtonPopup);
            project_button->setMenu(project_menu);
            for (const auto &entry : projects) {
                QAction *action = project_menu->addAction(sketch_icon(QString::fromLatin1(entry.icon)), QCoreApplication::translate("cadcat", entry.text));
                connect(action, &QAction::triggered, this, [this, project_button, action, mode = entry.mode] {
                    project_button->setIcon(action->icon());
                    project_button->setToolTip(action->text());
                    begin_projection(mode);
                });
            }
            project_button->setIcon(project_menu->actions().first()->icon());
            project_button->setToolTip(project_menu->actions().first()->text());
            connect(project_button, &QToolButton::clicked, this, [this, project_button, project_menu] {
                for (QAction *action : project_menu->actions()) {
                    if (action->text() == project_button->toolTip()) {
                        action->trigger();
                        return;
                    }
                }
            });
            sketch_part_only_.append(sketcher_bar_->addWidget(project_button));
            sketcher_bar_->addSeparator();
        }

        {
            const QIcon icon = sketch_icon(QStringLiteral("sk_project"));
            QAction *edge = sketcher_bar_->addAction(icon, QCoreApplication::translate("cadcat", "Project a view edge"));
            edge->setObjectName(QStringLiteral("sketchViewEdge"));
            edge->setToolTip(QCoreApplication::translate("cadcat", "Project a view edge (click the edge; it becomes a fixed auxiliary curve)"));
            edge->setCheckable(true);
            edge->setActionGroup(group);
            edge->setVisible(false);
            sketch_view_only_.append(edge);
            sketch_tool_actions_.insert(id(T::ProjectEdge), edge);
            connect(edge, &QAction::triggered, this, [this] {
                if (NgSketcher *current = focused_sketcher(true); current != nullptr && current->active()) {
                    current->set_tool(NgSketcher::Tool::ProjectEdge);
                }
            });
        }

        // MitCad's Constraints menu: what the Select tool picked gets the constraint (Shift+letter).
        auto *constraints = new QMenu(sketcher_bar_);
        const struct { const char *text; const char *kind; const char *keys; } constraint_list[] = {
            {QT_TRANSLATE_NOOP("cadcat", "Horizontal/Vertical"), "horizontal_vertical", "Shift+V"}, {QT_TRANSLATE_NOOP("cadcat", "Coincident"), "coincident", "Shift+C"},
            {QT_TRANSLATE_NOOP("cadcat", "Tangent"), "tangent", "Shift+T"},   {QT_TRANSLATE_NOOP("cadcat", "Equal"), "equal", "Shift+E"},
            {QT_TRANSLATE_NOOP("cadcat", "Parallel"), "parallel", "Shift+P"}, {QT_TRANSLATE_NOOP("cadcat", "Perpendicular"), "perpendicular", "Shift+R"},
            {QT_TRANSLATE_NOOP("cadcat", "Fix"), "fix", "Shift+F"},           {QT_TRANSLATE_NOOP("cadcat", "Unfix"), "unfix", ""},
            {QT_TRANSLATE_NOOP("cadcat", "Anchor to origin"), "origin", "Shift+A"},
            {QT_TRANSLATE_NOOP("cadcat", "Midpoint"), "midpoint", "Shift+M"}, {QT_TRANSLATE_NOOP("cadcat", "Concentric"), "concentric", "Shift+O"},
            {QT_TRANSLATE_NOOP("cadcat", "Collinear"), "collinear", "Shift+L"},
            {QT_TRANSLATE_NOOP("cadcat", "Symmetric"), "symmetric", "Shift+Y"},
            {QT_TRANSLATE_NOOP("cadcat", "Curvature continuity"), "smooth", ""},
        };
        for (const auto &entry : constraint_list) {
            QAction *action = constraints->addAction(QCoreApplication::translate("cadcat", entry.text));
            {
                // The sign the sketch draws for it.
                const QString kind = QString::fromLatin1(entry.kind);
                const QString sign = kind == QLatin1String("horizontal_vertical") ? QStringLiteral("sk_horizontal")
                                     : kind == QLatin1String("unfix") || kind == QLatin1String("fix") ? QStringLiteral("sk_fix")
                                     : kind == QLatin1String("origin")                                ? QStringLiteral("sk_coincident")
                                                                                                      : QStringLiteral("sk_") + kind;
                action->setIcon(sketch_icon(sign));
            }
            if (entry.keys[0] != '"\0') {
                action->setShortcut(QKeySequence(QString::fromLatin1(entry.keys)));
            }
            addAction(action);   // the shortcut works in the window, not only in the open menu
            sketch_constraint_actions_.append(action);
            connect(action, &QAction::triggered, this, [this, kind = QString::fromLatin1(entry.kind)] {
                if (NgSketcher *current = focused_sketcher(true); current != nullptr && current->active()) {
                    current->apply_constraint(kind);
                }
            });
        }
        auto *constraints_button = new QToolButton(sketcher_bar_);
        constraints_button->setIcon(sketch_icon(QStringLiteral("sk_constraints")));
        constraints_button->setToolTip(QCoreApplication::translate("cadcat", "Constraints (pick with Select)"));
        constraints_button->setMenu(constraints);
        constraints_button->setPopupMode(QToolButton::InstantPopup);
        sketcher_bar_->addWidget(constraints_button);
        const auto on_sketch = [this](const char *icon, const QString &label, auto &&apply) {
            QAction *action = sketcher_bar_->addAction(sketch_icon(QString::fromLatin1(icon)), label);
            action->setToolTip(label);
            connect(action, &QAction::triggered, this, [this, apply] {
                if (NgSketcher *current = focused_sketcher(true); current != nullptr && current->active()) {
                    apply(*current);
                }
            });
        };
        // Groups of edits of the picked elements or of the whole sketch.
        struct Edit {
            const char *icon;
            const char *label;
            const char *what;
        };
        const auto group_of = [this](const char *icon, const QString &title, std::initializer_list<Edit> edits) {
            auto *button = new QToolButton(sketcher_bar_);
            button->setIcon(sketch_icon(QString::fromLatin1(icon)));
            button->setToolTip(title);
            button->setPopupMode(QToolButton::InstantPopup);
            auto *menu = new QMenu(button);
            for (const Edit &entry : edits) {
                QAction *action = menu->addAction(sketch_icon(QString::fromLatin1(entry.icon)),
                                                  QCoreApplication::translate("cadcat", entry.label));
                action->setIconVisibleInMenu(true);
                const QString what = QString::fromLatin1(entry.what);
                connect(action, &QAction::triggered, this, [this, what] {
                    if (NgSketcher *current = focused_sketcher(true); current != nullptr && current->active()) {
                        if (what == QLatin1String("parameters")) {
                            if (Doc *part = active_doc(); part != nullptr) {
                                edit_parameters(*part);
                            }
                        } else {
                            current->tidy(what);
                        }
                    }
                });
            }
            button->setMenu(menu);
            return sketcher_bar_->addWidget(button);
        };
        group_of("sk_convert", QCoreApplication::translate("cadcat", "Convert curves"),
                 {{"sk_lines_arcs", QT_TRANSLATE_NOOP("cadcat", "Replace with lines and arcs"), "lines_arcs"},
                  {"sk_convert", QT_TRANSLATE_NOOP("cadcat", "Convert to a curve"), "convert"},
                  {"sk_simplify", QT_TRANSLATE_NOOP("cadcat", "Simplify a spline"), "simplify"},
                  {"sk_equation", QT_TRANSLATE_NOOP("cadcat", "Curve from an equation"), "equation"}});
        group_of("sk_clean", QCoreApplication::translate("cadcat", "Repair the sketch"),
                 {{"sk_clean", QT_TRANSLATE_NOOP("cadcat", "Clean up"), "clean"},
                  {"sk_duplicates", QT_TRANSLATE_NOOP("cadcat", "Remove duplicates"), "duplicates"},
                  {"sk_join_ends", QT_TRANSLATE_NOOP("cadcat", "Join open ends"), "join_ends"},
                  {"sk_close_line", QT_TRANSLATE_NOOP("cadcat", "Close with a line"), "close_line"}});
        sketch_part_only_.append(group_of("sk_unlink", QCoreApplication::translate("cadcat", "Projection and parameters"),
                 {{"sk_unlink", QT_TRANSLATE_NOOP("cadcat", "Unlink the projected geometry"), "unlink"},
                  {"sk_link", QT_TRANSLATE_NOOP("cadcat", "Link the projection again"), "link"},
                  {"sk_boundary", QT_TRANSLATE_NOOP("cadcat", "Profile boundary"), "boundary"},
                  {"sk_parameters", QT_TRANSLATE_NOOP("cadcat", "Edit parameters"), "parameters"}}));
        on_sketch("sk_auto", QCoreApplication::translate("cadcat", "Constrain automatically"),
                  [](NgSketcher &sketcher) { sketcher.auto_constrain(); });
        on_sketch("sk_import", QCoreApplication::translate("cadcat", "Insert a DXF or SVG drawing"), [this](NgSketcher &sketcher) {
            sketcher.import_drawing(QFileDialog::getOpenFileName(this, QCoreApplication::translate("cadcat", "Insert a DXF or SVG drawing"),
                                                                 QString(), QStringLiteral("DXF, SVG (*.dxf *.svg)")));
        });

        sketcher_bar_->addSeparator();

        // The settings (MitCad's Settings panel): Construction, Snap to grid.
        const auto setting = [this](const char *icon, const QString &text, auto &&apply) {
            QAction *action = sketcher_bar_->addAction(sketch_icon(QString::fromLatin1(icon)), text);
            action->setToolTip(text);
            action->setCheckable(true);
            connect(action, &QAction::toggled, this, [this, apply](bool on) {
                if (NgSketcher *current = focused_sketcher(); current != nullptr) {
                    apply(*current, on);
                }
            });
        };
        setting("construction", QCoreApplication::translate("cadcat", "Construction element (new curves are auxiliary, dashed)"), [](NgSketcher &sketcher, bool on) { sketcher.set_construction(on); });
        sketch_construction_action_ = sketcher_bar_->actions().last();
        setting("grid", QCoreApplication::translate("cadcat", "Grid (shown, clicks snap to it)"), [](NgSketcher &sketcher, bool on) { sketcher.set_snap_to_grid(on); });
        sketch_snap_action_ = sketcher_bar_->actions().last();
        // Over a drawing sheet these have nothing to do, or what they make never reaches the print.
        for (QAction *action : {sketch_tool_actions_.value(id(T::Point)), sketch_tool_actions_.value(id(T::Axis)),
                                sketch_tool_actions_.value(id(T::Dimension)), sketch_snap_action_}) {
            sketch_part_only_.append(action);
        }
        sketcher_bar_->addSeparator();

        QAction *normal_view = sketcher_bar_->addAction(sketch_icon(QStringLiteral("sk_view")), QCoreApplication::translate("cadcat", "Sketch view"));
        normal_view->setToolTip(QCoreApplication::translate("cadcat", "Sketch view (look straight at the sketch plane)"));
        sketch_part_only_.append(normal_view);
        connect(normal_view, &QAction::triggered, this, [this] {
            if (Doc *current = active_doc(); current != nullptr && current->viewer != nullptr) {
                current->viewer->look_at_sketch();
            }
        });

        QAction *exit = sketcher_bar_->addAction(sketch_icon(QStringLiteral("exit_sketch")), QCoreApplication::translate("cadcat", "Exit sketch"));
        exit->setToolTip(QCoreApplication::translate("cadcat", "Finish Sketch"));
        sketch_part_only_.append(exit);
        connect(exit, &QAction::triggered, this, [this] {
            if (NgSketcher *current = focused_sketcher(); current != nullptr) {
                current->end();
            }
        });
    }
}

NgSketcher *NgShell::focused_sketcher(bool start) {
    if (const DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
        if (drawing->view_sketch == nullptr || (start && !drawing->view_sketch->open())) {
            return nullptr;
        }
        return drawing->view_sketch->sketcher();
    }
    Doc *doc = active_doc();
    return doc != nullptr ? doc->sketcher : nullptr;
}

void NgShell::start_sketch(Doc &doc, QString plane, QString existing) {
    close_extrude();
    doc.awaiting_plane = false;
    doc.viewer->set_plane_hover(false);
    doc.selected_plane.clear();
    // The sketch keeps its own history while it is open; the part gets it as one step when it is left.
    const int base = doc.sketcher->active() ? -1 : undo_depth_of(doc);
    if (!(existing.isEmpty() ? doc.sketcher->begin(plane) : doc.sketcher->resume(existing))) {
        return;
    }
    if (existing.isEmpty()) {
        add_to_active_set(doc);   // a Geometrical Set that is the work object takes the new sketch
        rebuild_tree(doc);
    }
    if (base >= 0) {
        doc.sketch_base = base;
        doc.sketch_floor = undo_depth_of(doc);
    }
    doc.sketcher->set_tool(NgSketcher::Tool::Select);   // a sketch opens for picking; drawing is chosen
    if (QAction *select = sketch_tool_actions_.value(static_cast<int>(NgSketcher::Tool::Select))) {
        select->setChecked(true);
    }
    build_sketcher_bar();
    for (QAction *action : sketch_constraint_actions_) {
        action->setEnabled(true);
    }
    {
        // The switches show what the sketch starts with (Tools > Options > Sketcher).
        const NgSketcherSettings start = NgSketcherSettings::load();
        if (sketch_construction_action_ != nullptr) {
            sketch_construction_action_->setChecked(start.construction);
        }
        if (sketch_snap_action_ != nullptr) {
            sketch_snap_action_->setChecked(start.snap_to_grid);
        }
        // The sketch's drop-down menus show their icons (the other menus of the program show none).
        for (const QToolButton *button : sketcher_bar_->findChildren<QToolButton *>()) {
            for (QAction *action : button->menu() != nullptr ? button->menu()->actions() : QList<QAction *>()) {
                action->setIconVisibleInMenu(true);
            }
        }
    }
    sketcher_bar_->show();
    QTimer::singleShot(0, this, [this] { update_part_bar(); });   // the other bars go away once the sketch is on
    copy_action_->setEnabled(true);
    paste_action_->setEnabled(true);
    if (sketch_escape_ == nullptr) {
        sketch_escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] {
            if (NgSketcher *current = focused_sketcher(); current != nullptr) {
                current->escape();
            }
        });
    }
    sketch_escape_->setEnabled(true);

    doc.sketcher->set_tool(NgSketcher::Tool::Select);   // a sketch opens for picking; the drawing tool is chosen
    for (QAction *action : sketcher_bar_->actions()) {
        if (action->isCheckable()) {
            action->setChecked(action->text() == QCoreApplication::translate("cadcat", "Select"));
        }
    }
    hint_->setText(QCoreApplication::translate("cadcat", "Sketch: pick elements, or choose a tool to draw (Esc leaves)"));
}

void NgShell::leave_sketch(Doc &doc) {
    if (sketcher_bar_ != nullptr) {
        sketcher_bar_->hide();
    }
    QTimer::singleShot(0, this, [this] { update_part_bar(); });   // and come back when it is left
    if (sketch_escape_ != nullptr) {
        sketch_escape_->setEnabled(false);
    }
    for (QAction *action : sketch_constraint_actions_) {
        action->setEnabled(false);
    }
    doc.viewer->set_direction(NgViewer::Direction::Iso);   // back from looking at the plane
    // All that was done in the sketch is one step of the part's history.
    if (doc.sketch_base >= 0 && undo_depth_of(doc) > doc.sketch_base + 1) {
        try {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")},
                                                           {QStringLiteral("depth"), doc.sketch_base},
                                                           {QStringLiteral("label"), QStringLiteral("Sketch")}}).toStdString());
        } catch (const KernelError &) {
        }
    }
    doc.sketch_base = doc.sketch_floor = -1;
    refresh_document(doc, false);
    activate_workbench(&doc);
    hint_->setText(QCoreApplication::translate("cadcat", "Sketch left"));
}

namespace {

enum class PasteKind { None, History, Result, Link };

// The classic Paste Special window: the way a copied body comes in.
PasteKind ask_paste_special(QWidget *parent) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("paste_special"));
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Paste Special"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *list = new QListWidget;
    list->addItem(QCoreApplication::translate("cadcat", "As specified in Part document"));
    list->addItem(QCoreApplication::translate("cadcat", "As Result With Link"));
    list->addItem(QCoreApplication::translate("cadcat", "As Result"));
    list->setCurrentRow(2);
    layout->addWidget(list);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted) {
        return PasteKind::None;
    }
    return list->currentRow() == 0 ? PasteKind::History : list->currentRow() == 1 ? PasteKind::Link : PasteKind::Result;
}

// The body's row in the tree by its uid.
QStandardItem *find_body_item(QStandardItem *from, const QString &uid) {
    for (int row = 0; row < from->rowCount(); ++row) {
        QStandardItem *child = from->child(row);
        const QString kind = child->data(KindRole).toString();
        if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && child->data(UidRole).toString() == uid) {
            return child;
        }
        if (QStandardItem *found = find_body_item(child, uid)) {
            return found;
        }
    }
    return nullptr;
}

// What makes a body: its features (a sketch under a Pad too) and the bodies it takes in as tools.
void collect_body_features(const QStandardItem *item, QStringList &uids) {
    for (int row = 0; row < item->rowCount(); ++row) {
        const QStandardItem *child = item->child(row);
        const QString kind = child->data(KindRole).toString();
        const QString uid = child->data(UidRole).toString();
        if (kind == QLatin1String("feature") && feature_number(uid) > 0) {
            uids.append(uid);
        }
        if (kind == QLatin1String("feature") || kind == QLatin1String("body")) {
            collect_body_features(child, uids);
        }
    }
}

} // namespace

void NgShell::copy_body(Doc &doc, const QString &uid) {
    QStandardItem *item = uid.isEmpty() ? nullptr : find_body_item(doc.tree_model->invisibleRootItem(), uid);
    if (item == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: pick a body in the tree first"));
        return;
    }
    QStringList uids;
    collect_body_features(item, uids);
    NgBodySnapshot snapshot;
    try {
        snapshot = snapshot_body(*doc.document, uid, uids);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    if (snapshot.empty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: this body holds nothing yet"));
        return;
    }
    body_clip_ = snapshot;
    body_clip_kind_ = QStringLiteral("body");
    body_clip_source_ = doc.document.get();
    body_clip_product_ = doc.context != nullptr ? &doc : nullptr;   // copied while the part is edited in an assembly: the assembly places it
    body_clip_component_ = doc.context_component;
    body_clip_names_ = doc.context != nullptr ? doc.context_names : QStringList();
    body_clip_file_ = QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath();
    hint_->setText(QCoreApplication::translate("cadcat", "%1 copied: Paste at the top of a part, or Paste Special").arg(item->text()));
}

NgDocument *NgShell::source_for(const QString &path, std::unique_ptr<NgDocument> &holder) {
    const QString wanted = QFileInfo(path).absoluteFilePath();
    if (NgDocument *open = open_document_at(wanted)) {
        return open;   // the window's own part (or one waiting in it), with what is not saved yet
    }
    try {
        holder = NgDocument::open(path.toStdString());
        return holder.get();
    } catch (const KernelError &) {
        return nullptr;
    }
}

QString NgShell::link_state(Doc &doc, const Doc::ExtLink &link) {
    // Out of date is known while the source stands open in a window; a closed source is read at Synchronize. A link
    // whose file or reference is gone is broken (Desk finds it again); one made by Replace waits for its Synchronize.
    const QString status = link_status(doc, link);
    if (status == QLatin1String("Document not found") || status == QLatin1String("Reference not found")) {
        return QStringLiteral("extbroken");
    }
    if (status == QLatin1String("Not synchronized") || link.stamp.isEmpty()) {
        return QStringLiteral("extstale");
    }
    return QStringLiteral("extlink");
}

bool NgShell::synchronize_link(Doc &doc, int at) {
    const Doc::ExtLink link = doc.ext_links.at(at);
    std::unique_ptr<NgDocument> holder;
    NgDocument *source = source_for(link.path, holder);
    if (source == nullptr) {
        report_error(QCoreApplication::translate("cadcat", "Synchronize: %1 cannot be found - File > Desk... can point the link at the file").arg(link.path));
        return false;
    }
    const bool body = link.kind == QLatin1String("body");
    std::array<double, 16> sync_where = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::array<double, 16> *sync_place = nullptr;
    if (!link.component.isEmpty() && doc.context != nullptr) {
        sync_where = placement_between_files(doc, link.path, NgPartRef{link.component.toStdString(), "", to_std(body_names_of(*source))});
        sync_place = &sync_where;
    }
    const NgPasteResult result = body ? update_linked_body(*doc.document, *source, link.uid, link.ref)
                                 : link.kind == QLatin1String("sketch") ? update_linked_sketch(*doc.document, *source, link.uid, link.ref)
                                                                        : update_linked_datum(*doc.document, *source, link.uid, link.ref, sync_place);
    if (!result.error.isEmpty() || result.features.isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "Synchronize: ") + (result.error.isEmpty() ? QCoreApplication::translate("cadcat", "the reference is gone") : result.error));
        return false;
    }
    if (body && !link.component.isEmpty() && doc.context != nullptr) {
        // A solid that came out of the assembly lies where the assembly has it, also after it was brought up to date: the
        // step that placed it is set anew, or made when the copy stood at its own origin so far.
        move_to_placement(*doc.document, result.body_uid,
                          placement_between_files(doc, link.path, NgPartRef{link.component.toStdString(), "", to_std(body_names_of(*source))}));
    }
    doc.ext_links[at].stamp = reference_stamp(*source, link.ref, link.kind);
    doc.ext_links[at].uid = result.features.first();   // a solid comes in again under a feature of its own
    if (result.features.first() != link.uid) {
        // A surface of a Geometrical Set keeps its place in it.
        QJsonObject sets = geo_sets(doc);
        QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
        bool swapped = false;
        for (int i = 0; i < list.size(); ++i) {
            QJsonObject set = list.at(i).toObject();
            QJsonArray members = set.value(QStringLiteral("members")).toArray();
            for (int k = 0; k < members.size(); ++k) {
                if (members.at(k).toString() == link.uid) {
                    members[k] = result.features.first();
                    swapped = true;
                }
            }
            set.insert(QStringLiteral("members"), members);
            list[i] = set;
        }
        if (swapped) {
            sets.insert(QStringLiteral("sets"), list);
            try {
                write_geo_sets(doc, sets);
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
        }
    }
    return true;
}

void NgShell::auto_synchronize(Doc &doc) {
    // A link made automatic follows its source by itself: when the window comes forward and when the source is saved.
    bool any = false;
    for (int at = 0; at < doc.ext_links.size(); ++at) {
        if (doc.ext_links.at(at).automatic && link_state(doc, doc.ext_links.at(at)) == QLatin1String("extstale")) {
            any = synchronize_link(doc, at) || any;
        }
    }
    if (any) {
        refresh_document(doc, false);
        hint_->setText(QCoreApplication::translate("cadcat", "Automatic links synchronized"));
    }
}

void NgShell::synchronize_all(Doc &doc) {
    int done = 0;
    for (int at = 0; at < doc.ext_links.size(); ++at) {
        done += synchronize_link(doc, at) ? 1 : 0;
    }
    refresh_document(doc, false);
    activate_workbench(&doc);
    hint_->setText(QCoreApplication::translate("cadcat", "%1 of %2 external references synchronized").arg(done).arg(doc.ext_links.size()));
}

void NgShell::copy_component(Doc &product, const QString &component, const QString &name, const QString &link) {
    QString file = link;
    if (QDir::isRelativePath(file) && !product.document->path().empty()) {
        file = QFileInfo(QString::fromStdString(product.document->path())).dir().filePath(file);
    }
    const QString wanted = QFileInfo(file).absoluteFilePath();
    std::unique_ptr<NgDocument> holder;
    NgDocument *source = source_for(wanted, holder);
    if (source == nullptr) {
        report_error(QCoreApplication::translate("cadcat", "Copy: %1 cannot be opened").arg(wanted));
        return;
    }
    NgBodySnapshot snapshot;
    try {
        QStringList uids;
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(source->query(R"({"query":"timeline"})"))).object();
        for (const QJsonValue &row : timeline.value(QStringLiteral("features")).toArray()) {
            uids.append(row.toObject().value(QStringLiteral("uid")).toString());
        }
        snapshot = snapshot_body(*source, QString(), uids);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    if (snapshot.empty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: %1 holds nothing").arg(name));
        return;
    }
    body_clip_ = snapshot;
    body_clip_kind_ = QStringLiteral("part");
    body_clip_source_ = nullptr;
    body_clip_path_ = wanted;
    body_clip_component_ = component;
    body_clip_names_ = body_names_of(*source);
    body_clip_file_ = wanted;
    body_clip_product_ = window_doc_of(product);   // the window the assembly is in (shown or parked behind a part)
    hint_->setText(QCoreApplication::translate("cadcat", "%1 copied from %2: it is pasted where the assembly has it").arg(name, product.base_name));
}

void NgShell::paste_part_clip(Doc &doc, bool history, bool link) {
    std::unique_ptr<NgDocument> holder;
    NgDocument *source = source_for(body_clip_path_, holder);
    if (source == nullptr) {
        report_error(QCoreApplication::translate("cadcat", "Paste: %1 cannot be opened").arg(body_clip_path_));
        return;
    }
    if (link && source->path().empty()) {
        report_error(QCoreApplication::translate("cadcat", "Paste Special: With Link points at a file - the part has none"));
        return;
    }
    if (link) {
        const QString back = circle_through(QString::fromStdString(doc.document->path()), QString::fromStdString(source->path()));
        if (!back.isEmpty()) {
            report_error(QCoreApplication::translate("cadcat", "Paste Special: With Link would close a circle - %1 already points at %2 (links go one way)")
                             .arg(QFileInfo(back).fileName(), QFileInfo(QString::fromStdString(doc.document->path())).fileName()));
            return;
        }
    }
    // The assembly's placement wins over the part's own coordinates: what comes in lies where the product has it, seen from
    // the frame of the part it goes into (only while that part is edited in the same product).
    std::array<double, 16> where = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool placed_by_product = false;
    for (Doc *open : docs_) {
        if (open == body_clip_product_ && open == &doc && doc.context != nullptr) {
            where = placement_between_files(doc, body_clip_path_, NgPartRef{body_clip_component_.toStdString(), "", to_std(body_clip_names_)});
            placed_by_product = true;
        }
    }
    const QStringList before = body_uids_in(*doc.document);
    NgPasteResult result;
    QVector<QPair<QString, QString>> made;   // the new feature of each solid brought in, and the body of the source it stands for
    if (history) {
        result = paste_with_history(*doc.document, body_clip_, true);
    } else {
        int steps = 0;
        for (const QString &uid : body_uids_in(*source)) {
            const NgPasteResult one = paste_as_result_from(*doc.document, *source, uid);
            if (!one.error.isEmpty()) {
                result.error = one.error;
                for (int i = 0; i < steps; ++i) {
                    try {
                        doc.document->command(R"({"cmd":"undo"})");
                    } catch (const KernelError &) {
                        break;
                    }
                }
                break;
            }
            ++steps;
            made.append({one.features.value(0), uid});
        }
    }
    if (!result.error.isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "Paste: ") + result.error);
        refresh_document(doc, false);
        return;
    }
    QStringList fresh;
    for (const QString &uid : body_uids_in(*doc.document)) {
        if (!before.contains(uid)) {
            fresh.append(uid);
        }
    }
    const NgPasteResult moved = place_bodies(*doc.document, fresh, where);
    if (!moved.error.isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "Paste: the copy could not be placed: ") + moved.error);
    }
    if (link) {
        for (const auto &one : made) {
            Doc::ExtLink entry;
            entry.uid = one.first;
            entry.path = QFileInfo(QString::fromStdString(source->path())).absoluteFilePath();
            entry.kind = QStringLiteral("body");
            entry.ref = one.second;
            entry.stamp = reference_stamp(*source, entry.ref, entry.kind);
            entry.component = placed_by_product ? body_clip_component_ : QString();
            entry.automatic = QSettings().value(QStringLiteral("links/automatic"), false).toBool();
            doc.ext_links.append(entry);
        }
    }
    refresh_document(doc, false);
    activate_workbench(&doc);
    hint_->setText(placed_by_product ? QCoreApplication::translate("cadcat", "Pasted where the assembly has it")
                                     : QCoreApplication::translate("cadcat", "Pasted at its own origin (the assembly places it only while this part is edited in it)"));
}

void NgShell::copy_element(Doc &doc, const QString &uid) {
    if (uid.isEmpty() || feature_number(uid) == 0) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: pick an element in the tree first"));
        return;
    }
    NgBodySnapshot snapshot;
    try {
        snapshot = snapshot_elements(*doc.document, QStringList{uid});
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    if (snapshot.empty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: this element cannot be copied"));
        return;
    }
    body_clip_ = snapshot;
    body_clip_kind_ = QStringLiteral("element");
    body_clip_source_ = doc.document.get();
    body_clip_product_ = doc.context != nullptr ? &doc : nullptr;   // copied while the part is edited in an assembly: the assembly places it
    body_clip_component_ = doc.context_component;
    body_clip_names_ = doc.context != nullptr ? doc.context_names : QStringList();
    body_clip_file_ = QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath();
    hint_->setText(QCoreApplication::translate("cadcat", "Element copied: Paste into a Geometry Folder, or Paste Special"));
}

// The elements of a many-row selection that `at` belongs to (any such selection when `at` is invalid): what Copy takes
// and what Move to Geometrical Set moves. Planes, axes, points, curves, sketches, surfaces and the members of selected
// sets; a body's own features (a Pad) are not elements. Empty: act on the one row.
QStringList NgShell::selected_elements(Doc &doc, const QModelIndex &at, bool with_sets, int *left_out) {
    if (left_out != nullptr) {
        *left_out = 0;
    }
    if (doc.tree == nullptr || doc.document->is_product()) {
        return {};
    }
    const QModelIndexList rows = doc.tree->selected_indexes();
    if (rows.size() < 2 || (at.isValid() && !rows.contains(at))) {
        return {};
    }
    const QJsonArray sets = geo_sets(doc).value(QStringLiteral("sets")).toArray();
    QStringList members;
    for (const QJsonValue &set : sets) {
        for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
            members << member.toString();
        }
    }
    QStringList elements;
    for (const QModelIndex &row : rows) {
        const QString kind = row.data(KindRole).toString();
        const QString uid = row.data(UidRole).toString();
        if (kind == QLatin1String("geoset")) {
            if (!with_sets) {
                continue;
            }
            for (const QJsonValue &set : sets) {
                if (QStringLiteral("geoset:") + set.toObject().value(QStringLiteral("id")).toString() == uid) {
                    for (const QJsonValue &member : set.toObject().value(QStringLiteral("members")).toArray()) {
                        elements << member.toString();
                    }
                }
            }
            continue;
        }
        bool element = false;
        if (kind == QLatin1String("feature") && feature_number(uid) > 0) {
            element = members.contains(uid);
            try {
                const QString type = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                         QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData()))).object()
                                         .value(QStringLiteral("type")).toString();
                element = element || is_wire_element(type) || type == QLatin1String("sketch");
            } catch (const KernelError &) {
            }
        }
        if (element) {
            elements << uid;
        } else if (left_out != nullptr) {
            ++*left_out;
        }
    }
    elements.removeDuplicates();
    return elements;
}

bool NgShell::copy_selection(Doc &doc, const QModelIndex &at) {
    int left_out = 0;
    const QStringList elements = selected_elements(doc, at, true, &left_out);
    if (elements.isEmpty()) {
        return false;
    }
    NgBodySnapshot snapshot;
    try {
        snapshot = snapshot_elements(*doc.document, elements);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return true;
    }
    if (snapshot.empty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: these elements cannot be copied"));
        return true;
    }
    body_clip_ = snapshot;
    body_clip_kind_ = QStringLiteral("element");
    body_clip_source_ = doc.document.get();
    body_clip_product_ = doc.context != nullptr ? &doc : nullptr;
    body_clip_component_ = doc.context_component;
    body_clip_names_ = doc.context != nullptr ? doc.context_names : QStringList();
    body_clip_file_ = QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath();
    log_line(QStringLiteral("copy %1 selected elements").arg(snapshot.features.size()));
    hint_->setText(left_out > 0 ? QCoreApplication::translate("cadcat", "%1 element(s) copied; %2 selected row(s) are no elements and stay out").arg(snapshot.features.size()).arg(left_out)
                                : QCoreApplication::translate("cadcat", "%1 element(s) copied: Paste into a Geometry Folder, or Paste Special").arg(snapshot.features.size()));
    return true;
}

// Moves elements into the set `target` ("" takes them out of the sets), as one Undo step.
void NgShell::move_to_set(Doc &doc, const QStringList &uids, const QString &target) {
    QJsonObject sets = geo_sets(doc);
    QJsonArray lists = sets.value(QStringLiteral("sets")).toArray();
    QStringList ordered = uids;
    std::sort(ordered.begin(), ordered.end(), [](const QString &a, const QString &b) { return feature_number(a) < feature_number(b); });
    for (int i = 0; i < lists.size(); ++i) {
        QJsonObject set = lists.at(i).toObject();
        const bool into = set.value(QStringLiteral("id")).toString() == target;
        QJsonArray members;
        QStringList coming = ordered;
        for (const QJsonValue &member : set.value(QStringLiteral("members")).toArray()) {
            if (into) {
                coming.removeAll(member.toString());   // already there: it keeps its place
                members.append(member);
            } else if (!ordered.contains(member.toString())) {
                members.append(member);
            }
        }
        if (into) {
            for (const QString &uid : coming) {
                members.append(uid);
            }
        }
        set.insert(QStringLiteral("members"), members);
        lists[i] = set;
    }
    sets.insert(QStringLiteral("sets"), lists);
    try {
        write_geo_sets(doc, sets);
        refresh_document(doc, false);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::copy_set(Doc &doc, const QString &set_id) {
    QStringList uids;
    QString name;
    for (const QJsonValue &value : geo_sets(doc).value(QStringLiteral("sets")).toArray()) {
        if (value.toObject().value(QStringLiteral("id")).toString() == set_id) {
            name = value.toObject().value(QStringLiteral("name")).toString();
            for (const QJsonValue &member : value.toObject().value(QStringLiteral("members")).toArray()) {
                uids.append(member.toString());
            }
        }
    }
    NgBodySnapshot snapshot;
    try {
        snapshot = snapshot_elements(*doc.document, uids);
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    if (snapshot.empty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Copy: this Geometry Folder holds nothing yet"));
        return;
    }
    body_clip_ = snapshot;
    body_clip_kind_ = QStringLiteral("set");
    body_clip_source_ = doc.document.get();
    body_clip_product_ = doc.context != nullptr ? &doc : nullptr;   // copied while the part is edited in an assembly: the assembly places it
    body_clip_component_ = doc.context_component;
    body_clip_names_ = doc.context != nullptr ? doc.context_names : QStringList();
    body_clip_file_ = QFileInfo(QString::fromStdString(doc.document->path())).absoluteFilePath();
    hint_->setText(QCoreApplication::translate("cadcat", "%1 copied: Paste into a Geometry Folder, or Paste Special").arg(name));
}

QString NgShell::link_context_element(Doc &doc, const QString &context_uid, QString &why) {
    const QStringList parts = context_uid.mid(4).split(QLatin1Char('|'));
    const QString file = parts.value(0);
    const QString uid = parts.value(1);
    if (doc.context == nullptr || file.isEmpty() || uid.isEmpty()) {
        why = QCoreApplication::translate("cadcat", "the element is not of a part of this assembly");
        return QString();
    }
    if (uid.startsWith(QLatin1String("datum:"))) {
        why = QCoreApplication::translate("cadcat", "the origin planes of another part cannot be linked yet: make a plane on them in that part");
        return QString();
    }
    NgDocument *source = read_part(file);
    if (source == nullptr) {
        why = QCoreApplication::translate("cadcat", "%1 cannot be read").arg(QFileInfo(file).fileName());
        return QString();
    }
    NgBodySnapshot snapshot;
    try {
        snapshot = snapshot_elements(*source, QStringList{uid});
    } catch (const KernelError &error) {
        why = QString::fromStdString(error.what());
        return QString();
    }
    if (snapshot.empty()) {
        why = QCoreApplication::translate("cadcat", "this element cannot be copied");
        return QString();
    }
    // Paste Special > As Result With Link does it all (the copy where the assembly has it, its link, External References at
    // the top of the part): the clipboard is lent for it and given back.
    const NgBodySnapshot kept_clip = body_clip_;
    const QString kept_kind = body_clip_kind_, kept_file = body_clip_file_, kept_component = body_clip_component_, kept_path = body_clip_path_;
    const QStringList kept_names = body_clip_names_;
    Doc *const kept_product = body_clip_product_;
    const void *const kept_source = body_clip_source_;
    body_clip_ = snapshot;
    body_clip_kind_ = QStringLiteral("element");
    body_clip_source_ = source;
    body_clip_product_ = &doc;
    body_clip_component_ = QStringLiteral("linked");   // the placement is found by the file; this only says the assembly places it
    body_clip_names_ = body_names_of(*source);
    body_clip_file_ = file;
    const QStringList before = [&doc] {
        QStringList uids;
        for (const QJsonValue &row : QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                         .object().value(QStringLiteral("features")).toArray()) {
            uids << row.toObject().value(QStringLiteral("uid")).toString();
        }
        return uids;
    }();
    paste_body(doc, QStringLiteral("root"), QString(), true, static_cast<int>(PasteKind::Link));
    body_clip_ = kept_clip;
    body_clip_kind_ = kept_kind;
    body_clip_file_ = kept_file;
    body_clip_component_ = kept_component;
    body_clip_path_ = kept_path;
    body_clip_names_ = kept_names;
    body_clip_product_ = kept_product;
    body_clip_source_ = kept_source;
    for (const QJsonValue &row : QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})")))
                                     .object().value(QStringLiteral("features")).toArray()) {
        const QString made = row.toObject().value(QStringLiteral("uid")).toString();
        if (!before.contains(made)) {
            return made;
        }
    }
    why = QCoreApplication::translate("cadcat", "the element could not be linked into this part");
    return QString();
}

void NgShell::paste_body(Doc &doc, const QString &target_kind, const QString &target_uid, bool special, int forced_choice) {
    if (doc.document->is_product()) {
        return;
    }
    if (body_clip_.empty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Paste: nothing copied (pick a body or an element, then Copy)"));
        return;
    }
    const bool elements = body_clip_kind_ == QLatin1String("element") || body_clip_kind_ == QLatin1String("set");   // planes, points, a whole set: they live in a Geometrical Set
    bool history = true;   // a plain Paste brings the history: made again, its features renamed
    bool link = false;     // With Link: the copy follows its source
    if (special) {
        const PasteKind choice = forced_choice >= 0 ? static_cast<PasteKind>(forced_choice) : ask_paste_special(this);   // (a forced choice: the diagnostics)
        if (choice == PasteKind::None) {
            return;
        }
        history = choice == PasteKind::History;
        link = choice == PasteKind::Link;
    } else if (elements ? (target_kind == QLatin1String("body") || target_kind == QLatin1String("part_body"))
                        : target_kind != QLatin1String("root")) {
        // Classic CAD: a plain Paste has its place - bodies at the top of the part, elements in a Geometrical Set or at the
        // top (a set of their own); anywhere else only Paste Special may put something in.
        QMessageBox::critical(this, QCoreApplication::translate("cadcat", "Error Pasting Data"),
                              elements ? QCoreApplication::translate("cadcat", "Paste is forbidden : Pasting an ordered geometry folder under a mechanical body is forbidden.")
                                       : QCoreApplication::translate("cadcat", "Paste is forbidden : Pasting a body below the part is forbidden. Use Paste Special."));
        return;
    }
    if (body_clip_kind_ == QLatin1String("part")) {
        paste_part_clip(doc, history, link);   // a whole part out of an assembly, placed as the assembly places it
        return;
    }
    const bool same_part = body_clip_source_ == doc.document.get();
    // The assembly's placement wins over the part's own coordinates: what was copied while its part was edited in a product
    // goes into a part edited in the same product where the product has it (the classic way), seen from the frame of the target.
    std::array<double, 16> where = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool placed_by_product = false;
    if (!same_part && body_clip_product_ == &doc && doc.context != nullptr && !body_clip_component_.isEmpty()) {
        for (Doc *open : docs_) {
            if (open == body_clip_product_) {
                where = placement_between_files(doc, body_clip_file_, NgPartRef{body_clip_component_.toStdString(), "", to_std(body_clip_names_)});
                placed_by_product = true;
            }
        }
    }
    const std::array<double, 16> *place = placed_by_product ? &where : nullptr;
    NgDocument *source = nullptr;   // the part the clip was copied from, while it is open (shown, parked behind a part or waiting)
    for (Doc *open : docs_) {
        if (open->document.get() == body_clip_source_) {
            source = open->document.get();
        }
        if (open->context != nullptr && open->context->document.get() == body_clip_source_) {
            source = open->context->document.get();
        }
        for (auto &waiting : open->parts) {
            if (waiting.second.document.get() == body_clip_source_) {
                source = waiting.second.document.get();
            }
        }
    }
    for (auto &read : read_cache_) {   // a part of the assembly read on the side (an element of it projected into a sketch)
        if (source == nullptr && read.second.second.get() == body_clip_source_) {
            source = read.second.second.get();
        }
    }
    if (elements && history && place != nullptr && source != nullptr) {
        // A plane, axis, point or sketch that is to lie where the assembly has it cannot keep a definition that leans on this part's
        // own planes: it comes fixed in place, as a result (the placement of the assembly wins over the part's own coordinates).
        history = false;
    }
    if (!history && source == nullptr) {
        report_error(QCoreApplication::translate("cadcat", "Paste Special: As Result needs the window the copy was made in (it was closed)"));
        return;
    }
    // With Link into another part is the classic external reference: the copy stands there as a dead solid or element that knows
    // its source file, and is brought up to date by hand (Synchronize). The source has to be a saved file.
    const bool external = link && !same_part;
    if (external && source->path().empty()) {
        report_error(QCoreApplication::translate("cadcat", "Paste Special: With Link points at a file - save the part the copy was made in first"));
        return;
    }
    if (external) {
        // Parts may be pasted between the files of an assembly, but the links go one way.
        const QString back = circle_through(QString::fromStdString(doc.document->path()), QString::fromStdString(source->path()));
        if (!back.isEmpty()) {
            report_error(QCoreApplication::translate("cadcat", "Paste Special: With Link would close a circle - %1 already points at %2 (links go one way)")
                             .arg(QFileInfo(back).fileName(), QFileInfo(QString::fromStdString(doc.document->path())).fileName()));
            return;
        }
    }
    NgPasteResult result;
    const QStringList bodies_before = body_uids_in(*doc.document);
    // One paste is one step of Undo, however many commands it takes.
    const auto undo_depth = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
    };
    const int depth_before = undo_depth();
    QVector<Doc::ExtLink> fresh_links;   // the external references the paste makes (elements; a body's is made below)
    if (external) {
        if (elements) {
            int made = 0;
            for (const auto &feature : body_clip_.features) {
                const NgPasteResult one = paste_element_as_result(*doc.document, *source, feature.first, false, place);
                if (!one.error.isEmpty()) {
                    result.error = one.error;
                    for (int i = 0; i < made; ++i) {
                        try {
                            doc.document->command(R"({"cmd":"undo"})");
                        } catch (const KernelError &) {
                            break;
                        }
                    }
                    result.features.clear();
                    fresh_links.clear();
                    break;
                }
                made += int(one.features.size());
                result.features.append(one.features);
                const QStringList surfaces = bodies_of_feature(*source, feature.first);
                if (!surfaces.isEmpty()) {
                    for (int k = 0; k < surfaces.size() && k < one.features.size(); ++k) {
                        Doc::ExtLink surface_link;
                        surface_link.uid = one.features.at(k);
                        surface_link.path = QFileInfo(QString::fromStdString(source->path())).absoluteFilePath();
                        surface_link.kind = QStringLiteral("body");
                        surface_link.ref = surfaces.at(k);
                        surface_link.stamp = reference_stamp(*source, surface_link.ref, surface_link.kind);
                        surface_link.component = placed_by_product ? body_clip_component_ : QString();
                        fresh_links.append(surface_link);
                    }
                    continue;
                }
                const bool is_sketch = feature.second.value(QStringLiteral("type")).toString() == QLatin1String("sketch");
                Doc::ExtLink made_link;
                made_link.uid = is_sketch ? one.features.last() : one.features.first();   // (a sketch's plane comes before it)
                made_link.path = QFileInfo(QString::fromStdString(source->path())).absoluteFilePath();
                made_link.kind = is_sketch ? QStringLiteral("sketch") : QStringLiteral("datum");
                made_link.ref = feature.first;
                made_link.stamp = reference_stamp(*source, made_link.ref, made_link.kind);
                made_link.component = placed_by_product ? body_clip_component_ : QString();
                fresh_links.append(made_link);
            }
        } else {
            result = paste_as_result_from(*doc.document, *source, body_clip_.body_uid);
        }
    } else if (elements && link) {
        // Each element is made again standing on its source, so it moves when the source does.
        int made = 0;
        for (const auto &feature : body_clip_.features) {
            const NgPasteResult one = paste_datum_linked(*doc.document, feature.first);
            if (!one.error.isEmpty()) {
                result.error = one.error;
                for (int i = 0; i < made; ++i) {
                    try {
                        doc.document->command(R"({"cmd":"undo"})");
                    } catch (const KernelError &) {
                        break;
                    }
                }
                result.features.clear();
                break;
            }
            ++made;
            result.features.append(one.features);
        }
    } else if (link) {
        result = paste_body_linked(*doc.document, body_clip_.body_uid);
    } else if (elements && !history) {
        // Each element is made again fixed in place. A member that is no plane, axis or point stops the paste.
        int made = 0;
        for (const auto &feature : body_clip_.features) {
            const NgPasteResult one = paste_element_as_result(*doc.document, *source, feature.first, same_part, place);
            if (!one.error.isEmpty()) {
                result.error = one.error;
                for (int i = 0; i < made; ++i) {
                    try {
                        doc.document->command(R"({"cmd":"undo"})");
                    } catch (const KernelError &) {
                        break;
                    }
                }
                result.features.clear();
                break;
            }
            made += int(one.features.size());
            result.features.append(one.features);
        }
    } else if (history) {
        result = paste_with_history(*doc.document, body_clip_, !same_part);
    } else {
        result = paste_as_result_from(*doc.document, *source, body_clip_.body_uid);   // a dead solid, in this part or another
    }
    if (!result.error.isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "Paste: ") + result.error);
        refresh_document(doc, false);
        return;
    }
    if (!elements && placed_by_product) {
        QStringList fresh_bodies;
        for (const QString &uid : body_uids_in(*doc.document)) {
            if (!bodies_before.contains(uid)) {
                fresh_bodies.append(uid);
            }
        }
        const NgPasteResult moved = place_bodies(*doc.document, fresh_bodies, where);   // where the assembly has it
        if (!moved.error.isEmpty()) {
            report_error(QCoreApplication::translate("cadcat", "Paste: the copy could not be placed: ") + moved.error);
        }
    }
    if (elements && !history && !link) {
        for (const QString &uid : result.features) {
            doc.dead_elements.append(uid);
        }
    }
    if (link && !external) {
        for (const QString &uid : result.features) {
            doc.linked_elements.append(uid);   // the tree draws them with the blue arrow
        }
    }
    if (external && elements) {
        for (Doc::ExtLink &fresh : fresh_links) {
            fresh.automatic = QSettings().value(QStringLiteral("links/automatic"), false).toBool();
        }
        doc.ext_links += fresh_links;
        // External References stand at the top of the part: they depend on nothing in it, and the timeline lets a feature
        // use only what comes before it, so a sketch made before the paste can project them too (in V5 the order of
        // geometrical sets does not matter, the links do).
        int index = 0;
        for (const QString &uid : std::as_const(result.features)) {
            try {
                doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("reorder_feature")},
                                                                {QStringLiteral("uid"), uid}, {QStringLiteral("index"), index}})
                                          .toJson(QJsonDocument::Compact).toStdString());
                ++index;
            } catch (const KernelError &) {
                // Left where it was made: usable by what comes after it.
            }
        }
    } else if (external) {
        Doc::ExtLink made;
        made.uid = result.features.first();
        made.path = QFileInfo(QString::fromStdString(source->path())).absoluteFilePath();
        made.kind = QStringLiteral("body");
        made.ref = body_clip_.body_uid;
        made.stamp = reference_stamp(*source, made.ref, made.kind);
        made.component = placed_by_product ? body_clip_component_ : QString();
        made.automatic = QSettings().value(QStringLiteral("links/automatic"), false).toBool();
        doc.ext_links.append(made);
    }
    // A sketch the copy used goes out of the picture, as after a Pad.
    // (The planes it stands on come first among the new features.)
    const int brought_along = history ? int(result.features.size()) - int(body_clip_.features.size()) : 0;
    for (int i = 0; history && !elements && brought_along >= 0 && i < body_clip_.features.size(); ++i) {
        if (body_clip_.features.at(i).second.value(QStringLiteral("type")).toString() == QLatin1String("sketch")) {
            try {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                               {QStringLiteral("uid"), result.features.at(brought_along + i)},
                                                               {QStringLiteral("visible"), false}}).toStdString());
            } catch (const KernelError &) {
            }
        }
    }
    // Every element stands in its folder: what came with a body (the planes it was modelled on) and what was copied as
    // elements go into a Geometrical Set - the one the paste was aimed at, else a set of its own.
    const QStringList members = elements ? result.features : result.planes;
    if (!members.isEmpty()) {
        QJsonObject sets = geo_sets(doc);
        QJsonArray list = sets.value(QStringLiteral("sets")).toArray();
        QString target_set;
        if (elements) {
            if (target_kind == QLatin1String("geoset")) {
                target_set = target_uid.mid(QStringLiteral("geoset:").size());
            } else if (target_kind == QLatin1String("feature")) {
                for (const QJsonValue &value : list) {
                    for (const QJsonValue &member : value.toObject().value(QStringLiteral("members")).toArray()) {
                        if (member.toString() == target_uid) {
                            target_set = value.toObject().value(QStringLiteral("id")).toString();
                        }
                    }
                }
            }
        }
        if (external && target_set.isEmpty()) {
            for (const QJsonValue &value : list) {
                if (value.toObject().value(QStringLiteral("name")).toString() == QLatin1String("External References")) {
                    target_set = value.toObject().value(QStringLiteral("id")).toString();
                }
            }
        }
        bool placed = false;
        for (int i = 0; i < list.size() && !target_set.isEmpty(); ++i) {
            QJsonObject set = list.at(i).toObject();
            if (set.value(QStringLiteral("id")).toString() == target_set) {
                QJsonArray joined = set.value(QStringLiteral("members")).toArray();
                for (const QString &uid : members) {
                    joined.append(uid);
                }
                set.insert(QStringLiteral("members"), joined);
                list[i] = set;
                placed = true;
            }
        }
        if (!placed) {
            const int counter = sets.value(QStringLiteral("counter")).toInt(list.size()) + 1;
            list.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("GS%1").arg(counter)},
                                    {QStringLiteral("name"), external ? QStringLiteral("External References")
                                                                      : QStringLiteral("Geometry Folder.%1").arg(list.size() + 1)},
                                    {QStringLiteral("parent"), QStringLiteral("root")},
                                    {QStringLiteral("members"), QJsonArray::fromStringList(members)}});
            sets.insert(QStringLiteral("counter"), counter);
        }
        sets.insert(QStringLiteral("sets"), list);
        try {
            write_geo_sets(doc, sets);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
    }
    try {
        into_last_step(doc, [this, &doc] { save_part_state(doc); });   // the padlocks and the links with the copy
        if (undo_depth() > depth_before + 1) {
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth_before},
                                                            {QStringLiteral("label"), QStringLiteral("Paste")}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    refresh_document(doc, false);
    activate_workbench(&doc);
    hint_->setText(history ? QCoreApplication::translate("cadcat", "Pasted with its history: the copy edits without touching the original")
                   : link ? QCoreApplication::translate("cadcat", "Pasted with a link: the copy follows its source")
                          : QCoreApplication::translate("cadcat", "Pasted as a result: fixed in place, no history, no tie to the original"));
}

void NgShell::insert_body() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    // The classic Insert > Body: an empty body stands in the tree and the next Pad is born in it.
    const QString token = QStringLiteral("empty:%1").arg(++doc->empty_counter);
    doc->empty_bodies.append(token);
    doc->work_body = token;   // a body just inserted is the work object
    refresh_document(*doc, false);
    hint_->setText(QCoreApplication::translate("cadcat", "A new body is the work object: the next Pad makes its solid"));
}

void NgShell::open_options() {
    NgOptionsDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    ribbon_->apply();   // the layout and the names of the commands
    for (Doc *doc : docs_) {
        if (doc != nullptr && doc->tree != nullptr) {
            doc->tree->apply_placement();
        }
    }
    while (recent_.size() > NgGeneralSettings::load().recent_count) {
        recent_.removeLast();
    }
    rebuild_recent_menus();
    rebuild_start_page();
    for (Doc *doc : docs_) {
        if (doc != nullptr && doc->viewer != nullptr) {
            doc->viewer->reload_mouse_options();
            doc->viewer->reload_graphics_options();
            doc->viewer->reload_selection_options();
        }
        if (doc != nullptr && doc->sketcher != nullptr) {
            doc->sketcher->reload_options();
            if (doc->sketcher->active()) {
                if (sketch_construction_action_ != nullptr) {
                    sketch_construction_action_->setChecked(doc->sketcher->construction());
                }
                if (sketch_snap_action_ != nullptr) {
                    sketch_snap_action_->setChecked(doc->sketcher->snap_to_grid());
                }
            }
        }
    }
}

void NgShell::insert_pocket() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    pad_dialog(*doc, QString(), true);
}

void NgShell::insert_pad() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    pad_dialog(*doc, QString());
}

// Insert > Pad (edit_uid empty) and a double-click on a Pad in the tree (its uid): the classic Pad Definition.
// An open profile: its free ends are ringed red in the view while the message stands (it does not block the view, so
// they can be looked at close). The drawing may be meant as a wall, or it may just be drawn wrong.
void NgShell::warn_open_profile(Doc &doc_ref, const QString &sketch, const QString &edit_uid, bool pocket) {
    Doc *doc = &doc_ref;
    std::vector<NgViewer::Place> places;
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                       QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toUtf8().constData()))).object();
        const QJsonObject frame = answer.value(QStringLiteral("frame")).toObject();
        const QJsonArray o = frame.value(QStringLiteral("origin")).toArray(), x = frame.value(QStringLiteral("x_axis")).toArray(),
                         y = frame.value(QStringLiteral("y_axis")).toArray();
        for (const QPointF &p : pad_open_ends(answer)) {
            NgViewer::Place place;
            place.kind = QStringLiteral("point");
            for (int k = 0; k < 3; ++k) {
                place.at[k] = o.at(k).toDouble() + p.x() * x.at(k).toDouble() + p.y() * y.at(k).toDouble();
            }
            places.push_back(place);
        }
    } catch (const KernelError &) {
    }
    if (doc->viewer != nullptr) {
        doc->viewer->set_places(places);
    }
    const QString command = pocket ? QCoreApplication::translate("cadcat", "Pocket") : QCoreApplication::translate("cadcat", "Pad");
    auto *box = new QMessageBox(QMessageBox::Warning, command,
                                QStringLiteral("The sketch is not closed. Its free ends (%1) are ringed red.\n\n"
                                               "Make a thin wall along the curves, or edit the sketch and correct it?").arg(places.size()),
                                QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::NonModal);
    QPushButton *wall = box->addButton(QCoreApplication::translate("cadcat", "Thin wall"), QMessageBox::AcceptRole);
    QPushButton *edit = box->addButton(QCoreApplication::translate("cadcat", "Edit sketch"), QMessageBox::ActionRole);
    edit->setEnabled(doc->sketcher != nullptr);
    box->addButton(QCoreApplication::translate("cadcat", "Cancel"), QMessageBox::RejectRole);
    // The sketch opened for editing, now or later, rings its free ends too.
    if (doc->sketcher != nullptr) {
        doc->sketcher->mark_open_ends(sketch, true);
    }
    connect(box, &QDialog::finished, this, [this, box, wall, edit, doc, sketch, edit_uid, pocket] {
        if (std::find(docs_.begin(), docs_.end(), doc) == docs_.end()) {
            return;   // the part was closed meanwhile
        }
        if (doc->viewer != nullptr) {
            doc->viewer->set_places({});
        }
        if (box->clickedButton() == wall) {
            if (doc->sketcher != nullptr) {
                doc->sketcher->mark_open_ends(sketch, false);   // open on purpose
            }
            pad_dialog(*doc, edit_uid, pocket, sketch);
        } else if (box->clickedButton() == edit && doc->sketcher != nullptr) {
            start_sketch(*doc, QString(), sketch);
        }
    });
    box->show();
}

void NgShell::pad_dialog(Doc &doc, const QString &edit_uid, bool pocket, const QString &wall_sketch,
                         const NgPadSettings *from_panel, bool preview) {
    if (from_panel == nullptr) {
        close_hole();   // its checkpoint would be in the way of the trial cuts
    }
    // A preview says why there is nothing to show in the panel, not in a message.
    const auto fail = [this, preview](const QString &what) {
        if (preview) {
            extrude_panel_->show_note(what);
        } else {
            report_error(what);
        }
    };
    const auto ask = [&doc](const QByteArray &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    // The tree shows a sketch as Sketch.1, the kernel names it Sketch1.
    const auto classic_name = [](QString name) {
        name.replace(QRegularExpression(QStringLiteral("([^\\d.])(\\d+)$")), QStringLiteral("\\1.\\2"));   // a name with a dot keeps it
        return name;
    };
    try {
        const QJsonObject timeline = ask(R"({"query":"timeline"})").object();
        NgPadChoices choices;
        QSet<QString> used;
        QString unused_sketch;
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            for (const QJsonValue &s : row.value(QStringLiteral("sketches")).toArray()) {
                used.insert(s.toString());
            }
        }
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            const QString uid = row.value(QStringLiteral("uid")).toString();
            const QString type = row.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("sketch")) {
                choices.sketches.append({classic_name(row.value(QStringLiteral("name")).toString()), uid, {}});
                if (!used.contains(uid)) {
                    unused_sketch = uid;
                }
            } else if (type == QLatin1String("construction_plane")) {
                choices.planes.append({row.value(QStringLiteral("name")).toString(), uid,
                                       QJsonObject{{QStringLiteral("type"), QStringLiteral("plane")},
                                                   {QStringLiteral("plane"), uid}}});
            }
        }
        // The planes a limit can reach: the origin's three, then the part's own.
        const struct { const char *label; const char *plane; } origin[] = {
            {"xy plane", "xy"}, {"yz plane", "yz"}, {"zx plane", "xz"}};
        for (int i = 2; i >= 0; --i) {
            choices.planes.prepend({QString::fromLatin1(origin[i].label), QString(),
                                    QJsonObject{{QStringLiteral("type"), QStringLiteral("plane")},
                                                {QStringLiteral("plane"), QString::fromLatin1(origin[i].plane)}}});
        }
        const QJsonArray bodies = bodies_of(ask(R"({"query":"bodies"})"));
        for (const QJsonValue &body : bodies) {
            const QString body_uid = body.toObject().value(QStringLiteral("uid")).toString();
            const QString body_name = body.toObject().value(QStringLiteral("name")).toString();
            const QJsonArray faces = ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body_uid).toUtf8()).array();
            int number = 0;
            for (const QJsonValue &face : faces) {
                const QJsonObject row = face.toObject();
                const QJsonArray names = row.value(QStringLiteral("names")).toArray();
                if (names.isEmpty()) {
                    continue;
                }
                ++number;
                choices.surfaces.append(
                    {QCoreApplication::translate("cadcat", "%1: face %2 (%3, %4 mmÂ˛)")
                         .arg(body_name).arg(number).arg(row.value(QStringLiteral("surface")).toString())
                         .arg(row.value(QStringLiteral("area")).toDouble(), 0, 'f', 0),
                     QString(),
                     QJsonObject{{QStringLiteral("type"), QStringLiteral("face")},
                                 {QStringLiteral("body"), body_uid},
                                 {QStringLiteral("face"), names.first().toString()}}});
            }
        }
        if (choices.sketches.isEmpty()) {
            fail(QCoreApplication::translate("cadcat", "Pad: draw a sketch first (Insert > Sketcher > Sketch)"));
            return;
        }

        // The body a new Pad joins (the work object's, else the last one).
        QString target = doc.work_body;
        const bool into_empty = doc.empty_bodies.contains(target) || target == kEmptyPartBody;   // a body with nothing in it yet
        bool known = into_empty;
        for (const QJsonValue &body : bodies) {
            known = known || body.toObject().value(QStringLiteral("uid")).toString() == target;
        }
        if (!known) {
            target = bodies.isEmpty() ? QString() : bodies.last().toObject().value(QStringLiteral("uid")).toString();
        }
        const bool born = bodies.isEmpty() || into_empty;

        QJsonObject old_def;
        NgPadSettings pad;   // a new one always starts from the defaults, nothing is carried over
        if (edit_uid.isEmpty()) {
            if (unused_sketch.isEmpty()) {
                fail(QCoreApplication::translate("cadcat", "Pad: every sketch is used; draw a new one (Insert > Sketcher > Sketch)"));
                return;
            }
            pad.profile = unused_sketch;
            pad.next_body = born ? QString() : target;
        } else {
            old_def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid).toUtf8()).object()
                          .value(QStringLiteral("def")).toObject();
            QHash<QString, double> parameters;
            for (const QJsonValue &p : ask(R"({"query":"parameters"})").array()) {
                parameters.insert(p.toObject().value(QStringLiteral("name")).toString(),
                                  p.toObject().value(QStringLiteral("value")).toDouble());
            }
            pad = pad_settings_of(old_def, parameters);
            const QJsonArray participants = old_def.value(QStringLiteral("participants")).toArray();
            if (pad.next_body.isEmpty() && !participants.isEmpty()) {
                pad.next_body = participants.first().toString();
            }
        }
        // A Pocket is the same definition cutting; an existing one is known by its operation.
        const bool cutting = pocket || old_def.value(QStringLiteral("operation")).toString() == QLatin1String("cut");
        if (cutting && edit_uid.isEmpty() && born) {
            fail(QCoreApplication::translate("cadcat", "Pocket: there is no body to cut yet (make a Pad first)"));
            return;
        }
        const auto is_open = [&ask](const QString &sketch) {
            return pad_profile_open(ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toUtf8()).object());
        };
        if (!wall_sketch.isEmpty()) {
            pad.profile = wall_sketch;   // the wall the message about an open profile offered
            pad.thick = true;
        } else if (edit_uid.isEmpty() && !preview && from_panel == nullptr && is_open(pad.profile)) {
            warn_open_profile(doc, pad.profile, edit_uid, pocket);
            return;
        }
        // A Pad goes with the normal of its sketch's plane. A Pocket goes into the material: the side is found by a trial, a thin
        // cut each way (the volume that goes tells which side holds material), and where the sketch stands off the body, a cut
        // through all each way. A tie keeps the direction against the normal. The trial leaves Undo and Redo as they were.
        const auto pocket_reverse = [&](const QString &sketch) {
            const QJsonObject answer = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toUtf8()).object();
            QJsonArray profiles;
            for (const QString &key : pad_region_keys(answer.value(QStringLiteral("regions")).toArray(), answer.value(QStringLiteral("entities")).toArray())) {
                profiles.append(QJsonObject{{QStringLiteral("sketch"), sketch}, {QStringLiteral("region"), key}});
            }
            if (profiles.isEmpty() || target.isEmpty()) {
                return true;
            }
            const auto body_volume = [&]() {
                for (const QJsonValue &row : ask(R"({"query":"properties"})").object().value(QStringLiteral("bodies")).toArray()) {
                    if (row.toObject().value(QStringLiteral("uid")).toString() == target) {
                        return row.toObject().value(QStringLiteral("volume")).toDouble();
                    }
                }
                return 0.0;
            };
            const double before = body_volume();
            // The volume a cut would take: with the normal (side 0) or against it (side 1).
            const auto removed_by = [&](const NgPadLimit::Kind kind, int side) {
                NgPadSettings cut;
                cut.first.kind = kind;
                cut.first.length = 0.5;
                const QJsonObject trial{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                        {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("extrude")},
                                                                            {QStringLiteral("profiles"), profiles},
                                                                            {QStringLiteral("extent"), pad_extent(cut)},
                                                                            {QStringLiteral("flip"), side == 1},
                                                                            {QStringLiteral("operation"), QStringLiteral("cut")},
                                                                            {QStringLiteral("participants"), QJsonArray{target}}}}};
                double removed = 0.0;
                try {
                    const QString token = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(R"({"cmd":"begin_command"})")))
                                              .object().value(QStringLiteral("token")).toString();
                    const auto put_back = [&doc, &token] {
                        for (const char *name : {"restore_command", "discard_command"}) {
                            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QLatin1String(name)},
                                                                           {QStringLiteral("token"), token}}).toStdString());
                        }
                    };
                    try {
                        const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(
                                                     doc.document->command(command_json(trial).toStdString()))).object();
                        if (made.value(QStringLiteral("error")).toString().isEmpty()) {
                            removed = before - body_volume();
                        }
                    } catch (const KernelError &) {
                    }
                    put_back();
                } catch (const KernelError &) {
                }
                return removed;
            };
            for (const NgPadLimit::Kind kind : {NgPadLimit::Kind::Dimension, NgPadLimit::Kind::UpToLast}) {
                const double along = removed_by(kind, 0), against = removed_by(kind, 1);
                if (along > 1e-6 || against > 1e-6) {
                    return !(along > against + 1e-6);
                }
            }
            return true;
        };
        if (edit_uid.isEmpty()) {
            pad.reverse = cutting && pocket_reverse(pad.profile);
        }
        const QString offered_profile = pad.profile;
        const bool offered_reverse = pad.reverse;
        if (from_panel != nullptr) {
            pad = *from_panel;
        } else {
            open_extrude_panel(doc, edit_uid, cutting, choices, pad);
            return;
        }
        // Another open sketch picked in the dialog, without Thick: the same message.
        if (!pad.thick && is_open(pad.profile)) {
            if (preview) {
                fail(QCoreApplication::translate("cadcat", "The sketch is not closed"));
            } else {
                warn_open_profile(doc, pad.profile, edit_uid, pocket);
            }
            return;
        }
        // Another sketch picked in the window: its material may lie on the other side. A direction turned by hand stays.
        if (edit_uid.isEmpty() && cutting && pad.profile != offered_profile && pad.reverse == offered_reverse) {
            pad.reverse = pocket_reverse(pad.profile);
        }

        // The limits that need an object, and the body "Up to next" reaches, must be there.
        const auto needs_object = [](const NgPadLimit &limit) {
            return (limit.kind == NgPadLimit::Kind::UpToPlane || limit.kind == NgPadLimit::Kind::UpToSurface)
                   && limit.object.isEmpty();
        };
        if (needs_object(pad.first) || (!pad.mirrored && needs_object(pad.second))) {
            fail(QCoreApplication::translate("cadcat", "Pad: choose the plane or the surface the limit goes up to"));
            return;
        }
        const bool next = pad.first.kind == NgPadLimit::Kind::UpToNext
                          || (!pad.mirrored && pad.second.kind == NgPadLimit::Kind::UpToNext);
        if (next && pad.next_body.isEmpty()) {
            fail(QCoreApplication::translate("cadcat", "Pad: there is no body for the Pad to go up to"));
            return;
        }

        const QJsonObject sketch_answer =
            ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(pad.profile).toUtf8()).object();
        QJsonArray profiles;
        for (const QString &key : pad_region_keys(sketch_answer.value(QStringLiteral("regions")).toArray(), sketch_answer.value(QStringLiteral("entities")).toArray())) {
            profiles.append(QJsonObject{{QStringLiteral("sketch"), pad.profile}, {QStringLiteral("region"), key}});
        }
        // A thick Pad (a wall along the curves) needs no closed profile: even one line is enough. Its curves are all
        // the lines, circles and arcs of the sketch.
        QJsonArray curve_ids;
        for (const QJsonValue &value : sketch_answer.value(QStringLiteral("entities")).toArray()) {
            const QString type = value.toObject().value(QStringLiteral("type")).toString();
            const bool auxiliary = value.toObject().value(QStringLiteral("construction")).toBool(false);
            if (type != QLatin1String("point") && type != QLatin1String("text") && !auxiliary) {
                curve_ids.append(value.toObject().value(QStringLiteral("id")).toString());
            }
        }
        const bool walls_along_curves = pad.thick && !curve_ids.isEmpty();
        if (profiles.isEmpty() && !walls_along_curves) {
            fail(pad.thick ? QCoreApplication::translate("cadcat", "Pad: the sketch holds no curve to give a wall")
                                   : QCoreApplication::translate("cadcat", "Pad: the sketch holds no closed profile (tick Thick to give an open line a wall)"));
            return;
        }

        QJsonObject def = old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("extrude")}} : old_def;
        if (walls_along_curves) {
            def.remove(QStringLiteral("profiles"));   // the kernel refuses profiles beside the walls' curves
        } else {
            def.insert(QStringLiteral("profiles"), profiles);
        }
        def.insert(QStringLiteral("extent"), pad_extent(pad));
        def.insert(QStringLiteral("flip"), pad.reverse);
        QJsonObject thin = pad_thin(pad);
        if (thin.isEmpty()) {
            def.remove(QStringLiteral("thin"));
        } else {
            if (walls_along_curves) {
                thin.insert(QStringLiteral("curves"), QJsonObject{{QStringLiteral("sketch"), pad.profile},
                                                                  {QStringLiteral("curves"), curve_ids},
                                                                  {QStringLiteral("chain"), true}});
            }
            def.insert(QStringLiteral("thin"), thin);
        }
        if (edit_uid.isEmpty()) {
            def.insert(QStringLiteral("operation"),
                       cutting ? QStringLiteral("cut") : born ? QStringLiteral("new_body") : QStringLiteral("join"));
            if (!cutting) {
                // A Pad stays in one body, also where its shapes stand apart (a text, two circles, a further sketch).
                def.insert(QStringLiteral("one_body"), true);
            }
            if (!born) {
                def.insert(QStringLiteral("participants"), QJsonArray{target});
            }
        }
        // A preview is made inside a command that is taken back at once: the part itself never holds it.
        QString token;
        const auto put_back = [&doc, &token] {
            for (const char *name : {"restore_command", "discard_command"}) {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QLatin1String(name)},
                                                               {QStringLiteral("token"), token}}).toStdString());
            }
        };
        if (preview) {
            token = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(R"({"cmd":"begin_command"})")))
                        .object().value(QStringLiteral("token")).toString();
        }
        {
            // A plane the Pad goes up to may stand later in the timeline than the Pad: if it depends on no body it moves up.
            std::function<void(const QJsonValue &)> use = [&](const QJsonValue &value) {
                if (value.isString() && QRegularExpression(QStringLiteral("^F\\d+$")).match(value.toString()).hasMatch()) {
                    hoist_construction(doc, value.toString(), false);   // before the Pad is made: not part of an earlier step
                } else if (value.isObject()) {
                    for (const QJsonValue &item : value.toObject()) {
                        use(item);
                    }
                }
            };
            use(pad.first.object);
            use(pad.second.object);
        }
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                                      {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")},
                                                      {QStringLiteral("uid"), edit_uid},
                                                      {QStringLiteral("def"), def}};
        if (preview) {
            try {
                const QString problem = QJsonDocument::fromJson(QByteArray::fromStdString(
                                            doc.document->command(command_json(command).toStdString())))
                                            .object().value(QStringLiteral("error")).toString();
                extrude_panel_->show_note(problem);
                doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), false);
            } catch (const KernelError &error) {
                extrude_panel_->show_note(QString::fromStdString(error.what()));
                doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), false);
            }
            put_back();
            return;
        }
        const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                       doc.document->command(command_json(command).toStdString()))).object();
        const QString error = result.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            fail(QCoreApplication::translate("cadcat", "Pad: ") + error);
            if (!edit_uid.isEmpty()) {
                refresh_document(doc, false);   // the failed edit stands in the timeline with its error
            }
            return;
        }
        if (edit_uid.isEmpty()) {
            const QString made = result.value(QStringLiteral("uid")).toString();
            // The sketch a Pad used goes out of the picture, as in classic CAD: part of the same Undo step as the Pad.
            into_last_step(doc, [&doc, &pad] {
                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                               {QStringLiteral("uid"), pad.profile},
                                                               {QStringLiteral("visible"), false}}).toStdString());
            });
            if (born) {
                doc.empty_bodies.removeAll(doc.work_body);
                doc.work_body = made + QStringLiteral(".b0");
                doc.feature_body.insert(made, doc.work_body);
            } else {
                doc.feature_body.insert(made, target);
            }
            leave_geometrical_set(doc);   // the body is the work object now, as in classic CAD
        }
        // What the program writes beside the design about the new feature belongs to the feature's Undo step.
        into_last_step(doc, [this, &doc] { save_part_state(doc); });
        refresh_document(doc, edit_uid.isEmpty());
        activate_workbench(&doc);
        hint_->setText(QStringLiteral("%1 %2").arg(cutting ? QCoreApplication::translate("cadcat", "Pocket") : QCoreApplication::translate("cadcat", "Pad"),
                                                    edit_uid.isEmpty() ? QStringLiteral("added") : QStringLiteral("edited")));
    } catch (const KernelError &error) {
        fail(QString::fromStdString(error.what()));
    }
}

void NgShell::open_extrude_panel(Doc &doc, const QString &edit_uid, bool pocket, const NgPadChoices &choices, const NgPadSettings &start) {
    hold_pictures();
    if (measure_dock_ != nullptr && measure_dock_->isVisible()) {
        close_measure();   // only when it is up: it redraws every window
    }
    close_appearance();
    close_insert();
    close_constraint();
    close_move();
    close_revolve();
    close_form();
    if (extrude_dock_ == nullptr) {
        extrude_panel_ = new NgExtrudePanel(this);
        extrude_dock_ = new QDockWidget(this);
        extrude_dock_->setObjectName(QStringLiteral("extrude_panel"));
        extrude_dock_->setTitleBarWidget(new QWidget(extrude_dock_));
        extrude_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        extrude_dock_->setWidget(extrude_panel_);
        addDockWidget(Qt::RightDockWidgetArea, extrude_dock_);
        connect(extrude_panel_, &NgExtrudePanel::changed, this, [this] { extrude_preview(); });
        connect(extrude_panel_, &NgExtrudePanel::accepted, this, [this] { extrude_commit(); });
        connect(extrude_panel_, &NgExtrudePanel::rejected, this, [this] { close_extrude(); });
    }
    extrude_doc_ = &doc;
    extrude_edit_ = edit_uid;
    extrude_cut_ = pocket;
    extrude_panel_->start(choices, start, pocket);
    extrude_dock_->show();
    extrude_preview();
}

void NgShell::extrude_preview() {
    if (extrude_doc_ == nullptr || std::find(docs_.begin(), docs_.end(), extrude_doc_) == docs_.end()) {
        return;
    }
    const NgPadSettings pad = extrude_panel_->settings();
    pad_dialog(*extrude_doc_, extrude_edit_, extrude_cut_, QString(), &pad, true);
}

void NgShell::extrude_commit() {
    if (extrude_doc_ == nullptr || std::find(docs_.begin(), docs_.end(), extrude_doc_) == docs_.end()) {
        close_extrude(false);
        return;
    }
    Doc *doc = extrude_doc_;
    extrude_preview();
    if (extrude_panel_->has_note()) {
        return;   // what stands in the way is written in the panel, which keeps what was typed
    }
    const NgPadSettings pad = extrude_panel_->settings();
    const QString edit_uid = extrude_edit_;
    const bool pocket = extrude_cut_;
    close_extrude();
    pad_dialog(*doc, edit_uid, pocket, QString(), &pad);
}

QDialog *NgShell::previewing_form(const Doc &doc) const {
    if (form_dock_ == nullptr || form_dock_->isHidden() || form_doc_ != &doc) {
        return nullptr;
    }
    auto *form = qobject_cast<QDialog *>(form_dock_->widget());
    return form != nullptr && form->property("previews_in_document").toBool() && !form->isHidden() ? form : nullptr;
}

void NgShell::dock_form(QDialog *form) {
    close_extrude();
    close_hole();
    hold_pictures();
    if (measure_dock_ != nullptr && measure_dock_->isVisible()) {
        close_measure();
    }
    close_appearance();
    close_insert();
    close_constraint();
    close_move();
    if (form_dock_ == nullptr) {
        form_dock_ = new QDockWidget(this);
        form_dock_->setObjectName(QStringLiteral("form_panel"));
        form_dock_->setTitleBarWidget(new QWidget(form_dock_));
        form_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        addDockWidget(Qt::RightDockWidgetArea, form_dock_);
    }
    form_doc_ = active_doc();
    form->setWindowFlags(Qt::Widget);
    form->setMinimumWidth(0);
    form->setFixedWidth(320);
    form_dock_->setWidget(form);
    connect(form, &QDialog::finished, this, [this, form] {
        if (form_dock_->widget() == form) {
            form_dock_->hide();
        }
    });
    form_dock_->show();
    form->show();
}

void NgShell::close_form() {
    if (form_dock_ == nullptr) {
        return;
    }
    if (auto *form = qobject_cast<QDialog *>(form_dock_->widget()); form != nullptr && !form_dock_->isHidden()) {
        form->reject();   // its preview goes even while the window is not on the screen
    }
    form_dock_->hide();
}

void NgShell::close_extrude(bool restore_picture) {
    close_revolve(restore_picture);   // one panel of a feature at a time
    Doc *doc = extrude_doc_;
    extrude_doc_ = nullptr;
    if (extrude_dock_ != nullptr) {
        extrude_dock_->hide();
    }
    if (restore_picture && doc != nullptr && std::find(docs_.begin(), docs_.end(), doc) != docs_.end() && doc->viewer != nullptr) {
        doc->viewer->show_bodies(doc->document->shown_bodies(doc->swapped), false);
    }
}

void NgShell::show_properties(Doc &doc, const QString &kind, const QString &uid, const QString &label) {
    // The classic Properties: "Current selection" (the element and the part it belongs to) and tabs by the kind of
    // element (docs/VLASTNOSTI.md): the part's root has Document and Mass, a body Feature Properties and Graphic.
    const auto ask = [&doc](const QByteArray &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    NgPropertiesView view;
    const QString number = part_number(doc);
    const QString root_name = number.isEmpty() ? doc.base_name : number;
    view.selection = kind == QLatin1String("root") ? label : label + QLatin1Char('/') + root_name;
    NgPropertiesActions actions;
    const auto rename_with = [this, &doc](const QString &command, const QString &element) {
        return [this, &doc, command, element](const QString &name) { return rename_in_kernel(doc, command, element, name); };
    };
    try {
        const QJsonObject design = ask(R"({"query":"design_properties"})").object();
        if (kind == QLatin1String("root")) {
            const QJsonObject properties = ask(R"({"query":"properties"})").object();
            const QJsonArray body_rows = properties.value(QStringLiteral("bodies")).toArray();
            view.tabs.append(document_tab(QString::fromStdString(doc.document->path()),
                                          doc.document->is_product() ? QStringLiteral("product") : QStringLiteral("part"), design));
            if (!body_rows.isEmpty()) {
                view.has_mass = true;
                view.mass = mass_data(body_rows.first().toObject());          // the classic "Only main body"
                view.mass_all = mass_data(properties.value(QStringLiteral("total")).toObject());
                view.main_body_choice = body_rows.size() > 1;
            }
        } else if (kind == QLatin1String("body")) {
            const bool empty = doc.empty_bodies.contains(uid);
            view.tabs.append(feature_tab(label, !empty, design));
            if (!empty) {
                actions.rename = rename_with(QStringLiteral("rename_body"), uid);
                // Graphic: the transparency of the body as a level (the kernel keeps on or off, the level is the
                // body's property Graphic / Transparency).
                for (const QJsonValue &value : bodies_of(ask(R"({"query":"bodies"})"))) {
                    const QJsonObject body = value.toObject();
                    if (body.value(QStringLiteral("uid")).toString() != uid) {
                        continue;
                    }
                    view.graphic.available = true;
                    view.graphic.kind = QStringLiteral("body");
                    if (body.value(QStringLiteral("transparent")).toBool(false)) {
                        view.graphic.transparency = body_transparency(doc, uid);
                    }
                }
                {
                    // what the Graphic Properties toolbar gave it comes first
                    const NgGraphic own = doc.graphics.value(body_key(uid));
                    view.graphic.fill = own.color;
                    view.graphic.edge_color = own.edge_color;
                    view.graphic.line_type = own.line_type;
                    view.graphic.width = own.width;
                    if (own.opacity >= 0) {
                        view.graphic.transparency = 100 - own.opacity;
                    }
                }
                actions.graphic = [this, &doc, uid](const NgGraphicData &data) {
                    const int level = data.transparency;
                    set_graphic_field(doc.graphics, body_key(uid), NgGraphicField::Color, data.fill.isValid() ? QVariant::fromValue(data.fill) : QVariant());
                    set_graphic_field(doc.graphics, body_key(uid), NgGraphicField::EdgeColor,
                                      data.edge_color.isValid() ? QVariant::fromValue(data.edge_color) : QVariant());
                    set_graphic_field(doc.graphics, body_key(uid), NgGraphicField::LineType, data.line_type > 0 ? QVariant(data.line_type) : QVariant());
                    set_graphic_field(doc.graphics, body_key(uid), NgGraphicField::Width, data.width > 0 ? QVariant(data.width) : QVariant());
                    set_graphic_field(doc.graphics, body_key(uid), NgGraphicField::Opacity, level > 0 ? QVariant(100 - level) : QVariant());
                    save_part_state(doc);
                    try {
                        doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_transparent")},
                                                                       {QStringLiteral("uid"), uid},
                                                                       {QStringLiteral("transparent"), level > 0}}).toStdString());
                        if (level > 0) {
                            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_property")},
                                                                           {QStringLiteral("owner"), uid},
                                                                           {QStringLiteral("set"), QStringLiteral("Graphic")},
                                                                           {QStringLiteral("key"), QStringLiteral("Transparency")},
                                                                           {QStringLiteral("type"), QStringLiteral("integer")},
                                                                           {QStringLiteral("value"), level}}).toStdString());
                        } else {
                            try {
                                doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("remove_property")},
                                                                               {QStringLiteral("owner"), uid},
                                                                               {QStringLiteral("set"), QStringLiteral("Graphic")},
                                                                               {QStringLiteral("key"), QStringLiteral("Transparency")}}).toStdString());
                            } catch (const KernelError &) {
                                // none was set: nothing to remove
                            }
                        }
                        refresh_document(doc, false);
                        activate_workbench(&doc);
                        return true;
                    } catch (const KernelError &error) {
                        report_error(QString::fromStdString(error.what()));
                        return false;
                    }
                };
            }
        } else if (kind == QLatin1String("feature")) {
            view.tabs.append(feature_tab(label, true, design));
            actions.rename = rename_with(QStringLiteral("rename_feature"), uid);
            const QString type = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8()).object()
                                     .value(QStringLiteral("type")).toString();
            const QString element = type == QLatin1String("construction_point") ? QStringLiteral("point")
                                    : type == QLatin1String("construction_plane") ? QStringLiteral("plane")
                                    : type == QLatin1String("construction_axis") || type == QLatin1String("line") || is_feature_curve(type) ? QStringLiteral("axis") : QString();
            if (!element.isEmpty()) {
                const NgGraphic own = doc.graphics.value(construction_key(uid));
                view.graphic.available = true;
                view.graphic.kind = element;
                view.graphic.fill = own.color;
                view.graphic.line_type = own.line_type;
                view.graphic.width = own.width;
                view.graphic.symbol = own.symbol;
                view.graphic.transparency = own.opacity >= 0 ? 100 - own.opacity : 0;
                // Several rows selected: what is changed in the window goes to all of them, the rest stays as each has it.
                QVector<GraphicTarget> others;
                if (doc.tree != nullptr && doc.tree->selected_indexes().size() > 1) {
                    others = graphic_targets(doc);
                    if (std::none_of(others.cbegin(), others.cend(), [&uid](const GraphicTarget &t) { return t.key == construction_key(uid); })) {
                        others.clear();
                    }
                }
                actions.graphic = [this, &doc, uid, others, before = view.graphic](const NgGraphicData &data) {
                    const QString key = construction_key(uid);
                    for (const GraphicTarget &target : others) {
                        if (target.key == key) {
                            continue;
                        }
                        const bool point = target.kind == QLatin1String("point");
                        if (data.fill != before.fill) {
                            set_graphic_field(doc.graphics, target.key, NgGraphicField::Color, data.fill.isValid() ? QVariant::fromValue(data.fill) : QVariant());
                        }
                        if (data.symbol != before.symbol && point) {
                            set_graphic_field(doc.graphics, target.key, NgGraphicField::Symbol, data.symbol > 0 ? QVariant(data.symbol) : QVariant());
                        }
                        if (data.line_type != before.line_type && !point) {
                            set_graphic_field(doc.graphics, target.key, NgGraphicField::LineType, data.line_type > 0 ? QVariant(data.line_type) : QVariant());
                        }
                        if (data.width != before.width && !point) {
                            set_graphic_field(doc.graphics, target.key, NgGraphicField::Width, data.width > 0 ? QVariant(data.width) : QVariant());
                        }
                        if (data.transparency != before.transparency && (target.kind == QLatin1String("plane") || target.kind == QLatin1String("body"))) {
                            set_graphic_field(doc.graphics, target.key, NgGraphicField::Opacity, data.transparency > 0 ? QVariant(100 - data.transparency) : QVariant());
                        }
                    }
                    set_graphic_field(doc.graphics, key, NgGraphicField::Color, data.fill.isValid() ? QVariant::fromValue(data.fill) : QVariant());
                    set_graphic_field(doc.graphics, key, NgGraphicField::LineType, data.line_type > 0 ? QVariant(data.line_type) : QVariant());
                    set_graphic_field(doc.graphics, key, NgGraphicField::Width, data.width > 0 ? QVariant(data.width) : QVariant());
                    set_graphic_field(doc.graphics, key, NgGraphicField::Symbol, data.symbol > 0 ? QVariant(data.symbol) : QVariant());
                    set_graphic_field(doc.graphics, key, NgGraphicField::Opacity, data.transparency > 0 ? QVariant(100 - data.transparency) : QVariant());
                    save_part_state(doc);
                    refresh_document(doc, false);
                    activate_workbench(&doc);
                    return true;
                };
            }
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    if (view.tabs.isEmpty() && !view.has_mass && !view.graphic.available) {
        hint_->setText(QCoreApplication::translate("cadcat", "Nothing to show for this element yet"));
        return;
    }
    run_properties_dialog(this, view, actions);
}

// The transparency level (1 to 100) a body was given in Properties, 60 when it is transparent without one.
int NgShell::body_transparency(Doc &doc, const QString &uid) {
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                       QStringLiteral(R"({"query":"property_sets","body":"%1"})").arg(uid).toUtf8().constData())))
                                       .object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                if (set.toObject().value(QStringLiteral("name")).toString().compare(QLatin1String("Graphic"), Qt::CaseInsensitive) != 0) {
                    continue;
                }
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString().compare(QLatin1String("Transparency"), Qt::CaseInsensitive) == 0) {
                        return qBound(1, int(property.toObject().value(QStringLiteral("value")).toDouble()), 100);
                    }
                }
            }
        }
    } catch (const KernelError &) {
    }
    return 60;
}

// A kernel rename (rename_body, rename_feature ...): true when the kernel took the name.
bool NgShell::rename_in_kernel(Doc &doc, const QString &command, const QString &element, const QString &name) {
    try {
        const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                                       command_json(kernel_command(command, {{QStringLiteral("uid"), element},
                                                                            {QStringLiteral("name"), name}})).toStdString())))
                                       .object();
        const QString error = result.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            report_error(error);
            return false;
        }
        refresh_document(doc, false);
        activate_workbench(&doc);
        return true;
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return false;
    }
}

QString NgShell::suggested_file_name(Doc &doc) {
    // The Part Number as a file name with the extension of the document's kind; "" when the root has no name of its own.
    QString name = part_number(doc).trimmed();
    if (name.isEmpty()) {
        return QString();
    }
    for (const QChar bad : QStringLiteral("\\/:*?\"<>|")) {
        name.replace(bad, QLatin1Char('_'));
    }
    return name + QLatin1Char('.') + design_suffix(doc.document->is_product());
}

QString NgShell::part_number(Doc &doc) {
    // The name at the root of the tree: the Part Number the user gave (the classic name of a part), else the file's.
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(
                                       R"({"query":"property_sets","component":"C0"})"))).object();
        for (const QJsonValue &level : answer.value(QStringLiteral("levels")).toArray()) {
            for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                if (set.toObject().value(QStringLiteral("name")).toString().compare(QLatin1String("Component"), Qt::CaseInsensitive) != 0) {
                    continue;
                }
                for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                    if (property.toObject().value(QStringLiteral("key")).toString().compare(QLatin1String("Part number"), Qt::CaseInsensitive) == 0) {
                        return property.toObject().value(QStringLiteral("value")).toString();
                    }
                }
            }
        }
    } catch (const KernelError &) {
    }
    return QString();
}

void NgShell::rename_selected() {
    // F2 (the classic Rename): the selected row of the tree gets a new name.
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    const QString kind = doc->sel_kind;
    bool ok = false;
    if (kind == QLatin1String("root")) {
        // The root of a part is named by its Part Number; the file keeps its own name.
        const QString name = QInputDialog::getText(this, QStringLiteral("Rename"), QCoreApplication::translate("cadcat", "Part Number:"),
                                                   QLineEdit::Normal, doc->sel_label, &ok).trimmed();
        if (!ok || name.isEmpty()) {
            return;
        }
        try {
            doc->document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_property")},
                                                            {QStringLiteral("owner"), QStringLiteral("C0")},
                                                            {QStringLiteral("set"), QStringLiteral("Component")},
                                                            {QStringLiteral("key"), QCoreApplication::translate("cadcat", "Part number")},
                                                            {QStringLiteral("type"), QStringLiteral("text")},
                                                            {QStringLiteral("value"), name}}).toStdString());
            refresh_document(*doc, false);
            activate_workbench(doc);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
        return;
    }
    QString command;
    QString element = doc->sel_uid;
    if (kind == QLatin1String("body") || kind == QLatin1String("part_body")) {
        if (doc->document->is_product() || doc->empty_bodies.contains(element) || element.isEmpty()) {
            return;
        }
        command = QStringLiteral("rename_body");
    } else if (kind == QLatin1String("feature") && !element.isEmpty()) {
        command = QStringLiteral("rename_feature");
    } else if ((kind == QLatin1String("occurrence") || kind == QLatin1String("component")) && !doc->sel_component.isEmpty()) {
        command = QStringLiteral("rename_component");
    } else {
        return;
    }
    const QString name = QInputDialog::getText(this, QStringLiteral("Rename"), QCoreApplication::translate("cadcat", "New name:"), QLineEdit::Normal,
                                               kind == QLatin1String("occurrence") || kind == QLatin1String("component")
                                                   ? doc->sel_component_name
                                                   : doc->sel_label,
                                               &ok).trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    if (command == QLatin1String("rename_component")) {
        try {
            doc->document->command(command_json(kernel_command(command, {{QStringLiteral("component"), doc->sel_component},
                                                                         {QStringLiteral("name"), name}})).toStdString());
            refresh_document(*doc, false);
            activate_workbench(doc);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
        return;
    }
    rename_in_kernel(*doc, command, element, name);
}

void NgShell::show_document_name() {
    const Doc *doc = active_doc();
    std::string path = doc == nullptr ? std::string() : doc->document->path();
    for (const DrawingWindow &drawing : drawings_) {
        if (doc == nullptr && drawing.window == mdi_->activeSubWindow() && drawing.owner->document->drawing_file()) {
            path = drawing.owner->document->path();
        }
    }
    const QString program = QStringLiteral("Modeleta %1").arg(QCoreApplication::applicationVersion());
    setWindowTitle(path.empty() ? program : QFileInfo(QString::fromStdString(path)).fileName() + QStringLiteral(" - ") + program);
}

void NgShell::report_error(const QString &what) {
    log_line(QStringLiteral("ERROR %1").arg(what));
    if (qEnvironmentVariableIsSet("CADCAT_ERROR_LOG")) {
        // Automated runs: the error goes to a file, no dialog waits for a click.
        QFile log(qEnvironmentVariable("CADCAT_ERROR_LOG"));
        if (log.open(QIODevice::Append | QIODevice::Text)) {
            log.write(what.toUtf8() + '\n');
        }
        hint_->setText(what);
        return;
    }
    QMessageBox::warning(this, QStringLiteral("Modeleta"), short_text(what));   // the log above keeps the full names
    hint_->setText(short_text(what));
}

} // namespace cadcat
