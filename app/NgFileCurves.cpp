// SPDX-License-Identifier: MIT
//
// The free curves of IGES and STEP text (NgFilePoints.hpp): straight lines, circle and ellipse arcs, B-splines and the
// composite curves made of them, as CADCAT's fixed curves in millimetres.

#include "NgFilePoints.hpp"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <optional>

namespace cadcat {

namespace {

constexpr double kTwoPi = 6.283185307179586476925;
constexpr double kHalfTurnInDegrees = 180.0;

using Vec = std::array<double, 3>;

Vec operator+(const Vec &a, const Vec &b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec &a, const Vec &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec &a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot(const Vec &a, const Vec &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec &a, const Vec &b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double length(const Vec &a) { return std::sqrt(dot(a, a)); }
Vec unit_of(const Vec &a, const Vec &otherwise) {
    const double l = length(a);
    return l > 1e-12 ? a * (1.0 / l) : otherwise;
}

QJsonArray array(const Vec &v) { return QJsonArray{v[0], v[1], v[2]}; }

QJsonObject line_piece(const Vec &start, const Vec &end) {
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("line")}, {QStringLiteral("start"), array(start)}, {QStringLiteral("end"), array(end)}};
}

// A circle or ellipse: `center + major cos t x + minor sin t (normal x x)` for t from `from` to `to`.
QJsonObject conic_piece(const Vec &center, const Vec &normal, const Vec &x, double major, double minor, double from, double to) {
    const bool closed = to - from >= kTwoPi - 1e-6;   // (a file's ends meet no closer than that)
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("conic")},
                       {QStringLiteral("center"), array(center)},
                       {QStringLiteral("normal"), array(normal)},
                       {QStringLiteral("x_axis"), array(x)},
                       {QStringLiteral("major"), major},
                       {QStringLiteral("minor"), minor},
                       {QStringLiteral("start"), from},
                       {QStringLiteral("end"), closed ? from + kTwoPi : to},
                       {QStringLiteral("closed"), closed}};
}

// A B-spline in homogeneous poles (x w, y w, z w, w) with its full knot vector.
struct Spline {
    int degree = 0;
    std::vector<std::array<double, 4>> poles;
    std::vector<double> knots;

    bool good() const { return degree >= 1 && int(poles.size()) > degree && knots.size() == poles.size() + size_t(degree) + 1; }

    double first() const { return knots[size_t(degree)]; }
    double last() const { return knots[poles.size()]; }

    // Puts the knot `t` in once more (Boehm); the curve stays what it is.
    void insert(double t) {
        size_t k = size_t(degree);
        while (k + 1 < poles.size() && knots[k + 1] <= t) {
            ++k;
        }
        std::vector<std::array<double, 4>> made;
        made.reserve(poles.size() + 1);
        for (size_t i = 0; i <= poles.size(); ++i) {
            if (i + size_t(degree) <= k) {
                made.push_back(poles[i]);
            } else if (i > k) {
                made.push_back(poles[i - 1]);
            } else {
                const double a = (t - knots[i]) / (knots[i + size_t(degree)] - knots[i]);
                std::array<double, 4> p;
                for (int c = 0; c < 4; ++c) {
                    p[size_t(c)] = (1.0 - a) * poles[i - 1][size_t(c)] + a * poles[i][size_t(c)];
                }
                made.push_back(p);
            }
        }
        poles = made;
        knots.insert(knots.begin() + std::ptrdiff_t(k) + 1, t);
    }

    // Keeps the part between the parameters `a` and `b`.
    void trim(double a, double b) {
        a = std::max(a, first());
        b = std::min(b, last());
        const double slack = 1e-9 * (last() - first());
        if (!(b - a > slack) || (a - first() <= slack && last() - b <= slack)) {
            return;
        }
        for (const double t : {a, b}) {
            int have = 0;
            double at = t;
            for (const double knot : knots) {
                if (std::abs(knot - t) <= slack) {
                    at = knot;
                    ++have;
                }
            }
            for (; have < degree; ++have) {
                insert(at);
            }
        }
        size_t from = 0, to = 0;
        for (size_t i = 0; i < knots.size(); ++i) {
            if (knots[i] <= a + slack) {
                from = i;   // the last of the knots at a
            }
        }
        while (to < knots.size() && knots[to] < b - slack) {
            ++to;           // the first of the knots at b
        }
        const size_t first_pole = from - size_t(degree), end_pole = to;
        std::vector<double> kept(knots.begin() + std::ptrdiff_t(from) - degree + 1, knots.begin() + std::ptrdiff_t(to) + degree);
        kept.insert(kept.begin(), a);
        kept.push_back(b);
        poles = std::vector<std::array<double, 4>>(poles.begin() + std::ptrdiff_t(first_pole), poles.begin() + std::ptrdiff_t(end_pole));
        knots = kept;
    }

