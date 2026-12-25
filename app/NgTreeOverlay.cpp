// SPDX-License-Identifier: MIT

#include "NgTreeOverlay.hpp"

#include <QMdiArea>
#include <QMdiSubWindow>
#include <QRegion>

#include <QPointer>

#include "NgIcons.hpp"
#include "NgTreeModel.hpp"

#include "NgTreeLines.hpp"

#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QContextMenuEvent>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QSettings>
#include <QRegion>
#include <QTimer>
#include <QWheelEvent>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace cadcat {

namespace {
const int kIndent = 18;   // one level of the tree
const int kBox = 9;       // its edge, the classic little square
const int kRowPad = 4;    // the row's air above and below its font

} // namespace

namespace {
QVector<QPointer<QWidget>> &windows_above() {
    static QVector<QPointer<QWidget>> windows;
    return windows;
}
} // namespace

void NgTreeOverlay::keep_above(QWidget *window) {
    windows_above().append(window);
}

NgTreeOverlay::NgTreeOverlay(QWidget *view)
    : QWidget(view, Qt::Tool | Qt::FramelessWindowHint) {
    // Classic CAD draws its tree inside the viewport. Windows will not layer a
    // child window - SetWindowLongPtr for WS_EX_LAYERED is refused on one,
    // which is why a child layer with a color key came to the screen as a
    // black card - so the layer is a window of its own, frameless and
    // owned by the document window. Qt gives such a window per-pixel
    // alpha, and it follows the view wherever the MDI window moves. The
    // keyboard and the wheel belong to the 3D view, not to the tree.
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);
    if (QApplication *app = qApp) {
        app->installNativeEventFilter(this);   // WM_MOUSEACTIVATE, see below
    }
}

void NgTreeOverlay::apply_placement() {
    const QSettings settings;
    const QString mode = settings.value(QStringLiteral("look/tree/placement"), QStringLiteral("view")).toString();
    const Placement want = mode == QLatin1String("panel") ? Placement::Panel : mode == QLatin1String("window") ? Placement::Window : Placement::OverView;
    side_ = settings.value(QStringLiteral("look/tree/side"), QStringLiteral("left")).toString() == QLatin1String("right") ? Side::Right : Side::Left;
    if (want != placement_) {
        const bool was_window = placement_ == Placement::Window;
        const bool is_window = want == Placement::Window;
        placement_ = want;
        clearMask();
        if (was_window != is_window) {
            // A window with a frame cannot be see-through; the layer can: the flags are changed, the window is made anew.
            const bool shown = isVisible();
            setWindowFlags(is_window ? (Qt::Tool | Qt::CustomizeWindowHint | Qt::WindowTitleHint) : (Qt::Tool | Qt::FramelessWindowHint));
            setAttribute(Qt::WA_TranslucentBackground, !is_window);
            setAttribute(Qt::WA_ShowWithoutActivating);
            setWindowTitle(QCoreApplication::translate("cadcat", "Tree"));
            window_placed_ = false;
            if (shown && !blocked_) {
                show();
            }
        }
    }
    relayout();
}

void NgTreeOverlay::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (placement_ == Placement::Window) {
        relayout();   // the person made the window larger or smaller: the rows follow
    }
}

NgTreeOverlay::~NgTreeOverlay() {
    if (QApplication *app = qApp) {
        app->removeNativeEventFilter(this);
    }
}

bool NgTreeOverlay::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    if (eventType != "windows_generic_MSG" || result == nullptr) {
        return false;
    }
    const MSG *msg = reinterpret_cast<const MSG *>(message);
    if (msg->message == WM_MOUSEACTIVATE && msg->hwnd == reinterpret_cast<HWND>(winId())) {
        // A click on a window that is not the active one is Windows' way
        // of activating it, and the click itself is thrown away. The
        // layer never wants the activation - the document window keeps
        // it - so the answer says so and the click lands on its row.
        *result = MA_NOACTIVATE;
        return true;
    }
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
    Q_UNUSED(result);
#endif
    return false;
}

bool NgTreeOverlay::event(QEvent *event) {
    // Told of a modal dialog (the system's file dialogs too): raising the layer then would draw the tree across it.
    if (event->type() == QEvent::WindowBlocked) {
        blocked_ = true;
    } else if (event->type() == QEvent::WindowUnblocked) {
        blocked_ = false;
        QTimer::singleShot(0, this, &NgTreeOverlay::relayout);
    }
    return QWidget::event(event);
}

