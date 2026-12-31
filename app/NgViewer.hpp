#pragma once

#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>

// SPDX-License-Identifier: MIT
//
// The 3D view: a native window holding an OCCT V3d_View.
//
// The kernel hands out the bodies as shapes through NgDocument (its
// body_shape, docs/kernel-contract.md, the viewer exception) and this
// widget only draws them: it models nothing and knows nothing about the
// model. Navigation follows the classic CAD mouse chords (NgChords.hpp): the
// middle button slides the model, middle + left turns it, middle +
// right zooms (drag up comes closer), the wheel zooms at the cursor
// and the left button alone never navigates.

#include <QJsonObject>
#include <QImage>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QPoint>
#include <QJsonValue>
#include <QWidget>

#include "NgChords.hpp"
#include "NgGraphicsSettings.hpp"
#include "NgSelectionSettings.hpp"
#include "NgGraphics.hpp"

#include <AIS_InteractiveObject.hxx>
#include <QSet>
#include <gp_Ax2.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <QDeadlineTimer>
#include <QHash>
#include <TopoDS_Shape.hxx>

#include <memory>
#include <array>
#include <optional>
#include <vector>

class QRubberBand;

class AIS_ColoredShape;
class TopoDS_Shape;

namespace cadcat {

struct NgPickedGeometry;
struct NgBody;

// A sketch's plane as the kernel's `sketch` query gives it: where its origin is, where its x and y axes
// point and its normal. The sketch's own coordinates (u, v) are along x and y from the origin.
struct NgSketchFrame {
    double origin[3] = {0, 0, 0};
    double x_axis[3] = {1, 0, 0};
    double y_axis[3] = {0, 1, 0};
    double normal[3] = {0, 0, 1};
};

// What the view draws of a sketch: a line from a to b, or a circle about a with radius r (sketch coordinates).
struct NgSketchCurve {
    enum class Kind { Line, Circle, Arc, Polyline };   // a polyline is a sampled curve (a spline, an ellipse)
    Kind kind = Kind::Line;
    std::vector<std::array<double, 2>> poly;   // the points of a polyline
    double a[2] = {0, 0};        // a line's start; a circle's or an arc's centre
    double b[2] = {0, 0};        // a line's end
    double radius = 0;
    double start_angle = 0;      // an arc runs counter-clockwise from this angle (radians, from the sketch's x axis)
    double end_angle = 0;        // ... to this one
    int color = 0;               // how it is drawn: see NgSketchColor
};

// The colours of a sketch in the view, as classic CAD draws them: geometry is white until it is fully constrained and then
// green, the axes yellow, construction geometry a muted blue, the dimensions and constraint signs green.
enum NgSketchColor { SketchWhite = 0, SketchGreen = 1, SketchYellow = 2, SketchConstruction = 3, SketchSelected = 4, SketchBlue = 5, SketchRed = 6,
                      SketchHover = 7, SketchAxis = 8,
                      SketchConstructionDone = 9, SketchAxisDone = 10 };   // fully constrained: green, the dashes stay

// A text over the sketch: a constraint's sign (H, V ...) or a dimension's value, at a place of the sketch plane.
struct NgSketchLabel {
    double at[2] = {0, 0};
    QString text;
    int color = SketchGreen;
};

// A sketch the part shows (classic CAD keeps a sketch in the picture until it is hidden): its plane and its curves.
struct NgDisplayedSketch {
    NgSketchFrame frame;
    std::vector<NgSketchCurve> curves;
    // For picking its elements (a projection into another sketch): the sketch, the entity behind each curve, and its points.
    struct Point {
        QString id;
        double u = 0, v = 0;
    };
    QString uid;
    QStringList curve_ids;
    std::vector<Point> points;
};

class NgViewer : public QWidget {
    Q_OBJECT

public:
    // The kernel's names of the elements picked in the view (a face, an edge, a vertex of a body), for what takes
    // them as sources: the projection into a sketch.
    struct PickedName {
        QString body;    // the kernel's body uid
        QString kind;    // "face", "edge", "vertex" or (asked for) "free_edge", an edge without a name
        QString name;    // the persistent name
        QStringList all_names;   // of a face: every name it has (name is the first)
        bool planar = false;   // a face on a plane: a sketch can stand on it
        std::array<double, 3> middle{};   // of an edge, in the kernel's place
        QStringList ends;   // of a straight edge: the names of its start and end vertices (the kernel's direction), "" where a vertex has none
        QString occurrence;   // the placement it was picked on (NgBody::occurrence and ::path)
        QString path;
    };
    std::vector<PickedName> picked_names(bool edges_without_names = false) const;
    // The places of the picked vertices (named or not), for what only needs where they are.
    std::vector<std::array<double, 3>> picked_vertices() const;
    // The faces, edges and vertices picked, in their place in the model (Modeleta's Measure tool reads them).
    std::vector<TopoDS_Shape> picked_shapes() const;
    // The bodies shown, in their place: those the picks lie on, all shown when nothing is picked (the Measure box).
    std::vector<TopoDS_Shape> box_shapes() const;
    // The shown bodies of these uids (of the occurrence `within` when not empty), for the box around parts of the tree.
    std::vector<TopoDS_Shape> box_shapes(const QSet<QString> &pieces) const;   // "uid|O1/O2" each
    // What an analysis draws over the model (Measure's draft colours, curvature combs); {} takes it off.
    // `cover`: the analysis paints the bodies' faces (draft, zebra, curvature map), so the bodies step aside meanwhile
    // (their own shading would show through where the two meshes differ).
    void set_analysis(std::vector<Handle(AIS_InteractiveObject)> objects, bool cover = false);
    // The picked straight edges (their ends) and points, in the order they were picked, where they are shown: a first view's direction.
    std::vector<NgPickedGeometry> picked_geometry() const;
    // The middle of the bounding box of the shown bodies with these uids (all shown bodies when the list is empty); false when nothing is shown.
    bool shown_center(const QStringList &uids, std::array<double, 3> &center) const;
    // The direction from the part toward the eye; false before the window is set up.
    bool toward_eye(std::array<double, 3> &eye) const;
    bool screen_up(std::array<double, 3> &up) const;
    // Of the body the picked edge `from`-`to` belongs to: the normal of the largest flat face that runs along the edge and is seen nearly
    // square (within 15 degrees of `eye`, either side). False when there is none.
    bool facing_normal(const std::array<double, 3> &eye, const std::array<double, 3> &from, const std::array<double, 3> &to,
                       std::array<double, 3> &normal) const;
    // While a dialog collects several elements, every click adds to the picks (as Ctrl + click does).
    void set_chain_picking(bool on) { chain_picking_ = on; if (!on) { mixed_picking_ = false; } }
    // With it a chain takes elements of any kind (edges, then a face), not only the kind of its first element (Hole).
    void set_mixed_picking(bool on) { mixed_picking_ = on; }
    // A command asks for a point or an axis: a click takes a vertex before the edge and the face it lies on.
    void set_point_first(bool on) { point_first_ = on; }
    // Insert Part: a left click names the place under the cursor and picks nothing.
    void set_placing(bool on) { placing_ = on; }
    // While a constraint waits for its elements, a hole, a cylinder or a cone under the cursor shows its imaginary axis (the classic dash-dot line).
    void set_axis_hover(bool on);
    // While a projection waits for its elements, a click in the sketch view picks bodies' elements, not sketch points.
    void set_project_picking(bool on) {
        project_picking_ = on;
        hover_sketch_.clear();
        light_sketch_elements();
    }
    // A form that takes a whole sketch: the sketch whose curve is under the cursor lights up, a click names it.
    void set_sketch_picking(bool on) {
        sketch_picking_ = on;
        hover_sketch_.clear();
        light_sketch_elements();
    }
    // An element of another sketch picked for a projection is "sketch:<sketch uid>:<c3 or p7>" among picked_wires();
    // without the entity it is the whole sketch (picked in the tree). A second pick of the same takes it out.
    void pick_wire(const QString &key, bool add);
    QString sketch_element_at(const QPoint &pos) const;   // of the shown sketches: a point before a curve
    // The wireframe elements picked for a projection (feature uids), and what kind one is ("point", "plane", "axis", "curve" ...).
    QStringList picked_wires() const { return chosen_; }
    QString construction_kind(const QString &uid) const;
    void drop_held() { clear_held(); }   // only what a row of the tree lit (not the picks)
    void drop_picks() {   // nothing stays selected (a form has closed)
        chosen_.clear();
        clear_held();
        if (selected_uid_.startsWith(QLatin1String("construct:")) || selected_uid_.startsWith(QLatin1String("datum:"))) {
            selected_uid_.clear();
        }
        clear_picks();
        apply_selection_look();
        light_sketch_elements();
    }
    // What is selected when a command starts (classic CAD: select first, then the command): the elements picked in the view and the
    // points, axes, planes and wireframe (Ctrl adds). `replay` hands one picked element to the command as if it were clicked.
    struct Preselection {
        std::vector<PickedName> picks;
        QStringList constructions;
    };
    Preselection preselection() const;
    // The Appearance panel. The looks of some bodies are put on again where they stand (no rebuilding of the picture);
    // `see_through` leaves those bodies solid and makes all the others glassy (empty: everything as it is).
    const NgGraphics &graphics() const { return graphics_; }
    void relook(const QSet<QString> &bodies);
    // The faces the looks of these keys would reach, lit while a menu offers them (empty: none).
    void preview_look(const QStringList &keys);
    QStringList bodies_with_feature_faces(const QString &feature) const;
    void set_see_through(const QSet<QString> &kept);
    bool see_through() const { return !kept_solid_.isEmpty(); }
    QString body_name(const QString &uid) const;
    int body_places(const QString &uid) const;   // how often it stands in the picture
    void set_appearance_wheel(bool on) { appearance_wheel_ = on; }
    // Move or Copy: arrows and rings (OCCT's manipulator) on the bodies of these uids, or on everything placed by these
    // top components; the picture follows the drag and the places given, the design is not touched.
    // The handles of a component held by constraints: their frame and which arrows and rings it has.
    struct MoveLimit {
        gp_Ax2 frame;
        std::array<bool, 3> arrows{}, rings{};
    };
    void move_begin(const QSet<QString> &bodies, const QSet<QString> &tops, const MoveLimit *limit = nullptr);
    void move_end();
    // The same handles only to look at, one set for every component that can move (they are not dragged).
    void show_freedom_marks(const std::vector<MoveLimit> &limits);
    void clear_freedom_marks();
    void move_handles(bool shown);
    void move_place(const gp_Trsf &motion);
    void move_place_each(const QHash<QString, gp_Trsf> &by_top);
    // The base planes lie over the model: where one is detected, the vertex or edge of a body under the cursor, if any.
    // `datum`: which plane is detected (-1: none). Both only just after a MoveTo.
    int detected_datum() const;
    bool under_datum() const;
    // A panel beside the view is about to come or go: through that resize the model stays where it is on the screen
    // (left to itself the view keeps its centre, and everything jumps by half the panel's width).
    void hold_picture() { hold_picture_.setRemainingTime(1000); }
    gp_Pnt move_pivot() const { return move_pivot_; }   // the middle of what moves, before the move
    double move_reach() const { return move_reach_; }   // half its size
    QPointF move_on_screen(const gp_Pnt &point) const;   // a point of the design in the widget (the checks aim with it)
    QSet<QString> tops_of_body(const QString &uid) const;
    // Several bodies and wireframe elements lit as picked together (the tree's Ctrl selection).
    void light_many(const QStringList &bodies, const QStringList &constructions);
    // What an open command's form holds, told by the definition it sends to the kernel: its faces, edges, vertices and wireframe
    // stay lit until the form closes (drop_picks).
    void set_held(const QJsonValue &definition);
    // A finding of Check Geometry lit as held: its faces and edges by name, else the free edges within its box.
    void hold_finding(const QJsonObject &finding);
    // The faces a feature made (the kernel names them F<uid>:...) lit as held; false (nothing changed) when it made none.
    bool hold_feature_faces(const QString &uid);
    // The centre of the faces a feature made (weighted by their areas), in the kernel's place; false when it made none.
    bool feature_centre(const QString &uid, std::array<double, 3> &out) const;
    // The feature a face belongs to, told by its names: the newest feature (highest number) among them; "" when it has none.
    static QString feature_of_names(const QStringList &names);
    // A feature whose wireframe is not to be picked (a form's own preview lies on what is to be clicked); "" none.
    void set_unpickable(const QString &uid) { unpickable_ = uid; }
    void replay(const PickedName &pick);
    // The view straight onto the plane of the sketch (the sketch's x to the right, y up), whatever the camera did.
    void look_at_sketch();

