#pragma once

// SPDX-License-Identifier: MIT
//
// A drawing sheet as the kernel answers it (the `drawing` query, docs/VYKRESY.md): the groups of lines, arcs, texts and fills in
// millimetres of paper from the sheet's lower left corner, with the pens they are drawn with. This is only the reading of that
// answer into plain values for CADCAT's own commands and the tests; nothing here computes geometry.

#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>
#include <QColor>
#include <optional>
#include <vector>

namespace cadcat {

struct NgPen {
    double width = 0.18;          // millimetres of paper
    QVector<double> dashes;       // on, off, on, off ... in millimetres of paper; empty: continuous
};

struct NgDrawItem {
    enum class Kind { Line, Arc, Polyline, Fill, Shade, Text, Image };
    Kind kind = Kind::Line;
    QString pen;                  // the pen's name (Line, Arc, Polyline)
    QVector<QPointF> points;      // Line: the two ends; Polyline, Fill, Shade: the corners; Arc: the points along it
    bool closed = false;          // Polyline
    double grey = 0.5;            // Shade
    QString text;                 // Text
    QPointF at;                   // Text and Image: where
    double height = 3.5;          // Text: the letters' height in millimetres of paper
    double angle = 0;             // Text: radians, counterclockwise
    QString anchor;               // Text: "start", "middle" or "end"
    QSizeF size;                  // Image
    QImage picture;               // Image: the decoded PNG or JPEG (null for another kind)
};

struct NgDrawGroup {
    QString kind;                 // "view", "frame", "title-block", "dimension" ...
    QString id;                   // "view-front" ...; empty for the sheet's own groups
    QColor color;                 // the ink of a drawn line, arc or text the person gave a colour (invalid: the sheet's ink)
    QVector<NgDrawItem> items;
};

struct NgSheetView {
    int id = 0;
    QString type;                 // base, projected, section, detail
    QString group;                // the group its lines are in ("view-front")
    QRectF box;                   // where it stands on the sheet (millimetres of paper, y up)
    QString scale_text;
    int follow_visibility = -1;   // follows the 3D view's hidden bodies: 1 yes, 0 no, -1 left to the default (an assembly yes, a part no)
    int parent = 0;               // the view it comes from (0: none)
    QJsonValue direction;         // a base view: its direction as the kernel tells it (a name, or {toward_eye, x_axis})
    QStringList parts;            // a base view: the uids of the bodies it shows (empty while the kernel names other subjects)
    QVector<int> parent_chain;    // every view above it (parent, its parent ...): they move it along
};

// An annotation of the sheet as the tree lists it.
struct NgSheetNote {
    int id = 0;
    QString type;                 // linear, note, line, parts_list ...
    QString label;                // its text or value
    int view = 0;                 // the view it stands on (0: the sheet)
};

struct NgSheet {
    QString drawing;              // D1
    QString name;                 // the sheet's name
    int index = 0;
    int sheet_count = 1;
    double width = 297;
    double height = 210;
    QRectF frame;
    QRectF title_box;             // the title block and the revision table above it (empty when the sheet draws none): views stay out of it
    QString scale;
    QString size;
    QString orientation;
    QStringList warnings;
    QHash<int, QString> broken_notes;   // annotations whose geometry is gone: id -> why
    QHash<int, QRectF> broken_boxes;    // where they were last drawn (the kernel draws nothing for them)
    QHash<QString, NgPen> pens;
    QVector<NgDrawGroup> groups;
    QVector<NgSheetView> views;
    QVector<NgSheetNote> notes;
    bool valid() const { return width > 0 && height > 0; }
};

// Reads the `drawing` query's answer (`sheet` of it, the one the query was asked for). An answer without sheets gives an invalid sheet.
NgSheet read_sheet(const QJsonObject &answer);

// The size and place a scanned picture takes from two measured distances (docs/VYKRESY.md, calibrating a picture). `box` is its box on the
// sheet (millimetres of paper, y up) and `pixels` its size in pixels. Two clicked points of the picture and the real distance between them
// (millimetres on the part; `ratio` is paper per real millimetre, the view's scale) give the scale along x; a second pair gives the one along y.
// The first point of each pair keeps its place. Scales that differ by `tolerance` percent at most are averaged (the picture keeps its
// proportions); a larger difference is an affinity (each axis its own scale; `affinity` is then set). Without the second pair the scale of x
// serves both axes.
struct NgCalibration {
    QPointF at;                   // the box's lower left corner
    QSizeF size;                  // the box's size
    double scale_x = 0;           // paper millimetres per pixel
    double scale_y = 0;
    double difference = 0;        // percent between the two scales (0 without a second pair)
    bool affinity = false;
};
struct NgScalePair {
    QPointF a;
    QPointF b;
    double distance = 0;
};
std::optional<NgCalibration> calibrate_picture(const QRectF &box, const QSize &pixels, const NgScalePair &horizontal, const std::optional<NgScalePair> &vertical,
                                               double ratio, double tolerance, QString *problem = nullptr);

// The points of an arc as the kernel gives it (centre, radius, start and end angle in radians, counterclockwise, y up): chords
// within `tolerance` millimetres of the arc.
QVector<QPointF> arc_points(const QPointF &center, double radius, double start, double end, double tolerance = 0.02);

// What was picked in the 3D window for a first view's direction: a straight edge (a, b: its ends), a point (a) or a plane (plane: a is
// its normal, out of the material).
struct NgPickedGeometry {
    bool edge = false;
    bool plane = false;
    std::array<double, 3> a{};
    std::array<double, 3> b{};
};

// The direction of a first view as the 3D window shows it: `eye` towards the viewer, `up` the screen's up. With an `edge` (its direction)
// the view is turned about the line of sight until the edge stands upright (`upright`) or lies level on the sheet. Seen nearly square at the
// flat face `normal` (within 15 degrees) the view looks exactly square at it, and an edge nearly across the line of sight is seen in true
// length: a hand-turned view is never left a little askew. `problem` when the edge points at the viewer.
std::optional<QJsonObject> direction_from_view(const std::array<double, 3> &eye, const std::array<double, 3> &up, const std::array<double, 3> *edge,
                                               bool upright, const std::array<double, 3> *normal = nullptr, QString *problem = nullptr);

// The direction of a first view from a line and a plane: the view looks at the plane (toward_eye is its normal), the line, laid in the plane,
// is horizontal on the sheet (its sense chosen so that the sheet's up is the model's up). `problem` when the line stands square to the plane.
std::optional<QJsonObject> direction_from_line_and_plane(const std::array<double, 3> &line, const std::array<double, 3> &normal, QString *problem = nullptr,
                                                         const std::array<double, 3> *from = nullptr, const std::array<double, 3> *center = nullptr);

// The direction of a first view from picks, in the order they were made: a line (an edge, or two points) and a plane (a flat face or a
// datum plane), or two edges (the first runs horizontally on the sheet, the view looks
// at the plane of the two), an edge and a point (the plane through them, the edge horizontal) or three points (the line of the first two is
// horizontal, the view looks at the plane of the three). Returned as the kernel's {"toward_eye", "x_axis"}; the sheet's up is turned toward the
// model's Z (Y when the view looks along Z). Nothing is returned while the picks are not enough; `problem` says when they are enough and wrong
// (edges on one line, points on one line).
// With `center` (the middle of the part) the first line is the BOTTOM horizontal of the view: the sheet's up is turned toward the part,
// whatever the model''s Z says; without it up is the model''s Z.
// With `eye` (toward the eye of the 3D window) two lines, or points, are seen from the side the user looks at them from.
std::optional<QJsonObject> direction_from_picks(const std::vector<NgPickedGeometry> &picks, QString *problem = nullptr,
                                                const std::array<double, 3> *center = nullptr, const std::array<double, 3> *eye = nullptr);

} // namespace cadcat
