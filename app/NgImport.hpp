// SPDX-License-Identifier: MIT
#pragma once

// A neutral file (STEP, IGES, BREP) read as CADCAT reads it, without a window: the kernel imports the bodies, then
// what the kernel leaves out or files elsewhere is put where CADCAT puts it -
//   - the surfaces that came ready (bodies without volume) go into a Geometrical Set,
//   - the file's free points, planes and curves become Point, Plane, Line and Curve features in a Geometrical Set,
//     marked as having no history ("dead" in the part's state),
// all as one step of the undo. Shared by Modeleta's new GUI; the inherited shell does the same in NgShell::openPath.

#include "NgFilePoints.hpp"
#include "NgDocument.hpp"

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <memory>

namespace cadcat {

// The Geometrical Sets of a part, as the shell keeps them (a user parameter's comment); empty when none.
QJsonObject read_geo_sets(const NgDocument &document);
void write_geo_sets(NgDocument &document, const QJsonObject &sets);

// The uids added to the part's remembered state as elements without history (part_state "dead").
void add_dead_elements(NgDocument &document, const QStringList &uids);

// The file imported as CADCAT imports it; throws KernelError when it cannot be read.
std::unique_ptr<NgDocument> import_neutral(const QString &path);

// Adds a file's free points, planes, curves and axis systems to a part (the elements into its Geometrical Set), as one
// step of Undo.
void add_file_elements(NgDocument &document, const QVector<FilePoint> &points, const QVector<FilePlane> &planes,
                       const QVector<FileCurve> &curves, const QVector<FileFrame> &frames);

// Whether the file is one import_neutral reads (by its extension).
bool is_neutral_file(const QString &path);

} // namespace cadcat
