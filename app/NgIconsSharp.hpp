// SPDX-License-Identifier: MIT
//
// The surface and wireframe icons, "crisp" style: thin navy outlines, loud colours, no
// smoothing. Each one tells what its command does: what is there (cyan), what it makes
// (yellow), which way (the arrow). Our own drawings on the 24 grid, in the classic manner.
#pragma once

#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QString>
#include <QStringList>

#include <cmath>

namespace cadcat::sharp {

inline const QColor navy(16, 16, 106);       // outlines
inline const QColor cyan(79, 230, 255);      // what is there
inline const QColor teal(0, 146, 156);       // its shaded side
inline const QColor yellow(255, 239, 46);    // what the command makes
inline const QColor pale(196, 246, 255);     // the second of two pieces
inline const QColor gold(245, 208, 0);       // a new wire
inline const QColor brick(160, 16, 24);      // the arrow's edge
inline const QColor blue(20, 20, 224);       // points

// A path written as "M x y L x y C x1 y1 x2 y2 x y Z" on the 24 grid.
inline QPainterPath path(const char *spec) {
    QPainterPath out;
    const QStringList words = QString::fromLatin1(spec).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    qsizetype i = 0;
    const auto point = [&words, &i] {
        const double x = words.at(i++).toDouble();
        const double y = words.at(i++).toDouble();
        return QPointF(x, y);
    };
    while (i < words.size()) {
        const QString op = words.at(i++);
        if (op == QLatin1String("M")) {
            out.moveTo(point());
        } else if (op == QLatin1String("L")) {
            out.lineTo(point());
        } else if (op == QLatin1String("C")) {
            const QPointF a = point(), b = point(), c = point();
            out.cubicTo(a, b, c);
        } else if (op == QLatin1String("Z")) {
            out.closeSubpath();
        }
    }
    return out;
}

inline void begin(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, false);
}

inline void face(QPainter &p, const char *spec, const QColor &color) {
    p.setBrush(color);
    p.setPen(QPen(navy, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path(spec));
}

inline void stroke(QPainter &p, const char *spec, const QColor &color, double width, Qt::PenStyle style = Qt::SolidLine) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color, width, style, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path(spec));
}

// A wire: a dark edge with a light core.
inline void wire(QPainter &p, const char *spec, const QColor &core = cyan) {
    stroke(p, spec, navy, 3.2);
    stroke(p, spec, core, 1.3);
}

// An edge the command is about.
inline void hot(QPainter &p, const char *spec, double width = 2.0) {
    stroke(p, spec, navy, width + 1.2);
    stroke(p, spec, yellow, width);
}

inline void dashed(QPainter &p, const char *spec) {
    stroke(p, spec, navy, 1.0, Qt::DashLine);
}

inline void dot(QPainter &p, double x, double y) {
    p.setPen(QPen(navy, 0.8));
    p.setBrush(blue);
    p.drawRect(QRectF(x - 1.5, y - 1.5, 3, 3));
}

inline void head(QPainter &p, const QPolygonF &shape) {
    p.setPen(QPen(brick, 0.9));
    p.setBrush(yellow);
    p.drawPolygon(shape);
}

inline void arrow(QPainter &p, double x1, double y1, double x2, double y2) {
    const double dx = x2 - x1, dy = y2 - y1;
    const double n = std::max(std::hypot(dx, dy), 1e-9);
    const double ux = dx / n, uy = dy / n;
    const auto at = [&](double back, double side) { return QPointF(x2 - ux * back - uy * side, y2 - uy * back + ux * side); };
    head(p, QPolygonF() << at(0, 0) << at(5, 3.4) << at(5, 1.3) << at(n, 1.3) << at(n, -1.3) << at(5, -1.3) << at(5, -3.4));
}

inline void point(QPainter &p) {
    begin(p);
    dashed(p, "M 3 12 L 21 12");
    dashed(p, "M 12 3 L 12 21");
    p.setPen(QPen(navy, 0.8));
    p.setBrush(blue);
    p.drawRect(QRectF(10, 10, 4, 4));
}

inline void line(QPainter &p) {
    begin(p);
    wire(p, "M 4 20 L 20 4");
    dot(p, 4, 20);
    dot(p, 20, 4);
}

inline void polyline(QPainter &p) {
    begin(p);
    wire(p, "M 3 19 L 8 6 L 15 17 L 21 5");
    dot(p, 3, 19);
    dot(p, 8, 6);
    dot(p, 15, 17);
    dot(p, 21, 5);
}

inline void circle(QPainter &p) {
    begin(p);
    wire(p, "M 12 3 C 17 3 21 7 21 12 C 21 17 17 21 12 21 C 7 21 3 17 3 12 C 3 7 7 3 12 3 Z");
    dot(p, 12, 12);
}

inline void spline(QPainter &p) {
    begin(p);
    wire(p, "M 3 18 C 5 5 9 3 12 11 C 15 19 19 19 21 5");
    dot(p, 3, 18);
    dot(p, 7.1, 6.6);
    dot(p, 16.9, 16.2);
    dot(p, 21, 5);
}

inline void plane(QPainter &p) {
    begin(p);
    face(p, "M 2 17 L 9 7 L 22 7 L 15 17 Z", yellow);
    face(p, "M 2 17 L 15 17 L 15 19 L 2 19 Z", teal);
    face(p, "M 15 17 L 22 7 L 22 9 L 15 19 Z", teal);
}

inline void corner(QPainter &p) {   // the sharp corner that was (dashed), the radius made
    begin(p);
    dashed(p, "M 5 12 L 5 5 L 12 5");
    wire(p, "M 5 22 L 5 15");
    wire(p, "M 15 5 L 22 5");
    hot(p, "M 5 15 C 5 9 9 5 15 5", 2.2);
    dot(p, 5, 15);
    dot(p, 15, 5);
}

inline void boundary(QPainter &p) {
    begin(p);
    face(p, "M 3 10 C 8 5 15 5 21 9 L 19 18 C 14 15 9 15 5 19 Z", cyan);
    hot(p, "M 3 10 C 8 5 15 5 21 9 L 19 18 C 14 15 9 15 5 19 Z");
}

inline void project(QPainter &p) {
    begin(p);
    face(p, "M 2 17 C 7 12 15 12 22 15 L 20 22 C 14 19 9 19 4 22 Z", cyan);
    wire(p, "M 3 6 C 7 0 12 9 20 3");
    arrow(p, 12, 6, 12, 14);
    hot(p, "M 5 18 C 9 15 14 19 19 17", 1.6);
}

inline void intersection(QPainter &p) {
    begin(p);
    face(p, "M 8 2 L 17 5 L 17 22 L 8 19 Z", teal);
    face(p, "M 2 12 L 8 8 L 22 12 L 16 16 Z", cyan);
    face(p, "M 8 2 L 17 5 L 17 12.5 L 8 9.5 Z", teal);
    hot(p, "M 8 9 L 17 12.5");
}

inline void extrude(QPainter &p) {
    begin(p);
    face(p, "M 3 17 C 7 14 11 20 15 17 L 15 7 C 11 10 7 4 3 7 Z", yellow);
    wire(p, "M 3 17 C 7 14 11 20 15 17");
    arrow(p, 20, 18, 20, 3);
}

inline void revolve(QPainter &p) {   // a profile turned about the axis makes the shade
    begin(p);
    stroke(p, "M 12 1 L 12 5", navy, 1.0);
    face(p, "M 7 6 C 7 9 17 9 17 6 L 21 15 C 21 19 3 19 3 15 Z", yellow);
    face(p, "M 7 6 C 7 3 17 3 17 6 C 17 9 7 9 7 6 Z", teal);
    wire(p, "M 17 6 L 21 15");
    stroke(p, "M 12 18 L 12 20", navy, 1.0);
    stroke(p, "M 20 19 C 19 22 14 22.5 10 22", brick, 1.6);
    head(p, QPolygonF() << QPointF(5, 21) << QPointF(11, 18.5) << QPointF(11, 23.5));
}

inline void offset(QPainter &p) {
    begin(p);
    face(p, "M 2 16 C 7 11 14 11 19 15 L 17 21 C 12 17 8 17 4 21 Z", cyan);
    face(p, "M 2 5 C 7 0 14 0 19 4 L 17 10 C 12 6 8 6 4 10 Z", yellow);
    arrow(p, 20.5, 19, 20.5, 5);
}

// Assembly constraints (Constraints toolbar): two components, the element held against the other.
inline void asm_coincidence(QPainter &p) {
    begin(p);
    face(p, "M 2 11 L 12 11 L 12 21 L 2 21 Z", cyan);
    face(p, "M 12 11 L 22 11 L 22 21 L 12 21 Z", yellow);
    hot(p, "M 2 11 L 22 11");
}

inline void asm_contact(QPainter &p) {
    begin(p);
    face(p, "M 4 3 L 20 3 L 20 11 L 4 11 Z", cyan);
    face(p, "M 4 13 L 20 13 L 20 21 L 4 21 Z", yellow);
    hot(p, "M 4 11.5 L 20 11.5");
}

