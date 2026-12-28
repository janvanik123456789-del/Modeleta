// SPDX-License-Identifier: MIT
//
// What CADCAT adds to the drawing environment taken from Mitcad (NgDrawingStage.hpp): the empty view, a DXF file and a picture on the
// sheet, the picture's calibration, polylines, rectangles and circles, the pen of the graphic bar, the hidden space, the layers and
// frames, and printing.

#include "NgDrawingStage.hpp"

#include "NgDocument.hpp"
#include "NgDrawing.hpp"
#include "NgSketcherSettings.hpp"

#include "drawings/DrawingSheetView.hpp"
#include "drawings/DrawingWorkspace.hpp"

#include <QCoreApplication>
#include <QBuffer>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QImage>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineF>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include "NgChords.hpp"
#include <QScrollBar>
#include <QWheelEvent>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <cmath>

namespace cadcat {

namespace {

using Sheet = mitcad::drawings::DrawingSheetView;

QJsonArray pair_of(const QPointF &p) {
    return {p.x(), p.y()};
}

QPointF point_of(const QJsonValue &value) {
    const QJsonArray xy = value.toArray();
    return {xy.at(0).toDouble(), xy.at(1).toDouble()};
}

bool drawn_type(const QString &type) {
    return type == QLatin1String("line") || type == QLatin1String("arc") || type == QLatin1String("text");
}

// Over the sheet, letting every click through: the frames of the views and the figure being drawn.
class Overlay : public QWidget {
public:
    std::function<void(QPainter &)> draw;
    explicit Overlay(QWidget *sheet) : QWidget(sheet) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        resize(sheet->size());
        show();
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (draw) {
            draw(painter);
        }
    }
};

QString hint_of(NgDrawingStage::Tool tool) {
    using Tool = NgDrawingStage::Tool;
    switch (tool) {
    case Tool::EmptyView: return QCoreApplication::translate("cadcat", "Empty View: click where the blank view goes (Esc cancels)");
    case Tool::Picture: return QCoreApplication::translate("cadcat", "Click where the picture's lower left corner goes (Esc cancels)");
    case Tool::Calibrate: return QCoreApplication::translate("cadcat", "Click the first point of a horizontal distance on the picture (Esc cancels)");
    case Tool::Line: return QCoreApplication::translate("cadcat", "Line: click point after point (Esc or double click ends the chain, Shift: no snap)");
    case Tool::Rectangle: return QCoreApplication::translate("cadcat", "Rectangle: click two opposite corners (Esc ends)");
    case Tool::RectangleOriented: return QCoreApplication::translate("cadcat", "Oriented rectangle: click the two ends of a side, then the height (Esc ends)");
    case Tool::RectangleCentered: return QCoreApplication::translate("cadcat", "Centered rectangle: click the center, then a corner (Esc ends)");
    case Tool::Slot: return QCoreApplication::translate("cadcat", "Elongated hole: click the two centers, then the width (Esc ends)");
    case Tool::Hexagon: return QCoreApplication::translate("cadcat", "Hexagon: click the center, then a corner (Esc ends)");
    case Tool::Circle: return QCoreApplication::translate("cadcat", "Circle: click the center, then a point on the circle (Esc ends)");
    case Tool::Circle3: return QCoreApplication::translate("cadcat", "Three point circle: click three points on the circle (Esc ends)");
    case Tool::Arc: return QCoreApplication::translate("cadcat", "Three point arc: click the start, a point on the arc, then the end (Esc ends)");
    case Tool::ArcCenter: return QCoreApplication::translate("cadcat", "Arc: click the center, the start and the end (Esc ends)");
    case Tool::None: break;
    }
    return {};
}

// A tool that draws lines and arcs.
bool draws(NgDrawingStage::Tool tool) {
    using Tool = NgDrawingStage::Tool;
    return tool != Tool::None && tool != Tool::EmptyView && tool != Tool::Picture && tool != Tool::Calibrate;
}

constexpr double kPi = 3.14159265358979323846;

QJsonObject line_of(const QPointF &a, const QPointF &b) {
    return {{"type", "line"}, {"points", QJsonArray{pair_of(a), pair_of(b)}}};
}

// Counter-clockwise from `start` to `end`; the end where the start is: the whole circle.
QJsonObject arc_of(const QPointF &center, const QPointF &start, const QPointF &end) {
    return {{"type", "arc"}, {"points", QJsonArray{pair_of(center), pair_of(start), pair_of(end)}}};
}

// The centre of the circle through three points; none when they lie on a line.
std::optional<QPointF> center_through(const QPointF &a, const QPointF &b, const QPointF &c) {
    const QPointF u = b - a, v = c - a;
    const double cross = u.x() * v.y() - u.y() * v.x();
    if (std::abs(cross) < 1e-9 * (QPointF::dotProduct(u, u) + QPointF::dotProduct(v, v)) || std::abs(cross) < 1e-12) {
        return std::nullopt;
    }
    const double uu = QPointF::dotProduct(u, u), vv = QPointF::dotProduct(v, v);
    return a + QPointF(v.y() * uu - u.y() * vv, u.x() * vv - v.x() * uu) / (2 * cross);
}

} // namespace

mitcad::drawings::DrawingSheetView *NgDrawingStage::sheet_view() const {
    return qobject_cast<Sheet *>(workspace_->sheetView());
}

void NgDrawingStage::setup_extras() {
    QSettings settings;
    frames_ = settings.value(QStringLiteral("drawing/frames"), false).toBool();
    sheet_frame_ = settings.value(QStringLiteral("drawing/sheet_frame"), true).toBool();
    // (the layers of the model, of what is drawn and of the hidden edges are always on: a view's own Hidden Edges box decides)
    Sheet *sheet = sheet_view();
    if (sheet == nullptr) {
        return;
    }
    sheet->sheetFilter = [this](const QJsonObject &given) { return shown_sheet(given); };
    sheet->showFrames = frames_;   // the sheet draws them with its own outlines (an overlay lost them to the hover)
    auto *overlay = new Overlay(sheet);
    overlay->draw = [this](QPainter &painter) { paint_over(painter); };
    overlay_ = overlay;
    sheet->installEventFilter(this);
    // A tool of the environment takes the clicks over from one of these.
    QObject::connect(workspace_, &mitcad::drawings::DrawingWorkspace::toolChanged, this, [this](const QString &id) {
        if (!id.isEmpty() && tool_ != Tool::None) {
            tool_ = Tool::None;
            points_.clear();
            overlay_->update();
            changed();
        }
    });
    QObject::connect(sheet, &Sheet::annotationDoubleClicked, this, [this](int id) {
        if (annotation(id).value(QStringLiteral("type")).toString() == QLatin1String("image")) {
            QTimer::singleShot(0, this, [this, id] { picture_size(id); });
        }
    });
    QObject::connect(sheet, &Sheet::annotationSelected, this, [this](int) { QTimer::singleShot(0, this, [this] { changed(); }); });
    QObject::connect(sheet, &Sheet::viewSelected, this, [this](int) { QTimer::singleShot(0, this, [this] { changed(); }); });
}

void NgDrawingStage::changed() {
    if (state_changed) {
        state_changed();
    }
}

void NgDrawingStage::say(const QString &text) {
    if (status) {
        status(text);
    }
}

QJsonObject NgDrawingStage::annotation(int id) const {
    if (const Sheet *sheet = sheet_view()) {
        if (const mitcad::drawings::SheetAnnotation *found = sheet->annotation(id)) {
            return found->json;
        }
    }
    return {};
}

int NgDrawingStage::selected_annotation(const QString &type) const {
    const Sheet *sheet = sheet_view();
    const int id = sheet != nullptr ? sheet->selectedAnnotation() : 0;
    return id != 0 && (type.isEmpty() || annotation(id).value(QStringLiteral("type")).toString() == type) ? id : 0;
}

int NgDrawingStage::undo_depth() const {
    return model_.queryObject({{"query", "document"}}).value(QStringLiteral("undo_depth")).toInt();
}

void NgDrawingStage::merge_steps(int depth, const QString &label) {
    if (undo_depth() > depth + 1) {
        runModelCommand({{"cmd", "merge_undo"}, {"depth", depth}, {"label", label}});
    }
}

