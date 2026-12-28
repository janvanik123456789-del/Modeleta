#pragma once

// SPDX-License-Identifier: MIT
//
// The Sketcher, lean (docs/PLAN-DALSI.md): one sketch of one document at a time. It makes the sketch on
// a plane (the kernel's `sketch.create`) or takes an existing one up again, looks straight at it, and turns the
// view's clicks into the kernel's drawing commands: a line (chained), a rectangle, a circle, a three-point arc,
// a length, diameter or radius dimension, an eraser. A click near a point of the sketch takes that point (so lines
// meet and profiles close), a line drawn near horizontal or vertical is made so (the classic auto constraint). It knows
// the kernel only through NgDocument's JSON and the view only through its sketch signals.

#include "NgSketchSurface.hpp"
#include "NgSketcherSettings.hpp"
#include "NgViewer.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QCheckBox>
#include <QLineEdit>
#include <QComboBox>
#include <QGroupBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QObject>
#include <QSpinBox>
#include <QSet>
#include <QStringList>
#include <QPointF>
#include <QPoint>
#include <QString>
#include <QPointF>
#include <QVector>
#include <QStringList>

#include <functional>
#include <array>
#include <utility>
#include <vector>

namespace cadcat {

class NgDocument;

// A sketch as the kernel's `sketch` query has it: the plane and the lines, circles and arcs (the other curves are
// not drawn yet).
bool read_sketch_display(NgDocument &document, const QString &uid, NgDisplayedSketch &out);

// The outlines of a sketch's texts (the `texts` of the sketch query), each curve with its text's id.
std::vector<std::pair<QString, NgSketchCurve>> ng_text_curves(const QJsonArray &texts);

// The distances that place a point from a line (a hole's positioning sketch), as lines in the part: from the point to the foot on the line,
// with the value as text, so they can be shown and edited without opening the sketch.
struct NgPlacementDimension {
    QString id;
    double a[3] = {0, 0, 0};
    double b[3] = {0, 0, 0};
    double value = 0;
};
std::vector<NgPlacementDimension> placement_dimensions(NgDocument &document, const QString &sketch_uid);

// The arc through three points in sketch coordinates (the circle's centre and radius, and the angles it
// runs counter-clockwise between); false when the points lie on a line.
bool arc_through(const double (&a)[2], const double (&b)[2], const double (&c)[2], NgSketchCurve &out);

class NgSketcher : public QObject {
    Q_OBJECT

public:
    enum class Tool {
        Select, Line, Rectangle, Circle, Arc, Point, Fillet, Trim, Dimension, Erase, Axis,
        // The drop-down groups (the classic Profile, Circle, Spline, Conic and Transformation toolbars)
        RectOriented, RectCentered, Circle3, CircleTan3, ArcCenter, Hexagon, Slot, Ellipse, Spline, Connect, Mirror, Symmetry, Offset, Break, Translate, Rotate, Scale,
        // MitCad's further palette tools (NgSketcherMore.cpp)
        LineMid, Centerline, RectRounded, SlotCenter, SlotArc, Circle2, CircleTan2, ArcTangent, PolygonIn, PolygonOut, Conic,
        Chamfer, Extend, ExtendMeet, Text,
        ProjectEdge,   // a drawing view's edge taken into its sketch
        SlotOverall, Slot3Arc, PolygonEdge, SplineControl, SplitPoint
    };

    // Sketching in the 3D view, or on any other surface (which is to outlive the sketcher).
    NgSketcher(NgDocument &document, NgViewer &viewer, QObject *parent = nullptr);
    NgSketcher(NgDocument &document, NgSketchSurface &surface, QObject *parent = nullptr);

    // The axis of a sketch (the classic Axis element, the line a Shaft or a Groove turns about): the id of its line, "" when none.
    // It is kept as the comment of a user parameter, so the file and the kernel's undo carry it.
    static QString sketch_axis(NgDocument &document, const QString &sketch_uid);
    static void set_sketch_axis(NgDocument &document, const QString &sketch_uid, const QString &line_id);

    // Makes a sketch on `plane` ("xy", "yz" or "xz") and enters it. False with `error` told when the kernel refuses.
    bool begin(const QString &plane);
    // Takes an existing sketch up again (a double-click on it in the tree).
    bool resume(const QString &uid);
    // Leaves the sketch (the view goes back to the part).
    void end();