inline void asm_offset(QPainter &p) {
    begin(p);
    face(p, "M 3 3 L 21 3 L 21 8 L 3 8 Z", cyan);
    face(p, "M 3 16 L 21 16 L 21 21 L 3 21 Z", yellow);
    stroke(p, "M 12 9 L 12 15", brick, 1.2);
    stroke(p, "M 9.5 11 L 12 9 L 14.5 11", brick, 1.0);
    stroke(p, "M 9.5 13 L 12 15 L 14.5 13", brick, 1.0);
}

inline void asm_angle(QPainter &p) {
    begin(p);
    face(p, "M 3 20 L 21 20 L 21 22 L 3 22 Z", cyan);
    face(p, "M 3 20 L 4.5 18.5 L 17 4 L 19 5.5 L 5 21 Z", yellow);
    stroke(p, "M 12 20 C 12 17 13 15 15 13", brick, 1.2);
}

// Insert Part: a part and the plus of adding it.
inline void asm_insert(QPainter &p) {
    begin(p);
    face(p, "M 2 9 L 14 9 L 14 21 L 2 21 Z", cyan);
    face(p, "M 2 9 L 7 5 L 19 5 L 14 9 Z", yellow);
    face(p, "M 14 9 L 19 5 L 19 12 L 14 16 Z", cyan);
    hot(p, "M 17 19 L 23 19");
    hot(p, "M 20 16 L 20 22");
}

// Constraint marks shown or hidden: the badge of a mark with an eye in it.
inline void asm_marks(QPainter &p) {
    begin(p);
    stroke(p, "M 3 6 C 3 4 4 3 6 3 L 18 3 C 20 3 21 4 21 6 L 21 18 C 21 20 20 21 18 21 L 6 21 C 4 21 3 20 3 18 Z", navy, 1.4);
    face(p, "M 5 12 C 9 6 15 6 19 12 C 15 18 9 18 5 12 Z", cyan);
    hot(p, "M 12 11 L 12 13");
}

// Degrees of Freedom: a part and the ways it can go.
inline void asm_dof(QPainter &p) {
    begin(p);
    face(p, "M 3 11 L 13 11 L 13 21 L 3 21 Z", cyan);
    face(p, "M 7 2 L 11 7 L 9 7 L 9 11 L 5 11 L 5 7 L 3 7 Z", yellow);
    face(p, "M 22 16 L 17 20 L 17 18 L 13 18 L 13 14 L 17 14 L 17 12 Z", yellow);
}

// Interference Check: two parts and what they share.
inline void asm_clash(QPainter &p) {
    begin(p);
    face(p, "M 2 4 L 15 4 L 15 17 L 2 17 Z", cyan);
    face(p, "M 9 9 L 22 9 L 22 21 L 9 21 Z", yellow);
    face(p, "M 9 9 L 15 9 L 15 17 L 9 17 Z", QColor(230, 40, 40));
}

inline void asm_fix(QPainter &p) {
    begin(p);
    face(p, "M 5 11 L 19 11 L 19 22 L 5 22 Z", cyan);
    stroke(p, "M 8 11 L 8 7 C 8 2 16 2 16 7 L 16 11", navy, 1.6);
    hot(p, "M 12 15 L 12 19");
}

inline void asm_fix_together(QPainter &p) {
    begin(p);
    face(p, "M 2 8 L 10 8 L 10 16 L 2 16 Z", cyan);
    face(p, "M 14 8 L 22 8 L 22 16 L 14 16 Z", yellow);
    hot(p, "M 10 12 L 14 12");
    stroke(p, "M 2 4 L 22 4", navy, 1.2);
    stroke(p, "M 2 20 L 22 20", navy, 1.2);
}

// Boolean operations: two squares, the union, the first less the second, the common part.
inline void bool_add(QPainter &p) {
    begin(p);
    face(p, "M 2 3 L 15 3 L 15 8 L 22 8 L 22 21 L 9 21 L 9 16 L 2 16 Z", yellow);
    wire(p, "M 9 8 L 15 8 L 15 16 L 9 16 Z");
}

inline void bool_remove(QPainter &p) {
    begin(p);
    face(p, "M 2 3 L 15 3 L 15 8 L 9 8 L 9 16 L 2 16 Z", yellow);
    dashed(p, "M 9 8 L 22 8 L 22 21 L 9 21 Z");
}

inline void bool_intersect(QPainter &p) {
    begin(p);
    dashed(p, "M 2 3 L 15 3 L 15 16 L 2 16 Z");
    dashed(p, "M 9 8 L 22 8 L 22 21 L 9 21 Z");
    face(p, "M 9 8 L 15 8 L 15 16 L 9 16 Z", yellow);
}

// Remove Face: a block whose top face (cyan) with a hole is taken away and the hole closes.
inline void remove_face(QPainter &p) {
    begin(p);
    face(p, "M 3 14 L 12 18 L 12 23 L 3 19 Z", teal);
    face(p, "M 12 18 L 21 14 L 21 19 L 12 23 Z", blue);
    face(p, "M 3 14 L 12 10 L 21 14 L 12 18 Z", yellow);
    dashed(p, "M 3 14 L 12 10 L 21 14 L 12 18 Z");
    face(p, "M 9 6 C 9 3 15 3 15 6 C 15 9 9 9 9 6 Z", cyan);
    stroke(p, "M 8 2 L 16 10", brick, 1.6);
}

// Thickness: a block given more material on one face (cyan slab on top).
inline void thickness(QPainter &p) {
    begin(p);
    face(p, "M 3 14 L 12 18 L 12 23 L 3 19 Z", teal);
    face(p, "M 12 18 L 21 14 L 21 19 L 12 23 Z", blue);
    face(p, "M 3 14 L 12 10 L 21 14 L 12 18 Z", yellow);
    face(p, "M 3 9 L 12 5 L 21 9 L 12 13 Z", cyan);
    wire(p, "M 3 9 L 3 14");
    wire(p, "M 21 9 L 21 14");
}

// Move Face: a block with one side face (cyan) standing off it, an arrow the way it goes.
inline void move_face(QPainter &p) {
    begin(p);
    face(p, "M 2 9 L 9 12 L 9 21 L 2 18 Z", teal);
    face(p, "M 9 12 L 14 9 L 14 18 L 9 21 Z", blue);
    face(p, "M 2 9 L 7 6 L 14 9 L 9 12 Z", yellow);
    face(p, "M 18 7 L 22 5 L 22 15 L 18 17 Z", cyan);
    stroke(p, "M 11 13 L 18 11 M 15 9 L 18 11 L 16 14", brick, 1.6);
}

// ThickSurface: a surface (cyan) given a wall (yellow), the solid it makes.
inline void thick_surface(QPainter &p) {
    begin(p);
    face(p, "M 2 13 L 5 18 L 5 22 L 2 17 Z", teal);
    face(p, "M 5 18 C 10 13 16 13 22 17 L 22 21 C 16 17 10 17 5 22 Z", yellow);
    face(p, "M 2 8 C 7 3 14 3 19 7 L 22 12 C 16 8 9 8 5 13 Z", cyan);
    wire(p, "M 2 8 C 7 3 14 3 19 7");
}

// CloseSurface: a surface open at the top (cyan) closed by a face (yellow), the solid it makes.
inline void close_surface(QPainter &p) {
    begin(p);
    face(p, "M 4 8 L 4 18 C 4 23 20 23 20 18 L 20 8 Z", cyan);
    face(p, "M 4 8 C 4 3 20 3 20 8 C 20 13 4 13 4 8 Z", yellow);
    wire(p, "M 4 8 C 4 13 20 13 20 8");
}

inline void sweep(QPainter &p) {
    begin(p);
    face(p, "M 3 21 C 3 12 8 6 15 3 L 22 8 C 15 10 11 15 10 21 Z", yellow);
    wire(p, "M 3 21 L 10 21");
    wire(p, "M 3 21 C 3 12 8 6 15 3");
    dot(p, 3, 21);
}

inline void fill_surface(QPainter &p) {
    begin(p);
    face(p, "M 3 19 C 2 9 6 4 12 3 C 18 4 22 9 21 19 C 15 16 9 16 3 19 Z", yellow);
    wire(p, "M 3 19 C 2 9 6 4 12 3");
    wire(p, "M 12 3 C 18 4 22 9 21 19");
    wire(p, "M 3 19 C 9 16 15 16 21 19");
}

inline void blend(QPainter &p) {
    begin(p);
    face(p, "M 2 6 L 9 2 L 15 7 L 8 11 Z", cyan);
    face(p, "M 8 11 L 15 7 C 15 13 17 14 22 15 L 15 19 C 10 18 8 16 8 11 Z", yellow);
    face(p, "M 15 19 L 22 15 L 22 18 L 15 22 Z", teal);
    hot(p, "M 8 11 L 15 7", 1.4);
    hot(p, "M 15 19 L 22 15", 1.4);
}

inline void join(QPainter &p) {   // two pieces that fit into each other and are one
    begin(p);
    face(p, "M 2 5 L 11 5 L 11 9 C 16 7 16 17 11 15 L 11 19 L 2 19 Z", cyan);
    face(p, "M 11 5 L 22 5 L 22 19 L 11 19 L 11 15 C 16 17 16 7 11 9 Z", yellow);
    face(p, "M 2 19 L 22 19 L 22 21 L 2 21 Z", teal);
}

