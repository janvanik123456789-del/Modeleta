// SPDX-License-Identifier: MIT
#include "Envelope.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QLocale>

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <random>

namespace modeleta {

namespace {

constexpr double kPi = 3.14159265358979323846;

QString tr_env(const char *text) {
    return QCoreApplication::translate("ui", text);
}

struct P2 {
    double x, y;
};

// Two unit vectors completing n to a right-handed frame.
void frame_of(const gp_XYZ &n, gp_XYZ &u, gp_XYZ &v) {
    const gp_XYZ a = std::abs(n.X()) < 0.9 ? gp_XYZ(1, 0, 0) : gp_XYZ(0, 1, 0);
    u = n.Crossed(a);
    u.Normalize();
    v = n.Crossed(u);
}

// Convex hull in 2D (Andrew's monotone chain), counter-clockwise.
std::vector<P2> hull_2d(std::vector<P2> points) {
    std::sort(points.begin(), points.end(), [](const P2 &a, const P2 &b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    if (points.size() < 3) {
        return points;
    }
    const auto turn = [](const P2 &o, const P2 &a, const P2 &b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<P2> hull(2 * points.size());
    std::size_t k = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        while (k >= 2 && turn(hull[k - 2], hull[k - 1], points[i]) <= 1e-12) {
            --k;
        }
        hull[k++] = points[i];
    }
    for (std::size_t i = points.size() - 1, lower = k + 1; i > 0; --i) {
        while (k >= lower && turn(hull[k - 2], hull[k - 1], points[i - 1]) <= 1e-12) {
            --k;
        }
        hull[k++] = points[i - 1];
    }
    hull.resize(k - 1);
    return hull;
}

struct Rect {
    double w = 0, h = 0, angle = 0, cx = 0, cy = 0;
};

// Smallest rectangle around a convex polygon: one side lies on an edge of it.
Rect min_rectangle(const std::vector<P2> &hull) {
    Rect best;
    double area = 1e300;
    const std::size_t n = hull.size();
    // A round outline has thousands of edges: every few degrees of them is enough, the turning afterwards does the rest.
    const std::size_t step = std::max<std::size_t>(1, n / 180);
    for (std::size_t i = 0; i < n; i += step) {
        const P2 &a = hull[i], &b = hull[(i + 1) % n];
        const double angle = std::atan2(b.y - a.y, b.x - a.x), c = std::cos(angle), s = std::sin(angle);
        double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
        for (const P2 &p : hull) {
            const double u = p.x * c + p.y * s, v = -p.x * s + p.y * c;
            u0 = std::min(u0, u);
            u1 = std::max(u1, u);
            v0 = std::min(v0, v);
            v1 = std::max(v1, v);
        }
        if ((u1 - u0) * (v1 - v0) < area - 1e-9) {
            area = (u1 - u0) * (v1 - v0);
            const double cu = (u0 + u1) / 2, cv = (v0 + v1) / 2;
            best = {u1 - u0, v1 - v0, angle, cu * c - cv * s, cu * s + cv * c};
        }
    }
    return best;
}

struct Circle {
    double x = 0, y = 0, r = -1;
    bool holds(const P2 &p) const { return std::hypot(p.x - x, p.y - y) <= r + 1e-7; }
};

Circle of_two(const P2 &a, const P2 &b) {
    return {(a.x + b.x) / 2, (a.y + b.y) / 2, std::hypot(a.x - b.x, a.y - b.y) / 2};
}

Circle of_three(const P2 &a, const P2 &b, const P2 &c) {
    const double d = 2 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
    if (std::abs(d) < 1e-12) {
        Circle widest = of_two(a, b);
        for (const Circle &other : {of_two(a, c), of_two(b, c)}) {
            if (other.r > widest.r) {
                widest = other;
            }
        }
        return widest;
    }
    const double a2 = a.x * a.x + a.y * a.y, b2 = b.x * b.x + b.y * b.y, c2 = c.x * c.x + c.y * c.y;
    const double x = (a2 * (b.y - c.y) + b2 * (c.y - a.y) + c2 * (a.y - b.y)) / d;
    const double y = (a2 * (c.x - b.x) + b2 * (a.x - c.x) + c2 * (b.x - a.x)) / d;
    return {x, y, std::hypot(a.x - x, a.y - y)};
}

// Smallest circle around 2D points (Welzl, iterative, shuffled with a fixed seed: the same part, the same answer).
Circle min_circle(std::vector<P2> points) {
    std::mt19937 random(1);
    std::shuffle(points.begin(), points.end(), random);
    Circle c;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (c.r >= 0 && c.holds(points[i])) {
            continue;
        }
        c = {points[i].x, points[i].y, 0};
        for (std::size_t j = 0; j < i; ++j) {
            if (c.holds(points[j])) {
                continue;
            }
            c = of_two(points[i], points[j]);
            for (std::size_t k = 0; k < j; ++k) {
                if (!c.holds(points[k])) {
                    c = of_three(points[i], points[j], points[k]);
                }
            }
        }
    }
    return c;
}

// The circle through the curved part of a convex outline: least squares over its corners, each weighted by the short
// edges beside it (a long edge is a straight cut, not the arc), the corners far off it dropped and fitted again.
bool arc_centre(const std::vector<P2> &hull, P2 &centre) {
    const std::size_t n = hull.size();
    if (n < 8) {
        return false;
    }
    double around = 0;
    std::vector<double> edge(n);
    for (std::size_t i = 0; i < n; ++i) {
        edge[i] = std::hypot(hull[(i + 1) % n].x - hull[i].x, hull[(i + 1) % n].y - hull[i].y);
        around += edge[i];
    }
    std::vector<double> weight(n, 0);
    double curved = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (edge[i] < 0.05 * around) {
            weight[i] += edge[i] / 2;
            weight[(i + 1) % n] += edge[i] / 2;
            curved += edge[i];
        }
    }
    if (curved < 0.25 * around) {
        return false;
    }
    double mx = 0, my = 0, total = 0;
    for (std::size_t i = 0; i < n; ++i) {
        mx += hull[i].x * weight[i];
        my += hull[i].y * weight[i];
        total += weight[i];
    }
    mx /= total;
    my /= total;
    std::vector<double> used = weight;
    for (int pass = 0; pass < 6; ++pass) {
        // x^2 + y^2 = 2 a x + 2 b y + c around the mean.
        double m[3][4] = {{0}};
        for (std::size_t i = 0; i < n; ++i) {
            const double x = hull[i].x - mx, y = hull[i].y - my, row[3] = {2 * x, 2 * y, 1}, z = x * x + y * y;
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    m[r][c] += used[i] * row[r] * row[c];
                }
                m[r][3] += used[i] * row[r] * z;
            }
        }
        for (int c = 0; c < 3; ++c) {
            if (std::abs(m[c][c]) < 1e-9) {
                return false;
            }
            for (int r = 0; r < 3; ++r) {
                if (r != c) {
                    const double f = m[r][c] / m[c][c];
                    for (int k = c; k < 4; ++k) {
                        m[r][k] -= f * m[c][k];
                    }
                }
            }
        }
        const double a = m[0][3] / m[0][0], b = m[1][3] / m[1][1], c = m[2][3] / m[2][2];
        const double radius = std::sqrt(std::max(0.0, c + a * a + b * b));
        centre = {a + mx, b + my};
        std::vector<double> off;
        for (std::size_t i = 0; i < n; ++i) {
            if (weight[i] > 0) {
                off.push_back(std::abs(std::hypot(hull[i].x - centre.x, hull[i].y - centre.y) - radius));
            }
        }
        std::nth_element(off.begin(), off.begin() + off.size() / 2, off.end());
        const double limit = std::max(3 * off[off.size() / 2], 1e-4 * radius);
        for (std::size_t i = 0; i < n; ++i) {
            used[i] = std::abs(std::hypot(hull[i].x - centre.x, hull[i].y - centre.y) - radius) <= limit ? weight[i] : 0;
        }
    }
    return true;
}

