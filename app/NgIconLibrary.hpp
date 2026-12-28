#pragma once

// SPDX-License-Identifier: MIT
//
// The icons that come with the program besides the ones it draws itself (NgIcons.hpp): pictures taken over from
// other open projects, kept as SVG files in resources/icons/<source>/ and built in as :/icons/<source>/<name>.svg.
// The icon picker (Options > Look > Commands) shows them by theme. A choice is kept as "lib:<source>/<name>".

#include <QIcon>
#include <QString>
#include <QStringList>

#include <vector>

namespace cadcat {

struct NgIconGroup {
    QString source;   // "mitcad"
    QString id;       // "sketch", "weld", ... stable
    QString title;    // translated
};

// The sources, in the order the picker lists them: id and the name shown.
std::vector<std::pair<QString, QString>> ng_icon_sources();
// The themes of one source that hold at least one icon.
std::vector<NgIconGroup> ng_icon_groups(const QString &source);
// The names of the icons of one theme (sorted).
QStringList ng_icon_names(const QString &source, const QString &group);
// The icon "<source>/<name>" stands for (null when there is none).
QIcon ng_library_icon(const QString &path);
// The icon "<source>/<name>" that stands for the program's icon `key` in that source; empty when the source has none.
QString ng_icon_counterpart(const QString &source, const QString &key);
// The theme an icon name belongs to; "general" when no rule names it.
QString ng_icon_group_of(const QString &source, const QString &name);

} // namespace cadcat