// A view just added that covers the title block is moved above it, or left of it, when there is room.
bool NgDrawingStage::add_view_clear_of_title_block(const QJsonObject &command, int *made) {
    QJsonObject result;
    QSet<int> before;
    Sheet *sheet = sheet_view();
    for (const auto &each : sheet->views()) {
        before.insert(each.id);
    }
    if (!runModelCommand(command, &result)) {
        return false;
    }
    QRectF box;
    for (const auto &each : sheet->views()) {
        if (!before.contains(each.id)) {
            box = each.box;
            if (made != nullptr) {
                *made = each.id;
            }
        }
    }
    const QJsonArray corners = full_sheet_.value(QStringLiteral("title_box")).toArray();
    const QJsonArray frame_corners = full_sheet_.value(QStringLiteral("frame")).toArray();
    if (corners.size() != 2 || frame_corners.size() != 2 || box.isEmpty()) {
        return true;
    }
    const QRectF block = QRectF(point_of(corners.at(0)), point_of(corners.at(1))).normalized();   // y up: top() is the smaller y
    const QRectF frame = QRectF(point_of(frame_corners.at(0)), point_of(frame_corners.at(1))).normalized();
    if (!box.intersects(block) || !command.contains(QStringLiteral("at"))) {
        return true;
    }
    constexpr double gap = 3.0;
    const double up = block.bottom() - box.top() + gap;
    const double left = box.right() - block.left() + gap;
    const bool up_fits = box.bottom() + up <= frame.bottom();
    const bool left_fits = box.left() - left >= frame.left();
    QPointF shift;
    if (up_fits && (!left_fits || up <= left)) {
        shift.setY(up);
    } else if (left_fits) {
        shift.setX(-left);
    } else {
        return true;   // no room: where the user put it stays
    }
    if (!runModelCommand({{"cmd", "undo"}})) {
        return true;
    }
    QJsonObject moved = command;
    moved.insert(QStringLiteral("at"), pair_of(point_of(command.value(QStringLiteral("at"))) + shift));
    return runModelCommand(moved);
}

// ---- The tools that take clicks on the sheet

void NgDrawingStage::begin_tool(Tool tool) {
    if (tool != Tool::None) {
        workspace_->startToolWith(QString(), {});   // (ends the environment's own tool)
    }
    tool_ = tool;
    points_.clear();
    chain_arc_ = ChainArc::None;
    arc_through_.reset();
    calibrate_h_.reset();
    if (Sheet *sheet = sheet_view()) {
        sheet->clearSelection();
        sheet->setHint(hint_of(tool));
        if (tool == Tool::None) {
            sheet->unsetCursor();
        } else {
            sheet->setCursor(Qt::CrossCursor);
            sheet->setFocus();
        }
    }
    if (!hint_of(tool).isEmpty()) {
        say(hint_of(tool));
    }
    overlay_->update();
    changed();
}

bool NgDrawingStage::sheet_navigation(Sheet &sheet, QEvent &event) {
    const auto type = event.type();
    if (type == QEvent::ContextMenu) {   // a right click that joined the middle button opens no menu
        return (QGuiApplication::mouseButtons() & Qt::MiddleButton) != Qt::NoButton;
    }
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick && type != QEvent::MouseMove
        && type != QEvent::MouseButtonRelease) {
        return false;
    }
    auto &mouse = static_cast<QMouseEvent &>(event);
    const bool press = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick;
    const bool release = type == QEvent::MouseButtonRelease;
    const bool middle = (mouse.buttons() & Qt::MiddleButton) || (release && mouse.button() == Qt::MiddleButton);
    if (!middle) {
        return false;
    }
    if (press && mouse.button() == Qt::MiddleButton) {
        chords_.set_scheme(NgMouseScheme::load());
    }
    if (!chords_.scheme().classic()) {
        return false;
    }
    const QPoint pos = mouse.position().toPoint();
    if (press) {
        chords_.press(mouse.buttons(), mouse.button());
        sheet.setFocus(Qt::MouseFocusReason);
    } else if (release) {
        chords_.release(mouse.buttons(), mouse.button());
        if (chords_.take_centre_click()) {   // a middle click brings the point clicked to the middle
            sheet.panBy(QPointF(sheet.rect().center() - pos));
        }
    } else if (const QPoint delta = pos - chord_pos_; delta != QPoint()) {
        chords_.moved();
        const NgNavAction action = chords_.action(mouse.buttons(), mouse.modifiers());
        if (action == NgNavAction::Pan) {
            sheet.panBy(QPointF(delta) * chords_.scheme().pan_speed);
        } else if (action == NgNavAction::Zoom) {   // drag up comes closer, about the middle of the window
            sheet.zoomBy(std::exp(-delta.y() * chords_.scheme().zoom_speed * 0.008), QRectF(sheet.rect()).center());
        }
    }
    chord_pos_ = pos;
    return true;
}

bool NgDrawingStage::eventFilter(QObject *watched, QEvent *event) {
    Sheet *sheet = sheet_view();
    if (watched != sheet || sheet == nullptr) {
        return QWidget::eventFilter(watched, event);
    }
    if (sheet_navigation(*sheet, *event)) {
        return true;
    }
    switch (event->type()) {
    case QEvent::Wheel: {   // in the classic scheme the wheel scrolls the tree, as over the 3D view; Ctrl + wheel zooms
        auto *wheel = static_cast<QWheelEvent *>(event);
        if (NgMouseScheme::load().classic() && !(wheel->modifiers() & Qt::ControlModifier)) {
            QScrollBar *bar = tree_->verticalScrollBar();
            bar->setValue(bar->value() - wheel->angleDelta().y() * 3 * tree_->fontMetrics().height() / 120);
            return true;
        }
        break;
    }
    case QEvent::Resize:
        overlay_->resize(sheet->size());
        break;
    case QEvent::Paint:   // zoom, pan, a new sheet: what lies over it follows
        if (tool_ != Tool::None) {
            overlay_->update();
        }
        break;
    case QEvent::MouseMove:
        if (tool_ != Tool::None) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            pointer_ = sheet->toSheet(mouse->position());
            snap_kind_ = Snap::None;
            if (draws(tool_) && !mouse->buttons().testFlag(Qt::MiddleButton)) {
                pointer_ = snapped(pointer_, Sheet::dragsFreely(mouse->modifiers()), &snap_kind_);
            }
            overlay_->update();
            return mouse->buttons().testFlag(Qt::LeftButton);
        }
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (tool_ == Tool::None || mouse->button() == Qt::MiddleButton) {
            break;
        }
        if (event->type() != QEvent::MouseButtonRelease) {
            sheet->setFocus();
            if (mouse->button() == Qt::RightButton) {
                if (chain_in_flight()) {
                    const QPoint global = mouse->globalPosition().toPoint();
                    QTimer::singleShot(0, this, [this, global] { chain_menu(global); });
                } else {
                    end_tool();
                }
            } else if (event->type() == QEvent::MouseButtonDblClick && tool_ == Tool::Line) {
                points_.clear();   // (its first click drew the last line of the chain)
                chain_arc_ = ChainArc::None;
                arc_through_.reset();
                overlay_->update();
            } else {
                click(sheet->toSheet(mouse->position()), Sheet::dragsFreely(mouse->modifiers()));
            }
        }
        return true;
    }
    case QEvent::ContextMenu:
        if (tool_ != Tool::None) {
            return true;
        }
        break;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
        if (tool_ != Tool::None && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            if (event->type() == QEvent::KeyPress) {
                end_tool();
            }
            event->accept();
            return true;
        }
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

// Esc and the right button. A figure begun is let go first, as in the sketcher, and the tool stays; a vertical distance not given
// leaves the horizontal one for both ways; else the tool ends.
void NgDrawingStage::end_tool() {
    if (tool_ == Tool::Calibrate && calibrate_h_) {
        finish_calibration(std::nullopt);
        return;
    }
    if (chain_arc_ != ChainArc::None) {   // the arc is given up, the line goes on
        continue_chain(ChainArc::None);
        return;
    }
    if (draws(tool_) && !points_.isEmpty()) {
        points_.clear();
        overlay_->update();
        return;
    }
    begin_tool(Tool::None);
}

void NgDrawingStage::chain_menu(const QPoint &global) {
    if (!chain_in_flight()) {
        return;
    }
    QMenu menu(this);
    const auto add = [&](const QString &text, ChainArc kind) {
        QAction *action = menu.addAction(text);
        action->setCheckable(true);
        action->setChecked(chain_arc_ == kind);
        action->setData(static_cast<int>(kind));
        return action;
    };
    add(QCoreApplication::translate("cadcat", "Continue with a line"), ChainArc::None);
    add(QCoreApplication::translate("cadcat", "Continue with a tangent arc"), ChainArc::Tangent)->setEnabled(tangent_possible());
    add(QCoreApplication::translate("cadcat", "Continue with an arc through three points"), ChainArc::ThreePoint);
    if (const QAction *chosen = menu.exec(global)) {
        continue_chain(static_cast<ChainArc>(chosen->data().toInt()));
    }
}

void NgDrawingStage::continue_chain(ChainArc kind) {
    if (!chain_in_flight() || (kind == ChainArc::Tangent && !tangent_possible())) {
        return;
    }
    chain_arc_ = kind;
    arc_through_.reset();
    const QString hint = kind == ChainArc::Tangent ? QCoreApplication::translate("cadcat", "Tangent arc: click its end point")
                         : kind == ChainArc::ThreePoint ? QCoreApplication::translate("cadcat", "Arc through three points: click a point it passes through")
                                                        : hint_of(tool_);
    if (Sheet *sheet = sheet_view()) {
        sheet->setHint(hint);
        sheet->setFocus();
    }
    say(hint);
    overlay_->update();
}

