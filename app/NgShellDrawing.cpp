// SPDX-License-Identifier: MIT
//
// Drawings in the shell (docs/VYKRESY.md): File > Drawing, and a window per drawing. A drawing is kept in the part or product it
// shows (the kernel's Drawings folder), so the window works on that document's kernel and its Undo, Redo and Save are the document's.

#include "NgShell.hpp"
#include <QSettings>
#include <QToolButton>

#include "NgDimensionStyles.hpp"

#include "NgDocument.hpp"
#include "NgDrawing.hpp"
#include "NgDrawingStage.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"
#include "drawings/DrawingSheetView.hpp"
#include "drawings/DrawingWorkspace.hpp"
#include "framework/Icons.hpp"
#include "NgIcons.hpp"

#include <QCoreApplication>
#include <QCursor>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPointer>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>

namespace cadcat {

namespace {
// The tree rows carry their kind and the kernel uid in these roles (NgShell.cpp, TreeRole).
constexpr int KindRole = Qt::UserRole;
constexpr int UidRole = Qt::UserRole + 1;
} // namespace

namespace {

// A group of tools in one button that opens sideways (the classic flyout): the button shows the tool used last and a click runs it; the small
// triangle (or the right button) opens a row of the group's tools beside the bar, on the side that has room.
class NgFlyoutButton : public QToolButton {
public:
    NgFlyoutButton(const QList<QAction *> &actions, QWidget *parent) : QToolButton(parent), actions_(actions) {
        setAutoRaise(true);
        setToolButtonStyle(Qt::ToolButtonIconOnly);
        show_action(actions_.first());
        connect(this, &QToolButton::clicked, this, [this] {
            if (current_ != nullptr) {
                current_->trigger();
            }
        });
        for (QAction *action : actions_) {
            connect(action, &QAction::triggered, this, [this, action] { show_action(action); });
        }
    }

protected:
    void paintEvent(QPaintEvent *event) override {
        QToolButton::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0x30, 0x30, 0x30));
        const bool left = opens_left();
        const QPointF tip = left ? QPointF(4, height() - 8) : QPointF(width() - 4, height() - 8);
        const double side = left ? 4 : -4;
        painter.drawPolygon(QPolygonF() << tip << QPointF(tip.x() + side, tip.y() - 3.5) << QPointF(tip.x() + side, tip.y() + 3.5));
    }
    void mousePressEvent(QMouseEvent *event) override {
        const bool corner = opens_left() ? event->pos().x() < width() / 3 : event->pos().x() > width() * 2 / 3;
        if (event->button() == Qt::RightButton || (event->button() == Qt::LeftButton && corner && event->pos().y() > height() / 2)) {
            open_row();
            return;
        }
        QToolButton::mousePressEvent(event);
    }

private:
    bool opens_left() const { return mapToGlobal(rect().center()).x() > screen_middle(); }
    int screen_middle() const {
        const QScreen *screen = this->screen();
        return screen == nullptr ? 0 : screen->geometry().center().x();
    }
    void show_action(QAction *action) {
        current_ = action;
        setIcon(action->icon());
        setToolTip(action->toolTip());
    }
    void open_row() {
        auto *row = new QFrame(nullptr, Qt::Popup);
        row->setAttribute(Qt::WA_DeleteOnClose);
        row->setFrameShape(QFrame::StyledPanel);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(2, 2, 2, 2);
        layout->setSpacing(2);
        for (QAction *action : actions_) {
            auto *button = new QToolButton(row);
            button->setDefaultAction(action);
            button->setAutoRaise(true);
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            button->setIconSize(iconSize());
            connect(action, &QAction::triggered, row, &QWidget::close);
            layout->addWidget(button);
        }
        row->adjustSize();
        const QPoint corner = mapToGlobal(QPoint(0, 0));
        row->move(opens_left() ? QPoint(corner.x() - row->width(), corner.y()) : QPoint(corner.x() + width(), corner.y()));
        row->show();
    }

    QList<QAction *> actions_;
    QAction *current_ = nullptr;
};

} // namespace

NgShell::DrawingWindow *NgShell::active_drawing() {
    QMdiSubWindow *window = mdi_->activeSubWindow();
    if (window == nullptr) {
        return nullptr;
    }
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.window == window) {
            return &drawing;
        }
    }
    return nullptr;
}

NgShell::Doc *NgShell::working_doc() {
    if (Doc *doc = active_doc(); doc != nullptr) {
        return doc;
    }
    const DrawingWindow *drawing = active_drawing();
    return drawing == nullptr ? nullptr : drawing->owner;
}