bool NgTreeOverlay::eventFilter(QObject *watched, QEvent *event) {
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::WindowStateChange:
        relayout();   // the view moved or changed size: so did its tree
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void NgTreeOverlay::set_model(QAbstractItemModel *model) {
    model_ = model;
    // A rebuilt tree is a cleared and filled model; the layer answers as
    // soon as the event loop settles, once for the whole rebuild.
    const auto queue = [this] { QTimer::singleShot(0, this, &NgTreeOverlay::relayout); };
    connect(model, &QAbstractItemModel::modelReset, this, queue);
    connect(model, &QAbstractItemModel::rowsInserted, this, queue);
    connect(model, &QAbstractItemModel::rowsRemoved, this, queue);
    connect(model, &QAbstractItemModel::layoutChanged, this, queue);
}

// The part of the view (in its own coordinates) that no other document window lies over and that the documents' area
// shows.
QRegion NgTreeOverlay::uncovered(const QWidget *view) {
    QRegion open(view->rect());
    const QMdiSubWindow *mine = nullptr;
    for (QWidget *w = view->parentWidget(); w != nullptr && mine == nullptr; w = w->parentWidget()) {
        mine = qobject_cast<QMdiSubWindow *>(w);
    }
    const QMdiArea *area = mine != nullptr ? mine->mdiArea() : nullptr;
    if (area == nullptr) {
        return open;
    }
    const auto in_view = [view](const QWidget *w) { return QRect(view->mapFromGlobal(w->mapToGlobal(QPoint(0, 0))), w->size()); };
    open &= in_view(area->viewport());
    const QList<QMdiSubWindow *> order = area->subWindowList(QMdiArea::StackingOrder);
    for (qsizetype i = order.indexOf(const_cast<QMdiSubWindow *>(mine)) + 1; i > 0 && i < order.size(); ++i) {
        if (order.at(i)->isVisible()) {
            open -= in_view(order.at(i));
        }
    }
    return open;
}

void NgTreeOverlay::relayout() {
    QWidget *view = parentWidget();
    if (view == nullptr) {
        return;
    }
    const QRect area = view->rect();
    // The layer stands on the view's face, so it has to know when the
    // view moves. The tree is made before the window it lands in, so the
    // windows above the view are taken as they appear, once each.
    for (QWidget *w = view; w != nullptr; w = w->parentWidget()) {
        if (!watched_.contains(w)) {
            watched_.insert(w);
            w->installEventFilter(this);
        }
    }
    const bool windowed = placement_ == Placement::Window;
    const bool panel = placement_ == Placement::Panel;
    if (windowed && !window_placed_) {   // the first place of the window: over the view's right side, as large as is handy
        const int w = 260;
        const int h = qMax(160, qMin(520, area.height() - 60));
        setGeometry(QRect(view->mapToGlobal(QPoint(qMax(0, area.width() - w - 20), 40)), QSize(w, h)));
        window_placed_ = true;
    }
    const int width = windowed ? qMax(140, this->width()) : panel ? qBound(180, area.width() / 4, 300) : qMin(250, qMax(140, area.width() / 3));
    const int room = windowed ? this->height() : panel ? area.height() : area.height() - 12;   // the height the rows may fill
    layout(width);
    // Taller than the view: the rows scroll (the wheel), and the last one can be brought into view.
    const int content = rows_.isEmpty() ? 60 : rows_.back().strip.bottom() + scroll_ + 5;
    const int most = qMax(0, content - room);
    overflows_ = most > 0;
    scroll_most_ = most;
    if (scroll_ > most || scroll_ < 0) {
        scroll_ = qBound(0, scroll_, most);
        layout(width);
    }
    const int height = windowed ? this->height() : panel ? area.height()
                       : overflows_ ? qMax(60, area.height() - 12)   // the bar stays one length while the rows move under it
                                                       : qBound(60, rows_.isEmpty() ? 60 : rows_.back().strip.bottom() + 5, area.height() - 12);
    // A view that is not on the screen - a minimized or closed document -
    // keeps no tree floating over the desktop.
    const QRegion open = uncovered(view);
    if (!view->isVisible() || (open.isEmpty() && !windowed)) {
        hide();
        return;
    }
    // The tree hugs the view's left edge the way the classic stands at it -
    // 6 px of the view's ground showing around it - and it is as tall as
    // its open rows, no more. The layer is a window of its own, so the
    // place is measured in screen coordinates from the view's corner.
    const bool right = side_ == Side::Right;
    const QPoint origin = panel ? QPoint(right ? area.width() - width : 0, 0) : QPoint(right ? qMax(6, area.width() - width - 6) : 6, 6);
    if (!windowed) {
        setGeometry(QRect(view->mapToGlobal(origin), QSize(width, height)));
    }
    if (!blocked_) {
        show();
        raise();   // OCCT paints out of Qt's order; the layer stays up
        for (const QPointer<QWidget> &window : windows_above()) {
            if (window != nullptr && window->isVisible()) {
                window->raise();   // ... but never over a floating window
            }
        }
    }

    // The window region (the mask) is exactly what the tree draws: each row's text box, its
    // [+]/[-] box and its connector lines (a few pixels wide). Everywhere else - the gaps, the
    // space beside a short name, the ground between rows - the layer does not exist, neither to
    // the eye nor to the mouse, so a click or a drag there goes to the model behind the tree.
    // Only the rows on the screen: a window region made of every row of a large assembly took seconds to build and set.
    if (windowed) {   // a window of its own: no region, the whole of it is the tree's
        update();
        return;
    }
    QRegion ground;
    if (panel) {
        ground = QRegion(QRect(0, 0, width, height));
    }
    for (const Row &row : rows_) {
        if (panel) {
            break;   // the strip is whole: what the rows draw lies on it
        }
        if (row.strip.bottom() < 0 || row.strip.top() > height) {
            continue;
        }
        ground += row.label;
        if (row.toggle.isValid()) {
            ground += row.toggle.adjusted(-2, -2, 2, 2);
        }
        for (const QLine &line : connector_lines(row)) {
            ground += QRect(line.p1(), line.p2()).normalized().adjusted(-1, -1, 1, 1);
        }
    }
    if (overflows_) {
        ground += QRect(0, 0, kBarWidth, height);
    }
    ground &= open.translated(-origin);   // never over another document window
    if (ground.isEmpty()) {
        hide();
        return;
    }
    setMask(ground);
    update();
}

void NgTreeOverlay::set_dark_ink(bool dark) {
    if (dark != dark_ink_) {
        dark_ink_ = dark;
        update();
    }
}

void NgTreeOverlay::set_icon_size(int px) {
    if (px == icon_px_) {
        return;
    }
    icon_px_ = px;
    relayout();
}

void NgTreeOverlay::layout(int width) {
    rows_.clear();
    if (model_ == nullptr) {
        return;
    }
    const int row_height = fontMetrics().height() + kRowPad;
    int y = -scroll_;
    // continues[level]: the node at that level has siblings below its
    // own subtree, so that level's vertical line runs on past it.
    QVector<bool> continues;
    const auto walk = [&](auto &&self, const QModelIndex &parent, int depth) -> void {
        const int count = model_->rowCount(parent);
        for (int r = 0; r < count; ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            Row row;
            row.index = child;
            row.name = child.data(Qt::DisplayRole).toString();
            row.path = path_of(child);
            row.depth = depth;
            row.last = (r == count - 1);   // the parent's line ends at it
            // As in classic CAD: the children's vertical line runs under the parent's icon, and a child's
            // [+]/[-] box sits on that very line, the icon just behind it.
            row.axis = depth > 0 ? child_axis(depth - 1) : 0;
            row.parent_axis = row.axis;
            // The ancestor lines that run on past this row (NgTreeLines.hpp, tested).
            for (const int level : guide_levels(depth, continues)) {
                row.guides.append(child_axis(level));
            }
            row.has_children = model_->hasChildren(child);
            row.foreground = child.data(Qt::ForegroundRole);
            if (row.has_children && depth > 0 && !is_open(row.path) && child.data(BelowRole).isValid()) {
                row.foreground = QBrush(qvariant_cast<QColor>(child.data(BelowRole)));
            }
            row.font = child.data(Qt::FontRole);
            const int x_text = depth * kIndent + text_at();
            const QFont row_font = row.font.canConvert<QFont>()
                                       ? qvariant_cast<QFont>(row.font)
                                       : QFont(font());
            const int edge = qMin(width - 2,
                                  x_text + QFontMetrics(row_font).horizontalAdvance(row.name) + 12);
            row.strip = QRect(0, y, edge, row_height);
            // The text's own box, a little air around it: what the row paints and answers clicks on.
            const int text_width = QFontMetrics(row_font).horizontalAdvance(row.name);
            // The row's own box starts at its icon and ends after its text: icon and text are one target.
            const int x_icon = depth * kIndent + kIconAt;
            row.label = QRect(x_icon - 3, y + 1, qMin(x_text - x_icon + text_width + 8, edge - (x_icon - 3)),
                              row_height - 2);
            row.icon = child.data(Qt::DecorationRole).toString();
            row.state_dim = child.data(DimRole).toBool();
            if (row.has_children && depth > 0) {   // the classic root has no box
                row.toggle = QRect(row.axis - kBox / 2, y + (row_height - kBox) / 2, kBox, kBox);
            }
            rows_.append(row);
            y += row_height;
            if (row.has_children && (depth == 0 || is_open(row.path))) {   // the root never closes
                if (continues.size() <= depth) {
                    continues.resize(depth + 1, false);
                }
                continues[depth] = !row.last;
                self(self, child, depth + 1);
            }
        }
    };
    walk(walk, QModelIndex(), 0);
}

QString NgTreeOverlay::path_of(const QModelIndex &index) const {
    // Names joined by their way down the tree: stable across a rebuild,
    // changed exactly when the name itself changes.
    QString path;
    for (QModelIndex up = index; up.isValid(); up = up.parent()) {
        QString name = model_->data(up, Qt::DisplayRole).toString();
        if (!up.parent().isValid() && name.endsWith(QLatin1String(" *"))) {
            name.chop(2);   // the root's "not saved" mark must not make the rows new ones: the selection and the open branches stay
        }
        path.prepend(QChar(0x1f) + name);
    }
    return path;
}

QVector<QLine> NgTreeOverlay::connector_lines(const Row &row) const {
    QVector<QLine> lines;
    // The ancestor lines running on past this row.
    for (const int guide : row.guides) {
        lines.append(QLine(guide, row.strip.top(), guide, row.strip.bottom()));
    }
    // The parent's line down to this row - ending at its middle when this is the last child - and
    // the branch across to the box or the text: half the way, short ticks.
    if (row.depth > 0) {
        const int center = row.strip.center().y();
        lines.append(QLine(row.parent_axis, row.strip.top(), row.parent_axis,
                           row.last ? center : row.strip.bottom()));
        // The tick to the icon: from the line for a leaf, from the box's edge for a branch.
        const int from = row.has_children ? row.parent_axis + kBox / 2 + 1 : row.parent_axis;
        lines.append(QLine(from, center, row.depth * kIndent + kIconAt - 2, center));
    }
    return lines;
}

// A click is on a row when it is on the row's text or its box: the ground between rows and beside a
// short name is not the tree's (the mask cuts it out, this answers the same).
const NgTreeOverlay::Row *NgTreeOverlay::hit(const QPoint &pos) const {
    for (const Row &row : rows_) {
        if (row.label.contains(pos)) {
            return &row;
        }
    }
    return nullptr;
}

const NgTreeOverlay::Row *NgTreeOverlay::hit_toggle(const QPoint &pos) const {
    for (const Row &row : rows_) {
        if (row.toggle.isValid() && row.toggle.adjusted(-3, -3, 3, 3).contains(pos)) {
            return &row;
        }
    }
    return nullptr;
}

void NgTreeOverlay::paint_rows(QPainter &paint) {
    paint.setRenderHint(QPainter::Antialiasing);
    // The classic tree on the viewport's picture, the way a photo editor sets text on a photo: pale
    // blue-gray lines and light text, NO ground, NO frame. The text sits on a ground that is there
    // for the mouse and invisible to the eye: Windows lets a click through a layered window only
    // where the pixel's alpha is 0, so the ground is painted at alpha 1 of 255 (a difference of
    // 0.4 %, not to be seen) and the text box answers the mouse like any text box of a drawing
    // program, while everything around it stays click-through (relayout's mask).
    const QColor line(0xa8, 0xba, 0xd4);
    const QColor mist(0, 0, 0, 1);            // the invisible ground of the text
    const QColor box_back(0, 0, 0, 1);        // the [+]/[-] box: its outline only, same invisible ground
    const QColor chosen(255, 128, 0);   // the selection's box: the classic orange
    for (const Row &row : rows_) {
        if (row.strip.bottom() < 0 || row.strip.top() > height()) {
            continue;   // scrolled out: not painted
        }
        const bool picked = (!selected_path_.isEmpty() && row.path == selected_path_) || also_selected_.contains(row.path);
        // The classic tree has no card: only the text's own box carries a thin mist the layered
        // window blends over the view, so the model shows through everything else and only what
        // the tree really draws stands on the picture (and takes clicks: see relayout's mask).
        paint.fillRect(row.label, mist);
        if (picked) {
            paint.fillRect(row.label, chosen);
        } else if (!hover_path_.isEmpty() && row.path == hover_path_) {
            paint.fillRect(row.label, QColor(255, 170, 60, 150));
        }

        // The ancestor lines, the parent's line down to this row and the short tick across to the
        // box or the text: connector_lines, the same list the window's mask is made of.
        paint.setPen(QPen(line, 1));
        for (const QLine &connector : connector_lines(row)) {
            paint.drawLine(connector);
        }

        if (row.has_children) {
            // The expand box classic CAD puts before every product, component
            // and feature: [-] open, [+] closed; a leaf gets none.
            if (row.toggle.isValid()) {
                // The classic box: light grey, dark outline and sign, standing on the line.
                paint.fillRect(row.toggle, QColor(200, 205, 215));
                paint.setPen(QPen(QColor(40, 45, 60), 1));
                paint.drawRect(row.toggle);
                const QPoint at = row.toggle.center();
                paint.drawLine(row.toggle.left() + 2, at.y(), row.toggle.right() - 2, at.y());
                if (!is_open(row.path)) {
                    paint.drawLine(at.x(), row.toggle.top() + 2, at.x(), row.toggle.bottom() - 2);
                }
            }
        }

        const QFont row_font = row.font.canConvert<QFont>() ? qvariant_cast<QFont>(row.font)
                                                            : QFont(font());
        paint.setFont(row_font);
        QColor ink = dark_ink_ ? QColor(0x10, 0x14, 0x1c) : QColor(0xf0, 0xf3, 0xf7);
        if (row.foreground.canConvert<QBrush>()) {
            const QColor written = qvariant_cast<QBrush>(row.foreground).color();
            if (written.isValid() && !(dark_ink_ && written.lightness() > 190)) {
                ink = written;
            }
        }
        if (picked) {
            ink = QColor(0xff, 0xff, 0xff);
        }
        paint.setPen(ink);
        const QRect place(row.depth * kIndent + text_at(), row.strip.top(),
                          row.strip.width() - row.depth * kIndent - text_at() - 6,
                          row.strip.height());
        paint.drawText(place, Qt::AlignLeft | Qt::AlignVCenter, row.name);
        if (!row.icon.isEmpty()) {
            static QHash<QString, QIcon> drawn;   // drawing an icon anew for every row at every repaint was slow
            auto kept = drawn.constFind(row.icon);
            if (kept == drawn.constEnd()) {
                kept = drawn.insert(row.icon, toolbar_icon(row.icon));
            }
            const QIcon icon = *kept;
            const QRect where(row.depth * kIndent + kIconAt, row.strip.top() + (row.strip.height() - icon_px_) / 2,
                              icon_px_, icon_px_);
            icon.paint(&paint, where, Qt::AlignCenter, row.state_dim ? QIcon::Disabled : QIcon::Normal);
        }
    }
}

void NgTreeOverlay::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    // Qt blends this window's own pixels: what paint_rows leaves unpainted
    // carries no alpha, and the view's picture shows through it there.
    QPainter paint(this);
    if (placement_ != Placement::OverView) {   // a panel and a window have a ground of their own
        paint.fillRect(rect(), dark_ink_ ? QColor(0xdc, 0xe4, 0xf0) : QColor(0x2b, 0x30, 0x38));
    }
    paint_rows(paint);
    if (overflows_) {
        const QColor ink = dark_ink_ ? QColor(0x30, 0x38, 0x48) : QColor(0xe8, 0xec, 0xf4);
        paint.setPen(Qt::NoPen);
        paint.setBrush(QColor(ink.red(), ink.green(), ink.blue(), 40));
        paint.drawRect(QRect(0, 0, kBarWidth, height()));
        paint.setBrush(QColor(ink.red(), ink.green(), ink.blue(), drag_offset_ >= 0 ? 220 : 150));
        paint.drawRect(thumb().adjusted(1, 0, -1, 0));
    }
}