std::optional<QPointF> NgDrawingStage::tangent_at(const QPointF &at) const {
    const Sheet *sheet = sheet_view();
    if (sheet == nullptr) {
        return std::nullopt;
    }
    int newest = 0;
    std::optional<QPointF> found;
    for (const auto &note : sheet->annotations()) {
        const bool arc = note.type == QLatin1String("arc");
        if (note.id < newest || note.lines.isEmpty() || (!arc && note.type != QLatin1String("line"))) {
            continue;
        }
        const QPointF first = note.lines.first().p1(), last = note.lines.last().p2();
        if (QLineF(first, last).length() < 1e-6) {   // a whole circle has no end
            continue;
        }
        QPointF out;
        if (QLineF(last, at).length() < 0.05) {
            out = last - note.lines.last().p1();
        } else if (QLineF(first, at).length() < 0.05) {
            out = first - note.lines.first().p2();
        } else {
            continue;
        }
        if (arc && note.lines.size() >= 3) {   // square to the radius, the way the last piece points
            const int n = note.lines.size();
            if (const auto center = center_through(first, note.lines.at(n / 3).p2(), note.lines.at(2 * n / 3).p2())) {
                const QPointF radial = at - *center;
                QPointF square(-radial.y(), radial.x());
                out = QPointF::dotProduct(square, out) < 0 ? -square : square;
            }
        }
        const double length = std::hypot(out.x(), out.y());
        if (length > 1e-12) {
            newest = note.id;
            found = out / length;
        }
    }
    return found;
}

int NgDrawingStage::clicks_needed() const {
    switch (tool_) {
    case Tool::Line:
        return chain_arc_ == ChainArc::ThreePoint && !arc_through_ ? 3 : 2;
    case Tool::Rectangle:
    case Tool::RectangleCentered:
    case Tool::Hexagon:
    case Tool::Circle:
        return 2;
    case Tool::RectangleOriented:
    case Tool::Slot:
    case Tool::Circle3:
    case Tool::Arc:
    case Tool::ArcCenter:
        return 3;
    default:
        return 0;
    }
}

QPointF NgDrawingStage::snapped(const QPointF &raw, bool freely, Snap *kind) const {
    *kind = Snap::None;
    const Sheet *sheet = sheet_view();
    if (freely || sheet == nullptr || sheet->zoom() <= 0) {
        return raw;
    }
    const double reach = 9.0 / sheet->zoom();   // a few pixels of the screen
    // The ends of the lines and arcs drawn, an arc's centre, and the points clicked for the figure in hand.
    double best = reach;
    std::optional<QPointF> found;
    const auto offer = [&](const QPointF &p) {
        const double away = QLineF(p, raw).length();
        if (away < best) {
            best = away;
            found = p;
        }
    };
    for (const auto &note : sheet->annotations()) {
        if (note.lines.isEmpty() || (note.type != QLatin1String("line") && note.type != QLatin1String("arc"))) {
            continue;
        }
        if (!note.box.normalized().adjusted(-reach, -reach, reach, reach).contains(raw) && note.type == QLatin1String("line")) {
            continue;
        }
        offer(note.lines.first().p1());
        offer(note.lines.last().p2());
        if (note.type == QLatin1String("arc") && note.lines.size() >= 3) {
            const int n = note.lines.size();
            if (const auto center = center_through(note.lines.first().p1(), note.lines.at(n / 3).p2(), note.lines.at(2 * n / 3).p2())) {
                offer(*center);
            }
        }
    }
    for (const QPointF &p : points_) {
        if (tool_ != Tool::Line || points_.size() > 1 || p != points_.last()) {
            offer(p);
        }
    }
    if (tool_ == Tool::Line && !points_.isEmpty()) {
        offer(chain_start_);
    }
    // The corners, middles and centres of the view under the pointer: the model says.
    if (!found) {
        if (const int view = sheet->viewAt(raw)) {
            try {
                const QJsonObject answer = model_.queryObject({{"query", "drawing_pick"}, {"drawing", drawing()}, {"sheet", workspace_->sheet()},
                                                               {"view", view}, {"at", pair_of(raw)}, {"want", "snap"}, {"reach", reach}});
                const QJsonArray at = answer.value(QStringLiteral("at")).toArray();
                if (answer.value(QStringLiteral("pick")).isObject() && at.size() == 2) {
                    found = point_of(at);
                }
            } catch (const std::exception &) {   // (a view that cannot be asked gives no point)
            }
        }
    }
    if (found) {
        *kind = Snap::Point;
        return *found;
    }
    // Near horizontal or vertical from the point before: made so, by the sketcher's own setting.
    const NgSketcherSettings options = NgSketcherSettings::load();
    const bool directed = (tool_ == Tool::Line && chain_arc_ == ChainArc::None) || ((tool_ == Tool::RectangleOriented || tool_ == Tool::Slot) && points_.size() == 1);
    if (options.auto_horizontal_vertical && directed && !points_.isEmpty()) {
        const QPointF from = points_.last();
        const double du = std::abs(raw.x() - from.x()), dv = std::abs(raw.y() - from.y());
        if (du > 1e-9 && dv <= du * options.axis_tolerance()) {
            *kind = Snap::Horizontal;
            return {raw.x(), from.y()};
        }
        if (dv > 1e-9 && du <= dv * options.axis_tolerance()) {
            *kind = Snap::Vertical;
            return {from.x(), raw.y()};
        }
    }
    return raw;
}

QJsonArray NgDrawingStage::figure(const QPointF &at) const {
    QVector<QPointF> p = points_;
    p.append(at);
    if (!draws(tool_) || p.size() < clicks_needed()) {
        return {};
    }
    const auto closed = [](const QVector<QPointF> &corners) {
        QJsonArray lines;
        for (int i = 0; i < corners.size(); ++i) {
            lines.append(line_of(corners.at(i), corners.at((i + 1) % corners.size())));
        }
        return lines;
    };
    constexpr double tiny = 1e-6;
    switch (tool_) {
    case Tool::Line: {
        const QPointF from = p.first(), to = p.last();
        if (QLineF(from, to).length() < tiny) {
            return {};
        }
        if (chain_arc_ == ChainArc::Tangent) {
            const auto along = tangent_at(from);
            if (!along) {
                return {};
            }
            const QPointF normal(-along->y(), along->x()), chord = to - from;
            const double across = QPointF::dotProduct(normal, chord);
            if (std::abs(across) < tiny) {   // straight ahead is a line; straight back is nothing
                return QPointF::dotProduct(*along, chord) > 0 ? QJsonArray{line_of(from, to)} : QJsonArray();
            }
            const QPointF center = from + normal * (QPointF::dotProduct(chord, chord) / (2 * across));
            return {across > 0 ? arc_of(center, from, to) : arc_of(center, to, from)};
        }
        if (chain_arc_ == ChainArc::ThreePoint) {
            if (!arc_through_) {
                return {};
            }
            const auto center = center_through(from, *arc_through_, to);
            if (!center) {
                return {};
            }
            const QPointF u = *arc_through_ - from, w = to - from;
            return {u.x() * w.y() - u.y() * w.x() > 0 ? arc_of(*center, from, to) : arc_of(*center, to, from)};
        }
        return {line_of(from, to)};
    }
    case Tool::Rectangle:
    case Tool::RectangleCentered: {
        const QPointF a = tool_ == Tool::RectangleCentered ? 2 * p[0] - p[1] : p[0];
        if (std::abs(a.x() - p[1].x()) < tiny || std::abs(a.y() - p[1].y()) < tiny) {
            return {};
        }
        return closed({a, QPointF(p[1].x(), a.y()), p[1], QPointF(a.x(), p[1].y())});
    }
    case Tool::RectangleOriented: {
        const double length = QLineF(p[0], p[1]).length();
        if (length < tiny) {
            return {};
        }
        const QPointF normal = QPointF(p[0].y() - p[1].y(), p[1].x() - p[0].x()) / length;
        const QPointF side = normal * QPointF::dotProduct(normal, p[2] - p[0]);
        if (QLineF(QPointF(), side).length() < tiny) {
            return {};
        }
        return closed({p[0], p[1], p[1] + side, p[0] + side});
    }
    case Tool::Slot: {
        const double length = QLineF(p[0], p[1]).length();
        if (length < tiny) {
            return {};
        }
        const QPointF normal = QPointF(p[0].y() - p[1].y(), p[1].x() - p[0].x()) / length;
        const QPointF side = normal * std::abs(QPointF::dotProduct(normal, p[2] - p[0]));   // to the left of p0 -> p1
        if (QLineF(QPointF(), side).length() < tiny) {
            return {};
        }
        return {line_of(p[0] - side, p[1] - side), arc_of(p[1], p[1] - side, p[1] + side),
                line_of(p[1] + side, p[0] + side), arc_of(p[0], p[0] + side, p[0] - side)};
    }
    case Tool::Hexagon: {
        const QLineF spoke(p[0], p[1]);
        if (spoke.length() < tiny) {
            return {};
        }
        QVector<QPointF> corners;
        const double first = std::atan2(spoke.dy(), spoke.dx());
        for (int i = 0; i < 6; ++i) {
            corners.append(p[0] + spoke.length() * QPointF(std::cos(first + i * kPi / 3), std::sin(first + i * kPi / 3)));
        }
        return closed(corners);
    }
    case Tool::Circle:
        return QLineF(p[0], p[1]).length() > tiny ? QJsonArray{arc_of(p[0], p[1], p[1])} : QJsonArray();
    case Tool::Circle3: {
        const auto center = center_through(p[0], p[1], p[2]);
        return center ? QJsonArray{arc_of(*center, p[0], p[0])} : QJsonArray();
    }
    case Tool::Arc: {
        const auto center = center_through(p[0], p[1], p[2]);
        if (!center) {
            return {};
        }
        const QPointF u = p[1] - p[0], v = p[2] - p[0];
        const bool left = u.x() * v.y() - u.y() * v.x() > 0;   // start, through, end turn counter-clockwise
        return {left ? arc_of(*center, p[0], p[2]) : arc_of(*center, p[2], p[0])};
    }
    case Tool::ArcCenter: {
        const double radius = QLineF(p[0], p[1]).length(), toward = QLineF(p[0], p[2]).length();
        if (radius < tiny || toward < tiny) {
            return {};
        }
        const QPointF end = p[0] + (p[2] - p[0]) * (radius / toward);
        return QLineF(end, p[1]).length() > tiny ? QJsonArray{arc_of(p[0], p[1], end)} : QJsonArray();
    }
    default:
        return {};
    }
}

