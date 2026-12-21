// SPDX-License-Identifier: MIT
#include "MainWindow.hpp"

#include "Layout.hpp"
#include "MeasurePanel.hpp"
#include "SectionPanel.hpp"
#include "ModelTree.hpp"
#include "NgIcons.hpp"
#include "NgLog.hpp"
#include "NgImport.hpp"
#include "NgTreeAnswers.hpp"
#include "NgTreeOverlay.hpp"
#include "SettingsDialog.hpp"
#include "NgChords.hpp"
#include "View3d.hpp"
#include "Commands.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDockWidget>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QTabWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QToolButton>

#include <algorithm>
#include <exception>

namespace modeleta {

namespace {

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

// An action made from the command's entry in the list (Commands.hpp): its icon, name, tip, status text and default key.
QAction *made(QObject *parent, const char *id) {
    const Command *command = find_command(QString::fromLatin1(id));
    if (command == nullptr) {
        cadcat::log_line(QStringLiteral("ui: no command %1 in the list").arg(QString::fromLatin1(id)));
        return new QAction(QString::fromLatin1(id), parent);
    }
    auto *action = new QAction(command->icon.isEmpty() ? QIcon() : cadcat::toolbar_icon(command->icon), command_name(*command), parent);
    action->setToolTip(command_tip(*command));
    action->setStatusTip(command_description(*command));
    if (!command->shortcut.isEmpty()) {
        action->setShortcut(command->shortcut);
    }
    return action;
}

} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("Modeleta"));
    resize(1280, 820);
    view_ = new View3d(this);
    setCentralWidget(view_);
    status_ = new QLabel(this);
    statusBar()->addWidget(status_, 1);
    statusBar()->addPermanentWidget(new QLabel(QStringLiteral("mm · °"), this));

    // The tree in the classic look: CADCAT's tree painted over the view.
    tree_ = new cadcat::NgTreeOverlay(view_);
    tree_->set_icon_size(14);
    tree_->set_dark_ink(true);   // dark rows on the view's light background
    tree_model_ = new QStandardItemModel(tree_);
    tree_->set_model(tree_model_);
    // A row picked in the tree lights what it stands for in the view (all selected rows: Ctrl and Shift pick more).
    connect(tree_, &cadcat::NgTreeOverlay::selection_changed, this, [this](const QModelIndex &index) {
        view_->select_bodies(bodies_of_rows(tree_->selected_indexes()));
        status_->setText(index.isValid() ? tr_ui("Selected: %1").arg(index.data(Qt::DisplayRole).toString()) : QString());
    });
    connect(tree_, &cadcat::NgTreeOverlay::context_requested, this, &MainWindow::tree_menu);
    connect(view_, &View3d::body_picked, this, &MainWindow::pick_body);

    // The Measure tool's panel on the right: the narrow panel a command opens instead of a dialog.
    measure_ = new MeasurePanel(this);
    measure_dock_ = new QDockWidget(this);
    measure_dock_->setObjectName(QStringLiteral("measure_panel"));
    measure_dock_->setTitleBarWidget(new QWidget(measure_dock_));   // the panel has its own title and close
    measure_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    measure_dock_->setWidget(measure_);
    addDockWidget(Qt::RightDockWidgetArea, measure_dock_);
    measure_dock_->hide();
    connect(measure_, &MeasurePanel::closed, this, [this] { set_measuring(false); });
    connect(measure_, &MeasurePanel::filter_changed, this, [this](PickFilter filter) { view_->set_measuring(true, filter); });
    connect(view_, &View3d::picks_changed, this, [this](const std::vector<TopoDS_Shape> &picked) {
        picked_ = picked;
        remeasure();
    });
    connect(measure_, &MeasurePanel::projection_changed, this, &MainWindow::remeasure);
    connect(measure_, &MeasurePanel::pin_requested, this, [this] {
        if (chosen_row_ < 0 || chosen_row_ >= int(measured_.size()) || !measured_[chosen_row_].from || !measured_[chosen_row_].to) {
            return;   // only a result with a line can stay in the view
        }
        const MeasureRow &row = measured_[chosen_row_];
        pins_.push_back({*row.from, *row.to, row.name + QStringLiteral("  ") + row.value, row.value});
        show_pins();
    });
    connect(measure_, &MeasurePanel::unpin_requested, this, [this](int index) {
        if (index >= 0 && index < int(pins_.size())) {
            pins_.erase(pins_.begin() + index);
            show_pins();
        }
    });
    connect(measure_, &MeasurePanel::row_chosen, this, [this](int row) {
        chosen_row_ = row;
        if (row >= 0 && row < int(measured_.size())) {
            view_->show_result_line(measured_[row].from, measured_[row].to, measured_[row].value);
        } else {
            view_->show_result_line(std::nullopt, std::nullopt, QString());
        }
    });

    // The section's panel, on the right as every command's.
    section_ = new SectionPanel([this](SectionPlane plane) { return view_->reach(plane); }, this);
    section_dock_ = new QDockWidget(this);
    section_dock_->setObjectName(QStringLiteral("section_panel"));
    section_dock_->setTitleBarWidget(new QWidget(section_dock_));
    section_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    section_dock_->setWidget(section_);
    addDockWidget(Qt::RightDockWidgetArea, section_dock_);
    section_dock_->hide();
    connect(section_, &SectionPanel::closed, this, [this] { set_sectioning(false); });
    connect(section_, &SectionPanel::changed, this, [this](const Section &section) {
        if (section_dock_->isVisible()) {
            view_->set_section(section);
        }
    });

    make_actions();
    lay_out_bars(QSettings().value(QStringLiteral("ui/layout"), QStringLiteral("classic")).toString());
    // The tree layer is its own window over the view: it shows once the view stands where it goes.
    QTimer::singleShot(0, this, [this] {
        tree_->set_focused(true);
        tree_->relayout();
    });
}

