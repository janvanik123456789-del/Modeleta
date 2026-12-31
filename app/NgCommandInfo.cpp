// SPDX-License-Identifier: MIT
#include "NgCommandInfo.hpp"

#include <QCoreApplication>
#include <QtGlobal>
#include <QHash>
#include <QRegularExpression>

#include <vector>

namespace cadcat {

namespace {

struct Row {
    const char *id;            // the stable id: area.name, lower case, never changed once released
    const char *legacy;        // the id the program made before: toolbar/icon (an alias, so that saved looks still fit)
    const char *description;   // QT_TRANSLATE_NOOP: English source, at most kCommandDescriptionLimit characters
    const char *keywords;      // QT_TRANSLATE_NOOP: words separated by spaces
    const char *kind;          // what running it does: view, edit, form, save or dialog (NgCommandInfo.hpp)
};

// Sorted as the toolbars are: by bar, then as the buttons stand. A new row goes at the end of its bar's rows.
const std::vector<Row> &rows() {
    static const std::vector<Row> table = {
        // StandardBar
        {"file.new", "StandardBar/new", QT_TRANSLATE_NOOP("cadcat", "Starts a new part"), QT_TRANSLATE_NOOP("cadcat", "create empty document file"), "edit"},
        {"file.open", "StandardBar/open", QT_TRANSLATE_NOOP("cadcat", "Opens a part, an assembly or a STEP, IGES or STL file"), QT_TRANSLATE_NOOP("cadcat", "load import file"), "dialog"},
        {"file.save", "StandardBar/save", QT_TRANSLATE_NOOP("cadcat", "Saves the open document"), QT_TRANSLATE_NOOP("cadcat", "write store file"), "save"},
        {"edit.undo", "StandardBar/undo", QT_TRANSLATE_NOOP("cadcat", "Takes back the last change"), QT_TRANSLATE_NOOP("cadcat", "revert step"), "edit"},
        {"edit.redo", "StandardBar/redo", QT_TRANSLATE_NOOP("cadcat", "Does again the change that was taken back"), QT_TRANSLATE_NOOP("cadcat", "repeat step"), "edit"},
        // ViewBar
        {"view.fit_alt", "ViewBar/fit", QT_TRANSLATE_NOOP("cadcat", "Fits everything in the window"), QT_TRANSLATE_NOOP("cadcat", "zoom all extents"), "view"},
        {"view.zoom_in", "ViewBar/zoom_in", QT_TRANSLATE_NOOP("cadcat", "Brings the view closer"), QT_TRANSLATE_NOOP("cadcat", "magnify"), "view"},
        {"view.zoom_out", "ViewBar/zoom_out", QT_TRANSLATE_NOOP("cadcat", "Moves the view away"), QT_TRANSLATE_NOOP("cadcat", "shrink"), "view"},
        {"view.normal", "ViewBar/normal", QT_TRANSLATE_NOOP("cadcat", "Looks straight at the picked plane (not made yet)"), QT_TRANSLATE_NOOP("cadcat", "orientation face"), "view"},
        {"view.multiview", "ViewBar/multiview", QT_TRANSLATE_NOOP("cadcat", "Shows the part in several views at once (not made yet)"), QT_TRANSLATE_NOOP("cadcat", "four views layout"), "view"},
        {"view.hide_alt", "ViewBar/modeleta_hide", QT_TRANSLATE_NOOP("cadcat", "Hides or shows the picked elements"), QT_TRANSLATE_NOOP("cadcat", "space visibility"), "view"},
        {"view.hidden_alt", "ViewBar/modeleta_hidden", QT_TRANSLATE_NOOP("cadcat", "Shows the hidden elements instead of the visible ones"), QT_TRANSLATE_NOOP("cadcat", "swap hidden space"), "view"},
        // modeleta_measure_bar
        {"measure.pick", "modeleta_measure_bar/modeleta_measure", QT_TRANSLATE_NOOP("cadcat", "Measures picked faces, edges or points"), QT_TRANSLATE_NOOP("cadcat", "distance angle radius"), "form"},
        {"measure.section", "modeleta_measure_bar/modeleta_section", QT_TRANSLATE_NOOP("cadcat", "Cuts the view at a plane and reads the cross section"), QT_TRANSLATE_NOOP("cadcat", "cut clip area"), "form"},
        {"ai.chat", "modeleta_measure_bar/ai", QT_TRANSLATE_NOOP("cadcat", "Opens the AI chat"), QT_TRANSLATE_NOOP("cadcat", "assistant chat model"), "view"},
        // modeleta_view_bar
        {"view.fit", "modeleta_view_bar/modeleta_fit", QT_TRANSLATE_NOOP("cadcat", "Fits everything in the window"), QT_TRANSLATE_NOOP("cadcat", "zoom all extents"), "view"},
        {"view.appearance", "modeleta_view_bar/modeleta_appearance", QT_TRANSLATE_NOOP("cadcat", "Sets opacity and colour of faces, bodies and parts"), QT_TRANSLATE_NOOP("cadcat", "color transparency"), "form"},
        {"view.hide", "modeleta_view_bar/modeleta_hide", QT_TRANSLATE_NOOP("cadcat", "Hides or shows the picked elements"), QT_TRANSLATE_NOOP("cadcat", "space visibility"), "view"},
        {"view.hidden", "modeleta_view_bar/modeleta_hidden", QT_TRANSLATE_NOOP("cadcat", "Shows the hidden elements instead of the visible ones"), QT_TRANSLATE_NOOP("cadcat", "swap hidden space"), "view"},
        // modeleta_axis_bar
        {"axis.new", "modeleta_axis_bar/modeleta_axis_new", QT_TRANSLATE_NOOP("cadcat", "Makes an axis system at a point, along edges, axes or faces"), QT_TRANSLATE_NOOP("cadcat", "coordinate system origin"), "form"},
        {"axis.show", "modeleta_axis_bar/modeleta_axis_show", QT_TRANSLATE_NOOP("cadcat", "Shows or hides the axis systems in the view"), QT_TRANSLATE_NOOP("cadcat", "coordinate system visibility"), "view"},
        // PartDesignBar
        {"body.new", "PartDesignBar/body_new", QT_TRANSLATE_NOOP("cadcat", "Adds an empty body to the part"), QT_TRANSLATE_NOOP("cadcat", "new solid"), "edit"},
        {"sketch.new", "PartDesignBar/sketch", QT_TRANSLATE_NOOP("cadcat", "Starts a sketch on a plane or a face"), QT_TRANSLATE_NOOP("cadcat", "draw profile 2d"), "form"},
        {"solid.extrude", "PartDesignBar/pad", QT_TRANSLATE_NOOP("cadcat", "Pulls a sketch profile into a solid"), QT_TRANSLATE_NOOP("cadcat", "extrude boss pad add"), "form"},
        {"solid.extrude_cut", "PartDesignBar/pocket", QT_TRANSLATE_NOOP("cadcat", "Cuts a sketch profile out of the solid"), QT_TRANSLATE_NOOP("cadcat", "extrude cut remove pocket"), "form"},
        {"solid.revolve", "PartDesignBar/shaft", QT_TRANSLATE_NOOP("cadcat", "Turns a sketch profile about an axis into a solid"), QT_TRANSLATE_NOOP("cadcat", "revolve rotate shaft"), "form"},
        {"solid.revolve_cut", "PartDesignBar/groove", QT_TRANSLATE_NOOP("cadcat", "Cuts a sketch profile turned about an axis"), QT_TRANSLATE_NOOP("cadcat", "revolve cut groove"), "form"},
        {"solid.plane", "GeometryBar/plane", QT_TRANSLATE_NOOP("cadcat", "Makes a new plane to sketch on"), QT_TRANSLATE_NOOP("cadcat", "plane datum offset"), "form"},
        {"solid.axis", "GeometryBar/gs_axis", QT_TRANSLATE_NOOP("cadcat", "Makes the axis of a hole, a cylinder or a cone"), QT_TRANSLATE_NOOP("cadcat", "axis datum"), "form"},
        {"solid.sweep", "PartDesignBar/rib", QT_TRANSLATE_NOOP("cadcat", "Carries a profile along a guide curve into a solid"), QT_TRANSLATE_NOOP("cadcat", "sweep rib"), "form"},
        {"solid.sweep_cut", "PartDesignBar/slot", QT_TRANSLATE_NOOP("cadcat", "Cuts a profile carried along a guide curve"), QT_TRANSLATE_NOOP("cadcat", "sweep cut slot"), "form"},
        {"solid.hole", "PartDesignBar/hole", QT_TRANSLATE_NOOP("cadcat", "Drills a hole with a diameter, depth, thread or counterbore"), QT_TRANSLATE_NOOP("cadcat", "bore drill thread countersink counterbore"), "form"},
        {"solid.fillet", "PartDesignBar/fillet", QT_TRANSLATE_NOOP("cadcat", "Rounds the picked edges with a radius"), QT_TRANSLATE_NOOP("cadcat", "round radius edge"), "form"},
        {"solid.chamfer", "PartDesignBar/chamfer", QT_TRANSLATE_NOOP("cadcat", "Bevels the picked edges"), QT_TRANSLATE_NOOP("cadcat", "bevel edge"), "form"},
        {"solid.draft", "PartDesignBar/draft", QT_TRANSLATE_NOOP("cadcat", "Tilts faces by a draft angle for moulding"), QT_TRANSLATE_NOOP("cadcat", "taper angle mould mold"), "form"},
        {"solid.shell", "PartDesignBar/shell", QT_TRANSLATE_NOOP("cadcat", "Hollows a solid leaving walls of a thickness"), QT_TRANSLATE_NOOP("cadcat", "hollow wall"), "form"},
        {"solid.move_face", "PartDesignBar/move_face", QT_TRANSLATE_NOOP("cadcat", "Moves faces or a whole hole by a distance"), QT_TRANSLATE_NOOP("cadcat", "shift face hole wall"), "form"},
        {"solid.thickness", "PartDesignBar/thickness", QT_TRANSLATE_NOOP("cadcat", "Changes the thickness of picked faces"), QT_TRANSLATE_NOOP("cadcat", "offset face wall"), "form"},
        {"solid.remove_face", "PartDesignBar/remove_face", QT_TRANSLATE_NOOP("cadcat", "Removes faces and heals the body"), QT_TRANSLATE_NOOP("cadcat", "delete face hole"), "form"},
        {"surface.thicken", "PartDesignBar/thick_surface", QT_TRANSLATE_NOOP("cadcat", "Gives a surface a thickness on one or both sides"), QT_TRANSLATE_NOOP("cadcat", "thicken offset solid"), "form"},
        {"solid.add", "PartDesignBar/bool_add", QT_TRANSLATE_NOOP("cadcat", "Joins the picked body to the work object"), QT_TRANSLATE_NOOP("cadcat", "union boolean add"), "form"},
        // TransformationsBar
        {"transform.translate", "TransformationsBar/gs_translate", QT_TRANSLATE_NOOP("cadcat", "Moves a body, or copies a surface, along a direction"), QT_TRANSLATE_NOOP("cadcat", "move shift copy"), "form"},
        {"transform.rotate", "TransformationsBar/gs_rotate", QT_TRANSLATE_NOOP("cadcat", "Turns a body, or copies a surface turned, about an axis"), QT_TRANSLATE_NOOP("cadcat", "turn revolve angle"), "form"},
        {"transform.symmetry", "TransformationsBar/gs_symmetry", QT_TRANSLATE_NOOP("cadcat", "Mirrors a body or a surface across a plane, a line or a point"), QT_TRANSLATE_NOOP("cadcat", "mirror reflect"), "form"},
        {"transform.scale", "TransformationsBar/gs_scaling", QT_TRANSLATE_NOOP("cadcat", "Enlarges or shrinks an element about a point by a ratio"), QT_TRANSLATE_NOOP("cadcat", "scale resize ratio"), "form"},
        {"transform.affinity", "TransformationsBar/gs_affinity", QT_TRANSLATE_NOOP("cadcat", "Stretches an element by different ratios along three axes"), QT_TRANSLATE_NOOP("cadcat", "scale stretch axes ratio"), "form"},
        {"transform.split", "TransformationsBar/gs_split", QT_TRANSLATE_NOOP("cadcat", "Cuts a solid, a surface or a curve with another element"), QT_TRANSLATE_NOOP("cadcat", "cut trim divide"), "form"},
        {"surface.check", "TransformationsBar/gs_check", QT_TRANSLATE_NOOP("cadcat", "Lists what is wrong with the bodies and shows where"), QT_TRANSLATE_NOOP("cadcat", "faults gaps import analysis"), "form"},
        {"surface.heal", "GeometryBar/gs_heal", QT_TRANSLATE_NOOP("cadcat", "Closes the gaps between surfaces"), QT_TRANSLATE_NOOP("cadcat", "repair sew gaps"), "form"},
        {"surface.trim", "TransformationsBar/gs_trim", QT_TRANSLATE_NOOP("cadcat", "Cuts two surfaces or two curves by each other and joins what stays"), QT_TRANSLATE_NOOP("cadcat", "trim cut corner"), "form"},
        {"surface.join", "GeometryBar/gs_join", QT_TRANSLATE_NOOP("cadcat", "Joins surfaces or curves into one"), QT_TRANSLATE_NOOP("cadcat", "sew merge"), "form"},
        {"pattern.mirror", "TransformationsBar/mirror", QT_TRANSLATE_NOOP("cadcat", "Adds a mirrored copy of the body across a plane"), QT_TRANSLATE_NOOP("cadcat", "symmetry copy reflect"), "form"},
        {"pattern.repeat", "TransformationsBar/pattern", QT_TRANSLATE_NOOP("cadcat", "Repeats an element in rows and columns"), QT_TRANSLATE_NOOP("cadcat", "array copy grid"), "form"},
        // GeometryBar
        {"curve.point", "GeometryBar/gs_point", QT_TRANSLATE_NOOP("cadcat", "Makes a point by coordinates, on a curve or between two points"), QT_TRANSLATE_NOOP("cadcat", "point vertex coordinates"), "form"},
        {"curve.line", "GeometryBar/gs_line", QT_TRANSLATE_NOOP("cadcat", "Makes a line between points, along a direction or at an angle"), QT_TRANSLATE_NOOP("cadcat", "line segment direction"), "form"},
        {"curve.circle", "GeometryBar/gs_circle", QT_TRANSLATE_NOOP("cadcat", "Makes a circle by its centre, points or tangent"), QT_TRANSLATE_NOOP("cadcat", "circle radius curve"), "form"},
        {"curve.spline", "GeometryBar/gs_spline", QT_TRANSLATE_NOOP("cadcat", "Makes a smooth curve through points, with tangents where wanted"), QT_TRANSLATE_NOOP("cadcat", "spline curve points tangent"), "form"},
        {"curve.helix", "GeometryBar/gs_helix", QT_TRANSLATE_NOOP("cadcat", "Makes a helix about an axis; its menu has a spiral in a plane or on a surface"), QT_TRANSLATE_NOOP("cadcat", "helix spiral coil thread curve"), "form"},
        {"curve.boundary", "GeometryBar/gs_boundary", QT_TRANSLATE_NOOP("cadcat", "Takes the edge of a surface as a curve; its menu copies faces as a surface"), QT_TRANSLATE_NOOP("cadcat", "boundary extract edge face surface"), "form"},
        {"surface.project", "GeometryBar/gs_project", QT_TRANSLATE_NOOP("cadcat", "Projects a curve onto a surface along a direction"), QT_TRANSLATE_NOOP("cadcat", "curve surface projection"), "form"},
        {"surface.intersect", "GeometryBar/gs_intersect", QT_TRANSLATE_NOOP("cadcat", "Makes the curve where two surfaces or planes meet"), QT_TRANSLATE_NOOP("cadcat", "intersection curve"), "form"},
        {"surface.extrude", "GeometryBar/gs_extrude", QT_TRANSLATE_NOOP("cadcat", "Makes a surface from a sketch or an edge"), QT_TRANSLATE_NOOP("cadcat", "extrusion surface"), "form"},
        {"surface.revolve", "GeometryBar/gs_revolve", QT_TRANSLATE_NOOP("cadcat", "Makes a surface by turning a sketch or a curve about an axis"), QT_TRANSLATE_NOOP("cadcat", "revolution surface"), "form"},
        {"surface.fill", "GeometryBar/gs_fill", QT_TRANSLATE_NOOP("cadcat", "Closes an opening with a surface through its edges and curves"), QT_TRANSLATE_NOOP("cadcat", "fill patch surface"), "form"},
        {"surface.solid", "PartDesignBar/close_surface", QT_TRANSLATE_NOOP("cadcat", "Makes a solid from a surface, closing its flat openings"), QT_TRANSLATE_NOOP("cadcat", "close solid volume"), "form"},
        {"surface.sphere", "GeometryBar/gs_sphere", QT_TRANSLATE_NOOP("cadcat", "Makes a sphere"), QT_TRANSLATE_NOOP("cadcat", "ball primitive"), "form"},
        {"surface.cylinder", "GeometryBar/gs_cylinder", QT_TRANSLATE_NOOP("cadcat", "Makes a cylinder"), QT_TRANSLATE_NOOP("cadcat", "tube primitive"), "form"},
        {"surface.offset", "GeometryBar/gs_offset", QT_TRANSLATE_NOOP("cadcat", "Makes a surface at a distance from another"), QT_TRANSLATE_NOOP("cadcat", "parallel surface"), "form"},
        {"surface.sweep", "GeometryBar/gs_sweep", QT_TRANSLATE_NOOP("cadcat", "Carries a profile along a guide curve into a surface"), QT_TRANSLATE_NOOP("cadcat", "sweep guide"), "form"},
        {"surface.loft", "GeometryBar/gs_loft", QT_TRANSLATE_NOOP("cadcat", "Makes a surface through section curves, along guides"), QT_TRANSLATE_NOOP("cadcat", "loft multi sections blend"), "form"},
        // ToolsBar
        {"tools.update", "ToolsBar/update", QT_TRANSLATE_NOOP("cadcat", "Brings pasted copies With Link up to date"), QT_TRANSLATE_NOOP("cadcat", "refresh regenerate links"), "edit"},
        {"axis.system", "ToolsBar/axis_system", QT_TRANSLATE_NOOP("cadcat", "Makes a local axis system at a point, along edges or faces"), QT_TRANSLATE_NOOP("cadcat", "coordinate system origin"), "form"},
        {"measure.between", "ToolsBar/measure_between", QT_TRANSLATE_NOOP("cadcat", "Measures the distance and the angle between two elements"), QT_TRANSLATE_NOOP("cadcat", "distance angle"), "form"},
        {"measure.item", "ToolsBar/measure_item", QT_TRANSLATE_NOOP("cadcat", "Measures the length, radius, area or volume of one element"), QT_TRANSLATE_NOOP("cadcat", "length radius area volume"), "form"},
        {"measure.inertia", "ToolsBar/measure_inertia", QT_TRANSLATE_NOOP("cadcat", "Measures volume, mass and inertia of a body or of the whole design"), QT_TRANSLATE_NOOP("cadcat", "mass weight center gravity"), "form"},
        // ConstraintsBar
        {"assembly.insert", "ConstraintsBar/asm_insert", QT_TRANSLATE_NOOP("cadcat", "Puts a part from a file into the assembly"), QT_TRANSLATE_NOOP("cadcat", "assembly component add part"), "form"},
        {"assembly.interference", "ConstraintsBar/asm_clash", QT_TRANSLATE_NOOP("cadcat", "Lists the parts that run into each other or touch"), QT_TRANSLATE_NOOP("cadcat", "clash collision contact overlap"), "form"},
        {"assembly.freedom", "ConstraintsBar/asm_dof", QT_TRANSLATE_NOOP("cadcat", "Lists what can still move, with handles for it"), QT_TRANSLATE_NOOP("cadcat", "degrees of freedom constrained check"), "form"},
        {"assembly.marks", "ConstraintsBar/asm_marks", QT_TRANSLATE_NOOP("cadcat", "Shows or hides the marks of the constraints"), QT_TRANSLATE_NOOP("cadcat", "constraint symbols visibility"), "view"},
        {"assembly.coincidence", "ConstraintsBar/asm_coincidence", QT_TRANSLATE_NOOP("cadcat", "Puts planes in one plane, axes on one axis or points together"), QT_TRANSLATE_NOOP("cadcat", "assembly constraint align concentric"), "form"},
        {"assembly.contact", "ConstraintsBar/asm_contact", QT_TRANSLATE_NOOP("cadcat", "Makes two faces touch"), QT_TRANSLATE_NOOP("cadcat", "assembly constraint touch"), "form"},
        {"assembly.offset", "ConstraintsBar/asm_offset", QT_TRANSLATE_NOOP("cadcat", "Keeps two elements at a distance"), QT_TRANSLATE_NOOP("cadcat", "assembly constraint distance"), "form"},
        {"assembly.angle", "ConstraintsBar/asm_angle", QT_TRANSLATE_NOOP("cadcat", "Keeps two elements at an angle"), QT_TRANSLATE_NOOP("cadcat", "assembly constraint rotate"), "form"},
        {"assembly.fix_together", "ConstraintsBar/asm_fix_together", QT_TRANSLATE_NOOP("cadcat", "Makes the picked components move as one"), QT_TRANSLATE_NOOP("cadcat", "rigid group lock"), "form"},
        {"assembly.fix", "ConstraintsBar/asm_fix", QT_TRANSLATE_NOOP("cadcat", "Holds a component in place, or frees it again"), QT_TRANSLATE_NOOP("cadcat", "ground anchor lock"), "form"},
        // DraftingBar
        {"drawing.delete", "DraftingBar/drawing_view_delete", QT_TRANSLATE_NOOP("cadcat", "Deletes the selected elements of the drawing"), QT_TRANSLATE_NOOP("cadcat", "remove"), "edit"},
        {"drawing.export", "DraftingBar/drawing_export", QT_TRANSLATE_NOOP("cadcat", "Exports the drawing to PDF, SVG, DXF or DWG"), QT_TRANSLATE_NOOP("cadcat", "save pdf print"), "dialog"},
        {"drawing.print", "DraftingBar/drawing_print", QT_TRANSLATE_NOOP("cadcat", "Prints the sheet at its own size"), QT_TRANSLATE_NOOP("cadcat", "paper"), "dialog"},
        {"drawing.update", "DraftingBar/drawing_update", QT_TRANSLATE_NOOP("cadcat", "Projects the views again from the model"), QT_TRANSLATE_NOOP("cadcat", "refresh regenerate"), "edit"},
        {"drawing.fit", "DraftingBar/drawing_fit", QT_TRANSLATE_NOOP("cadcat", "Fits the sheet in the window"), QT_TRANSLATE_NOOP("cadcat", "zoom all"), "view"},
        // FramesBar
        {"drawing.show_frames", "FramesBar/drawing_frames", QT_TRANSLATE_NOOP("cadcat", "Shows or hides the frames of the views"), QT_TRANSLATE_NOOP("cadcat", "visibility"), "view"},
        {"drawing.show_sheet", "FramesBar/drawing_sheet_frame", QT_TRANSLATE_NOOP("cadcat", "Shows or hides the sheet border and the title block"), QT_TRANSLATE_NOOP("cadcat", "visibility"), "view"},
        // SketcherBar
        {"sketch.select", "SketcherBar/select", QT_TRANSLATE_NOOP("cadcat", "Picks and moves sketch elements"), QT_TRANSLATE_NOOP("cadcat", "pointer cursor"), "form"},
        {"sketch.project_view_edge", "SketcherBar/sk_project", QT_TRANSLATE_NOOP("cadcat", "Takes an edge of the drawing view into its sketch"), QT_TRANSLATE_NOOP("cadcat", "project view edge"), "form"},
        {"sketch.line", "SketcherBar/line", QT_TRANSLATE_NOOP("cadcat", "Draws lines from point to point"), QT_TRANSLATE_NOOP("cadcat", "segment polyline"), "form"},
        {"sketch.point", "SketcherBar/point", QT_TRANSLATE_NOOP("cadcat", "Places a point"), QT_TRANSLATE_NOOP("cadcat", "dot"), "form"},
        {"sketch.axis", "SketcherBar/sk_axis", QT_TRANSLATE_NOOP("cadcat", "Draws the axis a Revolve turns about"), QT_TRANSLATE_NOOP("cadcat", "revolve rotation line"), "form"},
        {"sketch.text", "SketcherBar/sk_text", QT_TRANSLATE_NOOP("cadcat", "Writes a text into the sketch as outlines"), QT_TRANSLATE_NOOP("cadcat", "letters label engrave"), "form"},
        {"sketch.auto_constrain", "SketcherBar/sk_auto", QT_TRANSLATE_NOOP("cadcat", "Finds constraints and dimensions for the whole sketch"), QT_TRANSLATE_NOOP("cadcat", "automatic constraints"), "edit"},
        {"sketch.import_drawing", "SketcherBar/sk_import", QT_TRANSLATE_NOOP("cadcat", "Inserts a DXF or SVG drawing into the sketch"), QT_TRANSLATE_NOOP("cadcat", "import dxf svg"), "dialog"},
        {"sketch.corner", "SketcherBar/sk_corner", QT_TRANSLATE_NOOP("cadcat", "Rounds the corner of two lines with a radius"), QT_TRANSLATE_NOOP("cadcat", "fillet round"), "form"},
        {"sketch.dimension", "SketcherBar/dimension", QT_TRANSLATE_NOOP("cadcat", "Gives an element a size; double-click a value to change it"), QT_TRANSLATE_NOOP("cadcat", "size constraint driving"), "form"},
        {"sketch.construction", "SketcherBar/construction", QT_TRANSLATE_NOOP("cadcat", "Makes new curves auxiliary, drawn dashed"), QT_TRANSLATE_NOOP("cadcat", "auxiliary helper"), "view"},
        {"sketch.grid", "SketcherBar/grid", QT_TRANSLATE_NOOP("cadcat", "Shows the grid and snaps clicks to it"), QT_TRANSLATE_NOOP("cadcat", "snap"), "view"},
        {"sketch.view", "SketcherBar/sk_view", QT_TRANSLATE_NOOP("cadcat", "Looks straight at the sketch plane"), QT_TRANSLATE_NOOP("cadcat", "normal orientation"), "view"},
        {"sketch.exit", "SketcherBar/exit_sketch", QT_TRANSLATE_NOOP("cadcat", "Finishes the sketch and returns to the part"), QT_TRANSLATE_NOOP("cadcat", "close done"), "edit"},
    };
    return table;
}

QStringList words(const char *text) {
    QStringList out;
    const QString english = QString::fromUtf8(text);
    const QString translated = QCoreApplication::translate("cadcat", text);
    for (const QString &source : {english, translated}) {
        for (const QString &word : source.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (!out.contains(word, Qt::CaseInsensitive)) {
                out.append(word);
            }
        }
    }
    return out;
}

} // namespace

NgCommandInfo ng_command_info(const QString &id) {
    static QHash<QString, int> index;
    if (index.isEmpty()) {
        for (int i = 0; i < static_cast<int>(rows().size()); ++i) {
            index.insert(QString::fromUtf8(rows()[static_cast<size_t>(i)].id), i);
            index.insert(QString::fromUtf8(rows()[static_cast<size_t>(i)].legacy), i);
        }
    }
    const auto found = index.constFind(id);
    if (found == index.constEnd()) {
        return {};
    }
    const Row &row = rows()[static_cast<size_t>(found.value())];
    return {QString::fromUtf8(row.id), QString::fromUtf8(row.legacy), QCoreApplication::translate("cadcat", row.description), words(row.keywords), QString::fromLatin1(row.kind)};
}

QString ng_command_stable_id(const QString &id) {
    return ng_command_info(id).id;
}

QStringList ng_command_info_legacy_ids() {
    QStringList ids;
    for (const Row &row : rows()) {
        ids.append(QString::fromUtf8(row.legacy));
    }
    return ids;
}

QStringList ng_command_info_ids() {
    QStringList ids;
    for (const Row &row : rows()) {
        ids.append(QString::fromUtf8(row.id));
    }
    return ids;
}

QStringList ng_command_info_problems() {
    QStringList problems;
    QStringList seen;
    for (const Row &row : rows()) {
        const QString id = QString::fromUtf8(row.id);
        const QString description = QString::fromUtf8(row.description);
        if (seen.contains(id)) {
            problems << QStringLiteral("%1: the id stands twice in the table").arg(id);
        }
        seen.append(id);
        const QString legacy = QString::fromUtf8(row.legacy);
        if (seen.contains(legacy)) {
            problems << QStringLiteral("%1: the old id stands twice in the table").arg(legacy);
        }
        seen.append(legacy);
        static const QRegularExpression shape(QStringLiteral("^[a-z][a-z0-9_]*(\\.[a-z][a-z0-9_]*)+$"));
        if (!shape.match(id).hasMatch()) {
            problems << QStringLiteral("%1: an id is area.name in lower case (letters, digits, underscore)").arg(id);
        }
        if (description.trimmed().isEmpty()) {
            problems << QStringLiteral("%1: the description is empty").arg(id);
        } else if (description.size() > kCommandDescriptionLimit) {
            problems << QStringLiteral("%1: the description is %2 characters, at most %3").arg(id).arg(description.size()).arg(kCommandDescriptionLimit);
        }
        const QString kind = QString::fromLatin1(row.kind);
        if (kind != QLatin1String("view") && kind != QLatin1String("edit") && kind != QLatin1String("form") && kind != QLatin1String("save") && kind != QLatin1String("dialog")) {
            problems << QStringLiteral("%1: the kind '%2' is not view, edit, form, save or dialog").arg(id, kind);
        }
        if (description.contains(QLatin1Char('\n'))) {
            problems << QStringLiteral("%1: the description must be one line").arg(id);
        }
    }
    return problems;
}

} // namespace cadcat