    // The standard views, named as the classic compass names them.
    enum class Direction { Iso, Front, Back, Top, Bottom, Left, Right };

    // The classic Render Style submenu: shaded alone, shaded with the
    // faces' boundaries drawn (its "Hidden Lines"), or wireframe.
    enum class Style { Shading, HiddenLines, Wireframe };

    // The left button's job, set by the View menu's tools; the middle
    // button always keeps its turn/slide meaning.
    enum class Tool { Navigate, ZoomArea, Pan, Rotate, ZoomInOut };

    explicit NgViewer(QWidget *parent = nullptr);
    ~NgViewer() override;

    NgViewer(const NgViewer &) = delete;
    NgViewer &operator=(const NgViewer &) = delete;

    // Draws `bodies` instead of what the view showed before. `fit`
    // frames them with the camera (after opening or a new document).
    // Bodies given before the window exists are kept for its first
    // show.
    void show_bodies(std::vector<NgBody> bodies, bool fit);
    // The bodies around a part edited in the context of its product: drawn grey and see-through, not picked. {} clears them.
    void set_context(std::vector<NgBody> bodies);
    // The graphic properties of the bodies, their faces and the elements of the wireframe, drawn at the next display.
    void set_graphics(NgGraphics graphics) { graphics_ = std::move(graphics); }

