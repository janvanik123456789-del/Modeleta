#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Units (the classic Units): the unit each measured magnitude is shown in, and its decimal places. The model
// itself stays in millimetres and degrees; the units are for what Measure says.

#include <QSettings>
#include <QString>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cadcat {

struct NgUnit {
    const char *id;       // what the settings keep
    const char *symbol;   // what is shown
    double per_base;      // how many of this unit a millimetre (mm2, mm3, degree) makes
};

inline constexpr NgUnit kLengthUnits[] = {
    {"mm", "mm", 1.0}, {"cm", "cm", 0.1}, {"m", "m", 0.001}};
inline constexpr NgUnit kAreaUnits[] = {
    {"mm2", "mm²", 1.0}, {"cm2", "cm²", 0.01}, {"m2", "m²", 1e-6}};
inline constexpr NgUnit kVolumeUnits[] = {
    {"mm3", "mm³", 1.0}, {"cm3", "cm³", 0.001}, {"m3", "m³", 1e-9}, {"L", "L", 1e-6}};
inline constexpr NgUnit kAngleUnits[] = {{"deg", "deg", 1.0}, {"rad", "rad", 3.14159265358979323846 / 180.0}};

struct NgUnitsSettings {
    int decimals = 3;
    QString length = QStringLiteral("mm");
    QString area = QStringLiteral("mm2");
    QString volume = QStringLiteral("mm3");
    QString angle = QStringLiteral("deg");

    template <std::size_t N>
    static const NgUnit &find(const NgUnit (&list)[N], const QString &id) {
        for (const NgUnit &unit : list) {
            if (id == QLatin1String(unit.id)) {
                return unit;
            }
        }
        return list[0];
    }

    // A value in millimetres (mm2, mm3, degrees) as a number of the chosen unit.
    double length_value(double mm) const { return mm * find(kLengthUnits, length).per_base; }
    double area_value(double mm2) const { return mm2 * find(kAreaUnits, area).per_base; }
    double volume_value(double mm3) const { return mm3 * find(kVolumeUnits, volume).per_base; }
    double angle_value(double degrees) const { return degrees * find(kAngleUnits, angle).per_base; }

    QString number(double value) const { return QString::number(value, 'f', decimals); }
    QString length_text(double mm) const {
        return number(length_value(mm)) + QLatin1Char(' ') + QLatin1String(find(kLengthUnits, length).symbol);
    }
    QString area_text(double mm2) const {
        return number(area_value(mm2)) + QLatin1Char(' ') + QString::fromUtf8(find(kAreaUnits, area).symbol);
    }
    QString volume_text(double mm3) const {
        return number(volume_value(mm3)) + QLatin1Char(' ') + QString::fromUtf8(find(kVolumeUnits, volume).symbol);
    }
    QString angle_text(double degrees) const {
        return number(angle_value(degrees)) + QLatin1Char(' ') + QLatin1String(find(kAngleUnits, angle).symbol);
    }

    static NgUnitsSettings load() {
        QSettings q;
        NgUnitsSettings s;
        s.decimals = std::clamp(q.value(QStringLiteral("units/decimals"), s.decimals).toInt(), 0, 8);
        s.length = q.value(QStringLiteral("units/length"), s.length).toString();
        s.area = q.value(QStringLiteral("units/area"), s.area).toString();
        s.volume = q.value(QStringLiteral("units/volume"), s.volume).toString();
        s.angle = q.value(QStringLiteral("units/angle"), s.angle).toString();
        return s;
    }

    void save() const {
        QSettings q;
        q.setValue(QStringLiteral("units/decimals"), decimals);
        q.setValue(QStringLiteral("units/length"), length);
        q.setValue(QStringLiteral("units/area"), area);
        q.setValue(QStringLiteral("units/volume"), volume);
        q.setValue(QStringLiteral("units/angle"), angle);
    }
};

} // namespace cadcat