QRect NgTreeOverlay::thumb() const {
    const int track = height();
    const int length = qBound(24, int(qint64(track) * track / qMax(1, track + scroll_most_)), qMax(24, track));
    const int top = scroll_most_ > 0 ? int(qint64(track - length) * scroll_ / scroll_most_) : 0;
    return QRect(0, top, kBarWidth, length);
}

void NgTreeOverlay::drag_thumb(int top) {
    const int room = height() - thumb().height();
    scroll_ = room > 0 ? qBound(0, int(qint64(top) * scroll_most_ / room), scroll_most_) : 0;
    relayout();
}

void NgTreeOverlay::mouseMoveEvent(QMouseEvent *event) {
    if (drag_offset_ >= 0) {
        drag_thumb(event->pos().y() - drag_offset_);
    }
}

void NgTreeOverlay::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && drag_offset_ >= 0) {
        drag_offset_ = -1;
        update();
    }
}

void NgTreeOverlay::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton) {
        return;   // the right button is answered by contextMenuEvent
    }
    if (on_bar(event->pos())) {
        // On the thumb: held where it was taken. Beside it: the thumb comes to the mouse.
        const QRect at = thumb();
        const bool held = event->pos().y() >= at.top() && event->pos().y() <= at.bottom();
        drag_offset_ = held ? event->pos().y() - at.top() : at.height() / 2;
        drag_thumb(event->pos().y() - drag_offset_);
        return;
    }
    const Row *toggle = hit_toggle(event->pos());
    if (toggle != nullptr) {
        collapsed_[toggle->path] = is_open(toggle->path);
        relayout();   // opening or closing a branch reshapes the layer
        return;
    }
    const Row *row = hit(event->pos());
    if ((event->modifiers() & Qt::ShiftModifier) != 0) {
        // Shift + click selects every row shown between the anchor and this one, whichever stands higher; with Ctrl
        // the run is added to what is selected.
        if (row == nullptr) {
            return;
        }
        const int to = int(row - rows_.constData());
        int from = to;
        const QString &anchor = anchor_path_.isEmpty() ? selected_path_ : anchor_path_;
        for (int i = 0; i < rows_.size(); ++i) {
            if (rows_.at(i).path == anchor) {
                from = i;
                break;
            }
        }
        if ((event->modifiers() & Qt::ControlModifier) == 0) {
            also_selected_.clear();
        } else if (!selected_path_.isEmpty()) {
            also_selected_.insert(selected_path_);
        }
        for (int i = qMin(from, to); i <= qMax(from, to); ++i) {
            also_selected_.insert(rows_.at(i).path);
        }
        anchor_path_ = rows_.at(from).path;
        selected_path_ = row->path;
        update();
        emit selection_changed(row->index);
        return;
    }
    anchor_path_ = row != nullptr ? row->path : QString();
    if ((event->modifiers() & Qt::ControlModifier) != 0) {
        // Ctrl + click adds a row to the selection, or takes it out again.
        if (row == nullptr) {
            return;
        }
        if (!selected_path_.isEmpty()) {
            also_selected_.insert(selected_path_);
        }
        const bool out = also_selected_.remove(row->path);
        if (out) {
            selected_path_ = also_selected_.isEmpty() ? QString() : *also_selected_.cbegin();
        } else {
            also_selected_.insert(row->path);
            selected_path_ = row->path;
        }
        update();
        emit selection_changed(out ? QModelIndex() : row->index);
        return;
    }
    selected_path_ = row != nullptr ? row->path : QString();
    also_selected_.clear();
    update();
    emit selection_changed(row != nullptr ? row->index : QModelIndex());
}

