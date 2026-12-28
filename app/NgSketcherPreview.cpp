// The shape a drawing tool is about to make, drawn under the pointer before the click that makes it.

#include "NgSketcher.hpp"

#include <algorithm>
#include <cmath>

namespace cadcat {

bool arc_through(const double (&a)[2], const double (&b)[2], const double (&c)[2], NgSketchCurve &out);

namespace {

constexpr double kShort = 1e-6;
constexpr double kPi = 3.14159265358979323846;

using Curves = std::vector<NgSketchCurve>;

NgSketchCurve segment(const QPointF &a, const QPointF &b) {
    NgSketchCurve curve;
    curve.kind = NgSketchCurve::Kind::Line;
    curve.a[0] = a.x();
    curve.a[1] = a.y();
    curve.b[0] = b.x();
    curve.b[1] = b.y();
    return curve;
}

NgSketchCurve arc_of(const QPointF &center, double radius, double from, double to) {
    NgSketchCurve curve;
    curve.kind = NgSketchCurve::Kind::Arc;
    curve.a[0] = center.x();
    curve.a[1] = center.y();
    curve.radius = radius;
    curve.start_angle = from;
    curve.end_angle = to;
    return curve;
}

double length_of(const QPointF &v) { return std::hypot(v.x(), v.y()); }
double angle_of(const QPointF &v) { return std::atan2(v.y(), v.x()); }
QPointF polar(const QPointF &center, double radius, double angle) {
    return center + QPointF(radius * std::cos(angle), radius * std::sin(angle));
}

// How far `p` lies from the line through `a` and `b`.
double across(const QPointF &a, const QPointF &b, const QPointF &p) {
    const QPointF d = b - a;
    const double length = length_of(d);
    return length < kShort ? 0.0 : std::abs(d.x() * (p.y() - a.y()) - d.y() * (p.x() - a.x())) / length;
}

void polygon(const QPointF &center, double radius, double first_angle, int sides, Curves &out) {
    for (int i = 0; i < sides; ++i) {
        out.push_back(segment(polar(center, radius, first_angle + 2 * kPi * i / sides),
                              polar(center, radius, first_angle + 2 * kPi * (i + 1) / sides)));
    }
}

// A straight slot: the centres of its two ends and its half width.
void slot(const QPointF &a, const QPointF &b, double half, Curves &out) {
    out.push_back(segment(a, b));
    if (half < kShort || length_of(b - a) < kShort) {
        return;
    }
    const double along = angle_of(b - a);
    out.push_back(segment(polar(a, half, along + kPi / 2), polar(b, half, along + kPi / 2)));
    out.push_back(segment(polar(a, half, along - kPi / 2), polar(b, half, along - kPi / 2)));
    out.push_back(arc_of(b, half, along - kPi / 2, along + kPi / 2));
    out.push_back(arc_of(a, half, along + kPi / 2, along + 3 * kPi / 2));
}

// A slot along an arc that runs counter-clockwise from `from` to `to`.
void arc_slot(const QPointF &center, double radius, double from, double to, double half, Curves &out) {
    out.push_back(arc_of(center, radius, from, to));
    if (half < kShort || half >= radius) {
        return;
    }
    out.push_back(arc_of(center, radius + half, from, to));
    out.push_back(arc_of(center, radius - half, from, to));
    out.push_back(arc_of(polar(center, radius, to), half, to, to + kPi));
    out.push_back(arc_of(polar(center, radius, from), half, from + kPi, from + 2 * kPi));
}

NgSketchCurve sampled(std::vector<std::array<double, 2>> points) {
    NgSketchCurve curve;
    curve.kind = NgSketchCurve::Kind::Polyline;
    curve.poly = std::move(points);
    return curve;
}

// A smooth run through the points (Catmull-Rom), close to the spline they will make.
NgSketchCurve through(const std::vector<QPointF> &p) {
    std::vector<std::array<double, 2>> points;
    const int last = static_cast<int>(p.size()) - 1;
    for (int i = 0; i < last; ++i) {
        const QPointF p0 = p[std::max(i - 1, 0)], p1 = p[i], p2 = p[i + 1], p3 = p[std::min(i + 2, last)];
        for (int step = 0; step <= 16; ++step) {
            const double t = step / 16.0;
            const QPointF q = 0.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t
                                     + (3 * p1 - p0 - 3 * p2 + p3) * t * t * t);
            points.push_back({q.x(), q.y()});
        }
    }
    return sampled(std::move(points));
}

}  // namespace

