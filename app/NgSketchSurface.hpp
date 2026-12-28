#pragma once

// SPDX-License-Identifier: MIT
//
// What the sketcher draws on: where the pointer is in sketch coordinates, how large a pixel is, and the curves,
// signs and grid it shows. The 3D view is one such surface (NgViewerSurface below); a drawing's sheet is to be
// the other (docs/VYKRESY-NACRT-NASTROJE.md).

#include "NgViewer.hpp"

#include <QObject>

namespace cadcat {

class NgSketchSurface : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // The widget the sketcher's windows and menus belong to.
    virtual QWidget *widget() const = 0;

    // Look straight at the plane and send the pointer as sketch coordinates, until end_sketch().
    virtual void begin_sketch(const NgSketchFrame &frame) = 0;
    virtual void end_sketch() = 0;
    // How many millimetres of the sketch plane one pixel covers (the reach of a click).
    virtual double sketch_scale() const = 0;
    virtual void set_sketch_grid(double step, const QString &key) = 0;
    virtual void set_sketch_labels(const std::vector<NgSketchLabel> &labels) = 0;
    // What lies outside the sketch and can be taken into it (a drawing view's edges). `reach` and places are in the
    // sketch's millimetres. A corner, middle or centre near (u, v):
    virtual bool outside_point(double, double, double, double &, double &) const { return false; }
    // The edge near (u, v), as lines, a circle or an arc; empty when there is none.
    virtual std::vector<NgSketchCurve> outside_edge(double, double, double) const { return {}; }
    // True where what lies under the surface draws the sketch's curves itself, each with its own pen (a drawing sheet):
    // the sketcher then paints only what says something more (the picked, the construction, a fault).
    virtual bool draws_curves() const { return false; }
    // Where the mouse is over the surface, in the sketch's coordinates; false when it is elsewhere or not told.
    virtual bool mouse_at(double &, double &) const { return false; }
    // Zooms and pans so that this box of the sketch fills the view.
    virtual void show_box(double, double, double, double) {}
    virtual void set_sketch_curves(const std::vector<NgSketchCurve> &saved, const std::vector<NgSketchCurve> &preview,
                                   const std::vector<NgSketchCurve> &selected) = 0;

    // The points, planes and axes of the part that a constraint may name; a surface without a part has none.
    virtual const std::vector<NgViewer::ConstructionItem> &construction_items() const {
        static const std::vector<NgViewer::ConstructionItem> none;
        return none;
    }
    virtual QString construction_kind(const QString &) const { return {}; }

signals:
    void sketch_clicked(double u, double v);
    void sketch_moved(double u, double v);
    void sketch_escape();
    void sketch_context(double u, double v, const QPoint &global);
    void sketch_double_clicked(double u, double v);
    void sketch_drag_begin(double u, double v);
    void sketch_drag_to(double u, double v);
    void sketch_drag_end(double u, double v);
    // Panned or zoomed: what is sized in pixels is drawn again.
    void sketch_view_changed();
};

// The 3D view as a surface.
class NgViewerSurface : public NgSketchSurface {
    Q_OBJECT

public:
    explicit NgViewerSurface(NgViewer &viewer, QObject *parent = nullptr) : NgSketchSurface(parent), viewer_(viewer) {
        connect(&viewer, &NgViewer::sketch_clicked, this, &NgSketchSurface::sketch_clicked);
        connect(&viewer, &NgViewer::sketch_moved, this, &NgSketchSurface::sketch_moved);
        connect(&viewer, &NgViewer::sketch_escape, this, &NgSketchSurface::sketch_escape);
        connect(&viewer, &NgViewer::sketch_context, this, &NgSketchSurface::sketch_context);
        connect(&viewer, &NgViewer::sketch_double_clicked, this, &NgSketchSurface::sketch_double_clicked);
        connect(&viewer, &NgViewer::sketch_drag_begin, this, &NgSketchSurface::sketch_drag_begin);
        connect(&viewer, &NgViewer::sketch_drag_to, this, &NgSketchSurface::sketch_drag_to);
        connect(&viewer, &NgViewer::sketch_drag_end, this, &NgSketchSurface::sketch_drag_end);
        connect(&viewer, &NgViewer::sketch_view_changed, this, &NgSketchSurface::sketch_view_changed);
    }

    QWidget *widget() const override { return &viewer_; }
    void begin_sketch(const NgSketchFrame &frame) override { viewer_.begin_sketch(frame); }
    void end_sketch() override { viewer_.end_sketch(); }
    double sketch_scale() const override { return viewer_.sketch_scale(); }
    void set_sketch_grid(double step, const QString &key) override { viewer_.set_sketch_grid(step, key); }
    void set_sketch_labels(const std::vector<NgSketchLabel> &labels) override { viewer_.set_sketch_labels(labels); }
    void set_sketch_curves(const std::vector<NgSketchCurve> &saved, const std::vector<NgSketchCurve> &preview,
                           const std::vector<NgSketchCurve> &selected) override {
        viewer_.set_sketch_curves(saved, preview, selected);
    }
    const std::vector<NgViewer::ConstructionItem> &construction_items() const override { return viewer_.construction_items(); }
    QString construction_kind(const QString &uid) const override { return viewer_.construction_kind(uid); }
    void show_box(double u0, double v0, double u1, double v1) override { viewer_.fit_sketch_box(u0, v0, u1, v1); }

private:
    NgViewer &viewer_;
};

}   // namespace cadcat
