// SPDX-License-Identifier: MIT
//
// The dimension styles of drawings: the built-in ones, the user's own (QSettings) and which one new drawings get.
// A style's values are the kernel's `dimension_style` object (core/model/src/drawing/style.rs).
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

namespace cadcat {

struct NgDimensionStyle {
    QString name;         // as shown; a built-in one's in the language of the program
    QJsonObject values;
    bool built_in = false;
};

// The built-in styles first, then the user's by name.
QList<NgDimensionStyle> dimension_styles();
QList<NgDimensionStyle> built_in_dimension_styles();

// The style new drawings get (and an assistant's, through the file the choice is also written to).
QString current_dimension_style_name();
QJsonObject current_dimension_style();

// Keeps the user's styles and the choice.
void store_dimension_styles(const QList<NgDimensionStyle> &styles, const QString &current);

} // namespace cadcat