QStringList NgTreeOverlay::selected_values(int role) const {
    QStringList values;
    if (model_ == nullptr) {
        return values;
    }
    const auto walk = [&](auto &&self, const QModelIndex &parent) -> void {
        for (int r = 0; r < model_->rowCount(parent); ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            const QString path = path_of(child);
            const QString value = child.data(role).toString();
            if ((path == selected_path_ || also_selected_.contains(path)) && !value.isEmpty() && !values.contains(value)) {
                values << value;
            }
            self(self, child);
        }
    };
    walk(walk, QModelIndex());
    return values;
}

QModelIndexList NgTreeOverlay::selected_indexes() const {
    QModelIndexList found;
    if (model_ == nullptr) {
        return found;
    }
    const auto walk = [&](auto &&self, const QModelIndex &parent) -> void {
        for (int r = 0; r < model_->rowCount(parent); ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            const QString path = path_of(child);
            if (path == selected_path_ || also_selected_.contains(path)) {
                found << child;
            }
            self(self, child);
        }
    };
    walk(walk, QModelIndex());
    return found;
}

void NgTreeOverlay::mouseDoubleClickEvent(QMouseEvent *event) {
    if (on_bar(event->pos())) {
        mousePressEvent(event);
        return;
    }
    const Row *row = hit(event->pos());
    if (row != nullptr) {
        emit activated(row->index);
    }
}