void NgDrawingStage::click(const QPointF &raw, bool freely) {
    Sheet *sheet = sheet_view();
    const int view = sheet->viewAt(raw);
    switch (tool_) {
    case Tool::EmptyView: {
        begin_tool(Tool::None);
        add_view_clear_of_title_block({{"cmd", "add_drawing_view"}, {"drawing", drawing()}, {"type", "base"}, {"direction", "front"},
                                       {"subject", QJsonObject{{"type", "empty"}}}, {"scale", "1:1"}, {"sheet", workspace_->sheet()}, {"at", pair_of(raw)}});
        return;
    }
    case Tool::Picture: {
        QJsonObject command{{"cmd", "add_drawing_annotation"}, {"drawing", drawing()}, {"type", "image"}, {"image", picture_base64_},
                            {"at", pair_of(raw)}, {"size", QJsonArray{picture_size_.width(), picture_size_.height()}}};
        if (view != 0) {
            command.insert(QStringLiteral("view"), view);
        } else {
            command.insert(QStringLiteral("sheet"), workspace_->sheet());
        }
        begin_tool(Tool::None);
        picture_base64_.clear();
        runModelCommand(command);
        return;
    }
    case Tool::Calibrate: {
        points_.append(raw);
        const int n = points_.size();
        if (n % 2 != 0) {
            say(n == 1 ? QCoreApplication::translate("cadcat", "Click the second point of the horizontal distance") : QCoreApplication::translate("cadcat", "Click the second point of the vertical distance"));
            overlay_->update();
            return;
        }
        bool ok = distance_ != nullptr;
        const double distance = distance_ ? distance_() : QInputDialog::getDouble(this, QCoreApplication::translate("cadcat", "Calibrate Picture"),
                                                                                   QCoreApplication::translate("cadcat", "Real distance between the two points (mm on the part)"), 100, 0.001, 1e6, 3, &ok);
        if (!ok) {
            begin_tool(Tool::None);
            return;
        }
        const NgScalePair pair{points_.at(n - 2), points_.at(n - 1), distance};
        if (n == 2) {
            calibrate_h_ = pair;
            const QString hint = QCoreApplication::translate("cadcat", "Click the first point of a vertical distance (Esc: the horizontal one serves both ways)");
            sheet->setHint(hint);
            say(hint);
            overlay_->update();
            return;
        }
        finish_calibration(pair);
        return;
    }
    case Tool::None:
        return;
    default:
        break;
    }
    const QPointF at = snapped(raw, freely, &snap_kind_);
    pointer_ = at;
    if (tool_ == Tool::Line && chain_arc_ == ChainArc::ThreePoint && !points_.isEmpty() && !arc_through_) {
        if (QLineF(points_.first(), at).length() > 1e-6) {
            arc_through_ = at;
            const QString hint = QCoreApplication::translate("cadcat", "Arc through three points: click its end point");
            sheet->setHint(hint);
            say(hint);
            overlay_->update();
        }
        return;
    }
    if (points_.size() + 1 < clicks_needed()) {
        if (points_.isEmpty()) {
            chain_start_ = at;
        }
        points_.append(at);
    } else {
        const QJsonArray made = figure(at);
        if (made.isEmpty()) {   // (no size yet: the click is waited for again)
            return;
        }
        // It belongs to the active view, else to the view it starts in or runs into, else to the sheet.
        const QPointF first = points_.first();
        figure_view_ = sheet->activeView() != 0 ? sheet->activeView() : sheet->viewAt(first) != 0 ? sheet->viewAt(first) : sheet->viewAt(at);
        const int depth = undo_depth();
        // In a view the figure goes into the view's sketch layer, where the kernel's solver keeps what it joins and what runs along an
        // axis (one command: one step back); on the sheet itself it stays plain lines and arcs.
        const int in_layer = figure_view_ != 0 ? sketch_layer_command(made) : 0;
        if (in_layer < 0) {   // refused (the message is shown): the click is waited for again
            overlay_->update();
            return;
        }
        if (in_layer > 0) {
            chain_arc_ = ChainArc::None;
            arc_through_.reset();
            if (tool_ == Tool::Line && QLineF(at, chain_start_).length() > 1e-6) {
                points_ = {at};
            } else {
                points_.clear();
            }
            sheet->setHint(hint_of(tool_));
            overlay_->update();
            return;
        }
        for (const QJsonValue &each : made) {
            QJsonObject command = each.toObject();
            command.insert(QStringLiteral("cmd"), QStringLiteral("add_drawing_annotation"));
            command.insert(QStringLiteral("drawing"), drawing());
            command.insert(QStringLiteral("width"), pen_width_);
            command.insert(QStringLiteral("pattern"), pen_pattern_);
            if (figure_view_ != 0) {
                command.insert(QStringLiteral("view"), figure_view_);
            } else {
                command.insert(QStringLiteral("sheet"), workspace_->sheet());
            }
            if (!runModelCommand(command)) {
                break;
            }
        }
        if (made.size() > 1) {
            merge_steps(depth, QStringLiteral("Draw"));
        }
        // A line goes on from its end, after an arc with a line again; a click back on the chain's start closes it.
        chain_arc_ = ChainArc::None;
        arc_through_.reset();
        if (tool_ == Tool::Line && QLineF(at, chain_start_).length() > 1e-6) {
            points_ = {at};
        } else {
            points_.clear();
        }
    }
    sheet->setHint(hint_of(tool_));   // (the sheet drawn again takes the line away)
    overlay_->update();
}

// A figure's lines and arcs (sheet mm) as operations on the active view's sketch layer: 1 done, -1 refused, 0 not for a layer (it holds something else).
int NgDrawingStage::sketch_layer_command(const QJsonArray &figure) {
    QJsonArray ops;
    for (const QJsonValue &each : figure) {
        const QJsonObject item = each.toObject();
        const QString type = item.value(QStringLiteral("type")).toString();
        const QJsonArray points = item.value(QStringLiteral("points")).toArray();
        if (type == QLatin1String("line") && points.size() == 2) {
            ops.append(QJsonObject{{"op", "line"}, {"from", points.at(0)}, {"to", points.at(1)}});
        } else if (type == QLatin1String("arc") && points.size() == 3) {
            const auto at = [&](int i) { return QPointF(points.at(i).toArray().at(0).toDouble(), points.at(i).toArray().at(1).toDouble()); };
            if (QLineF(at(1), at(2)).length() < 1e-9) {   // the end where the start is: the whole circle
                ops.append(QJsonObject{{"op", "circle"}, {"center", points.at(0)}, {"radius", QLineF(at(0), at(1)).length()}});
            } else {
                ops.append(QJsonObject{{"op", "arc"}, {"center", points.at(0)}, {"start", points.at(1)}, {"end", points.at(2)}});
            }
        } else {
            return 0;
        }
    }
    if (ops.isEmpty()) {
        return 0;
    }
    // Each curve keeps the pen it is drawn with.
    for (int i = 0; i < ops.size(); ++i) {
        QJsonObject op = ops.at(i).toObject();
        op.insert(QStringLiteral("width"), pen_width_);
        op.insert(QStringLiteral("pattern"), pen_pattern_);
        if (pen_color_.isValid()) {
            op.insert(QStringLiteral("color"), pen_color_.name());
        }
        ops[i] = op;
    }
    const QJsonObject command{{"cmd", "edit_view_sketch"}, {"drawing", drawing()}, {"view", figure_view_}, {"space", "sheet"}, {"ops", ops}};
    return runModelCommand(command) ? 1 : -1;
}