inline void healing(QPainter &p) {   // two surfaces stitched shut
    begin(p);
    face(p, "M 2 6 L 12 3 L 12 18 L 2 21 Z", cyan);
    face(p, "M 12 3 L 22 6 L 22 21 L 12 18 Z", cyan);
    hot(p, "M 12 3 L 12 18");
    stroke(p, "M 8 5 L 16 7", brick, 1.6);
    stroke(p, "M 8 10 L 16 12", brick, 1.6);
    stroke(p, "M 8 15 L 16 17", brick, 1.6);
}

inline void extract(QPainter &p) {   // a face lifted off a solid
    begin(p);
    face(p, "M 2 13 L 7 9 L 18 9 L 13 13 Z", cyan);
    face(p, "M 2 13 L 13 13 L 13 22 L 2 22 Z", cyan);
    face(p, "M 13 13 L 18 9 L 18 18 L 13 22 Z", teal);
    face(p, "M 7 4 L 12 1 L 22 1 L 17 4 Z", yellow);
    arrow(p, 11, 11, 11, 4);
}

inline void split(QPainter &p) {
    begin(p);
    face(p, "M 2 10 L 12 7 L 12 19 L 2 22 Z", cyan);
    face(p, "M 12 7 L 22 10 L 22 22 L 12 19 Z", pale);
    face(p, "M 8 2 L 12 4 L 12 22 L 8 20 Z", yellow);
}

inline void extrapolate(QPainter &p) {
    begin(p);
    face(p, "M 2 12 C 5 8 9 7 13 8 L 15 19 C 11 18 7 19 4 22 Z", cyan);
    face(p, "M 13 8 C 16 8 18 9 21 11 L 22 21 C 20 20 18 19 15 19 Z", yellow);
    arrow(p, 11, 6, 21, 3);
}

inline void ellipse(QPainter &p, double cx, double cy, double rx, double ry, const QColor &color) {
    p.setBrush(color);
    p.setPen(QPen(navy, 1.0));
    p.drawEllipse(QPointF(cx, cy), rx, ry);
}

inline void points_repeat(QPainter &p) {   // a point stepped on along a direction
    begin(p);
    dashed(p, "M 4 20 L 20 4");
    p.setPen(QPen(navy, 0.8));
    p.setBrush(blue);
    p.drawRect(QRectF(2, 17, 5, 5));
    p.setBrush(yellow);
    p.drawRect(QRectF(9.5, 9.5, 5, 5));
    p.drawRect(QRectF(17, 2, 5, 5));
    arrow(p, 12, 21, 21, 12);
}

inline void axis(QPainter &p) {
    begin(p);
    stroke(p, "M 12 2 L 12 9", navy, 3.4);
    stroke(p, "M 12 15 L 12 22", navy, 3.4);
    stroke(p, "M 12 2 L 12 9", cyan, 1.4);
    stroke(p, "M 12 15 L 12 22", cyan, 1.4);
    p.setPen(QPen(navy, 0.8));
    p.setBrush(yellow);
    p.drawRect(QRectF(10.5, 11, 3, 2));
}

inline void sphere(QPainter &p) {
    begin(p);
    ellipse(p, 12, 12, 9.5, 9.5, yellow);
    stroke(p, "M 3 12 C 5 17 19 17 21 12", navy, 1.0);
    stroke(p, "M 12 3 C 7 6 7 18 12 21", navy, 1.0);
}

inline void cylinder(QPainter &p) {
    begin(p);
    face(p, "M 5 6 L 5 18 C 5 23 19 23 19 18 L 19 6 Z", yellow);
    ellipse(p, 12, 6, 7, 3.5, teal);
}

inline void multi_sections(QPainter &p) {   // a surface drawn through the sections
    begin(p);
    face(p, "M 2 20 C 2 8 10 3 20 3 L 22 12 C 15 12 11 15 11 21 Z", yellow);
    wire(p, "M 2 20 L 11 21");
    wire(p, "M 5 9 L 13 14");
    wire(p, "M 20 3 L 22 12");
}

// the two surfaces a fillet rounds over, and the round it makes
inline void shape_fillet(QPainter &p) {
    begin(p);
    face(p, "M 2 8 L 8 3 L 14 5 L 8 10 Z", cyan);
    face(p, "M 20 13 L 22 18 L 16 22 L 14 17 Z", cyan);
    face(p, "M 8 10 L 14 5 C 20 6 22 8 20 13 L 14 17 C 16 12 13 10 8 10 Z", yellow);
    stroke(p, "M 14 5 C 20 6 22 8 20 13", brick, 1.4);
    stroke(p, "M 8 10 C 13 10 16 12 14 17", brick, 1.4);
}

inline void edge_fillet(QPainter &p) {   // a solid's edge rounded
    begin(p);
    face(p, "M 3 9 L 8 4 L 15 4 L 10 9 Z", teal);
    face(p, "M 16 15 L 21 10 L 21 16 L 16 21 Z", teal);
    face(p, "M 3 9 L 10 9 C 14 9 16 11 16 15 L 16 21 L 3 21 Z", cyan);
    face(p, "M 10 9 L 15 4 C 19 4 21 6 21 10 L 16 15 C 16 11 14 9 10 9 Z", yellow);
}

inline void variable_fillet(QPainter &p) {   // a round that widens
    begin(p);
    face(p, "M 2 6 L 6 3 L 8 5 L 4 9 Z", cyan);
    face(p, "M 18 11 L 22 15 L 15 22 L 9 20 Z", cyan);
    face(p, "M 4 9 L 8 5 C 16 5 20 7 18 11 L 9 20 C 9 14 7 11 4 9 Z", yellow);
    stroke(p, "M 8 5 C 16 5 20 7 18 11", brick, 1.4);
    stroke(p, "M 4 9 C 7 11 9 14 9 20", brick, 1.4);
}

// the transformations: where it was (dashed), where it goes (yellow)
inline void translate(QPainter &p) {
    begin(p);
    dashed(p, "M 2 8 L 8 4 L 8 15 L 2 19 Z");
    face(p, "M 15 8 L 21 4 L 21 15 L 15 19 Z", yellow);
    arrow(p, 5, 21, 17, 21);
}

inline void rotate(QPainter &p) {
    begin(p);
    stroke(p, "M 12 1 L 12 18", navy, 1.0, Qt::DashDotLine);
    dashed(p, "M 2 4 L 8 7 L 8 17 L 2 14 Z");
    face(p, "M 16 7 L 22 4 L 22 14 L 16 17 Z", yellow);
    stroke(p, "M 5 19 C 7 23 13 23 16 21", brick, 1.6);
    head(p, QPolygonF() << QPointF(21, 18) << QPointF(17.5, 23.5) << QPointF(14.5, 18.5));
}

inline void symmetry(QPainter &p) {
    begin(p);
    dashed(p, "M 2 8 L 6 5 L 6 16 L 2 19 Z");
    face(p, "M 9 6 L 15 2 L 15 18 L 9 22 Z", teal);
    face(p, "M 18 8 L 22 5 L 22 16 L 18 19 Z", yellow);
}

inline void scaling(QPainter &p) {   // grown every way from its centre
    begin(p);
    ellipse(p, 12, 12, 4.5, 4.5, yellow);
    arrow(p, 9, 9, 2, 2);
    arrow(p, 15, 9, 22, 2);
    arrow(p, 9, 15, 2, 22);
    arrow(p, 15, 15, 22, 22);
}

inline void affinity(QPainter &p) {   // stretched one way
    begin(p);
    face(p, "M 3 13 L 16 8 L 16 16 L 3 21 Z", yellow);
    face(p, "M 3 13 L 8 10 L 21 5 L 16 8 Z", teal);
    face(p, "M 16 8 L 21 5 L 21 13 L 16 16 Z", cyan);
    arrow(p, 11, 21, 22, 17);
}

inline void connect_curve(QPainter &p) {   // two wires and the one made between them
    begin(p);
    wire(p, "M 3 14 C 3 9 5 5 9 4");
    wire(p, "M 15 20 C 18 19 20 20 21 22");
    hot(p, "M 9 4 C 20 1 21 9 13 12 C 5 15 8 22 15 20", 1.6);
    dot(p, 9, 4);
    dot(p, 15, 20);
}

inline void conic(QPainter &p) {   // the curve held by its ends and their tangents
    begin(p);
    dashed(p, "M 3 5 L 19 5 L 19 21");
    hot(p, "M 3 5 C 13 5 19 11 19 21", 2.2);
    dot(p, 3, 5);
    dot(p, 19, 21);
}

inline void helix(QPainter &p) {   // the turns in front are heavy, those behind thin
    begin(p);
    stroke(p, "M 12 1 L 12 23", navy, 1.0, Qt::DashDotLine);
    stroke(p, "M 19 16 C 16 13 8 14 5 13", navy, 1.0);
    stroke(p, "M 19 10 C 16 7 8 8 5 7", navy, 1.0);
    stroke(p, "M 19 4 C 16 1 12 2 10 2", navy, 1.0);
    wire(p, "M 5 19 C 7 23 17 22 19 16");
    wire(p, "M 5 13 C 7 17 17 16 19 10");
    wire(p, "M 5 7 C 7 11 17 10 19 4");
}

inline void spiral(QPainter &p) {
    begin(p);
    wire(p, "M 12 12 C 14 10 16 13 14 15 C 11 18 7 15 7 12 C 7 7 12 5 16 7 C 21 10 20 17 16 20 C 10 24 2 19 3 11 C 4 4 12 1 19 4");
    dot(p, 12, 12);
}