void NgTreeOverlay::contextMenuEvent(QContextMenuEvent *event) {
    const Row *row = hit(event->pos());
    if (row == nullptr) {
        return;
    }
    if (!also_selected_.contains(row->path)) {
        also_selected_.clear();   // a right click outside the selection selects that row alone
        anchor_path_ = row->path;
    }
    selected_path_ = row->path;
    update();
    emit context_requested(row->index, mapToGlobal(event->pos()));
}

void NgTreeOverlay::scroll_by(int wheel_delta) {
    // A notch (120) is three rows.
    scroll_ -= wheel_delta * 3 * (fontMetrics().height() + kRowPad) / 120;
    if (scroll_ < 0) {
        scroll_ = 0;
    }
    relayout();
}

void NgTreeOverlay::wheelEvent(QWheelEvent *event) {
    // Over a tree longer than its room the wheel scrolls it. Otherwise (and with Ctrl) the wheel is the view's: zooming
    // works across the tree's rows as it does over the rest of the ground.
    if (overflows_ && (event->modifiers() & Qt::ControlModifier) == 0 && event->angleDelta().y() != 0) {
        scroll_by(event->angleDelta().y());
        event->accept();
        return;
    }
    if (QWidget *view = parentWidget()) {
        QApplication::sendEvent(view, event);
    }
}

