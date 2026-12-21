// SPDX-License-Identifier: MIT
#pragma once

// The 3D view of the new GUI (docs/PROHLIZEC.md, step 1): OpenCASCADE draws the bodies of the open file, in the
// colours the file came with (a STEP's bodies and faces).
// The mouse navigates as the settings choose (Settings > Mouse and Navigation, shared with the inherited GUI):
// CADCAT's NgChordTracker reads the held buttons, so the classic scheme (middle pans, middle + left or right orbits,
// a middle click centres) and the drag schemes work as they do there. The wheel zooms about the pointer; a left
// click picks a body (body_picked).

#include "Measure.hpp"
#include "Section.hpp"
#include "NgChords.hpp"
#include "NgDocument.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <QPoint>
#include <QWidget>

#include <memory>
#include <optional>
#include <vector>

namespace modeleta {

class View3d : public QWidget {
    Q_OBJECT
public:
    enum class Standard { Iso, Front, Back, Top, Bottom, Left, Right };

    explicit View3d(QWidget *parent = nullptr);
    ~View3d() override;

    // Shows these bodies in place of the ones shown, the whole model in the view.
    void show_bodies(const std::vector<cadcat::NgBody> &bodies, bool fit = true);
    void fit_all();
    void set_standard(Standard standard);
    void select_body(int body);   // -1: none
    // The bodies picked (in the view or in the tree): each gets CADCAT's mark, a see-through copy in the selection's colour.
    void select_bodies(const std::vector<int> &bodies);
    // The view shows these bodies whole (Reframe On).
    void fit_bodies(const std::vector<int> &bodies);
    // The hidden space (Swap visible space): the view shows what is hidden, on CADCAT's pale blue.
    void set_hidden_space(bool on);
    // The mouse as the settings now say (after Settings > OK).
    void set_mouse_scheme(const cadcat::NgMouseScheme &scheme);

    // Measuring (docs/PROHLIZEC.md, steps 2 and 3): a click picks a face, an edge, a point or a body as the filter
    // lets it, up to two (three when all are points), held in the selection's colour; a click on one picked lets it
    // go, one more starts over, a click on nothing or Esc lets them all go. Under the pointer a mark shows the point a
    // click would take instead (an end, the middle of an edge, a circle's or a cylinder's centre; with the Point
    // filter any point of a face or an edge); Shift picks without it. picks_changed gives them in the model's place.
    void set_measuring(bool on, PickFilter filter);
    void clear_picks();
    // The line of a result, dashed, with its value beside it; no line: nothing drawn.
    void show_result_line(const std::optional<gp_Pnt> &from, const std::optional<gp_Pnt> &to, const QString &label);
    // The results pinned: each keeps its line and value in the view while the measuring goes on.
    struct Pinned {
        gp_Pnt from;
        gp_Pnt to;
        QString label;
    };
    void set_pinned(const std::vector<Pinned> &pinned);

    // The section (docs/PROHLIZEC.md, step 4): every body cut by the plane, the cut faces filled in the body's colour
    // (hatched when asked), the curves of the cut drawn and pickable for the measuring; none: whole again.
    void set_section(const std::optional<Section> &section);
    // How far the bodies reach along a plane's normal (the section's offset range).
    std::pair<double, double> reach(SectionPlane plane) const;
    // See-through bodies: picked ones on or off; while measuring they are not picked, so the click goes through them.
    void set_transparent(const std::vector<int> &bodies, bool on);
    void set_all_transparent(bool on);
    bool any_transparent() const;

    // Where a point of the model stands in the widget (for checks that click on it).
    QPoint to_widget(const gp_Pnt &point) const;
    // The middle of a body as shown (its place in the model).
    gp_Pnt centre_of_body(int body) const;

    QPaintEngine *paintEngine() const override;

signals:
    void body_picked(int body);   // -1: a click on nothing
    void picks_changed(const std::vector<TopoDS_Shape> &picked);

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    struct Occt;
    void init_occt();
    void display();
    QPoint device(const QPoint &logical) const;   // OCCT works in the window's pixels
    void begin_orbit(const QPoint &at);
    void orbit_to(const QPoint &to);
    void activate_picking();   // the selection modes the state asks for
    void pick_for_measure(const QPoint &at, bool snapping);
    // The point a click at `at` (device pixels) would snap to: an end, a middle, a centre of what is under it.
    std::optional<gp_Pnt> snap_at(const QPoint &at) const;
    void show_snap(const std::optional<gp_Pnt> &point);
    void emit_picks();

    std::unique_ptr<Occt> occt_;
    std::vector<cadcat::NgBody> bodies_;
    bool initialized_ = false;
    cadcat::NgChordTracker chords_;
    cadcat::NgNavAction nav_ = cadcat::NgNavAction::None;
    QPoint last_;
    QPoint pressed_at_;
    QPoint orbit_start_;
    bool click_candidate_ = false;   // a left press that has not moved: a pick when it goes up
    bool measuring_ = false;
    std::optional<Section> section_;
    std::vector<bool> transparent_;   // by body
    std::vector<TopoDS_Shape> world_shapes() const;   // each body in its place
    void apply_section();
    void apply_transparency();
    PickFilter filter_ = PickFilter::Auto;
};

} // namespace modeleta