// What the screen shows of a sketch layer's constraints and dimensions: a small mark at the place of each.
// It is painted over the sheet only: the paper, the file and the exports never have it.
void NgDrawingStage::paint_constraint_marks(QPainter &painter, const Sheet *sheet) {
    painter.save();
    painter.setBrush(Qt::NoBrush);
    QFont font = painter.font();
    font.setPixelSize(10);
    painter.setFont(font);
    for (const QJsonValue &view : full_sheet_.value(QStringLiteral("views")).toArray()) {
        for (const QJsonValue &layer : view.toObject().value(QStringLiteral("sketches")).toArray()) {
            if (!layer.toObject().value(QStringLiteral("visible")).toBool(true)) {
                continue;
            }
            for (const QJsonValue &value : layer.toObject().value(QStringLiteral("marks")).toArray()) {
                const QJsonObject mark = value.toObject();
                const QJsonArray at = mark.value(QStringLiteral("at")).toArray();
                if (at.size() != 2) {
                    continue;
                }
                const QPointF p = sheet->toWidget(QPointF(at.at(0).toDouble(), at.at(1).toDouble()));
                const QString type = mark.value(QStringLiteral("type")).toString();
                QString letter;
                if (type == QLatin1String("horizontal")) letter = QStringLiteral("H");
                else if (type == QLatin1String("vertical")) letter = QStringLiteral("V");
                else if (type == QLatin1String("joined")) letter = QStringLiteral("\u2022");
                else if (mark.value(QStringLiteral("dimension")).toBool()) letter = QString::number(mark.value(QStringLiteral("value")).toDouble(), 'g', 5);
                else letter = type.left(1).toUpper();
                painter.setPen(QPen(QColor(200, 70, 0), 1.0));
                const QRectF box(p.x() + 4, p.y() - 14, 8.0 + 6.0 * letter.size(), 12);
                painter.drawRect(box);
                painter.drawText(box, Qt::AlignCenter, letter);
            }
        }
    }
    painter.restore();
}

void NgDrawingStage::paint_over(QPainter &painter) {
    const Sheet *sheet = sheet_view();
    if (sheet == nullptr) {
        return;
    }
    if (!marks_hidden_) {
        paint_constraint_marks(painter, sheet);
    }
    if (tool_ == Tool::None) {
        return;
    }
    painter.setBrush(Qt::NoBrush);
    if (tool_ == Tool::Calibrate) {
        painter.setPen(QPen(QColor(20, 110, 220), 1.4));
        for (int i = 0; i + 1 < points_.size(); i += 2) {
            painter.drawLine(sheet->toWidget(points_.at(i)), sheet->toWidget(points_.at(i + 1)));
        }
        if (points_.size() % 2 != 0) {
            painter.drawLine(sheet->toWidget(points_.last()), sheet->toWidget(pointer_));
        }
        return;
    }
    if (!draws(tool_)) {
        return;
    }
    // The sketcher's look: the figure in hand green, its points as small squares, what the click takes orange.
    const QColor green(30, 175, 60), orange(255, 128, 0);
    painter.setPen(QPen(green, 1.8));
    const QJsonArray made = figure(pointer_);
    if (made.isEmpty() && !points_.isEmpty()) {
        painter.drawLine(sheet->toWidget(points_.last()), sheet->toWidget(pointer_));
    }
    for (const QJsonValue &each : made) {
        const QJsonArray points = each.toObject().value(QStringLiteral("points")).toArray();
        if (points.size() == 2) {
            painter.drawLine(sheet->toWidget(point_of(points.at(0))), sheet->toWidget(point_of(points.at(1))));
            continue;
        }
        const QPointF center = point_of(points.at(0)), start = point_of(points.at(1)) - center, end = point_of(points.at(2)) - center;
        const double from = std::atan2(start.y(), start.x());
        double sweep = std::atan2(end.y(), end.x()) - from;
        while (sweep <= 1e-9) {
            sweep += 2 * kPi;
        }
        const double radius = std::hypot(start.x(), start.y());
        QPolygonF curve;
        for (int i = 0; i <= 96; ++i) {
            const double angle = from + sweep * i / 96;
            curve.append(sheet->toWidget(center + radius * QPointF(std::cos(angle), std::sin(angle))));
        }
        painter.drawPolyline(curve);
    }
    painter.setPen(QPen(green, 1.2));
    for (const QPointF &p : points_) {
        painter.drawRect(QRectF(sheet->toWidget(p) - QPointF(3, 3), QSizeF(6, 6)));
    }
    const QPointF here = sheet->toWidget(pointer_);
    if (snap_kind_ == Snap::Point) {
        painter.setPen(QPen(orange, 1.8));
        painter.drawEllipse(here, 7, 7);
    } else if (snap_kind_ == Snap::Horizontal || snap_kind_ == Snap::Vertical) {
        painter.setPen(orange);
        QFont font = painter.font();
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(here + QPointF(12, -10), snap_kind_ == Snap::Horizontal ? QStringLiteral("H") : QStringLiteral("V"));
    }
}

// ---- DXF and pictures

bool NgDrawingStage::insert_dxf(const QString &given, const QString &given_unit) {
    const QString path = given.isEmpty() ? QFileDialog::getOpenFileName(this, QCoreApplication::translate("cadcat", "Insert DXF"), QString(), QCoreApplication::translate("cadcat", "DXF drawings (*.dxf)")) : given;
    if (path.isEmpty()) {
        return false;
    }
    begin_tool(Tool::None);
    QString unit = given_unit;
    if (unit.isEmpty() && given.isEmpty()) {   // a file that names no unit: the person says which
        try {
            const QJsonObject info = model_.queryObject({{"query", "dxf_info"}, {"path", path}});
            if (info.value(QStringLiteral("unit")).isNull()) {
                const QStringList units{QStringLiteral("mm"), QStringLiteral("cm"), QStringLiteral("m"), QStringLiteral("in"), QStringLiteral("ft")};
                bool ok = false;
                unit = QInputDialog::getItem(this, QCoreApplication::translate("cadcat", "Insert DXF"), QCoreApplication::translate("cadcat", "The file names no unit. Its numbers are in"), units, 0, false, &ok);
                if (!ok) {
                    return false;
                }
            }
        } catch (const std::exception &) {   // (the import says what is wrong with the file)
        }
    }
    const int depth = undo_depth();
    int view = 0;
    if (!add_view_clear_of_title_block({{"cmd", "add_drawing_view"}, {"drawing", drawing()}, {"type", "base"}, {"direction", "front"},
                                        {"subject", QJsonObject{{"type", "empty"}}}, {"scale", "1:1"}, {"sheet", workspace_->sheet()}}, &view)
        || view == 0) {
        return false;
    }
    QJsonObject import{{"cmd", "import_drawing_dxf"}, {"drawing", drawing()}, {"view", view}, {"path", path}};
    if (!unit.isEmpty()) {
        import.insert(QStringLiteral("unit"), unit);
    }
    if (!runModelCommand(import)) {
        runModelCommand({{"cmd", "delete_drawing_view"}, {"drawing", drawing()}, {"view", view}});   // the empty view stays no leftover
        merge_steps(depth, QStringLiteral("Insert DXF"));
        return false;
    }
    // The view's box at 1:1 is the drawing's size in mm: the scale that fits it in the sheet's frame, from the standard series.
    const Sheet *sheet = sheet_view();
    if (const auto *made = sheet->view(view); made != nullptr && made->box.width() > 0 && made->box.height() > 0) {
        const QJsonArray corners = full_sheet_.value(QStringLiteral("frame")).toArray();
        const QSizeF room = corners.size() == 2 ? QRectF(point_of(corners.at(0)), point_of(corners.at(1))).normalized().size() : sheet->sheetSize();
        const double fit = std::min((room.width() - 30) / made->box.width(), (room.height() - 50) / made->box.height());
        static const std::pair<double, const char *> series[] = {{1, "1:1"}, {0.5, "1:2"}, {0.2, "1:5"}, {0.1, "1:10"}, {0.05, "1:20"}, {0.02, "1:50"},
                                                                 {0.01, "1:100"}, {0.005, "1:200"}, {0.002, "1:500"}, {0.001, "1:1000"}};
        for (const auto &[ratio, text] : series) {
            if (ratio <= fit) {
                if (ratio < 1) {
                    runModelCommand({{"cmd", "edit_drawing_view"}, {"drawing", drawing()}, {"view", view}, {"scale", QString::fromLatin1(text)}});
                }
                break;
            }
        }
    }
    // The view's lines grow from its first place: moved so that they stand in the middle of the frame.
    const QJsonArray corners = full_sheet_.value(QStringLiteral("frame")).toArray();
    if (const auto *made = sheet->view(view); made != nullptr && corners.size() == 2) {
        const QPointF middle = QRectF(point_of(corners.at(0)), point_of(corners.at(1))).normalized().center();
        const QPointF shift = middle - made->box.center();
        if (!shift.isNull()) {
            runModelCommand({{"cmd", "edit_drawing_view"}, {"drawing", drawing()}, {"view", view}, {"move", pair_of(shift)}});
        }
    }
    merge_steps(depth, QStringLiteral("Insert DXF"));
    return true;
}