    // Empties the view.
    void clear_bodies();

    // Writes what the view last drew to an image file (.png, .bmp).
    // The verification's door: the screen capture of a GL child window
    // is not to be trusted, the view's own buffer is.
    bool dump_to(const QString &path);

    bool shaded() const { return style_ != Style::Wireframe; }
    bool is_perspective() const { return perspective_; }
    bool frames_shown() const { return frames_shown_; }
    bool compass() const { return compass_; }
    Style style() const { return style_; }
    Tool tool() const { return tool_; }
    // The occurrence of the origin plane construction_at last found (instances of one part share the plane's uid).
    QString construction_occurrence() const { return construction_occurrence_; }

    // The construction elements of the part (points, planes, axes made with the Wireframe bar), drawn over the model.
    struct ConstructionItem {
        QString uid;                   // the kernel's feature: a click on it names it
        QString top;                   // of an assembly: the occurrence at the top it stands in (a move carries it)
        QString occurrence;            // of an assembly's origin plane: the names of the occurrences down to its part
        QString kind;                  // "point", "plane", "axis" or "frame" (an axis system: a is the origin, b the X axis, c the Y axis)
        double a[3] = {0, 0, 0};       // a point; a plane's or an axis's origin
        double b[3] = {1, 0, 0};       // a plane's x axis; an axis's direction
        double c[3] = {0, 1, 0};       // a plane's y axis
        std::vector<std::array<double, 3>> polyline;   // a "curve" (a spline): the points it is drawn through
        std::vector<size_t> breaks;                    // ... indices that no line leads to (a curve of separate runs)
        double low[3] = {0, 0, 0}, high[3] = {0, 0, 0};   // ... and its box (set_construction), to skip it far from the mouse
        int degree = 0;                                // ... and the B-spline itself, for measuring: its degree,
        std::vector<std::array<double, 3>> poles;      // poles
        std::vector<double> knots;                     // and full knot vector
        QJsonArray pieces;                             // or its straight and round pieces (a Corner), as the kernel gives them
        bool endpoint = false;         // a point that is an end of a line (uid "F5:start" / "F5:end"): a small dot
        bool finite = false;           // an axis drawn from a + t0 * b to a + t1 * b (b a unit vector) instead of across the view
        double t0 = 0, t1 = 0;
        int symbol = 0;                // a point's mark (NgGraphic::symbol), 0: the cross
        int width = 0;                 // an axis's or a plane's border line: thickness 1 to 8, 0: as drawn by default
        int line_type = 0;             // its type of line (NgGraphic::line_type), 0: solid
        int opacity = -1;              // a plane's opacity 0 to 100, -1: as drawn by default
        bool colored = false;          // drawn in a colour of its own (the origin planes of another part: blue, red, green)
        double rgb[3] = {1, 1, 1};
    };