void NgShell::refresh_drawings(const Doc *owner) {
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.owner == owner && drawing.window->isVisible()) {
            drawing.content->refresh();
        }
    }
}

void NgShell::close_drawings_of(const Doc *owner) {
    if (orientation_.doc == owner) {
        cancel_orientation();
    }
    const std::vector<DrawingWindow> mine = [&] {
        std::vector<DrawingWindow> found;
        for (const DrawingWindow &drawing : drawings_) {
            if (drawing.owner == owner) {
                found.push_back(drawing);
            }
        }
        return found;
    }();
    drawings_.erase(std::remove_if(drawings_.begin(), drawings_.end(), [owner](const DrawingWindow &drawing) { return drawing.owner == owner; }),
                    drawings_.end());
    // Deleted at once, not later: the environment in the window reads the document that is about to go.
    for (const DrawingWindow &drawing : mine) {
        delete drawing.window;
    }
}

void NgShell::rebuild_drawing_menu() {
    drawing_menu_->clear();
    Doc *doc = working_doc();
    QAction *fresh = drawing_menu_->addAction(QCoreApplication::translate("cadcat", "&New Drawing"), this, [this] { new_drawing(); });
    fresh->setEnabled(doc != nullptr);
    if (doc == nullptr) {
        return;
    }
    QJsonArray rows;
    try {
        rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"drawings"})"))).array();
    } catch (const KernelError &) {
        return;
    }
    if (rows.isEmpty()) {
        return;
    }
    drawing_menu_->addSeparator();
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        const QString uid = row.value(QStringLiteral("drawing")).toString();
        const QString name = row.value(QStringLiteral("name")).toString();
        drawing_menu_->addAction(name, this, [this, doc, uid] { open_drawing(*doc, uid); });
    }
}

void NgShell::new_drawing() {
    Doc *doc = working_doc();
    if (doc == nullptr) {
        return;
    }
    try {
        // What the Options page Drawing says: the format, the orientation, the projection, the standard, the author.
        const QSettings settings;
        QJsonObject add{{"cmd", "add_drawing"}, {"size", settings.value("drawing/size", "A3").toString()},
                        {"orientation", settings.value("drawing/orientation", "landscape").toString()},
                        {"projection", settings.value("drawing/projection", "first_angle").toString()},
                        {"dimension_style", current_dimension_style()}};
        const QString sheet_template = settings.value("drawing/template", "iso").toString();
        if (sheet_template != QLatin1String("simple")) {
            add.insert("template", sheet_template);   // a built-in template of the kernel (iso, ansi, blank)
        }
        const QString author = settings.value("drawing/author").toString();
        if (!author.isEmpty()) {
            add.insert("title_block", QJsonObject{{"author", author}});
        }
        const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            QJsonDocument(add).toJson(QJsonDocument::Compact).toStdString()))).object();
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            report_error(error);
            return;
        }
        open_drawing(*doc, made.value(QStringLiteral("drawing")).toString());
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::open_drawing(Doc &doc, const QString &uid) {
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.owner == &doc && drawing.content->drawing() == uid) {
            mdi_->setActiveSubWindow(drawing.window);
            return;
        }
    }
    auto *content = new NgDrawingStage(doc.document.get(), QFileInfo(doc.base_name).completeBaseName());
    QMdiSubWindow *window = mdi_->addSubWindow(content);
    window->setAttribute(Qt::WA_DeleteOnClose);
    DrawingWindow entry;
    entry.window = window;
    entry.content = content;
    entry.owner = &doc;
    entry.title = doc.base_name;
    drawings_.push_back(entry);
    content->status = [this](const QString &text) { hint_->setText(text); };
    content->state_changed = [this] { sync_drawing_bars(); };
    content->hidden_changed = [this, content, uid, owner = &doc] {
        const QJsonObject state = content->hidden_state();
        if (state.isEmpty()) {
            owner->drawing_hidden.remove(uid);
        } else {
            owner->drawing_hidden.insert(uid, state);
        }
        save_part_state(*owner);
    };
    connect(window, &QObject::destroyed, this, [this, window] {
        drawings_.erase(std::remove_if(drawings_.begin(), drawings_.end(), [window](const DrawingWindow &drawing) { return drawing.window == window; }),
                        drawings_.end());
        // Later: while the program ends the windows go one by one and there is no start page to show.
        QTimer::singleShot(0, this, [this] {
            if (drawings_.empty() && docs_.empty()) {
                show_start_page(true);
            }
        });
    });
    window->resize(qMax(480, mdi_->viewport()->width() / 2), qMax(320, mdi_->viewport()->height() / 2));
    window->showMaximized();
    mdi_->setActiveSubWindow(window);
    if (!content->open(uid)) {
        report_error(QCoreApplication::translate("cadcat", "The drawing %1 does not open").arg(uid));
        window->close();
        return;
    }
    content->set_hidden_state(doc.drawing_hidden.value(uid).toObject());
    window->setWindowTitle(QStringLiteral("%1 - %2").arg(doc.base_name, content->name().isEmpty() ? uid : content->name()));
}