MainWindow::~MainWindow() = default;

void MainWindow::make_actions() {
    QAction *open = made(this, "open");
    connect(open, &QAction::triggered, this, &MainWindow::open_dialog);
    actions_.insert(QStringLiteral("open"), open);

    QAction *fit = made(this, "fit_all");
    connect(fit, &QAction::triggered, view_, &View3d::fit_all);
    actions_.insert(QStringLiteral("fit_all"), fit);

    // The standard views: one icon that turns to isometric, its menu the others (the classic quick view).
    QAction *views = made(this, "views");
    connect(views, &QAction::triggered, this, [this] { view_->set_standard(View3d::Standard::Iso); });
    auto *menu = new QMenu(this);
    const struct {
        const char *id;
        View3d::Standard standard;
    } standards[] = {{"view_iso", View3d::Standard::Iso}, {"view_front", View3d::Standard::Front},
                     {"view_back", View3d::Standard::Back},     {"view_top", View3d::Standard::Top},
                     {"view_bottom", View3d::Standard::Bottom}, {"view_left", View3d::Standard::Left},
                     {"view_right", View3d::Standard::Right}};
    for (const auto &entry : standards) {
        const View3d::Standard standard = entry.standard;
        QAction *one = made(menu, entry.id);
        connect(one, &QAction::triggered, this, [this, standard] { view_->set_standard(standard); });
        menu->addAction(one);
    }
    views->setMenu(menu);
    actions_.insert(QStringLiteral("views"), views);

    // Measure: one tool for everything that is measured; its icon stands on the bottom Measure bar (classic layout).
    QAction *measure = made(this, "measure");
    measure->setCheckable(true);
    connect(measure, &QAction::toggled, this, &MainWindow::set_measuring);
    actions_.insert(QStringLiteral("measure"), measure);

    // Hide/Show (Space), as classic CAD: the rows picked in the tree, else the body picked in the view.
    QAction *hide_show_action = made(this, "hide_show");
    hide_show_action->setShortcutContext(Qt::ApplicationShortcut);   // the tree's layer is a window of its own
    connect(hide_show_action, &QAction::triggered, this, [this] { hide_show(); });
    actions_.insert(QStringLiteral("hide_show"), hide_show_action);
    hidden_space_action_ = made(this, "swap_space");
    hidden_space_action_->setCheckable(true);
    connect(hidden_space_action_, &QAction::toggled, this, &MainWindow::set_hidden_space);
    actions_.insert(QStringLiteral("swap_space"), hidden_space_action_);

    QAction *section = made(this, "section");
    section->setCheckable(true);
    connect(section, &QAction::toggled, this, &MainWindow::set_sectioning);
    actions_.insert(QStringLiteral("section"), section);
    QAction *transparency = made(this, "transparency");
    connect(transparency, &QAction::triggered, this, &MainWindow::toggle_transparency);
    actions_.insert(QStringLiteral("transparency"), transparency);

    // The menus: what the bars hold, by its name.
    QMenu *file = menuBar()->addMenu(tr_ui("&File"));
    file->addAction(open);
    file->addSeparator();
    QAction *quit = made(this, "exit");
    connect(quit, &QAction::triggered, this, &QWidget::close);
    file->addAction(quit);
    QMenu *view = menuBar()->addMenu(tr_ui("&View"));
    view->addAction(fit);
    view->addMenu(menu)->setText(tr_ui("Standard Views"));
    view->addSeparator();
    view->addAction(hide_show_action);
    QAction *show_all_action = made(this, "show_all");
    connect(show_all_action, &QAction::triggered, this, &MainWindow::show_all);
    actions_.insert(QStringLiteral("show_all"), show_all_action);
    view->addAction(show_all_action);
    view->addAction(hidden_space_action_);
    view->addSeparator();
    view->addAction(section);
    view->addAction(transparency);
    // Tools > Settings, where classic CAD has Tools > Options.
    QMenu *tools = menuBar()->addMenu(tr_ui("&Tools"));
    tools->addAction(measure);
    tools->addSeparator();
    QAction *settings_action = made(this, "settings");
    connect(settings_action, &QAction::triggered, this, [this] {
        SettingsDialog dialog(this);
        if (dialog.exec() == QDialog::Accepted) {
            view_->set_mouse_scheme(cadcat::NgMouseScheme::load());
            lay_out_bars(QSettings().value(QStringLiteral("ui/layout"), QStringLiteral("classic")).toString());
            cadcat::log_line(QStringLiteral("ui: settings saved, mouse %1").arg(cadcat::NgMouseScheme::load().id));
        }
    });
    tools->addAction(settings_action);
}