inline void spine(QPainter &p) {   // a curve that stands square to each of the planes
    begin(p);
    face(p, "M 2 13 L 7 16 L 7 23 L 2 20 Z", yellow);
    face(p, "M 10 3 L 14 6 L 14 14 L 10 11 Z", yellow);
    face(p, "M 18 5 L 22 8 L 22 16 L 18 13 Z", yellow);
    wire(p, "M 4 18 C 8 17 7 8 12 8 C 16 8 16 11 20 11");
}

inline void curve_smooth(QPainter &p) {   // the kinks (dashed) and the smooth wire
    begin(p);
    dashed(p, "M 3 20 L 7 3 L 13 20 L 21 4");
    wire(p, "M 3 20 C 8 8 10 7 13 11 C 16 16 18 11 21 4", yellow);
    dot(p, 3, 20);
    dot(p, 21, 4);
}

inline void untrim(QPainter &p) {   // the cut-away part brought back
    begin(p);
    face(p, "M 2 9 C 7 6 10 6 13 7 L 11 21 C 8 20 5 21 3 23 Z", cyan);
    face(p, "M 13 7 C 17 8 19 8 22 6 L 21 20 C 17 22 14 22 11 21 Z", yellow);
    dashed(p, "M 13 7 L 11 21");
    arrow(p, 6, 3, 19, 3);
}

inline void trim(QPainter &p) {   // two surfaces cut each other into one corner; the ends beyond fall off
    begin(p);
    dashed(p, "M 17 12 L 22 12 L 16 18 L 11 18");
    dashed(p, "M 11 18 L 11 23 L 17 17 L 17 12");
    face(p, "M 2 18 L 8 12 L 17 12 L 11 18 Z", yellow);
    face(p, "M 11 18 L 17 12 L 17 2 L 11 8 Z", yellow);
    hot(p, "M 11 18 L 17 12", 1.6);
}

// The solid commands, in the same crisp colours but smoothed, so that their rounds stay round. Cyan is the body that is
// there, yellow what the command makes, the red arrow where it goes.
inline void part_face(QPainter &p, const char *spec, const QColor &color, const QColor &edge, double width) {
    p.setBrush(color);
    p.setPen(edge.isValid() ? QPen(edge, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin) : QPen(Qt::NoPen));
    p.drawPath(path(spec));
}

// A rounded face: shaded from one side across to the other.
inline void band(QPainter &p, const char *spec, const QColor &left, const QColor &middle, const QColor &right) {
    const QPainterPath shape = path(spec);
    const QRectF box = shape.boundingRect();
    QLinearGradient shade(box.left(), 0.0, box.right(), 0.0);
    shade.setColorAt(0.0, left);
    shade.setColorAt(0.5, middle);
    shade.setColorAt(1.0, right);
    p.fillPath(shape, shade);
}