bool NgDrawingStage::insert_picture(const QString &given, double width) {
    const QString path = given.isEmpty() ? QFileDialog::getOpenFileName(this, QCoreApplication::translate("cadcat", "Insert Picture"), QString(), QCoreApplication::translate("cadcat", "Pictures (*.jpg *.jpeg *.png)")) : given;
    if (path.isEmpty()) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        say(QCoreApplication::translate("cadcat", "The file cannot be read"));
        return false;
    }
    QByteArray bytes = file.readAll();
    QImage image = QImage::fromData(bytes);
    if (image.isNull()) {
        say(QCoreApplication::translate("cadcat", "That is no picture"));
        return false;
    }
    const bool known = bytes.startsWith("\x89PNG") || bytes.startsWith("\xff\xd8");
    if (!known || bytes.size() > 3 * 1024 * 1024) {
        if (std::max(image.width(), image.height()) > 3000) {
            image = image.scaled(3000, 3000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        for (int quality = 90; quality >= 40; quality -= 10) {
            bytes.clear();
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            image.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPEG", quality);
            if (bytes.size() <= 3 * 1024 * 1024) {
                break;
            }
        }
    }
    if (width <= 0) {
        bool ok = false;
        width = QInputDialog::getDouble(this, QCoreApplication::translate("cadcat", "Insert Picture"), QCoreApplication::translate("cadcat", "Width on the sheet (mm)"),
                                        std::min(100.0, sheet_view()->sheetSize().width() * 0.3), 1, 5000, 1, &ok);
        if (!ok) {
            return false;
        }
    }
    begin_tool(Tool::Picture);
    picture_base64_ = QString::fromLatin1(bytes.toBase64());
    picture_size_ = QSizeF(width, width * image.height() / image.width());
    return true;
}

namespace {

bool box_of(const QJsonObject &note, QRectF *box) {
    const QJsonArray corners = note.value(QStringLiteral("box")).toArray();
    if (corners.size() != 2) {
        return false;
    }
    *box = QRectF(point_of(corners.at(0)), point_of(corners.at(1))).normalized();   // y up: top() is the lower edge
    return box->width() > 0 && box->height() > 0;
}

// The picture's size in pixels, read from the item its group draws.
QSize pixels_of(const QJsonObject &sheet, int id) {
    const QString name = QStringLiteral("A%1").arg(id);
    for (const QJsonValue &group : sheet.value(QStringLiteral("groups")).toArray()) {
        if (group.toObject().value(QStringLiteral("id")).toString() != name) {
            continue;
        }
        for (const QJsonValue &item : group.toObject().value(QStringLiteral("items")).toArray()) {
            const QString data = item.toObject().value(QStringLiteral("image")).toString();
            if (!data.isEmpty()) {
                return QImage::fromData(QByteArray::fromBase64(data.toLatin1())).size();
            }
        }
    }
    return {};
}

} // namespace

void NgDrawingStage::picture_size(int id) {
    QRectF box;
    if (id == 0) {
        id = selected_annotation(QStringLiteral("image"));
    }
    if (id == 0 || !box_of(annotation(id), &box)) {
        say(QCoreApplication::translate("cadcat", "Click a picture first"));
        return;
    }
    bool ok = false;
    const double width = QInputDialog::getDouble(this, QCoreApplication::translate("cadcat", "Picture Size"), QCoreApplication::translate("cadcat", "Width on the sheet (mm)"), box.width(), 1, 5000, 1, &ok);
    if (ok) {
        runModelCommand({{"cmd", "edit_drawing_annotation"}, {"drawing", drawing()}, {"annotation", id},
                         {"size", QJsonArray{width, width * box.height() / box.width()}}});
    }
}

void NgDrawingStage::begin_calibrate(int id) {
    if (id == 0) {
        id = selected_annotation(QStringLiteral("image"));
    }
    if (id == 0) {
        say(QCoreApplication::translate("cadcat", "Click a picture first"));
        return;
    }
    QRectF box;
    if (!box_of(annotation(id), &box) || pixels_of(full_sheet_, id).isEmpty()) {
        say(QCoreApplication::translate("cadcat", "This picture cannot be calibrated (it is not a PNG or JPEG)"));
        return;
    }
    begin_tool(Tool::Calibrate);
    calibrate_id_ = id;
}

void NgDrawingStage::finish_calibration(const std::optional<NgScalePair> &vertical) {
    const int id = calibrate_id_;
    const std::optional<NgScalePair> horizontal = calibrate_h_;
    begin_tool(Tool::None);
    const QJsonObject note = annotation(id);
    QRectF box;
    if (!horizontal || !box_of(note, &box)) {
        return;
    }
    // The paper length of one millimetre on the part in the view the picture stands on ("1:2" is 0.5; on the sheet itself, 1).
    double ratio = 1.0;
    if (const auto *view = sheet_view()->view(note.value(QStringLiteral("view")).toInt())) {
        const QStringList parts = view->json.value(QStringLiteral("scale_text")).toString().split(QLatin1Char(':'));
        if (parts.size() == 2 && parts.at(1).toDouble() > 0) {
            ratio = parts.at(0).toDouble() / parts.at(1).toDouble();
        }
    }
    const double tolerance = QSettings().value(QStringLiteral("drawing/calibration_tolerance"), 0.3).toDouble();
    QString problem;
    const std::optional<NgCalibration> result = calibrate_picture(box, pixels_of(full_sheet_, id), *horizontal, vertical, ratio, tolerance, &problem);
    if (!result) {
        say(problem);
        return;
    }
    if (runModelCommand({{"cmd", "edit_drawing_annotation"}, {"drawing", drawing()}, {"annotation", id}, {"at", pair_of(result->at)},
                         {"size", QJsonArray{result->size.width(), result->size.height()}}})) {
        say(!vertical ? QCoreApplication::translate("cadcat", "Picture scaled by one distance (both axes alike)")
            : result->affinity ? QCoreApplication::translate("cadcat", "The axes differ by %1 %: the picture is stretched by each axis (affinity)").arg(result->difference, 0, 'f', 2)
                               : QCoreApplication::translate("cadcat", "The axes differ by %1 %: averaged, the picture keeps its proportions").arg(result->difference, 0, 'f', 2));
    }
}

// ---- The pen of the graphic bar

bool NgDrawingStage::sketch_selected() const {
    return drawn_type(annotation(selected_annotation()).value(QStringLiteral("type")).toString());
}

void NgDrawingStage::set_pen(const QString &width, const QString &pattern) {
    if (!width.isEmpty()) {
        pen_width_ = width;
    }
    if (!pattern.isEmpty()) {
        pen_pattern_ = pattern;
    }
    const int id = selected_annotation();
    const QString type = annotation(id).value(QStringLiteral("type")).toString();
    if (type == QLatin1String("line") || type == QLatin1String("arc")) {
        QJsonObject command{{"cmd", "edit_drawing_annotation"}, {"drawing", drawing()}, {"annotation", id}};
        if (!width.isEmpty()) {
            command.insert(QStringLiteral("width"), width);
        }
        if (!pattern.isEmpty()) {
            command.insert(QStringLiteral("pattern"), pattern);
        }
        runModelCommand(command);
    }
    changed();
}

void NgDrawingStage::set_color(const QColor &color) {
    pen_color_ = color;
    if (sketch_selected()) {
        runModelCommand({{"cmd", "edit_drawing_annotation"}, {"drawing", drawing()}, {"annotation", selected_annotation()},
                         {"color", color.isValid() ? color.name() : QString()}});
    }
    changed();
}

// ---- The hidden space, the layers and the frames

void NgDrawingStage::hide_selected() {
    Sheet *sheet = sheet_view();
    const QList<int> views = sheet->selectedViews();
    const QList<int> notes = sheet->selectedAnnotations();
    if (views.isEmpty() && notes.isEmpty()) {
        say(QCoreApplication::translate("cadcat", "Hide/Show: select a view or an annotation first (Swap shows what is hidden)"));
        return;
    }
    const auto toggle = [](QSet<int> &set, const QList<int> &ids) {
        for (const int id : ids) {
            if (!set.remove(id)) {
                set.insert(id);
            }
        }
    };
    toggle(hidden_views_, views);
    toggle(hidden_notes_, notes);
    sheet->clearSelection();
    refresh();
    if (hidden_changed) {
        hidden_changed();
    }
    say(QCoreApplication::translate("cadcat", "%1 hidden element(s); Swap visible space shows them").arg(hidden_views_.size() + hidden_notes_.size()));
    changed();
}

void NgDrawingStage::set_swapped(bool on) {
    swapped_ = on;
    if (Sheet *sheet = sheet_view()) {
        sheet->clearSelection();
    }
    refresh();
    say(on ? QCoreApplication::translate("cadcat", "The hidden space: select an element and press Hide/Show to bring it back") : QString());
    changed();
}

QJsonObject NgDrawingStage::hidden_state() const {
    QJsonArray views, notes;
    for (const int id : hidden_views_) {
        views.append(id);
    }
    for (const int id : hidden_notes_) {
        notes.append(id);
    }
    if (views.isEmpty() && notes.isEmpty()) {
        return {};
    }
    return {{"views", views}, {"notes", notes}};
}

void NgDrawingStage::set_hidden_state(const QJsonObject &state) {
    hidden_views_.clear();
    hidden_notes_.clear();
    for (const QJsonValue &id : state.value(QStringLiteral("views")).toArray()) {
        hidden_views_.insert(id.toInt());
    }
    for (const QJsonValue &id : state.value(QStringLiteral("notes")).toArray()) {
        hidden_notes_.insert(id.toInt());
    }
    refresh();
}

QJsonObject NgDrawingStage::shown_sheet(const QJsonObject &given) {
    full_sheet_ = given;
    if (!tree_waiting_) {   // (once the sheet view has taken it)
        tree_waiting_ = true;
        QTimer::singleShot(0, this, [this] { rebuild_tree(); });
    }
    QJsonObject sheet = given;
    QSet<QString> gone;           // groups left out, by id
    QVector<QRectF> gone_labels;  // where the labels of views left out stand (their groups have no id)
    QJsonArray views;
    QSet<int> hidden_views;
    for (const QJsonValue &value : given.value(QStringLiteral("views")).toArray()) {
        const QJsonObject view = value.toObject();
        const bool hidden = hidden_views_.contains(view.value(QStringLiteral("id")).toInt());
        if (hidden) {
            hidden_views.insert(view.value(QStringLiteral("id")).toInt());
        }
        if (hidden == swapped_) {
            views.append(view);
            continue;
        }
        gone.insert(view.value(QStringLiteral("group")).toString());
        const QJsonArray label = view.value(QStringLiteral("label_box")).toArray();
        if (label.size() == 2) {
            gone_labels.append(QRectF(point_of(label.at(0)), point_of(label.at(1))).normalized().adjusted(-1, -1, 1, 1));
        }
    }
    QJsonArray notes;
    for (const QJsonValue &value : given.value(QStringLiteral("annotations")).toArray()) {
        const QJsonObject note = value.toObject();
        const bool hidden = hidden_notes_.contains(note.value(QStringLiteral("id")).toInt()) || hidden_views.contains(note.value(QStringLiteral("view")).toInt());
        const bool drawn = drawn_type(note.value(QStringLiteral("type")).toString()) || note.value(QStringLiteral("type")).toString() == QLatin1String("image");
        if (hidden == swapped_ && (layer_drawn_ || !drawn)) {
            notes.append(note);
        } else {
            gone.insert(QStringLiteral("A%1").arg(note.value(QStringLiteral("id")).toInt()));
        }
    }
    QJsonArray groups;
    for (const QJsonValue &value : given.value(QStringLiteral("groups")).toArray()) {
        QJsonObject group = value.toObject();
        const QString kind = group.value(QStringLiteral("class")).toString();
        const QString id = group.value(QStringLiteral("id")).toString();
        if ((!id.isEmpty() && gone.contains(id)) || (!sheet_frame_ && (kind == QLatin1String("frame") || kind == QLatin1String("title-block")))
            || (!layer_model_ && kind == QLatin1String("view"))) {
            continue;
        }
        if (kind == QLatin1String("view-label")) {
            const QJsonArray items = group.value(QStringLiteral("items")).toArray();
            const QPointF at = point_of(items.at(0).toObject().value(QStringLiteral("at")));
            if (std::any_of(gone_labels.cbegin(), gone_labels.cend(), [&at](const QRectF &box) { return box.contains(at); })) {
                continue;
            }
        }
        if (!layer_hidden_ && kind == QLatin1String("view")) {
            QJsonArray items;
            for (const QJsonValue &item : group.value(QStringLiteral("items")).toArray()) {
                if (item.toObject().value(QStringLiteral("pen")).toString() != QLatin1String("hidden")) {
                    items.append(item);
                }
            }
            group.insert(QStringLiteral("items"), items);
        }
        groups.append(group);
    }
    sheet.insert(QStringLiteral("views"), views);
    sheet.insert(QStringLiteral("annotations"), notes);
    sheet.insert(QStringLiteral("groups"), groups);
    return sheet;
}

void NgDrawingStage::set_frames_shown(bool on) {
    frames_ = on;
    QSettings().setValue(QStringLiteral("drawing/frames"), on);
    if (Sheet *sheet = sheet_view()) {
        sheet->showFrames = on;
        sheet->update();
    }
}

void NgDrawingStage::set_sheet_frame_shown(bool on) {
    sheet_frame_ = on;
    QSettings().setValue(QStringLiteral("drawing/sheet_frame"), on);
    refresh();
}

void NgDrawingStage::set_layers(bool model, bool drawn, bool hidden) {
    const bool turned_on = hidden && !layer_hidden_;
    layer_model_ = model;
    layer_drawn_ = drawn;
    layer_hidden_ = hidden;
    QSettings settings;
    settings.setValue(QStringLiteral("drawing/layer_model"), model);
    settings.setValue(QStringLiteral("drawing/layer_drawn"), drawn);
    settings.setValue(QStringLiteral("drawing/layer_hidden"), hidden);
    refresh();
    if (!turned_on) {
        return;
    }
    // No view draws hidden edges: the views that can (not an isometric view or a section) are asked to.
    const bool any = QJsonDocument(full_sheet_).toJson(QJsonDocument::Compact).contains("\"pen\":\"hidden\"");
    if (any) {
        return;
    }
    const int depth = undo_depth();
    for (const auto &view : sheet_view()->views()) {
        if (view.type == QLatin1String("base") || view.type == QLatin1String("projected")) {
            runModelCommand({{"cmd", "edit_drawing_view"}, {"drawing", drawing()}, {"view", view.id}, {"style", QJsonObject{{"hidden_lines", true}}}});
        }
    }
    merge_steps(depth, QStringLiteral("Show hidden edges"));
}

// ---- The tree

namespace {

constexpr int kKind = Qt::UserRole;
constexpr int kId = Qt::UserRole + 1;

QTreeWidgetItem *tree_item(QTreeWidgetItem *parent, const QString &text, const char *kind, int id) {
    auto *item = new QTreeWidgetItem(parent, QStringList{text});
    item->setData(0, kKind, QString::fromLatin1(kind));
    item->setData(0, kId, id);
    return item;
}

// "1  front  (1:2)", "3  section A  (1:1)".
QString view_title(const QJsonObject &view) {
    const QString type = view.value(QStringLiteral("type")).toString();
    QString shown = type;
    if (view.value(QStringLiteral("subject")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("empty")) {
        shown = QCoreApplication::translate("cadcat", "empty view");
    } else if (type == QLatin1String("base") && view.value(QStringLiteral("direction")).isString()) {
        shown = view.value(QStringLiteral("direction")).toString();
    }
    const QString letter = view.value(QStringLiteral("label")).toString();
    if (!letter.isEmpty() && (type == QLatin1String("section") || type == QLatin1String("detail"))) {
        shown += QLatin1Char(' ') + letter;
    }
    return QStringLiteral("%1  %2  (%3)").arg(view.value(QStringLiteral("id")).toInt()).arg(shown, view.value(QStringLiteral("scale_text")).toString());
}

QString note_title(const QJsonObject &note) {
    static const QStringList dimensions{QStringLiteral("linear"), QStringLiteral("angle"), QStringLiteral("radius"), QStringLiteral("diameter"), QStringLiteral("ordinate")};
    const QString type = note.value(QStringLiteral("type")).toString();
    QString kind = dimensions.contains(type) ? QCoreApplication::translate("cadcat", "Dimension") : type == QLatin1String("image") ? QCoreApplication::translate("cadcat", "Picture") : type;
    kind.replace(QLatin1Char('_'), QLatin1Char(' '));
    if (!kind.isEmpty()) {
        kind[0] = kind[0].toUpper();
    }
    const QString label = note.value(QStringLiteral("label")).toString();
    return label.isEmpty() || label == type ? QStringLiteral("%1 %2").arg(kind).arg(note.value(QStringLiteral("id")).toInt())
                                            : QStringLiteral("%1  %2").arg(kind, label);
}

} // namespace

void NgDrawingStage::setup_tree() {
    Sheet *sheet = sheet_view();
    if (sheet == nullptr) {
        return;
    }
    QObject::connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this, sheet] {
        if (tree_busy_ || tree_->selectedItems().isEmpty()) {
            return;
        }
        const QTreeWidgetItem *item = tree_->selectedItems().first();
        const QString kind = item->data(0, kKind).toString();
        const int id = item->data(0, kId).toInt();
        tree_busy_ = true;
        if (kind == QLatin1String("view")) {
            sheet->selectView(id);
        } else if (kind == QLatin1String("note")) {
            sheet->selectAnnotation(id);
        }
        tree_busy_ = false;
        if (kind == QLatin1String("sheet") && id != workspace_->sheet()) {
            QTimer::singleShot(0, this, [this, id] { workspace_->chooseSheet(id); });
        }
        changed();
    });
    // The menu and the dialog the sheet gives for the same element.
    QObject::connect(tree_, &QWidget::customContextMenuRequested, this, [this, sheet](const QPoint &where) {
        QTreeWidgetItem *item = tree_->itemAt(where);
        const QString kind = item != nullptr ? item->data(0, kKind).toString() : QString();
        if (kind == QLatin1String("view") || kind == QLatin1String("note")) {
            tree_->setCurrentItem(item);
            emit sheet->contextMenuRequested(QPointF(), tree_->viewport()->mapToGlobal(where));
        } else if (kind == QLatin1String("sheet")) {
            const int index = item->data(0, kId).toInt();
            const QPoint at = tree_->viewport()->mapToGlobal(where);
            // The menu may delete the item: not from inside the tree's own signal.
            QTimer::singleShot(0, this, [this, index, at] { workspace_->openSheetMenu(index, at); });
        }
    });
    QObject::connect(tree_, &QTreeWidget::itemDoubleClicked, this, [sheet](QTreeWidgetItem *item) {
        if (item->data(0, kKind).toString() == QLatin1String("note")) {
            emit sheet->annotationDoubleClicked(item->data(0, kId).toInt());
        }
    });
    auto *remove = new QShortcut(QKeySequence::Delete, tree_);
    remove->setContext(Qt::WidgetShortcut);
    QObject::connect(remove, &QShortcut::activated, this, [this] { remove_selected(); });
    const auto follow = [this] { tree_follows(); };
    QObject::connect(sheet, &Sheet::viewSelected, this, follow);
    QObject::connect(sheet, &Sheet::annotationSelected, this, follow);
    QObject::connect(sheet, &Sheet::selectionChanged, this, follow);
}

