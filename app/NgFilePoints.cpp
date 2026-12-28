// SPDX-License-Identifier: MIT

#include "NgFilePoints.hpp"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace cadcat {

namespace {

// A number as IGES and STEP write it (1.5D3, 2.E-5).
double number_of(QByteArray text, bool *ok = nullptr) {
    return text.trimmed().replace('D', 'E').replace('d', 'e').toDouble(ok);
}

// The parameters of a delimited IGES record; Hollerith strings (nH...) may hold the delimiters themselves.
QList<QByteArray> iges_fields(const QByteArray &record, char field, char end) {
    QList<QByteArray> fields;
    QByteArray current;
    for (qsizetype i = 0; i < record.size(); ++i) {
        const char c = record.at(i);
        if (c == 'H' && !current.trimmed().isEmpty()) {
            bool is_count = false;
            const int count = current.trimmed().toInt(&is_count);
            if (is_count && count >= 0) {
                current = record.mid(i + 1, count);
                i += count;
                continue;
            }
        }
        if (c == field || c == end) {
            fields.append(current);
            current.clear();
            if (c == end) {
                return fields;
            }
            continue;
        }
        current.append(c);
    }
    fields.append(current);
    return fields;
}

struct IgesEntry {
    int type = 0;
    int matrix = 0;           // the directory number of its transformation (124), 0 none
    bool independent = true;  // belongs to no other entity
    QString name;
    QByteArray data;
};

// The length unit of a STEP file in millimetres.
double step_unit(const QString &text) {
    double unit = 1.0;
    if (text.contains(QRegularExpression(QStringLiteral("CONVERSION_BASED_UNIT\\s*\\(\\s*'INCH'"), QRegularExpression::CaseInsensitiveOption))) {
        unit = 25.4;
    } else if (!text.contains(QRegularExpression(QStringLiteral("SI_UNIT\\s*\\(\\s*\\.MILLI\\.\\s*,\\s*\\.METRE\\.")))) {
        if (text.contains(QRegularExpression(QStringLiteral("SI_UNIT\\s*\\(\\s*\\$\\s*,\\s*\\.METRE\\.")))) {
            unit = 1000.0;
        } else if (text.contains(QRegularExpression(QStringLiteral("SI_UNIT\\s*\\(\\s*\\.CENTI\\.\\s*,\\s*\\.METRE\\.")))) {
            unit = 10.0;
        }
    }
    return unit;
}

} // namespace

QVector<FilePoint> iges_points_of(const QByteArray &text) {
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

    // The first two parameters name the delimiters (1H,,1H;); left out they are ',' and ';'.
    char field = ',', end = ';';
    qsizetype at = 0;
    if (global.startsWith("1H")) {
        field = global.at(2);
        at = 4;
    } else if (global.startsWith(',')) {
        at = 1;
    }
    if (global.mid(at, 2) == "1H") {
        end = global.at(at + 2);
        at += 4;
    } else {
        at += 1;
    }
    const QList<QByteArray> header = iges_fields(global.mid(at), field, end);
    // Parameter 14 is the unit flag; the two delimiters before `header` are parameters 1 and 2.
    double unit = 1.0;
    switch (header.value(11).trimmed().toInt()) {
    case 1: unit = 25.4; break;
    case 4: unit = 304.8; break;
    case 6: unit = 1000.0; break;
    case 8: unit = 0.0254; break;
    case 9: unit = 0.001; break;
    case 10: unit = 10.0; break;
    default: break;
    }

    QHash<int, IgesEntry> entries;
    QList<int> order;
    for (qsizetype i = 0; i + 1 < directory.size(); i += 2) {
        const QByteArray &first = directory.at(i);
        const QByteArray &second = directory.at(i + 1);
        IgesEntry entry;
        entry.type = first.mid(0, 8).trimmed().toInt();
        entry.matrix = first.mid(48, 8).trimmed().toInt();
        entry.independent = first.mid(66, 2).trimmed().toInt() == 0;
        entry.name = QString::fromLatin1(second.mid(56, 8)).trimmed();
        const int number = static_cast<int>(i) + 1;
        entry.data = data.value(number);
        entries.insert(number, entry);
        order.append(number);
    }

    const auto parameters = [field, end](const IgesEntry &entry, int count, QVector<double> &values) {
        const QList<QByteArray> fields = iges_fields(entry.data, field, end);
        values.clear();
        for (int i = 1; i <= count; ++i) {   // field 0 is the entity type again
            bool ok = false;
            values.append(number_of(fields.value(i), &ok));
            if (!ok) {
                return false;
            }
        }
        return true;
    };

    QVector<FilePoint> points;
    for (const int number : order) {
        const IgesEntry &entry = entries[number];
        QVector<double> values;
        if (entry.type != 116 || !entry.independent || !parameters(entry, 3, values)) {
            continue;
        }
        std::array<double, 3> place{values[0], values[1], values[2]};
        if (QVector<double> m; entry.matrix > 0 && entries.contains(entry.matrix) && parameters(entries[entry.matrix], 12, m)) {
            const std::array<double, 3> p = place;
            for (int r = 0; r < 3; ++r) {
                place[r] = m[4 * r] * p[0] + m[4 * r + 1] * p[1] + m[4 * r + 2] * p[2] + m[4 * r + 3];
            }
        }
        points.append(FilePoint{entry.name, {place[0] * unit, place[1] * unit, place[2] * unit}});
    }
    return points;
}