void NgTreeOverlay::expand_to_depth(int max_depth) {
    if (model_ == nullptr) {
        return;
    }
    collapsed_.clear();
    const auto walk = [&](auto &&self, const QModelIndex &parent, int depth) -> void {
        for (int r = 0; r < model_->rowCount(parent); ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            if (model_->hasChildren(child) && !open_at_depth(depth, max_depth)) {
                collapsed_[path_of(child)] = true;
            }
            self(self, child, depth + 1);
        }
    };
    walk(walk, QModelIndex(), 0);
    relayout();
}

void NgTreeOverlay::expand_selection() {
    if (model_ == nullptr || selected_path_.isEmpty()) {
        return;
    }
    QModelIndex start;
    for (const Row &row : rows_) {
        if (row.path == selected_path_) {
            start = row.index;
            break;
        }
    }
    if (!start.isValid()) {
        return;
    }
    const auto open = [&](auto &&self, const QModelIndex &node) -> void {
        collapsed_.remove(path_of(node));
        for (int r = 0; r < model_->rowCount(node); ++r) {
            self(self, model_->index(r, 0, node));
        }
    };
    open(open, start);
    relayout();
}

QModelIndex NgTreeOverlay::selected_index() const {
    if (selected_path_.isEmpty()) {
        return QModelIndex();
    }
    for (const Row &row : rows_) {
        if (row.path == selected_path_) {
            return row.index;
        }
    }
    return QModelIndex();
}