bool NgShell::dump_drawing(const QString &path) {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return false;
    }
    new_drawing();
    DrawingWindow *drawing = active_drawing();
    if (drawing == nullptr) {
        return false;
    }
    // The first view as a user makes it: the View icon, a plane picked in the 3D window, a click on the sheet.
    pick_view_orientation(*drawing);
    QCoreApplication::processEvents();
    plane_selected(*doc, QStringLiteral("zx"));
    QCoreApplication::processEvents();
    drawing = active_drawing();
    auto *sheet = drawing == nullptr ? nullptr : drawing->content->findChild<mitcad::drawings::DrawingSheetView *>();
    if (sheet == nullptr) {
        report_error(QCoreApplication::translate("cadcat", "The plane pick did not bring the sheet back"));
        return false;
    }
    const QPointF at = sheet->toWidget(QPointF(120, 150));
    QMouseEvent press(QEvent::MouseButtonPress, at, sheet->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(sheet, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, sheet->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(sheet, &release);
    QCoreApplication::processEvents();
    if (sheet->views().isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "The click did not place the view"));
        return false;
    }
    const bool saved = grab().save(path);   // the whole window: the Drawing bar stands where the design bars were

    // A length on the view by the toolbar's Dimension, taken back and made again by the shell's Undo and Redo; the window closed
    // and opened again, then the part closed. Each step is written to the log.
    const auto notes = [doc, uid = drawing->content->drawing()] {
        const QByteArray answer = QByteArray::fromStdString(doc->document->query(
            QStringLiteral(R"({"query":"drawing","drawing":"%1","geometry":true})").arg(uid).toStdString()));
        return answer.contains("\"annotations\":[1");
    };
    const auto click_sheet = [sheet](const QPointF &where) {
        const QPointF pixel = sheet->toWidget(where);
        for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(type, pixel, sheet->mapToGlobal(pixel), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(sheet, &event);
        }
        QCoreApplication::processEvents();
    };
    const QRectF box = sheet->views().first().box;
    const double low = std::min(box.top(), box.bottom());
    drawing->content->start_tool(QStringLiteral("drawing.dimension"), {{QStringLiteral("type"), QStringLiteral("auto")}});
    click_sheet(QPointF(box.center().x() - box.width() * 0.2, low));
    click_sheet(QPointF(box.center().x(), low - 12));
    qInfo().noquote() << (QStringLiteral("drawing check: dimension made %1").arg(notes()));
    undo_redo(false);
    qInfo().noquote() << (QStringLiteral("drawing check: after Undo %1").arg(notes()));
    undo_redo(true);
    qInfo().noquote() << (QStringLiteral("drawing check: after Redo %1").arg(notes()));
    const QString uid = drawing->content->drawing();
    drawing->window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    open_drawing(*doc, uid);
    QCoreApplication::processEvents();
    qInfo().noquote() << (QStringLiteral("drawing check: reopened %1").arg(active_drawing() != nullptr && notes()));
    doc->document->command(R"({"cmd":"mark_saved"})");   // a check only: the program ends without asking to save
    // The part closed with its drawing open: the drawing's window goes with it.
    if (doc->window != nullptr) {
        doc->window->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
        qInfo().noquote() << (QStringLiteral("drawing check: part closed, drawings left %1").arg(drawings_.size()));
    }
    return saved;
}
} // namespace cadcat

// ---- the Drawing environment -----------------------------------------------------------------------------------------

namespace cadcat {

// The menu bar's Drawing: what is chosen for the whole drawing in focus.
void NgShell::add_drawing_actions() {
    QMenu *menu = menuBar()->addMenu(QCoreApplication::translate("cadcat", "&Drawing"));
    QAction *hatching = menu->addAction(QCoreApplication::translate("cadcat", "Hatching by &Material..."), this, [this] {
        if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
            drawing->content->workspace().editHatchMaterials();
        }
    });
    connect(menu, &QMenu::aboutToShow, this, [this, hatching] { hatching->setEnabled(active_drawing() != nullptr); });
}