// The envelope with a face (a box) or the axis (a cylinder) square to / along n, and its volume.
Envelope along(const std::vector<gp_Pnt> &points, gp_XYZ n, bool cylinder, double &volume) {
    n.Normalize();
    gp_XYZ u, v;
    frame_of(n, u, v);
    std::vector<P2> flat;
    flat.reserve(points.size());
    double z0 = 1e300, z1 = -1e300;
    for (const gp_Pnt &p : points) {
        flat.push_back({p.XYZ().Dot(u), p.XYZ().Dot(v)});
        const double z = p.XYZ().Dot(n);
        z0 = std::min(z0, z);
        z1 = std::max(z1, z);
    }
    const std::vector<P2> hull = hull_2d(std::move(flat));
    Envelope e;
    e.cylinder = cylinder;
    if (cylinder) {
        const Circle c = min_circle(hull);
        e.size = {z1 - z0, 2 * std::max(0.0, c.r), 0};
        e.center = gp_Pnt(u * c.x + v * c.y + n * ((z0 + z1) / 2));
        e.axes = {gp_Dir(n), gp_Dir(u), gp_Dir(v)};
        volume = kPi * c.r * c.r * (z1 - z0);
        return e;
    }
    const Rect r = min_rectangle(hull);
    const gp_XYZ ax = u * std::cos(r.angle) + v * std::sin(r.angle), ay = u * -std::sin(r.angle) + v * std::cos(r.angle);
    e.center = gp_Pnt(u * r.cx + v * r.cy + n * ((z0 + z1) / 2));
    e.size = {r.w, r.h, z1 - z0};
    e.axes = {gp_Dir(ax), gp_Dir(ay), gp_Dir(n)};
    volume = r.w * r.h * (z1 - z0);
    return e;
}