    // The line Measure Between draws from one element to the other, with what it says; {} takes it off.
    struct MeasureMark {
        double a[3] = {0, 0, 0};
        double b[3] = {0, 0, 0};
        QString text;
        bool strong = false;   // the measure picked in the tree: heavier and red
        std::vector<std::array<double, 3>> along = {};   // a curve's length: drawn along these, the text at the middle
        bool ends = true;      // the round ends; none on an outline (an envelope's circle)
        bool line = true;      // false: only the value, the see-through envelope draws the edges
        bool refused = false;  // red: a point left out of a plane
    };
    void set_measure_marks(std::vector<MeasureMark> marks);
    // A constraint's symbol in the picture: at each element it holds, on the placement it stands in; `whole` names a
    // component at the top instead (a Fix), marked at its middle. {} takes them off.
    struct ConstraintMark {
        std::vector<std::pair<QString, QJsonObject>> elements;   // occurrence ("Valec:1") and the kernel's geometry
        QString whole;                                            // the occurrence uid of a fixed component
        QImage symbol;
        QString text;                                             // the distance or angle it holds
        bool broken = false;
    };
    void set_constraint_marks(std::vector<ConstraintMark> marks);
    // The envelope of the measured bodies as a see-through body; a null shape takes it off.
    void set_envelope_body(const TopoDS_Shape &body);
    // The common volume of two placed bodies (Interference Check), by body uid and occurrence path; a null shape when there is none.
    TopoDS_Shape clash_shape(const QString &uid_a, const QString &path_a, const QString &uid_b, const QString &path_b) const;
    void clear_clash();
    // Section Analysis: the bodies shown are cut at the plane (what lies toward its normal goes), the cut faces hatched; the
    // plane is drawn with an arrow that drags it.
    // `handles`: with the plane, its arrow and ring (while the panel is open).
    void set_section(const gp_Pnt &origin, const gp_Dir &normal, const gp_Dir &turn_axis, bool handles);
    void hatch_section();   // the cut faces filled and hatched, once the plane rests
    void clear_section();
    bool section_plane(gp_Pnt &origin, gp_Dir &normal) const;
    QPoint section_arrow_middle() const;   // where the arrow stands in the widget
    QPoint section_ring_handle() const;    // where an end of the turning ring stands
    bool model_box(gp_Pnt &low, gp_Pnt &high) const;
    std::vector<gp_Ax1> hole_axes() const;   // the axes of the round holes of the bodies shown
    double model_length(int pixels) const;   // what so many pixels of the view span in the model
    // Where two parts touch: faces lying on one another (the same plane or cylinder), found between the bodies shown.
    struct Contact {
        QString a, b;         // the two placements, by their names
        double area = 0;      // mm²
        TopoDS_Shape faces;
    };
    std::vector<Contact> find_contacts() const;
    // Over everything: common volumes red, touching faces green; one shape or a compound of many.
    void show_interference(const TopoDS_Shape &shape, bool contact);
    // The planes fitted through picked points, see-through; a null shape takes them off.
    void set_plane_body(const TopoDS_Shape &body);
    // The direction from the model to the eye.
    std::array<double, 3> towards_eye() const;
    // Places in the part a double click edits (a hole's dimensions): told by spot_double_clicked with the place in the list. {} takes them off.
    void set_edit_spots(std::vector<std::array<double, 3>> places) { edit_spots_ = std::move(places); }
    // Points a command offers to be clicked (the ends of its curve): dots over everything; a click on one is told by
    // end_mark_picked with its place in the list. {} takes them off.
    // `hollow`: the marks (by place in the list) drawn as grey rings, e.g. a place left out of a pattern.
    void set_end_marks(std::vector<std::array<double, 3>> places, std::vector<bool> hollow = {});
    size_t end_mark_count() const { return end_marks_.size(); }   // for the window tests
    // The marks of the measures Keep measure kept (the visible ones): drawn whenever the part is, beside the window's own.
    void set_kept_marks(std::vector<MeasureMark> marks);
    // What a picked element is as geometry, for the infinite measure: a point, a straight line (a line edge) or a plane (a planar face).
    struct Geometry {
        QString type;                  // "point", "line", "plane"; "" when the element is none of them
        double o[3] = {0, 0, 0};       // the point; a line's or a plane's origin
        double d[3] = {0, 0, 1};       // a line's direction; a plane's normal
    };
    // The most recent pick (a face, an edge or a vertex of a body): a handle that keeps its shape for later measures (0: none), what it is
    // as geometry, where an arc or a sphere has its centre, where an edge ends, and where the click fell (the point on the surface and the
    // ray through the screen).
    struct PickInfo {
        int handle = 0;
        Geometry geometry;
        bool has_center = false;
        double center[3] = {0, 0, 0};
        bool has_ends = false;
        double ends[2][3] = {{0, 0, 0}, {0, 0, 0}};
        // A face of revolution (a hole, a cylinder, a cone, a torus): its axis in the picture's place, and how far along it the face reaches
        // (from the origin: t0 to t1, either may be negative).
        bool has_axis = false;
        double axis_origin[3] = {0, 0, 0};
        double axis_direction[3] = {0, 0, 1};
        double axis_t0 = 0, axis_t1 = 0;
        bool has_click = false;
        double click[3] = {0, 0, 0};
        bool has_ray = false;
        double ray_o[3] = {0, 0, 0};
        double ray_d[3] = {0, 0, 1};
    };
    PickInfo last_pick();
    // The axis of a round face of a displayed body (has_axis false for any other face), where the picture shows it.
    PickInfo axis_of_face(const QString &body_uid, const QString &face_name, const QString &occurrence = QString());
    // The axis (0 X, 1 Y, 2 Z) of the axis system `uid` that the last click landed on, once; -1 when it was not clicked in the view.
    int take_frame_axis(const QString &uid) {
        const int axis = frame_picked_ == uid ? frame_axis_ : -1;
        frame_picked_.clear();
        return axis;
    }
    // Where a point of the model is in the window (logical pixels); for diagnostics that click there.
    QPoint window_of(double x, double y, double z) const;
    // The ray through the screen of the last click, once (false: none since it was taken).
    bool take_click_ray(double (&origin)[3], double (&direction)[3]) {
        if (!click_has_ray_) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            origin[i] = click_ray_o_[i];
            direction[i] = click_ray_d_[i];
        }
        click_has_ray_ = false;
        return true;
    }
    // What Measure Item tells about a kept shape (docs/MERENI.md): a point, an edge (line, arc, curve), a face, a body.
    struct ShapeProps {
        QString category;              // "point", "edge", "arc", "surface", "volume"
        QString description;           // "Vertex", "Line", "Arc", "Plane", "Cylinder", "Solid" ...
        double point[3] = {0, 0, 0};   // a vertex
        bool has_length = false;
        double length = 0;
        bool has_ends = false;
        double ends[2][3] = {{0, 0, 0}, {0, 0, 0}};
        bool has_direction = false;
        double direction[3] = {0, 0, 1};
        bool has_radius = false;
        double radius = 0;
        double sweep = 0;              // an arc's angle in radians
        double center[3] = {0, 0, 0};
        bool has_area = false;
        double area = 0;
        bool has_cog = false;
        double cog[3] = {0, 0, 0};     // the geometric centre of gravity (no material)
        bool has_perimeter = false;
        double perimeter = 0;
        bool has_plane = false;
        double plane[4] = {0, 0, 1, 0};   // A, B, C, D of Ax + By + Cz - D = 0
        bool has_volume = false;
        double volume = 0;
        double anchor[3] = {0, 0, 0};  // where the figure is written in the view
    };
    bool shape_properties(int handle, ShapeProps &out);
    // Several displayed bodies kept as one shape (a part of an assembly, the whole part).
    int compound_handle(const QStringList &uids, const QString &within = QString());   // within: only placements through this occurrence (or path)
    // The least distance between two kept shapes, with the two nearest points.
    bool distance_between(int first, int second, double &distance, double on_first[3], double on_second[3]);
    // A displayed body's shape kept the same way (0: no such body).
    int body_handle(const QString &uid, const QString &within = QString());
    // A spline of the wireframe as its exact edge, kept the same way (0: no such curve).
    int curve_handle(const QString &uid);
    // The least distance between a kept shape and an infinite point, line or plane, with the two nearest points (the shape's, the other's).
    bool distance_to_infinite(int handle, const Geometry &infinite, double &distance, double on_shape[3], double on_infinite[3]);
    // The faces and edges a kernel error is about (its `places`), drawn red over the body until the next call; {} takes them off.
    struct Place {
        QString kind;   // "face", "edge" or "point"
        QString body;   // the kernel's body uid
        QString name;   // the persistent name
        std::array<double, 3> at{};   // a point's place (it belongs to no body)
        bool blue = false;   // drawn blue: a face that stays (Remove Face's "heal into")
    };
    void set_places(const std::vector<Place> &places);
    // The tangent chain an edge belongs to (the edges that run on from it smoothly, as a fillet takes them): its two ends with the kernel's names
    // of their vertices, and the places at the given fractions of its length counted from `first`. open == false: the chain closes on itself.
    struct ChainInfo {
        bool ok = false;
        bool open = true;
        QString first_vertex, last_vertex;
        double first[3] = {0, 0, 0}, last[3] = {0, 0, 0};
        double length = 0;
        std::vector<std::array<double, 3>> at;   // one per fraction asked, from the first end
    };
    ChainInfo chain_of(const QString &body, const QString &edge, const std::vector<double> &fractions);
    // While a measure window is open, a click picks an element of any kind (up to two stay lit), not only one kind as a chain does.
    void set_measure_picking(bool on) { measure_picking_ = on; }