QVector<FilePoint> step_points_of(const QString &text) {
    const double unit = step_unit(text);

    // The members of the geometric sets: the wireframe that stands by itself.
    static const QRegularExpression set(QStringLiteral("=\\s*GEOMETRIC(?:_CURVE)?_SET\\s*\\(\\s*'(?:[^']|'')*'\\s*,\\s*\\(([^)]*)\\)"));
    static const QRegularExpression reference(QStringLiteral("#(\\d+)"));
    QVector<qulonglong> members;
    for (auto sets = set.globalMatch(text); sets.hasNext();) {
        for (auto ids = reference.globalMatch(sets.next().captured(1)); ids.hasNext();) {
            members.append(ids.next().captured(1).toULongLong());
        }
    }
    if (members.isEmpty()) {
        return {};
    }

    static const QRegularExpression point(
        QStringLiteral("#(\\d+)\\s*=\\s*CARTESIAN_POINT\\s*\\(\\s*'((?:[^']|'')*)'\\s*,\\s*\\(\\s*([^,()]+),\\s*([^,()]+),\\s*([^,()]+)\\)"));
    QHash<qulonglong, FilePoint> found;
    for (auto all = point.globalMatch(text); all.hasNext();) {
        const QRegularExpressionMatch match = all.next();
        FilePoint made;
        made.id = match.captured(1).toULongLong();
        made.name = match.captured(2);
        made.name.replace(QStringLiteral("''"), QStringLiteral("'"));
        for (int i = 0; i < 3; ++i) {
            made.at[i] = number_of(match.captured(3 + i).toLatin1()) * unit;
        }
        found.insert(match.captured(1).toULongLong(), made);
    }
    QVector<FilePoint> points;
    for (const qulonglong id : members) {
        if (found.contains(id)) {
            points.append(found.value(id));
        }
    }
    return points;
}