inline void part_pad(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 21.10 12.84 L 11.40 18.44 L 11.40 21.80 L 21.10 16.20 Z", QColor(0x00, 0x70, 0x78), QColor(0x00, 0x70, 0x78), 0.15);
    part_face(p, "M 11.40 18.44 L 1.70 12.84 L 1.70 16.20 L 11.40 21.80 Z", QColor(0x00, 0x92, 0x9c), QColor(0x00, 0x92, 0x9c), 0.15);
    part_face(p, "M 11.40 7.24 L 21.10 12.84 L 11.40 18.44 L 1.70 12.84 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 16.20 L 11.40 21.80 L 21.10 16.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 12.84 L 1.70 16.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 21.10 12.84 L 21.10 16.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 18.44 L 11.40 21.80", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 16.44 7.24 L 14.02 8.64 L 14.02 14.24 L 16.44 12.84 Z", QColor(0xb4, 0x8c, 0x00), QColor(0xb4, 0x8c, 0x00), 0.15);
    part_face(p, "M 8.78 8.64 L 6.36 7.24 L 6.36 12.84 L 8.78 14.24 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xf5, 0xd0, 0x00), 0.15);
    band(p, "M 14.02 8.64 L 13.71 8.80 L 13.37 8.94 L 13.01 9.05 L 12.62 9.15 L 12.22 9.21 L 11.81 9.25 L 11.40 9.27 L 10.99 9.25 L 10.58 9.21 L 10.18 9.15 L 9.79 9.05 L 9.43 8.94 L 9.09 8.80 L 8.78 8.64 L 8.78 14.24 L 9.09 14.40 L 9.43 14.54 L 9.79 14.65 L 10.18 14.75 L 10.58 14.81 L 10.99 14.85 L 11.40 14.87 L 11.81 14.85 L 12.22 14.81 L 12.62 14.75 L 13.01 14.65 L 13.37 14.54 L 13.71 14.40 L 14.02 14.24 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xff, 0xef, 0x2e), QColor(0xb4, 0x8c, 0x00));
    part_face(p, "M 11.40 4.33 L 16.44 7.24 L 14.02 8.64 L 13.71 8.80 L 13.37 8.94 L 13.01 9.05 L 12.62 9.15 L 12.22 9.21 L 11.81 9.25 L 11.40 9.27 L 10.99 9.25 L 10.58 9.21 L 10.18 9.15 L 9.79 9.05 L 9.43 8.94 L 9.09 8.80 L 8.78 8.64 L 6.36 7.24 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 6.36 12.84 L 8.78 14.24 L 9.09 14.40 L 9.43 14.54 L 9.79 14.65 L 10.18 14.75 L 10.58 14.81 L 10.99 14.85 L 11.40 14.87 L 11.81 14.85 L 12.22 14.81 L 12.62 14.75 L 13.01 14.65 L 13.37 14.54 L 13.71 14.40 L 14.02 14.24 L 16.44 12.84", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 6.36 7.24 L 6.36 12.84", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 16.44 7.24 L 16.44 12.84", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 20.40 1.40 L 23.40 4.80 L 21.60 4.80 L 21.60 8.60 L 19.20 8.60 L 19.20 4.80 L 17.40 4.80 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_pocket(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 21.10 8.03 L 11.40 13.63 L 11.40 20.80 L 21.10 15.20 Z", QColor(0x00, 0x70, 0x78), QColor(0x00, 0x70, 0x78), 0.15);
    part_face(p, "M 11.40 13.63 L 1.70 8.03 L 1.70 15.20 L 11.40 20.80 Z", QColor(0x00, 0x92, 0x9c), QColor(0x00, 0x92, 0x9c), 0.15);
    part_face(p, "M 11.40 2.43 L 21.10 8.03 L 11.40 13.63 L 1.70 8.03 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 15.20 L 11.40 20.80 L 21.10 15.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 8.03 L 1.70 15.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 21.10 8.03 L 21.10 15.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 13.63 L 11.40 20.80", QColor(0x10, 0x10, 0x6a), 0.80);
    p.save();
    p.setClipPath(path("M 8.49 6.46 L 8.83 6.29 L 9.21 6.13 L 9.61 6.00 L 10.04 5.90 L 10.48 5.83 L 10.94 5.78 L 11.40 5.77 L 11.86 5.78 L 12.32 5.83 L 12.76 5.90 L 13.19 6.00 L 13.59 6.13 L 13.97 6.29 L 14.31 6.46 L 17.03 8.03 L 11.40 11.28 L 5.77 8.03 Z"), Qt::IntersectClip);
    part_face(p, "M 8.49 6.46 L 8.83 6.29 L 9.21 6.13 L 9.61 6.00 L 10.04 5.90 L 10.48 5.83 L 10.94 5.78 L 11.40 5.77 L 11.86 5.78 L 12.32 5.83 L 12.76 5.90 L 13.19 6.00 L 13.59 6.13 L 13.97 6.29 L 14.31 6.46 L 17.03 8.03 L 11.40 11.28 L 5.77 8.03 Z", QColor(0xf5, 0xd0, 0x00), QColor(), 0.00);
    part_face(p, "M 8.49 9.82 L 8.83 9.65 L 9.21 9.49 L 9.61 9.36 L 10.04 9.26 L 10.48 9.19 L 10.94 9.14 L 11.40 9.13 L 11.86 9.14 L 12.32 9.19 L 12.76 9.26 L 13.19 9.36 L 13.59 9.49 L 13.97 9.65 L 14.31 9.82 L 17.03 11.39 L 11.40 14.64 L 5.77 11.39 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 5.77 8.03 L 8.49 6.46 L 8.49 9.82 L 5.77 11.39 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xf5, 0xd0, 0x00), 0.15);
    part_face(p, "M 14.31 6.46 L 17.03 8.03 L 17.03 11.39 L 14.31 9.82 Z", QColor(0xb4, 0x8c, 0x00), QColor(0xb4, 0x8c, 0x00), 0.15);
    band(p, "M 8.49 6.46 L 8.83 6.29 L 9.21 6.13 L 9.61 6.00 L 10.04 5.90 L 10.48 5.83 L 10.94 5.78 L 11.40 5.77 L 11.86 5.78 L 12.32 5.83 L 12.76 5.90 L 13.19 6.00 L 13.59 6.13 L 13.97 6.29 L 14.31 6.46 L 14.31 9.82 L 13.97 9.65 L 13.59 9.49 L 13.19 9.36 L 12.76 9.26 L 12.32 9.19 L 11.86 9.14 L 11.40 9.13 L 10.94 9.14 L 10.48 9.19 L 10.04 9.26 L 9.61 9.36 L 9.21 9.49 L 8.83 9.65 L 8.49 9.82 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xff, 0xf2, 0x7a), QColor(0xb4, 0x8c, 0x00));
    stroke(p, "M 5.77 11.39 L 8.49 9.82 L 8.83 9.65 L 9.21 9.49 L 9.61 9.36 L 10.04 9.26 L 10.48 9.19 L 10.94 9.14 L 11.40 9.13 L 11.86 9.14 L 12.32 9.19 L 12.76 9.26 L 13.19 9.36 L 13.59 9.49 L 13.97 9.65 L 14.31 9.82 L 17.03 11.39", QColor(0x10, 0x10, 0x6a), 0.80);
    p.restore();
    stroke(p, "M 8.49 6.46 L 8.83 6.29 L 9.21 6.13 L 9.61 6.00 L 10.04 5.90 L 10.48 5.83 L 10.94 5.78 L 11.40 5.77 L 11.86 5.78 L 12.32 5.83 L 12.76 5.90 L 13.19 6.00 L 13.59 6.13 L 13.97 6.29 L 14.31 6.46 L 17.03 8.03 L 11.40 11.28 L 5.77 8.03 Z", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 20.40 8.60 L 23.40 5.20 L 21.60 5.20 L 21.60 1.40 L 19.20 1.40 L 19.20 5.20 L 17.40 5.20 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_sketch(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 11.40 11.50 L 22.07 17.66 L 11.40 23.82 L 0.73 17.66 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 13.74 L 17.80 17.44 L 14.31 19.45 L 13.97 19.63 L 13.59 19.78 L 13.19 19.91 L 12.76 20.01 L 12.32 20.09 L 11.86 20.13 L 11.40 20.15 L 10.94 20.13 L 10.48 20.09 L 10.04 20.01 L 9.61 19.91 L 9.21 19.78 L 8.83 19.63 L 8.49 19.45 L 5.00 17.44 Z", QColor(0x10, 0x10, 0x6a), 2.80);
    stroke(p, "M 11.40 13.74 L 17.80 17.44 L 14.31 19.45 L 13.97 19.63 L 13.59 19.78 L 13.19 19.91 L 12.76 20.01 L 12.32 20.09 L 11.86 20.13 L 11.40 20.15 L 10.94 20.13 L 10.48 20.09 L 10.04 20.01 L 9.61 19.91 L 9.21 19.78 L 8.83 19.63 L 8.49 19.45 L 5.00 17.44 Z", QColor(0xff, 0xef, 0x2e), 1.30);
    part_face(p, "M 13.20 12.20 L 14.00 9.00 L 16.40 11.40 Z", QColor(0xff, 0xf2, 0x7a), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 14.00 9.00 L 20.40 2.60 L 22.80 5.00 L 16.40 11.40 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.80);
}

inline void part_body(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 20.52 9.02 L 11.40 14.29 L 11.40 22.13 L 20.52 16.86 Z", QColor(0xb4, 0x8c, 0x00), QColor(0xb4, 0x8c, 0x00), 0.15);
    part_face(p, "M 11.40 14.29 L 2.28 9.02 L 2.28 16.86 L 11.40 22.13 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xf5, 0xd0, 0x00), 0.15);
    part_face(p, "M 11.40 3.76 L 20.52 9.02 L 11.40 14.29 L 2.28 9.02 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 2.28 16.86 L 11.40 22.13 L 20.52 16.86", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 2.28 9.02 L 2.28 16.86", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 20.52 9.02 L 20.52 16.86", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 14.29 L 11.40 22.13", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 18.60 1.20 L 21.20 1.20 L 21.20 3.60 L 23.60 3.60 L 23.60 6.20 L 21.20 6.20 L 21.20 8.60 L 18.60 8.60 L 18.60 6.20 L 16.20 6.20 L 16.20 3.60 L 18.60 3.60 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_hole(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 17.93 5.83 L 9.20 10.87 L 9.20 20.28 L 17.93 15.24 Z", QColor(0x00, 0x70, 0x78), QColor(0x00, 0x70, 0x78), 0.15);
    part_face(p, "M 9.20 10.87 L 0.47 5.83 L 0.47 15.24 L 9.20 20.28 Z", QColor(0x00, 0x92, 0x9c), QColor(0x00, 0x92, 0x9c), 0.15);
    part_face(p, "M 9.20 0.79 L 17.93 5.83 L 9.20 10.87 L 0.47 5.83 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 0.47 15.24 L 9.20 20.28 L 17.93 15.24", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 0.47 5.83 L 0.47 15.24", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 17.93 5.83 L 17.93 15.24", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 9.20 10.87 L 9.20 20.28", QColor(0x10, 0x10, 0x6a), 0.80);
    p.save();
    p.setClipPath(path("M 10.56 14.79 L 10.62 14.03 L 10.82 13.23 L 11.13 12.42 L 11.55 11.64 L 12.06 10.92 L 12.64 10.29 L 13.25 9.78 L 13.88 9.42 L 14.49 9.22 L 15.07 9.18 L 15.58 9.31 L 16.00 9.61 L 16.31 10.06 L 16.51 10.64 L 16.57 11.32 L 16.51 12.08 L 16.31 12.88 L 16.00 13.69 L 15.58 14.47 L 15.07 15.19 L 14.49 15.82 L 13.88 16.33 L 13.25 16.69 L 12.64 16.89 L 12.06 16.93 L 11.55 16.80 L 11.13 16.50 L 10.82 16.05 L 10.62 15.48 Z"), Qt::IntersectClip);
    band(p, "M 10.56 14.79 L 10.62 14.03 L 10.82 13.23 L 11.13 12.42 L 11.55 11.64 L 12.06 10.92 L 12.64 10.29 L 13.25 9.78 L 13.88 9.42 L 14.49 9.22 L 15.07 9.18 L 15.58 9.31 L 16.00 9.61 L 16.31 10.06 L 16.51 10.64 L 16.57 11.32 L 16.51 12.08 L 16.31 12.88 L 16.00 13.69 L 15.58 14.47 L 15.07 15.19 L 14.49 15.82 L 13.88 16.33 L 13.25 16.69 L 12.64 16.89 L 12.06 16.93 L 11.55 16.80 L 11.13 16.50 L 10.82 16.05 L 10.62 15.48 Z", QColor(0xb4, 0x8c, 0x00), QColor(0xff, 0xf2, 0x7a), QColor(0xf5, 0xd0, 0x00));
    part_face(p, "M 7.26 12.89 L 7.33 12.13 L 7.52 11.33 L 7.83 10.52 L 8.26 9.73 L 8.76 9.01 L 9.34 8.39 L 9.95 7.88 L 10.58 7.52 L 11.20 7.31 L 11.77 7.28 L 12.28 7.41 L 12.70 7.71 L 13.01 8.15 L 13.21 8.73 L 13.27 9.42 L 13.21 10.18 L 13.01 10.98 L 12.70 11.79 L 12.28 12.57 L 11.77 13.29 L 11.20 13.92 L 10.58 14.42 L 9.95 14.79 L 9.34 14.99 L 8.76 15.03 L 8.26 14.89 L 7.83 14.60 L 7.52 14.15 L 7.33 13.57 Z", QColor(0xb4, 0x8c, 0x00), QColor(0x10, 0x10, 0x6a), 0.80);
    p.restore();
    stroke(p, "M 10.56 14.79 L 10.62 14.03 L 10.82 13.23 L 11.13 12.42 L 11.55 11.64 L 12.06 10.92 L 12.64 10.29 L 13.25 9.78 L 13.88 9.42 L 14.49 9.22 L 15.07 9.18 L 15.58 9.31 L 16.00 9.61 L 16.31 10.06 L 16.51 10.64 L 16.57 11.32 L 16.51 12.08 L 16.31 12.88 L 16.00 13.69 L 15.58 14.47 L 15.07 15.19 L 14.49 15.82 L 13.88 16.33 L 13.25 16.69 L 12.64 16.89 L 12.06 16.93 L 11.55 16.80 L 11.13 16.50 L 10.82 16.05 L 10.62 15.48 Z", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 16.09 14.51 L 20.21 13.77 L 19.41 15.16 L 22.07 16.70 L 20.97 18.60 L 18.31 17.06 L 17.51 18.45 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_shaft(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    band(p, "M 2.30 12.50 L 2.30 18.60 L 2.37 18.99 L 2.58 19.38 L 2.92 19.75 L 3.40 20.10 L 3.99 20.43 L 4.70 20.72 L 5.51 20.98 L 6.40 21.20 L 7.36 21.37 L 8.38 21.50 L 9.43 21.57 L 10.50 21.60 L 11.57 21.57 L 12.62 21.50 L 13.64 21.37 L 14.60 21.20 L 15.49 20.98 L 16.30 20.72 L 17.01 20.43 L 17.60 20.10 L 18.08 19.75 L 18.42 19.38 L 18.63 18.99 L 18.70 18.60 L 18.70 12.50 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xff, 0xef, 0x2e), QColor(0xb4, 0x8c, 0x00));
    stroke(p, "M 2.30 12.50 L 2.30 18.60 L 2.37 18.99 L 2.58 19.38 L 2.92 19.75 L 3.40 20.10 L 3.99 20.43 L 4.70 20.72 L 5.51 20.98 L 6.40 21.20 L 7.36 21.37 L 8.38 21.50 L 9.43 21.57 L 10.50 21.60 L 11.57 21.57 L 12.62 21.50 L 13.64 21.37 L 14.60 21.20 L 15.49 20.98 L 16.30 20.72 L 17.01 20.43 L 17.60 20.10 L 18.08 19.75 L 18.42 19.38 L 18.63 18.99 L 18.70 18.60 L 18.70 12.50", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 18.70 12.50 L 18.42 13.28 L 17.60 14.00 L 16.30 14.62 L 14.60 15.10 L 12.62 15.40 L 10.50 15.50 L 8.38 15.40 L 6.40 15.10 L 4.70 14.62 L 3.40 14.00 L 2.58 13.28 L 2.30 12.50 L 2.58 11.72 L 3.40 11.00 L 4.70 10.38 L 6.40 9.90 L 8.38 9.60 L 10.50 9.50 L 12.62 9.60 L 14.60 9.90 L 16.30 10.38 L 17.60 11.00 L 18.42 11.72 L 18.70 12.50 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    band(p, "M 5.90 4.80 L 5.90 12.50 L 5.94 12.73 L 6.06 12.97 L 6.25 13.19 L 6.52 13.40 L 6.85 13.60 L 7.25 13.77 L 7.70 13.93 L 8.20 14.06 L 8.74 14.16 L 9.31 14.24 L 9.90 14.28 L 10.50 14.30 L 11.10 14.28 L 11.69 14.24 L 12.26 14.16 L 12.80 14.06 L 13.30 13.93 L 13.75 13.77 L 14.15 13.60 L 14.48 13.40 L 14.75 13.19 L 14.94 12.97 L 15.06 12.73 L 15.10 12.50 L 15.10 4.80 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xff, 0xef, 0x2e), QColor(0xb4, 0x8c, 0x00));
    stroke(p, "M 5.90 4.80 L 5.90 12.50 L 5.94 12.73 L 6.06 12.97 L 6.25 13.19 L 6.52 13.40 L 6.85 13.60 L 7.25 13.77 L 7.70 13.93 L 8.20 14.06 L 8.74 14.16 L 9.31 14.24 L 9.90 14.28 L 10.50 14.30 L 11.10 14.28 L 11.69 14.24 L 12.26 14.16 L 12.80 14.06 L 13.30 13.93 L 13.75 13.77 L 14.15 13.60 L 14.48 13.40 L 14.75 13.19 L 14.94 12.97 L 15.06 12.73 L 15.10 12.50 L 15.10 4.80", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 15.10 4.80 L 14.94 5.27 L 14.48 5.70 L 13.75 6.07 L 12.80 6.36 L 11.69 6.54 L 10.50 6.60 L 9.31 6.54 L 8.20 6.36 L 7.25 6.07 L 6.52 5.70 L 6.06 5.27 L 5.90 4.80 L 6.06 4.33 L 6.52 3.90 L 7.25 3.53 L 8.20 3.24 L 9.31 3.06 L 10.50 3.00 L 11.69 3.06 L 12.80 3.24 L 13.75 3.53 L 14.48 3.90 L 14.94 4.33 L 15.10 4.80 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 10.50 0.60 L 10.50 23.40", QColor(0x10, 0x10, 0x6a), 0.80, Qt::DashLine);
    stroke(p, "M 17.04 22.46 L 17.44 22.38 L 17.83 22.30 L 18.20 22.21 L 18.56 22.12 L 18.90 22.03 L 19.23 21.93 L 19.54 21.83 L 19.84 21.72 L 20.11 21.61 L 20.37 21.50 L 20.61 21.39 L 20.83 21.27 L 21.03 21.15 L 21.21 21.03 L 21.37 20.90 L 21.51 20.78 L 21.63 20.65 L 21.73 20.52 L 21.80 20.39 L 21.86 20.26 L 21.89 20.13 L 21.90 20.00 L 21.89 19.87 L 21.86 19.74", QColor(0xa0, 0x10, 0x18), 2.40);
    stroke(p, "M 17.04 22.46 L 17.44 22.38 L 17.83 22.30 L 18.20 22.21 L 18.56 22.12 L 18.90 22.03 L 19.23 21.93 L 19.54 21.83 L 19.84 21.72 L 20.11 21.61 L 20.37 21.50 L 20.61 21.39 L 20.83 21.27 L 21.03 21.15 L 21.21 21.03 L 21.37 20.90 L 21.51 20.78 L 21.63 20.65 L 21.73 20.52 L 21.80 20.39 L 21.86 20.26 L 21.89 20.13 L 21.90 20.00 L 21.89 19.87 L 21.86 19.74", QColor(0xe8, 0x20, 0x28), 1.30);
    part_face(p, "M 21.43 17.17 L 23.93 19.39 L 19.78 20.08 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_groove(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    band(p, "M 2.50 15.20 L 2.50 19.60 L 2.57 19.98 L 2.77 20.35 L 3.11 20.71 L 3.57 21.05 L 4.15 21.37 L 4.84 21.65 L 5.63 21.90 L 6.50 22.11 L 7.44 22.28 L 8.43 22.40 L 9.46 22.48 L 10.50 22.50 L 11.54 22.48 L 12.57 22.40 L 13.56 22.28 L 14.50 22.11 L 15.37 21.90 L 16.16 21.65 L 16.85 21.37 L 17.43 21.05 L 17.89 20.71 L 18.23 20.35 L 18.43 19.98 L 18.50 19.60 L 18.50 15.20 Z", QColor(0x00, 0x92, 0x9c), QColor(0x4f, 0xe6, 0xff), QColor(0x00, 0x70, 0x78));
    stroke(p, "M 2.50 15.20 L 2.50 19.60 L 2.57 19.98 L 2.77 20.35 L 3.11 20.71 L 3.57 21.05 L 4.15 21.37 L 4.84 21.65 L 5.63 21.90 L 6.50 22.11 L 7.44 22.28 L 8.43 22.40 L 9.46 22.48 L 10.50 22.50 L 11.54 22.48 L 12.57 22.40 L 13.56 22.28 L 14.50 22.11 L 15.37 21.90 L 16.16 21.65 L 16.85 21.37 L 17.43 21.05 L 17.89 20.71 L 18.23 20.35 L 18.43 19.98 L 18.50 19.60 L 18.50 15.20", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 18.50 15.20 L 18.23 15.95 L 17.43 16.65 L 16.16 17.25 L 14.50 17.71 L 12.57 18.00 L 10.50 18.10 L 8.43 18.00 L 6.50 17.71 L 4.84 17.25 L 3.57 16.65 L 2.77 15.95 L 2.50 15.20 L 2.77 14.45 L 3.57 13.75 L 4.84 13.15 L 6.50 12.69 L 8.43 12.40 L 10.50 12.30 L 12.57 12.40 L 14.50 12.69 L 16.16 13.15 L 17.43 13.75 L 18.23 14.45 L 18.50 15.20 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    band(p, "M 5.60 10.40 L 5.60 15.20 L 5.64 15.45 L 5.77 15.69 L 5.97 15.93 L 6.26 16.15 L 6.61 16.36 L 7.04 16.54 L 7.52 16.71 L 8.05 16.85 L 8.62 16.96 L 9.23 17.04 L 9.86 17.08 L 10.50 17.10 L 11.14 17.08 L 11.77 17.04 L 12.38 16.96 L 12.95 16.85 L 13.48 16.71 L 13.96 16.54 L 14.39 16.36 L 14.74 16.15 L 15.03 15.93 L 15.23 15.69 L 15.36 15.45 L 15.40 15.20 L 15.40 10.40 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xff, 0xef, 0x2e), QColor(0xb4, 0x8c, 0x00));
    stroke(p, "M 5.60 10.40 L 5.60 15.20 L 5.64 15.45 L 5.77 15.69 L 5.97 15.93 L 6.26 16.15 L 6.61 16.36 L 7.04 16.54 L 7.52 16.71 L 8.05 16.85 L 8.62 16.96 L 9.23 17.04 L 9.86 17.08 L 10.50 17.10 L 11.14 17.08 L 11.77 17.04 L 12.38 16.96 L 12.95 16.85 L 13.48 16.71 L 13.96 16.54 L 14.39 16.36 L 14.74 16.15 L 15.03 15.93 L 15.23 15.69 L 15.36 15.45 L 15.40 15.20 L 15.40 10.40", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 15.40 10.40 L 15.23 10.89 L 14.74 11.35 L 13.96 11.74 L 12.95 12.05 L 11.77 12.24 L 10.50 12.30 L 9.23 12.24 L 8.05 12.05 L 7.04 11.74 L 6.26 11.35 L 5.77 10.89 L 5.60 10.40 L 5.77 9.91 L 6.26 9.45 L 7.04 9.06 L 8.05 8.75 L 9.23 8.56 L 10.50 8.50 L 11.77 8.56 L 12.95 8.75 L 13.96 9.06 L 14.74 9.45 L 15.23 9.91 L 15.40 10.40 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    band(p, "M 2.50 5.20 L 2.50 10.00 L 2.57 10.38 L 2.77 10.75 L 3.11 11.11 L 3.57 11.45 L 4.15 11.77 L 4.84 12.05 L 5.63 12.30 L 6.50 12.51 L 7.44 12.68 L 8.43 12.80 L 9.46 12.88 L 10.50 12.90 L 11.54 12.88 L 12.57 12.80 L 13.56 12.68 L 14.50 12.51 L 15.37 12.30 L 16.16 12.05 L 16.85 11.77 L 17.43 11.45 L 17.89 11.11 L 18.23 10.75 L 18.43 10.38 L 18.50 10.00 L 18.50 5.20 Z", QColor(0x00, 0x92, 0x9c), QColor(0x4f, 0xe6, 0xff), QColor(0x00, 0x70, 0x78));
    stroke(p, "M 2.50 5.20 L 2.50 10.00 L 2.57 10.38 L 2.77 10.75 L 3.11 11.11 L 3.57 11.45 L 4.15 11.77 L 4.84 12.05 L 5.63 12.30 L 6.50 12.51 L 7.44 12.68 L 8.43 12.80 L 9.46 12.88 L 10.50 12.90 L 11.54 12.88 L 12.57 12.80 L 13.56 12.68 L 14.50 12.51 L 15.37 12.30 L 16.16 12.05 L 16.85 11.77 L 17.43 11.45 L 17.89 11.11 L 18.23 10.75 L 18.43 10.38 L 18.50 10.00 L 18.50 5.20", QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 18.50 5.20 L 18.23 5.95 L 17.43 6.65 L 16.16 7.25 L 14.50 7.71 L 12.57 8.00 L 10.50 8.10 L 8.43 8.00 L 6.50 7.71 L 4.84 7.25 L 3.57 6.65 L 2.77 5.95 L 2.50 5.20 L 2.77 4.45 L 3.57 3.75 L 4.84 3.15 L 6.50 2.69 L 8.43 2.40 L 10.50 2.30 L 12.57 2.40 L 14.50 2.69 L 16.16 3.15 L 17.43 3.75 L 18.23 4.45 L 18.50 5.20 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 10.50 0.60 L 10.50 23.40", QColor(0x10, 0x10, 0x6a), 0.80, Qt::DashLine);
    stroke(p, "M 15.95 15.78 L 16.34 15.71 L 16.73 15.64 L 17.11 15.56 L 17.48 15.48 L 17.84 15.39 L 18.19 15.30 L 18.52 15.20 L 18.84 15.10 L 19.15 15.00 L 19.45 14.89 L 19.73 14.78 L 20.00 14.66 L 20.26 14.55 L 20.49 14.43 L 20.72 14.30 L 20.93 14.18 L 21.12 14.05 L 21.29 13.92 L 21.45 13.79 L 21.59 13.65 L 21.72 13.52 L 21.83 13.38 L 21.91 13.24 L 21.99 13.10", QColor(0xa0, 0x10, 0x18), 2.40);
    stroke(p, "M 15.95 15.78 L 16.34 15.71 L 16.73 15.64 L 17.11 15.56 L 17.48 15.48 L 17.84 15.39 L 18.19 15.30 L 18.52 15.20 L 18.84 15.10 L 19.15 15.00 L 19.45 14.89 L 19.73 14.78 L 20.00 14.66 L 20.26 14.55 L 20.49 14.43 L 20.72 14.30 L 20.93 14.18 L 21.12 14.05 L 21.29 13.92 L 21.45 13.79 L 21.59 13.65 L 21.72 13.52 L 21.83 13.38 L 21.91 13.24 L 21.99 13.10", QColor(0xe8, 0x20, 0x28), 1.30);
    part_face(p, "M 23.30 10.85 L 23.80 14.16 L 20.17 12.04 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_rib(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 9.50 17.00 L 9.54 15.92 L 9.66 14.91 L 9.87 13.99 L 10.15 13.14 L 10.51 12.37 L 10.95 11.67 L 11.47 11.05 L 12.06 10.50 L 12.73 10.02 L 13.48 9.61 L 14.30 9.26 L 15.20 8.98 L 16.16 8.77 L 17.20 8.62 L 18.32 8.53 L 19.50 8.50 L 19.50 12.70 L 18.32 12.73 L 17.20 12.82 L 16.16 12.97 L 15.20 13.18 L 14.30 13.46 L 13.48 13.81 L 12.73 14.22 L 12.06 14.70 L 11.47 15.25 L 10.95 15.87 L 10.51 16.57 L 10.15 17.34 L 9.87 18.19 L 9.66 19.11 L 9.54 20.12 L 9.50 21.20 Z", QColor(0xb4, 0x8c, 0x00), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 19.50 2.50 L 19.50 8.50 L 19.50 12.70 L 19.50 6.70 Z", QColor(0xf5, 0xd0, 0x00), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 2.50 17.00 L 2.58 15.19 L 2.80 13.51 L 3.17 11.95 L 3.68 10.52 L 4.33 9.21 L 5.11 8.02 L 6.02 6.95 L 7.06 6.00 L 8.22 5.17 L 9.51 4.45 L 10.90 3.85 L 12.41 3.36 L 14.03 2.98 L 15.75 2.71 L 17.58 2.55 L 19.50 2.50 L 19.50 8.50 L 18.32 8.53 L 17.20 8.62 L 16.16 8.77 L 15.20 8.98 L 14.30 9.26 L 13.48 9.61 L 12.73 10.02 L 12.06 10.50 L 11.47 11.05 L 10.95 11.67 L 10.51 12.37 L 10.15 13.14 L 9.87 13.99 L 9.66 14.91 L 9.54 15.92 L 9.50 17.00 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 2.50 17.00 L 9.50 17.00 L 9.50 21.20 L 2.50 21.20 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 13.50 22.00 L 13.53 21.27 L 13.62 20.57 L 13.76 19.91 L 13.96 19.29 L 14.22 18.71 L 14.53 18.17 L 14.90 17.67 L 15.32 17.21 L 15.80 16.80 L 16.33 16.43 L 16.91 16.10 L 17.55 15.83 L 18.24 15.60 L 18.97 15.41 L 19.76 15.28 L 20.60 15.20", QColor(0xa0, 0x10, 0x18), 2.40);
    stroke(p, "M 13.50 22.00 L 13.53 21.27 L 13.62 20.57 L 13.76 19.91 L 13.96 19.29 L 14.22 18.71 L 14.53 18.17 L 14.90 17.67 L 15.32 17.21 L 15.80 16.80 L 16.33 16.43 L 16.91 16.10 L 17.55 15.83 L 18.24 15.60 L 18.97 15.41 L 19.76 15.28 L 20.60 15.20", QColor(0xe8, 0x20, 0x28), 1.30);
    part_face(p, "M 23.40 15.10 L 19.60 13.20 L 19.80 17.30 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_slot(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 3.45 13.07 L 4.56 12.47 L 5.64 11.95 L 6.70 11.52 L 7.73 11.18 L 8.75 10.92 L 9.74 10.75 L 10.72 10.65 L 11.69 10.64 L 12.65 10.69 L 13.60 10.83 L 14.55 11.03 L 15.50 11.31 L 16.46 11.65 L 17.41 12.06 L 18.38 12.54 L 19.35 13.07 L 14.70 15.76 L 14.27 15.52 L 13.84 15.32 L 13.42 15.15 L 13.01 15.00 L 12.61 14.89 L 12.20 14.82 L 11.80 14.77 L 11.40 14.75 L 11.00 14.77 L 10.60 14.82 L 10.19 14.89 L 9.79 15.00 L 9.38 15.15 L 8.96 15.32 L 8.53 15.52 L 8.10 15.76 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 3.45 9.04 L 4.56 8.43 L 5.64 7.92 L 6.70 7.49 L 7.73 7.15 L 8.75 6.89 L 9.74 6.72 L 10.72 6.62 L 11.69 6.60 L 12.65 6.66 L 13.60 6.80 L 14.55 7.00 L 15.50 7.28 L 16.46 7.62 L 17.41 8.03 L 18.38 8.50 L 19.35 9.04 L 19.35 13.07 L 18.38 12.54 L 17.41 12.06 L 16.46 11.65 L 15.50 11.31 L 14.55 11.03 L 13.60 10.83 L 12.65 10.69 L 11.69 10.64 L 10.72 10.65 L 9.74 10.75 L 8.75 10.92 L 7.73 11.18 L 6.70 11.52 L 5.64 11.95 L 4.56 12.47 L 3.45 13.07 Z", QColor(0xb4, 0x8c, 0x00), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 1.70 8.03 L 3.45 9.04 L 3.45 13.07 L 8.10 15.76 L 8.10 11.73 L 11.40 13.63 L 11.40 20.80 L 1.70 15.20 Z", QColor(0x00, 0x92, 0x9c), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 21.10 8.03 L 19.35 9.04 L 19.35 13.07 L 14.70 15.76 L 14.70 11.73 L 11.40 13.63 L 11.40 20.80 L 21.10 15.20 Z", QColor(0x00, 0x70, 0x78), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 11.40 2.43 L 21.10 8.03 L 19.35 9.04 L 18.38 8.50 L 17.41 8.03 L 16.46 7.62 L 15.50 7.28 L 14.55 7.00 L 13.60 6.80 L 12.65 6.66 L 11.69 6.60 L 10.72 6.62 L 9.74 6.72 L 8.75 6.89 L 7.73 7.15 L 6.70 7.49 L 5.64 7.92 L 4.56 8.43 L 3.45 9.04 L 1.70 8.03 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 8.10 11.73 L 8.53 11.49 L 8.96 11.29 L 9.38 11.11 L 9.79 10.97 L 10.19 10.86 L 10.60 10.78 L 11.00 10.74 L 11.40 10.72 L 11.80 10.74 L 12.20 10.78 L 12.61 10.86 L 13.01 10.97 L 13.42 11.11 L 13.84 11.29 L 14.27 11.49 L 14.70 11.73 L 11.40 13.63 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 20.40 8.60 L 23.40 5.20 L 21.60 5.20 L 21.60 1.40 L 19.20 1.40 L 19.20 5.20 L 17.40 5.20 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_fillet(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 21.10 8.24 L 16.64 10.82 L 16.64 19.78 L 21.10 17.20 Z", QColor(0x00, 0x70, 0x78), QColor(0x00, 0x70, 0x78), 0.15);
    part_face(p, "M 6.16 10.82 L 1.70 8.24 L 1.70 17.20 L 6.16 19.78 Z", QColor(0x00, 0x92, 0x9c), QColor(0x00, 0x92, 0x9c), 0.15);
    band(p, "M 16.64 10.82 L 16.02 11.14 L 15.34 11.41 L 14.61 11.65 L 13.85 11.83 L 13.05 11.96 L 12.23 12.04 L 11.40 12.07 L 10.57 12.04 L 9.75 11.96 L 8.95 11.83 L 8.19 11.65 L 7.46 11.41 L 6.78 11.14 L 6.16 10.82 L 6.16 19.78 L 6.78 20.10 L 7.46 20.37 L 8.19 20.61 L 8.95 20.79 L 9.75 20.92 L 10.57 21.00 L 11.40 21.03 L 12.23 21.00 L 13.05 20.92 L 13.85 20.79 L 14.61 20.61 L 15.34 20.37 L 16.02 20.10 L 16.64 19.78 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xff, 0xef, 0x2e), QColor(0xb4, 0x8c, 0x00));
    part_face(p, "M 11.40 2.64 L 21.10 8.24 L 16.64 10.82 L 16.02 11.14 L 15.34 11.41 L 14.61 11.65 L 13.85 11.83 L 13.05 11.96 L 12.23 12.04 L 11.40 12.07 L 10.57 12.04 L 9.75 11.96 L 8.95 11.83 L 8.19 11.65 L 7.46 11.41 L 6.78 11.14 L 6.16 10.82 L 1.70 8.24 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 17.20 L 6.16 19.78 L 6.78 20.10 L 7.46 20.37 L 8.19 20.61 L 8.95 20.79 L 9.75 20.92 L 10.57 21.00 L 11.40 21.03 L 12.23 21.00 L 13.05 20.92 L 13.85 20.79 L 14.61 20.61 L 15.34 20.37 L 16.02 20.10 L 16.64 19.78 L 21.10 17.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 8.24 L 1.70 17.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 21.10 8.24 L 21.10 17.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 16.64 10.82 L 16.64 19.78", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 6.16 10.82 L 6.16 19.78", QColor(0x10, 0x10, 0x6a), 0.80);
}

inline void part_chamfer(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 21.10 8.24 L 15.86 11.26 L 15.86 20.22 L 21.10 17.20 Z", QColor(0x00, 0x70, 0x78), QColor(0x00, 0x70, 0x78), 0.15);
    part_face(p, "M 6.94 11.26 L 1.70 8.24 L 1.70 17.20 L 6.94 20.22 Z", QColor(0x00, 0x92, 0x9c), QColor(0x00, 0x92, 0x9c), 0.15);
    part_face(p, "M 15.86 11.26 L 6.94 11.26 L 6.94 20.22 L 15.86 20.22 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 11.40 2.64 L 21.10 8.24 L 15.86 11.26 L 6.94 11.26 L 1.70 8.24 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 17.20 L 6.94 20.22 L 15.86 20.22 L 21.10 17.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 8.24 L 1.70 17.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 21.10 8.24 L 21.10 17.20", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 15.86 11.26 L 15.86 20.22", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 6.94 11.26 L 6.94 20.22", QColor(0x10, 0x10, 0x6a), 0.80);
}

inline void part_draft(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 6.74 8.24 L 11.40 10.93 L 11.40 22.80 L 1.70 17.20 Z", QColor(0xf5, 0xd0, 0x00), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 16.06 8.24 L 11.40 10.93 L 11.40 22.80 L 21.10 17.20 Z", QColor(0xb4, 0x8c, 0x00), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 11.40 5.55 L 16.06 8.24 L 11.40 10.93 L 6.74 8.24 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 22.80 L 11.40 13.84", QColor(0x10, 0x10, 0x6a), 0.90, Qt::DashLine);
    stroke(p, "M 1.70 17.20 L 1.70 8.24", QColor(0x10, 0x10, 0x6a), 0.90, Qt::DashLine);
    stroke(p, "M 21.55 11.72 L 21.48 11.34 L 21.41 10.97 L 21.33 10.60 L 21.25 10.25 L 21.16 9.90 L 21.06 9.56 L 20.96 9.23 L 20.85 8.92 L 20.73 8.61 L 20.61 8.31 L 20.49 8.03 L 20.36 7.75 L 20.22 7.50 L 20.08 7.25 L 19.93 7.02 L 19.78 6.80 L 19.63 6.60 L 19.47 6.41 L 19.31 6.24 L 19.15 6.08 L 18.98 5.94 L 18.82 5.81 L 18.65 5.70 L 18.47 5.61", QColor(0xa0, 0x10, 0x18), 2.40);
    stroke(p, "M 21.55 11.72 L 21.48 11.34 L 21.41 10.97 L 21.33 10.60 L 21.25 10.25 L 21.16 9.90 L 21.06 9.56 L 20.96 9.23 L 20.85 8.92 L 20.73 8.61 L 20.61 8.31 L 20.49 8.03 L 20.36 7.75 L 20.22 7.50 L 20.08 7.25 L 19.93 7.02 L 19.78 6.80 L 19.63 6.60 L 19.47 6.41 L 19.31 6.24 L 19.15 6.08 L 18.98 5.94 L 18.82 5.81 L 18.65 5.70 L 18.47 5.61", QColor(0xe8, 0x20, 0x28), 1.30);
    part_face(p, "M 16.23 4.29 L 19.54 3.80 L 17.41 7.42 Z", QColor(0xe8, 0x20, 0x28), QColor(0xa0, 0x10, 0x18), 0.70);
}

inline void part_shell(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    part_face(p, "M 21.10 8.49 L 11.40 14.09 L 11.40 22.60 L 21.10 17.00 Z", QColor(0x00, 0x70, 0x78), QColor(0x00, 0x70, 0x78), 0.15);
    part_face(p, "M 11.40 14.09 L 1.70 8.49 L 1.70 17.00 L 11.40 22.60 Z", QColor(0x00, 0x92, 0x9c), QColor(0x00, 0x92, 0x9c), 0.15);
    part_face(p, "M 11.40 2.89 L 21.10 8.49 L 11.40 14.09 L 1.70 8.49 Z", QColor(0x4f, 0xe6, 0xff), QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 17.00 L 11.40 22.60 L 21.10 17.00", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 1.70 8.49 L 1.70 17.00", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 21.10 8.49 L 21.10 17.00", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 14.09 L 11.40 22.60", QColor(0x10, 0x10, 0x6a), 0.80);
    p.save();
    p.setClipPath(path("M 11.40 3.90 L 19.35 8.49 L 11.40 13.08 L 3.45 8.49 Z"), Qt::IntersectClip);
    part_face(p, "M 11.40 3.90 L 19.35 8.49 L 11.40 13.08 L 3.45 8.49 Z", QColor(0xf5, 0xd0, 0x00), QColor(), 0.00);
    part_face(p, "M 11.40 11.51 L 19.35 16.10 L 11.40 20.70 L 3.45 16.10 Z", QColor(0xff, 0xef, 0x2e), QColor(0x10, 0x10, 0x6a), 0.80);
    part_face(p, "M 3.45 8.49 L 11.40 3.90 L 11.40 11.51 L 3.45 16.10 Z", QColor(0xf5, 0xd0, 0x00), QColor(0xf5, 0xd0, 0x00), 0.15);
    part_face(p, "M 11.40 3.90 L 19.35 8.49 L 19.35 16.10 L 11.40 11.51 Z", QColor(0xb4, 0x8c, 0x00), QColor(0xb4, 0x8c, 0x00), 0.15);
    stroke(p, "M 3.45 16.10 L 11.40 11.51 L 19.35 16.10", QColor(0x10, 0x10, 0x6a), 0.80);
    stroke(p, "M 11.40 3.90 L 11.40 11.51", QColor(0x10, 0x10, 0x6a), 0.80);
    p.restore();
    stroke(p, "M 11.40 3.90 L 19.35 8.49 L 11.40 13.08 L 3.45 8.49 Z", QColor(0x10, 0x10, 0x6a), 0.80);
}

} // namespace cadcat::sharp
