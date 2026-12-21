// SPDX-License-Identifier: MIT
//
// Designs of other CAD systems built again with their history (NgDocument::import_cad, File > Import), on the kernel
// without a window. ctest `import.cad`. SolidCraft's hand-written test designs are in the repository; the Fusion 360,
// Inventor files are the kernel tests' and are used when they are there.

#include "NgDocument.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

int body_count(const cadcat::NgDocument &document) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})"))).array().size();
}

}  // namespace

int main() {
    const QString source = QStringLiteral(MODELETA_SOURCE_DIR);
    QDir work(QDir::temp().filePath(QStringLiteral("import-cad-test")));
    work.removeRecursively();
    QDir().mkpath(work.path());

    // SolidCraft: the design's history is replayed; a clean import says nothing wrong.
    const QString design = source + QStringLiteral("/core/solidcraft/tests/designs/box-fillet-hole.solidcraft.json");
    const QString copy = work.filePath(QStringLiteral("box.solidcraft"));
    check(QFile::copy(design, copy), "copy the SolidCraft design");
    check(cadcat::is_cad_import_file(copy), "a .solidcraft file is another system's design");
    check(!cadcat::is_cad_import_file(QStringLiteral("a.mlpart")) && !cadcat::is_cad_import_file(QStringLiteral("a.step")),
          "Modeleta's own and neutral files are not");
    QJsonObject report;
    auto part = cadcat::NgDocument::import_cad(copy.toStdString(), &report);
    check(part != nullptr && !part->is_product(), "a SolidCraft design is a part");
    check(part != nullptr && body_count(*part) == 1, "the block comes in as one body");
    check(report.value(QStringLiteral("items")).toInt() == 5, "five features on the timeline");
    check(report.contains(QStringLiteral("counts")), "the counts are reported");

    // Not SolidCraft's: a .sc file of another program is refused before anything is imported.
    const QString foreign = work.filePath(QStringLiteral("other.sc"));
    QFile file(foreign);
    check(file.open(QIODevice::WriteOnly) && file.write("{\"format\": \"something-else/1\"}") > 0, "write a foreign .sc");
    file.close();
    bool refused = false;
    try {
        cadcat::NgDocument::import_cad(foreign.toStdString());
    } catch (const cadcat::KernelError &) {
        refused = true;
    }
    check(refused, "a .sc file of another program is refused");

    // STL: a mesh comes in as one body of a part, and the view has a shape to draw.
    const QString mesh = work.filePath(QStringLiteral("tetra.stl"));
    QFile stl(mesh);
    check(stl.open(QIODevice::WriteOnly), "write an STL");
    const char *corners[4] = {"0 0 0", "10 0 0", "0 10 0", "0 0 10"};
    const int faces[4][3] = {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}};
    stl.write("solid tetra\n");
    for (const auto &face : faces) {
        stl.write("facet normal 0 0 0\nouter loop\n");
        for (const int corner : face) {
            stl.write(QByteArray("vertex ") + corners[corner] + "\n");
        }
        stl.write("endloop\nendfacet\n");
    }
    stl.write("endsolid tetra\n");
    stl.close();
    auto meshed = cadcat::NgDocument::import_file(mesh.toStdString());
    check(meshed != nullptr && !meshed->is_product() && body_count(*meshed) == 1, "an STL is a part with one body");
    check(meshed != nullptr && meshed->shown_bodies(false).size() == 1, "the mesh has a shape to draw");

    // The kernel's own Inventor and Fusion 360 test files, when this checkout has them.
    const QString exchange = source + QStringLiteral("/../VZORY/Mitcad-main/build/dev/tools/cli/exchange/");
    for (const char *name : {"designed.ipt", "bodies.f3d"}) {
        const QString path = exchange + QLatin1String(name);
        if (!QFile::exists(path)) {
            std::printf("skip %s\n", name);
            continue;
        }
        try {
            auto imported = cadcat::NgDocument::import_cad(path.toStdString());
            check(imported != nullptr && body_count(*imported) >= 1, name);
        } catch (const cadcat::KernelError &error) {
            std::printf("FAIL %s: %s\n", name, error.what());
            ++failures;
        }
    }
    if (failures == 0) {
        std::printf("import.cad: all passed\n");
    }
    return failures == 0 ? 0 : 1;
}
