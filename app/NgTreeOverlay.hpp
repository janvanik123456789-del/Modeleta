#pragma once

// SPDX-License-Identifier: MIT
//
// The specification tree as a drawing layer over the 3D view (P3):
// instead of hosting a list widget, the tree paints its own rows - text
// on the view's picture, the classic connector lines, the [+]/[-] boxes, the
// selection box - the way a 2D overlay paints lines or markers over a
// viewport. There is no card: the layer is a frameless window owned by
// the document window (Windows will not layer a child window), Qt gives
// it per-pixel alpha, so every pixel the tree does not paint shows the
// view through, and the window region is cut to the row strips - outside
// them the layer takes nothing, so a drag begun in the gaps slides the
// model through the tree. It follows its view wherever the MDI window
// moves.

#include <QAbstractItemModel>
#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>
#include <QRegion>
#include <QWidget>

class QPainter;

namespace cadcat {

class NgTreeOverlay : public QWidget, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    // The item role the shell sets to true on a row whose state greys it (suppressed, hidden, rolled
    // back): its icon is drawn greyed too.
    static constexpr int DimRole = Qt::UserRole + 20;
    // The colour of the worst state below a row (a QColor): the row shows it while it is closed, so that a failed or
    // warned feature is not hidden inside a closed branch.
    static constexpr int BelowRole = Qt::UserRole + 21;

    // Where the tree stands (Options > Look > Tree, QSettings look/tree/placement and look/tree/side):
    //  OverView - as the classic: the rows alone over the view, in its left (or right) corner;
    //  Panel    - a strip with its own ground along the left (or right) edge of the view, as tall as the view;
    //  Window   - a window of its own that the person moves and sizes, over the view or beside it.
    enum class Placement { OverView, Panel, Window };
    enum class Side { Left, Right };

    explicit NgTreeOverlay(QWidget *view);
    // Reads the choice of the settings and puts the tree there.
    void apply_placement();
    Placement placement() const { return placement_; }
    // A floating window (a measure window) the tree layer must not cover: it is raised again whenever the layer raises itself.
    static void keep_above(QWidget *window);
    ~NgTreeOverlay() override;

    // The rows come from the document's model, same as before: the
    // shell rebuilds it from the kernel's answers, the layer only
    // paints and hits it.
    void set_model(QAbstractItemModel *model);

    // Sits the card on the view it floats on, lays the rows out and
    // cuts the window out of them.
    void relayout();
    static QRegion uncovered(const QWidget *view);


    // The edge of the row icons in pixels; the text moves with them.
    void set_icon_size(int px);
    // Dark ink for a light ground (the swapped hidden space has a light-blue background).
    void set_dark_ink(bool dark);

    // View > Tree Expansion: open the rows above `max_depth` and close the rest (open_at_depth), or
    // open the subtree of the selected row.
    void expand_to_depth(int max_depth);
    void expand_selection();
    // Selects the row whose item data `role` equals `value` and opens its ancestors, without telling
    // anyone (the 3D view asked). Clears the selection when no row matches.
    void select_by_data(int role, const QString &value);
    void select_row(const QModelIndex &index);   // this row alone
    // The row of `value` under one placement of a part: `occurrences` are the uids from the root, found in rows whose
    // `kind_role` says "occurrence". The deepest placement's own row where it holds no such row (a linked part's);
    // the first row of `value` anywhere where the tree has no placements (a part).
    void select_placed(int uid_role, int kind_role, const QStringList &occurrences, const QString &value);
    // Lights the row whose item data `role` equals `value` while the cursor is over its element in the view ("" takes it off).
    void hover_by_data(int role, const QString &value);
    // The wheel over a sketch scrolls the rows (a long tree is cut by the view's height).
    void scroll_by(int wheel_delta);
    // The same for many values (a box selection): every matching row is lit, the last value is the main one.
    void select_many_by_data(int role, const QStringList &values);
    // The data `role` of every selected row, top to bottom (Ctrl + click selects several).
    QStringList selected_values(int role) const;
    // Every selected row, top to bottom (Shift + click selects a run of rows).
    QModelIndexList selected_indexes() const;
    // The row selected now (invalid when none): the element a right click in the 3D view picked, for its menu.
    QModelIndex selected_index() const;
    void expand_all();
    void collapse_all();
    // Opens or closes these rows with everything below them (the right click in the tree).
    void set_branches_open(const QModelIndexList &rows, bool open);

