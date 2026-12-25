// SPDX-License-Identifier: MIT
//
// A probe for the kernel's answers: `cadcat-probe script.txt` makes a new part and runs the file's lines
// one by one (a line with "query" is a query, any other a command), printing each answer; `open path` loads a file, `save path` writes it. For finding
// out what a command returns before the shell relies on it; not part of the program.

#include "NgDocument.hpp"
#include "NgPartDrawings.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // what was said stays said when the kernel fails
    if (argc < 2) {
        return 2;
    }
    QFile file(QString::fromLocal8Bit(argv[1]));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return 2;
    }
    auto document = cadcat::NgDocument::new_part();
    int line_no = 0;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        ++line_no;
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        std::printf(">>> %d: %s\n", line_no, line.constData());
        if (line.startsWith("open ")) {
            try {
                document = cadcat::NgDocument::open(line.mid(5).toStdString());
            } catch (const std::exception &error) {   // said, not a crash: the script goes on with the document it had
                std::printf("ERROR %s\n", error.what());
                std::fflush(stdout);
            }
            continue;
        }
        if (line.startsWith("import ")) {   // import <file>: a STEP, IGES or BREP as the program opens one
            try {
                document = cadcat::NgDocument::import_file(line.mid(7).toStdString());
            } catch (const std::exception &error) {
                std::printf("ERROR %s\n", error.what());
                std::fflush(stdout);
            }
            continue;
        }
        if (line.startsWith("hint ")) {   // hint <body> <edge>: what a path along a round edge keeps
            const QList<QByteArray> parts = line.mid(5).split(' ');
            if (parts.size() == 2) {
                std::printf("%s\n", QJsonDocument(document->round_hint(QString::fromUtf8(parts[0]), QString::fromUtf8(parts[1]))).toJson(QJsonDocument::Compact).constData());
            }
            continue;
        }
        if (line == "part_drawings") {   // the set of drawings of the assembly in the open drawing file
            QString error;
            int sheets = 0;
            try {
                sheets = cadcat::make_part_drawings(*document, QJsonObject{{"projection", "first_angle"}, {"template", "iso"}}, &error);
            } catch (const std::exception &failure) {
                error = QString::fromUtf8(failure.what());
            }
            std::printf("sheets %d %s\n", sheets, error.toUtf8().constData());
            std::fflush(stdout);
            continue;
        }
        if (line.startsWith("save ")) {
            document->save_as(line.mid(5).toStdString());
            continue;
        }
        try {
            const bool is_query = QJsonDocument::fromJson(line).object().contains(QStringLiteral("query"));
            const std::string answer = is_query ? document->query(line.toStdString())
                                                : document->command(line.toStdString());
            std::printf("%s\n", answer.c_str());
        } catch (const std::exception &error) {
            std::printf("ERROR %s\n", error.what());
        }
    }
    return 0;
}