    // What View > Show / Hide leaves out of the picture (set_hidden_kinds).
    enum HiddenKind { HideOriginPlanes = 1, HidePlanes = 2, HideWireframe = 4, HideSurfaces = 8, HideConstraintMarks = 16 };

public slots:
    void fit_all();
    // Zooms so that this box of the open sketch fills the view.
    void fit_sketch_box(double u0, double v0, double u1, double v1);
    // Moves the camera by a rigid motion (row-major 4 x 4): a picture drawn in other coordinates stays where it was on the screen.
    void carry_camera(const std::array<double, 16> &motion);

    // Selects a body by its kernel uid in the picture (the tree asked); "" clears the selection.
    // Does not emit body_picked.
    void select_body(const QString &uid);
    // Several bodies at once: what a selected component or sub-assembly stands for.
    void select_bodies(const QStringList &uids, const QString &within = QString());
    // The classic Reframe On: the camera frames this body (by its kernel uid) alone.
    void reframe_on(const QString &uid);
    void probe_picks(const QString &path);   // diagnostics, see CADCAT_PICK_PROBE
    // One step of the Zoom In / Zoom Out buttons: >1 comes closer, <1 goes away.
    void zoom_step(double factor);
    void set_direction(Direction direction);

    // The View menu's Render Style submenu and its left button tools.
    void set_style(Style style);
    void set_tool(Tool tool);

