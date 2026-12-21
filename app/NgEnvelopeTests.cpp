// SPDX-License-Identifier: MIT
//
// The smallest box and cylinder around a turned part (ui/Envelope.hpp). ctest `envelope.best`.

#include "Envelope.hpp"

#include <QDir>
#include <QFile>
#include <QLocale>

#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

// Turned about a skew axis and moved away: nothing lies along the model's axes.
void skew(modeleta::EnvelopeMesh &mesh) {
    gp_Trsf turn;
    turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 2, 3)), 0.7);
    for (gp_Pnt &p : mesh.points) {
        p.Transform(turn);
        p.Translate(gp_Vec(120, -40, 15));
    }
}

}  // namespace

int main() {
    // A box 100 x 40 x 10.
    modeleta::EnvelopeMesh box;
    for (int i = 0; i < 8; ++i) {
        box.points.emplace_back(i & 1 ? 100 : 0, i & 2 ? 40 : 0, i & 4 ? 10 : 0);
    }
    const int faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto &f : faces) {
        box.triangles.push_back({f[0], f[1], f[2]});
        box.triangles.push_back({f[0], f[2], f[3]});
    }
    skew(box);
    const modeleta::Envelope around = modeleta::best_envelope(box, false);
    check(std::abs(around.size[0] - 100) < 0.01 && std::abs(around.size[1] - 40) < 0.01 && std::abs(around.size[2] - 10) < 0.01,
          "the box of a turned box is its own sizes, longest first");
    check(modeleta::envelope_lines(around).size() == 12, "twelve edges");
    check(!modeleta::envelope_solid(around).IsNull(), "the box as a solid");
    // Its STL: twelve triangles, and read again they enclose 40 litres the right way out.
    const QString path = QDir::tempPath() + QStringLiteral("/modeleta-envelope-test.stl");
    check(modeleta::write_envelope_stl(around, path), "the STL is written");
    QFile file(path);
    check(file.open(QIODevice::ReadOnly) && file.size() == 84 + 12 * 50, "a binary STL of twelve triangles");
    const QByteArray data = file.readAll();
    double volume = 0;
    for (int t = 0; t < 12; ++t) {
        float v[12];
        std::memcpy(v, data.constData() + 84 + 50 * t, sizeof(v));
        const gp_XYZ a(v[3], v[4], v[5]), b(v[6], v[7], v[8]), c(v[9], v[10], v[11]);
        volume += a.Dot(b.Crossed(c)) / 6;
    }
    check(std::abs(volume - 40000) < 1, "normals outwards");
    file.close();
    file.remove();

    // A round bar, diameter 30, length 80.
    modeleta::EnvelopeMesh bar;
    constexpr int kSides = 64;
    for (int end = 0; end < 2; ++end) {
        for (int i = 0; i < kSides; ++i) {
            const double a = 2 * 3.14159265358979323846 * i / kSides;
            bar.points.emplace_back(15 * std::cos(a), 15 * std::sin(a), end * 80.0);
        }
    }
    for (int i = 0; i < kSides; ++i) {
        const int j = (i + 1) % kSides;
        bar.triangles.push_back({i, j, kSides + j});
        bar.triangles.push_back({i, kSides + j, kSides + i});
    }
    skew(bar);
    const modeleta::Envelope round = modeleta::best_envelope(bar, true);
    check(round.cylinder && std::abs(round.size[0] - 80) < 0.05 && std::abs(round.size[1] - 30) < 0.05, "the cylinder of a turned bar");
    check(modeleta::envelope_rows(round).size() == 3, "diameter, length and volume");
    // A third of a ring, radii 40 and 50: the smallest cylinder spans the ends, the arc's one has the ring's diameter.
    modeleta::EnvelopeMesh segment;
    constexpr int kSteps = 60;
    for (int level = 0; level < 2; ++level) {
        for (int i = 0; i <= kSteps; ++i) {
            const double a = 2 * 3.14159265358979323846 / 3 * i / kSteps;
            segment.points.emplace_back(50 * std::cos(a), 50 * std::sin(a), level * 12.0);
            segment.points.emplace_back(40 * std::cos(a), 40 * std::sin(a), level * 12.0);
        }
    }
    const int row = 2 * (kSteps + 1);
    for (int i = 0; i < kSteps; ++i) {
        for (const int level : {0, row}) {
            segment.triangles.push_back({level + 2 * i, level + 2 * i + 2, level + 2 * i + 1});
            segment.triangles.push_back({level + 2 * i + 1, level + 2 * i + 2, level + 2 * i + 3});
        }
    }
    skew(segment);
    const modeleta::Envelope least = modeleta::best_envelope(segment, true);
    const modeleta::Envelope arc = modeleta::arc_envelope(segment);
    check(least.size[1] < 87.0, "the smallest cylinder of a third of a ring spans its ends");
    check(std::abs(arc.size[1] - 100) < 0.05 && std::abs(arc.size[0] - 12) < 0.05, "the cylinder by the arc has the ring's diameter");

    // A plane through five points 0.02 up and down around z = 7, and a point 12 above it.
    modeleta::FittedPlane flat;
    const std::vector<gp_Pnt> five{{0, 0, 7.02}, {30, 0, 6.98}, {30, 20, 7.02}, {0, 20, 6.98}, {15, 10, 7.0}};
    check(modeleta::fit_plane(five, gp_Vec(0, 0, 1), flat), "five points give a plane");
    check(flat.normal.Z() > 0.999 && std::abs(flat.flatness - 0.04) < 1e-3 && flat.left_out.empty(), "its flatness");
    const auto far = modeleta::plane_point_rows(flat, gp_Pnt(15, 10, 19));
    check(!far.empty() && far[0].from && std::abs(far[0].from->Distance(*far[0].to) - 12) < 1e-6, "the distance to the plane");
    check(!far.empty() && far[0].value.contains(QChar(0x00B1)), "with its tolerance");
    // A click that missed by half a millimetre is left out, and the plane is as without it.
    std::vector<gp_Pnt> missed = five;
    missed.push_back({20, 5, 7.5});
    modeleta::FittedPlane cleaned;
    check(modeleta::fit_plane(missed, gp_Vec(0, 0, 1), cleaned) && cleaned.points.size() == 5 && cleaned.left_out.size() == 1,
          "the missed click is left out");
    check(std::abs(cleaned.flatness - 0.04) < 1e-3 && cleaned.left_out_by > 0.45, "and said how far it was");
    modeleta::FittedPlane line;
    check(!modeleta::fit_plane({{0, 0, 0}, {1, 1, 1}, {3, 3, 3}}, gp_Vec(0, 0, 1), line), "points on a line give none");
    check(!modeleta::plane_face(flat).IsNull(), "the plane's rectangle");
    // A parallel plane 12 above, through two points 0.02 apart; the dimension carries both flatnesses.
    modeleta::FittedPlane over;
    check(modeleta::fit_parallel_plane(flat, {{3, 3, 18.99}, {25, 12, 19.01}}, over) && over.parallel, "a parallel plane");
    const auto apart = modeleta::plane_plane_rows(flat, over);
    check(!apart.empty() && apart[0].from && std::abs(apart[0].from->Distance(*apart[0].to) - 12) < 1e-6, "its dimension");
    check(!apart.empty() && apart[0].value.endsWith(QLocale().toString(0.03, 'f', 3)), "with half the two flatnesses");
    check(modeleta::fit_parallel_plane(flat, {{3, 3, 19}}, over) && over.flatness == 0, "one point is enough");
    check(modeleta::fit_parallel_plane(flat, {{3, 3, 19}, {9, 3, 19.01}, {9, 9, 19.6}}, over) && over.left_out.size() == 1,
          "a missed click is left out of it too");

    check(modeleta::best_envelope(modeleta::EnvelopeMesh{}, false).size[0] == 0, "nothing: no envelope");

    if (failures == 0) {
        std::printf("envelope.best: all passed\n");
    }
    return failures == 0 ? 0 : 1;
}
