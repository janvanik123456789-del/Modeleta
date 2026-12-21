#include <vector>
// SPDX-License-Identifier: MIT
//
// Draws every toolbar icon in a row on the toolbar's grey, once at its real size and once
// enlarged, into a PNG: `cadcat-icons-sheet out.png`. For looking at the icons without the
// application (the icons are code, there are no picture files to open).

#include "NgIcons.hpp"

#include <QGuiApplication>
#include <QImage>
#include <QPainter>

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const char *keys[] = {"new", "open", "save", "print", "cut", "copy", "paste", "undo", "redo", "help",
                          "examine", "fit", "pan", "rotate", "zoom_in", "zoom_out", "normal",
                          "multiview", "iso", "viewmode", "hide", "swap", "part", "product", "plane", "plane_xy", "plane_yz", "plane_zx", "body", "sketch",
                          "pad", "pocket", "shaft", "groove", "slot", "body_new", "hole", "fillet", "chamfer", "shell", "draft",
                          "add", "remove", "intersect", "mirror", "pattern", "rib", "loft", "axis_system", "line",
                          "point", "axis_folder", "constraints", "constraint", "constraint_coincidence", "constraint_angle",
                          "constraint_contact", "feature",
                          "sk_horizontal", "sk_vertical", "sk_parallel", "sk_perpendicular", "sk_coincident", "sk_tangent",
                          "sk_equal", "sk_concentric", "sk_midpoint", "sk_collinear", "sk_symmetric", "sk_fix",
                          "select", "line", "geo_rectangle", "geo_circle", "geo_arc", "point", "sk_corner", "geo_set", "gs_point", "gs_points_repeat", "gs_line", "gs_axis", "gs_polyline", "gs_project", "gs_intersect", "gs_extrude", "gs_revolve", "gs_sphere", "gs_cylinder", "gs_offset", "gs_sweep", "gs_fill", "gs_boundary", "gs_loft", "gs_blend", "gs_join", "gs_split", "gs_fillet", "gs_extrapolate", "gs_circle", "gs_spline", "gs_corner", "gs_heal", "gs_extract", "gs_edge_fillet", "gs_var_fillet", "gs_translate", "gs_rotate", "gs_symmetry", "gs_scaling", "gs_affinity", "gs_connect", "gs_conic", "gs_helix", "gs_spiral", "gs_spine", "gs_curve_smooth", "gs_untrim", "gs_trim", "trim", "sk_break", "sk_close", "sk_complement", "erase", "dimension",
                          "sk_constraints", "exit_sketch", "sk_project", "sk_intersect", "sk_silhouette", "sk_view",
                          "sk_rect_oriented", "sk_rect_centered", "sk_parallelogram", "sk_parallelogram_c", "sk_slot", "sk_slot_arc", "sk_keyhole", "sk_hexagon", "sk_circle3", "sk_circle_xy", "sk_circle_tan3", "sk_arc_center", "sk_arc_limits", "sk_spline", "sk_connect", "sk_ellipse", "sk_parabola", "sk_hyperbola", "sk_conic", "sk_mirror", "sk_symmetry", "sk_translate", "sk_rotate", "sk_scale", "sk_offset"};
    // `cadcat-icons-sheet out.png key key ...`: only the icons named.
    std::vector<QString> chosen;
    for (int i = 2; i < argc; ++i) {
        chosen.push_back(QString::fromLatin1(argv[i]));
    }
    if (chosen.empty()) {
        for (const char *key : keys) {
            chosen.push_back(QString::fromLatin1(key));
        }
    }
    const int count = int(chosen.size());
    QImage image(count * 56 + 8, 24 + 8 + 96 + 16, QImage::Format_ARGB32);
    image.fill(QColor(222, 222, 222));
    QPainter painter(&image);
    for (int i = 0; i < count; ++i) {
        const QIcon icon = cadcat::toolbar_icon(chosen[i]);
        icon.paint(&painter, QRect(8 + i * 56, 4, 24, 24));
        icon.paint(&painter, QRect(4 + i * 56, 36, 48, 48));
        icon.paint(&painter, QRect(4 + i * 56, 88, 48, 48), Qt::AlignCenter, QIcon::Disabled);
    }
    painter.end();
    return image.save(QString::fromLocal8Bit(argc > 1 ? argv[1] : "icons.png")) ? 0 : 1;
}