    bool active() const { return active_; }
    QString selected_text() const { return text_selected_; }
    int guide_count() const { return guides_; }
    int tracked_count() const { return static_cast<int>(tracked_.size()); }
    int lit_count() const { return lit_count_; }   // the elements drawn as picked
    bool hovering() const { return !hover_key_.isEmpty(); }
    int point_marks() const { return static_cast<int>(points_.size()); }
    int preview_size() const { return preview_size_; }   // the curves of the shape shown under the pointer
    QString sketch_uid() const { return uid_; }
    void set_tool(Tool tool);
    Tool tool() const { return tool_; }
    // Esc: takes back the shape in flight, and when none is, leaves the sketch.
    void escape() { on_escape(); }
    // The sketch read again (after an Undo or Redo).
    void refresh() { reload(); }
    // The free ends of that sketch's curves are ringed red while it is edited (a Pad found it open), until `on` is false.
    void mark_open_ends(const QString &sketch_uid, bool on) {
        if (on) {
            open_marked_.insert(sketch_uid);
        } else {
            open_marked_.remove(sketch_uid);
        }
    }

    // MitCad's sketch settings: new curves are construction geometry (not in profiles), clicks snap to a grid.
    void set_construction(bool on) { construction_ = on; }
    bool construction() const { return construction_; }
    void set_snap_to_grid(bool on) {
        snap_grid_ = on;
        show_grid();
    }
    // Tools > Options > Sketcher: read the settings again (what a sketch starts with, the grid, the auto constraint).
    void reload_options();
    bool snap_to_grid() const { return snap_grid_; }

    // What the element menu does to the picked element.
    void delete_selection();
    // Ctrl+C / Ctrl+V of the picked elements: the copy keeps the constraints between them and is picked, slightly aside.
    void copy_selection();
    // Opens the definition of a pattern again (a double click on its sign or its row in the tree); false: not a pattern.
    bool edit_pattern(const QString &pattern_id);
    // A dimension's parameter: its name (so other values can refer to it) and its value or expression.
    void rename_dimension(const QString &dimension_id);
    void edit_dimension_expression(const QString &dimension_id);
    void detach_dimension(const QString &dimension_id);
    void switch_round_dimension(const QString &dimension_id, const QString &type);   // radius <-> diameter   // a following dimension holds its own value again
    void paste_selection();
    bool can_paste() const;
    static bool something_copied();   // a paste would bring something, in whatever sketch
    void set_selection_construction(bool on);
    // Lights up what a row of the tree stands for: an element, or a constraint with what it holds (none: nothing).
    void select_items(const QStringList &ids);

    // MitCad's Constraints menu on what the Select tool has picked: "horizontal_vertical", "coincident", "parallel",
    // "perpendicular", "equal", "collinear", "tangent", "concentric", "midpoint", "fix", "unfix".
    void apply_constraint(const QString &kind);
    bool has_selection() const { return !selection_.empty(); }
    QStringList selected_curves() const;
    QStringList text_ids() const;   // the sketch's texts
    bool text_picked(const QString &id) const { return id == text_selected_ || window_texts_.contains(id); }
    bool has_copyable() const { return !selection_.empty() || !text_selected_.isEmpty() || !window_texts_.isEmpty(); }
    void paste_at_mouse();   // Ctrl+V: what was copied lands where the mouse is
    void show_selection();   // the view goes to the picked elements, however small or far off they are
    // Edits of the picked elements or of the whole sketch: "equation", "lines_arcs", "duplicates", "convert", "simplify",
    // "join_ends", "close_line", "clean", "unlink", "link", "boundary".
    void tidy(const QString &what);
    std::size_t text_pieces() const { return text_shapes_.size(); }
    void finish_drawing() { finish_spline(); }
    void auto_constrain();                          // the kernel finds the constraints and dimensions of the sketch
    void import_drawing(const QString &path);       // a DXF or an SVG drawing into the sketch
    bool add_text(double u, double v, const QString &text, double height);
    bool add_equation_curve(const QString &x, const QString &y, double from, double to);

