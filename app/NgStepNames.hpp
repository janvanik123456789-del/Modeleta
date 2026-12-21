#pragma once

// SPDX-License-Identifier: MIT
//
// The names a STEP file gives its solids. The kernel names the body of a single-solid part after the part
// (the solid "Koule_R40" of the product "Koule" comes back as "Koule"), but classic CAD shows the solid's own
// name, and the people who made the file expect it. The file is read as text, without the kernel: which
// product owns which solids is written in its shape definitions (a plain reading of ISO 10303-21).

#include <QHash>
#include <QString>
#include <QStringList>

namespace cadcat {

// The solids' names of the STEP text, by the name of the product that owns them, in the order they are
// written. A product without a named solid is left out.
QHash<QString, QStringList> step_solid_names_of(const QString &text);

// The same for a file; empty when it cannot be read.
QHash<QString, QStringList> step_solid_names(const QString &path);

} // namespace cadcat