    // The compass: OCCT 8.0 has no compass object anymore, so the
    // corner trihedron plays its part.
    void set_compass(bool on);
    // Tools > Options > Mouse and Navigation changed: read the scheme again.
    void reload_mouse_options();
    void reload_selection_options();
    // Tools > Options > Graphics changed: read the look again and redraw the bodies.
    void reload_graphics_options();
    void reset_compass();

    // Classic CAD frames a part with its three origin datums - the xy, yz and
    // zx planes standing as translucent squares about the origin. Their
    // size belongs to the screen, not to the model: zoom in and the
    // squares come closer at the same size, as the classic do. The kernel
    // knows the same three as the plane references "xy", "xz" and "yz";
    // these are their picture, drawn here and touching no body (the tree
    // names them the same).
    void set_datum_planes(bool on);
    // The construction elements of the part (points, planes, axes made with the Wireframe bar), drawn over the model.
    void set_construction(std::vector<ConstructionItem> items);
    int construction_count() const { return int(construction_.size()); }   // diagnostics
    QString selected_body() const { return selected_uid_; }                // diagnostics
    // The placement of the body last clicked (NgBody::path), empty where the click hit none.
    QString clicked_path() const { return clicked_path_; }
    // Everything selected as a body: the one body, or all the bodies of a component.
    QStringList selected_bodies() const {
        QStringList all = selected_more_;
        if (!selected_uid_.isEmpty()) {
            all.prepend(selected_uid_);
        }
        return all;
    }
    const std::vector<NgBody> &context_bodies() const { return context_; }  // diagnostics
    const std::vector<ConstructionItem> &construction_items() const { return construction_; }
    // While a command waits for a plane (Sketch chosen before a plane), the plane under the cursor lights up
    // before the click.
    void set_plane_hover(bool on);
    // While a command needs the place of a click on a face (Hole), the point under the cursor is kept as the cursor moves.
    void set_click_tracking(bool on) { click_tracking_ = on; }

    bool datum_planes() const { return datum_planes_; }

    // Orthographic or perspective projection.
    // The hidden space (Swap visible space) has a light blue background of its own, so that it is not taken for the visible one.
    void set_hidden_space(bool on);
    bool hidden_space() const { return hidden_space_; }
    void set_perspective(bool perspective);
    void view_along(double x, double y, double z);   // look against this direction (a face's normal: square to the face)
    // The picture brought to the widget's size and drawn at once (before something long blocks the event loop).
    // A check: how long a turned redraw and a look under the cursor take, in ms.
    QString debug_timing();
    void sync_size();
    QSize picture_size() const;   // the size OCCT draws at, in device pixels
    // Every plane, the wireframe or the surfaces left out of the picture at once; the model is not touched.
    void set_hidden_kinds(int kinds);
    // What set_hidden_kinds leaves out, as the tree knows it, so that its rows are grey: wireframe and plane uids, body and
    // feature uids, and "ctxbody:<name>" for the rows of an assembly's parts.
    QSet<QString> names_hidden_by_kind() const;
    void set_frames_shown(bool shown);               // the axis systems drawn or not (Measure still reads them)

    // The sketcher's face of the view: looking straight at the plane, the left button's clicks and the
    // cursor's moves arrive as sketch coordinates instead of picking bodies (the classic Sketcher view).
    void begin_sketch(const NgSketchFrame &frame);
    void end_sketch();
    bool in_sketch() const { return sketching_; }
    // How many millimetres of the sketch plane one pixel of the view covers (the reach of a click).
    double sketch_scale() const;
    // The grid in the plane of the sketch, `step` millimetres between its lines; zero takes it away. `key` says in the
    // lower left corner of the view how large the squares are.
    void set_sketch_grid(double step, const QString &key = QString());
    // The texts over the sketch being drawn (constraint signs, dimension values).
    void set_sketch_labels(const std::vector<NgSketchLabel> &labels);
    // The sketches the part shows (the visible ones of the timeline), apart from the one being drawn.
    void set_displayed_sketches(const std::vector<NgDisplayedSketch> &sketches);
    // The sketch's curves (`saved`) and the one being drawn (`preview`), over the bodies.
    void set_sketch_curves(const std::vector<NgSketchCurve> &saved, const std::vector<NgSketchCurve> &preview,
                           const std::vector<NgSketchCurve> &selected = {});

signals:
    void place_clicked(double x, double y, double z);
    // The view gave the left button tool back on its own (Esc, or the
    // end of a Zoom Area) - the menu unchecks its action then.
    void tool_done();
    // A handle of the move dragged: the motion since the button went down.
    void move_dragged(const gp_Trsf &motion);
    void move_released(const gp_Trsf &motion);
    void move_cancelled();
    // Ctrl + wheel over a face while the Appearance panel is open: steps up or down.
    void face_wheel(const QString &body, const QString &face, int steps);
    // The section's arrow dragged: how far along the plane's normal since the button went down.
    void section_drag_started();
    void section_dragged(double delta);
    // Its ring dragged: how many degrees about the turning axis since the button went down.
    void section_turn_started();
    void section_turned(double degrees);