// The directions of the largest flat areas (both orientations of a face count as one).
std::vector<gp_XYZ> face_directions(const EnvelopeMesh &mesh) {
    struct Bucket {
        gp_XYZ sum{0, 0, 0};
        double area = 0;
    };
    std::map<std::array<int, 3>, Bucket> buckets;
    for (const auto &t : mesh.triangles) {
        const gp_XYZ a = mesh.points[t[0]].XYZ();
        gp_XYZ n = (mesh.points[t[1]].XYZ() - a).Crossed(mesh.points[t[2]].XYZ() - a);
        const double length = n.Modulus();
        if (length < 1e-12) {
            continue;
        }
        n /= length;
        const double first = std::abs(n.X()) > 1e-6 ? n.X() : std::abs(n.Y()) > 1e-6 ? n.Y() : n.Z();
        if (first < 0) {
            n.Reverse();
        }
        Bucket &b = buckets[{int(std::lround(n.X() * 40)), int(std::lround(n.Y() * 40)), int(std::lround(n.Z() * 40))}];
        b.sum += n * (length / 2);
        b.area += length / 2;
    }
    std::vector<Bucket> list;
    for (const auto &entry : buckets) {
        list.push_back(entry.second);
    }
    std::sort(list.begin(), list.end(), [](const Bucket &a, const Bucket &b) { return a.area > b.area; });
    std::vector<gp_XYZ> out;
    for (std::size_t i = 0; i < list.size() && i < 12; ++i) {
        if (list[i].sum.Modulus() > 1e-12) {
            out.push_back(list[i].sum);
        }
    }
    return out;
}

// The principal axes of the points (eigenvectors of their covariance), by Jacobi rotations.
std::vector<gp_XYZ> principal_axes(const std::vector<gp_Pnt> &points) {
    gp_XYZ mean(0, 0, 0);
    for (const gp_Pnt &p : points) {
        mean += p.XYZ();
    }
    mean /= double(points.size());
    double m[3][3] = {{0}}, v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const gp_Pnt &p : points) {
        const gp_XYZ d = p.XYZ() - mean;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                m[i][j] += d.Coord(i + 1) * d.Coord(j + 1) / double(points.size());
            }
        }
    }
    for (int sweep = 0; sweep < 50; ++sweep) {
        for (int p = 0; p < 3; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(m[p][q]) < 1e-14) {
                    continue;
                }
                const double theta = (m[q][q] - m[p][p]) / (2 * m[p][q]);
                const double t = (theta < 0 ? -1.0 : 1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {
                    const double kp = m[k][p], kq = m[k][q];
                    m[k][p] = c * kp - s * kq;
                    m[k][q] = s * kp + c * kq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double pk = m[p][k], qk = m[q][k];
                    m[p][k] = c * pk - s * qk;
                    m[q][k] = s * pk + c * qk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double kp = v[k][p], kq = v[k][q];
                    v[k][p] = c * kp - s * kq;
                    v[k][q] = s * kp + c * kq;
                }
            }
        }
    }
    return {gp_XYZ(v[0][0], v[1][0], v[2][0]), gp_XYZ(v[0][1], v[1][1], v[2][1]), gp_XYZ(v[0][2], v[1][2], v[2][2])};
}