void NgShell::build_drawing_bar() {
    drawing_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Drawing"), this);
    drawing_bar_->setObjectName(QStringLiteral("DraftingBar"));
    drawing_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    drawing_bar_->setMovable(true);
    addToolBar(Qt::RightToolBarArea, drawing_bar_);
    QList<QAction *> group;       // the tools of the group being built: they become one flyout button
    bool grouping = true;
    const auto end_group = [&] {
        if (!group.isEmpty()) {
            drawing_bar_->addWidget(new NgFlyoutButton(group, drawing_bar_));
            drawing_bar_->addSeparator();
            group.clear();
        }
    };
    const auto add = [&](const char *key, const QString &tip, const std::function<void(NgDrawingStage &)> &run) {
        const QString name = QString::fromLatin1(key);
        const QIcon icon = name.startsWith(QLatin1Char(':')) ? mitcad::themeIcon(name.mid(1)) : toolbar_icon(name);   // ":x": the environment's own
        QAction *action = grouping ? new QAction(icon, tip, drawing_bar_) : drawing_bar_->addAction(icon, tip);
        if (grouping) {
            group.append(action);
        }
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, [this, run] {
            if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
                run(*drawing->content);
            }
        });
    };
    const auto tool = [&](const char *key, const QString &tip, const char *id, const QHash<QString, QString> &options = {}) {
        add(key, tip, [id, options](NgDrawingStage &stage) { stage.start_tool(QString::fromLatin1(id), options); });
    };
    const auto dimension = [&](const char *key, const QString &tip, const char *type) {
        tool(key, tip, "drawing.dimension", {{QStringLiteral("type"), QString::fromLatin1(type)}});
    };
    add("drawing_view", QCoreApplication::translate("cadcat", "View: pick a plane or a flat face in the 3D window, then click on the sheet"), [this](NgDrawingStage &) {
        if (DrawingWindow *drawing = active_drawing()) {
            pick_view_orientation(*drawing);
        }
    });
    tool(":drawing-base-view", QCoreApplication::translate("cadcat", "Base View: the orientation chosen in the panel"), "drawing.base_view", {{QStringLiteral("direction"), QStringLiteral("front")}});
    tool("drawing_projection", QCoreApplication::translate("cadcat", "Projected View"), "drawing.projected_view");
    tool("drawing_section", QCoreApplication::translate("cadcat", "Section View"), "drawing.section_view");
    tool("drawing_detail", QCoreApplication::translate("cadcat", "Detail View"), "drawing.detail_view");
    tool(":drawing-break", QCoreApplication::translate("cadcat", "Break View"), "drawing.break");
    end_group();
    add("drawing_empty_view", QCoreApplication::translate("cadcat", "Empty View: click on the sheet where the blank view goes (for lines, texts, pictures)"),
        [](NgDrawingStage &stage) { stage.begin_tool(NgDrawingStage::Tool::EmptyView); });
    add("drawing_dxf", QCoreApplication::translate("cadcat", "Insert DXF: a 2D drawing file becomes a new view of its own lines, arcs and texts"),
        [](NgDrawingStage &stage) { stage.insert_dxf(); });
    end_group();
    add("drawing_picture", QCoreApplication::translate("cadcat", "Insert Picture: a JPG or PNG file, then click where its lower left corner goes"),
        [](NgDrawingStage &stage) { stage.insert_picture(); });
    add("drawing_picture_size", QCoreApplication::translate("cadcat", "Picture Size: the width of the selected picture on the sheet"), [](NgDrawingStage &stage) { stage.picture_size(); });
    add("drawing_picture_calibrate", QCoreApplication::translate("cadcat", "Calibrate Picture: the selected picture is scaled by a known horizontal and vertical distance"),
        [](NgDrawingStage &stage) { stage.begin_calibrate(); });
    end_group();
    // Dimensioning.
    dimension("drawing_dimension", QCoreApplication::translate("cadcat", "Dimension: one element and its place, or two elements and the dimension between them"), "auto");
    dimension("drawing_radius", QCoreApplication::translate("cadcat", "Radius"), "radius");
    dimension("drawing_diameter", QCoreApplication::translate("cadcat", "Diameter"), "diameter");
    dimension("drawing_angle", QCoreApplication::translate("cadcat", "Angle"), "angle");
    tool("drawing_ordinate", QCoreApplication::translate("cadcat", "Ordinate"), "drawing.ordinate");
    tool(":drawing-baseline", QCoreApplication::translate("cadcat", "Baseline and Chain Dimensions"), "drawing.baseline");
    tool(":drawing-model-items", QCoreApplication::translate("cadcat", "Model Items: the dimensions of the model's sketches"), "drawing.model_items");
    end_group();
    tool("drawing_center_mark", QCoreApplication::translate("cadcat", "Center Mark"), "drawing.center_mark");
    tool("drawing_centerline", QCoreApplication::translate("cadcat", "Centerline"), "drawing.centerline");
    end_group();
    // What is drawn by hand, with the pen of the graphic bar: the sketcher's tools, under its icons and in its groups.
    const auto own = [&](const char *key, const QString &tip, NgDrawingStage::Tool kind) {
        add(key, tip, [kind](NgDrawingStage &stage) { stage.begin_tool(kind); });
    };
    using Draw = NgDrawingStage::Tool;
    own("line", QCoreApplication::translate("cadcat", "Line"), Draw::Line);
    end_group();
    own("geo_rectangle", QCoreApplication::translate("cadcat", "Rectangle"), Draw::Rectangle);
    own("sk_rect_oriented", QCoreApplication::translate("cadcat", "Oriented Rectangle"), Draw::RectangleOriented);
    own("sk_slot", QCoreApplication::translate("cadcat", "Elongated Hole"), Draw::Slot);
    own("sk_hexagon", QCoreApplication::translate("cadcat", "Hexagon"), Draw::Hexagon);
    own("sk_rect_centered", QCoreApplication::translate("cadcat", "Centered Rectangle"), Draw::RectangleCentered);
    end_group();
    own("geo_circle", QCoreApplication::translate("cadcat", "Circle"), Draw::Circle);
    own("sk_circle3", QCoreApplication::translate("cadcat", "Three Point Circle"), Draw::Circle3);
    own("geo_arc", QCoreApplication::translate("cadcat", "Three Point Arc"), Draw::Arc);
    own("sk_arc_center", QCoreApplication::translate("cadcat", "Arc (center, start, end)"), Draw::ArcCenter);
    end_group();
    tool("drawing_text", QCoreApplication::translate("cadcat", "Text"), "drawing.text");
    tool("drawing_note", QCoreApplication::translate("cadcat", "Note"), "drawing.note");
    tool("drawing_datum", QCoreApplication::translate("cadcat", "Datum Label"), "drawing.datum");
    tool("drawing_frame", QCoreApplication::translate("cadcat", "Feature Control Frame"), "drawing.frame");
    tool("drawing_finish", QCoreApplication::translate("cadcat", "Surface Finish"), "drawing.finish");
    tool(":drawing-weld", QCoreApplication::translate("cadcat", "Weld Symbol"), "drawing.weld");
    end_group();
    tool("drawing_hole_table", QCoreApplication::translate("cadcat", "Hole Table"), "drawing.hole_table");
    tool("drawing_parts_list", QCoreApplication::translate("cadcat", "Bill of Materials"), "drawing.parts_list");
    tool("drawing_balloon", QCoreApplication::translate("cadcat", "Balloon"), "drawing.balloon");
    end_group();
    grouping = false;
    add("drawing_view_delete", QCoreApplication::translate("cadcat", "Delete the selection"), [](NgDrawingStage &stage) { stage.remove_selected(); });
    drawing_bar_->addSeparator();
    add("drawing_sheet", QCoreApplication::translate("cadcat", "Sheet Settings: format, orientation, projection, template, title block, standard"),
        [](NgDrawingStage &stage) { stage.workspace().editSheetSettings(); });
    {
        auto *styles = new QToolButton;
        styles->setText(QCoreApplication::translate("cadcat", "Dimension style"));
        styles->setToolButtonStyle(Qt::ToolButtonTextOnly);
        styles->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(styles);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] {
            menu->clear();
            DrawingWindow *drawing = active_drawing();
            if (drawing == nullptr) {
                return;
            }
            for (const NgDimensionStyle &style : dimension_styles()) {
                menu->addAction(style.name, this, [this, values = style.values] {
                    DrawingWindow *target = active_drawing();
                    if (target == nullptr) {
                        return;
                    }
                    const QJsonObject edit{{"cmd", "edit_drawing"}, {"drawing", target->content->drawing()}, {"dimension_style", values}};
                    try {
                        const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(target->owner->document->command(
                            QJsonDocument(edit).toJson(QJsonDocument::Compact).toStdString()))).object();
                        const QString error = made.value(QStringLiteral("error")).toString();
                        if (!error.isEmpty()) {
                            report_error(error);
                            return;
                        }
                        target->content->refresh();
                    } catch (const KernelError &error) {
                        report_error(QString::fromStdString(error.what()));
                    }
                });
            }
        });
        styles->setMenu(menu);
        drawing_bar_->addWidget(styles);
    }
    add("drawing_export", QCoreApplication::translate("cadcat", "Export Drawing: PDF, SVG, DXF or DWG"), [this](NgDrawingStage &stage) {
        QMenu menu(this);
        for (const char *format : {"pdf", "svg", "dxf", "dwg"}) {
            const QString name = QString::fromLatin1(format);
            menu.addAction(name.toUpper(), this, [&stage, name] { stage.workspace().exportDrawing(name); });
        }
        menu.exec(QCursor::pos());
    });
    add("drawing_print", QCoreApplication::translate("cadcat", "Print the sheet at its own size"), [](NgDrawingStage &stage) { stage.print_sheet(); });
    add("drawing_update", QCoreApplication::translate("cadcat", "Update: project the views again from the model"), [](NgDrawingStage &stage) { stage.refresh(); });
    add("drawing_fit", QCoreApplication::translate("cadcat", "Fit the sheet in the window"), [](NgDrawingStage &stage) { stage.fit(); });

    // Beside the graphic bar: which frames and layers the sheet shows (the choice is kept).
    drawing_frame_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Frames"), this);
    drawing_frame_bar_->setObjectName(QStringLiteral("FramesBar"));
    drawing_frame_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    drawing_frame_bar_->setMovable(true);
    addToolBar(Qt::TopToolBarArea, drawing_frame_bar_);
    const auto toggle = [this](const char *icon, const QString &tip, const std::function<void(NgDrawingStage &, bool)> &run) {
        QAction *action = drawing_frame_bar_->addAction(toolbar_icon(QString::fromLatin1(icon)), tip);
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, [this, run](bool on) {
            if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
                run(*drawing->content, on);
            }
        });
        return action;
    };
    frames_action_ = toggle("drawing_frames", QCoreApplication::translate("cadcat", "Frames of the views: shown or hidden"),
                            [](NgDrawingStage &stage, bool on) { stage.set_frames_shown(on); });
    sheet_frame_action_ = toggle("drawing_sheet_frame", QCoreApplication::translate("cadcat", "Sheet border and title block: shown or hidden"),
                                 [](NgDrawingStage &stage, bool on) { stage.set_sheet_frame_shown(on); });
}