    // Projects elements of the bodies into the sketch as reference geometry (the kernel's `sketch.project`): each
    // source is {body uid, face / edge / vertex name}. `section`: where the sketch's plane cuts them instead of
    // their shadow (Intersect). Linked: they follow the model. Returns whether any was projected.
    bool project_3d(const std::vector<std::pair<QString, QString>> &sources, bool section, bool helper = false);
    // A hole's position (docs/DIRY.md): a point where a face was clicked (`click`, in the kernel's place), held by its distance from
    // each of the picked edges, projected as hidden helper lines (as the walls they lie in, so a chamfer before the hole leaves them be).
    // Returns the point's id, empty when it could not be made.
    QString place_point(const std::array<double, 3> &click, const std::vector<std::pair<QString, QString>> &edges);
    // A wireframe element of the part (a line, circle, spline ... by its feature uid) projected, visible: along the sketch's normal, or with `section` the points where the plane crosses it.
    bool project_wire(const QString &uid, const QString &kind, bool section, bool helper = false);
    bool project_base_plane(const QString &name, double au, double av, double bu, double bv, bool helper = true);   // a base plane's line, fixed, as a hidden helper
    bool project_datum_plane(const QString &key);   // a base plane ("xy", "yz", "xz") picked in the view: the line where it cuts the sketch's plane
    // The ids of the hidden helper entities a sketch keeps (for the tree, which does not list them).
    static QSet<QString> helpers_of(NgDocument &document, const QString &sketch_uid);
    QString wall_of_edge(const QString &body, const QString &edge, bool *cut = nullptr);   // the wall a straight edge runs along (square to the sketch plane), else ""
    // The shadow of a whole body: every face of it projected.
    bool project_silhouette(const QString &body_uid);
    // A curve, a point or the whole of an earlier sketch (the key NgViewer::picked_wires gives), projected or, with
    // `section`, where this sketch's plane crosses it.
    bool project_sketch(const QString &key, bool section);

    // While a line waits for its end (the chain), the right-click menu continues it with an arc: tangent to the
    // curve the chain ended with, or through three points. None: a line again.
    enum class ChainArc { None, Tangent, ThreePoint };
    bool chain_in_flight() const { return active_ && tool_ == Tool::Line && clicks_ == 1; }
    // The Transformation group's commands on the picked elements (they ask for their numbers).
    void translate_selection();
    void rotate_selection();
    void scale_selection();
    // A spline in flight is ended (double click, Esc, right click): it goes through the points clicked.
    void finish_spline();

    // A drawing tool is active (a right click then offers how to draw: arcs for a line in flight, Construction).
    bool drawing_tool() const {
        return active_ && (tool_ == Tool::Line || tool_ == Tool::Axis || tool_ == Tool::Rectangle || tool_ == Tool::Circle || tool_ == Tool::Arc
                           || tool_ == Tool::Point);
    }
    bool tangent_possible() const;
    ChainArc chain_arc() const { return chain_arc_; }
    void continue_chain(ChainArc kind);

    // Asks the person for a number (a dimension's value); false when they cancel. Set by the shell.
    // `allow_negative`: the value may be below zero (a coordinate offset from the origin).
    void set_prompt(std::function<bool(const QString &title, double &value, bool allow_negative)> prompt) { prompt_ = std::move(prompt); }