bool NgSketcher::shape_preview(double u, double v, Curves &out) const {
    const QPointF here(u, v);
    const QPointF one(first_[0], first_[1]);
    const QPointF two(second_[0], second_[1]);
    const std::size_t count = more_points_.size();   // the clicks of the further tools
    switch (tool_) {
    case Tool::Hexagon:
    case Tool::PolygonIn:
        polygon(one, length_of(here - one), angle_of(here - one), 6, out);
        return true;
    case Tool::PolygonOut:   // the pointer is the middle of a side
        polygon(one, length_of(here - one) / std::cos(kPi / 6), angle_of(here - one) + kPi / 6, 6, out);
        return true;
    case Tool::PolygonEdge: {
        const double side = length_of(here - one);   // a hexagon's circumradius is its side
        const double along = angle_of(here - one);
        polygon(polar(one, side, along + kPi / 3), side, along - 2 * kPi / 3, 6, out);
        return true;
    }
    case Tool::Slot:
        if (clicks_ < 2) {
            out.push_back(segment(one, here));
        } else {
            slot(one, two, across(one, two, here), out);
        }
        return true;
    case Tool::SlotCenter:
        if (count < 2) {
            out.push_back(segment(2 * one - here, here));
        } else {
            slot(2 * one - two, two, across(one, two, here), out);
        }
        return true;
    case Tool::SlotOverall: {
        const double length = length_of(two - one);
        const double half = count < 2 ? 0.0 : across(one, two, here);
        if (count < 2 || length < kShort || 2 * half >= length) {
            out.push_back(segment(one, count < 2 ? here : two));
        } else {
            const QPointF inset = (two - one) / length * half;
            slot(one + inset, two - inset, half, out);
        }
        return true;
    }
    case Tool::SlotArc: {
        if (count < 2) {
            out.push_back(segment(one, here));
            return true;
        }
        const double radius = length_of(two - one);
        const double from = angle_of(two - one);
        if (count == 2) {
            out.push_back(arc_of(one, radius, from, angle_of(here - one)));
        } else {
            arc_slot(one, radius, from, angle_of(more_points_[2] - one), std::abs(length_of(here - one) - radius), out);
        }
        return true;
    }
    case Tool::Slot3Arc: {   // start, end, a point on the arc, the half width
        if (count < 2) {
            out.push_back(segment(one, here));
            return true;
        }
        const QPointF on = count == 2 ? here : more_points_[2];
        const double a[2] = {one.x(), one.y()};
        const double b[2] = {on.x(), on.y()};
        const double c[2] = {two.x(), two.y()};
        NgSketchCurve arc;
        if (!arc_through(a, b, c, arc)) {
            out.push_back(segment(one, two));
            return true;
        }
        const QPointF center(arc.a[0], arc.a[1]);
        arc_slot(center, arc.radius, arc.start_angle, arc.end_angle,
                 count == 2 ? 0.0 : std::abs(length_of(here - center) - arc.radius), out);
        return true;
    }
    case Tool::Ellipse: {
        if (clicks_ < 2) {
            out.push_back(segment(2 * one - here, here));
            return true;
        }
        const double major = length_of(two - one);
        const double minor = across(one, two, here);
        const double turn = angle_of(two - one);
        std::vector<std::array<double, 2>> points;
        for (int i = 0; i <= 96; ++i) {
            const double t = 2 * kPi * i / 96;
            const double x = major * std::cos(t), y = minor * std::sin(t);
            points.push_back({one.x() + x * std::cos(turn) - y * std::sin(turn), one.y() + x * std::sin(turn) + y * std::cos(turn)});
        }
        out.push_back(sampled(std::move(points)));
        out.push_back(segment(2 * one - two, two));
        return true;
    }
    case Tool::Circle3: {
        NgSketchCurve circle;
        const double c[2] = {u, v};
        if (clicks_ < 2 || !arc_through(first_, second_, c, circle)) {
            out.push_back(segment(one, here));
        } else {
            circle.kind = NgSketchCurve::Kind::Circle;
            out.push_back(circle);
        }
        return true;
    }
    case Tool::ArcCenter:
        if (clicks_ < 2) {
            out.push_back(segment(one, here));
        } else {
            out.push_back(arc_of(one, length_of(two - one), angle_of(two - one), angle_of(here - one)));
        }
        return true;
    case Tool::Conic: {
        if (count < 2) {
            out.push_back(segment(one, here));
            return true;
        }
        std::vector<std::array<double, 2>> points;
        for (int i = 0; i <= 48; ++i) {
            const double t = i / 48.0;
            const QPointF q = (1 - t) * (1 - t) * one + 2 * t * (1 - t) * here + t * t * two;
            points.push_back({q.x(), q.y()});
        }
        out.push_back(sampled(std::move(points)));
        return true;
    }
    case Tool::Spline: {
        std::vector<QPointF> points(spline_pts_.begin(), spline_pts_.end());
        points.push_back(here);
        if (points.size() < 2) {
            return false;
        }
        out.push_back(through(points));
        return true;
    }
    default:
        return false;
    }
}

}  // namespace cadcat
