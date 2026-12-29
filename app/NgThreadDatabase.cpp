// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include "NgThreadDatabase.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>

#include <algorithm>

namespace cadcat {

QVector<NgThreadRow> parse_thread_csv(const QString &text, QString *error) {
    QVector<NgThreadRow> rows;
    QStringList problems;
    QString header_line;
    QStringList columns;
    QChar separator = QLatin1Char(';');
    int line_number = 0;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        ++line_number;
        const QString line = QString(raw).remove(QLatin1Char('\r')).remove(QChar(0xFEFF)).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (columns.isEmpty()) {
            separator = line.count(QLatin1Char(';')) >= line.count(QLatin1Char(',')) ? QLatin1Char(';') : QLatin1Char(',');
            for (const QString &name : line.split(separator)) {
                columns << name.trimmed().toLower();
            }
            if (!columns.contains(QStringLiteral("designation")) || !columns.contains(QStringLiteral("major")) || !columns.contains(QStringLiteral("pitch"))) {
                problems << QStringLiteral("the first line must name the columns designation, major and pitch");
                break;
            }
            continue;
        }
        const QStringList cells = line.split(separator);
        const auto cell = [&](const char *name) {
            const int at = columns.indexOf(QString::fromLatin1(name));
            return at >= 0 && at < cells.size() ? cells.at(at).trimmed() : QString();
        };
        bool ok_major = false, ok_pitch = false;
        NgThreadRow row;
        row.designation = cell("designation");
        row.major = cell("major").toDouble(&ok_major);
        row.pitch = cell("pitch").toDouble(&ok_pitch);
        if (row.designation.isEmpty() || !ok_major || !ok_pitch || row.major <= 0 || row.pitch <= 0 || row.pitch >= row.major) {
            problems << QStringLiteral("line %1 is left out").arg(line_number);
            continue;
        }
        bool ok = false;
        const double minor = cell("minor").toDouble(&ok);
        row.minor = ok && minor > 0 && minor < row.major ? minor : row.major - 1.082532 * row.pitch;
        const double drill = cell("tap_drill").toDouble(&ok);
        row.tap_drill = ok && drill > 0 && drill < row.major ? drill : row.minor;
        rows.append(row);
    }
    if (error != nullptr) {
        *error = problems.join(QStringLiteral("; "));
    }
    return rows;
}

QString thread_directory() {
    const QString named = qEnvironmentVariable("CADCAT_THREADS");
    return !named.isEmpty() ? named : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Modeleta/threads");
}

QVector<NgThreadType> load_thread_types() {
    QDir dir(thread_directory());
    if (!dir.exists()) {
        QDir().mkpath(dir.absolutePath());
    }
    QStringList files = dir.entryList(QStringList{QStringLiteral("*.csv")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    if (files.isEmpty()) {
        for (const auto &table : default_thread_files()) {
            QFile file(dir.filePath(table.first));
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                file.write(table.second.toUtf8());
            }
        }
        files = dir.entryList(QStringList{QStringLiteral("*.csv")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    }
    QVector<NgThreadType> types;
    for (const QString &name : files) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        NgThreadType type;
        type.name = QFileInfo(name).completeBaseName();
        type.rows = parse_thread_csv(QString::fromUtf8(file.readAll()));
        if (!type.rows.isEmpty()) {
            types.append(type);
        }
    }
    return types;
}

NgThreadGuess guess_thread(const QVector<NgThreadType> &types, double diameter) {
    // The metric coarse table first, the others in their order.
    QVector<int> order;
    for (int t = 0; t < types.size(); ++t) {
        if (types.at(t).name == QLatin1String("ISO metric coarse")) {
            order.prepend(t);
        } else {
            order.append(t);
        }
    }
    constexpr double kNear = 0.09;   // a model's bore against a table's rounded tap drill
    const auto rare = [](const QString &d) {
        return d == QLatin1String("M5.5") || d == QLatin1String("M7") || d == QLatin1String("M9") || d == QLatin1String("M11");
    };
    NgThreadGuess bore, nominal, rare_bore;
    double bore_off = kNear, nominal_off = kNear, rare_off = kNear;
    for (const int t : order) {
        for (int r = 0; r < types.at(t).rows.size(); ++r) {
            const NgThreadRow &row = types.at(t).rows.at(r);
            const double off = std::min(std::abs(diameter - row.tap_drill), std::abs(diameter - row.minor));
            if (rare(row.designation)) {
                if (off < rare_off) {
                    rare_off = off;
                    rare_bore = {t, r, false};
                }
            } else if (off < bore_off) {
                bore_off = off;
                bore = {t, r, false};
            }
            if (std::abs(diameter - row.major) < nominal_off) {
                nominal_off = std::abs(diameter - row.major);
                nominal = {t, r, true};
            }
        }
        if (bore.type >= 0 || nominal.type >= 0 || rare_bore.type >= 0) {
            break;   // the first table that knows the size
        }
    }
    return bore.type >= 0 ? bore : nominal.type >= 0 ? nominal : rare_bore;
}

} // namespace cadcat