    // The kernel's region keys of the sketch now: what a Pad can raise.
    QStringList regions();

signals:
    void changed();                 // the sketch changed: the part's tree reads itself again
    void status(const QString &text);   // "fully constrained", "3 degrees of freedom", "over-constrained"
    // The element or constraint the person picked with Select ("c3", "p5", "k7"; none: the pick was let go).
    void items_picked(const QStringList &ids);
    void tool_changed(int tool);        // Esc ended the running command: the Select tool is back (an NgSketcher::Tool)
    // A right click on an element of the sketch (it is selected): its menu. `name` is the classic (Line.2), `kind` is
    // "line", "circle", "arc" or "point", `info` the lines of its Properties.
    void context_requested(const QPoint &global, const QString &name, const QString &kind, bool construction,
                           const QString &info);
    void error(const QString &what);
    void chain_menu_requested(const QPoint &global);   // a right click while a line is in flight
    void left();                    // the sketch ended (Esc with nothing in flight, or end())

private:
    struct Point {
        QString id;
        double u = 0, v = 0;
        bool axis = false;          // an end of an axis line the kernel made (not geometry of the person's)
        bool fixed = false;
        bool constrained = false;
        bool helper = false;        // hidden helper geometry made for a dimension (an edge of a body, a hole's centre)
    };
    struct Constraint {
        QString id;
        QString type;
        QString a, b, line, point, curve, at;
    };
    struct Dim {
        QString id;
        QString type;
        QString a, b, line, curve, point;
        QString side;                       // two circles: "inside" when one lies in the other (the gap of their nearest sides)
        double value = 0;
        bool is_signed = false;             // a coordinate offset (negative to the left of / below a), not a size
        bool follower = false;              // its value is a parameter another dimension (the first one) holds: not edited here
        bool driven = false;                // a reference: it shows a size and holds none
        QString name;                       // the dimension's parameter (d1 ... unless the person named it)
        QString expression;                 // what its value is made of: "5 mm", "d1 * 2"
        bool reverse_a = false, reverse_b = false;   // an angle: which of the four sectors it measures
        bool has_sides = false;
    };
    struct PendingDim {                     // the dimension the Dimension tool shows before it is placed
        bool ok = false;
        Dim dim;
        QPointF shift;
        double direction = 0;               // two concentric circles: the way the dimension runs from their centre (radians)
    };
    PendingDim pending_for(double mouse_u, double mouse_v) const;
    PendingDim point_pending(double mouse_u, double mouse_v) const;
    QHash<QString, double> dim_angle_;      // the way a dimension of two concentric circles runs from their centre (radians)
    int dim_point_mode_ = 0;                // two points: 0 as the picks suggest, 1 horizontal, 2 vertical, 3 the distance
    bool dim_reference_ = false;            // the dimension in the making only shows a size (a reference, in brackets)
    bool dim_distance_ = false;             // two lines: the dimension is their distance (they are made parallel), not an angle
    bool dim_symmetry_ = false;             // two lines picked for an angle: the next line clicked becomes their line of symmetry
    QStringList dim_lines_;                 // the curves picked for a dimension in the making (1 or 2)
    double dim_mouse_[2] = {0, 0};
    // Translation (and, with a second direction, a rectangular array): the dialog sets the direction, the number of
    // copies and the length of each direction; the picks stay what moves or is copied.
    struct TranslateDir {
        QGroupBox *box = nullptr;
        QComboBox *mode = nullptr;       // horizontal, vertical, along a line, between two points
        QSpinBox *count = nullptr;
        QDoubleSpinBox *length = nullptr;
        double ux = 1, uy = 0;           // the direction (a unit vector)
        QString dim_name;                // the dimension its length was taken from ("" when typed)
    };
    bool translating_ = false;
    QDialog *translate_dialog_ = nullptr;
    TranslateDir translate_dir_[2];
    QCheckBox *translate_duplicate_ = nullptr;
    QCheckBox *translate_linked_ = nullptr;
    QCheckBox *translate_keep_ = nullptr;
    int translate_pick_dir_ = 0;
    int translate_pick_kind_ = 0;        // 0 nothing, 1 a line, 2 a dimension, 3 the first point, 4 the second point
    double translate_p1_[2] = {0, 0};
    struct Pattern {                       // a rectangular pattern of the sketch (an array that follows its originals)
        QString id;
        int count[2] = {1, 1};
        double dir1[2] = {1, 0};
        double dir2[2] = {0, 1};
        bool has_dir2 = false;
        QJsonArray spacing;                // each: a number or the name of a parameter
        QJsonArray values;                 // each: {expression, parameter, value}
        QStringList entities;
        bool circular = false;             // turned about a centre, not in rows
        QString center;                    // the centre point
        double angle = 0;                  // the angle over which the instances lie (radians)
    };
    std::vector<Pattern> patterns_;
    QString translate_editing_;            // the pattern whose definition is open, "" for a new translation
    void open_translate_dialog(const Pattern *edit = nullptr);
    // Rotation Definition: instances, an angle (or a full turn shared out), a centre that is an element of the sketch.
    bool rotating_ = false;
    QDialog *rotate_dialog_ = nullptr;
    QSpinBox *rotate_count_ = nullptr;
    QDoubleSpinBox *rotate_angle_ = nullptr;
    QCheckBox *rotate_duplicate_ = nullptr;
    QCheckBox *rotate_linked_ = nullptr;
    QCheckBox *rotate_keep_ = nullptr;
    QCheckBox *rotate_split_ = nullptr;
    QLineEdit *rotate_center_text_ = nullptr;
    QString rotate_center_id_;
    QString rotate_editing_;
    void open_rotate_dialog(const Pattern *edit);
    // Scale Definition: a factor, copies or not, and the centre the elements are scaled about (an element of the sketch).
    bool scaling_ = false;
    QDialog *scale_dialog_ = nullptr;
    QDoubleSpinBox *scale_factor_ = nullptr;
    QCheckBox *scale_duplicate_ = nullptr;
    QCheckBox *scale_keep_ = nullptr;
    QLineEdit *scale_center_text_ = nullptr;
    QString scale_center_id_;              // "" : the origin of the sketch
    QCheckBox *scale_gravity_ = nullptr;   // the centre is the centre of gravity of the elements
    bool gravity_center(double &u, double &v) const;
    // Offset Definition: instances, the distance, one or both sides, the corners; linked (the kernel's offset follows its
    // original and is edited again) or free copies.
    struct OffsetRow {
        QString id;
        QStringList curves;
        QString name;                      // the parameter of its distance
        double value = 0;
    };
    std::vector<OffsetRow> offsets_;
    bool offsetting_ = false;
    QDialog *offset_dialog_ = nullptr;
    QSpinBox *offset_count_ = nullptr;
    QDoubleSpinBox *offset_distance_ = nullptr;
    QCheckBox *offset_both_ = nullptr;
    QCheckBox *offset_linked_ = nullptr;
    QCheckBox *offset_flip_ = nullptr;
    QComboBox *offset_corners_ = nullptr;
    QString offset_editing_;
    QString offset_name_;
    double offset_value0_ = 0;
    void open_offset_dialog(const OffsetRow *edit);
    void offset_apply();
    void offset_close();
    // Connect Curve Definition: a blend (spline) between two curve ends with a continuity and a tension at each end.
    struct ConnectRow {
        QString spline;
        QString curve[2];
        double at[2][2] = {{0, 0}, {0, 0}};
        int continuity[2] = {1, 1};        // 0 point, 1 tangent, 2 curvature
        double tension[2] = {1, 1};
        bool construction = false;
    };
    std::vector<ConnectRow> connects_;
    struct ConnectEnd {
        QLineEdit *point = nullptr;
        QLineEdit *curve = nullptr;
        QComboBox *continuity = nullptr;
        QDoubleSpinBox *tension = nullptr;
        QString curve_id;
        double at[2] = {0, 0};
        bool set = false;
    };
    bool connecting_ = false;
    QDialog *connect_dialog_ = nullptr;
    ConnectEnd connect_end_[2];
    QCheckBox *connect_construction_ = nullptr;
    QPushButton *connect_ok_ = nullptr;
    QString connect_editing_;
    int connect_next_ = 0;
    void open_connect_dialog(const ConnectRow *edit);
    void connect_pick_click(double u, double v);
    void connect_apply();
    void connect_close();
    void open_scale_dialog();
    void scale_update();
    void scale_pick_click(double u, double v);
    void scale_apply();
    void scale_close();
    double rotate_step() const;
    void rotate_update();
    void rotate_pick_click(double u, double v);
    void rotate_apply();
    void rotate_close();
    void drop_inner_constraints(const QSet<QString> &made);
    void translate_update();
    void translate_pick_click(double u, double v);
    std::vector<std::array<double, 2>> translate_offsets() const;
    void translate_apply();
    void translate_close();
    QStringList clipboard_;                 // what Ctrl+C took
    int paste_count_ = 0;                   // each paste lies a step further
    QString copy_key() const;               // which sketch of which sketcher this is, for the shared clipboard
    int instance_ = 0;
    bool has_cursor_ = false;               // where the mouse was last: a paste from another sketch goes there
    double cursor_[2] = {0, 0};
    struct Pick {
        QString id;
        bool point = false;
    };
    struct Curve {
        QString id;
        NgSketchCurve::Kind kind = NgSketchCurve::Kind::Line;
        bool arc = false;
        double a[2] = {0, 0};       // a line's start, a circle's or arc's centre
        double b[2] = {0, 0};       // a line's end
        double radius = 0;
        QString center;             // a circle's or arc's centre point (its id), "" for the others
        double start_angle = 0, end_angle = 0;
        std::vector<std::array<double, 2>> poly;   // a spline's or an ellipse's points (sampled)
        bool axis = false;          // one of the sketch's own axes
        bool constrained = false;   // fully constrained: drawn green, else white
        bool construction = false;
        bool helper = false;        // hidden helper geometry: not drawn, not listed in the tree, only a dimension reaches it
    };