    // A row classic CAD opens closed - the part's "Axis Systems" folder. It
    // stays closed until the user opens it, and a rebuild of the model
    // does not undo what they chose.
    void collapse_by_default(const QModelIndex &index);

signals:
    void activated(const QModelIndex &index);   // a double-click on a row
    void context_requested(const QModelIndex &index, const QPoint &global_pos);
    void selection_changed(const QModelIndex &index);   // a click on a row (invalid: on nothing)

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

    // The layer stands on the view's face: it is told when the view or
    // any window above it moves, resizes, shows or hides.
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool event(QEvent *event) override;

    // Windows would spend a click on the layer to activate its window
    // and throw the click away; the filter answers that the layer does
    // not want the activation, so the click reaches the row it landed on.
    bool nativeEventFilter(const QByteArray &eventType, void *message,
                           qintptr *result) override;

private:
    struct Row {
        QRect strip;              // the row's band: its height and its widest reach (geometry only)
        QRect label;              // the text's own box: the only ground a row paints and answers clicks on
        QRect toggle;             // its [+]/[-] box, empty for a leaf
        int axis = 0;             // the vertical line this row's box hangs on
        int parent_axis = 0;      // the parent's line this row joins, 0 at the root
        bool last = false;        // last child: the parent's line ends at it
        QVector<int> guides;      // the ancestor lines running on past this row
        QModelIndex index;
        QString name;
        QString icon;             // the key of the row's icon (NgIcons)
        bool state_dim = false;   // suppressed, hidden or rolled back: the icon is greyed
        QString path;             // identity the open/closed state is remembered by
        int depth = 0;
        QVariant foreground;
        QVariant font;
        bool has_children = false;
    };

    void layout(int width);
    void paint_rows(QPainter &paint);
    // The lines a row draws (guides, the parent's line down to it, the short tick across): one list
    // for the painter and for the window's mask, so exactly what is drawn is what exists.
    QVector<QLine> connector_lines(const Row &row) const;
    const Row *hit(const QPoint &pos) const;
    const Row *hit_toggle(const QPoint &pos) const;
    // The scroll bar of a tree longer than its room: a narrow strip at its left edge (nothing of a row reaches there).
    static constexpr int kBarWidth = 7;
    bool on_bar(const QPoint &pos) const { return overflows_ && pos.x() < kBarWidth; }
    QRect thumb() const;
    void drag_thumb(int top);
    QString path_of(const QModelIndex &index) const;
    bool is_open(const QString &path) const { return !collapsed_.value(path, false); }

    static constexpr int kIconAt = 10;   // where a row's icon starts within its level
    int text_at() const { return kIconAt + icon_px_ + 3; }   // where a row's text starts in its level
    // The vertical line of the children of a node at `level`: under that node's icon.
    int child_axis(int level) const { return level * 18 + kIconAt + icon_px_ / 2; }

    Placement placement_ = Placement::OverView;
    Side side_ = Side::Left;
    bool window_placed_ = false;   // the window has been given its first place; after that it is where the person left it
    bool dark_ink_ = false;
    int icon_px_ = 14;
    QAbstractItemModel *model_ = nullptr;
    QVector<Row> rows_;
    QString selected_path_;
    QString anchor_path_;   // where a Shift + click run starts: the last row clicked without Shift
    QString hover_path_;   // the row of what the cursor is over in the view
    int scroll_ = 0;   // how far the rows are pushed up (pixels)
    int scroll_most_ = 0;   // and how far they can be
    int drag_offset_ = -1;   // while the thumb is dragged: where in it the mouse holds it
    bool overflows_ = false;   // more rows than the tree has room for: the wheel over them scrolls
    QSet<QString> also_selected_;   // the other rows of a many-item selection
    QHash<QString, bool> collapsed_;
    QSet<QObject *> watched_;   // the windows already asked to report their moves
    bool blocked_ = false;   // a modal dialog is open: the layer is not brought to the front over it
};

} // namespace cadcat