    Vec value(double t) const {
        t = std::clamp(t, first(), last());
        size_t k = size_t(degree);
        while (k + 1 < poles.size() && knots[k + 1] <= t) {
            ++k;
        }
        std::vector<std::array<double, 4>> d(poles.begin() + std::ptrdiff_t(k) - degree, poles.begin() + std::ptrdiff_t(k) + 1);
        for (int r = 1; r <= degree; ++r) {
            for (int j = degree; j >= r; --j) {
                const size_t i = size_t(j) + k - size_t(degree);
                const double a = (t - knots[i]) / (knots[i + size_t(degree - r) + 1] - knots[i]);
                for (int c = 0; c < 4; ++c) {
                    d[size_t(j)][size_t(c)] = (1.0 - a) * d[size_t(j) - 1][size_t(c)] + a * d[size_t(j)][size_t(c)];
                }
            }
        }
        const std::array<double, 4> &h = d[size_t(degree)];
        return {h[0] / h[3], h[1] / h[3], h[2] / h[3]};
    }

    // Where the curve comes nearest to a point.
    double parameter_of(const Vec &point) const {
        double best = first(), apart = length(value(first()) - point);
        double step = (last() - first()) / 400.0;
        for (int i = 1; i <= 400; ++i) {
            const double t = first() + step * i;
            if (const double d = length(value(t) - point); d < apart) {
                apart = d;
                best = t;
            }
        }
        for (; step > 1e-12 * (last() - first()); step *= 0.5) {
            for (const double t : {best - step, best + step}) {
                if (const double d = length(value(t) - point); d < apart) {
                    apart = d;
                    best = std::clamp(t, first(), last());
                }
            }
        }
        return best;
    }

    QJsonObject piece() const {
        QJsonArray made_poles, weights, made_knots;
        bool rational = false;
        for (const auto &p : poles) {
            made_poles.append(array({p[0] / p[3], p[1] / p[3], p[2] / p[3]}));
            rational = rational || std::abs(p[3] - poles.front()[3]) > 1e-12;
        }
        if (rational) {
            for (const auto &p : poles) {
                weights.append(p[3]);
            }
        }
        for (const double k : knots) {
            made_knots.append(k);
        }
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("spline")}, {QStringLiteral("degree"), degree}, {QStringLiteral("poles"), made_poles},
                           {QStringLiteral("weights"), weights}, {QStringLiteral("knots"), made_knots}};
    }
};

// ---------------------------------------------------------------------------------------------------------------- IGES

double iges_number(QByteArray text, bool *ok = nullptr) {
    return text.trimmed().replace('D', 'E').replace('d', 'e').toDouble(ok);
}

struct Entry {
    int type = 0;
    int matrix = 0;
    bool independent = true;
    QString name;
    QByteArray data;
};

struct Iges {
    QHash<int, Entry> entries;
    QList<int> order;
    char field = ',', end = ';';
    double unit = 1.0;

    // The numbers after the entity type; false where one is no number.
    bool values(int number, QVector<double> &out) const {
        out.clear();
        const auto found = entries.constFind(number);
        if (found == entries.constEnd()) {
            return false;
        }
        QByteArray record = found->data;
        const qsizetype stop = record.indexOf(end);
        if (stop >= 0) {
            record.truncate(stop);
        }
        const QList<QByteArray> fields = record.split(field);
        for (qsizetype i = 1; i < fields.size(); ++i) {
            bool ok = false;
            out.append(iges_number(fields.at(i), &ok));
            if (!ok) {
                out.removeLast();
                break;
            }
        }
        return true;
    }