    static bool spline_tool(Tool tool) { return tool == Tool::Spline || tool == Tool::SplineControl; }
    struct LooseEnd { double u, v; QString point; };
    std::vector<LooseEnd> loose_ends() const;
    int remove_duplicates();
    bool replace_with_lines_and_arcs(const QString &id, double tolerance);
    std::vector<std::pair<QString, std::vector<std::array<double, 2>>>> text_shapes_;   // drawn outlines of the sketch texts
    void draw_texts(const QJsonArray &texts);
    bool erase_text(double u, double v);
    QString text_at(double u, double v) const;
    QString text_selected_;   // the text picked with Select (Delete takes it)
    QStringList window_texts_;   // the texts lying wholly in the last window (Copy takes them)
    bool more_pick_tool() const;    // a further tool that picks elements
    bool more_draw_tool() const;    // a further tool that takes points
    void more_pick(double u, double v);
    void more_draw(double u, double v, const QString &snap_id);
    void more_preview(double u, double v);
    bool shape_preview(double u, double v, std::vector<NgSketchCurve> &out) const;   // NgSketcherPreview.cpp
    bool more_run(QJsonObject command, bool flag_construction);
    bool extra_constraint(const QString &kind, const std::vector<QString> &points, const std::vector<QString> &curves);
    template <class Action> void cancel_in_flight_keeping(Action action) {
        action();   // needs first_id_, which cancel_in_flight clears
        cancel_in_flight();
    }
    std::vector<QPointF> more_points_;
    std::vector<QJsonValue> more_values_;
    QString more_first_;
    QPointF more_at_;
    void on_click(double u, double v);
    void on_move(double u, double v);
    void on_escape();
    void on_double_click(double u, double v);
    void change_dimension_value(const QString &id, double value, bool is_signed);   // asks for it and sets it
    void on_drag_begin(double u, double v);
    void on_drag_to(double u, double v);
    void on_drag_end(double u, double v);
    // Holds the point to the origin, or to an axis it lies on: how a sketch is anchored.
    bool anchor_point(const QString &point_id, double u, double v);
    void on_context(double u, double v, const QPoint &global);
    void clipboard_menu(const QPoint &global);   // Copy, Paste, Show: the right click of Select
    void reload();                  // the sketch as the kernel has it, drawn in the view
    bool run(const QByteArray &command, QJsonObject *result = nullptr);
    QJsonObject read_sketch();      // the kernel's `sketch` query of this sketch
    void cancel_in_flight();

