#pragma once

// SPDX-License-Identifier: MIT
//
// The classic Pad Definition dialog: First Limit and Second Limit (type, length, limit object with its offset),
// the Profile (the sketch, picked from the part's sketches, Thick with Reverse Side), Thin Pad, Mirrored
// extent (the second limit takes the first's) and Reverse Direction. Preview waits greyed.

#include "NgPad.hpp"

#include <QJsonObject>
#include <QString>
#include <QVector>

class QPixmap;
class QWidget;

namespace cadcat {

// What the part offers to choose from: its sketches, the planes and the faces a limit can reach.
struct NgPadChoice {
    QString label;
    QString uid;          // a sketch's uid
    QJsonObject object;   // a plane's or a face's kernel <object>
};

struct NgPadChoices {
    QVector<NgPadChoice> sketches;
    QVector<NgPadChoice> planes;
    QVector<NgPadChoice> surfaces;
};

// Shows the dialog over `settings` (the values it starts with); true when OK was pressed.
bool run_pad_dialog(QWidget *parent, const NgPadChoices &choices, NgPadSettings &settings,
                    const QString &title = QStringLiteral("Pad Definition"));

// The dialog's picture, without showing it (the verification: cadcat-pad-shot <file.png>).
QPixmap render_pad_dialog(const NgPadChoices &choices, NgPadSettings &settings);

} // namespace cadcat