// The points that reach farthest in many directions: near enough the convex hull to search on. The answer is then
// worked out from all of them.
std::vector<gp_Pnt> outline_of(const std::vector<gp_Pnt> &points) {
    constexpr int kDirections = 1200;
    if (points.size() <= 3 * kDirections) {
        return points;
    }
    std::vector<std::size_t> picked;
    for (int i = 0; i < kDirections; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / kDirections, r = std::sqrt(1.0 - z * z), a = i * kPi * (3.0 - std::sqrt(5.0));
        const gp_XYZ d(r * std::cos(a), r * std::sin(a), z);
        std::size_t far = 0;
        double best = -1e300;
        for (std::size_t k = 0; k < points.size(); ++k) {
            const double at = points[k].XYZ().Dot(d);
            if (at > best) {
                best = at;
                far = k;
            }
        }
        picked.push_back(far);
    }
    std::sort(picked.begin(), picked.end());
    picked.erase(std::unique(picked.begin(), picked.end()), picked.end());
    std::vector<gp_Pnt> out;
    for (const std::size_t k : picked) {
        out.push_back(points[k]);
    }
    return out;
}

} // namespace

EnvelopeMesh envelope_mesh(const std::vector<TopoDS_Shape> &shapes) {
    EnvelopeMesh out;
    for (const TopoDS_Shape &shape : shapes) {
        for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
            TopLoc_Location location;
            const Handle(Poly_Triangulation) mesh = BRep_Tool::Triangulation(TopoDS::Face(face.Current()), location);
            if (mesh.IsNull()) {
                continue;
            }
            const int base = int(out.points.size());
            for (int i = 1; i <= mesh->NbNodes(); ++i) {
                out.points.push_back(mesh->Node(i).Transformed(location.Transformation()));
            }
            for (int t = 1; t <= mesh->NbTriangles(); ++t) {
                int a = 0, b = 0, c = 0;
                mesh->Triangle(t).Get(a, b, c);
                out.triangles.push_back({base + a - 1, base + b - 1, base + c - 1});
            }
        }
    }
    return out;
}

Envelope best_envelope(const EnvelopeMesh &mesh, bool cylinder) {
    Envelope best;
    best.cylinder = cylinder;
    if (mesh.points.empty()) {
        return best;
    }
    const std::vector<gp_Pnt> outline = outline_of(mesh.points);
    std::vector<gp_XYZ> candidates = face_directions(mesh);
    for (const gp_XYZ &axis : principal_axes(outline)) {
        candidates.push_back(axis);
    }
    candidates.push_back(gp_XYZ(1, 0, 0));
    candidates.push_back(gp_XYZ(0, 1, 0));
    candidates.push_back(gp_XYZ(0, 0, 1));
    gp_XYZ direction(0, 0, 1);
    double smallest = 1e300;
    for (const gp_XYZ &n : candidates) {
        double volume = 0;
        along(outline, n, cylinder, volume);
        if (volume < smallest - 1e-9) {
            smallest = volume;
            direction = n;
        }
    }
    // Turned in ever smaller steps while it gets smaller: a scan has no face exactly flat.
    direction.Normalize();
    for (double step = 8.0 * kPi / 180.0; step > 0.02 * kPi / 180.0; step /= 2) {
        for (int moves = 0; moves < 20; ++moves) {
            gp_XYZ u, v;
            frame_of(direction, u, v);
            bool moved = false;
            for (const gp_XYZ &side : {u, u * -1.0, v, v * -1.0}) {
                gp_XYZ n = direction * std::cos(step) + side * std::sin(step);
                n.Normalize();
                double volume = 0;
                along(outline, n, cylinder, volume);
                if (volume < smallest * (1 - 1e-7)) {
                    smallest = volume;
                    direction = n;
                    moved = true;
                    break;
                }
            }
            if (!moved) {
                break;
            }
        }
    }
    double volume = 0;
    best = along(mesh.points, direction, cylinder, volume);   // on all the points: nothing sticks out
    if (!cylinder) {
        // The edges longest first, the frame kept right-handed.
        std::array<int, 3> order{0, 1, 2};
        std::sort(order.begin(), order.end(), [&best](int a, int b) { return best.size[a] > best.size[b]; });
        Envelope sorted = best;
        for (int i = 0; i < 3; ++i) {
            sorted.axes[i] = best.axes[order[i]];
            sorted.size[i] = best.size[order[i]];
        }
        if (sorted.axes[0].XYZ().Crossed(sorted.axes[1].XYZ()).Dot(sorted.axes[2].XYZ()) < 0) {
            sorted.axes[2].Reverse();
        }
        best = sorted;
    }
    return best;
}

