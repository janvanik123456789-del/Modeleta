// SPDX-License-Identifier: MIT
#include "NgIcons.hpp"
#include "NgIconsSharp.hpp"

#include <QColor>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QRadialGradient>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QScreen>

#include <cmath>
#include <functional>

namespace cadcat {

namespace {

const QColor kInk(38, 44, 60);          // outlines
const QColor kPaper(246, 246, 240);     // sheets
const QColor kBlue(46, 112, 196);
const QColor kLightBlue(150, 196, 238);
const QColor kYellow(244, 196, 64);
const QColor kRed(200, 64, 52);
const QColor kGreen(70, 150, 84);
const QColor kGrey(150, 156, 168);

using Draw = std::function<void(QPainter &)>;

void line_pen(QPainter &p, const QColor &color = kInk, double width = 1.4) {
    p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
}

// A sheet behind a drawing tool: paper with its upper right corner folded.
void sheet_back(QPainter &p) {
    p.setPen(QPen(kGrey, 0.8));
    p.setBrush(kPaper);
    p.drawPolygon(QPolygonF() << QPointF(2, 2) << QPointF(17, 2) << QPointF(22, 7) << QPointF(22, 22) << QPointF(2, 22));
    p.drawPolyline(QPolygonF() << QPointF(17, 2) << QPointF(17, 7) << QPointF(22, 7));
}

// A click a drawing tool takes: a small blue dot.
void click_dot(QPainter &p, const QPointF &at) {
    p.setPen(Qt::NoPen);
    p.setBrush(kBlue);
    p.drawEllipse(at, 1.8, 1.8);
}

void fill(QPainter &p, const QColor &color) {
    p.setPen(QPen(kInk, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(color);
}

// The look of the classic sketcher icons: a dark blue line with a cyan core, blue control points, cream and teal accents.
const QColor kCatNavy(26, 26, 110);
const QColor kCatCyan(80, 224, 250);
const QColor kCatDot(24, 24, 224);
const QColor kCatCream(255, 255, 160);
const QColor kCatTeal(0, 150, 164);
const QColor kCatRed(190, 24, 32);

// A stroke drawn as a tube: the navy edge, the cyan core on it.
void tube(QPainter &p, const QPainterPath &path, double edge = 3.4, double core = 1.3) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(kCatNavy, edge, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(QPen(kCatCyan, core, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
}

// A control point: a blue disc with a thin navy ring.
void classic_dot(QPainter &p, const QPointF &at, double radius = 2.0) {
    p.setPen(QPen(kCatNavy, 0.9));
    p.setBrush(kCatDot);
    p.drawEllipse(at, radius, radius);
}

QPointF on_circle(double angle_degrees, double radius = 8.0, const QPointF &centre = QPointF(12, 12)) {
    const double a = angle_degrees * 3.14159265358979 / 180.0;
    return QPointF(centre.x() + radius * std::cos(a), centre.y() - radius * std::sin(a));
}


// A little patch of surface (the Surface icons' body): a wavy sheet in the classic blue.
void surface_patch(QPainter &p, double x, double y, double w, double h, const QColor &color = QColor(120, 170, 236)) {
    QPainterPath path;
    path.moveTo(x, y + h * 0.3);
    path.cubicTo(x + w * 0.3, y - h * 0.1, x + w * 0.6, y + h * 0.5, x + w, y + h * 0.1);
    path.lineTo(x + w, y + h * 0.8);
    path.cubicTo(x + w * 0.6, y + h * 1.2, x + w * 0.3, y + h * 0.5, x, y + h);
    path.closeSubpath();
    p.setPen(QPen(kCatNavy, 1.1));
    p.setBrush(color);
    p.drawPath(path);
}

void small_arrow(QPainter &p, const QPointF &from, const QPointF &to, const QColor &color = QColor(214, 120, 24)) {
    p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(from, to);
    const double dx = to.x() - from.x();
    const double dy = to.y() - from.y();
    const double length = std::max(1e-9, std::hypot(dx, dy));
    const QPointF u(dx / length, dy / length);
    const QPointF n(-u.y(), u.x());
    p.setBrush(color);
    p.drawPolygon(QPolygonF() << to << QPointF(to - u * 4.5 + n * 2.6) << QPointF(to - u * 4.5 - n * 2.6));
}

// A sketch constraint's sign, as MitCad draws it over the sketch (app/sketch/SketchOverlay.cpp), on the 24 grid.
void constraint_sign(QPainter &p, const char *type) {
    line_pen(p, kInk, 1.8);
    const QString t = QLatin1String(type);
    const auto L = [&](double x1, double y1, double x2, double y2) {
        p.drawLine(QPointF(12 + x1 * 8, 12 + y1 * 8), QPointF(12 + x2 * 8, 12 + y2 * 8));
    };
    if (t == QLatin1String("horizontal")) {
        L(-1, 0, 1, 0);
    } else if (t == QLatin1String("vertical")) {
        L(0, -1, 0, 1);
    } else if (t == QLatin1String("parallel")) {
        L(-0.9, 0.8, -0.1, -0.8);
        L(0.1, 0.8, 0.9, -0.8);
    } else if (t == QLatin1String("perpendicular")) {
        L(-1, 0.9, 1, 0.9);
        L(0, 0.9, 0, -1);
    } else if (t == QLatin1String("coincident")) {
        p.setBrush(kInk);
        p.drawEllipse(QPointF(12, 12), 3.6, 3.6);
    } else if (t == QLatin1String("tangent")) {
        p.drawEllipse(QPointF(12, 14), 4.8, 4.8);
        L(-1, -0.35, 1, -0.35);
    } else if (t == QLatin1String("equal")) {
        L(-0.9, -0.35, 0.9, -0.35);
        L(-0.9, 0.35, 0.9, 0.35);
    } else if (t == QLatin1String("concentric")) {
        p.drawEllipse(QPointF(12, 12), 8, 8);
        p.drawEllipse(QPointF(12, 12), 3.6, 3.6);
    } else if (t == QLatin1String("midpoint")) {
        p.drawPolygon(QPolygonF() << QPointF(12, 4) << QPointF(20, 18.4) << QPointF(4, 18.4));
    } else if (t == QLatin1String("collinear")) {
        L(-1, 0.6, 1, -0.6);
        p.setBrush(kInk);
        p.drawEllipse(QPointF(8, 14.4), 1.6, 1.6);
        p.drawEllipse(QPointF(16, 9.6), 1.6, 1.6);
    } else if (t == QLatin1String("symmetric")) {
        L(-1, -1, -0.4, 0);
        L(-0.4, 0, -1, 1);
        L(1, -1, 0.4, 0);
        L(0.4, 0, 1, 1);
    } else if (t == QLatin1String("fix")) {
        p.drawRect(QRectF(6, 11.6, 12, 8.4));
        p.drawArc(QRectF(8.4, 5.2, 7.2, 11.2), 0, 180 * 16);
    }
}

// A sheet of paper with a folded corner.
void sheet(QPainter &p, QRectF r) {
    QPolygonF poly;
    poly << r.topLeft() << QPointF(r.right() - 5, r.top()) << QPointF(r.right(), r.top() + 5)
         << r.bottomRight() << r.bottomLeft();
    fill(p, kPaper);
    p.drawPolygon(poly);
    line_pen(p);
    p.drawLine(QPointF(r.right() - 5, r.top()), QPointF(r.right() - 5, r.top() + 5));
    p.drawLine(QPointF(r.right() - 5, r.top() + 5), QPointF(r.right(), r.top() + 5));
}

// The 3D block the view icons stand on: a cube seen from a corner.
void cube(QPainter &p, QPointF c, double s, const QColor &top, const QColor &left, const QColor &right) {
    const QPointF t(c.x(), c.y() - s), tl(c.x() - s * 0.87, c.y() - s * 0.5),
        tr(c.x() + s * 0.87, c.y() - s * 0.5), m(c.x(), c.y()), bl(c.x() - s * 0.87, c.y() + s * 0.5),
        br(c.x() + s * 0.87, c.y() + s * 0.5), b(c.x(), c.y() + s);
    fill(p, top);
    p.drawPolygon(QPolygonF() << t << tr << m << tl);
    fill(p, left);
    p.drawPolygon(QPolygonF() << tl << m << b << bl);
    fill(p, right);
    p.drawPolygon(QPolygonF() << m << tr << br << b);
}

void magnifier(QPainter &p, const QString &sign) {
    fill(p, kLightBlue);
    p.drawEllipse(QPointF(10, 10), 6.5, 6.5);
    p.setPen(QPen(kInk, 2.6, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(15, 15), QPointF(21, 21));
    line_pen(p, kInk, 1.6);
    p.drawLine(QPointF(7, 10), QPointF(13, 10));
    if (sign == QLatin1String("+")) {
        p.drawLine(QPointF(10, 7), QPointF(10, 13));
    }
}

void arrow_head(QPainter &p, QPointF tip, QPointF back1, QPointF back2, const QColor &color) {
    fill(p, color);
    p.drawPolygon(QPolygonF() << tip << back1 << back2);
}

// A plane seen at an angle: a parallelogram in the colour of its axis.
void plane_icon(QPainter &p, const QColor &color) {
    fill(p, color);
    p.drawPolygon(QPolygonF() << QPointF(2.5, 17) << QPointF(8.5, 6) << QPointF(21.5, 6)
                              << QPointF(15.5, 17));
}

const QHash<QString, Draw> &drawings() {
    static const QHash<QString, Draw> table = {
        {"new", [](QPainter &p) { sheet(p, QRectF(5, 2.5, 14, 19)); }},
        {"open", [](QPainter &p) {
             fill(p, kYellow);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 6) << QPointF(9, 6) << QPointF(11, 8.5)
                                       << QPointF(20, 8.5) << QPointF(20, 19) << QPointF(2.5, 19));
             fill(p, QColor(252, 222, 120));
             p.drawPolygon(QPolygonF() << QPointF(5, 11.5) << QPointF(22.5, 11.5)
                                       << QPointF(19.5, 19) << QPointF(2.5, 19));
         }},
        {"save", [](QPainter &p) {
             fill(p, kBlue);
             p.drawRoundedRect(QRectF(3.5, 3.5, 17, 17), 1.8, 1.8);
             fill(p, kPaper);
             p.drawRect(QRectF(7, 3.5, 10, 6.5));
             fill(p, QColor(70, 78, 98));
             p.drawRect(QRectF(7, 13.5, 10, 7));
             line_pen(p, kInk, 1.2);
             p.drawLine(QPointF(14.5, 5), QPointF(14.5, 8.5));
         }},
        {"print", [](QPainter &p) {
             fill(p, kPaper);
             p.drawRect(QRectF(7, 3, 10, 6));
             fill(p, kGrey);
             p.drawRoundedRect(QRectF(3, 9, 18, 8), 2, 2);
             fill(p, kPaper);
             p.drawRect(QRectF(7, 14, 10, 7));
             line_pen(p, kInk, 1.0);
             p.drawLine(QPointF(9, 17), QPointF(15, 17));
             p.drawLine(QPointF(9, 19), QPointF(15, 19));
         }},
        {"cut", [](QPainter &p) {
             line_pen(p, kInk, 1.5);
             p.drawLine(QPointF(8, 3), QPointF(15, 15));
             p.drawLine(QPointF(16, 3), QPointF(9, 15));
             fill(p, kRed);
             p.drawEllipse(QPointF(8, 18), 3.2, 3.2);
             p.drawEllipse(QPointF(16, 18), 3.2, 3.2);
         }},
        {"copy", [](QPainter &p) {
             sheet(p, QRectF(3.5, 2.5, 12, 15));
             sheet(p, QRectF(9.5, 7.5, 12, 15));
         }},
        {"paste", [](QPainter &p) {
             fill(p, QColor(196, 148, 84));
             p.drawRoundedRect(QRectF(3.5, 4.5, 15, 17), 1.8, 1.8);
             fill(p, kGrey);
             p.drawRect(QRectF(7.5, 2.5, 7, 4));
             sheet(p, QRectF(10.5, 9.5, 11, 13));
         }},
        {"undo", [](QPainter &p) {
             line_pen(p, kBlue, 2.6);
             QPainterPath path;
             path.moveTo(7, 9);
             path.cubicTo(15, 5, 21, 10, 19, 17);
             p.drawPath(path);
             arrow_head(p, QPointF(3.5, 9.5), QPointF(10, 3.5), QPointF(10, 14.5), kBlue);
         }},
        {"redo", [](QPainter &p) {
             line_pen(p, kBlue, 2.6);
             QPainterPath path;
             path.moveTo(17, 9);
             path.cubicTo(9, 5, 3, 10, 5, 17);
             p.drawPath(path);
             arrow_head(p, QPointF(20.5, 9.5), QPointF(14, 3.5), QPointF(14, 14.5), kBlue);
         }},
        {"help", [](QPainter &p) {
             QFont font = p.font();
             font.setBold(true);
             font.setPixelSize(20);
             p.setFont(font);
             p.setPen(kInk);
             p.drawText(QRectF(0, 0, 24, 24), Qt::AlignCenter, QStringLiteral("?"));
         }},
        {"examine", [](QPainter &p) {
             // the aircraft of the classic Fly: a plain arrowhead over a horizon
             fill(p, kBlue);
             p.drawPolygon(QPolygonF() << QPointF(21, 4) << QPointF(5, 11) << QPointF(11, 13)
                                       << QPointF(13, 20));
             line_pen(p, kGrey, 1.2);
             p.drawLine(QPointF(2, 21), QPointF(10, 21));
         }},
        {"fit", [](QPainter &p) {
             fill(p, kYellow);
             p.drawRoundedRect(QRectF(2.5, 2.5, 19, 19), 2.2, 2.2);
             line_pen(p, kInk, 1.4);
             p.drawLine(QPointF(12, 5.5), QPointF(12, 18.5));
             p.drawLine(QPointF(5.5, 12), QPointF(18.5, 12));
             arrow_head(p, QPointF(12, 4), QPointF(10, 7), QPointF(14, 7), kInk);
             arrow_head(p, QPointF(12, 20), QPointF(10, 17), QPointF(14, 17), kInk);
             arrow_head(p, QPointF(4, 12), QPointF(7, 10), QPointF(7, 14), kInk);
             arrow_head(p, QPointF(20, 12), QPointF(17, 10), QPointF(17, 14), kInk);
         }},
        {"pan", [](QPainter &p) {
             line_pen(p, kInk, 1.4);
             p.drawLine(QPointF(12, 4), QPointF(12, 20));
             p.drawLine(QPointF(4, 12), QPointF(20, 12));
             arrow_head(p, QPointF(12, 2.5), QPointF(9, 6.5), QPointF(15, 6.5), kBlue);
             arrow_head(p, QPointF(12, 21.5), QPointF(9, 17.5), QPointF(15, 17.5), kBlue);
             arrow_head(p, QPointF(2.5, 12), QPointF(6.5, 9), QPointF(6.5, 15), kBlue);
             arrow_head(p, QPointF(21.5, 12), QPointF(17.5, 9), QPointF(17.5, 15), kBlue);
         }},
        {"rotate", [](QPainter &p) {
             line_pen(p, kBlue, 2.4);
             p.drawArc(QRectF(4, 5, 16, 14), 40 * 16, 260 * 16);
             arrow_head(p, QPointF(19.5, 5), QPointF(13.5, 4), QPointF(18, 10.5), kBlue);
             fill(p, kYellow);
             p.drawEllipse(QPointF(12, 12), 2.6, 2.6);
         }},
        {"zoom_in", [](QPainter &p) { magnifier(p, QStringLiteral("+")); }},
        {"zoom_out", [](QPainter &p) { magnifier(p, QStringLiteral("-")); }},
        {"normal", [](QPainter &p) {
             fill(p, kLightBlue);
             p.drawRect(QRectF(3.5, 3.5, 17, 17));
             line_pen(p, kInk, 1.2);
             p.drawLine(QPointF(12, 3.5), QPointF(12, 20.5));
             p.drawLine(QPointF(3.5, 12), QPointF(20.5, 12));
             fill(p, kBlue);
             p.drawEllipse(QPointF(12, 12), 2.4, 2.4);
         }},
        {"multiview", [](QPainter &p) {
             fill(p, kLightBlue);
             p.drawRect(QRectF(3, 3, 8.5, 8.5));
             p.drawRect(QRectF(12.5, 3, 8.5, 8.5));
             p.drawRect(QRectF(3, 12.5, 8.5, 8.5));
             fill(p, kBlue);
             p.drawRect(QRectF(12.5, 12.5, 8.5, 8.5));
         }},
        {"iso", [](QPainter &p) { cube(p, QPointF(12, 12), 8.5, kLightBlue, kBlue, QColor(96, 148, 220)); }},
        {"viewmode", [](QPainter &p) {
             // a cylinder: the shading styles' stand-in
             fill(p, kYellow);
             p.drawRect(QRectF(5.5, 6, 13, 12));
             p.drawEllipse(QRectF(5.5, 3, 13, 6));
             fill(p, QColor(252, 222, 120));
             p.drawEllipse(QRectF(5.5, 3, 13, 6));
             p.drawArc(QRectF(5.5, 15, 13, 6), 180 * 16, 180 * 16);
         }},
        {"hide", [](QPainter &p) {
             fill(p, kPaper);
             p.drawEllipse(QRectF(2.5, 6.5, 19, 11));
             fill(p, kBlue);
             p.drawEllipse(QPointF(12, 12), 3.4, 3.4);
         }},
        {"swap", [](QPainter &p) {
             cube(p, QPointF(8, 9), 5.5, kLightBlue, kBlue, QColor(96, 148, 220));
             line_pen(p, kInk, 1.2);
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kGrey, 1.4, Qt::DashLine));
             p.drawRect(QRectF(11, 12, 10, 9));
         }},
        // ---- the specification tree's icons (keys of NgTreeNode::icon) ----
        {"part", [](QPainter &p) {
             // The classic part: a yellow gear
             fill(p, kYellow);
             for (int tooth = 0; tooth < 8; ++tooth) {
                 p.save();
                 p.translate(12, 12);
                 p.rotate(tooth * 45.0);
                 p.drawRect(QRectF(-2, -10.5, 4, 5));
                 p.restore();
             }
             p.drawEllipse(QPointF(12, 12), 7.2, 7.2);
             fill(p, QColor(60, 70, 90));
             p.drawEllipse(QPointF(12, 12), 2.8, 2.8);
         }},
        {"product", [](QPainter &p) {
             cube(p, QPointF(8, 9), 5.8, kLightBlue, kBlue, QColor(96, 148, 220));
             cube(p, QPointF(16, 15), 5.8, QColor(250, 214, 110), QColor(236, 176, 60), QColor(214, 150, 40));
         }},
        {"plane", sharp::plane},
        {"gs_circle", sharp::circle},
        {"gs_spline", sharp::spline},
        {"gs_corner", sharp::corner},
        {"gs_heal", sharp::healing},
        {"gs_extract", sharp::extract},
        {"gs_edge_fillet", sharp::edge_fillet},
        {"gs_var_fillet", sharp::variable_fillet},
        {"gs_translate", sharp::translate},
        {"gs_rotate", sharp::rotate},
        {"gs_symmetry", sharp::symmetry},
        {"gs_scaling", sharp::scaling},
        {"gs_affinity", sharp::affinity},
        {"gs_connect", sharp::connect_curve},
        {"gs_conic", sharp::conic},
        {"gs_helix", sharp::helix},
        {"gs_spiral", sharp::spiral},
        {"gs_spine", sharp::spine},
        {"gs_curve_smooth", sharp::curve_smooth},
        {"gs_untrim", sharp::untrim},
        {"gs_trim", sharp::trim},
        {"plane_xy", [](QPainter &p) { plane_icon(p, QColor(70, 130, 235)); }},   // normal Z: blue
        {"plane_yz", [](QPainter &p) { plane_icon(p, QColor(225, 70, 60)); }},    // normal X: red
        {"plane_zx", [](QPainter &p) { plane_icon(p, QColor(70, 175, 85)); }},    // normal Y: green
        {"body", [](QPainter &p) { cube(p, QPointF(12, 12), 8.5, QColor(150, 214, 150), kGreen, QColor(46, 112, 62)); }},
        {"update", [](QPainter &p) {   // the classic Update: two arrows chasing each other round a circle
             QPen pen(QColor(70, 96, 140), 2.2, Qt::SolidLine, Qt::RoundCap);
             p.setPen(pen);
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(4.5, 4.5, 15, 15), 30 * 16, 120 * 16);
             p.drawArc(QRectF(4.5, 4.5, 15, 15), 210 * 16, 120 * 16);
             p.setPen(Qt::NoPen);
             p.setBrush(QColor(70, 96, 140));
             p.drawPolygon(QPolygonF() << QPointF(5.2, 8.2) << QPointF(5.4, 14) << QPointF(10, 11));
             p.drawPolygon(QPolygonF() << QPointF(18.8, 15.8) << QPointF(18.6, 10) << QPointF(14, 13));
         }},
        {"measure_between", [](QPainter &p) {   // the classic Measure Between: a double arrow between two marks, orange
             const QColor orange(236, 124, 36);
             QPen pen(orange, 2.0, Qt::SolidLine, Qt::RoundCap);
             p.setPen(pen);
             p.drawLine(QPointF(4, 6), QPointF(4, 18));
             p.drawLine(QPointF(20, 6), QPointF(20, 18));
             p.drawLine(QPointF(5, 12), QPointF(19, 12));
             p.setPen(Qt::NoPen);
             p.setBrush(orange);
             p.drawPolygon(QPolygonF() << QPointF(4.5, 12) << QPointF(9, 9) << QPointF(9, 15));
             p.drawPolygon(QPolygonF() << QPointF(19.5, 12) << QPointF(15, 9) << QPointF(15, 15));
         }},
        {"measure_item", [](QPainter &p) {   // Measure Item: a caliper
             const QColor grey(90, 96, 120), orange(236, 124, 36);
             p.setPen(QPen(grey, 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(4, 5), QPointF(4, 20));
             p.drawLine(QPointF(4, 5), QPointF(20, 5));
             p.drawLine(QPointF(10, 5), QPointF(10, 12));
             p.drawLine(QPointF(17, 5), QPointF(17, 12));
             p.setPen(QPen(orange, 1.8, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(4, 17), QPointF(17, 17));
             p.drawLine(QPointF(4, 15), QPointF(4, 19));
             p.drawLine(QPointF(17, 15), QPointF(17, 19));
         }},
        {"gs_check", [](QPainter &p) {   // Check Geometry: a surface with a hole under a glass
             const QColor grey(90, 96, 120), orange(236, 124, 36);
             p.setPen(QPen(grey, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.setBrush(QColor(214, 220, 236));
             p.drawPolygon(QPolygonF() << QPointF(3, 7) << QPointF(14, 4) << QPointF(16, 15) << QPointF(5, 18));
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(orange, 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawEllipse(QPointF(14, 13), 5.0, 5.0);
             p.drawLine(QPointF(18, 17), QPointF(21, 20));
         }},
        {"measure_inertia", [](QPainter &p) {   // Measure Inertia: a weight
             const QColor orange(236, 124, 36), grey(90, 96, 120);
             p.setPen(QPen(grey, 2.0, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(QColor(214, 220, 236));
             p.drawPolygon(QPolygonF() << QPointF(7, 9) << QPointF(17, 9) << QPointF(20, 20) << QPointF(4, 20));
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(orange, 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawArc(QRectF(8.5, 3.5, 7, 7), 0, 180 * 16);
             p.drawLine(QPointF(8.5, 7), QPointF(8.5, 9));
             p.drawLine(QPointF(15.5, 7), QPointF(15.5, 9));
         }},
        {"measure_chain", [](QPainter &p) {   // Chain: two measures end to end
             const QColor orange(236, 124, 36);
             p.setPen(QPen(orange, 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(3, 15), QPointF(10, 8));
             p.drawLine(QPointF(10, 8), QPointF(21, 16));
             p.setPen(Qt::NoPen);
             p.setBrush(orange);
             for (const QPointF at : {QPointF(3, 15), QPointF(10, 8), QPointF(21, 16)}) {
                 p.drawEllipse(at, 2.4, 2.4);
             }
         }},
        {"measure_fan", [](QPainter &p) {   // Fan: one start, several ends
             const QColor orange(236, 124, 36);
             p.setPen(QPen(orange, 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(4, 12), QPointF(20, 5));
             p.drawLine(QPointF(4, 12), QPointF(21, 12));
             p.drawLine(QPointF(4, 12), QPointF(20, 19));
             p.setPen(Qt::NoPen);
             p.setBrush(orange);
             for (const QPointF at : {QPointF(4, 12), QPointF(20, 5), QPointF(21, 12), QPointF(20, 19)}) {
                 p.drawEllipse(at, 2.2, 2.2);
             }
         }},
        {"solid", [](QPainter &p) {   // the grey block the pasted-solid icons wear a sign on
             cube(p, QPointF(12, 13), 8, QColor(200, 200, 204), QColor(150, 150, 156), QColor(110, 110, 118));
         }},
        {"solid_dead", [](QPainter &p) {   // a ready solid (imported, or pasted without a link): grey; its padlock is the sign toolbar_icon adds
             cube(p, QPointF(12, 12), 9, QColor(200, 200, 204), QColor(150, 150, 156), QColor(110, 110, 118));
         }},
        {"solid_link", [](QPainter &p) {   // a pasted solid that follows its source: grey; its padlock is the sign toolbar_icon adds
             cube(p, QPointF(12, 12), 9, QColor(200, 200, 204), QColor(150, 150, 156), QColor(110, 110, 118));
         }},
        {"pad", sharp::part_pad},
        {"pocket", sharp::part_pocket},
        {"sketch", sharp::part_sketch},
        {"body_new", sharp::part_body},
        {"hole", sharp::part_hole},
        {"shaft", sharp::part_shaft},
        {"groove", sharp::part_groove},
        {"rib", sharp::part_rib},
        {"slot", sharp::part_slot},
        {"fillet", sharp::part_fillet},
        {"chamfer", sharp::part_chamfer},
        {"draft", sharp::part_draft},
        {"shell", sharp::part_shell},
        {"add", [](QPainter &p) {
             cube(p, QPointF(10, 13), 6.5, QColor(250, 214, 110), QColor(236, 176, 60), QColor(214, 150, 40));
             line_pen(p, kGreen, 2.4);
             p.drawLine(QPointF(17, 5), QPointF(23, 5));
             p.drawLine(QPointF(20, 2), QPointF(20, 8));
         }},
        {"remove", [](QPainter &p) {
             cube(p, QPointF(10, 13), 6.5, QColor(250, 214, 110), QColor(236, 176, 60), QColor(214, 150, 40));
             line_pen(p, kRed, 2.4);
             p.drawLine(QPointF(17, 5), QPointF(23, 5));
         }},
        {"intersect", [](QPainter &p) {
             fill(p, QColor(150, 196, 238, 170));
             p.drawEllipse(QPointF(9, 12), 7, 7);
             p.drawEllipse(QPointF(15, 12), 7, 7);
             p.setPen(Qt::NoPen);
             p.setBrush(kBlue);
             QPainterPath a, b;
             a.addEllipse(QPointF(9, 12), 7, 7);
             b.addEllipse(QPointF(15, 12), 7, 7);
             p.drawPath(a.intersected(b));
         }},
        {"mirror", [](QPainter &p) {
             fill(p, QColor(236, 176, 60));
             p.drawPolygon(QPolygonF() << QPointF(2.5, 19) << QPointF(9.5, 19) << QPointF(9.5, 5));
             fill(p, QColor(250, 214, 110));
             p.drawPolygon(QPolygonF() << QPointF(21.5, 19) << QPointF(14.5, 19) << QPointF(14.5, 5));
             p.setPen(QPen(kBlue, 1.6, Qt::DashLine));
             p.drawLine(QPointF(12, 2), QPointF(12, 22));
         }},
        {"pattern", [](QPainter &p) {
             fill(p, QColor(236, 176, 60));
             p.drawRect(QRectF(2.5, 8, 5.5, 8));
             p.drawRect(QRectF(9.5, 8, 5.5, 8));
             p.drawRect(QRectF(16.5, 8, 5.5, 8));
         }},
        {"loft", [](QPainter &p) {
             fill(p, QColor(236, 176, 60));
             p.drawPolygon(QPolygonF() << QPointF(3, 20) << QPointF(21, 20) << QPointF(16, 4) << QPointF(8, 4));
             fill(p, QColor(250, 214, 110));
             p.drawRect(QRectF(8, 3.5, 8, 3));
         }},
        {"axis_system", [](QPainter &p) {
             p.setPen(QPen(kRed, 1.8, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(6, 18), QPointF(21, 18));
             p.setPen(QPen(kGreen, 1.8, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(6, 18), QPointF(14, 8));
             p.setPen(QPen(kBlue, 1.8, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(6, 18), QPointF(6, 3));
         }},
        {"line", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(3.5, 20.5);
             path.lineTo(20.5, 3.5);
             tube(p, path);
         }},
        {"sk_axis", [](QPainter &p) {
             // The classic Axis: a long dash-dot line
             QPen pen(kCatNavy, 1.6, Qt::SolidLine, Qt::FlatCap);
             pen.setDashPattern({5.0, 1.8, 1.0, 1.8});
             p.setPen(pen);
             p.drawLine(QPointF(12, 2.5), QPointF(12, 21.5));
         }},
        {"point", [](QPainter &p) {
             p.setPen(QPen(kCatCyan, 1.2));
             p.setBrush(kCatNavy);
             p.drawRect(QRectF(8.8, 8.8, 6.4, 6.4));
         }},
        {"axis_folder", [](QPainter &p) {
             fill(p, kYellow);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 5) << QPointF(9, 5) << QPointF(11, 7.5)
                                       << QPointF(21, 7.5) << QPointF(21, 20) << QPointF(2.5, 20));
             p.setPen(QPen(kRed, 1.6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(7, 17), QPointF(17, 17));
             p.setPen(QPen(kBlue, 1.6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(7, 17), QPointF(7, 10));
         }},
        {"constraints", [](QPainter &p) {
             fill(p, kYellow);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 5) << QPointF(9, 5) << QPointF(11, 7.5)
                                       << QPointF(21, 7.5) << QPointF(21, 20) << QPointF(2.5, 20));
             line_pen(p, kInk, 1.6);
             p.drawEllipse(QRectF(6, 11, 6, 6));
             p.drawEllipse(QRectF(11, 11, 6, 6));
         }},
        {"constraint", [](QPainter &p) {
             line_pen(p, kBlue, 2.2);
             p.drawEllipse(QRectF(3, 8, 10, 8));
             p.drawEllipse(QRectF(11, 8, 10, 8));
         }},
        {"sk_horizontal", [](QPainter &p) { constraint_sign(p, "horizontal"); }},
        {"sk_vertical", [](QPainter &p) { constraint_sign(p, "vertical"); }},
        {"sk_parallel", [](QPainter &p) { constraint_sign(p, "parallel"); }},
        {"sk_perpendicular", [](QPainter &p) { constraint_sign(p, "perpendicular"); }},
        {"sk_coincident", [](QPainter &p) { constraint_sign(p, "coincident"); }},
        {"sk_tangent", [](QPainter &p) { constraint_sign(p, "tangent"); }},
        {"sk_equal", [](QPainter &p) { constraint_sign(p, "equal"); }},
        {"sk_concentric", [](QPainter &p) { constraint_sign(p, "concentric"); }},
        {"sk_midpoint", [](QPainter &p) { constraint_sign(p, "midpoint"); }},
        {"sk_collinear", [](QPainter &p) { constraint_sign(p, "collinear"); }},
        {"sk_symmetric", [](QPainter &p) { constraint_sign(p, "symmetric"); }},
        {"sk_fix", [](QPainter &p) { constraint_sign(p, "fix"); }},
        {"constraint_coincidence", [](QPainter &p) {
             plane_icon(p, QColor(252, 222, 90));
             p.save();
             p.translate(2, 4);
             plane_icon(p, QColor(150, 196, 238));
             p.restore();
         }},
        {"constraint_angle", [](QPainter &p) {
             line_pen(p, kInk, 1.8);
             p.drawLine(QPointF(4, 20), QPointF(21, 20));
             p.drawLine(QPointF(4, 20), QPointF(17, 5));
             line_pen(p, kBlue, 1.6);
             p.drawArc(QRectF(-2, 14, 12, 12), 0, 50 * 16);
         }},
        {"constraint_fix", [](QPainter &p) {
             fill(p, QColor(252, 222, 90));
             p.drawRect(QRectF(5.5, 10.5, 13, 9));
             line_pen(p, kInk, 1.6);
             p.drawArc(QRectF(8, 3.5, 8, 10), 0, 180 * 16);
         }},
        {"constraint_contact", [](QPainter &p) {
             fill(p, QColor(252, 222, 90));
             p.drawRect(QRectF(2.5, 9, 9, 9));
             fill(p, kLightBlue);
             p.drawRect(QRectF(11.5, 9, 9, 9));
         }},
        {"sk_project", [](QPainter &p) {
             // A block above, its shadow on the sketch plane below: the shadow is the yellow part.
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCream);
             p.drawRect(QRectF(6, 2.5, 12, 7));
             p.setPen(QPen(kCatNavy, 1.2, Qt::DotLine));
             p.drawLine(QPointF(6, 10), QPointF(6, 16));
             p.drawLine(QPointF(18, 10), QPointF(18, 16));
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 21.5) << QPointF(6.5, 14.5) << QPointF(21.5, 14.5) << QPointF(17.5, 21.5));
             p.setBrush(kCatCream);
             p.drawRect(QRectF(7.5, 16, 9, 4));
         }},
        {"sk_intersect", [](QPainter &p) {
             // A block cut by the sketch plane: the cut is the yellow line on it.
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCream);
             p.drawRect(QRectF(7, 3, 10, 18));
             p.setBrush(QColor(80, 224, 250, 170));
             p.drawPolygon(QPolygonF() << QPointF(2.5, 17) << QPointF(6.5, 9) << QPointF(21.5, 9) << QPointF(17.5, 17));
             p.setPen(QPen(kCatNavy, 3.0, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 13), QPointF(16, 13));
             p.setPen(QPen(QColor(255, 220, 40), 1.4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 13), QPointF(16, 13));
         }},
        {"sk_silhouette", [](QPainter &p) {
             // The outline of a body only: a yellow outline over the plane, the body dotted above it.
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 21.5) << QPointF(6.5, 11.5) << QPointF(21.5, 11.5) << QPointF(17.5, 21.5));
             p.setPen(QPen(kCatNavy, 3.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.setBrush(Qt::NoBrush);
             const QPainterPath outline = [] {
                 QPainterPath path;
                 path.addRoundedRect(QRectF(7, 13, 10, 6), 2.0, 2.0);
                 return path;
             }();
             p.drawPath(outline);
             p.setPen(QPen(QColor(255, 220, 40), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawPath(outline);
             p.setPen(QPen(kCatNavy, 1.2, Qt::DotLine));
             p.drawRoundedRect(QRectF(7, 2.5, 10, 6), 2.0, 2.0);
         }},
        {"sk_view", [](QPainter &p) {
             // The sketch plane seen in perspective with the arrow of its normal: the view onto it.
             p.setPen(QPen(kCatNavy, 1.3));
             p.setBrush(kCatCyan);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 20.5) << QPointF(6.5, 12.5) << QPointF(21.5, 12.5) << QPointF(17.5, 20.5));
             p.setPen(QPen(kCatNavy, 3.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawLine(QPointF(12, 16.5), QPointF(12, 5));
             p.setBrush(kCatNavy);
             p.drawPolygon(QPolygonF() << QPointF(12, 2.5) << QPointF(8.8, 7) << QPointF(15.2, 7));
             p.setPen(QPen(kCatCream, 1.2, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 16.5), QPointF(12, 6));
         }},
        {"sk_rect_oriented", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(3, 14);
             path.lineTo(10, 3.5);
             path.lineTo(21, 10.5);
             path.lineTo(14, 21);
             path.closeSubpath();
             tube(p, path);
         }},
        {"sk_rect_centered", [](QPainter &p) {
             QPainterPath path;
             path.addRect(QRectF(3.5, 5.5, 17, 13));
             tube(p, path);
             classic_dot(p, QPointF(12, 12), 2.0);
         }},
        {"sk_parallelogram", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(2.5, 18.5);
             path.lineTo(7.5, 5.5);
             path.lineTo(21.5, 5.5);
             path.lineTo(16.5, 18.5);
             path.closeSubpath();
             tube(p, path);
         }},
        {"sk_parallelogram_c", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(2.5, 18.5);
             path.lineTo(7.5, 5.5);
             path.lineTo(21.5, 5.5);
             path.lineTo(16.5, 18.5);
             path.closeSubpath();
             tube(p, path);
             classic_dot(p, QPointF(12, 12), 2.0);
         }},
        {"sk_slot", [](QPainter &p) {
             QPainterPath path;
             path.addRoundedRect(QRectF(3, 7.5, 18, 9), 4.5, 4.5);
             tube(p, path);
             classic_dot(p, QPointF(7.5, 12), 1.8);
             classic_dot(p, QPointF(16.5, 12), 1.8);
         }},
        {"sk_slot_arc", [](QPainter &p) {
             QPainterPath path;
             path.arcMoveTo(QRectF(3, 3, 18, 18), 20);
             path.arcTo(QRectF(3, 3, 18, 18), 20, 130);
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kCatNavy, 7.0, Qt::SolidLine, Qt::RoundCap));
             p.drawPath(path);
             p.setPen(QPen(kCatCyan, 4.0, Qt::SolidLine, Qt::RoundCap));
             p.drawPath(path);
         }},
        {"sk_keyhole", [](QPainter &p) {
             QPainterPath path;
             path.addEllipse(QPointF(12, 8), 5, 5);
             path.addRoundedRect(QRectF(9, 12, 6, 9), 2.0, 2.0);
             tube(p, path);
         }},
        {"sk_hexagon", [](QPainter &p) {
             QPainterPath path;
             for (int i = 0; i < 6; ++i) {
                 const QPointF at = on_circle(60.0 * i, 9.0);
                 if (i == 0) {
                     path.moveTo(at);
                 } else {
                     path.lineTo(at);
                 }
             }
             path.closeSubpath();
             tube(p, path);
         }},
        {"sk_circle3", [](QPainter &p) {
             QPainterPath path;
             path.addEllipse(QPointF(12, 12), 8, 8);
             tube(p, path);
             classic_dot(p, on_circle(90));
             classic_dot(p, on_circle(210));
             classic_dot(p, on_circle(330));
         }},
        {"sk_circle_xy", [](QPainter &p) {
             QPainterPath path;
             path.addEllipse(QPointF(12, 12), 8, 8);
             tube(p, path);
             classic_dot(p, QPointF(12, 12), 1.8);
             p.setPen(QPen(kCatNavy, 1.0));
             p.drawLine(QPointF(12, 2.5), QPointF(12, 21.5));
             p.drawLine(QPointF(2.5, 12), QPointF(21.5, 12));
         }},
        {"sk_circle_tan3", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.4));
             p.drawLine(QPointF(2.5, 20.5), QPointF(12, 2.5));
             p.drawLine(QPointF(12, 2.5), QPointF(21.5, 20.5));
             p.drawLine(QPointF(2.5, 20.5), QPointF(21.5, 20.5));
             QPainterPath path;
             path.addEllipse(QPointF(12, 14.5), 5.0, 5.0);
             tube(p, path, 3.0, 1.2);
         }},
        {"sk_arc_center", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(on_circle(150));
             path.arcTo(QRectF(4, 4, 16, 16), 150, -240);
             tube(p, path);
             classic_dot(p, QPointF(12, 12), 1.8);
             classic_dot(p, on_circle(150), 1.8);
             classic_dot(p, on_circle(-90), 1.8);
         }},
        {"sk_arc_limits", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(on_circle(160));
             path.arcTo(QRectF(4, 4, 16, 16), 160, -140);
             tube(p, path);
             p.setPen(QPen(kCatNavy, 1.6, Qt::SolidLine, Qt::RoundCap));
             const QPointF a = on_circle(160);
             const QPointF b = on_circle(20);
             p.drawLine(QPointF(a.x() - 3, a.y() + 1), QPointF(a.x() + 3, a.y() - 1));
             p.drawLine(QPointF(b.x() - 3, b.y() - 1), QPointF(b.x() + 3, b.y() + 1));
         }},
        {"sk_spline", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(3, 17);
             path.cubicTo(QPointF(7, 3), QPointF(11, 3), QPointF(13, 12));
             path.cubicTo(QPointF(15, 21), QPointF(19, 19), QPointF(21, 6));
             tube(p, path);
             classic_dot(p, QPointF(3, 17), 1.8);
             classic_dot(p, QPointF(13, 12), 1.8);
             classic_dot(p, QPointF(21, 6), 1.8);
         }},
        {"sk_connect", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(2.5, 18);
             path.lineTo(7, 18);
             path.cubicTo(QPointF(13, 18), QPointF(11, 6), QPointF(17, 6));
             path.lineTo(21.5, 6);
             tube(p, path);
             classic_dot(p, QPointF(7, 18), 1.8);
             classic_dot(p, QPointF(17, 6), 1.8);
         }},
        {"sk_ellipse", [](QPainter &p) {
             QPainterPath path;
             path.addEllipse(QPointF(12, 12), 9, 5.5);
             tube(p, path);
             classic_dot(p, QPointF(12, 12), 1.8);
         }},
        {"sk_text", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(5, 20);
             path.lineTo(12, 4);
             path.lineTo(19, 20);
             path.moveTo(8, 14);
             path.lineTo(16, 14);
             tube(p, path);
         }},
        {"sk_parabola", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(4, 3.5);
             path.quadTo(QPointF(12, 33), QPointF(20, 3.5));
             tube(p, path);
             classic_dot(p, QPointF(12, 12), 1.8);
         }},
        {"sk_hyperbola", [](QPainter &p) {
             QPainterPath left;
             left.moveTo(3.5, 3);
             left.quadTo(QPointF(8.5, 12), QPointF(3.5, 21));
             QPainterPath right;
             right.moveTo(20.5, 3);
             right.quadTo(QPointF(15.5, 12), QPointF(20.5, 21));
             tube(p, left);
             tube(p, right);
         }},
        {"sk_conic", [](QPainter &p) {
             QPainterPath path;
             path.addEllipse(QPointF(12, 12), 8.5, 5.5);
             tube(p, path);
             classic_dot(p, QPointF(3.5, 12), 1.5);
             classic_dot(p, QPointF(20.5, 12), 1.5);
             classic_dot(p, QPointF(12, 6.5), 1.5);
             classic_dot(p, QPointF(12, 17.5), 1.5);
         }},
        {"sk_mirror", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawPolygon(QPolygonF() << QPointF(3, 20) << QPointF(3, 5) << QPointF(10, 20));
             p.drawPolygon(QPolygonF() << QPointF(21, 20) << QPointF(21, 5) << QPointF(14, 20));
             p.setPen(QPen(kCatNavy, 1.4, Qt::DashDotLine));
             p.drawLine(QPointF(12, 2), QPointF(12, 22));
         }},
        {"sk_symmetry", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawPolygon(QPolygonF() << QPointF(3, 20) << QPointF(3, 5) << QPointF(10, 20));
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kCatNavy, 1.2, Qt::DotLine));
             p.drawPolygon(QPolygonF() << QPointF(21, 20) << QPointF(21, 5) << QPointF(14, 20));
             p.setPen(QPen(kCatNavy, 1.4, Qt::DashDotLine));
             p.drawLine(QPointF(12, 2), QPointF(12, 22));
         }},
        {"sk_translate", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawRect(QRectF(3, 8, 8, 8));
             p.setPen(QPen(kCatNavy, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawLine(QPointF(12, 12), QPointF(20, 12));
             p.setBrush(kCatNavy);
             p.drawPolygon(QPolygonF() << QPointF(22, 12) << QPointF(17.5, 8.5) << QPointF(17.5, 15.5));
         }},
        {"sk_rotate", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawRect(QRectF(8, 9, 8, 8));
             QPainterPath path;
             path.moveTo(on_circle(150, 9));
             path.arcTo(QRectF(3, 3, 18, 18), 150, -200);
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kCatNavy, 2.4, Qt::SolidLine, Qt::RoundCap));
             p.drawPath(path);
             p.setBrush(kCatNavy);
             const QPointF tip = on_circle(-50, 9);
             p.drawPolygon(QPolygonF() << tip << QPointF(tip.x() - 3.5, tip.y() - 2) << QPointF(tip.x() + 1, tip.y() - 4.5));
         }},
        {"sk_scale", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.2));
             p.setBrush(kCatCyan);
             p.drawRect(QRectF(3, 11, 7, 7));
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kCatNavy, 1.2, Qt::DashLine));
             p.drawRect(QRectF(3, 3, 15, 15));
             p.setPen(QPen(kCatNavy, 2.4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(11, 11), QPointF(20, 20));
             p.setBrush(kCatNavy);
             p.drawPolygon(QPolygonF() << QPointF(22, 22) << QPointF(16.5, 19.5) << QPointF(19.5, 16.5));
         }},
        {"sk_offset", [](QPainter &p) {
             QPainterPath inner;
             inner.moveTo(3, 19);
             inner.cubicTo(QPointF(3, 10), QPointF(9, 5), QPointF(20, 5));
             QPainterPath outer;
             outer.moveTo(3, 22);
             outer.cubicTo(QPointF(3, 8), QPointF(9, 2), QPointF(22, 2));
             tube(p, inner);
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kCatNavy, 1.2));
             p.drawPath(outer);
         }},
        {"sk_corner", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(5, 21);
             path.lineTo(5, 13);
             path.arcTo(QRectF(5, 5, 16, 16), 180, -90);
             path.lineTo(21, 5);
             tube(p, path);
             p.setPen(QPen(kCatTeal, 2.2, Qt::SolidLine, Qt::FlatCap));
             p.drawLine(QPointF(5, 21), QPointF(5, 17));          // the ends the corner trims back to
             p.drawLine(QPointF(17, 5), QPointF(21, 5));
         }},
        {"sk_constraints", [](QPainter &p) {
             QPainterPath ring;
             ring.addEllipse(QPointF(12, 9), 6, 6);
             tube(p, ring);
             QPainterPath ground;
             ground.moveTo(3, 15);
             ground.lineTo(21, 15);
             tube(p, ground);
             classic_dot(p, QPointF(12, 15), 2.2);
         }},
        {"geo_circle", [](QPainter &p) {
             QPainterPath path;
             path.addEllipse(QPointF(12, 12), 8, 8);
             tube(p, path);
         }},
        {"dimension", [](QPainter &p) {
             p.setPen(QPen(kCatNavy, 1.6));
             p.setBrush(kCatCyan);
             p.drawRect(QRectF(3.5, 9.5, 11, 11));                // the part
             const auto yellow_line = [&](const QPointF &a, const QPointF &b) {
                 p.setPen(QPen(kCatNavy, 3.0, Qt::SolidLine, Qt::FlatCap));
                 p.drawLine(a, b);
                 p.setPen(QPen(kCatCream, 1.4, Qt::SolidLine, Qt::FlatCap));
                 p.drawLine(a, b);
             };
             yellow_line(QPointF(3.5, 4.5), QPointF(14.5, 4.5));  // the width
             yellow_line(QPointF(3.5, 2.5), QPointF(3.5, 7));
             yellow_line(QPointF(14.5, 2.5), QPointF(14.5, 7));
             yellow_line(QPointF(19.5, 9.5), QPointF(19.5, 20.5)); // the height
             yellow_line(QPointF(17.5, 9.5), QPointF(21.5, 9.5));
             yellow_line(QPointF(17.5, 20.5), QPointF(21.5, 20.5));
         }},
        {"select", [](QPainter &p) {
             const QPolygonF arrow = QPolygonF() << QPointF(6, 3) << QPointF(6, 19) << QPointF(10, 15.5) << QPointF(13, 21)
                                                 << QPointF(15.5, 19.8) << QPointF(12.6, 14.5) << QPointF(18, 14);
             p.setPen(Qt::NoPen);
             p.setBrush(kCatTeal);
             p.drawPolygon(arrow.translated(1.2, 1.4));          // the shadow
             p.setPen(QPen(kCatNavy, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.setBrush(kCatCream);
             p.drawPolygon(arrow);
         }},
        {"trim", [](QPainter &p) {
             QPainterPath kept;
             kept.moveTo(3, 18);
             kept.lineTo(11, 12);
             tube(p, kept);
             p.setPen(QPen(kCatCyan, 1.4, Qt::DotLine, Qt::RoundCap));
             p.drawLine(QPointF(14, 10), QPointF(21, 5));        // what is cut away: dotted
             p.setPen(QPen(kCatNavy, 3.4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(13, 4), QPointF(13, 20));        // the cutting edge
             p.setPen(QPen(kCatRed, 1.6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(13, 4), QPointF(13, 20));
         }},
        {"construction", [](QPainter &p) {
             QPen pen(kBlue, 2.0, Qt::DashLine, Qt::RoundCap);
             p.setPen(pen);
             p.drawLine(QPointF(3, 19), QPointF(21, 5));
         }},
        {"grid", [](QPainter &p) {
             line_pen(p, kGrey, 1.2);
             for (int i = 0; i < 4; ++i) {
                 p.drawLine(QPointF(4 + i * 5.3, 4), QPointF(4 + i * 5.3, 20));
                 p.drawLine(QPointF(4, 4 + i * 5.3), QPointF(20, 4 + i * 5.3));
             }
             fill(p, kYellow);
             p.drawEllipse(QPointF(9.3, 9.3), 1.9, 1.9);
         }},
        {"geo_arc", [](QPainter &p) {
             QPainterPath path;
             path.moveTo(on_circle(140));
             path.arcTo(QRectF(4, 4, 16, 16), 140, -260);
             tube(p, path);
             classic_dot(p, on_circle(140));
             classic_dot(p, on_circle(10));
             classic_dot(p, on_circle(-120));
         }},
        {"sk_break", [](QPainter &p) {
             // A line split in two: a gap with a spark at the cut.
             QPainterPath left;
             left.moveTo(3, 19);
             left.lineTo(10, 13);
             tube(p, left);
             QPainterPath right;
             right.moveTo(14, 11);
             right.lineTo(21, 5);
             tube(p, right);
             p.setPen(QPen(kCatRed, 1.6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 6), QPointF(14, 18));
         }},
        {"sk_close", [](QPainter &p) {
             // An arc and the rest of its circle, dotted.
             p.setPen(QPen(kCatCyan, 1.4, Qt::DotLine, Qt::RoundCap));
             p.drawEllipse(QRectF(4, 4, 16, 16));
             QPainterPath path;
             path.moveTo(on_circle(140));
             path.arcTo(QRectF(4, 4, 16, 16), 140, -200);
             tube(p, path);
         }},
        {"sk_complement", [](QPainter &p) {
             // The part of the circle that was not the arc.
             p.setPen(QPen(kCatCyan, 1.4, Qt::DotLine, Qt::RoundCap));
             QPainterPath rest;
             rest.moveTo(on_circle(-60));
             rest.arcTo(QRectF(4, 4, 16, 16), -60, -160);
             p.drawPath(rest);
             QPainterPath path;
             path.moveTo(on_circle(100));
             path.arcTo(QRectF(4, 4, 16, 16), 100, 160);
             tube(p, path);
         }},
        // ---- Wireframe and Surface toolbar (the classic Generative Shape Design, kept inside Part Design)
        {"geo_set", [](QPainter &p) {
             // A folder with a plane and a point in it.
             QPainterPath folder;
             folder.moveTo(2.5, 7);
             folder.lineTo(9, 7);
             folder.lineTo(11, 9);
             folder.lineTo(21.5, 9);
             folder.lineTo(21.5, 20);
             folder.lineTo(2.5, 20);
             folder.closeSubpath();
             p.setPen(QPen(kCatNavy, 1.1));
             p.setBrush(QColor(250, 220, 120));
             p.drawPath(folder);
             p.setBrush(QColor(252, 244, 150));
             p.drawPolygon(QPolygonF() << QPointF(5, 17) << QPointF(10, 12) << QPointF(19, 12) << QPointF(14, 17));
             classic_dot(p, QPointF(12.5, 14.5), 1.6);
         }},
        {"mesh_set", [](QPainter &p) {
             // A green folder with a few triangles of a mesh in it.
             QPainterPath folder;
             folder.moveTo(2.5, 7);
             folder.lineTo(9, 7);
             folder.lineTo(11, 9);
             folder.lineTo(21.5, 9);
             folder.lineTo(21.5, 20);
             folder.lineTo(2.5, 20);
             folder.closeSubpath();
             p.setPen(QPen(kCatNavy, 1.1));
             p.setBrush(QColor(110, 200, 110));
             p.drawPath(folder);
             p.setPen(QPen(QColor(20, 90, 30), 1.0));
             p.setBrush(QColor(205, 240, 195));
             p.drawPolygon(QPolygonF() << QPointF(5.5, 17.5) << QPointF(9, 11.5) << QPointF(12.5, 17.5));
             p.drawPolygon(QPolygonF() << QPointF(9, 11.5) << QPointF(16, 11.5) << QPointF(12.5, 17.5));
             p.drawPolygon(QPolygonF() << QPointF(12.5, 17.5) << QPointF(16, 11.5) << QPointF(19.5, 17.5));
         }},
        {"mesh_body", [](QPainter &p) {
             // A mesh body: a green ball of triangles.
             p.setPen(QPen(QColor(20, 90, 30), 1.1));
             p.setBrush(QColor(150, 220, 140));
             const QPointF c(12, 12);
             const QPointF rim[6] = {QPointF(12, 3), QPointF(20, 7.5), QPointF(20, 16.5), QPointF(12, 21), QPointF(4, 16.5), QPointF(4, 7.5)};
             for (int i = 0; i < 6; ++i) {
                 p.setBrush(i < 2 ? QColor(205, 240, 195) : i < 4 ? QColor(110, 190, 105) : QColor(150, 220, 140));
                 p.drawPolygon(QPolygonF() << c << rim[i] << rim[(i + 1) % 6]);
             }
         }},
        {"mesh_part", [](QPainter &p) {
             // The mesh's feature: a flat patch of triangles with its corner points.
             const QPointF a(3.5, 18.5), b(9, 6), d(20.5, 4.5), e(14.5, 13), f(21, 18), g(11.5, 20);
             p.setPen(QPen(QColor(20, 90, 30), 1.1));
             p.setBrush(QColor(225, 245, 218));
             for (const QPolygonF &t : {QPolygonF() << a << b << e, QPolygonF() << b << d << e, QPolygonF() << e << d << f,
                                        QPolygonF() << a << e << g, QPolygonF() << g << e << f}) {
                 p.drawPolygon(t);
             }
             for (const QPointF &point : {a, b, d, e, f, g}) {
                 classic_dot(p, point, 1.5);
             }
         }},
        {"gs_point", sharp::point},
        {"gs_line", sharp::line},
        {"gs_points_repeat", sharp::points_repeat},
        {"gs_axis", sharp::axis},
        {"gs_polyline", sharp::polyline},
        {"gs_project", sharp::project},
        {"gs_intersect", sharp::intersection},
        {"gs_extrude", sharp::extrude},
        {"gs_revolve", sharp::revolve},
        {"gs_sphere", sharp::sphere},
        {"gs_cylinder", sharp::cylinder},
        {"gs_offset", sharp::offset},
        {"gs_sweep", sharp::sweep},
        {"gs_boundary", sharp::boundary},
        {"gs_fill", sharp::fill_surface},
        {"gs_loft", sharp::multi_sections},
        {"gs_blend", sharp::blend},
        {"gs_join", sharp::join},
        {"gs_split", sharp::split},
        {"drawing_view", [](QPainter &p) {   // a view placed on a sheet, its direction taken from a plane picked in 3D
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(3, 3, 18, 18));
             fill(p, kLightBlue);
             p.drawRect(QRectF(6.5, 9.5, 8, 8));
             fill(p, kBlue);
             p.drawPolygon(QPolygonF() << QPointF(6.5, 9.5) << QPointF(9.5, 6.5) << QPointF(17.5, 6.5) << QPointF(14.5, 9.5));
         }},
        {"drawing_projection", [](QPainter &p) {   // a view projected from another one
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(2.5, 2.5, 19, 19));
             fill(p, kLightBlue);
             p.drawRect(QRectF(5, 7, 6, 8));
             p.drawRect(QRectF(14, 7, 5, 8));
             p.setPen(QPen(kBlue, 1.0, Qt::DashLine));
             p.drawLine(QPointF(11, 11), QPointF(14, 11));
         }},
        {"drawing_section", [](QPainter &p) {   // a view cut along a line, hatched
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(5, 7, 14, 12));
             p.setPen(QPen(kInk, 0.8));
             for (double x = 7; x < 18; x += 3) {
                 p.drawLine(QPointF(x, 18), QPointF(x + 4, 8));
             }
             p.setPen(QPen(kRed, 1.4, Qt::DashDotLine));
             p.drawLine(QPointF(12, 3), QPointF(12, 22));
             p.setPen(Qt::NoPen);
             p.setBrush(kRed);
             p.drawPolygon(QPolygonF() << QPointF(12, 3) << QPointF(8.5, 5) << QPointF(12, 7));
         }},
        {"drawing_detail", [](QPainter &p) {   // a circle taken out of a view and enlarged
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(2.5, 2.5, 10, 10));
             p.setPen(QPen(kRed, 1.3, Qt::DashLine));
             p.drawEllipse(QPointF(7.5, 7.5), 3.2, 3.2);
             line_pen(p, kInk, 1.2);
             p.setBrush(kLightBlue);
             p.drawEllipse(QPointF(15.5, 15.5), 6.5, 6.5);
             p.setPen(QPen(kBlue, 1.2));
             p.drawLine(QPointF(12, 15.5), QPointF(19, 15.5));
         }},
        {"drawing_empty_view", [](QPainter &p) {   // a blank view frame waiting for lines
             p.setPen(QPen(kBlue, 1.3, Qt::DashLine));
             p.setBrush(kPaper);
             p.drawRect(QRectF(3.5, 5.5, 17, 13));
             line_pen(p, kInk, 1.3);
             p.drawLine(QPointF(12, 9), QPointF(12, 15));
             p.drawLine(QPointF(9, 12), QPointF(15, 12));
         }},
        {"drawing_dxf", [](QPainter &p) {   // a file page holding a small drawing
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawPolygon(QPolygonF() << QPointF(5, 3) << QPointF(15, 3) << QPointF(19, 7) << QPointF(19, 21) << QPointF(5, 21));
             p.drawLine(QPointF(15, 3), QPointF(15, 7));
             p.drawLine(QPointF(15, 7), QPointF(19, 7));
             p.setPen(QPen(kBlue, 1.3));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(10.5, 13.5), 2.8, 2.8);
             p.drawLine(QPointF(7, 18.5), QPointF(16, 18.5));
         }},
        {"drawing_picture", [](QPainter &p) {   // a framed picture: hills and a sun
             line_pen(p, kInk, 1.2);
             p.setBrush(kLightBlue);
             p.drawRect(QRectF(3.5, 5.5, 17, 13));
             p.setPen(Qt::NoPen);
             p.setBrush(kInk);
             p.drawPolygon(QPolygonF() << QPointF(4.5, 17.5) << QPointF(9.5, 11) << QPointF(13, 15) << QPointF(15.5, 12.5) << QPointF(19.5, 17.5));
             p.setBrush(kRed);
             p.drawEllipse(QPointF(16.5, 9), 1.6, 1.6);
         }},
        {"drawing_layer_3d", [](QPainter &p) {   // a box: the projected model
             line_pen(p, kInk, 1.3);
             p.setBrush(kLightBlue);
             p.drawRect(QRectF(4.5, 8.5, 11, 11));
             p.setBrush(Qt::NoBrush);
             p.drawPolyline(QPolygonF() << QPointF(4.5, 8.5) << QPointF(8.5, 4.5) << QPointF(19.5, 4.5) << QPointF(19.5, 15.5) << QPointF(15.5, 19.5));
             p.drawLine(QPointF(15.5, 8.5), QPointF(19.5, 4.5));
         }},
        {"drawing_layer_2d", [](QPainter &p) {   // a pencil line and a circle drawn by hand
             line_pen(p, kBlue, 1.4);
             p.setBrush(Qt::NoBrush);
             p.drawLine(QPointF(3.5, 19), QPointF(20.5, 6));
             p.drawEllipse(QPointF(9, 10), 4.5, 4.5);
         }},
        {"drawing_layer_hidden", [](QPainter &p) {   // the same box with its hidden edges dashed
             QPen dashed(kInk, 1.2, Qt::DashLine);
             p.setPen(dashed);
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(4.5, 8.5, 11, 11));
             p.drawLine(QPointF(4.5, 8.5), QPointF(8.5, 4.5));
             p.drawLine(QPointF(15.5, 19.5), QPointF(19.5, 15.5));
             line_pen(p, kInk, 1.3);
             p.drawPolyline(QPolygonF() << QPointF(8.5, 4.5) << QPointF(19.5, 4.5) << QPointF(19.5, 15.5));
             p.drawLine(QPointF(15.5, 8.5), QPointF(19.5, 4.5));
         }},
        {"drawing_frames", [](QPainter &p) {   // two dotted view frames with drawing inside
             line_pen(p, QColor(0x70, 0x70, 0x70), 1.1);
             QPen dotted = p.pen();
             dotted.setStyle(Qt::DotLine);
             p.setPen(dotted);
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(2.5, 3.5, 11, 9));
             p.drawRect(QRectF(9.5, 11.5, 12, 9));
             line_pen(p, kInk, 1.3);
             p.drawLine(QPointF(5, 10), QPointF(11, 6));
             p.drawEllipse(QPointF(15.5, 16), 2.6, 2.6);
         }},
        {"drawing_sheet_frame", [](QPainter &p) {   // the sheet's border with the title block in its corner
             line_pen(p, kInk, 1.2);
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(3.5, 3.5, 17, 17));
             p.drawRect(QRectF(5.5, 5.5, 13, 13));
             p.setBrush(kLightBlue);
             p.drawRect(QRectF(11.5, 15.5, 7, 3));
         }},
        {"drawing_leave", [](QPainter &p) {   // a frame with an arrow going out of it
             line_pen(p, kInk, 1.2);
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(3.5, 5.5, 10, 13));
             line_pen(p, kRed, 1.5);
             p.drawLine(QPointF(9, 12), QPointF(20, 12));
             p.drawLine(QPointF(16.5, 8.5), QPointF(20, 12));
             p.drawLine(QPointF(16.5, 15.5), QPointF(20, 12));
         }},
        // Modeleta's View and Axis System bars (2026-12-14): violet shapes, lime accents, as the Measure icon.
        {"modeleta_fit", [](QPainter &p) {   // everything in the frame: four lime corners round a violet solid
             p.setPen(QPen(QColor(109, 40, 217), 1.0));
             p.setBrush(QColor(139, 92, 246));
             p.drawRoundedRect(QRectF(8, 8, 8, 8), 1.5, 1.5);
             p.setPen(QPen(QColor(132, 204, 22), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawPolyline(QPolygonF() << QPointF(3, 8) << QPointF(3, 3) << QPointF(8, 3));
             p.drawPolyline(QPolygonF() << QPointF(16, 3) << QPointF(21, 3) << QPointF(21, 8));
             p.drawPolyline(QPolygonF() << QPointF(21, 16) << QPointF(21, 21) << QPointF(16, 21));
             p.drawPolyline(QPolygonF() << QPointF(8, 21) << QPointF(3, 21) << QPointF(3, 16));
         }},
        {"modeleta_views", [](QPainter &p) {   // a cube, the face looked at in lime
             p.setPen(QPen(QColor(76, 29, 149), 1.0));
             p.setBrush(QColor(196, 181, 253));
             p.drawPolygon(QPolygonF() << QPointF(12, 3) << QPointF(21, 7.5) << QPointF(12, 12) << QPointF(3, 7.5));
             p.setBrush(QColor(132, 204, 22));
             p.drawPolygon(QPolygonF() << QPointF(3, 7.5) << QPointF(12, 12) << QPointF(12, 21.5) << QPointF(3, 17));
             p.setBrush(QColor(139, 92, 246));
             p.drawPolygon(QPolygonF() << QPointF(21, 7.5) << QPointF(12, 12) << QPointF(12, 21.5) << QPointF(21, 17));
         }},
        {"modeleta_look", [](QPainter &p) {   // the look of the picture: a shaded ball
             QRadialGradient g(QPointF(9, 9), 13);
             g.setColorAt(0.0, QColor(245, 243, 255));
             g.setColorAt(0.5, QColor(139, 92, 246));
             g.setColorAt(1.0, QColor(76, 29, 149));
             p.setPen(QPen(QColor(76, 29, 149), 0.8));
             p.setBrush(g);
             p.drawEllipse(QPointF(12, 12), 9, 9);
         }},
        {"modeleta_move", [](QPainter &p) {   // move: a lime solid and four violet ways it can go
             p.setPen(QPen(QColor(76, 29, 149), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawLine(QPointF(12, 3), QPointF(12, 21));
             p.drawLine(QPointF(3, 12), QPointF(21, 12));
             const QPointF heads[4][3] = {{{9.5, 5.5}, {12, 2.5}, {14.5, 5.5}}, {{9.5, 18.5}, {12, 21.5}, {14.5, 18.5}},
                                          {{5.5, 9.5}, {2.5, 12}, {5.5, 14.5}}, {{18.5, 9.5}, {21.5, 12}, {18.5, 14.5}}};
             for (const auto &head : heads) {
                 p.drawPolyline(head, 3);
             }
             p.setBrush(QColor(132, 204, 22));
             p.drawRoundedRect(QRectF(8.5, 8.5, 7, 7), 1.5, 1.5);
         }},
        {"modeleta_appearance", [](QPainter &p) {   // the appearance of things: a solid square and a glassy one over it
             p.setPen(QPen(QColor(76, 29, 149), 1.1));
             p.setBrush(QColor(139, 92, 246));
             p.drawRoundedRect(QRectF(3, 3, 12, 12), 2, 2);
             p.setBrush(QColor(132, 204, 22, 150));
             p.drawRoundedRect(QRectF(9, 9, 12, 12), 2, 2);
         }},
        {"modeleta_normal", [](QPainter &p) {   // square to a face: the face and an arrow straight onto it
             p.setPen(QPen(QColor(76, 29, 149), 1.0));
             p.setBrush(QColor(196, 181, 253));
             p.drawPolygon(QPolygonF() << QPointF(3, 17) << QPointF(12, 13) << QPointF(21, 17) << QPointF(12, 21));
             p.setPen(QPen(QColor(132, 204, 22), 2.2, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 2), QPointF(12, 15));
             p.drawPolyline(QPolygonF() << QPointF(8, 11) << QPointF(12, 16) << QPointF(16, 11));
         }},
        {"modeleta_hide", [](QPainter &p) {   // hide or show: an eye
             p.setPen(QPen(QColor(109, 40, 217), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.setBrush(Qt::NoBrush);
             QPainterPath eye(QPointF(2, 12));
             eye.quadTo(12, 2, 22, 12);
             eye.quadTo(12, 22, 2, 12);
             p.drawPath(eye);
             p.setBrush(QColor(132, 204, 22));
             p.setPen(QPen(QColor(76, 29, 149), 1.0));
             p.drawEllipse(QPointF(12, 12), 3.6, 3.6);
         }},
        {"modeleta_hidden", [](QPainter &p) {   // the hidden elements: a solid drawn dashed, a lime one in front
             p.setPen(QPen(QColor(109, 40, 217), 1.4, Qt::DashLine));
             p.setBrush(Qt::NoBrush);
             p.drawRoundedRect(QRectF(3, 3, 13, 13), 1.5, 1.5);
             p.setPen(QPen(QColor(76, 29, 149), 1.0));
             p.setBrush(QColor(132, 204, 22));
             p.drawRoundedRect(QRectF(10, 10, 11, 11), 1.5, 1.5);
         }},
        {"modeleta_axis_new", [](QPainter &p) {   // a new axis system: the three axes and a lime plus
             p.setPen(QPen(QColor(109, 40, 217), 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 16), QPointF(8, 3));
             p.drawLine(QPointF(8, 16), QPointF(21, 16));
             p.drawLine(QPointF(8, 16), QPointF(3, 21));
             p.setPen(QPen(QColor(132, 204, 22), 2.6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(17, 3), QPointF(17, 11));
             p.drawLine(QPointF(13, 7), QPointF(21, 7));
         }},
        {"modeleta_axis_show", [](QPainter &p) {   // the axis systems shown: the three axes, their ends lime
             p.setPen(QPen(QColor(109, 40, 217), 2.0, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(9, 15), QPointF(9, 4));
             p.drawLine(QPointF(9, 15), QPointF(20, 15));
             p.drawLine(QPointF(9, 15), QPointF(4, 20));
             p.setPen(Qt::NoPen);
             p.setBrush(QColor(132, 204, 22));
             p.drawEllipse(QPointF(9, 4), 2.3, 2.3);
             p.drawEllipse(QPointF(20, 15), 2.3, 2.3);
             p.drawEllipse(QPointF(4, 20), 2.3, 2.3);
         }},
        {"modeleta_section", [](QPainter &p) {   // a block with its cut face hatched, the plane's arrow above
             const QColor deep(109, 40, 217), violet(139, 92, 246), orange(245, 158, 11);
             p.setPen(QPen(deep, 1.2));
             p.setBrush(violet);
             p.drawPolygon(QPolygonF() << QPointF(3, 13) << QPointF(16, 13) << QPointF(16, 21) << QPointF(3, 21));
             p.drawPolygon(QPolygonF() << QPointF(16, 13) << QPointF(21, 9) << QPointF(21, 17) << QPointF(16, 21));
             p.setBrush(orange);
             p.drawPolygon(QPolygonF() << QPointF(3, 13) << QPointF(8, 9) << QPointF(21, 9) << QPointF(16, 13));
             p.setPen(QPen(deep, 0.9));
             for (int i = 0; i < 3; ++i) {
                 p.drawLine(QPointF(7 + i * 4.0, 12.6), QPointF(11 + i * 4.0, 9.4));
             }
             p.setPen(QPen(deep, 1.8, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 9), QPointF(12, 4));
             p.setPen(Qt::NoPen);
             p.setBrush(deep);
             p.drawPolygon(QPolygonF() << QPointF(12, 1.5) << QPointF(9, 5.5) << QPointF(15, 5.5));
         }},
        {"modeleta_measure", [](QPainter &p) {   // Modeleta's own: a violet ruler with a lime length over it
             const QColor violet(139, 92, 246), deep(109, 40, 217), lime(132, 204, 22);
             p.setPen(QPen(deep, 1.0));
             p.setBrush(violet);
             p.drawRoundedRect(QRectF(2.5, 13.5, 19, 7), 1.5, 1.5);
             p.setPen(QPen(Qt::white, 1.1));
             for (int i = 0; i < 6; ++i) {
                 const double x = 5 + i * 3.0;
                 p.drawLine(QPointF(x, 13.8), QPointF(x, i % 2 == 0 ? 17.5 : 16.0));
             }
             p.setPen(QPen(lime, 1.8, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(3, 4), QPointF(3, 10));
             p.drawLine(QPointF(21, 4), QPointF(21, 10));
             p.drawLine(QPointF(5, 7), QPointF(19, 7));
             p.setPen(Qt::NoPen);
             p.setBrush(lime);
             p.drawPolygon(QPolygonF() << QPointF(4, 7) << QPointF(8, 4.5) << QPointF(8, 9.5));
             p.drawPolygon(QPolygonF() << QPointF(20, 7) << QPointF(16, 4.5) << QPointF(16, 9.5));
         }},
        // Modeleta's own drawing tools (2026-12-13): the shape in ink on a sheet with a folded corner, the clicks it takes
        // as blue dots - the order the tool's hint names.
        {"drawing_line", [](QPainter &p) {   // a line: its two ends
             sheet_back(p);
             line_pen(p, kInk, 1.5);
             p.drawLine(QPointF(6, 18), QPointF(18, 7));
             click_dot(p, QPointF(6, 18));
             click_dot(p, QPointF(18, 7));
         }},
        {"drawing_polyline", [](QPainter &p) {   // a polyline: corners one after another
             sheet_back(p);
             line_pen(p, kInk, 1.5);
             p.drawPolyline(QPolygonF() << QPointF(5, 18) << QPointF(9, 8) << QPointF(14, 15) << QPointF(19, 6));
             for (const QPointF &c : {QPointF(5, 18), QPointF(9, 8), QPointF(14, 15), QPointF(19, 6)}) {
                 click_dot(p, c);
             }
         }},
        {"drawing_rectangle", [](QPainter &p) {   // a rectangle: two opposite corners
             sheet_back(p);
             line_pen(p, kInk, 1.5);
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(5, 8, 14, 10));
             click_dot(p, QPointF(5, 18));
             click_dot(p, QPointF(19, 8));
         }},
        {"drawing_rect_centered", [](QPainter &p) {   // a rectangle from its centre: the centre, then a corner
             sheet_back(p);
             line_pen(p, kInk, 1.5);
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(5, 8, 14, 10));
             line_pen(p, kGrey, 0.9);
             p.drawLine(QPointF(12, 13), QPointF(19, 8));
             click_dot(p, QPointF(12, 13));
             click_dot(p, QPointF(19, 8));
         }},
        {"drawing_circle", [](QPainter &p) {   // a circle: the centre, then a point on it
             sheet_back(p);
             line_pen(p, kInk, 1.5);
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(12, 13), 7, 7);
             line_pen(p, kGrey, 0.9);
             p.drawLine(QPointF(12, 13), QPointF(17, 8));
             click_dot(p, QPointF(12, 13));
             click_dot(p, QPointF(16.95, 8.05));
         }},
        {"drawing_arc", [](QPainter &p) {   // an arc: the centre, the start and the end
             sheet_back(p);
             line_pen(p, kInk, 1.5);
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(5, 7, 14, 14), 0 * 16, 135 * 16);
             click_dot(p, QPointF(12, 14));
             click_dot(p, QPointF(19, 14));
             click_dot(p, QPointF(7.05, 9.05));
         }},
        {"drawing_picture_size", [](QPainter &p) {   // the width of a picture: a framed picture, its width over it
             line_pen(p, kInk, 1.1);
             p.setBrush(kPaper);
             p.drawRect(QRectF(4, 10, 16, 11));
             p.setPen(Qt::NoPen);
             p.setBrush(kGreen);
             p.drawPolygon(QPolygonF() << QPointF(5, 20) << QPointF(10, 14) << QPointF(14, 18) << QPointF(16, 16) << QPointF(19, 20));
             line_pen(p, kBlue, 1.2);
             p.drawLine(QPointF(4, 4), QPointF(4, 8));
             p.drawLine(QPointF(20, 4), QPointF(20, 8));
             p.drawLine(QPointF(5, 6), QPointF(19, 6));
         }},
        {"drawing_picture_calibrate", [](QPainter &p) {   // a picture scaled by known lengths: its width and its height marked
             line_pen(p, kInk, 1.1);
             p.setBrush(kPaper);
             p.drawRect(QRectF(8, 4, 13, 13));
             p.setPen(Qt::NoPen);
             p.setBrush(kGreen);
             p.drawPolygon(QPolygonF() << QPointF(9, 16) << QPointF(13, 10) << QPointF(16, 13) << QPointF(20, 16));
             line_pen(p, kBlue, 1.2);
             p.drawLine(QPointF(8, 21), QPointF(21, 21));
             p.drawLine(QPointF(4, 4), QPointF(4, 17));
             click_dot(p, QPointF(8, 21));
             click_dot(p, QPointF(21, 21));
             click_dot(p, QPointF(4, 4));
             click_dot(p, QPointF(4, 17));
         }},
        {"drawing_dimension", [](QPainter &p) {   // a length between two edges
             line_pen(p, kInk, 1.2);
             p.drawLine(QPointF(4, 6), QPointF(4, 20));
             p.drawLine(QPointF(20, 6), QPointF(20, 20));
             line_pen(p, kBlue, 1.3);
             p.drawLine(QPointF(4, 11), QPointF(20, 11));
             p.setPen(Qt::NoPen);
             p.setBrush(kBlue);
             p.drawPolygon(QPolygonF() << QPointF(4, 11) << QPointF(8, 9) << QPointF(8, 13));
             p.drawPolygon(QPolygonF() << QPointF(20, 11) << QPointF(16, 9) << QPointF(16, 13));
         }},
        {"drawing_radius", [](QPainter &p) {   // a radius leader on an arc
             line_pen(p, kInk, 1.2);
             p.drawArc(QRectF(3, 6, 17, 17), 0, 90 * 16);
             line_pen(p, kBlue, 1.3);
             p.drawLine(QPointF(11.5, 14.5), QPointF(19, 7));
             p.setPen(Qt::NoPen);
             p.setBrush(kBlue);
             p.drawPolygon(QPolygonF() << QPointF(19, 7) << QPointF(15, 8) << QPointF(18, 11));
         }},
        {"drawing_diameter", [](QPainter &p) {   // a diameter across a circle
             line_pen(p, kInk, 1.2);
             p.drawEllipse(QPointF(12, 12), 7.5, 7.5);
             line_pen(p, kBlue, 1.3);
             p.drawLine(QPointF(4, 19), QPointF(20, 5));
         }},
        {"drawing_angle", [](QPainter &p) {   // an angle between two edges
             line_pen(p, kInk, 1.2);
             p.drawLine(QPointF(4, 19), QPointF(21, 19));
             p.drawLine(QPointF(4, 19), QPointF(17, 5));
             line_pen(p, kBlue, 1.3);
             p.drawArc(QRectF(-2, 13, 12, 12), 0, 48 * 16);
         }},
        {"drawing_ordinate", [](QPainter &p) {   // a length from an origin along an axis
             line_pen(p, kInk, 1.2);
             p.drawLine(QPointF(4, 4), QPointF(4, 21));
             p.drawLine(QPointF(4, 21), QPointF(21, 21));
             line_pen(p, kBlue, 1.0);
             p.drawLine(QPointF(4, 16), QPointF(9, 16));
             p.drawLine(QPointF(4, 11), QPointF(14, 11));
             p.drawLine(QPointF(4, 6), QPointF(19, 6));
         }},
        {"drawing_centerline", [](QPainter &p) {   // the line through the centers of two circles
             line_pen(p, kInk, 1.2);
             p.drawEllipse(QPointF(6.5, 12), 3.8, 3.8);
             p.drawEllipse(QPointF(17.5, 12), 3.8, 3.8);
             p.setPen(QPen(kRed, 1.0, Qt::DashDotLine));
             p.drawLine(QPointF(1.5, 12), QPointF(22.5, 12));
         }},        {"drawing_note", [](QPainter &p) {   // a leader with text
             line_pen(p, kInk, 1.2);
             p.drawLine(QPointF(4, 19), QPointF(12, 10));
             p.drawLine(QPointF(12, 10), QPointF(21, 10));
             p.setPen(Qt::NoPen);
             p.setBrush(kInk);
             p.drawPolygon(QPolygonF() << QPointF(3, 20.5) << QPointF(5, 15.5) << QPointF(8, 18.5));
             p.setPen(QPen(kBlue, 1.4));
             p.drawLine(QPointF(12, 5), QPointF(20, 5));
             p.drawLine(QPointF(13, 7.5), QPointF(18, 7.5));
         }},
        {"drawing_hole_callout", [](QPainter &p) {   // a hole with its centre lines, a leader and the text's line
             line_pen(p, kInk, 1.2);
             p.drawEllipse(QPointF(7, 16), 4.5, 4.5);
             p.drawLine(QPointF(10.2, 12.8), QPointF(15, 6));
             p.drawLine(QPointF(15, 6), QPointF(22, 6));
             line_pen(p, kInk, 1.0);
             p.drawLine(QPointF(16, 3), QPointF(21, 3));
             p.setPen(QPen(kRed, 0.9, Qt::DashDotLine));
             p.drawLine(QPointF(1, 16), QPointF(13, 16));
             p.drawLine(QPointF(7, 10), QPointF(7, 22));
         }},
        {"drawing_thread_mark", [](QPainter &p) {   // a bore, the thread's three quarter circle and the axes
             line_pen(p, kInk, 1.6);
             p.drawEllipse(QPointF(12, 12), 5.5, 5.5);
             line_pen(p, kInk, 0.9);
             p.drawArc(QRectF(3.5, 3.5, 17, 17), 170 * 16, 290 * 16);
             p.setPen(QPen(kRed, 0.9, Qt::DashDotLine));
             p.drawLine(QPointF(1, 12), QPointF(23, 12));
             p.drawLine(QPointF(12, 1), QPointF(12, 23));
         }},
        {"drawing_datum", [](QPainter &p) {   // a datum label: a square with a letter on a triangle
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(8, 3, 11, 11));
             p.drawLine(QPointF(13.5, 14), QPointF(13.5, 17));
             p.setBrush(kInk);
             p.drawPolygon(QPolygonF() << QPointF(13.5, 17) << QPointF(9.5, 22) << QPointF(17.5, 22));
             p.setPen(QPen(kBlue, 1.4));
             p.drawLine(QPointF(11, 11.5), QPointF(13.5, 5.5));
             p.drawLine(QPointF(13.5, 5.5), QPointF(16, 11.5));
             p.drawLine(QPointF(11.8, 9.5), QPointF(15.2, 9.5));
         }},
        {"drawing_frame", [](QPainter &p) {   // a feature control frame
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(2.5, 8, 19, 8));
             p.drawLine(QPointF(8, 8), QPointF(8, 16));
             p.drawLine(QPointF(15, 8), QPointF(15, 16));
             p.setPen(QPen(kBlue, 1.3));
             p.drawLine(QPointF(4, 14), QPointF(7, 10));
             p.drawLine(QPointF(10, 12), QPointF(13, 12));
        }},
        {"drawing_finish", [](QPainter &p) {   // the surface texture symbol: a check mark on a line
             line_pen(p, kInk, 1.4);
             p.drawLine(QPointF(3, 12), QPointF(7, 21));
             p.drawLine(QPointF(7, 21), QPointF(14, 5));
             p.drawLine(QPointF(14, 5), QPointF(22, 5));
             p.setPen(QPen(kBlue, 1.0));
             p.drawLine(QPointF(15, 2.5), QPointF(21, 2.5));
         }},
        {"drawing_text", [](QPainter &p) {   // a text on the sheet
             line_pen(p, kInk, 1.3);
             p.drawLine(QPointF(6, 5), QPointF(18, 5));
             p.drawLine(QPointF(12, 5), QPointF(12, 20));
             p.drawLine(QPointF(9, 20), QPointF(15, 20));
         }},        {"drawing_parts_list", [](QPainter &p) {   // a table with a numbered balloon
             line_pen(p, kInk, 1.1);
             p.setBrush(kPaper);
             p.drawRect(QRectF(8, 8, 14, 14));
             p.drawLine(QPointF(8, 12.5), QPointF(22, 12.5));
             p.drawLine(QPointF(8, 17), QPointF(22, 17));
             p.drawLine(QPointF(13, 8), QPointF(13, 22));
             p.setBrush(kLightBlue);
             p.drawEllipse(QPointF(6, 6), 4, 4);
         }},
        {"drawing_free_table", [](QPainter &p) {   // an empty table
             line_pen(p, kInk, 1.1);
             p.setBrush(kPaper);
             p.drawRect(QRectF(4, 5, 18, 16));
             p.fillRect(QRectF(4.5, 5.5, 17, 3.5), kLightBlue);
             p.drawLine(QPointF(4, 9.5), QPointF(22, 9.5));
             p.drawLine(QPointF(4, 15), QPointF(22, 15));
             p.drawLine(QPointF(10, 5), QPointF(10, 21));
             p.drawLine(QPointF(16, 5), QPointF(16, 21));
         }},
        {"drawing_balloon", [](QPainter &p) {   // a number in a circle on a leader
             line_pen(p, kInk, 1.1);
             p.drawLine(QPointF(4, 21), QPointF(13, 13));
             p.setBrush(kLightBlue);
             p.drawEllipse(QPointF(16, 9), 5.5, 5.5);
             p.setPen(QPen(kInk, 1.3));
             p.drawLine(QPointF(15, 7), QPointF(16.5, 6));
             p.drawLine(QPointF(16.5, 6), QPointF(16.5, 12));
         }},
        {"drawing_hole_table", [](QPainter &p) {   // the holes seen end on, tagged and listed
             line_pen(p, kInk, 1.1);
             p.setBrush(kPaper);
             p.drawRect(QRectF(12, 10, 10, 12));
             p.drawLine(QPointF(12, 14), QPointF(22, 14));
             p.drawLine(QPointF(12, 18), QPointF(22, 18));
             p.drawEllipse(QPointF(6.5, 7), 3.5, 3.5);
             p.setPen(QPen(kRed, 0.9, Qt::DashDotLine));
             p.drawLine(QPointF(1.5, 7), QPointF(11.5, 7));
             p.drawLine(QPointF(6.5, 2), QPointF(6.5, 12));
         }},        {"drawing_center_mark", [](QPainter &p) {   // the crossed center lines of a circle
             line_pen(p, kInk, 1.2);
             p.drawEllipse(QPointF(12, 12), 6.5, 6.5);
             p.setPen(QPen(kRed, 1.0, Qt::DashDotLine));
             p.drawLine(QPointF(2, 12), QPointF(22, 12));
             p.drawLine(QPointF(12, 2), QPointF(12, 22));
         }},        {"drawing_sheet", [](QPainter &p) {   // the sheet with its frame and title block
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(3, 3, 18, 18));
             p.drawRect(QRectF(5, 5, 14, 14));
             p.setBrush(kLightBlue);
             p.drawRect(QRectF(11, 15, 8, 4));
             p.drawLine(QPointF(15, 15), QPointF(15, 19));
         }},        {"drawing_export", [](QPainter &p) {   // the sheet leaving as a file
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(3, 3, 13, 17));
             p.setPen(QPen(kBlue, 1.6));
             p.drawLine(QPointF(10, 14), QPointF(21, 14));
             p.setPen(Qt::NoPen);
             p.setBrush(kBlue);
             p.drawPolygon(QPolygonF() << QPointF(21.5, 14) << QPointF(17, 10.5) << QPointF(17, 17.5));
         }},
        {"drawing_print", [](QPainter &p) {   // a printer
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(7, 3, 10, 7));
             p.setBrush(kGrey);
             p.drawRect(QRectF(3, 10, 18, 8));
             p.setBrush(kPaper);
             p.drawRect(QRectF(7, 14, 10, 7));
         }},        {"drawing_view_delete", [](QPainter &p) {
             line_pen(p, kInk, 1.2);
             p.setBrush(kPaper);
             p.drawRect(QRectF(3, 4, 14, 14));
             line_pen(p, kRed, 2.0);
             p.drawLine(QPointF(12, 12), QPointF(21, 21));
             p.drawLine(QPointF(21, 12), QPointF(12, 21));
         }},
        {"drawing_update", [](QPainter &p) {   // the views projected again from the model
             line_pen(p, kGreen, 2.0);
             QPainterPath arc;
             arc.arcMoveTo(QRectF(5, 5, 14, 14), 40);
             arc.arcTo(QRectF(5, 5, 14, 14), 40, 270);
             p.drawPath(arc);
             p.setPen(Qt::NoPen);
             p.setBrush(kGreen);
             p.drawPolygon(QPolygonF() << QPointF(14, 3) << QPointF(21, 7) << QPointF(14.5, 10.5));
         }},
        {"drawing_fit", [](QPainter &p) {   // the whole sheet in the window
             line_pen(p, kInk, 1.6);
             for (const QPointF &c : {QPointF(4, 4), QPointF(20, 4), QPointF(4, 20), QPointF(20, 20)}) {
                 const double sx = c.x() < 12 ? 1 : -1;
                 const double sy = c.y() < 12 ? 1 : -1;
                 p.drawLine(c, QPointF(c.x() + 5 * sx, c.y()));
                 p.drawLine(c, QPointF(c.x(), c.y() + 5 * sy));
             }
             fill(p, kLightBlue);
             p.drawRect(QRectF(9, 9, 6, 6));
         }},
        {"thick_surface", sharp::thick_surface},
        {"thickness", sharp::thickness},
        {"remove_face", sharp::remove_face},
        {"move_face", sharp::move_face},
        {"bool_add", sharp::bool_add},
        {"asm_coincidence", sharp::asm_coincidence},
        {"asm_contact", sharp::asm_contact},
        {"asm_offset", sharp::asm_offset},
        {"asm_angle", sharp::asm_angle},
        {"asm_fix", sharp::asm_fix},
        {"constraint_offset", sharp::asm_offset},
        {"asm_insert", sharp::asm_insert},
        {"asm_clash", sharp::asm_clash},
        {"asm_dof", sharp::asm_dof},
        {"asm_marks", sharp::asm_marks},
        {"asm_fix_together", sharp::asm_fix_together},
        {"bool_remove", sharp::bool_remove},
        {"bool_intersect", sharp::bool_intersect},
        {"close_surface", sharp::close_surface},
        {"gs_fillet", sharp::shape_fillet},
        {"gs_extrapolate", sharp::extrapolate},
        {"erase", [](QPainter &p) {
             fill(p, QColor(240, 170, 170));
             p.drawPolygon(QPolygonF() << QPointF(4, 15) << QPointF(13, 5) << QPointF(21, 11) << QPointF(12, 20));
             line_pen(p, kGrey, 1.4);
             p.drawLine(QPointF(4, 15), QPointF(12, 20));
         }},
        {"geo_rectangle", [](QPainter &p) {
             QPainterPath path;
             path.addRect(QRectF(3.5, 5.5, 17, 13));
             tube(p, path);
         }},
        {"exit_sketch", [](QPainter &p) {
             // The classic "Exit workbench": the door with the arrow out of it.
             fill(p, QColor(120, 190, 120));
             p.drawRect(QRectF(4, 4, 11, 16));
             line_pen(p, QColor(40, 120, 40), 2.2);
             p.drawLine(QPointF(10, 12), QPointF(21, 12));
             p.drawLine(QPointF(21, 12), QPointF(17, 8));
             p.drawLine(QPointF(21, 12), QPointF(17, 16));
         }},
        {"geometry", [](QPainter &p) {
             fill(p, kYellow);
             p.drawPolygon(QPolygonF() << QPointF(2.5, 5) << QPointF(9, 5) << QPointF(11, 7.5)
                                       << QPointF(21, 7.5) << QPointF(21, 20) << QPointF(2.5, 20));
             line_pen(p, kBlue, 1.8);
             p.drawLine(QPointF(6, 17), QPointF(17, 11));
         }},
        {"feature", [](QPainter &p) {
             fill(p, QColor(236, 176, 60));
             p.drawPolygon(QPolygonF() << QPointF(12, 3) << QPointF(21, 12) << QPointF(12, 21) << QPointF(3, 12));
         }},
    };
    return table;
}

} // namespace

