// SPDX-License-Identifier: MIT
#include "NgSheetSurface.hpp"

#include "mitcad/drawings/DrawingSheetView.hpp"

#include <QApplication>
#include <QCursor>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <cmath>
#include <functional>

namespace cadcat {

namespace {

// The sketch's colours on white paper.
QColor color_on_paper(int color) {
    switch (color) {
    case SketchGreen:
    case SketchConstructionDone:
    case SketchAxisDone: return QColor(20, 140, 50);
    case SketchYellow:
    case SketchAxis: return QColor(170, 140, 0);
    case SketchConstruction: return QColor(90, 120, 170);
    case SketchSelected: return QColor(255, 128, 0);
    case SketchBlue: return QColor(20, 110, 220);
    case SketchRed: return QColor(210, 40, 40);
    case SketchHover: return QColor(230, 90, 0);
    default: return QColor(40, 40, 40);
    }
}

}   // namespace

// Over the sheet, letting every click through: the sheet's events are taken by the filter.
class NgSheetSurface::Layer : public QWidget {
public:
    std::function<void(QPainter &)> draw;
    explicit Layer(QWidget *sheet) : QWidget(sheet) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        resize(sheet->size());
        show();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (draw) {
            draw(painter);
        }
    }
};

NgSheetSurface::NgSheetSurface(mitcad::drawings::DrawingSheetView &sheet, const QPointF &origin, double scale, QObject *parent)
    : NgSketchSurface(parent), sheet_(&sheet), origin_(origin), scale_(scale > 0 ? scale : 1.0) {}

NgSheetSurface::~NgSheetSurface() {
    end_sketch();
}

void NgSheetSurface::place(const QPointF &origin, double scale) {
    origin_ = origin;
    scale_ = scale > 0 ? scale : 1.0;
    redraw();
}

QPointF NgSheetSurface::to_widget(double u, double v) const {
    return sheet_ ? sheet_->toWidget(origin_ + scale_ * QPointF(u, v)) : QPointF();
}

void NgSheetSurface::to_layer(const QPointF &widget, double *u, double *v) const {
    const QPointF p = sheet_ ? (sheet_->toSheet(widget) - origin_) / scale_ : QPointF();
    *u = p.x();
    *v = p.y();
}

QWidget *NgSheetSurface::widget() const {
    return sheet_;
}

bool NgSheetSurface::outside_point(double u, double v, double reach, double &pu, double &pv) const {
    if (!pick) {
        return false;
    }
    const QJsonObject answer = pick(origin_ + scale_ * QPointF(u, v), "snap", reach * scale_);
    const QJsonArray at = answer.value(QStringLiteral("at")).toArray();
    if (!answer.value(QStringLiteral("pick")).isObject() || at.size() != 2) {
        return false;
    }
    pu = (at.at(0).toDouble() - origin_.x()) / scale_;
    pv = (at.at(1).toDouble() - origin_.y()) / scale_;
    return true;
}

std::vector<NgSketchCurve> NgSheetSurface::outside_edge(double u, double v, double reach) const {
    std::vector<NgSketchCurve> curves;
    if (!pick) {
        return curves;
    }
    const auto place = [this](const QJsonValue &value, double *to) {
        const QJsonArray at = value.toArray();
        to[0] = (at.at(0).toDouble() - origin_.x()) / scale_;
        to[1] = (at.at(1).toDouble() - origin_.y()) / scale_;
    };
    for (const char *want : {"line", "circle"}) {
        const QJsonObject answer = pick(origin_ + scale_ * QPointF(u, v), want, reach * scale_);
        for (const QJsonValue &value : answer.value(QStringLiteral("items")).toArray()) {
            const QJsonObject item = value.toObject();
            NgSketchCurve curve;
            if (item.contains(QStringLiteral("line"))) {
                const QJsonArray ends = item.value(QStringLiteral("line")).toArray();
                curve.kind = NgSketchCurve::Kind::Line;
                place(ends.at(0), curve.a);
                place(ends.at(1), curve.b);
            } else if (item.contains(QStringLiteral("circle")) || item.contains(QStringLiteral("arc"))) {
                const bool arc = item.contains(QStringLiteral("arc"));
                const QJsonObject round = item.value(arc ? QStringLiteral("arc") : QStringLiteral("circle")).toObject();
                curve.kind = arc ? NgSketchCurve::Kind::Arc : NgSketchCurve::Kind::Circle;
                place(round.value(QStringLiteral("center")), curve.a);
                curve.radius = round.value(QStringLiteral("radius")).toDouble() / scale_;
                curve.start_angle = round.value(QStringLiteral("start")).toDouble();
                curve.end_angle = round.value(QStringLiteral("end")).toDouble();
            } else {
                continue;   // a centre's point beside its circle
            }
            curves.push_back(curve);
        }
        if (!curves.empty()) {
            break;
        }
    }
    return curves;
}

