// SPDX-License-Identifier: MIT
//
// The graphic properties (app/NgGraphics.hpp) without a window: set, reset, and the round trip through the design's text. ctest `graphics.model`.

#include "NgGraphics.hpp"

#include <QJsonDocument>
#include <QVariant>

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace cadcat;
    NgGraphics graphics;
    set_graphic_field(graphics, body_key("F2.b0"), NgGraphicField::Color, QVariant::fromValue(QColor(200, 30, 30)));
    set_graphic_field(graphics, body_key("F2.b0"), NgGraphicField::Opacity, 40);
    set_graphic_field(graphics, body_key("F2.b0"), NgGraphicField::Width, 3);
    set_graphic_field(graphics, body_key("F2.b0"), NgGraphicField::LineType, 2);
    set_graphic_field(graphics, face_key("F2.b0", "F2:top"), NgGraphicField::Color, QVariant::fromValue(QColor(0, 0, 255)));
    set_graphic_field(graphics, construction_key("F7"), NgGraphicField::Symbol, 6);
    set_graphic_field(graphics, body_key("F2.b0"), NgGraphicField::EdgeColor, QVariant::fromValue(QColor(255, 128, 0)));
    check(graphics.size() == 3, "three things carry a graphic");
    check(graphics.value(body_key("F2.b0")).edge_color == QColor(255, 128, 0), "a body's edge colour is kept");
    check(graphics.value(body_key("F2.b0")).opacity == 40 && graphics.value(body_key("F2.b0")).width == 3, "a body's opacity and line width are kept");

    // Through the text the design keeps them in, and back.
    const QByteArray text = QJsonDocument(graphics_to_json(graphics)).toJson(QJsonDocument::Compact);
    const NgGraphics back = graphics_from_json(QJsonDocument::fromJson(text).object());
    check(back == graphics, "the graphics survive their text");
    check(back.value(construction_key("F7")).symbol == 6, "a point's symbol survives");

    // Auto: an empty value takes a field back; a graphic with nothing left goes away.
    set_graphic_field(graphics, face_key("F2.b0", "F2:top"), NgGraphicField::Color, QVariant());
    check(!graphics.contains(face_key("F2.b0", "F2:top")), "a face with no colour left carries nothing");
    set_graphic_field(graphics, body_key("F2.b0"), NgGraphicField::Opacity, QVariant());
    check(graphics.value(body_key("F2.b0")).opacity == -1 && graphics.value(body_key("F2.b0")).width == 3, "auto opacity leaves the rest");
    clear_graphic(graphics, body_key("F2.b0"));
    check(!graphics.contains(body_key("F2.b0")), "reset takes every field back");

    // A value out of range is held to it.
    set_graphic_field(graphics, body_key("F9.b0"), NgGraphicField::Width, 99);
    check(graphics.value(body_key("F9.b0")).width == 8, "a width is held to 8");

    // The cascade: face over feature over body over part.
    {
        NgGraphics look;
        const QColor red(220, 0, 0), green(0, 200, 0), blue(0, 0, 220), grey(90, 90, 90);
        const QStringList round{"F5:fillet(E{F2:end|F2:side(c1)})"}, top{"F2:end(r)"}, copy{"F7:inst1(F4:side(c1))"};
        check(features_of_face_name(round.first()) == QStringList{"F5"}, "a fillet's face is the fillet's");
        check(features_of_face_name(copy.first()) == QStringList({"F7", "F4"}), "a copy's face is the pattern's, then the original's");
        check(!face_look(look, "F2.b0", "", top).color.isValid(), "nothing set is auto");
        look[part_key()].color = grey;
        check(face_look(look, "F2.b0", "", round).color == grey, "a face takes the part's colour");
        look[body_key("F2.b0")].color = blue;
        check(face_look(look, "F2.b0", "", round).color == blue, "the body goes over the part");
        look[feature_key("F2.b0", "F5")].color = red;
        check(face_look(look, "F2.b0", "", round).color == red, "the feature goes over the body");
        check(face_look(look, "F2.b0", "", top).color == blue, "a face of another feature keeps the body's");
        look[face_key("F2.b0", round.first())].color = green;
        check(face_look(look, "F2.b0", "", round).color == green, "the face goes over the feature");
        look[feature_key("F2.b0", "F5")].opacity = 40;
        check(face_look(look, "F2.b0", "", round).opacity == 40, "each attribute comes from the nearest level that sets it");
        look.remove(face_key("F2.b0", round.first()));
        check(face_look(look, "F2.b0", "", round).color == red, "taking a level back falls to the one above");
        look[feature_key("F2.b0", "F4")].color = green;
        check(face_look(look, "F2.b0", "", copy).color == green, "a copy inherits the original's colour");
        look[feature_key("F2.b0", "F7")].color = red;
        check(face_look(look, "F2.b0", "", copy).color == red, "the pattern's own colour goes over it");
    }
    {
        NgGraphics look;
        const QColor red(220, 0, 0), green(0, 200, 0), blue(0, 0, 220);
        const QStringList face{"F2:end(r)"};
        look[QStringLiteral("~f:B1|F2:end(r)")].color = red;
        check(face_look(look, "B1", "O3", face).color == red, "an assembly shows what the part's file has");
        look[occurrence_key("O3")].color = blue;
        check(face_look(look, "B1", "O3", face).color == blue, "the part's colour in this assembly goes over its file");
        check(face_look(look, "B1", "O4", face).color == red, "another placement of the part is untouched");
        check(body_look(look, "B1", "O3/O9").color == blue, "a part inside a sub-assembly takes the sub-assembly's colour");
        look[face_key("B1", "F2:end(r)")].color = green;
        check(face_look(look, "B1", "O3", face).color == green, "the assembly's own face goes over all of them");
    }

    std::printf(failures == 0 ? "graphics.model OK\n" : "graphics.model FAILED\n");
    return failures == 0 ? 0 : 1;
}