Envelope arc_envelope(const EnvelopeMesh &mesh) {
    Envelope e = best_envelope(mesh, true);
    if (mesh.points.empty()) {
        return e;
    }
    const gp_XYZ n = e.axes[0].XYZ();
    gp_XYZ u, v;
    frame_of(n, u, v);
    std::vector<P2> flat;
    flat.reserve(mesh.points.size());
    for (const gp_Pnt &p : mesh.points) {
        flat.push_back({p.XYZ().Dot(u), p.XYZ().Dot(v)});
    }
    const std::vector<P2> hull = hull_2d(std::move(flat));
    P2 c{0, 0};
    if (!arc_centre(hull, c)) {
        return e;
    }
    double r = 0;
    for (const P2 &p : hull) {
        r = std::max(r, std::hypot(p.x - c.x, p.y - c.y));
    }
    e.center = gp_Pnt(u * c.x + v * c.y + n * e.center.XYZ().Dot(n));
    e.size[1] = 2 * r;
    e.axes = {gp_Dir(n), gp_Dir(u), gp_Dir(v)};
    return e;
}

std::vector<MeasureRow> envelope_rows(const Envelope &e) {
    std::vector<MeasureRow> rows;
    if (e.size[0] <= 0 && e.size[1] <= 0) {
        return rows;
    }
    const auto corner = [&e](double a, double b, double c) {
        return gp_Pnt(e.center.XYZ() + e.axes[0].XYZ() * a + e.axes[1].XYZ() * b + e.axes[2].XYZ() * c);
    };
    double volume = 0;
    if (e.cylinder) {
        const double length = e.size[0], d = e.size[1];
        rows.push_back({tr_env("Diameter"), mm(d), corner(0, -d / 2, 0), corner(0, d / 2, 0)});
        rows.push_back({tr_env("Length"), mm(length), corner(-length / 2, 0, 0), corner(length / 2, 0, 0)});
        volume = kPi * d * d / 4 * length;
    } else {
        const char *names[3] = {"Length", "Width", "Height"};
        const double h[3] = {e.size[0] / 2, e.size[1] / 2, e.size[2] / 2};
        const gp_Pnt low = corner(-h[0], -h[1], -h[2]);
        for (int i = 0; i < 3; ++i) {
            const gp_Pnt to(low.XYZ() + e.axes[i].XYZ() * e.size[i]);
            rows.push_back({tr_env(names[i]), mm(e.size[i]), low, to});
        }
        volume = e.size[0] * e.size[1] * e.size[2];
    }
    rows.push_back({tr_env("Envelope volume"), QStringLiteral("%1 cm³").arg(QLocale().toString(volume / 1000.0, 'f', 1)), std::nullopt, std::nullopt});
    return rows;
}

std::vector<std::array<gp_Pnt, 2>> envelope_lines(const Envelope &e) {
    std::vector<std::array<gp_Pnt, 2>> lines;
    if (e.cylinder) {
        const double half = e.size[0] / 2, r = e.size[1] / 2;
        const auto at = [&e, r](double z, double angle) {
            return gp_Pnt(e.center.XYZ() + e.axes[0].XYZ() * z + e.axes[1].XYZ() * (r * std::cos(angle)) + e.axes[2].XYZ() * (r * std::sin(angle)));
        };
        constexpr int kSides = 48;
        for (int i = 0; i < kSides; ++i) {
            const double a = 2 * kPi * i / kSides, b = 2 * kPi * (i + 1) / kSides;
            lines.push_back({at(-half, a), at(-half, b)});
            lines.push_back({at(half, a), at(half, b)});
        }
        for (int i = 0; i < 4; ++i) {
            const double a = kPi / 2 * i;
            lines.push_back({at(-half, a), at(half, a)});
        }
        return lines;
    }
    const auto corner = [&e](int i) {
        gp_XYZ p = e.center.XYZ();
        for (int k = 0; k < 3; ++k) {
            p += e.axes[k].XYZ() * ((i >> k & 1 ? 0.5 : -0.5) * e.size[k]);
        }
        return gp_Pnt(p);
    };
    // The first three are the edges along the box's three axes, from one corner.
    const int edges[12][2] = {{0, 1}, {0, 2}, {0, 4}, {1, 3}, {1, 5}, {2, 3}, {2, 6}, {4, 5}, {4, 6}, {3, 7}, {5, 7}, {6, 7}};
    for (const auto &edge : edges) {
        lines.push_back({corner(edge[0]), corner(edge[1])});
    }
    return lines;
}

