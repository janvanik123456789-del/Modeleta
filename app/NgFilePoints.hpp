#pragma once

// SPDX-License-Identifier: MIT
//
// The free points of a neutral file: IGES entities 116 that belong to nothing else, STEP cartesian points of a geometric set.
// The kernel imports bodies only, so a file of points alone is refused by it; the points are read here, as text, and the
// application makes them Point features. Coordinates come in millimetres.
//
// Planes: those classic CAD writes into a STEP file as supplemental geometry (PLANE items of a constructive geometry representation), with
// their own axes; the application makes them Plane features. The classic IGES files hold no planes.

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <array>

namespace cadcat {

struct FilePoint {
    QString name;   // as the file calls it; may be empty
    std::array<double, 3> at{};
    qulonglong id = 0;   // the STEP entity
    QString part;        // the STEP product it belongs to; empty when the file does not say
};

struct FilePlane {
    QString name;
    std::array<double, 3> origin{};
    std::array<double, 3> x_axis{1, 0, 0};   // unit, in the plane
    std::array<double, 3> y_axis{0, 1, 0};   // unit, in the plane: the normal x the x axis
    qulonglong id = 0;
    QString part;
};

// An axis system of the supplemental geometry (an axis placement of a constructive geometry representation).
struct FileFrame {
    QString name;
    std::array<double, 3> origin{};
    std::array<double, 3> x_axis{1, 0, 0};
    std::array<double, 3> z_axis{0, 0, 1};
    qulonglong id = 0;
    QString part;
};

// A free curve of the wireframe: a straight line, an arc, a B-spline, or several of them joined. `pieces` are CADCAT's fixed
// curves ({"type": "line" | "conic" | "spline", ...}) in millimetres.
struct FileCurve {
    QString name;
    QJsonArray pieces;
    qulonglong id = 0;
    QString part;
};

QVector<FileCurve> iges_curves_of(const QByteArray &text);
QVector<FileCurve> step_curves_of(const QString &text);
// By the file's extension; empty for another kind of file or one that cannot be read.
QVector<FileCurve> file_curves(const QString &path);

QVector<FilePlane> step_planes_of(const QString &text);
QVector<FileFrame> step_frames_of(const QString &text);
QVector<FileFrame> file_frames(const QString &path);
// An assembly's sets of points and curves make the kernel put an unnamed part (COMPOUND, SOLID) under their product.
// Those elements are read here anyway, so the kernel gets the text without the tie to such a set: the product stays a
// plain part. Sets holding a surface stay. The text comes back unchanged for a single part.
QByteArray step_without_wire_sets(const QByteArray &text);
// The file to hand to the kernel: `path`, or a copy under the same name in `folder` with step_without_wire_sets.
QString kernel_input(const QString &path, const QString &folder);
// Which product each element of a STEP text belongs to (entity number to product name): an assembly gives the elements
// to its parts by it. The coordinates of an element are those of its own product.
QHash<qulonglong, QString> step_owners(const QString &text);
// Sets `part` of every element from step_owners of the file (a STEP file; another file is left as it is).
void assign_parts(const QString &path, QVector<FilePoint> &points, QVector<FilePlane> &planes, QVector<FileCurve> &curves,
                  QVector<FileFrame> &frames);
// By the file's extension; empty for a file that is no STEP file or cannot be read.
QVector<FilePlane> file_planes(const QString &path);

QVector<FilePoint> iges_points_of(const QByteArray &text);
QVector<FilePoint> step_points_of(const QString &text);

// By the file's extension; empty for another kind of file or one that cannot be read.
QVector<FilePoint> file_points(const QString &path);

} // namespace cadcat
