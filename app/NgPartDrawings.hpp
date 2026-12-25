// SPDX-License-Identifier: MIT
//
// The set of drawings of an assembly in one drawing: a sheet of the whole assembly, then a sheet of every different
// part (of every body where a part has more of them), each with its views and title. Kernel commands only, no window,
// so it can be run without the user interface.
#pragma once

#include <QJsonObject>
#include <QString>

namespace cadcat {

class NgDocument;

// Adds to `document` (a drawing file of an assembly) such a drawing. `add` is the add_drawing command with what the
// user's settings say (projection, template, author). Returns the number of sheets, 0 with `error` set when none.
int make_part_drawings(NgDocument &document, QJsonObject add, QString *error);

}   // namespace cadcat