// The View bar, the frames bar and the graphic bar follow the active window.
void NgShell::sync_drawing_bars() {
    DrawingWindow *drawing = active_drawing();
    Doc *part = drawing == nullptr ? active_doc() : nullptr;
    if (hide_action_ != nullptr && swap_action_ != nullptr) {
        hide_action_->setEnabled(drawing != nullptr || part != nullptr);
        swap_action_->setEnabled(drawing != nullptr || part != nullptr);
        const QSignalBlocker block(swap_action_);
        swap_action_->setChecked(drawing != nullptr ? drawing->content->swapped() : (part != nullptr && part->swapped));
    }
    if (drawing_frame_bar_ != nullptr) {
        drawing_frame_bar_->setVisible(drawing != nullptr);
        if (drawing != nullptr) {
            const NgDrawingStage &stage = *drawing->content;
            frames_action_->setChecked(stage.frames_shown());
            sheet_frame_action_->setChecked(stage.sheet_frame_shown());
        }
    }
    update_graphic_bar();
}

void NgShell::update_drawing_bar() {
    DrawingWindow *drawing = active_drawing();
    if (drawing != nullptr && drawing_bar_ == nullptr) {
        build_drawing_bar();
    }
    if (measure_bar_ != nullptr) {
        measure_bar_->setVisible(drawing == nullptr);   // Measure works in the 3D window; a drawing has its own dimensions
    }
    if (drawing == nullptr) {
        if (drawing_bar_ != nullptr) {
            drawing_bar_->setVisible(false);
        }
        sync_drawing_bars();
        return;
    }
    // The environment of a drawing: the icons of the design environments go, the Drawing ones take their place.
    for (QToolBar *bar : {part_bar_, geo_bar_, common_bar_, tools_bar_, assembly_bar_, sketcher_bar_}) {
        if (bar != nullptr) {
            bar->setVisible(false);
        }
    }
    drawing_bar_->setVisible(true);
    sync_drawing_bars();
}