void MainWindow::lay_out_bars(const QString &layout_id) {
    for (QToolBar *bar : bars_) {
        removeToolBar(bar);
        delete bar;
    }
    bars_.clear();
    const Layout &picked = modeleta::layout(layout_id);
    if (picked.is_ribbon()) {
        build_ribbon(picked);
        cadcat::log_line(QStringLiteral("ui: layout %1, a ribbon of %2 tabs").arg(picked.id).arg(picked.ribbon.size()));
        return;
    }
    // The commands this layout places, in the order of their bars and places.
    struct Entry {
        QString id;
        Placement place;
    };
    std::vector<Entry> entries;
    const Layout &chosen = modeleta::layout(layout_id);
    for (auto it = chosen.places.cbegin(); it != chosen.places.cend(); ++it) {
        if (actions_.contains(it.key())) {   // a command not made yet (a later step) has no icon
            entries.push_back({it.key(), it.value()});
        }
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.place.order < b.place.order; });
    QHash<QString, QToolBar *> by_bar;
    for (const Entry &entry : entries) {
        QToolBar *bar = by_bar.value(entry.place.bar);
        if (bar == nullptr) {
            bar = new QToolBar(bar_title(entry.place.bar), this);
            bar->setObjectName(entry.place.bar);
            bar->setIconSize(QSize(24, 24));
            addToolBar(entry.place.area, bar);
            by_bar.insert(entry.place.bar, bar);
            bars_.push_back(bar);
        }
        QAction *action = actions_.value(entry.id);
        bar->addAction(action);
        if (action->menu() != nullptr) {
            if (auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(action))) {
                button->setPopupMode(QToolButton::MenuButtonPopup);
            }
        }
    }
    cadcat::log_line(QStringLiteral("ui: layout %1, %2 bars").arg(chosen.id).arg(bars_.size()));
}

