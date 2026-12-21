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
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <array>

namespace cadcat {

struct FilePoint {
    QString name;   // as the file calls it; may be empty
    std::array<double, 3> at{};
};

struct FilePlane {
    QString name;
    std::array<double, 3> origin{};
    std::array<double, 3> x_axis{1, 0, 0};   // unit, in the plane
    std::array<double, 3> y_axis{0, 1, 0};   // unit, in the plane: the normal x the x axis
};

// A free curve of the wireframe: a straight line, an arc, a B-spline, or several of them joined. `pieces` are CADCAT's fixed
// curves ({"type": "line" | "conic" | "spline", ...}) in millimetres.
struct FileCurve {
    QString name;
    QJsonArray pieces;
};

QVector<FileCurve> iges_curves_of(const QByteArray &text);
QVector<FileCurve> step_curves_of(const QString &text);
// By the file's extension; empty for another kind of file or one that cannot be read.
QVector<FileCurve> file_curves(const QString &path);

QVector<FilePlane> step_planes_of(const QString &text);
// By the file's extension; empty for a file that is no STEP file or cannot be read.
QVector<FilePlane> file_planes(const QString &path);

QVector<FilePoint> iges_points_of(const QByteArray &text);
QVector<FilePoint> step_points_of(const QString &text);

// By the file's extension; empty for another kind of file or one that cannot be read.
QVector<FilePoint> file_points(const QString &path);

} // namespace cadcat