    void end_mark_picked(int index);
    // The cursor came over a point, axis or plane of the wireframe (its uid), or left it ("").
    void construction_hovered(const QString &uid);
    // A double click on a point, plane or line of the part (the wireframe): its feature's uid.
    void construction_double_clicked(const QString &uid);
    // A face double-clicked (the kernel's name of it): the feature that made it is to be edited.
    void face_double_clicked(const QString &name);
    void body_double_clicked();   // a double click on a body (no face of a feature picked): in an assembly, its part
    void spot_double_clicked(int index);

    // A click of the left button on the picture picked this body (the kernel's body uid), or nothing
    // ("" : the click fell on empty space). The tree selects the matching row.
    void body_picked(const QString &uid);
    void plane_point_picked(double x, double y, double z);   // measuring, Ctrl + click on a vertex
    void measure_dropped();                                  // measuring, Esc

    // The click landed on a face or an edge of a body: its body uid, the kind ("face" or "edge"),
    // its number among the body's faces/edges (from 1) and a line a person can read.
    void element_picked(const QString &body_uid, const QString &kind, int number, const QString &text);
    void sketch_picked(const QString &uid);   // set_sketch_picking: a curve of that sketch clicked

    // While sketching: a click of the left button, and the cursor's moves, in sketch coordinates.
    void sketch_clicked(double u, double v);
    void sketch_moved(double u, double v);
    // The camera moved (pan, zoom, turn) while sketching: what is sized in pixels is drawn again.
    void sketch_view_changed();
    // A double click of the left button while sketching (a dimension's value is changed with it).
    void sketch_double_clicked(double u, double v);
    void sketch_wheel(int wheel_delta);   // the wheel while a sketch is open: the tree scrolls, the view does not zoom
    // A drag of the left button while sketching: where it began, where it is now, where it ended.
    void sketch_drag_begin(double u, double v);
    void sketch_drag_to(double u, double v);
    void sketch_drag_end(double u, double v);
    // A right click on the picture (not sketching): what is under it is picked, then its menu is asked for.
    void context_menu_requested(const QPoint &global);
    // A right click while sketching: where in the sketch, and where on the screen (for the element's menu).
    void sketch_context(double u, double v, const QPoint &global);
    // Esc while sketching: the sketcher ends the line in flight, or leaves.
    void sketch_escape();

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    // The face, edge or vertex under the cursor lights up before the click ("" position: none).
    void hover_element(const QPoint *at, bool of_chain_kind = false);
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

    // OCCT paints the window itself; Qt must give it no painter
    // (the WA_PaintOnScreen recipe).
    QPaintEngine *paintEngine() const override;

private:
    // Makes the viewer, context and view over this widget's native
    // window; called by the first show.
    void init_occt();

    // Displays pending_ and empties it.
    void display_pending(bool fit);
    void colour_body(const Handle(AIS_ColoredShape) &object, const NgBody &body, const TopoDS_Shape &geometry);

    // Draws the datum squares at the size the current zoom wants, so
    // they hold their measured size on the screen.
    void display_datum_planes();
    // keep_curves: a zoom only - the curves do not depend on it and stay as they are drawn (a spiral of
    // thousands of segments made the zoom and the turning jerk).
    void display_construction(bool keep_curves = false);
    // The wireframe element under a click (a point, then an axis, then a plane), by what is drawn on screen: they lie over
    // the solids, so they are chosen by their picture, not by their depth.
    mutable QString construction_occurrence_;
    QString construction_at(const QPoint &pos) const;
    // A vertex of a body seen under the cursor (no face in front of it): it is taken rather than a curve, an axis or a plane
    // drawn over it.
    bool vertex_at(const QPoint &pos) const;
public:
    // The number a vertex of a shown body has in the picture ("Vertex 42", as the status bar says it), found by its place;
    // 0 when the body is not shown or has no vertex there.
    int vertex_number(const QString &body, const std::array<double, 3> &at) const;
private:
    mutable QString frame_picked_;   // the axis system the last pick landed on, and which of its axes
    mutable int frame_axis_ = -1;
    std::vector<ConstructionItem> construction_;
    bool axis_hover_ = false;   // set_axis_hover

    // Paints the selection: the selected body orange, the selected origin plane stronger and with a
    // thicker border; everything else as it was.
    void apply_selection_look();
    void apply_construction_look();   // a selected point, plane or axis drawn heavier

    // Takes the picked faces, edges and vertices (and their markers) off the picture.
    void clear_picks();

    // How many screen pixels one millimetre of the model takes where the
    // origin stands, measured off the view's own projection.
    double pixels_per_model_unit() const;

    // Re-draws the datum squares when the zoom moved since the last
    // time they were measured (the wheel, a fit, a view direction).
    void sync_datum_planes();
    int hover_datum_ = -1;           // the datum plane under the cursor while a plane is awaited
    bool plane_hover_ = false;
    bool mixed_picking_ = false;
    bool point_first_ = false;
    bool placing_ = false;
    bool click_tracking_ = true;   // the place under the cursor is kept as it moves, for the commands that need where a face was clicked

