// SPDX-License-Identifier: MIT
// The thread CSV files (NgThreadDatabase.hpp): ctest `threads.csv`.
#include "NgThreadDatabase.hpp"

#include <QDir>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>

using namespace cadcat;

namespace {
int failures = 0;
void expect(bool value, const char *what) {
    if (!value) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}
} // namespace

int main() {
    QString problem;
    const QVector<NgThreadRow> rows = parse_thread_csv(QStringLiteral("designation;major;pitch;minor;tap_drill\nM6;6;1;4.917;5\nM8;8;1.25\nbad;x;1\n"), &problem);
    expect(rows.size() == 2, "two good lines are read, the bad one is left out");
    expect(!problem.isEmpty(), "a left-out line is reported");
    expect(std::abs(rows.at(0).minor - 4.917) < 1e-9 && std::abs(rows.at(0).tap_drill - 5.0) < 1e-9, "a line's own minor and tap drill are kept");
    expect(std::abs(rows.at(1).minor - (8 - 1.082532 * 1.25)) < 1e-9, "a missing minor is D - 1.082532 P");
    expect(std::abs(rows.at(1).tap_drill - rows.at(1).minor) < 1e-9, "a missing tap drill is the minor");
    const QVector<NgThreadRow> commas = parse_thread_csv(QStringLiteral("designation,major,pitch\nM3,3,0.5\n"));
    expect(commas.size() == 1 && commas.at(0).designation == QLatin1String("M3"), "commas separate as well as semicolons");
    expect(parse_thread_csv(QStringLiteral("name;size\nM3;3\n"), &problem).isEmpty() && !problem.isEmpty(), "a file without the required columns is refused");

    QTemporaryDir directory;
    qputenv("CADCAT_THREADS", directory.path().toUtf8());
    const QVector<NgThreadType> made = load_thread_types();
    expect(made.size() >= 4, "an empty directory gets the default tables");
    bool coarse = false;
    for (const NgThreadType &type : made) {
        coarse = coarse || (type.name == QLatin1String("ISO metric coarse") && type.rows.size() > 50 && type.rows.at(0).designation == QLatin1String("M1"));
    }
    expect(coarse, "the metric coarse table is there");
    QFile extra(directory.filePath(QStringLiteral("My thread.csv")));
    extra.open(QIODevice::WriteOnly);
    extra.write("designation;major;pitch\nTr20x4;20;4\n");
    extra.close();
    expect(load_thread_types().size() == made.size() + 1, "a file added to the directory is one more type");
    // The thread a drawing's Thread Mark suggests from a hole's diameter.
    const QVector<NgThreadType> tables = load_thread_types();
    const auto guessed = [&tables](double diameter) {
        const NgThreadGuess g = guess_thread(tables, diameter);
        return g.type < 0 ? QString() : tables.at(g.type).rows.at(g.row).designation + (g.nominal ? QStringLiteral(" nominal") : QString());
    };
    expect(guessed(5.0) == QLatin1String("M6"), "a 5 mm bore is M6");
    expect(guessed(4.9175) == QLatin1String("M6"), "the minor diameter is M6");
    expect(guessed(6.0) == QLatin1String("M6 nominal"), "6 mm is M6 drawn nominal, not a rare M7 bore");
    expect(guessed(8.5) == QLatin1String("M10"), "an 8.5 mm bore is M10");
    expect(guessed(123.4).isEmpty(), "a size no table knows");
    if (failures == 0) {
        std::printf("threads.csv: all rules hold\n");
    }
    return failures == 0 ? 0 : 1;
}