    // A point of an entity's own space moved by its transformation (and the one of that), in the file's unit.
    Vec moved(Vec p, int matrix, bool direction = false) const {
        for (int guard = 0; matrix > 0 && guard < 8; ++guard) {
            QVector<double> m;
            if (!values(matrix, m) || m.size() < 12) {
                break;
            }
            Vec q;
            for (int r = 0; r < 3; ++r) {
                q[size_t(r)] = m[4 * r] * p[0] + m[4 * r + 1] * p[1] + m[4 * r + 2] * p[2] + (direction ? 0.0 : m[4 * r + 3]);
            }
            p = q;
            matrix = entries.value(matrix).matrix;
        }
        return p;
    }
};

Iges read_iges(const QByteArray &text) {
    Iges iges;
    QByteArray global;
    QList<QByteArray> directory;
    QHash<int, QByteArray> data;
    for (QByteArray line : text.split('\n')) {
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        if (line.size() < 73) {
            continue;
        }
        const char section = line.at(72);
        if (section == 'G') {
            global += line.left(72);
        } else if (section == 'D') {
            directory.append(line.left(72));
        } else if (section == 'P') {
            data[line.mid(64, 8).trimmed().toInt()] += line.left(64);
        }
    }
    qsizetype at = 0;
    if (global.startsWith("1H")) {
        iges.field = global.at(2);
        at = 4;
    } else if (global.startsWith(',')) {
        at = 1;
    }
    if (global.mid(at, 2) == "1H") {
        iges.end = global.at(at + 2);
        at += 4;
    } else {
        at += 1;
    }
    // Parameter 14 is the unit flag; the delimiters before `at` are parameters 1 and 2. The strings before it hold no delimiters.
    const QList<QByteArray> header = global.mid(at).split(iges.field);
    switch (header.value(11).trimmed().toInt()) {
    case 1: iges.unit = 25.4; break;
    case 4: iges.unit = 304.8; break;
    case 6: iges.unit = 1000.0; break;
    case 8: iges.unit = 0.0254; break;
    case 9: iges.unit = 0.001; break;
    case 10: iges.unit = 10.0; break;
    default: break;
    }
    for (qsizetype i = 0; i + 1 < directory.size(); i += 2) {
        const QByteArray &first = directory.at(i);
        Entry entry;
        entry.type = first.mid(0, 8).trimmed().toInt();
        entry.matrix = first.mid(48, 8).trimmed().toInt();
        entry.independent = first.mid(66, 2).trimmed().toInt() == 0;
        entry.name = QString::fromLatin1(directory.at(i + 1).mid(56, 8)).trimmed();
        const int number = int(i) + 1;
        entry.data = data.value(number);
        iges.entries.insert(number, entry);
        iges.order.append(number);
    }
    return iges;
}

