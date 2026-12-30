// SPDX-License-Identifier: MIT
#include "NgIconLibrary.hpp"

#include <QHash>

#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QScreen>
#include <QSvgRenderer>
#include <QMap>

#include <algorithm>

namespace cadcat {

namespace {

struct Theme {
    const char *id;
    const char *title;      // English source, translated for the picker
    QStringList tokens;     // "word" is that name, "word*" starts with it, "*word" ends with it
};

// MitCad's icons by theme. The first theme that names an icon takes it, so the narrow ones stand first.
const std::vector<Theme> &mitcad_themes() {
    static const std::vector<Theme> themes = {
        {"sheet", "Sheet metal", {"sheet-*", "flat-pattern", "bend-table"}},
        {"weld", "Welding", {"weld-*", "welds-list", "weld"}},
        {"cnc", "CNC machining", {"cnc-*"}},
        {"print3d", "3D printing", {"print-3d", "print-analysis", "print-plates", "print-process", "print-settings"}},
        {"gears", "Gears and mechanisms", {"gear-*", "gear", "pulley*", "bearing", "gravity"}},
        {"render", "Rendering and appearance", {"render-*", "appearance", "decal", "environment", "environment-map", "visual-style", "material", "plastic", "plastic-rules"}},
        {"mesh", "Mesh and point clouds", {"mesh-*", "point-cloud*", "convert-mesh", "insert-mesh", "insert-points", "convert-projected"}},
        {"drawing", "Drawing and annotation", {"drawing", "drawing-*", "annotations", "parts-list"}},
        {"analysis", "Analysis and measuring",
         {"*-analysis", "zebra-analysis", "curvature", "curvature-comb", "curvature-map", "measure", "minimum-distance", "check-geometry", "min-radius",
          "interference", "center-of-mass"}},
        {"construction", "Construction geometry",
         {"plane-*", "offset-plane", "construction-axis", "construction-point", "build-axis-*", "origin", "coordinate-system", "centerline", "joint-origin"}},
        {"timber", "Timber and building", {"build-*", "casework", "panelize", "mortise-tenon", "wood-joint", "kerf_cuts", "router_edge"}},
        {"assembly", "Assembly and joints",
         {"joint", "as-built-joint", "drive-joint", "rigid-group", "component", "component-grounded", "contact-set", "motion-*", "link", "insert-component",
          "explode-view", "explode", "configurations", "ground", "position", "attach-design"}},
        {"surface", "Surfaces",
         {"surface-*", "blend-*", "boundary-*", "match-surface", "offset-surface", "ruled-surface", "patch", "stitch", "unstitch", "fair-surface", "midsurface",
          "fill-cavity", "replace-face", "face-edit", "split-face", "move-face", "pick-face", "isoparametric-curve", "reverse-normal", "profile-boundary"}},
        {"sketch", "Sketch",
         {"sketch*", "arc-*", "circle*", "line*", "rectangle*", "polygon*", "ellipse", "spline-*", "slot*", "point", "midpoint", "equation-curve", "conic",
          "constraint*", "coincident", "collinear", "concentric", "equal*", "fix", "parallel", "perpendicular", "tangent", "horizontal-vertical", "symmetry",
          "auto-constrain", "show-unconstrained", "snap-grid", "grid", "trim", "extend", "extend-to-meet", "offset", "mirror", "dimension", "finish-sketch",
          "project", "construction", "construction-set", "create-block", "edit-block", "insert-block", "finish-block", "explode-block", "explode-text", "text",
          "image-calibrate", "image-reference", "insert-svg", "insert-dxf", "continuity-analysis", "cell-grid", "break"}},
        {"features", "Solid features",
         {"extrude", "revolve", "sweep", "loft", "hole", "fillet", "chamfer", "shell", "rib", "thicken", "draft", "thread", "coil", "emboss", "pipe", "press-pull",
          "split", "combine", "base-feature", "body", "box", "cylinder", "sphere", "cone", "torus", "primitive", "*pattern", "pattern-*", "feature", "dogbone",
          "perforate", "helix", "flex", "flex-hang", "cut", "scale", "form", "envelope", "sketches-through", "suppress", "cube-grip", "move", "move-along-*"}},
        {"view", "View and selection",
         {"view-*", "fit", "full-screen", "orientation-cube", "perspective", "orthographic", "look-at", "turntable", "named-view", "eye*", "isolate", "select*",
          "invert-selection", "orientation", "reorient-design", "section-analysis"}},
        {"files", "Files and project",
         {"new-*", "open*", "save*", "import", "export*", "folder*", "cloud*", "print", "insert-*", "library", "git-remote", "version*", "recover", "recompute-all",
          "remote-*", "qr-code", "macro-*", "run-script", "browser", "web*", "home", "versions", "update", "timeline"}},
    };
    return themes;
}

// SolidCraft's icons that are free to use (MIT OR Apache-2.0; the rest of its artwork is under a licence that keeps it to SolidCraft).
const std::vector<Theme> &solidcraft_themes() {
    static const std::vector<Theme> themes = {
        {"drawing", "Drawing and annotation", {"drawing_*"}},
        {"sheet", "Sheet metal", {"sheet_*"}},
        {"mesh", "Mesh and point clouds", {"insert_mesh", "mesh_reduce", "morph"}},
        {"timber", "Timber and building", {"finger_joint", "frame_trim", "tab_slot", "corner_join", "press_in_hardware"}},
    };
    return themes;
}

const std::vector<Theme> &themes_of(const QString &source) {
    static const std::vector<Theme> none;
    return source == QLatin1String("mitcad") ? mitcad_themes() : source == QLatin1String("solidcraft") ? solidcraft_themes() : none;
}

bool token_matches(const QString &token, const QString &name) {
    if (token.startsWith(QLatin1Char('*'))) {
        return name.endsWith(token.mid(1));
    }
    if (token.endsWith(QLatin1Char('*'))) {
        return name.startsWith(token.left(token.size() - 1));
    }
    return name == token;
}

const QMap<QString, QStringList> &names_by_group(const QString &source) {
    static QMap<QString, QMap<QString, QStringList>> sources;
    if (!sources.contains(source)) {
        QMap<QString, QStringList> built;
        QDirIterator it(QStringLiteral(":/icons/") + source, QStringList{QStringLiteral("*.svg")}, QDir::Files);
        while (it.hasNext()) {
            it.next();
            const QString name = it.fileInfo().completeBaseName();
            built[ng_icon_group_of(source, name)].append(name);
        }
        for (QStringList &names : built) {
            names.sort();
        }
        sources.insert(source, built);
    }
    return sources[source];
}

} // namespace

QString ng_icon_group_of(const QString &source, const QString &name) {
    for (const Theme &theme : themes_of(source)) {
        for (const QString &token : theme.tokens) {
            if (token_matches(token, name)) {
                return QString::fromLatin1(theme.id);
            }
        }
    }
    return QStringLiteral("general");
}

std::vector<std::pair<QString, QString>> ng_icon_sources() {
    return {{QStringLiteral("mitcad"), QStringLiteral("MitCad")}, {QStringLiteral("solidcraft"), QStringLiteral("SolidCraft")}};
}

std::vector<NgIconGroup> ng_icon_groups(const QString &source) {
    std::vector<NgIconGroup> out;
    const QMap<QString, QStringList> &have = names_by_group(source);
    for (const Theme &theme : themes_of(source)) {
        if (have.contains(QString::fromLatin1(theme.id))) {
            out.push_back({source, QString::fromLatin1(theme.id), QCoreApplication::translate("cadcat", theme.title)});
        }
    }
    if (have.contains(QStringLiteral("general"))) {
        out.push_back({source, QStringLiteral("general"), QCoreApplication::translate("cadcat", "General")});
    }
    return out;
}

QStringList ng_icon_names(const QString &source, const QString &group) {
    return names_by_group(source).value(group);
}

QString ng_icon_counterpart(const QString &source, const QString &key) {
    static const QHash<QString, QString> mitcad{
        {"pad", "extrude"},
        {"pocket", "cnc-pocket"},
        {"shaft", "revolve"},
        {"plane", "offset-plane"},
        {"gs_axis", "construction-axis"},
        {"sketch", "sketch"},
        {"select", "select"},
        {"line", "line"},
        {"point", "point"},
        {"sk_axis", "centerline"},
        {"sk_corner", "sketch-fillet"},
        {"trim", "trim"},
        {"sk_break", "sketch-break"},
        {"erase", "delete"},
        {"dimension", "dimension"},
        {"construction", "construction"},
        {"grid", "snap-grid"},
        {"sk_view", "look-at"},
        {"exit_sketch", "finish-sketch"},
        {"geo_rectangle", "rectangle"},
        {"sk_rect_oriented", "rectangle-3pt"},
        {"sk_rect_centered", "rectangle-center"},
        {"sk_slot", "slot"},
        {"sk_hexagon", "polygon"},
        {"geo_circle", "circle"},
        {"sk_circle3", "circle-3pt"},
        {"sk_circle_tan3", "circle-tangent"},
        {"geo_arc", "arc-3pt"},
        {"sk_arc_center", "arc-center"},
        {"sk_spline", "spline-fit"},
        {"sk_connect", "blend-curve"},
        {"sk_ellipse", "ellipse"},
        {"sk_mirror", "mirror"},
        {"sk_symmetry", "symmetry"},
        {"sk_translate", "move"},
        {"sk_scale", "sketch-scale"},
        {"sk_offset", "offset"},
        {"sk_project", "sketch-project"},
        {"sk_intersect", "sketch-intersect"},
        {"sk_constraints", "constraint"},
        {"sk_horizontal", "horizontal-vertical"},
        {"sk_coincident", "coincident"},
        {"sk_tangent", "tangent"},
        {"sk_equal", "equal"},
        {"sk_parallel", "parallel"},
        {"sk_perpendicular", "perpendicular"},
        {"sk_fix", "fix"},
        {"sk_midpoint", "midpoint"},
        {"sk_concentric", "concentric"},
        {"sk_collinear", "collinear"},
        {"sk_line_mid", "line-midpoint"},
        {"sk_slot_overall", "slot"},
        {"sk_slot_arc3", "slot-arc"},
        {"sk_polygon_edge", "polygon-edge"},
        {"sk_spline_control", "spline-control"},
        {"sk_split_point", "sketch-split"},
        {"sk_convert", "convert-projected"},
        {"sk_lines_arcs", "arc-tangent"},
        {"sk_simplify", "spline-fit"},
        {"sk_equation", "equation-curve"},
        {"sk_clean", "sketch-clean-up-projections"},
        {"sk_duplicates", "sketch-clean-up-stale-projections"},
        {"sk_join_ends", "stitch"},
        {"sk_close_line", "line"},
        {"sk_unlink", "link"},
        {"sk_link", "sketch-project-again"},
        {"sk_boundary", "profile-boundary"},
        {"sk_parameters", "parameters"},
        {"sk_rect_round", "rectangle-rounded"},
        {"sk_slot_center", "slot"},
        {"sk_slot_arc", "slot-arc"},
        {"sk_circle2", "circle-2pt"},
        {"sk_circle_tan2", "circle-tangent"},
        {"sk_arc_tangent", "arc-tangent"},
        {"sk_polygon_in", "polygon-inscribed"},
        {"sk_polygon_out", "polygon"},
        {"sk_conic", "conic"},
        {"sk_chamfer", "sketch-chamfer"},
        {"sk_extend", "extend"},
        {"sk_extend_meet", "extend-to-meet"},
        {"sk_text", "text"},
        {"sk_auto", "auto-constrain"},
        {"sk_import", "insert-dxf"},
        {"sk_symmetric", "symmetry"},
        {"sk_smooth", "curvature"},
        {"body_new", "body"},
        {"rib", "sweep"},
        {"hole", "hole"},
        {"fillet", "fillet"},
        {"chamfer", "chamfer"},
        {"draft", "draft"},
        {"shell", "shell"},
        {"thickness", "thicken"},
        {"thick_surface", "thicken"},
        {"remove_face", "face-edit"},
        {"move_face", "move-face"},
        {"bool_add", "combine"},
        {"pattern", "rectangular-pattern"},
        {"mirror", "mirror"},
        {"axis_system", "coordinate-system"},
        {"gs_extrude", "surface-extrude"},
        {"gs_revolve", "surface-revolve"},
        {"gs_sweep", "surface-sweep"},
        {"gs_loft", "surface-loft"},
        {"gs_offset", "offset-surface"},
        {"gs_split", "split"},
        {"gs_translate", "move"},
        {"gs_rotate", "build-rotate"},
        {"gs_scaling", "scale"},
        {"gs_project", "project"},
        {"gs_intersect", "sketch-intersect"},
        {"gs_symmetry", "symmetry"},
        {"gs_cylinder", "cylinder"},
        {"gs_sphere", "sphere"},
        {"new", "new-design"},
        {"open", "open"},
        {"save", "save"},
        {"undo", "undo"},
        {"redo", "redo"},
        {"update", "update"},
        {"fit", "fit"},
        {"measure_item", "measure"},
        {"measure_between", "minimum-distance"},
        {"measure_inertia", "center-of-mass"},
        {"drawing_export", "export-dxf"},
        {"drawing_print", "print"},
        {"drawing_update", "update"},
        {"drawing_frames", "drawing-frame"},
        {"modeleta_hide", "eye-off"},
        {"modeleta_hidden", "eye"},
        {"normal", "look-at"}};
    // Of the SolidCraft set only its MIT icons are built in, and few of them say the same as one of ours.
    static const QHash<QString, QString> solidcraft{{"drawing_print", "drawing_print"}, {"drawing_update", "drawing_update"}};
    const QString name = source == QLatin1String("mitcad") ? mitcad.value(key)
                         : source == QLatin1String("solidcraft") ? solidcraft.value(key) : QString();
    return name.isEmpty() ? QString() : source + QLatin1Char('/') + name;
}

QIcon ng_library_icon(const QString &path) {
    const int slash = path.indexOf(QLatin1Char('/'));
    if (slash <= 0) {
        return QIcon();
    }
    QFile file(QStringLiteral(":/icons/%1/%2.svg").arg(path.left(slash), path.mid(slash + 1)));
    if (!file.open(QIODevice::ReadOnly)) {
        return QIcon();
    }
    QString svg = QString::fromUtf8(file.readAll());
    // The artwork draws its outlines in a dark ink (or "currentColor"): on a dark ground it would vanish,
    // so those inks become light ones. The colours that mean something (blue, orange) stay.
    const QPalette palette = QGuiApplication::palette();
    const bool dark = palette.color(QPalette::Window).lightness() < 128;
    const QString ink = dark ? QStringLiteral("#e3e9f0") : palette.color(QPalette::WindowText).name();
    svg.replace(QLatin1String("currentColor"), ink);
    if (dark) {
        for (const char *dark_ink : {"#2b3a4a", "#34465b"}) {
            svg.replace(QLatin1String(dark_ink), ink, Qt::CaseInsensitive);
        }
    }
    QSvgRenderer renderer(svg.toUtf8());
    if (!renderer.isValid()) {
        return QIcon(file.fileName());
    }
    const qreal ratio = QGuiApplication::primaryScreen() != nullptr ? QGuiApplication::primaryScreen()->devicePixelRatio() : 1.0;
    QIcon icon;
    for (const int size : {12, 14, 16, 20, 24, 32, 48, 64}) {
        const int pixels = qRound(size * qMax<qreal>(ratio, 1.0));
        QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        renderer.render(&painter);
        painter.end();
        icon.addPixmap(QPixmap::fromImage(image));
    }
    return icon;
}

} // namespace cadcat
