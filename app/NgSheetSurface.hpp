#pragma once

// SPDX-License-Identifier: MIT
//
// A drawing's sheet as the sketcher's surface (docs/VYKRESY-NACRT-NASTROJE.md): the pointer over the sheet in
// the coordinates of one view's sketch layer, and the sketcher's curves and signs painted over the sheet.

#include "NgSketchSurface.hpp"

#include <QJsonObject>
#include <QPointF>
#include <QPointer>

#include <functional>

namespace mitcad::drawings {
class DrawingSheetView;
}

namespace cadcat {

class NgSheetSurface : public NgSketchSurface {
    Q_OBJECT

public:
    // `origin`: where the layer's (0, 0) lies on the sheet (mm); `scale`: sheet mm per mm of the layer.
    NgSheetSurface(mitcad::drawings::DrawingSheetView &sheet, const QPointF &origin, double scale, QObject *parent = nullptr);
    ~NgSheetSurface() override;

    // The view moved or changed its scale.
    void place(const QPointF &origin, double scale);
    QPointF to_widget(double u, double v) const;
    void to_layer(const QPointF &widget, double *u, double *v) const;

    // Asks the drawing what a place of the sheet (mm) picks on the view: `want` as drawing_pick's.
    std::function<QJsonObject(const QPointF &sheet, const char *want, double reach)> pick;

    std::function<void()> delete_key;   // Del over the sheet: what the sketcher has picked

    QWidget *widget() const override;
    bool draws_curves() const override { return true; }
    bool mouse_at(double &u, double &v) const override;
    void show_box(double u0, double v0, double u1, double v1) override;
    bool outside_point(double u, double v, double reach, double &pu, double &pv) const override;
    std::vector<NgSketchCurve> outside_edge(double u, double v, double reach) const override;
    void begin_sketch(const NgSketchFrame &frame) override;
    void end_sketch() override;
    double sketch_scale() const override;
    void set_sketch_grid(double, const QString &) override {}
    void set_sketch_labels(const std::vector<NgSketchLabel> &labels) override;
    void set_sketch_curves(const std::vector<NgSketchCurve> &saved, const std::vector<NgSketchCurve> &preview,
                           const std::vector<NgSketchCurve> &selected) override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class Layer;
    void paint(QPainter &painter) const;
    void redraw();

    QPointer<mitcad::drawings::DrawingSheetView> sheet_;
    QPointer<QWidget> layer_;
    QPointF origin_;
    double scale_ = 1.0;
    std::vector<NgSketchCurve> saved_, preview_, selected_;
    std::vector<NgSketchLabel> labels_;
    QPointF pressed_at_;   // widget coordinates of the left button's press
    bool pressed_ = false;
    bool dragging_ = false;
};

}   // namespace cadcat