// The sheets of the drawing; under the one shown its views (a view under the one it comes from) and their annotations. What is
// hidden is listed too, in grey.
void NgDrawingStage::rebuild_tree() {
    tree_waiting_ = false;
    tree_busy_ = true;
    QSet<QString> folded;
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
        if ((*it)->childCount() > 0 && !(*it)->isExpanded()) {
            folded.insert((*it)->data(0, kKind).toString() + QString::number((*it)->data(0, kId).toInt()));
        }
    }
    tree_->clear();
    const QJsonArray views = full_sheet_.value(QStringLiteral("views")).toArray();
    const QJsonArray notes = full_sheet_.value(QStringLiteral("annotations")).toArray();
    const auto grey = [](QTreeWidgetItem *item) { item->setForeground(0, QColor(150, 150, 150)); };
    const auto add_notes = [&](QTreeWidgetItem *parent, int view) {
        // The lines, arcs and texts drawn in a view (a DXF file gives thousands) hang from one node of their own.
        QTreeWidgetItem *drawn = nullptr;
        for (const QJsonValue &value : notes) {
            const QJsonObject note = value.toObject();
            if (note.value(QStringLiteral("view")).toInt() != view) {
                continue;
            }
            const bool own = view != 0 && drawn_type(note.value(QStringLiteral("type")).toString());
            if (own && drawn == nullptr) {
                drawn = tree_item(parent, QString(), "group", view);
            }
            const int id = note.value(QStringLiteral("id")).toInt();
            QTreeWidgetItem *item = tree_item(own ? drawn : parent, note_title(note), "note", id);
            if (hidden_notes_.contains(id) || hidden_views_.contains(view)) {
                grey(item);
            }
            if (note.value(QStringLiteral("broken")).toBool()) {
                item->setText(0, item->text(0) + QStringLiteral("  !"));
                item->setForeground(0, QColor(0xd0, 0x20, 0x20));
                item->setToolTip(0, note.value(QStringLiteral("error")).toString());
            }
        }
        if (drawn != nullptr) {
            drawn->setText(0, QCoreApplication::translate("cadcat", "Drawn lines, arcs and texts (%1)").arg(drawn->childCount()));
        }
    };
    const QJsonArray sheets = workspace_->sheets();
    for (int index = 0; index < sheets.size(); ++index) {
        auto *top = new QTreeWidgetItem(tree_, QStringList{sheets.at(index).toObject().value(QStringLiteral("name")).toString()});
        top->setData(0, kKind, QStringLiteral("sheet"));
        top->setData(0, kId, index);
        if (index != workspace_->sheet()) {
            continue;
        }
        QFont bold = top->font(0);
        bold.setBold(true);
        top->setFont(0, bold);
        QHash<int, QTreeWidgetItem *> placed;
        QVector<QJsonObject> waiting;
        for (const QJsonValue &value : views) {
            waiting.append(value.toObject());
        }
        const auto add_view = [&](const QJsonObject &view, QTreeWidgetItem *parent) {
            const int id = view.value(QStringLiteral("id")).toInt();
            QTreeWidgetItem *item = tree_item(parent, view_title(view), "view", id);
            if (hidden_views_.contains(id)) {
                grey(item);
            }
            placed.insert(id, item);
            add_notes(item, id);
        };
        while (!waiting.isEmpty()) {   // a view comes after the one it comes from
            int at = 0;
            while (at < waiting.size() && waiting.at(at).value(QStringLiteral("parent")).toInt() != 0
                   && !placed.contains(waiting.at(at).value(QStringLiteral("parent")).toInt())) {
                ++at;
            }
            const bool orphan = at == waiting.size();   // a parent that is not on this sheet: the view hangs from the sheet
            const QJsonObject view = waiting.takeAt(orphan ? 0 : at);
            const int parent = view.value(QStringLiteral("parent")).toInt();
            add_view(view, !orphan && parent != 0 ? placed.value(parent) : top);
        }
        add_notes(top, 0);
    }
    tree_->expandAll();
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {   // what was folded stays so, and thousands of drawn lines
        const bool crowd = (*it)->data(0, kKind).toString() == QLatin1String("group") && (*it)->childCount() > 12;
        if (crowd || folded.contains((*it)->data(0, kKind).toString() + QString::number((*it)->data(0, kId).toInt()))) {
            (*it)->setExpanded(false);
        }
    }
    tree_busy_ = false;
    tree_follows();
}