// The ribbon: tabs over groups of big buttons with a caption under each group.
void MainWindow::build_ribbon(const Layout &layout) {
    auto *tabs = new QTabWidget;
    tabs->setDocumentMode(true);
    tabs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    for (const RibbonTab &tab : layout.ribbon) {
        auto *page = new QWidget;
        auto *row = new QHBoxLayout(page);
        row->setContentsMargins(6, 4, 6, 2);
        row->setSpacing(6);
        bool first = true;
        for (const RibbonGroup &group : tab.groups) {
            if (!first) {
                auto *line = new QFrame;
                line->setFrameShape(QFrame::VLine);
                line->setFrameShadow(QFrame::Sunken);
                row->addWidget(line);
            }
            first = false;
            auto *box = new QWidget;
            auto *column = new QVBoxLayout(box);
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(2);
            auto *buttons = new QHBoxLayout;
            buttons->setSpacing(2);
            for (const QString &id : group.commands) {
                QAction *action = actions_.value(id);
                if (action == nullptr) {   // a command not made yet (a later step) has no button
                    continue;
                }
                auto *button = new QToolButton;
                button->setDefaultAction(action);
                button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                button->setIconSize(QSize(32, 32));
                button->setAutoRaise(true);
                if (action->menu() != nullptr) {
                    button->setPopupMode(QToolButton::MenuButtonPopup);
                }
                buttons->addWidget(button);
            }
            column->addLayout(buttons);
            auto *caption = new QLabel(group.title);
            caption->setAlignment(Qt::AlignHCenter);
            caption->setStyleSheet(QStringLiteral("color: gray; font-size: 9pt;"));
            column->addWidget(caption);
            row->addWidget(box);
        }
        row->addStretch(1);
        tabs->addTab(page, tab.title);
    }
    auto *bar = new QToolBar(tr_ui("Ribbon"), this);
    bar->setObjectName(QStringLiteral("ribbon"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->addWidget(tabs);
    addToolBar(Qt::TopToolBarArea, bar);
    bars_.push_back(bar);
}

void MainWindow::open_dialog() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr_ui("Open"), QFileInfo(path_).absolutePath(),
        tr_ui("Modeleta designs (*.mlpart *.mlasm *.mitpart *.mitproduct *.mitcad);;STEP, IGES, BREP (*.stp *.step *.igs *.iges *.brep *.brp);;All files (*)"));
    if (!path.isEmpty()) {
        open_path(path);
    }
}

bool MainWindow::open_path(const QString &path) {
    std::unique_ptr<cadcat::NgDocument> opened;
    try {
        opened = cadcat::is_design_file(path) ? cadcat::NgDocument::open(path.toStdString())
                                              : cadcat::import_neutral(path);   // as CADCAT: surfaces and wireframe into a Geometrical Set
    } catch (const std::exception &error) {
        cadcat::log_line(QStringLiteral("ui: open %1 failed: %2").arg(path, QString::fromUtf8(error.what())));
        QMessageBox::warning(this, QStringLiteral("Modeleta"), tr_ui("%1 could not be opened:\n%2").arg(QFileInfo(path).fileName(), QString::fromUtf8(error.what())));
        return false;
    }
    if (!opened) {
        QMessageBox::warning(this, QStringLiteral("Modeleta"), tr_ui("%1 could not be opened.").arg(QFileInfo(path).fileName()));
        return false;
    }
    document_ = std::move(opened);
    path_ = path;
    hidden_space_ = false;
    if (hidden_space_action_ != nullptr) {
        const QSignalBlocker quiet(hidden_space_action_);
        hidden_space_action_->setChecked(false);
    }
    view_->set_hidden_space(false);
    show_document();
    return true;
}

void MainWindow::show_document() {
    const QString name = QFileInfo(path_).fileName();
    setWindowTitle(QStringLiteral("%1 - Modeleta").arg(name));
    reload(true);
    tree_->expand_all();
    tree_->relayout();
    cadcat::log_line(QStringLiteral("ui: opened %1, %2 bodies").arg(path_).arg(bodies_.size()));
}

void MainWindow::reload(bool fit) {
    if (!document_) {
        return;
    }
    bodies_ = document_->shown_bodies(hidden_space_);
    rebuild_tree();
    view_->show_bodies(bodies_, fit);
    status_->setText(tr_ui("%1: %2 bodies").arg(QFileInfo(path_).fileName()).arg(bodies_.size()));
}

void MainWindow::rebuild_tree() {
    // CADCAT's tree, whole: the rows and rules of NgTreeModel over the kernel's answers.
    const cadcat::NgTreeNode tree = cadcat::document_tree(*document_, QFileInfo(path_).completeBaseName(), QFileInfo(path_).absoluteFilePath());
    QVector<QStandardItem *> closed;
    fill_tree(*tree_model_, tree, closed);
    for (QStandardItem *item : closed) {
        tree_->collapse_by_default(item->index());
    }
    tree_->relayout();
}