    // The point of the sketch near (u, v), if any.
    const Point *point_near(double u, double v) const;
    // A body's straight edge lying in the sketch plane near (u, v) is projected (as project_3d does), so a dimension can be put on it: true when one was.
    // Edges and corners of the bodies, projected on a click as hidden helpers: while dimensioning, and while a constraint waits for its picks.
    bool external_ok() const { return tool_ == Tool::Dimension || (tool_ == Tool::Select && !pending_constraint_.isEmpty()); }
    bool project_edge_near(double u, double v);
    bool pick_dimension(double u, double v, bool values_only);
    // The straight and round edges of the bodies that lie in the sketch plane (in sketch coordinates), looked up once per reload.
    struct BodyEdge {
        QString body, name;
        bool circle = false;    // a circle or an arc (a hole's edge is often two halves)
        bool arc = false;       // only the part from start_angle to end_angle (counter-clockwise)
        double start_angle = 0, end_angle = 0;
        double a[2] = {0, 0};   // a line's start, a circle's centre
        double b[2] = {0, 0};   // a line's end
        double radius = 0;
    };
    // The corners of the bodies that lie in the sketch plane, each the meeting of three faces (named V{a|b|c}).
    struct BodyVertex {
        QString body, name;
        double u = 0, v = 0;
    };
    std::vector<BodyVertex> plane_vertices_;
    const BodyVertex *body_vertex_near(double u, double v);
    bool project_vertex_near(double u, double v);
    std::vector<BodyEdge> plane_edges_;
    bool plane_edges_ready_ = false;
    void collect_plane_edges();
    const BodyEdge *body_edge_near(double u, double v);
    // The curve of the sketch nearest to (u, v) within the click's reach, if any.
    const Curve *curve_near(double u, double v) const;
    double reach() const;           // how far a click reaches, in mm (a few pixels of the view)

