// SPDX-License-Identifier: MIT
#pragma once

// The Measure tool's panel (docs/PROHLIZEC.md, step 2): the first of the narrow panels a command opens on the right
// instead of a dialog. What may be picked (the filter), what is picked (one row each), the results of the picks, and
// Copy. A click on a result shows its line in the view.

#include "Measure.hpp"

#include <QStringList>
#include <QWidget>

#include <vector>

class QCheckBox;
class QComboBox;
class QPushButton;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QTreeWidget;

namespace modeleta {

class MeasurePanel : public QWidget {
    Q_OBJECT
public:
    explicit MeasurePanel(QWidget *parent = nullptr);

    PickFilter filter() const;
    void set_filter(PickFilter filter);
    void set_projection(const QString &plane);   // "XY", "YZ", "ZX", else none
    void pin() { emit pin_requested(); }
    // The filter row shown or not (the inherited view picks faces, edges and vertices its own way).
    void set_filter_shown(bool shown);
    // Projected On: the normal of the plane chosen (XY, YZ, ZX), none when nothing is chosen.
    std::optional<gp_Dir> projection() const;
    // Measured to: the real faces and edges (false) or their planes, axes and centres (true).
    // The analysis shown besides the measures: none, the draft (with its angle) or the curvature of the picked edges.
    enum class Analysis { None, Draft, Curvature, Zebra, CurvatureMap, Isocurves, MinRadius, Inertia };
    // The envelope shown around the bodies (Envelope.hpp): none, the box along the axis system, the smallest box or
    // the smallest cylinder however the part lies.
    enum class Around { None, Axes, Best, Cylinder, Arc };
    Around around() const;
    void set_around(Around around);   // without box_requested
    bool around_see_through() const;  // the envelope as a see-through body, else by its edges
    void set_around_see_through(bool on);
    Analysis analysis() const;
    void set_analysis(Analysis analysis);
    double draft_angle() const;
    // The analysis' number: the draft's angle, the zebra's stripes, the isocurves' count, the curvature map's limit
    // (1/mm, 0: automatic), the minimum radius' limit (mm, 0: none).
    double analysis_value() const;
    // The mass properties' material: its id in basic_materials ("" : each body's own), its name and density.
    QString material_id() const;
    QString material_name() const;
    double material_density() const;
    void set_material(const QString &id);
    bool all_copies() const;          // mass properties of every copy of the parts chosen
    void set_all_copies(bool on);
    void set_assign_enabled(bool on);   // only a part keeps a material of its bodies
    int curvature_kind() const;   // the curvature map's: 0 Gaussian, 1 mean, 2 largest, 3 smallest
    bool ideal() const;
    void set_ideal(bool on);
    // The axis systems offered besides the absolute one (their names); the choice is kept by name when it is still there.
    void set_frames(const QStringList &names);
    // The axis system chosen: -1 the absolute one, else its place in set_frames' list.
    int frame() const;
    void set_frame(int index);
    // The pinned results, a line each, newest last.
    void show_pinned(const QStringList &pinned);
    // What is picked and what it gives; the first result with a line is chosen.
    void show_results(const QStringList &picked, const std::vector<MeasureRow> &rows);
    // The rows as text, a row a line, name and value apart by a tab (what Copy puts on the clipboard).
    QString text() const;

signals:
    void filter_changed(PickFilter filter);
    void row_chosen(int row);   // -1: none
    void projection_changed();
    void options_changed();      // Measured to or the axis system changed
    void box_requested();       // an envelope chosen
    void look_changed();        // wireframe or see-through
    void export_requested();    // the envelope into an STL file
    void analysis_changed();
    void assign_requested();     // Set as the part's material
    void pin_requested();       // Pin: the chosen result stays
    void unpin_requested(int index);
    void closed();

private:
    QComboBox *filter_ = nullptr;
    QWidget *filter_row_ = nullptr;
    QLabel *picked_ = nullptr;
    QTreeWidget *results_ = nullptr;
    QLabel *hint_ = nullptr;
    QComboBox *projection_ = nullptr;
    QComboBox *around_ = nullptr;
    QComboBox *look_ = nullptr;
    QPushButton *export_ = nullptr;
    QComboBox *ideal_ = nullptr;
    QComboBox *frame_ = nullptr;
    QComboBox *analysis_ = nullptr;
    QDoubleSpinBox *draft_ = nullptr;   // the analysis' number (its meaning follows the analysis)
    QComboBox *kind_ = nullptr;
    QComboBox *material_ = nullptr;
    QWidget *material_row_ = nullptr;
    QCheckBox *copies_ = nullptr;
    QPushButton *assign_ = nullptr;
    std::vector<double> values_;        // each analysis' last number, by its place in the list
    QListWidget *pinned_ = nullptr;
    std::vector<MeasureRow> rows_;
};

} // namespace modeleta
