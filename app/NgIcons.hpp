#pragma once

// SPDX-License-Identifier: MIT
//
// The toolbar icons, drawn here with QPainter in a 24 x 24 grid (own drawings - no picture files,
// no one else's artwork). One key per command; an unknown key gives an empty icon. The icons are
// rendered at the screen's pixel ratio, so they stay sharp at 125 % and 150 %.

#include <QIcon>
#include <QString>

namespace cadcat {

// Keys: new open save print cut copy paste undo redo help examine fit pan rotate zoom_in zoom_out
//       normal multiview iso viewmode hide swap
// and the specification tree's: part product plane body sketch pad pocket shaft groove hole fillet
//       chamfer shell draft add remove intersect pattern rib loft axis_system line point
//       axis_folder constraints constraint feature
QIcon toolbar_icon(const QString &key);
// The key an icon was drawn from by toolbar_icon (copies of the icon share it); empty for any other icon.
QString toolbar_icon_key(const QIcon &icon);
// Gives an icon from elsewhere (a picture of the icon library) a key, so that its button keeps the command id of the key.
void name_toolbar_icon(const QIcon &icon, const QString &key);
// The keys of all icons toolbar_icon can draw, sorted.
QStringList toolbar_icon_keys();

} // namespace cadcat