std::vector<int> MainWindow::bodies_of_row(const QModelIndex &row) const {
    std::vector<int> found;
    if (!row.isValid()) {
        return found;
    }
    const QString kind = row.data(kKindRole).toString();
    const QString uid = row.data(kUidRole).toString();
    // A placement: every body under it (the bodies' paths name the placements from the root, "O3/O4").
    QString occurrence;
    if (kind == QLatin1String("occurrence")) {
        occurrence = uid;
    } else if (kind == QLatin1String("component") && row.parent().isValid() && row.parent().data(kKindRole).toString() == QLatin1String("occurrence")) {
        occurrence = row.parent().data(kUidRole).toString();
    }
    for (int i = 0; i < int(bodies_.size()); ++i) {
        const QString body = QString::fromStdString(bodies_[i].uid);
        const bool hit = !occurrence.isEmpty() ? QString::fromStdString(bodies_[i].path).split(QLatin1Char('/')).contains(occurrence)
                       : (kind == QLatin1String("body") || kind == QLatin1String("part_body")) ? body == uid
                       : kind == QLatin1String("feature") ? !uid.isEmpty() && body.startsWith(uid + QLatin1Char('.'))
                       : kind == QLatin1String("root");
        if (hit) {
            found.push_back(i);
        }
    }
    return found;
}

std::vector<int> MainWindow::bodies_of_rows(const QModelIndexList &rows) const {
    std::vector<int> all;
    for (const QModelIndex &row : rows) {
        for (const int body : bodies_of_row(row)) {
            if (std::find(all.begin(), all.end(), body) == all.end()) {
                all.push_back(body);
            }
        }
    }
    return all;
}

