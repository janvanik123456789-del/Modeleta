// SPDX-License-Identifier: MIT
//
// Measure Between (the classic Measure toolbar, docs/MERENI.md): a floating window that takes two elements - a body, a face, an edge, a
// vertex or a datum, picked in the 3D view or in the tree - and shows the minimum distance between them, the angle and the line
// that joins them. Nothing is stored unless Keep measure is on (a later step). The window does not pick by itself: the shell tells it
// what was picked (feed), and it asks the kernel's `measure` query.
#pragma once

#include "NgViewer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QString>
#include <QToolButton>
#include <QVector>

#include <array>
#include <functional>
#include <vector>

namespace cadcat {

class NgDocument;

// What was picked: a body, a face / edge / vertex of it, or a datum (a plane, an axis or a point of the part).
struct NgMeasureItem {
    QString kind;          // "body", "face", "edge", "vertex", "datum"
    QString body;          // the kernel's body uid; for a datum the feature uid or the origin plane's name ("xy")
    QString name;          // the persistent name of the face / edge / vertex
    QString occurrence;    // the path of the occurrence that places the body ("O1/O4"), "" in a part
    QString label;         // what the person reads
    int handle = 0;                    // the viewer's kept shape of the element (0: none)
    NgViewer::Geometry geometry;       // what it is as a point, a line or a plane ("" type: none of them)
    bool outside_kernel = false;       // an element of another part of the assembly: only the view knows where it is
    bool infinite = false;             // measured as the whole line or plane it lies on (Any geometry, infinite; a datum of another part)
    bool component = false;            // a whole product or part: only its kept shape (handle) tells where it is
    NgViewer::PickInfo extras;         // what the click told besides: where it fell, the ends of an edge, the centre of an arc
    int product_handle = 0;            // the shape of the product (the outermost component) the picked body belongs to
    int part_handle = 0;               // and of the part (the innermost)
    QString product_label;
    QString part_label;
    QJsonObject to_json() const;     // what a kept measure remembers of the element
    QString key() const { return kind + QLatin1Char('|') + body + QLatin1Char('|') + name + QLatin1Char('|') + occurrence; }
    QJsonObject selection() const;   // the kernel's selection
};

// What the Customize window sets: what is written in the 3D view and in the panel.
struct NgMeasureOptions {
    enum Row { SelectionName, Distance, Angle, Components, Point1, Point2, RowCount };
    bool show3d[RowCount] = {false, true, false, false, false, false};
    bool panel[RowCount] = {true, true, true, false, false, false};
    bool smallest_angle = false;
};

// What Measure Item's Customize window sets: which lines each kind of element tells (the classic columns).
struct NgMeasureItemOptions {
    bool angle3[6] = {true, true, false, false, false, false};                      // Description, Angle, Projected Angle, Point 1, 2, 3
    bool point[2] = {true, true};                                                  // Description, Point
    bool edge[5] = {true, true, false, false, false};                              // Description, Length, Point 1, Point 2, Direction Vector
    bool arc[8] = {true, true, false, true, false, false, false, true};            // Description, Length, Angle, Radius, Diameter, Point 1, 2, Center point
    bool surface[5] = {true, true, false, false, false};                           // Description, Area, Center of gravity, Plane, Perimeter
    bool volume[4] = {true, true, false, false};                                   // Description, Volume, Area, Center of gravity
};

class NgMeasureDialog : public QDialog {
    Q_OBJECT

public:
    explicit NgMeasureDialog(QWidget *parent);

    // The document and the view the window measures in (the active window); the picks so far are forgotten.
    void bind(NgDocument *document, NgViewer *viewer);
    // The next element the person picked.
    void feed(const NgMeasureItem &item, NgDocument *document);
    NgDocument *document() const { return document_; }
    // The window is Measure Between or, with the caliper on, Measure Item.
    void set_caliper(bool on) { set_item_mode(on); }
    // Keep measure: the finished measure as a record (docs/MERENI.md); the shell stores it in the design.
    std::function<void(const QJsonObject &)> keep_record;
    // Create geometry: points at these places (the shell makes them in the part).
    std::function<void(const std::vector<std::array<double, 3>> &)> create_points;

signals:
    void closed();

protected:
    void closeEvent(QCloseEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    enum class Type { Between, Chain, Fan };
    // The order of the classic list.
    enum Mode { AnyGeometry, AnyInfinite, PickingPoint, PointOnly, EdgeOnly, SurfaceOnly, ProductOnly, PartOnly, PickingAxis, Intersection,
                EdgeLimits, ArcCenter, Coordinate, Center3 };

    bool accepts(const NgMeasureItem &item, int mode) const;
    // What the pick becomes in the mode of the slot it fills; false when it is refused or more picks are awaited (the status says which).
    bool convert(const NgMeasureItem &picked, int mode, bool second_slot, NgMeasureItem &out);
    void place(const NgMeasureItem &item, bool second_slot);
    void ask_coordinates(bool second_slot);
    QVector<NgMeasureItem> partial_;   // the picks an Intersection or a 3-point arc has so far
    void compute();
    void compute_general();
    // Measure Item (the caliper): the properties of one element.
    void set_item_mode(bool on);
    void feed_item(const NgMeasureItem &picked);
    void show_item(const NgMeasureItem &item);
    void customize_item();
    int mapped_mode(int index) const;
    void reset_results();
    void show_result(const QJsonObject &answer);
    void customize();
    void forget();

    QPointer<NgViewer> viewer_;
    NgDocument *document_ = nullptr;
    Type type_ = Type::Between;
    bool has_first_ = false;
    bool has_second_ = false;
    NgMeasureItem first_;
    NgMeasureItem second_;
    QString last_key_;   // the element fed last: the same one again is not a new pick
    NgMeasureOptions options_;

    bool item_mode_ = false;
    NgMeasureItemOptions item_options_;
    QLabel *second_mode_label_ = nullptr;
    QLabel *distance_label_ = nullptr;
    QLabel *angle_label_ = nullptr;
    QLabel *item_results_ = nullptr;
    QToolButton *item_button_ = nullptr;
    QPushButton *create_ = nullptr;
    QCheckBox *keep_ = nullptr;
    void keep(const QString &type, const QJsonObject &a, const QJsonObject &b, const QStringList &lines, const QJsonArray &marks, const QJsonObject &result);
    std::vector<std::array<double, 3>> created_points_;   // what Create geometry would make
    QComboBox *mode_first_ = nullptr;
    QComboBox *mode_second_ = nullptr;
    QLabel *calculation_ = nullptr;
    QLabel *name_first_ = nullptr;
    QLabel *name_second_ = nullptr;
    QLineEdit *distance_ = nullptr;
    QLineEdit *angle_ = nullptr;
    QLabel *components_ = nullptr;
    QLabel *points_ = nullptr;
    QLabel *status_ = nullptr;
};

} // namespace cadcat