void NgTreeOverlay::select_row(const QModelIndex &index) {
    also_selected_.clear();
    anchor_path_.clear();
    selected_path_ = index.isValid() ? path_of(index) : QString();
    relayout();
}

void NgTreeOverlay::select_by_data(int role, const QString &value) {
    also_selected_.clear();
    anchor_path_.clear();   // picked from outside: a Shift run starts at what is selected
    if (model_ == nullptr) {
        return;
    }
    QModelIndex found;
    const auto walk = [&](auto &&self, const QModelIndex &parent) -> void {
        for (int r = 0; r < model_->rowCount(parent) && !found.isValid(); ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            if (!value.isEmpty() && child.data(role).toString() == value) {
                found = child;
                return;
            }
            self(self, child);
        }
    };
    walk(walk, QModelIndex());
    if (found.isValid()) {
        for (QModelIndex up = found.parent(); up.isValid(); up = up.parent()) {
            collapsed_.remove(path_of(up));   // show the row
        }
        selected_path_ = path_of(found);
    } else {
        selected_path_.clear();
    }
    relayout();
}

void NgTreeOverlay::select_placed(int uid_role, int kind_role, const QStringList &occurrences, const QString &value) {
    const auto below = [this](auto &&self, const QModelIndex &parent, const auto &wanted) -> QModelIndex {
        for (int r = 0; r < model_->rowCount(parent); ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            if (wanted(child)) {
                return child;
            }
            if (const QModelIndex inside = self(self, child, wanted); inside.isValid()) {
                return inside;
            }
        }
        return QModelIndex();
    };
    QModelIndex placement;
    for (const QString &step : occurrences) {
        if (model_ == nullptr) {
            break;
        }
        const QModelIndex next = below(below, placement, [&](const QModelIndex &row) {
            return row.data(kind_role).toString() == QLatin1String("occurrence") && row.data(uid_role).toString() == step;
        });
        if (!next.isValid()) {
            break;
        }
        placement = next;
    }
    if (!placement.isValid()) {
        select_by_data(uid_role, value);
        return;
    }
    const QModelIndex row = below(below, placement, [&](const QModelIndex &each) { return each.data(uid_role).toString() == value; });
    const QModelIndex found = row.isValid() ? row : placement;
    also_selected_.clear();
    anchor_path_.clear();
    for (QModelIndex up = found.parent(); up.isValid(); up = up.parent()) {
        collapsed_.remove(path_of(up));   // show the row
    }
    selected_path_ = path_of(found);
    relayout();
}