bool NgSheetSurface::mouse_at(double &u, double &v) const {
    if (!sheet_) {
        return false;
    }
    const QPoint at = sheet_->mapFromGlobal(QCursor::pos());
    if (!sheet_->rect().contains(at)) {
        return false;
    }
    to_layer(at, &u, &v);
    return true;
}

void NgSheetSurface::show_box(double u0, double v0, double u1, double v1) {
    if (!sheet_) {
        return;
    }
    const QRectF box = QRectF(to_widget(u0, v0), to_widget(u1, v1)).normalized();
    const QPointF middle(sheet_->width() / 2.0, sheet_->height() / 2.0);
    sheet_->panBy(middle - box.center());
    sheet_->zoomBy(0.6 * std::min(sheet_->width() / std::max(box.width(), 1.0), sheet_->height() / std::max(box.height(), 1.0)), middle);
    emit sketch_view_changed();
    redraw();
}

void NgSheetSurface::begin_sketch(const NgSketchFrame &) {
    if (!sheet_ || layer_) {
        return;
    }
    auto *layer = new Layer(sheet_);
    layer->draw = [this](QPainter &painter) { paint(painter); };
    layer_ = layer;
    sheet_->setMouseTracking(true);
    sheet_->installEventFilter(this);
    sheet_->setFocus();
}

void NgSheetSurface::end_sketch() {
    if (sheet_) {
        sheet_->removeEventFilter(this);
    }
    delete layer_;
    pressed_ = dragging_ = false;
}

double NgSheetSurface::sketch_scale() const {
    const double pixels = std::abs(to_widget(1, 0).x() - to_widget(0, 0).x());   // pixels per mm of the layer
    return pixels > 1e-9 ? 1.0 / pixels : 1.0;
}

void NgSheetSurface::set_sketch_labels(const std::vector<NgSketchLabel> &labels) {
    labels_ = labels;
    redraw();
}

void NgSheetSurface::set_sketch_curves(const std::vector<NgSketchCurve> &saved, const std::vector<NgSketchCurve> &preview,
                                       const std::vector<NgSketchCurve> &selected) {
    saved_ = saved;
    preview_ = preview;
    selected_ = selected;
    redraw();
}

void NgSheetSurface::redraw() {
    if (layer_) {
        layer_->update();
    }
}

void NgSheetSurface::paint(QPainter &painter) const {
    const auto draw = [&](const std::vector<NgSketchCurve> &curves, int fallback) {
        for (const NgSketchCurve &curve : curves) {
            const int color = curve.color != 0 ? curve.color : fallback;
            QPen pen(color_on_paper(color), color == SketchHover ? 3.0 : 1.6);
            if (color == SketchAxis || color == SketchAxisDone) {
                pen.setStyle(Qt::DashDotLine);
            } else if (color == SketchConstruction || color == SketchConstructionDone) {
                pen.setStyle(Qt::DashLine);
            }
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            QPainterPath path;
            if (curve.kind == NgSketchCurve::Kind::Line) {
                path.moveTo(to_widget(curve.a[0], curve.a[1]));
                path.lineTo(to_widget(curve.b[0], curve.b[1]));
            } else if (curve.kind == NgSketchCurve::Kind::Polyline) {
                for (std::size_t i = 0; i < curve.poly.size(); ++i) {
                    const QPointF p = to_widget(curve.poly[i][0], curve.poly[i][1]);
                    i == 0 ? path.moveTo(p) : path.lineTo(p);
                }
            } else {
                double from = 0.0, sweep = 2.0 * M_PI;
                if (curve.kind == NgSketchCurve::Kind::Arc) {
                    from = curve.start_angle;
                    sweep = std::fmod(curve.end_angle - curve.start_angle, 2.0 * M_PI);
                    if (sweep <= 0) {
                        sweep += 2.0 * M_PI;
                    }
                }
                const int steps = 96;
                for (int i = 0; i <= steps; ++i) {
                    const double angle = from + sweep * i / steps;
                    const QPointF p = to_widget(curve.a[0] + curve.radius * std::cos(angle), curve.a[1] + curve.radius * std::sin(angle));
                    i == 0 ? path.moveTo(p) : path.lineTo(p);
                }
            }
            painter.drawPath(path);
        }
    };
    draw(saved_, SketchWhite);
    draw(preview_, SketchGreen);
    draw(selected_, SketchSelected);
    for (const NgSketchLabel &label : labels_) {
        painter.setPen(color_on_paper(label.color));
        const QPointF p = to_widget(label.at[0], label.at[1]);
        const QRectF box = painter.fontMetrics().boundingRect(label.text).translated(p.toPoint());
        painter.drawText(p - QPointF(box.width() / 2.0, -box.height() / 4.0), label.text);
    }
}