TopoDS_Shape envelope_solid(const Envelope &e) {
    if (e.size[0] <= 1e-6 || e.size[1] <= 1e-6 || (!e.cylinder && e.size[2] <= 1e-6)) {
        return {};
    }
    if (e.cylinder) {
        const gp_Pnt base(e.center.XYZ() - e.axes[0].XYZ() * (e.size[0] / 2));
        return BRepPrimAPI_MakeCylinder(gp_Ax2(base, e.axes[0], e.axes[1]), e.size[1] / 2, e.size[0]).Shape();
    }
    gp_XYZ corner = e.center.XYZ();
    for (int k = 0; k < 3; ++k) {
        corner -= e.axes[k].XYZ() * (e.size[k] / 2);
    }
    return BRepPrimAPI_MakeBox(gp_Ax2(gp_Pnt(corner), e.axes[2], e.axes[0]), e.size[0], e.size[1], e.size[2]).Shape();
}

bool write_envelope_stl(const Envelope &e, const QString &path) {
    if (e.size[0] <= 1e-6 || e.size[1] <= 1e-6 || (!e.cylinder && e.size[2] <= 1e-6)) {
        return false;
    }
    std::vector<std::array<gp_XYZ, 3>> triangles;
    if (e.cylinder) {
        constexpr int kSides = 180;
        const double half = e.size[0] / 2, r = e.size[1] / 2;
        const gp_XYZ axis = e.axes[0].XYZ(), u = e.axes[1].XYZ(), v = axis.Crossed(u);
        const gp_XYZ low = e.center.XYZ() - axis * half, high = e.center.XYZ() + axis * half;
        for (int i = 0; i < kSides; ++i) {
            const double a = 2 * kPi * i / kSides, b = 2 * kPi * (i + 1) / kSides;
            const gp_XYZ p = u * (r * std::cos(a)) + v * (r * std::sin(a)), q = u * (r * std::cos(b)) + v * (r * std::sin(b));
            triangles.push_back({low + p, low + q, high + q});
            triangles.push_back({low + p, high + q, high + p});
            triangles.push_back({low, low + q, low + p});
            triangles.push_back({high, high + p, high + q});
        }
    } else {
        std::array<gp_XYZ, 8> c;
        for (int i = 0; i < 8; ++i) {
            c[i] = e.center.XYZ();
            for (int k = 0; k < 3; ++k) {
                c[i] += e.axes[k].XYZ() * ((i >> k & 1 ? 0.5 : -0.5) * e.size[k]);
            }
        }
        const int faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        for (const auto &f : faces) {
            triangles.push_back({c[f[0]], c[f[1]], c[f[2]]});
            triangles.push_back({c[f[0]], c[f[2]], c[f[3]]});
        }
        // Left-handed axes would turn every triangle inside out.
        if (e.axes[0].XYZ().Crossed(e.axes[1].XYZ()).Dot(e.axes[2].XYZ()) < 0) {
            for (auto &t : triangles) {
                std::swap(t[1], t[2]);
            }
        }
    }
    QByteArray data(80, '\0');
    const auto put = [&data](const auto &value) { data.append(reinterpret_cast<const char *>(&value), sizeof(value)); };
    put(quint32(triangles.size()));
    for (const auto &t : triangles) {
        gp_XYZ n = (t[1] - t[0]).Crossed(t[2] - t[0]);
        if (n.Modulus() > 1e-12) {
            n.Normalize();
        }
        for (const gp_XYZ &p : {n, t[0], t[1], t[2]}) {
            put(float(p.X()));
            put(float(p.Y()));
            put(float(p.Z()));
        }
        put(quint16(0));
    }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

namespace {

// The plane through all the points given: false with fewer than three, or with all on one line.
bool plane_through(const std::vector<gp_Pnt> &points, const gp_Vec &towards, FittedPlane &plane) {
    if (points.size() < 3) {
        return false;
    }
    gp_XYZ mean(0, 0, 0);
    for (const gp_Pnt &p : points) {
        mean += p.XYZ();
    }
    mean /= double(points.size());
    // The three principal directions by how far the points spread along them: the least is the normal.
    std::vector<std::pair<double, gp_XYZ>> spread;
    for (const gp_XYZ &axis : principal_axes(points)) {
        double sum = 0;
        for (const gp_Pnt &p : points) {
            const double at = (p.XYZ() - mean).Dot(axis);
            sum += at * at;
        }
        spread.push_back({sum / double(points.size()), axis});
    }
    std::sort(spread.begin(), spread.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    if (spread[1].first < 1e-8 || spread[1].first < 1e-6 * spread[2].first) {
        return false;   // on one line: any plane through it would do
    }
    gp_XYZ n = spread[0].second;
    n.Normalize();
    if (n.Dot(towards.XYZ()) < 0) {
        n.Reverse();
    }
    double low = 0, high = 0;
    for (const gp_Pnt &p : points) {
        const double at = (p.XYZ() - mean).Dot(n);
        low = std::min(low, at);
        high = std::max(high, at);
    }
    plane.centre = gp_Pnt(mean + n * ((low + high) / 2));   // the middle of the band
    plane.normal = gp_Dir(n);
    plane.flatness = high - low;
    plane.points = points;
    return true;
}

double from_plane(const FittedPlane &plane, const gp_Pnt &point) {
    return (point.XYZ() - plane.centre.XYZ()).Dot(plane.normal.XYZ());
}

} // namespace

bool fit_plane(const std::vector<gp_Pnt> &points, const gp_Vec &towards, FittedPlane &plane) {
    // Nothing is left out while all the points lie in a band no wider than the floor (the noise of a scan): then one
    // corner can look far from the plane of the others only because that plane is carried out to it. In a wider band a
    // point goes when it stands farther from the plane of the others than three times their band and than the floor;
    // of such points the one without which the others are flattest, at most a third of all.
    constexpr double kFloor = 0.05;   // mm
    std::vector<gp_Pnt> kept = points, left;
    double left_by = 0;
    while (kept.size() >= 5 && left.size() < points.size() / 3) {
        FittedPlane all;
        if (!plane_through(kept, towards, all) || all.flatness <= kFloor) {
            break;
        }
        std::size_t worst = kept.size();
        double most = 0, flattest = 0;
        for (std::size_t i = 0; i < kept.size(); ++i) {
            std::vector<gp_Pnt> others = kept;
            others.erase(others.begin() + i);
            FittedPlane without;
            if (!plane_through(others, towards, without)) {
                continue;
            }
            const double off = std::abs(from_plane(without, kept[i]));
            if (off > std::max(3 * without.flatness, kFloor) && (worst == kept.size() || without.flatness < flattest)) {
                flattest = without.flatness;
                most = off;
                worst = i;
            }
        }
        if (worst == kept.size()) {
            break;
        }
        left.push_back(kept[worst]);
        left_by = std::max(left_by, most);
        kept.erase(kept.begin() + worst);
    }
    if (!plane_through(kept, towards, plane)) {
        return false;
    }
    plane.left_out = left;
    plane.left_out_by = left_by;
    return true;
}

bool fit_parallel_plane(const FittedPlane &base, const std::vector<gp_Pnt> &points, FittedPlane &plane) {
    constexpr double kFloor = 0.05;   // mm, as for a free plane
    if (points.empty()) {
        return false;
    }
    const gp_XYZ n = base.normal.XYZ();
    std::vector<double> heights;
    for (const gp_Pnt &p : points) {
        heights.push_back(p.XYZ().Dot(n));
    }
    std::vector<double> sorted = heights;
    std::sort(sorted.begin(), sorted.end());
    const double middle = (sorted[(sorted.size() - 1) / 2] + sorted[sorted.size() / 2]) / 2;
    std::vector<double> off;
    for (const double h : heights) {
        off.push_back(std::abs(h - middle));
    }
    std::vector<double> ranked = off;
    std::sort(ranked.begin(), ranked.end());
    const double limit = std::max(3 * ranked[(ranked.size() - 1) / 2], kFloor);
    plane = FittedPlane();
    plane.parallel = true;
    plane.normal = base.normal;
    const bool filter = points.size() >= 3 && sorted.back() - sorted.front() > kFloor;
    double low = 1e300, high = -1e300;
    gp_XYZ mean(0, 0, 0);
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (filter && off[i] > limit) {
            plane.left_out.push_back(points[i]);
            plane.left_out_by = std::max(plane.left_out_by, off[i]);
            continue;
        }
        plane.points.push_back(points[i]);
        mean += points[i].XYZ();
        low = std::min(low, heights[i]);
        high = std::max(high, heights[i]);
    }
    if (plane.points.empty()) {
        return false;
    }
    mean /= double(plane.points.size());
    plane.centre = gp_Pnt(mean + n * ((low + high) / 2 - mean.Dot(n)));
    plane.flatness = high - low;
    return true;
}

std::vector<MeasureRow> plane_rows(const FittedPlane &plane) {
    std::vector<MeasureRow> rows;
    rows.push_back({tr_env("Points of the plane"), QString::number(plane.points.size()), std::nullopt, std::nullopt});
    // Three points always lie on their plane: nothing tells how flat the place is.
    rows.push_back({tr_env("Flatness"), plane.points.size() == 3 ? tr_env("needs a fourth point") : mm(plane.flatness),
                    std::nullopt, std::nullopt});
    if (!plane.left_out.empty()) {
        rows.push_back({tr_env("Points left out"), QString::number(plane.left_out.size()), std::nullopt, std::nullopt});
        rows.push_back({tr_env("Farthest of them"), mm(plane.left_out_by), std::nullopt, std::nullopt});
    }
    return rows;
}

std::vector<MeasureRow> plane_point_rows(const FittedPlane &plane, const gp_Pnt &point) {
    const double d = from_plane(plane, point);
    const gp_Pnt foot(point.XYZ() - plane.normal.XYZ() * d);
    std::vector<MeasureRow> rows;
    const QString name = tr_env(d >= 0 ? "Distance above the plane" : "Distance below the plane");
    QString value = mm(std::abs(d));
    if (plane.points.size() > 3) {
        value += QStringLiteral("  \u00B1%1").arg(QLocale().toString(plane.flatness / 2, 'f', 3));
    }
    rows.push_back({name, value, foot, point});
    for (MeasureRow &row : plane_rows(plane)) {
        rows.push_back(row);
    }
    return rows;
}

std::vector<MeasureRow> plane_plane_rows(const FittedPlane &first, const FittedPlane &second) {
    const double angle = std::acos(std::min(1.0, std::abs(first.normal.XYZ().Dot(second.normal.XYZ())))) * 180.0 / kPi;
    std::vector<MeasureRow> rows;
    if (second.parallel) {
        // The dimension first: from the middle of the second plane square to the first.
        const double d = from_plane(first, second.centre);
        QString value = mm(std::abs(d));
        if (first.points.size() > 3) {
            // Each plane's points stand at most half its flatness from it.
            value += QStringLiteral("  \u00B1%1").arg(QLocale().toString((first.flatness + second.flatness) / 2, 'f', 3));
        }
        rows.push_back({tr_env("Distance between the planes"), value,
                        gp_Pnt(second.centre.XYZ() - first.normal.XYZ() * d), second.centre});
        if (first.points.size() > 3) {
            rows.push_back({tr_env("Flatness of the first"), mm(first.flatness), std::nullopt, std::nullopt});
        }
        if (second.points.size() > 1) {
            rows.push_back({tr_env("Flatness of the second"), mm(second.flatness), std::nullopt, std::nullopt});
        }
        const std::size_t left = first.left_out.size() + second.left_out.size();
        if (left > 0) {
            rows.push_back({tr_env("Points left out"), QString::number(left), std::nullopt, std::nullopt});
            rows.push_back({tr_env("Farthest of them"), mm(std::max(first.left_out_by, second.left_out_by)), std::nullopt,
                            std::nullopt});
        }
        return rows;
    }
    rows.push_back({tr_env("Angle between the planes"), degrees(angle), std::nullopt, std::nullopt});
    const bool sure = first.points.size() > 3 && second.points.size() > 3;
    if (angle < 1.0) {
        const double d = from_plane(first, second.centre);
        QString value = mm(std::abs(d));
        if (sure) {
            value += QStringLiteral("  \u00B1%1").arg(QLocale().toString((first.flatness + second.flatness) / 2, 'f', 3));
        }
        rows.push_back({tr_env("Distance between the planes"), value,
                        gp_Pnt(second.centre.XYZ() - first.normal.XYZ() * d), second.centre});
    }
    if (sure) {
        rows.push_back({tr_env("Flatness of the first"), mm(first.flatness), std::nullopt, std::nullopt});
        rows.push_back({tr_env("Flatness of the second"), mm(second.flatness), std::nullopt, std::nullopt});
    }
    return rows;
}

TopoDS_Shape plane_face(const FittedPlane &plane, const std::vector<gp_Pnt> &also) {
    const gp_Ax3 frame(plane.centre, plane.normal);
    const gp_XYZ u = frame.XDirection().XYZ(), v = frame.YDirection().XYZ();
    double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    std::vector<gp_Pnt> spanned = plane.points;
    spanned.insert(spanned.end(), also.begin(), also.end());
    for (const gp_Pnt &p : spanned) {
        const gp_XYZ d = p.XYZ() - plane.centre.XYZ();
        u0 = std::min(u0, d.Dot(u));
        u1 = std::max(u1, d.Dot(u));
        v0 = std::min(v0, d.Dot(v));
        v1 = std::max(v1, d.Dot(v));
    }
    const double more = 0.15 * std::max(u1 - u0, v1 - v0) + 0.5;
    return BRepBuilderAPI_MakeFace(gp_Pln(frame), u0 - more, u1 + more, v0 - more, v1 + more).Face();
}

} // namespace modeleta