void NgTreeOverlay::hover_by_data(int role, const QString &value) {
    QString path;
    if (model_ != nullptr && !value.isEmpty()) {
        const auto walk = [&](auto &&self, const QModelIndex &parent) -> void {
            for (int r = 0; r < model_->rowCount(parent) && path.isEmpty(); ++r) {
                const QModelIndex child = model_->index(r, 0, parent);
                if (child.data(role).toString() == value) {
                    path = path_of(child);
                    return;
                }
                self(self, child);
            }
        };
        walk(walk, QModelIndex());
    }
    if (path != hover_path_) {
        hover_path_ = path;
        update();
    }
}

void NgTreeOverlay::expand_all() {
    collapsed_.clear();
    relayout();
}

void NgTreeOverlay::set_branches_open(const QModelIndexList &rows, bool open) {
    if (model_ == nullptr) {
        return;
    }
    const auto walk = [&](auto &&self, const QModelIndex &node) -> void {
        if (!model_->hasChildren(node)) {
            return;
        }
        if (open) {
            collapsed_.remove(path_of(node));
        } else {
            collapsed_[path_of(node)] = true;
        }
        for (int r = 0; r < model_->rowCount(node); ++r) {
            self(self, model_->index(r, 0, node));
        }
    };
    for (const QModelIndex &row : rows) {
        walk(walk, row);
    }
    relayout();
}

void NgTreeOverlay::collapse_by_default(const QModelIndex &index) {
    if (model_ == nullptr || !model_->hasChildren(index)) {
        return;
    }
    const QString path = path_of(index);
    if (!collapsed_.contains(path)) {
        collapsed_[path] = true;
    }
}

void NgTreeOverlay::collapse_all() {
    // The classic Collapse All leaves the root open and shows its first level.
    expand_to_depth(0);
}

void NgTreeOverlay::select_many_by_data(int role, const QStringList &values) {
    // A box or a ctrl-pick in the view: all the rows light up, the last one is the main one.
    select_by_data(role, values.isEmpty() ? QString() : values.last());
    if (model_ == nullptr || values.size() < 2) {
        return;
    }
    const auto walk = [&](auto &&self, const QModelIndex &parent) -> void {
        for (int r = 0; r < model_->rowCount(parent); ++r) {
            const QModelIndex child = model_->index(r, 0, parent);
            if (values.contains(child.data(role).toString())) {
                for (QModelIndex up = child.parent(); up.isValid(); up = up.parent()) {
                    collapsed_.remove(path_of(up));
                }
                also_selected_.insert(path_of(child));
            }
            self(self, child);
        }
    };
    walk(walk, QModelIndex());
    relayout();
}

} // namespace cadcat