void NgDrawingStage::tree_follows() {
    const Sheet *sheet = sheet_view();
    if (tree_busy_ || sheet == nullptr) {
        return;
    }
    tree_busy_ = true;
    tree_->clearSelection();
    const QList<int> views = sheet->selectedViews();
    const QList<int> notes = sheet->selectedAnnotations();
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
        const QString kind = (*it)->data(0, kKind).toString();
        const int id = (*it)->data(0, kId).toInt();
        if ((kind == QLatin1String("view") && views.contains(id)) || (kind == QLatin1String("note") && notes.contains(id))) {
            (*it)->setSelected(true);
            tree_->scrollToItem(*it);
        }
    }
    tree_busy_ = false;
}

// ---- Printing

// A page of the sheet's own format: what is drawn at 1:1 on it is what the sheet says. What is hidden on the screen stays off the paper.
bool NgDrawingStage::print_to(QPrinter &printer) {
    Sheet *sheet = sheet_view();
    if (sheet == nullptr || sheet->sheetSize().isEmpty()) {
        return false;
    }
    const QSizeF size = sheet->sheetSize();
    printer.setPageSize(QPageSize(size, QPageSize::Millimeter));
    printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
    QPainter painter;
    if (!painter.begin(&printer)) {
        return false;
    }
    const QRectF page = printer.pageRect(QPrinter::DevicePixel);
    sheet->renderSheet(painter, QRectF(page.topLeft(), QSizeF(page.width(), page.width() * size.height() / size.width())));
    painter.end();
    return true;
}

void NgDrawingStage::print_sheet() {
    QPrinter printer(QPrinter::HighResolution);
    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Print Sheet"));
    if (dialog.exec() == QDialog::Accepted && !print_to(printer)) {
        say(QCoreApplication::translate("cadcat", "The sheet could not be printed"));
    }
}

} // namespace cadcat