    void auto_constrain(const QString &line, double u1, double v1, double u2, double v2);
    // The element a click would pick lights up under the cursor (Select, Dimension, Fillet, Trim, Erase).
    void update_hover(double u, double v);
    void clear_hover();
    std::vector<NgSketchCurve> hover_;
    QString hover_key_;
    void draw_selection();          // the picked entities in orange
    void rebuild_overlay();         // the signs, dimensions, axes and end marks, sized to the view now
    void show(const std::vector<NgSketchCurve> &preview = {}, const std::vector<NgSketchCurve> &selected = {});
    QString ensure_origin();        // the origin as a point of the sketch (made when first needed), its id
    QString ensure_axis(bool horizontal);   // an axis line of the sketch (made when first needed), its id
    // The origin or an axis near (u, v): "" when none; else the id of the point or axis line to take.
    QString anchor_near(double u, double v);
    void report_status(const QJsonObject &status);
    void mark_construction(const QByteArray &command, const QJsonObject &result);
    void show_grid();               // the grid in the view while the clicks snap to it
    double grid_step() const;       // the grid the clicks snap to: a round step a few pixels wide
    const Curve *curve_by_id(const QString &id) const;
    const Point *point_by_id(const QString &id) const;
    void dimension(const Curve &curve);

    NgDocument &document_;
    // Angular symmetries (Allow symmetry line): two lines about a third, held by two angle dimensions that are not shown;
    // the sketch shows a symmetry sign on the lines instead. Kept in a user parameter so the file carries them.
    struct Symmetry {
        QString a, b, axis;
        QStringList dims;   // the two angle dimensions
        QString apex;       // the point where the two lines cross, held on the line of symmetry ("" when they are parallel)
    };
    std::vector<Symmetry> symmetries_;
    QSet<QString> helpers_;   // the ids of the hidden helper entities of this sketch (kept in the document)
    void load_helpers();
    void save_helpers();
    bool mark_helpers_construction();   // helper curves are construction: no part of a profile (a pad must not be cut by them)
    void load_symmetries();
    void save_symmetries(const std::vector<Symmetry> &all);
    QSet<QString> open_marked_;   // sketches whose free ends are ringed (mark_open_ends)
    QString own_axis_id_;   // the line that is the sketch's Axis (drawn dash-dot)
    NgSketchSurface &surface_;
    bool active_ = false;
    QString uid_;
    Tool tool_ = Tool::Select;
    NgSketchFrame frame_;
    std::vector<NgSketchCurve> saved_;      // the sketch's own geometry, coloured by how far it is constrained
    std::vector<NgSketchCurve> decor_;      // axes, end marks, dimension lines: drawn beside the geometry
    std::vector<NgSketchLabel> labels_;     // constraint signs and dimension values
    std::vector<Point> points_;
    std::vector<Curve> curves_;
    std::vector<Constraint> constraints_;
    std::vector<Dim> dims_;
    struct DimHit {
        QString id;
        double u = 0, v = 0, value = 0;
        bool sign = false;                  // the sign of a constraint (H, V ...), not a dimension's value
        bool is_signed = false;             // a dimension that may be negative
    };
    std::vector<DimHit> dim_hits_;
    std::vector<Pick> related_;             // what a picked constraint holds: lit, but not what Delete takes
    QStringList selected_constraints_;      // constraints picked (by their sign, their value or the tree)
    QSet<QString> internal_;                // elements whose shape is defined, their place not (drawn blue)
    bool over_constrained_ = false;
    void find_internal(const QJsonObject &sketch);
    void recolor();
    int state_color(bool constrained, bool internal) const;
    void clear_picks();
    void anchor_at_origin();
    bool draws_points() const;                       // the tool's clicks make points of the sketch
    bool snap_to_axes(double &u, double &v) const;   // true when the place went onto one axis (not the origin)
    void anchor_on_axes();
    struct Aligned {
        QString u;   // the point this place stands above or below
        QString v;   // the point it is level with
    };
    Aligned align_points(double &u, double &v) const;   // with the outline's first point and the remembered ones
    void hint_snaps(double u, double v);                // what a click would take lights up; a point rested at is remembered
    void forget_tracked();
    struct AlignedClick {
        QPointF at;
        QString reference;
        bool vertical;
    };
    std::vector<AlignedClick> aligned_clicks_;
    QStringList tracked_;   // the points rested at with the current tool
    QString dwell_id_;
    class QTimer *dwell_ = nullptr;
    double pointer_[2] = {0, 0};
    int guides_ = 0;
    void constrain_points(const QString &type, const QString &a, const QString &b);
    std::vector<QPointF> axis_clicks_;               // the places of this shape clicked on an axis
    std::vector<QPointF> outside_clicks_;            // and on a corner or centre outside the sketch: held there
    void project_edge(double u, double v);
    // A drag with the Select tool: a point on its own, a curve with the whole sketch, or a dimension's place.
    enum class DragKind { None, Point, Sketch, Dimension, Window, Text };
    DragKind drag_kind_ = DragKind::None;
    QString drag_id_;
    double drag_last_[2] = {0, 0};
    bool drag_moved_ = false;
    int drag_depth_ = -1;   // the undo depth before a drag's first step: all its steps become one Undo
    int undo_depth();
    void merge_undo_since(int depth, const QString &label);
    // Window selection: a drag with the Select tool that starts on nothing makes a window; what lies wholly inside it
    // is marked while it is dragged and picked when it is let go.
    double drag_start_[2] = {0, 0};
    std::vector<NgSketchCurve> window_;     // the window's four sides, shown while it is dragged
    std::vector<Pick> window_hits_;         // what lies inside it now
    void window_to(double u, double v);
    std::vector<Pick> picks_in_window(double u0, double v0, double u1, double v1) const;
    bool curve_inside(const Curve &curve, double u0, double v0, double u1, double v1) const;
    void clear_window();
    QHash<QString, QPointF> dim_shift_;     // how far a dimension was dragged from where it is drawn first (sketch units)          // where each dimension's value is written: a double click there changes it
    QString origin_id_, axis_x_id_, axis_y_id_;
    QString dim_first_;                     // the Dimension tool's first pick (a point or an axis), "" when none
    std::function<bool(const QString &, double &, bool)> prompt_;
    bool ask_value(const QString &title, double &value, bool allow_negative = false);
    // A constraint chosen before its elements (the classic way: the command first, then what it takes): it waits here and
    // is made as soon as the picks fit it.
    QString pending_constraint_;
    bool selection_fits(const QString &kind, std::size_t points, std::size_t curves) const;
    void try_pending_constraint();
    // The tools of the drop-down groups that take several clicks, and those that pick curves.
    int draw_multi(double u, double v, const QJsonValue &first_value, const QJsonValue &here);
    // Corner between a spline and another curve: the kernel's fillet takes only lines and circular arcs, so both curves
    // are cut back from the corner and the ends joined by a tangent curve (a rounded corner).
    bool round_with_spline(const QString &first, const QString &second, double radius);
    QVector<QPointF> spline_pts_;
    QStringList spline_ids_;                // the point a click took (a spline joined to what is there), "" for a new one
    QStringList tan_lines_;
    QString connect_curve_;
    double connect_at_[2] = {0, 0};
    ChainArc chain_arc_ = ChainArc::None;
    int arc_step_ = 0;               // three-point arc of the chain: 0 waits for the through point, 1 for the end
    // The direction the curve that ends at a point leaves it in, for a tangent arc: false when no curve ends there.
    bool tangent_at(const QString &point_id, double &tx, double &ty) const;
    // Which side of a line a point is on, as a signed distance: positive above the x axis and to the right of the
    // y axis, else to the left of the line direction (its start to its end).
    double side_of(const Point &point, const Curve &line) const;
    // Moves a point to the other side of a line (a mirror of it), before a dimension holds it there.
    bool flip_point_side(const QString &point_id, const QString &line_id);

    std::vector<Pick> selection_;
    bool construction_ = false;
    bool snap_grid_ = false;
    NgSketcherSettings options_;
    QString fillet_first_;          // the Fillet tool's first line

    int clicks_ = 0;                // the clicks of the shape in flight
    int preview_size_ = 0;
    std::vector<NgSketchCurve> command_preview_;   // of the open Translate, Rotate or Scale
    int lit_count_ = 0;
    double first_[2] = {0, 0};      // its first point
    double second_[2] = {0, 0};     // an arc's second
    QString first_id_;              // ... and the id of the sketch point it is on ("" for a new one)
    QString chain_start_id_;        // a line chain: the point it began at (a click on it closes the chain)
};

} // namespace cadcat