void MainWindow::set_rows_visible(const QModelIndexList &rows, bool visible) {
    if (!document_) {
        return;
    }
    // What each row is, read before anything changes (the tree is built again after).
    const auto command = [this](const QJsonObject &json) {
        document_->command(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString());
    };
    int done = 0;
    try {
        for (const QModelIndex &row : rows) {
            const QString kind = row.data(kKindRole).toString();
            const QString uid = row.data(kUidRole).toString();
            if ((kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && uid != cadcat::kEmptyPartBody) {
                command({{"cmd", "set_body_visible"}, {"uid", uid}, {"visible", visible}});
                ++done;
            } else if (kind == QLatin1String("occurrence") && !uid.isEmpty()) {
                command({{"cmd", "set_occurrence_visible"}, {"occurrence", uid}, {"visible", visible}});
                ++done;
            } else if (kind == QLatin1String("component") && row.parent().data(kKindRole).toString() == QLatin1String("occurrence")) {
                command({{"cmd", "set_occurrence_visible"}, {"occurrence", row.parent().data(kUidRole).toString()}, {"visible", visible}});
                ++done;
            } else if (kind == QLatin1String("feature") && !uid.isEmpty()) {
                command({{"cmd", "set_feature_visible"}, {"uid", uid}, {"visible", visible}});
                ++done;
            }
        }
    } catch (const std::exception &error) {
        cadcat::log_line(QStringLiteral("ui: hide/show refused: %1").arg(QString::fromUtf8(error.what())));
        status_->setText(QString::fromUtf8(error.what()));
    }
    cadcat::log_line(QStringLiteral("ui: %1 %2 rows").arg(visible ? QStringLiteral("show") : QStringLiteral("hide")).arg(done));
    if (done > 0) {
        reload(false);
    }
}

void MainWindow::hide_show(QModelIndexList rows) {
    if (rows.isEmpty()) {
        rows = tree_->selected_indexes();
    }
    if (rows.isEmpty()) {
        return;
    }
    // A hidden row comes back, a shown one goes (in the hidden space the other way round, as the classic Swap).
    QModelIndexList to_show, to_hide;
    for (const QModelIndex &row : rows) {
        (row.data(kHiddenRole).toBool() ? to_show : to_hide).append(row);
    }
    set_rows_visible(to_hide, false);
    set_rows_visible(to_show, true);
}

void MainWindow::show_all() {
    // Every hidden row of the tree comes back.
    QModelIndexList hidden;
    const auto walk = [&](const auto &self, const QModelIndex &parent) -> void {
        for (int r = 0; r < tree_model_->rowCount(parent); ++r) {
            const QModelIndex row = tree_model_->index(r, 0, parent);
            if (row.data(kHiddenRole).toBool()) {
                hidden.append(row);
            }
            self(self, row);
        }
    };
    walk(walk, QModelIndex());
    set_rows_visible(hidden, true);
}

void MainWindow::hide_others(const QModelIndex &row) {
    // The rows beside it (the same parent, the same kind) go; it stays.
    QModelIndexList others;
    const QModelIndex parent = row.parent();
    const QString kind = row.data(kKindRole).toString();
    for (int r = 0; r < tree_model_->rowCount(parent); ++r) {
        const QModelIndex other = tree_model_->index(r, 0, parent);
        if (other != row && other.data(kKindRole).toString() == kind && !other.data(kHiddenRole).toBool()) {
            others.append(other);
        }
    }
    set_rows_visible(others, false);
    if (row.data(kHiddenRole).toBool()) {
        set_rows_visible({row}, true);
    }
}

void MainWindow::set_hidden_space(bool on) {
    // The classic Swap visible space: the view shows what is hidden, on a pale blue.
    hidden_space_ = on;
    view_->set_hidden_space(on);
    reload(false);
    cadcat::log_line(QStringLiteral("ui: hidden space %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
}

void MainWindow::tree_menu(const QModelIndex &row, const QPoint &at) {
    QMenu menu(this);
    QModelIndexList rows = tree_->selected_indexes();
    if (row.isValid() && !rows.contains(row)) {
        rows = {row};
    }
    const std::vector<int> bodies = bodies_of_rows(rows);
    // An entry of the menu made from the command list, doing what `run` does.
    const auto entry = [&](const char *id, const auto &run) {
        QAction *action = made(&menu, id);
        connect(action, &QAction::triggered, this, run);
        menu.addAction(action);
        return action;
    };
    if (row.isValid()) {
        entry("reframe_on", [this, bodies] { view_->fit_bodies(bodies); })->setEnabled(!bodies.empty());
        menu.addSeparator();
        menu.addAction(actions_.value(QStringLiteral("hide_show")));
        entry("hide_others", [this, row] { hide_others(row); });
    }
    menu.addAction(actions_.value(QStringLiteral("show_all")));
    menu.addAction(hidden_space_action_);
    menu.addSeparator();
    if (row.isValid()) {
        entry("copy_name", [row] { QApplication::clipboard()->setText(row.data(Qt::DisplayRole).toString()); });
    }
    entry("expand_all", [this] { tree_->expand_all(); });
    entry("collapse_all", [this] { tree_->collapse_all(); });
    menu.exec(at);
}

void MainWindow::probe_measure(const QString &bodies) {
    // MODELETA_UI_MEASURE_FILTER=point picks points; MODELETA_UI_MEASURE_PIN pins the result chosen after the clicks;
    // MODELETA_UI_MEASURE_PROJECT=XY|YZ|ZX projects on that plane.
    actions_.value(QStringLiteral("measure"))->setChecked(true);
    if (qEnvironmentVariable("MODELETA_UI_MEASURE_FILTER") == QLatin1String("point")) {
        measure_->set_filter(PickFilter::Vertex);
    }
    for (const QString &each : bodies.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QPoint at = view_->to_widget(view_->centre_of_body(each.toInt()));
        // What a real click sends: the move there, the press and the release.
        QMouseEvent move(QEvent::MouseMove, at, view_->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QMouseEvent press(QEvent::MouseButtonPress, at, view_->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, at, view_->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view_, &move);
        QCoreApplication::sendEvent(view_, &press);
        QCoreApplication::sendEvent(view_, &release);
        cadcat::log_line(QStringLiteral("ui: probe click on body %1 at %2,%3").arg(each).arg(at.x()).arg(at.y()));
    }
    if (qEnvironmentVariableIsSet("MODELETA_UI_MEASURE_PIN")) {
        measure_->pin();
        cadcat::log_line(QStringLiteral("ui: probe pinned, %1 pins").arg(pins_.size()));
    }
    if (qEnvironmentVariableIsSet("MODELETA_UI_MEASURE_PROJECT")) {
        measure_->set_projection(qEnvironmentVariable("MODELETA_UI_MEASURE_PROJECT"));
    }
}

void MainWindow::probe_tree(int pick, int hide) {
    if (hide >= 0 && hide < int(bodies_.size())) {
        pick_body(hide);   // its row, as a click in the view selects it
        hide_show();
        cadcat::log_line(QStringLiteral("ui: probe hid body %1").arg(hide));
    }
    if (pick >= 0) {
        const QPoint at = view_->to_widget(view_->centre_of_body(pick));
        QMouseEvent move(QEvent::MouseMove, at, view_->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QMouseEvent press(QEvent::MouseButtonPress, at, view_->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, at, view_->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view_, &move);
        QCoreApplication::sendEvent(view_, &press);
        QCoreApplication::sendEvent(view_, &release);
        cadcat::log_line(QStringLiteral("ui: probe click on body %1 at %2,%3").arg(pick).arg(at.x()).arg(at.y()));
    }
}

void MainWindow::probe_section(const QString &plane, bool transparent) {
    if (!plane.isEmpty()) {
        actions_.value(QStringLiteral("section"))->setChecked(true);
        section_->set_plane(plane == QLatin1String("YZ") ? SectionPlane::YZ : plane == QLatin1String("ZX") ? SectionPlane::ZX : SectionPlane::XY);
    }
    if (transparent) {
        view_->set_all_transparent(true);
    }
    cadcat::log_line(QStringLiteral("ui: probe section %1, transparent %2").arg(plane).arg(transparent));
}

void MainWindow::set_sectioning(bool on) {
    QAction *action = actions_.value(QStringLiteral("section"));
    if (action != nullptr && action->isChecked() != on) {
        const QSignalBlocker quiet(action);
        action->setChecked(on);
    }
    section_dock_->setVisible(on);
    if (on) {
        section_->start();   // through the middle of the model
        view_->set_section(section_->section());
    } else {
        view_->set_section(std::nullopt);
    }
    cadcat::log_line(QStringLiteral("ui: section %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
}

void MainWindow::toggle_transparency() {
    const std::vector<int> picked = bodies_of_rows(tree_->selected_indexes());
    if (picked.empty() || tree_->selected_index().data(kKindRole).toString() == QLatin1String("root")) {
        view_->set_all_transparent(!view_->any_transparent());
    } else {
        view_->set_transparent(picked, !view_->any_transparent());
    }
    cadcat::log_line(QStringLiteral("ui: transparency, %1 bodies picked").arg(picked.size()));
}

void MainWindow::remeasure() {
    QStringList names;
    for (const TopoDS_Shape &shape : picked_) {
        names << describe(shape);
    }
    measured_ = measure(picked_, measure_->projection());
    measure_->show_results(names, measured_);
    cadcat::log_line(QStringLiteral("ui: measure %1 picked, %2 results").arg(picked_.size()).arg(measured_.size()));
}

void MainWindow::show_pins() {
    QStringList texts;
    std::vector<View3d::Pinned> lines;
    for (const Pin &pin : pins_) {
        texts << pin.text;
        lines.push_back({pin.from, pin.to, pin.value});
    }
    measure_->show_pinned(texts);
    view_->set_pinned(lines);
}

void MainWindow::set_measuring(bool on) {
    QAction *action = actions_.value(QStringLiteral("measure"));
    if (action != nullptr && action->isChecked() != on) {
        const QSignalBlocker quiet(action);
        action->setChecked(on);
    }
    measure_dock_->setVisible(on);
    if (!on) {
        pins_.clear();   // the pins go with the tool (they are kept for the measuring going on)
        measure_->show_pinned({});
    }
    view_->set_measuring(on, measure_->filter());
    if (on) {
        view_->setFocus();   // Esc and the picks go to the view
    }
    cadcat::log_line(QStringLiteral("ui: measure %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
}

void MainWindow::pick_body(int body) {
    // The body's row: under its own placement in an assembly (the body's path), else the first of its uid.
    if (body < 0 || body >= int(bodies_.size())) {
        tree_->select_by_data(kUidRole, QString());
        view_->select_bodies({});
        status_->setText(QString());
        return;
    }
    const cadcat::NgBody &picked = bodies_[body];
    tree_->select_placed(kUidRole, kKindRole, QString::fromStdString(picked.path).split(QLatin1Char('/'), Qt::SkipEmptyParts),
                         QString::fromStdString(picked.uid));
    view_->select_bodies({body});
    status_->setText(tr_ui("Selected: %1").arg(QString::fromStdString(picked.name)));
}

} // namespace modeleta