void NgShell::cancel_orientation() {
    if (!orientation_.active) {
        return;
    }
    QObject::disconnect(orientation_.connection);
    QObject::disconnect(orientation_.tree_connection);
    if (orientation_.doc != nullptr) {
        orientation_.doc->plane_listener = nullptr;
        if (orientation_.doc->viewer != nullptr) {
            orientation_.doc->viewer->set_chain_picking(false);   // (also ends the mixed picking)
        }
    }
    orientation_ = OrientationWait();
}

// A body or an occurrence is what the view shows; the top of the tree takes the choice back; any other row (the plane picked for the
// direction) leaves it.
void NgShell::choose_view_subject(const QString &kind, const QString &uid, const QString &label) {
    if (!orientation_.active) {
        return;
    }
    const bool body = (kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.isEmpty() && !uid.startsWith(QLatin1Char('~'));
    if (body) {
        orientation_.subject = QJsonObject{{"type", "bodies"}, {"bodies", QJsonArray{QJsonObject{{"body", uid}}}}};
        orientation_.subject_label = label;
    } else if (kind == QLatin1String("occurrence") && !uid.isEmpty()) {
        orientation_.subject = QJsonObject{{"type", "occurrence"}, {"occurrence", uid}};
        orientation_.subject_label = label;
    } else if (kind == QLatin1String("root") || kind == QLatin1String("component")) {
        orientation_.subject = QJsonObject();
    }
    hint_->setText((orientation_.subject.isEmpty() ? QCoreApplication::translate("cadcat", "The view shows everything (a body picked in the tree: only that one). ")
                                                   : QCoreApplication::translate("cadcat", "The view shows only %1. ").arg(orientation_.subject_label))
                   + QCoreApplication::translate("cadcat", "Pick a plane or a flat face, or two edges, an edge and a point, or three points"));
}

void NgShell::pick_view_orientation(DrawingWindow &drawing) {
    cancel_orientation();
    Doc *doc = drawing.owner;
    if (doc == nullptr || doc->viewer == nullptr || doc->window == nullptr) {
        return;
    }
    orientation_.doc = doc;
    orientation_.content = drawing.content;
    orientation_.window = drawing.window;
    orientation_.active = true;

    // What the first view shows: a body or an occurrence chosen in the tree, before the command or while it waits for the direction (as
    // in classic CAD); nothing chosen is the whole design, every body shown. The hint names the choice: a selection is easily overlooked.
    choose_view_subject(doc->sel_kind, doc->sel_uid, doc->sel_label);
    // The bodies of the choice (none: all): the first line picked is laid below their middle.
    const auto shown_uids = [this] {
        QStringList uids;
        for (const QJsonValue &each : orientation_.subject.value(QStringLiteral("bodies")).toArray()) {
            uids << each.toObject().value(QStringLiteral("body")).toString();
        }
        return uids;
    };

    using Vec = std::array<double, 3>;
    // The outward normal of a flat face (the view looks at it from outside).
    const auto face_normal = [doc](const QString &body, const QString &name) -> std::optional<Vec> {
        try {
            const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(body).toStdString())))
                                         .object().value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                const QJsonObject face = value.toObject();
                bool mine = false;
                for (const QJsonValue &each : face.value(QStringLiteral("names")).toArray()) {
                    mine = mine || each.toString() == name;
                }
                const QJsonArray normal = face.value(QStringLiteral("normal")).toArray();
                if (mine && normal.size() == 3) {
                    return Vec{normal.at(0).toDouble(), normal.at(1).toDouble(), normal.at(2).toDouble()};
                }
            }
        } catch (const KernelError &) {
        }
        return std::nullopt;
    };
    const auto plane_normal = [doc](const QString &plane) -> std::optional<Vec> {
        if (plane == QLatin1String("xy")) {
            return Vec{0, 0, 1};
        }
        if (plane == QLatin1String("yz")) {
            return Vec{1, 0, 0};
        }
        if (plane == QLatin1String("zx") || plane == QLatin1String("xz")) {
            return Vec{0, 1, 0};
        }
        for (const NgViewer::ConstructionItem &item : doc->viewer->construction_items()) {
            if (item.uid == plane && item.kind == QLatin1String("plane")) {
                return Vec{item.b[1] * item.c[2] - item.b[2] * item.c[1], item.b[2] * item.c[0] - item.b[0] * item.c[2],
                           item.b[0] * item.c[1] - item.b[1] * item.c[0]};
            }
        }
        return std::nullopt;
    };
    // The listener that calls this is destroyed below: nothing of a closure is used after cancel_orientation().
    const auto finish_with = [this](const QJsonObject &direction) {
        NgShell *const shell = this;
        const QPointer<NgDrawingStage> content = orientation_.content;
        const QPointer<QMdiSubWindow> window = orientation_.window;
        // cancel_orientation() destroys this closure: what it holds, and what it was given, is copied first.
        const QJsonObject along = direction;
        const QJsonObject shows = orientation_.subject;
        if (orientation_.doc != nullptr && orientation_.doc->viewer != nullptr) {
            orientation_.doc->viewer->drop_picks();
        }
        shell->hint_->clear();
        shell->cancel_orientation();
        if (content != nullptr && window != nullptr) {
            shell->mdi_->setActiveSubWindow(window);
            content->begin_base_view(along, shows);
        }
    };
    const auto finish = [finish_with](Vec n) {
        const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length < 1e-9) {
            return;
        }
        for (double &component : n) {
            component /= length;
        }
        // "Up" on the sheet: the model's Z, or Y when the view looks along Z.
        const bool along_z = std::abs(n[2]) > 0.99;
        const QJsonArray up = along_z ? QJsonArray{0, 1, 0} : QJsonArray{0, 0, 1};
        finish_with(QJsonObject{{QStringLiteral("toward_eye"), QJsonArray{n[0], n[1], n[2]}}, {QStringLiteral("up"), up}});
    };
    // Edges and points picked in the 3D window (each click adds): two edges, an edge and a point, or three points give the direction.
    const auto take_geometry = [this, doc, finish_with, face_normal, shown_uids]() -> bool {
        QString problem;
        std::vector<NgPickedGeometry> picks = doc->viewer->picked_geometry();
        if (!picks.empty()) {
            // a flat face picked with them is the plane the view looks at
            for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
                if (name.kind == QLatin1String("face") && name.planar) {
                    if (const std::optional<Vec> n = face_normal(name.body, name.name)) {
                        NgPickedGeometry plane;
                        plane.plane = true;
                        plane.a = *n;
                        picks.push_back(plane);
                        break;
                    }
                }
            }
        }
        std::array<double, 3> middle{};
        const bool known = doc->viewer->shown_center(shown_uids(), middle);
        const std::optional<QJsonObject> direction = direction_from_picks(picks, &problem, known ? &middle : nullptr);
        if (!direction) {
            if (!problem.isEmpty()) {
                hint_->setText(problem);
            }
            return false;
        }
        finish_with(*direction);
        return true;
    };
    const auto take_face = [this, doc, face_normal, finish]() -> bool {
        // Edges and points in the selection mean the user is giving the direction by them: a face with them is the plane they are seen on
        // (take_geometry), it does not decide alone.
        if (!doc->viewer->picked_geometry().empty()) {
            return false;
        }
        const std::vector<NgViewer::PickedName> picked = doc->viewer->picked_names();
        for (auto it = picked.rbegin(); it != picked.rend(); ++it) {
            if (it->kind != QLatin1String("face") || !it->planar) {
                continue;
            }
            if (const std::optional<Vec> n = face_normal(it->body, it->name)) {
                finish(*n);
                return true;
            }
        }
        return false;
    };
    // A flat face that is already selected gives the direction at once.
    if (take_face() || take_geometry()) {
        return;
    }
    doc->viewer->set_chain_picking(true);   // every click adds: the second edge, the third point
    doc->viewer->set_mixed_picking(true);   // edges and points together
    orientation_.connection = connect(doc->viewer, &NgViewer::element_picked, this,
                                      [take_face, take_geometry](const QString &, const QString &, int, const QString &) { take_face() || take_geometry(); });
    doc->plane_listener = [doc, plane_normal, finish, finish_with, shown_uids](const QString &plane) {
        const std::optional<Vec> n = plane_normal(plane);
        if (!n) {
            return;
        }
        // a datum plane picked after an edge or two points is the plane the line is seen on
        std::vector<NgPickedGeometry> picks = doc->viewer->picked_geometry();
        NgPickedGeometry normal;
        normal.plane = true;
        normal.a = *n;
        picks.push_back(normal);
        std::array<double, 3> middle{};
        const bool known = doc->viewer->shown_center(shown_uids(), middle);
        if (const std::optional<QJsonObject> direction = direction_from_picks(picks, nullptr, known ? &middle : nullptr)) {
            finish_with(*direction);
        } else {
            finish(*n);
        }
    };
    orientation_.tree_connection = connect(doc->tree, &NgTreeOverlay::selection_changed, this, [this](const QModelIndex &row) {
        if (row.isValid()) {
            choose_view_subject(row.data(KindRole).toString(), row.data(UidRole).toString(), row.data(Qt::DisplayRole).toString());
        }
    });
    mdi_->setActiveSubWindow(doc->window);
    choose_view_subject(QString(), QString(), QString());   // (the hint)
}

} // namespace cadcat
