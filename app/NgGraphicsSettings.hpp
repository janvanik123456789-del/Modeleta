#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Graphics (docs/NASTAVENI.md): what the 3D view looks like. Colours are stored as sRGB QColor;
// the defaults are the look CADCAT had before the page existed (given in OCCT's linear RGB, converted here).

#include <QColor>
#include <QSettings>
#include <algorithm>
#include <QString>

#include <cmath>

namespace cadcat {

inline QColor color_from_linear(double r, double g, double b) {
    const auto to_srgb = [](double c) {
        const double v = c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
        return static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
    };
    return QColor(to_srgb(r), to_srgb(g), to_srgb(b));
}

struct NgGraphicsSettings {
    // Background: a gradient from top to bottom or one flat colour (the top one).
    bool background_gradient = true;
    QColor background_top = color_from_linear(0.10, 0.12, 0.16);
    QColor background_bottom = color_from_linear(0.38, 0.45, 0.55);

    // Highlights: what is picked, and what lies under the cursor before the click.
    QColor selected = color_from_linear(1.0, 0.5, 0.0);
    QColor preselected = color_from_linear(0.0, 1.0, 1.0);

    // Bodies: the colour of a body that was given none, its edges.
    QColor body = color_from_linear(0.70, 0.74, 0.80);
    bool edges_shown = true;
    QColor edge = color_from_linear(0.12, 0.13, 0.15);
    double edge_width = 1.0;

    // Light: "key" is one light from the upper left of the camera (Mitcad's), "head" a lamp at the eye.
    QString light = QStringLiteral("key");
    double ambient = 0.35;

    // Anti-aliasing: samples per pixel (0, 2, 4 or 8).
    int msaa = 4;

    // Accuracy of the meshes (the classic 3D accuracy): a sag in mm that does not depend on the size of the body, or a
    // coefficient (0.1 to 1) of the body's size: sag = coefficient x radius of the body's sphere / 100. 0.2 is the
    // mesh CADCAT had before the setting.
    bool sag_fixed = false;
    double sag_value = 0.2;
    double sag_coefficient = 0.2;

    // View mode (the classic View Mode Customization). Edges: "all", "half" (smooth edges weaker) or "sharp" (smooth
    // edges, and the seams of round faces, are not drawn).
    QString edges_mode = QStringLiteral("all");
    bool vertices_shown = false;
    bool triangles_shown = false;
    int isolines = 0;        // isoparametric lines across each face, in U and in V (0 to 10)
    bool z_buffer = false;   // the construction geometry hides behind bodies

    static NgGraphicsSettings load() {
        QSettings q;
        NgGraphicsSettings d;
        const auto color = [&q](const char *key, const QColor &fallback) {
            const QColor c(q.value(QString::fromLatin1(key), fallback.name()).toString());
            return c.isValid() ? c : fallback;
        };
        NgGraphicsSettings s;
        s.background_gradient = q.value(QStringLiteral("graphics/background_gradient"), d.background_gradient).toBool();
        s.background_top = color("graphics/background_top", d.background_top);
        s.background_bottom = color("graphics/background_bottom", d.background_bottom);
        s.selected = color("graphics/selected", d.selected);
        s.preselected = color("graphics/preselected", d.preselected);
        s.body = color("graphics/body", d.body);
        s.edges_shown = q.value(QStringLiteral("graphics/edges_shown"), d.edges_shown).toBool();
        s.edge = color("graphics/edge", d.edge);
        s.edge_width = std::clamp(q.value(QStringLiteral("graphics/edge_width"), d.edge_width).toDouble(), 0.5, 5.0);
        s.light = q.value(QStringLiteral("graphics/light"), d.light).toString() == QLatin1String("head") ? QStringLiteral("head")
                                                                                                          : QStringLiteral("key");
        s.ambient = std::clamp(q.value(QStringLiteral("graphics/ambient"), d.ambient).toDouble(), 0.0, 1.0);
        s.sag_fixed = q.value(QStringLiteral("graphics/sag_fixed"), d.sag_fixed).toBool();
        s.sag_value = std::clamp(q.value(QStringLiteral("graphics/sag_value"), d.sag_value).toDouble(), 0.01, 10.0);
        s.sag_coefficient = std::clamp(q.value(QStringLiteral("graphics/sag_coefficient"), d.sag_coefficient).toDouble(), 0.1, 1.0);
        const QString mode = q.value(QStringLiteral("graphics/edges_mode"), d.edges_mode).toString();
        s.edges_mode = (mode == QLatin1String("half") || mode == QLatin1String("sharp")) ? mode : QStringLiteral("all");
        s.vertices_shown = q.value(QStringLiteral("graphics/vertices_shown"), d.vertices_shown).toBool();
        s.triangles_shown = q.value(QStringLiteral("graphics/triangles_shown"), d.triangles_shown).toBool();
        s.isolines = std::clamp(q.value(QStringLiteral("graphics/isolines"), d.isolines).toInt(), 0, 10);
        s.z_buffer = q.value(QStringLiteral("graphics/z_buffer"), d.z_buffer).toBool();
        const int msaa = q.value(QStringLiteral("graphics/msaa"), d.msaa).toInt();
        s.msaa = (msaa == 0 || msaa == 2 || msaa == 8) ? msaa : 4;
        return s;
    }

    void save() const {
        QSettings q;
        q.setValue(QStringLiteral("graphics/background_gradient"), background_gradient);
        q.setValue(QStringLiteral("graphics/background_top"), background_top.name());
        q.setValue(QStringLiteral("graphics/background_bottom"), background_bottom.name());
        q.setValue(QStringLiteral("graphics/selected"), selected.name());
        q.setValue(QStringLiteral("graphics/preselected"), preselected.name());
        q.setValue(QStringLiteral("graphics/body"), body.name());
        q.setValue(QStringLiteral("graphics/edges_shown"), edges_shown);
        q.setValue(QStringLiteral("graphics/edge"), edge.name());
        q.setValue(QStringLiteral("graphics/edge_width"), edge_width);
        q.setValue(QStringLiteral("graphics/light"), light);
        q.setValue(QStringLiteral("graphics/ambient"), ambient);
        q.setValue(QStringLiteral("graphics/msaa"), msaa);
        q.setValue(QStringLiteral("graphics/sag_fixed"), sag_fixed);
        q.setValue(QStringLiteral("graphics/sag_value"), sag_value);
        q.setValue(QStringLiteral("graphics/sag_coefficient"), sag_coefficient);
        q.setValue(QStringLiteral("graphics/edges_mode"), edges_mode);
        q.setValue(QStringLiteral("graphics/vertices_shown"), vertices_shown);
        q.setValue(QStringLiteral("graphics/triangles_shown"), triangles_shown);
        q.setValue(QStringLiteral("graphics/isolines"), isolines);
        q.setValue(QStringLiteral("graphics/z_buffer"), z_buffer);
    }
};

} // namespace cadcat