// The pieces of one IGES curve entity; false where it is no curve that is read here.
bool iges_pieces(const Iges &iges, int number, QJsonArray &pieces, int depth = 0) {
    const Entry entry = iges.entries.value(number);
    QVector<double> v;
    if (!iges.values(number, v) || depth > 4) {
        return false;
    }
    const auto place = [&](double x, double y, double z) { return iges.moved({x, y, z}, entry.matrix) * iges.unit; };
    if (entry.type == 110 && v.size() >= 6) {
        const Vec a = place(v[0], v[1], v[2]), b = place(v[3], v[4], v[5]);
        if (!(length(b - a) > 1e-9)) {
            return false;
        }
        pieces.append(line_piece(a, b));
        return true;
    }
    if (entry.type == 100 && v.size() >= 7) {
        // an arc in its own xy plane at z = v[0], counterclockwise from the start to the end
        const double radius = std::hypot(v[3] - v[1], v[4] - v[2]) * iges.unit;
        if (!(radius > 1e-9)) {
            return false;
        }
        const double from = std::atan2(v[4] - v[2], v[3] - v[1]);
        double sweep = std::atan2(v[6] - v[2], v[5] - v[1]) - from;
        if (sweep <= 1e-9) {
            sweep += kTwoPi;
        }
        if (std::hypot(v[5] - v[3], v[6] - v[4]) * iges.unit < 1e-7) {
            sweep = kTwoPi;
        }
        const Vec x = unit_of(iges.moved({1, 0, 0}, entry.matrix, true), {1, 0, 0});
        const Vec y = unit_of(iges.moved({0, 1, 0}, entry.matrix, true), {0, 1, 0});
        const Vec own = x * std::cos(from) + y * std::sin(from);   // the start becomes the axis the angles run from
        pieces.append(conic_piece(place(v[1], v[2], v[0]), unit_of(cross(x, y), {0, 0, 1}), own, radius, radius, 0.0, sweep));
        return true;
    }
    if (entry.type == 126 && v.size() >= 6) {
        const int upper = int(v[0]), degree = int(v[1]);
        const int knot_count = upper + degree + 2, pole_count = upper + 1;
        if (degree < 1 || pole_count <= degree || v.size() < 6 + knot_count + 4 * pole_count) {
            return false;
        }
        Spline spline;
        spline.degree = degree;
        for (int i = 0; i < knot_count; ++i) {
            spline.knots.push_back(v[6 + i]);
        }
        const bool polynomial = int(v[4]) == 1;
        for (int i = 0; i < pole_count; ++i) {
            const double w = polynomial ? 1.0 : v[6 + knot_count + i];
            const int at = 6 + knot_count + pole_count + 3 * i;
            const Vec p = place(v[at], v[at + 1], v[at + 2]);
            spline.poles.push_back({p[0] * w, p[1] * w, p[2] * w, w});
        }
        if (!spline.good()) {
            return false;
        }
        const int range = 6 + knot_count + 4 * pole_count;
        if (v.size() >= range + 2) {
            spline.trim(v[range], v[range + 1]);
        }
        pieces.append(spline.piece());
        return true;
    }
    if (entry.type == 102 && !v.isEmpty()) {
        const int count = int(v[0]);
        for (int i = 1; i <= count && i < v.size(); ++i) {
            if (!iges_pieces(iges, int(v[i]), pieces, depth + 1)) {
                return false;
            }
        }
        return !pieces.isEmpty();
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------- STEP

// The arguments at the top level of "a, (b, c), 'd,e'".
QStringList arguments(const QString &text) {
    QStringList out;
    QString current;
    int depth = 0;
    bool quoted = false;
    for (const QChar c : text) {
        if (quoted) {
            quoted = c != QLatin1Char('\'');
        } else if (c == QLatin1Char('\'')) {
            quoted = true;
        } else if (c == QLatin1Char('(')) {
            ++depth;
        } else if (c == QLatin1Char(')')) {
            --depth;
        } else if (c == QLatin1Char(',') && depth == 0) {
            out << current.trimmed();
            current.clear();
            continue;
        }
        current += c;
    }
    out << current.trimmed();
    return out;
}

// "(x)" -> "x".
QString inside(const QString &text) {
    const qsizetype open = text.indexOf(QLatin1Char('(')), close = text.lastIndexOf(QLatin1Char(')'));
    return open >= 0 && close > open ? text.mid(open + 1, close - open - 1) : QString();
}

QVector<qulonglong> references(const QString &text) {
    static const QRegularExpression reference(QStringLiteral("#(\\d+)"));
    QVector<qulonglong> out;
    for (auto all = reference.globalMatch(text); all.hasNext();) {
        out.append(all.next().captured(1).toULongLong());
    }
    return out;
}

struct Step {
    struct Entity {
        QString type;         // "" for a complex entity: `body` holds its parts
        QString body;         // between the outer parentheses
    };
    QHash<qulonglong, Entity> entities;
    double unit = 1.0;
    double angle = 1.0;       // radians per plane angle unit

    QStringList of(qulonglong id) const { return arguments(entities.value(id).body); }
    QString type(qulonglong id) const { return entities.value(id).type; }

    static double number(const QString &text) { return iges_number(text.toLatin1()); }

    Vec triple(qulonglong id, const Vec &otherwise) const {
        const QStringList values = arguments(inside(of(id).value(1)));
        return values.size() == 3 ? Vec{number(values[0]), number(values[1]), number(values[2])} : otherwise;
    }
    Vec point(qulonglong id) const { return triple(id, {0, 0, 0}) * unit; }

    // AXIS2_PLACEMENT_3D: origin, normal, x axis.
    void placement(qulonglong id, Vec &origin, Vec &z, Vec &x) const {
        const QStringList parts = of(id);
        const auto ref = [&](int i) { return references(parts.value(i)).value(0); };
        origin = point(ref(1));
        z = ref(2) != 0 ? unit_of(triple(ref(2), {0, 0, 1}), {0, 0, 1}) : Vec{0, 0, 1};
        x = ref(3) != 0 ? triple(ref(3), {1, 0, 0}) : (std::abs(z[0]) < 0.9 ? Vec{1, 0, 0} : Vec{0, 1, 0});
        x = unit_of(x - z * dot(x, z), {1, 0, 0});
    }

    std::optional<Spline> spline(qulonglong id) const {
        const Entity entity = entities.value(id);
        QString degree, poles, mults, knots, weights;
        if (entity.type == QLatin1String("B_SPLINE_CURVE_WITH_KNOTS")) {
            const QStringList parts = arguments(entity.body);
            degree = parts.value(1);
            poles = parts.value(2);
            mults = parts.value(6);
            knots = parts.value(7);
        } else if (entity.type.isEmpty() && entity.body.contains(QLatin1String("B_SPLINE_CURVE_WITH_KNOTS"))) {
            const auto part = [&entity](const char *name) {
                const QRegularExpression keyword(QStringLiteral("\\b%1\\s*\\(").arg(QLatin1String(name)));
                const QRegularExpressionMatch match = keyword.match(entity.body);
                if (!match.hasMatch()) {
                    return QStringList();
                }
                int depth = 1;
                qsizetype i = match.capturedEnd();
                for (; i < entity.body.size() && depth > 0; ++i) {
                    depth += entity.body.at(i) == QLatin1Char('(') ? 1 : entity.body.at(i) == QLatin1Char(')') ? -1 : 0;
                }
                return arguments(entity.body.mid(match.capturedEnd(), i - 1 - match.capturedEnd()));
            };
            const QStringList base = part("B_SPLINE_CURVE"), with = part("B_SPLINE_CURVE_WITH_KNOTS"), rational = part("RATIONAL_B_SPLINE_CURVE");
            degree = base.value(0);
            poles = base.value(1);
            mults = with.value(0);
            knots = with.value(1);
            weights = rational.value(0);
        } else {
            return std::nullopt;
        }
        Spline made;
        made.degree = degree.toInt();
        const QStringList m = arguments(inside(mults)), k = arguments(inside(knots));
        for (int i = 0; i < m.size() && i < k.size(); ++i) {
            for (int n = 0; n < m[i].toInt(); ++n) {
                made.knots.push_back(number(k[i]));
            }
        }
        const QStringList w = weights.isEmpty() ? QStringList() : arguments(inside(weights));
        const QVector<qulonglong> refs = references(poles);
        for (int i = 0; i < refs.size(); ++i) {
            const double weight = i < w.size() ? number(w[i]) : 1.0;
            const Vec p = point(refs[i]);
            made.poles.push_back({p[0] * weight, p[1] * weight, p[2] * weight, weight});
        }
        return made.good() ? std::optional<Spline>(made) : std::nullopt;
    }

    // One trim of a TRIMMED_CURVE: the point and the parameter it gives, either or both.
    struct Trim {
        std::optional<Vec> at;
        std::optional<double> parameter;
    };
    Trim trim(const QString &text) const {
        Trim out;
        for (const QString &item : arguments(inside(text))) {
            if (item.startsWith(QLatin1Char('#'))) {
                out.at = point(references(item).value(0));
            } else if (item.startsWith(QLatin1String("PARAMETER_VALUE"))) {
                out.parameter = number(inside(item));
            }
        }
        return out;
    }

    // The pieces of a curve; `a`, `b` and `sense` where it is trimmed.
    bool pieces(qulonglong id, QJsonArray &out, const Trim &a, const Trim &b, bool sense, int depth) const {
        if (depth > 6) {
            return false;
        }
        const QString kind = type(id);
        const QStringList parts = of(id);
        const auto ref = [&](int i) { return references(parts.value(i)).value(0); };
        if (kind == QLatin1String("COMPOSITE_CURVE")) {
            for (const qulonglong segment : references(parts.value(1))) {
                const QStringList of_segment = of(segment);
                if (!pieces(references(of_segment.value(2)).value(0), out, Trim(), Trim(), true, depth + 1)) {
                    return false;
                }
            }
            return !out.isEmpty();
        }
        if (kind == QLatin1String("TRIMMED_CURVE")) {
            return pieces(ref(1), out, trim(parts.value(2)), trim(parts.value(3)), parts.value(4) != QLatin1String(".F."), depth + 1);
        }
        if (kind == QLatin1String("POLYLINE")) {
            const QVector<qulonglong> points = references(parts.value(1));
            for (int i = 1; i < points.size(); ++i) {
                out.append(line_piece(point(points[i - 1]), point(points[i])));
            }
            return !out.isEmpty();
        }
        if (kind == QLatin1String("LINE")) {
            const Vec origin = point(ref(1));
            const QStringList vector = of(ref(2));
            const Vec step = unit_of(triple(references(vector.value(1)).value(0), {1, 0, 0}), {1, 0, 0}) * (number(vector.value(2)) * unit);
            const auto end = [&](const Trim &t) -> std::optional<Vec> {
                if (t.at) {
                    return t.at;
                }
                return t.parameter ? std::optional<Vec>(origin + step * *t.parameter) : std::nullopt;
            };
            const std::optional<Vec> from = end(a), to = end(b);
            if (!from || !to || !(length(*to - *from) > 1e-9)) {
                return false;   // an endless line is no curve of a length
            }
            out.append(line_piece(*from, *to));
            return true;
        }
        if (kind == QLatin1String("CIRCLE") || kind == QLatin1String("ELLIPSE")) {
            Vec center, z, x;
            placement(ref(1), center, z, x);
            const double major = number(parts.value(2)) * unit;
            const double minor = kind == QLatin1String("ELLIPSE") ? number(parts.value(3)) * unit : major;
            if (!(major > 1e-9 && minor > 1e-9)) {
                return false;
            }
            const Vec y = cross(z, x);
            const auto angle_of = [&](const Trim &t) -> std::optional<double> {
                if (t.at) {
                    return std::atan2(dot(*t.at - center, y) / minor, dot(*t.at - center, x) / major);
                }
                return t.parameter ? std::optional<double>(*t.parameter * angle) : std::nullopt;
            };
            const std::optional<double> first = angle_of(a), second = angle_of(b);
            double from = 0.0, to = kTwoPi;
            if (first && second) {
                from = sense ? *first : *second;
                to = sense ? *second : *first;
                while (to - from <= 1e-6) {
                    to += kTwoPi;
                }
                while (to - from > kTwoPi + 1e-9) {
                    to -= kTwoPi;
                }
            }
            out.append(conic_piece(center, z, x, major, minor, from, to));
            return true;
        }
        if (std::optional<Spline> made = spline(id)) {
            const auto parameter = [&](const Trim &t) -> std::optional<double> {
                if (t.parameter) {
                    return t.parameter;
                }
                return t.at ? std::optional<double>(made->parameter_of(*t.at)) : std::nullopt;
            };
            const std::optional<double> first = parameter(a), second = parameter(b);
            if (first && second) {
                made->trim(std::min(*first, *second), std::max(*first, *second));
            }
            out.append(made->piece());
            return true;
        }
        return false;
    }
};

Step read_step(const QString &text) {
    Step step;
    static const QRegularExpression entity(QStringLiteral("#(\\d+)\\s*=\\s*([A-Z0-9_]*)\\s*\\(((?:'(?:[^']|'')*'|[^;'])*)\\)\\s*;"));
    for (auto all = entity.globalMatch(text); all.hasNext();) {
        const QRegularExpressionMatch match = all.next();
        step.entities.insert(match.captured(1).toULongLong(), Step::Entity{match.captured(2), match.captured(3)});
    }
    if (text.contains(QRegularExpression(QStringLiteral("CONVERSION_BASED_UNIT\\s*\\(\\s*'INCH'"), QRegularExpression::CaseInsensitiveOption))) {
        step.unit = 25.4;
    } else if (!text.contains(QRegularExpression(QStringLiteral("SI_UNIT\\s*\\(\\s*\\.MILLI\\.\\s*,\\s*\\.METRE\\.")))) {
        if (text.contains(QRegularExpression(QStringLiteral("SI_UNIT\\s*\\(\\s*\\$\\s*,\\s*\\.METRE\\.")))) {
            step.unit = 1000.0;
        } else if (text.contains(QRegularExpression(QStringLiteral("SI_UNIT\\s*\\(\\s*\\.CENTI\\.\\s*,\\s*\\.METRE\\.")))) {
            step.unit = 10.0;
        }
    }
    if (text.contains(QRegularExpression(QStringLiteral("CONVERSION_BASED_UNIT\\s*\\(\\s*'DEGREE'"), QRegularExpression::CaseInsensitiveOption))) {
        step.angle = kTwoPi / (2.0 * kHalfTurnInDegrees);
    }
    return step;
}

QString unquoted(QString text) {
    if (text.size() >= 2 && text.startsWith(QLatin1Char('\''))) {
        text = text.mid(1, text.size() - 2);
    }
    text.replace(QStringLiteral("''"), QStringLiteral("'"));
    return text.trimmed();
}

} // namespace

QVector<FileCurve> iges_curves_of(const QByteArray &text) {
    const Iges iges = read_iges(text);
    QVector<FileCurve> curves;
    for (const int number : iges.order) {
        const Entry &entry = iges.entries[number];
        if (!entry.independent || (entry.type != 100 && entry.type != 102 && entry.type != 110 && entry.type != 126)) {
            continue;
        }
        FileCurve curve;
        curve.name = entry.name;
        if (iges_pieces(iges, number, curve.pieces)) {
            curves.append(curve);
        }
    }
    return curves;
}

QVector<FileCurve> step_curves_of(const QString &text) {
    const Step step = read_step(text);
    // The members of the geometric sets: the wireframe that stands by itself.
    QList<qulonglong> ids = step.entities.keys();
    std::sort(ids.begin(), ids.end());
    QVector<qulonglong> members;
    for (const qulonglong id : ids) {
        const QString type = step.type(id);
        if (type == QLatin1String("GEOMETRIC_SET") || type == QLatin1String("GEOMETRIC_CURVE_SET")) {
            for (const qulonglong member : references(step.of(id).value(1))) {
                if (!members.contains(member)) {
                    members.append(member);
                }
            }
        }
    }
    QVector<FileCurve> curves;
    for (const qulonglong id : members) {
        if (step.type(id) == QLatin1String("CARTESIAN_POINT")) {
            continue;
        }
        FileCurve curve;
        if (!step.type(id).isEmpty()) {
            curve.name = unquoted(step.of(id).value(0));
        }
        curve.id = id;
        if (step.pieces(id, curve.pieces, Step::Trim(), Step::Trim(), true, 0)) {
            curves.append(curve);
        }
    }
    return curves;
}

QByteArray step_without_wire_sets(const QByteArray &text) {
    static const QRegularExpression product(QStringLiteral("=\\s*PRODUCT\\s*\\("));
    if (!text.contains("GEOMETRIC_SET") && !text.contains("GEOMETRIC_CURVE_SET")) {
        return text;
    }
    QString source = QString::fromLatin1(text);   // byte for byte: the file goes back as it came
    auto products = product.globalMatch(source);
    if (!products.hasNext() || (products.next(), !products.hasNext())) {
        return text;
    }
    const Step step = read_step(source);
    const auto wire_only = [&step](qulonglong representation) {
        bool any = false;
        for (const qulonglong item : references(step.of(representation).value(1))) {
            const QString type = step.type(item);
            if (type == QLatin1String("AXIS2_PLACEMENT_3D")) {
                continue;
            }
            if (type != QLatin1String("GEOMETRIC_SET") && type != QLatin1String("GEOMETRIC_CURVE_SET")) {
                return false;
            }
            for (const qulonglong member : references(step.of(item).value(1))) {
                const QString kind = step.type(member);   // "" for a complex entity (a rational curve or surface)
                const bool wire = kind == QLatin1String("CARTESIAN_POINT") || kind == QLatin1String("LINE") || kind == QLatin1String("CIRCLE")
                                  || kind == QLatin1String("ELLIPSE") || kind == QLatin1String("POLYLINE") || kind == QLatin1String("TRIMMED_CURVE")
                                  || kind == QLatin1String("COMPOSITE_CURVE") || kind == QLatin1String("B_SPLINE_CURVE_WITH_KNOTS");
                if (!wire) {
                    return false;
                }
                any = true;
            }
        }
        return any;
    };
    QSet<qulonglong> ties;
    for (auto at = step.entities.constBegin(); at != step.entities.constEnd(); ++at) {
        if (at->type == QLatin1String("SHAPE_REPRESENTATION_RELATIONSHIP")
            && (wire_only(references(step.of(at.key()).value(2)).value(0)) || wire_only(references(step.of(at.key()).value(3)).value(0)))) {
            ties.insert(at.key());
        }
    }
    if (ties.isEmpty()) {
        return text;
    }
    static const QRegularExpression tie(QStringLiteral("#(\\d+)\\s*=\\s*SHAPE_REPRESENTATION_RELATIONSHIP\\s*\\((?:'(?:[^']|'')*'|[^;'])*;"));
    QString out;
    out.reserve(source.size());
    qsizetype from = 0;
    for (auto all = tie.globalMatch(source); all.hasNext();) {
        const QRegularExpressionMatch match = all.next();
        if (ties.contains(match.captured(1).toULongLong())) {
            out += QStringView(source).mid(from, match.capturedStart(0) - from);
            from = match.capturedEnd(0);
        }
    }
    out += QStringView(source).mid(from);
    return out.toLatin1();
}

QString kernel_input(const QString &path, const QString &folder) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    QFile file(path);
    if ((suffix != QLatin1String("stp") && suffix != QLatin1String("step")) || !file.open(QIODevice::ReadOnly)) {
        return path;
    }
    const QByteArray text = file.readAll();
    const QByteArray changed = step_without_wire_sets(text);
    QFile copy(folder + QLatin1Char('/') + QFileInfo(path).fileName());
    if (changed == text || !copy.open(QIODevice::WriteOnly) || copy.write(changed) != changed.size()) {
        return path;
    }
    copy.close();
    return copy.fileName();
}

