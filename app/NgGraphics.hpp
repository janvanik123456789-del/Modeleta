// SPDX-License-Identifier: MIT
//
// Graphic properties of the things a part or an assembly shows (the classic Graphic Properties toolbar): the fill colour of a body or of
// a face of it, its opacity, the width and type of the lines that draw its edges, the symbol of a point. The kernel does not carry
// them, so they are CADCAT's own: kept in the design's part_state (docs/SKELETON.md) and drawn by the viewer. A value that was never set
// is "auto": the look the view gives it by itself.
#pragma once

#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace cadcat {

struct NgGraphic {
    QColor color;          // invalid: auto (the fill of a body or face, the colour of a point, an axis, a plane)
    QColor edge_color;     // the lines that draw the edges of a body; invalid: auto
    int opacity = -1;      // 0 (clear) to 100 (opaque); -1: auto
    int width = 0;         // thickness of the lines, 1 to 8; 0: auto
    int line_type = 0;     // 1 solid, 2 dashed, 3 long dashes, 4 dash-dot, 5 long-short, 6 dotted, 7 dash-solid; 0: auto
    int symbol = 0;        // a point's: 1 dot, 2 cross (x), 3 plus, 4 circle, 5 square, 6 star; 0: auto

    bool empty() const { return !color.isValid() && !edge_color.isValid() && opacity < 0 && width == 0 && line_type == 0 && symbol == 0; }
    QJsonObject to_json() const;
    static NgGraphic from_json(const QJsonObject &object);
    bool operator==(const NgGraphic &other) const {
        return color == other.color && edge_color == other.edge_color && opacity == other.opacity && width == other.width && line_type == other.line_type && symbol == other.symbol;
    }
};

// What carries a graphic: the key names it. A body is "b:<uid>", a face of it "f:<body uid>|<face name>", a point, plane or axis the
// part holds "c:<feature uid>".
using NgGraphics = QHash<QString, NgGraphic>;

QString body_key(const QString &body_uid);
QString face_key(const QString &body_uid, const QString &face_name);
QString construction_key(const QString &feature_uid);

// A feature's look on a body - the faces of it the feature made - is "p:<body uid>|<feature uid>"; the whole part is "a:"; a part as
// it stands in this assembly "o:<occurrence path>". What an assembly takes over from its parts' files carries "~" before its key: the
// assembly's own look goes over it.
QString feature_key(const QString &body_uid, const QString &feature_uid);
QString part_key();
QString occurrence_key(const QString &path);

// The features a face comes from, told by its name, the nearest first: "F7:inst1(F4:side(c1))" is the pattern F7's copy of F4's face.
QStringList features_of_face_name(const QString &face_name);

// The look of a body (at `path` in an assembly, "" in a part) and of one of its faces (every name it has): of each attribute the nearest
// level that sets it - face, feature, body, part. Nothing set: auto.
NgGraphic body_look(const NgGraphics &graphics, const QString &body_uid, const QString &path);
NgGraphic face_look(const NgGraphics &graphics, const QString &body_uid, const QString &path, const QStringList &face_names);

QJsonObject graphics_to_json(const NgGraphics &graphics);
NgGraphics graphics_from_json(const QJsonObject &object);

// One attribute of a graphic: which, and its value (a colour, a number). "Auto" is the empty value.
enum class NgGraphicField { Color, EdgeColor, Opacity, Width, LineType, Symbol };
void set_graphic_field(NgGraphics &graphics, const QString &key, NgGraphicField field, const QVariant &value);   // an empty value: auto
void clear_graphic(NgGraphics &graphics, const QString &key);                                                      // every field back to auto

} // namespace cadcat