// The padlock in the lower left corner: closed (an element with no history behind it) or open and green (it follows a source).
void padlock(QPainter &p, bool open) {
    const QColor body = open ? QColor(70, 190, 90) : QColor(240, 160, 30);
    const QColor edge = open ? QColor(20, 90, 40) : QColor(90, 60, 0);
    QPainterPath shackle;
    if (open) {
        // swung out to the left, one leg free of the body
        shackle.moveTo(4.4, 18);
        shackle.lineTo(4.4, 14.6);
        shackle.arcTo(QRectF(0.9, 12.6, 3.5, 4.0), 0, 180);
        shackle.lineTo(0.9, 16.6);
    } else {
        shackle.moveTo(2.2, 18);
        shackle.lineTo(2.2, 16.2);
        shackle.arcTo(QRectF(2.2, 13.8, 4.6, 4.8), 180, -180);
        shackle.lineTo(6.8, 18);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(edge, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(shackle);
    p.setPen(QPen(body, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(shackle);
    const QRectF box(open ? 2.4 : 0.6, 17.4, 7.8, 6.2);
    p.setPen(QPen(edge, 0.8));
    p.setBrush(body);
    p.drawRoundedRect(box, 1.2, 1.2);
    p.setPen(Qt::NoPen);
    p.setBrush(edge);
    p.drawEllipse(QPointF(box.center().x(), box.center().y() - 0.5), 1.0, 1.0);
    p.drawRect(QRectF(box.center().x() - 0.45, box.center().y() - 0.4, 0.9, 2.0));
}

namespace {
QHash<qint64, QString> &icon_keys() {
    static QHash<qint64, QString> keys;
    return keys;
}
} // namespace

void name_toolbar_icon(const QIcon &icon, const QString &key) {
    icon_keys().insert(icon.cacheKey(), key);
}

QStringList toolbar_icon_keys() {
    QStringList keys = drawings().keys();
    keys.sort();
    return keys;
}

QString toolbar_icon_key(const QIcon &icon) {
    return icon.isNull() ? QString() : icon_keys().value(icon.cacheKey());
}

QIcon toolbar_icon(const QString &key) {
    // An element with a sign - imported or pasted without a link (a closed padlock), following a source (an open green one) - is its own
    // drawing, made a little smaller and moved up to the right so that the padlock covers none of it.
    QString sign;
    QString base = key;
    for (const QString suffix : {QStringLiteral("_dead"), QStringLiteral("_link"), QStringLiteral("_extlink"), QStringLiteral("_extstale"), QStringLiteral("_extbroken")}) {
        if (key.endsWith(suffix)) {
            sign = suffix;
            base = key.left(key.size() - suffix.size());
        }
    }
    if (base == QLatin1String("solid")) {
        base = sign == QLatin1String("_dead") ? QStringLiteral("solid_dead") : QStringLiteral("solid_link");
    }
    const auto found = drawings().constFind(base);
    if (found == drawings().constEnd()) {
        return QIcon();
    }
    const double ratio = QGuiApplication::primaryScreen() != nullptr
                             ? QGuiApplication::primaryScreen()->devicePixelRatio()
                             : 1.0;
    QIcon icon;
    for (const double scale : {1.0, ratio > 1.0 ? ratio : 2.0}) {
        const int side = int(24 * scale + 0.5);
        QPixmap pixmap(side, side);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(scale, scale);
        if (sign.isEmpty()) {
            (*found)(painter);
        } else {
            painter.save();
            painter.translate(7.2, 0.0);
            painter.scale(0.7, 0.7);
            (*found)(painter);
            painter.restore();
            painter.save();
            painter.translate(0.0, 24.0);   // grown from the lower left corner
            painter.scale(1.25, 1.25);
            painter.translate(0.0, -24.0);
            padlock(painter, sign != QLatin1String("_dead"));
            painter.restore();
            if (sign == QLatin1String("_extstale")) {
                // the source has changed since: a red dot
                painter.setPen(Qt::NoPen);
                painter.setBrush(kRed);
                painter.drawEllipse(QPointF(20.5, 20.5), 3.0, 3.0);
            } else if (sign == QLatin1String("_extbroken")) {
                // the file or the reference is gone: a red cross
                painter.setPen(QPen(kRed, 2.0, Qt::SolidLine, Qt::RoundCap));
                painter.drawLine(QPointF(16, 17), QPointF(22, 23));
                painter.drawLine(QPointF(22, 17), QPointF(16, 23));
            }
        }
        painter.end();
        pixmap.setDevicePixelRatio(1.0);
        icon.addPixmap(pixmap);
    }
    // The disabled look is Qt's own: it greys the same drawing.
    icon_keys().insert(icon.cacheKey(), key);
    return icon;
}

} // namespace cadcat