QHash<qulonglong, QString> step_owners(const QString &text) {
    const Step step = read_step(text);
    const auto first = [&step](qulonglong id, int argument) { return references(step.of(id).value(argument)).value(0); };
    QHash<qulonglong, QString> representations;   // representation to product
    QList<qulonglong> ids = step.entities.keys();
    std::sort(ids.begin(), ids.end());
    for (const qulonglong id : ids) {
        if (step.type(id) == QLatin1String("SHAPE_DEFINITION_REPRESENTATION")) {
            // product definition shape > product definition > formation > product
            const qulonglong product = first(first(first(first(id, 0), 2), 2), 2);
            const QString name = unquoted(step.of(product).value(0));
            if (!name.isEmpty()) {
                representations.insert(first(id, 1), name);
            }
        }
    }
    // The other representations of the same shape (surfaces, wireframe, supplemental geometry) are tied to it by a
    // relationship without a transformation.
    for (const qulonglong id : ids) {
        const QString type = step.type(id);
        if (type != QLatin1String("SHAPE_REPRESENTATION_RELATIONSHIP")
            && type != QLatin1String("CONSTRUCTIVE_GEOMETRY_REPRESENTATION_RELATIONSHIP")) {
            continue;
        }
        const qulonglong a = first(id, 2), b = first(id, 3);
        if (representations.contains(a) && !representations.contains(b)) {
            representations.insert(b, representations.value(a));
        } else if (representations.contains(b) && !representations.contains(a)) {
            representations.insert(a, representations.value(b));
        }
    }
    QHash<qulonglong, QString> owners;
    for (auto at = representations.constBegin(); at != representations.constEnd(); ++at) {
        for (const qulonglong item : references(step.of(at.key()).value(1))) {
            const QString type = step.type(item);
            if (type == QLatin1String("GEOMETRIC_SET") || type == QLatin1String("GEOMETRIC_CURVE_SET")) {
                for (const qulonglong member : references(step.of(item).value(1))) {
                    owners.insert(member, at.value());
                }
            } else {
                owners.insert(item, at.value());
            }
        }
    }
    return owners;
}

void assign_parts(const QString &path, QVector<FilePoint> &points, QVector<FilePlane> &planes, QVector<FileCurve> &curves,
                  QVector<FileFrame> &frames) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    QFile file(path);
    if ((suffix != QLatin1String("stp") && suffix != QLatin1String("step")) || !file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QHash<qulonglong, QString> owners = step_owners(QString::fromUtf8(file.readAll()));
    const auto set = [&owners](auto &elements) {
        for (auto &element : elements) {
            element.part = owners.value(element.id);
        }
    };
    set(points);
    set(planes);
    set(curves);
    set(frames);
}

QVector<FileCurve> file_curves(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool iges = suffix == QLatin1String("igs") || suffix == QLatin1String("iges");
    const bool step = suffix == QLatin1String("stp") || suffix == QLatin1String("step");
    QFile file(path);
    if ((!iges && !step) || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray text = file.readAll();
    return iges ? iges_curves_of(text) : step_curves_of(QString::fromUtf8(text));
}

} // namespace cadcat
