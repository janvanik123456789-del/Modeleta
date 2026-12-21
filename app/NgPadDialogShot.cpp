// SPDX-License-Identifier: MIT
//
// The Pad Definition dialog as a picture, without a click: `cadcat-pad-shot out.png [mirrored|plane]`.

#include "NgPadDialog.hpp"

#include <QApplication>
#include <QPixmap>

int main(int argc, char **argv) {
    QApplication application(argc, argv);
    if (argc < 2) {
        return 2;
    }
    cadcat::NgPadChoices choices;
    choices.sketches = {{QStringLiteral("Sketch.1"), QStringLiteral("F1"), {}}, {QStringLiteral("Sketch.2"), QStringLiteral("F3"), {}}};
    choices.planes = {{QStringLiteral("xy plane"), QString(), QJsonObject{{"type", "plane"}, {"plane", "xy"}}},
                      {QStringLiteral("yz plane"), QString(), QJsonObject{{"type", "plane"}, {"plane", "yz"}}}};
    choices.surfaces = {{QStringLiteral("Body1: end face"), QString(), QJsonObject{{"type", "face"}, {"body", "F2.b0"}, {"face", "F2:end"}}}};
    cadcat::NgPadSettings settings;
    settings.profile = QStringLiteral("F3");
    if (argc > 2 && QString::fromLatin1(argv[2]) == QLatin1String("mirrored")) {
        settings.mirrored = true;
    }
    if (argc > 2 && QString::fromLatin1(argv[2]) == QLatin1String("plane")) {
        settings.first.kind = cadcat::NgPadLimit::Kind::UpToPlane;
        settings.first.object = choices.planes.at(1).object;
        settings.first.offset = 5;
    }
    return cadcat::render_pad_dialog(choices, settings).save(QString::fromLocal8Bit(argv[1])) ? 0 : 1;
}
