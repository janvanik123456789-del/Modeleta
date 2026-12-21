// SPDX-License-Identifier: MIT
//
// Which elements of a sketch have a defined shape but a free place (classic CAD draws them blue). The kernel does not
// say it, so it is tried on the live document and the trial is undone. A function of its own so that a test
// can run it on a kernel sketch without a window (ctest `sketch.states`).
#pragma once

#include <QJsonObject>
#include <QSet>
#include <QString>

namespace cadcat {

class NgDocument;

struct NgSketchShape {
    bool over_constrained = false;      // the kernel reports conflicts: everything is drawn red
    QSet<QString> defined;              // ids of elements whose shape is defined (their place may be free)
};

// `sketch` is the kernel's `sketch` query answer for `uid`. The document is left as it was found.
NgSketchShape sketch_shape(NgDocument &document, const QString &uid, const QJsonObject &sketch);

} // namespace cadcat