bool NgSheetSurface::eventFilter(QObject *watched, QEvent *event) {
    if (watched != sheet_) {
        return NgSketchSurface::eventFilter(watched, event);
    }
    double u = 0, v = 0;
    switch (event->type()) {
    case QEvent::Resize:
        if (layer_) {
            layer_->resize(sheet_->size());
        }
        break;
    case QEvent::Paint:   // zoom, pan, a new sheet: what lies over it follows
        redraw();
        break;
    case QEvent::Wheel:   // the sheet zooms after this: the signs are laid out anew
        QTimer::singleShot(0, this, [this] { emit sketch_view_changed(); });
        break;
    case QEvent::MouseMove: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->buttons().testFlag(Qt::MiddleButton)) {
            QTimer::singleShot(0, this, [this] { emit sketch_view_changed(); });
            break;   // the sheet is panned or zoomed
        }
        to_layer(mouse->position(), &u, &v);
        if (pressed_ && !dragging_ && (mouse->position() - pressed_at_).manhattanLength() >= QApplication::startDragDistance()) {
            dragging_ = true;
            double from_u = 0, from_v = 0;
            to_layer(pressed_at_, &from_u, &from_v);
            emit sketch_drag_begin(from_u, from_v);
        }
        if (dragging_) {
            emit sketch_drag_to(u, v);
        } else {
            emit sketch_moved(u, v);
        }
        return true;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        // The classic zoom holds the middle button and clicks another one: all of that is the sheet's.
        if (mouse->button() == Qt::MiddleButton || mouse->buttons().testFlag(Qt::MiddleButton)) {
            pressed_ = dragging_ = false;
            break;
        }
        to_layer(mouse->position(), &u, &v);
        sheet_->setFocus();
        if (mouse->button() == Qt::RightButton) {
            if (event->type() == QEvent::MouseButtonPress) {
                emit sketch_context(u, v, mouse->globalPosition().toPoint());
            }
        } else if (mouse->button() == Qt::LeftButton) {
            if (event->type() == QEvent::MouseButtonDblClick) {
                emit sketch_double_clicked(u, v);
            } else if (event->type() == QEvent::MouseButtonPress) {
                pressed_ = true;
                dragging_ = false;
                pressed_at_ = mouse->position();
            } else if (pressed_) {
                pressed_ = false;
                if (dragging_) {
                    dragging_ = false;
                    emit sketch_drag_end(u, v);
                } else {
                    emit sketch_clicked(u, v);
                }
            }
        }
        return true;
    }
    case QEvent::ContextMenu:
        return true;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
        if (const int key = static_cast<QKeyEvent *>(event)->key(); (key == Qt::Key_Delete || key == Qt::Key_Backspace) && delete_key) {
            if (event->type() == QEvent::KeyPress) {
                delete_key();
            }
            event->accept();
            return true;
        }
        if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            if (event->type() == QEvent::KeyPress) {
                emit sketch_escape();
            }
            event->accept();
            return true;
        }
        break;
    default:
        break;
    }
    return NgSketchSurface::eventFilter(watched, event);
}

}   // namespace cadcat