    // The orbit turns the camera about the middle of the part (the centre of what the bodies
    // fill), the way the classic rotation sphere sits on the part, and not about the origin.
    void begin_orbit(const QPoint &at);
    void orbit_to(const QPoint &to);
    // The point a middle click on an element chose to turn about (its centre of gravity).
    std::optional<std::array<double, 3>> held_pivot_;
    bool centre_of_element_at(const QPoint &pos, std::array<double, 3> &out);

    struct Occt;
    const std::unique_ptr<Occt> occt_;

    // Sketch coordinates under a window position (device pixels); false when the ray misses the plane.
    bool sketch_point_at(const QPoint &window_pos, double &u, double &v) const;
    std::vector<std::array<double, 3>> edit_spots_;

    bool sketching_ = false;
    bool chain_picking_ = false;
    bool measure_picking_ = false;
    bool frames_shown_ = true;
    bool click_has_point_ = false;
    bool click_has_ray_ = false;
    double click_point_[3] = {0, 0, 0};
    double click_ray_o_[3] = {0, 0, 0};
    double click_ray_d_[3] = {0, 0, 1};
    std::vector<MeasureMark> measure_marks_;
    std::vector<ConstraintMark> constraint_marks_;
    void display_constraint_marks();
    TopoDS_Shape envelope_body_;
    TopoDS_Shape plane_body_;
    std::vector<MeasureMark> kept_marks_;
    void display_measure();
    NgSketchFrame sketch_frame_;
    NgGraphics graphics_;
    QSet<QString> kept_solid_;       // see through: these bodies stay as they are
    bool appearance_wheel_ = false;
    gp_Pnt move_pivot_{0, 0, 0};
    double move_reach_ = 10.0;
    gp_Ax2 move_frame_;   // the directions of the handles
    void draw_section();
    double section_parameter(const QPoint &pos) const;
    bool on_section_arrow(const QPoint &pos) const;
    bool on_section_ring(const QPoint &pos) const;
    double section_bearing(const QPoint &pos) const;
    void drop_section_marks(bool fill_only);
    bool section_dragging_ = false, section_turning_ = false;
    double section_drag_start_ = 0;
    bool move_dragging_handle_ = false;
    QDeadlineTimer hold_picture_{0};
    std::vector<NgBody> context_;   // the bodies around the part (the product's others), read-only
    void display_context();
    std::vector<NgBody> pending_;   // bodies before the first show
    std::vector<NgBody> shown_;     // the bodies on show (their shapes carry the names of faces, edges, vertices)
    bool project_picking_ = false;
    bool sketch_picking_ = false;
    void light_sketch_elements();   // the picked and the pointed at elements of the shown sketches
    struct SketchElement {
        QString key;
        std::vector<std::array<double, 3>> run;   // a point: one
    };
    std::vector<SketchElement> sketch_elements_;
    QString hover_sketch_;
    bool initialized_ = false;
    bool perspective_ = false;
    bool compass_ = true;
    bool datum_planes_ = false;
    int hidden_kinds_ = 0;           // HiddenKind bits
    bool hidden_by_kind(const NgBody &body) const;
    bool hidden_by_kind(const ConstructionItem &item) const;
    std::vector<std::array<double, 3>> end_marks_;
    QString hover_construct_;        // the wireframe element under the cursor, lit before the click
    void hover_construction(const QString &uid);
    double datum_scale_ = 0.0;      // pixels per millimetre the squares were built for
    Style style_ = Style::HiddenLines;   // the classic usual look: shading with edges
    Tool tool_ = Tool::Navigate;

    Qt::MouseButtons dragging_ = Qt::NoButton;   // the left-button tool in flight
    void apply_graphics();
    NgGraphicsSettings gfx_;
    bool hidden_space_ = false;
    NgSelectionSettings selection_;
    NgChordTracker chords_;                      // what the buttons mean now (NgChords.hpp)
    NgNavAction nav_ = NgNavAction::None;        // the navigation chord in flight
    // How smoothly a drag of the picture ran, for the log: its steps, what they took, and how long it lasted.
    struct {
        int steps = 0, paints = 0;
        double total_ms = 0.0, worst_ms = 0.0, paint_ms = 0.0;
        QElapsedTimer since;
    } drag_stats_;
    void log_drag();
    QPoint last_pos_;
    QPoint press_pos_;               // where the left button went down
    bool sketch_press_ = false;      // the left button went down while sketching
    bool sketch_dragging_ = false;   // and has moved far enough to be a drag
    bool click_candidate_ = false;   // the left button is down alone and has not dragged yet
    QStringList selected_more_;      // further bodies selected beside selected_uid_ (a component)
    QString selected_uid_;           // the body selected now, kept over a redisplay
    QStringList chosen_;             // wireframe elements picked together with Ctrl
    QStringList held_wire_;          // wireframe elements an open form holds
    QString unpickable_;
    void clear_held();
    void show_held(const std::vector<TopoDS_Shape> &shapes, const QStringList &wire);
    QString clicked_path_;
    QString selected_within_;   // select_bodies: the placement the lit bodies are of (empty: all of them)
    std::vector<PickedName> replayed_;   // while `replay` runs: what picked_names answers
    QPoint orbit_start_;                         // where the orbit began
    QPoint zoom_anchor_;                         // Zoom Area's first corner
    QRubberBand *rubber_band_ = nullptr;         // the Zoom Area band
};

} // namespace cadcat