namespace {

// The planes and the axis placements of the constructive geometry representations (either output may be null).
void constructive_of(const QString &text, QVector<FilePlane> *planes_out, QVector<FileFrame> *frames_out) {
    const double unit = step_unit(text);
    // Every entity by its number: "#12 = NAME ( ... ) ;"
    static const QRegularExpression entity(QStringLiteral("#(\\d+)\\s*=\\s*([A-Z0-9_]+)\\s*\\(((?:'(?:[^']|'')*'|[^;'])*)\\)\\s*;"));
    struct Entity {
        QString type, parameters;
    };
    QHash<qulonglong, Entity> entities;
    for (auto all = entity.globalMatch(text); all.hasNext();) {
        const QRegularExpressionMatch match = all.next();
        entities.insert(match.captured(1).toULongLong(), Entity{match.captured(2), match.captured(3)});
    }
    static const QRegularExpression reference(QStringLiteral("#(\\d+)"));
    static const QRegularExpression name(QStringLiteral("^\\s*'((?:[^']|'')*)'\\s*,"));
    static const QRegularExpression triple(QStringLiteral("\\(\\s*([^,()]+),\\s*([^,()]+),\\s*([^,()]+)\\)"));
    const auto name_of = [](const QString &parameters) {
        QString found = name.match(parameters).captured(1);
        found.replace(QStringLiteral("''"), QStringLiteral("'"));
        return found;
    };
    // The references of an entity's parameters after its name; 0 where one is left out ($).
    const auto refs_of = [](const QString &parameters) {
        QVector<qulonglong> refs;
        const QStringList fields = parameters.mid(name.match(parameters).capturedLength(0)).split(QLatin1Char(','));
        for (const QString &field : fields) {
            const QRegularExpressionMatch match = reference.match(field);
            refs.append(match.hasMatch() ? match.captured(1).toULongLong() : 0);
        }
        return refs;
    };
    const auto values = [&entities](qulonglong id, const char *type, std::array<double, 3> &out) {
        const auto found = entities.constFind(id);
        if (found == entities.constEnd() || found->type != QLatin1String(type)) {
            return false;
        }
        const QRegularExpressionMatch match = triple.match(found->parameters);
        for (int i = 0; match.hasMatch() && i < 3; ++i) {
            out[i] = number_of(match.captured(1 + i).toLatin1());
        }
        return match.hasMatch();
    };
    const auto unit_vector = [](std::array<double, 3> &v) {
        const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (!(length > 1e-12)) {
            return false;
        }
        for (double &c : v) {
            c /= length;
        }
        return true;
    };

    // The items of the constructive geometry representations, in the file's order.
    QVector<qulonglong> items;
    QList<qulonglong> ids = entities.keys();
    std::sort(ids.begin(), ids.end());
    for (const qulonglong id : ids) {
        if (entities[id].type != QLatin1String("CONSTRUCTIVE_GEOMETRY_REPRESENTATION")) {
            continue;
        }
        const QString &parameters = entities[id].parameters;
        const qsizetype open = parameters.indexOf(QLatin1Char('('));
        const QString list = parameters.mid(open + 1, parameters.indexOf(QLatin1Char(')'), open) - open - 1);
        for (auto all = reference.globalMatch(list); all.hasNext();) {
            const qulonglong item = all.next().captured(1).toULongLong();
            if (!items.contains(item)) {
                items.append(item);
            }
        }
    }
    std::sort(items.begin(), items.end());

    for (const qulonglong item : items) {
        const auto entry = entities.constFind(item);
        if (entry == entities.constEnd()) {
            continue;
        }
        const bool plane = entry->type == QLatin1String("PLANE");
        if (!plane && entry->type != QLatin1String("AXIS2_PLACEMENT_3D")) {
            continue;
        }
        const auto placement = plane ? entities.constFind(refs_of(entry->parameters).value(0)) : entry;
        if (placement == entities.constEnd() || placement->type != QLatin1String("AXIS2_PLACEMENT_3D")) {
            continue;
        }
        const QVector<qulonglong> refs = refs_of(placement->parameters);
        FilePlane made;
        made.id = item;
        made.name = name_of(entry->parameters);
        std::array<double, 3> normal{0, 0, 1}, x{1, 0, 0};
        if (!values(refs.value(0), "CARTESIAN_POINT", made.origin)) {
            continue;
        }
        values(refs.value(1), "DIRECTION", normal);   // left out: z
        values(refs.value(2), "DIRECTION", x);        // left out: x
        if (!unit_vector(normal)) {
            continue;
        }
        // The x axis square to the normal.
        const double along = x[0] * normal[0] + x[1] * normal[1] + x[2] * normal[2];
        for (int i = 0; i < 3; ++i) {
            x[i] -= along * normal[i];
        }
        if (!unit_vector(x)) {
            x = std::abs(normal[0]) < 0.9 ? std::array<double, 3>{0, normal[2], -normal[1]} : std::array<double, 3>{-normal[2], 0, normal[0]};
            unit_vector(x);
        }
        made.x_axis = x;
        made.y_axis = {normal[1] * x[2] - normal[2] * x[1], normal[2] * x[0] - normal[0] * x[2], normal[0] * x[1] - normal[1] * x[0]};
        for (double &c : made.origin) {
            c *= unit;
        }
        if (plane && planes_out != nullptr) {
            planes_out->append(made);
        } else if (!plane && frames_out != nullptr) {
            frames_out->append(FileFrame{made.name, made.origin, x, normal, item, QString()});
        }
    }
}

} // namespace

QVector<FilePlane> step_planes_of(const QString &text) {
    QVector<FilePlane> planes;
    constructive_of(text, &planes, nullptr);
    return planes;
}

QVector<FileFrame> step_frames_of(const QString &text) {
    QVector<FileFrame> frames;
    constructive_of(text, nullptr, &frames);
    return frames;
}

QVector<FileFrame> file_frames(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    QFile file(path);
    if ((suffix != QLatin1String("stp") && suffix != QLatin1String("step")) || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return step_frames_of(QString::fromUtf8(file.readAll()));
}

QVector<FilePlane> file_planes(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    QFile file(path);
    if ((suffix != QLatin1String("stp") && suffix != QLatin1String("step")) || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return step_planes_of(QString::fromUtf8(file.readAll()));
}

QVector<FilePoint> file_points(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool iges = suffix == QLatin1String("igs") || suffix == QLatin1String("iges");
    const bool step = suffix == QLatin1String("stp") || suffix == QLatin1String("step");
    QFile file(path);
    if ((!iges && !step) || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray text = file.readAll();
    return iges ? iges_points_of(text) : step_points_of(QString::fromUtf8(text));
}

} // namespace cadcat
