#pragma once

// SPDX-License-Identifier: MIT
//
// The specification tree as DATA: what rows the tree has, in what order, with
// what names, and in which state - decided here, from the kernel's JSON answers,
// in a pure function. Nothing in this file paints, owns a widget or calls the
// kernel; the answers go in, a tree of NgTreeNode comes out. That is what makes
// the tree testable without a window (NgTreeModelTests.cpp, ctest `tree.model`)
// and small enough to change one rule at a time.
//
// The three layers of the tree, each in its own file:
//
//   NgTreeModel.*    this file: kernel answers -> NgTreeNode      (rules, names, order)
//   NgShell.cpp      apply_tree(): NgTreeNode -> QStandardItem    (roles, colours)
//   NgTreeOverlay.*  paints the QStandardItem model over the view  (pixels, mouse)
//
// The rules are written down in docs/STROM.md (what classic CAD does and where it was
// measured). Every rule below names its paragraph.

#include <functional>

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace cadcat {

enum class NgNodeKind {
    Root,        // the document: the part's or the product's name
    Datum,       // xy plane, yz plane, zx plane (chrome, not kernel objects)
    AxisFolder,  // "Axis Systems"
    Feature,     // a timeline feature (Pad.1, Box1 ...)
    Body,        // a body of the kernel
    PartBody,    // the classic PartBody: the container of a part's features
    GeoSet,      // a Geometrical Set: a folder of construction elements (points, planes ...)
    Occurrence,  // a placement of a component: "Name (Name.1)"
    SketchFolder,      // AbsoluteAxis / Geometry / Constraints inside a sketch
    SketchItem,        // one of their rows: Origin, Line.1, Parallelism.2
    ConstraintFolder,  // "Constraints", the end of a product
    Constraint,        // one constraint row: `Coincidence.1 (Base.1,Cover.1)`
    Component,   // the definition of a component, a row of its own under a placement
    MeasureFolder,  // "Measures": the measures Keep measure kept
    Measure,        // one kept measure: Measure Between.1, Measure Item.2 ...
    DrawingFolder,  // "Drawings": the drawings of the document (opened by a double-click)
    Drawing,        // one drawing
    AnalysisFolder,  // "Analysis": the section analyses kept in the document
    Analysis,        // one of them
    MeshSet,        // "Meshes": the mesh bodies (STL), which are no solids of a PartBody and no construction elements
};

// What the row looks like; the colour of each state is chosen in NgShell.cpp.
enum class NgNodeState { Normal, Suppressed, Warning, Error, Hidden, RolledBack };

struct NgTreeNode {
    NgNodeKind kind = NgNodeKind::Root;
    QString label;
    QString tooltip;
    QString uid;             // the kernel's uid of a feature, body or occurrence ("" otherwise)
    QString context_key;     // a row inside another part of an assembly: what the picture calls it ("ctx:<file>|<uid>", "ctxbody:<name>")
    QString item_id;         // a row of a sketch: "<sketch uid>/<entity or constraint id>" ("" otherwise)
    QString plane;           // Datum: the kernel's plane reference ("xy", "yz", "xz")
    QString component;       // Occurrence/Component: the component's uid
    QString component_name;  // Occurrence/Component: the component's own name
    QString link;            // Occurrence/Component: the linked file, "" when internal
    QString icon;            // the key of the row's icon (NgIcons draws it): part, pad, sketch ...
    NgNodeState state = NgNodeState::Normal;
    bool suppressed = false;            // a suppressed feature (kept apart from `state`: a failed
                                        // feature can be suppressed too, and its menu says Unsuppress)
    bool current = false;               // the component being edited (classic CAD: current object)
    bool collapsed_by_default = false;  // classic CAD opens it closed ("Axis Systems")
    QVector<NgTreeNode> children;
};

// The kernel's answers the tree is built from. The shell fills it by asking
// the three queries; the tests fill it with literal JSON.
// What a linked file answers when the shell opens it on the side (the classic session: each file is a
// document of its own, and the product that links it shows what it holds). Keyed by the file's
// absolute path, which the component carries as `link_abs`.
struct NgLinkedAnswers {
    QJsonObject components;  // {"query":"components"} of the linked file
    QJsonArray bodies;       // {"query":"bodies"} of the linked file
    QJsonObject timeline;    // {"query":"timeline"} of a linked part: its datums, bodies and features
    // What the part's own window shows beyond the timeline, as in NgTreeAnswers below: what came ready, the sets ...
    QHash<QString, QString> operations;
    QHash<QString, QJsonObject> sketches;
    QJsonObject geo_sets;
    QStringList empty_bodies;
    QHash<QString, QString> feature_body;
};

struct NgTreeAnswers {
    QJsonObject timeline;    // {"query":"timeline"}    -> features[]
    QJsonArray bodies;       // {"query":"bodies"}      -> [ {uid,name,visible,component} ]
    QJsonObject components;  // {"query":"components"}  -> active, components[], occurrences[]
    // Optional: a feature's operation by uid ("cut", "join", "new_body" ...), for the names that
    // depend on it (an extrude that cuts is a Pocket). The timeline query does not say it; what
    // the shell cannot fill in, the tree names by the kind alone (Pad, Shaft).
    QHash<QString, QString> operations;
    // Optional: the definition of each `combine` feature by uid (target, tools, operation).
    QHash<QString, QJsonObject> combines;
    // Optional, products only: {"query":"joints"} -> constraints[] (sets with their rows).
    QJsonObject joints;
    // Optional, parts only: the `sketch` query's answer for each sketch feature, by uid.
    QHash<QString, QJsonObject> sketches;
    // Optional, products only: the linked files that hold placements of their own (a sub-product).
    QHash<QString, NgLinkedAnswers> linked;
    // Optional, parts only: bodies Insert > Body made that hold nothing yet (Body.2 ...), shown at the end,
    // each by a token that stands for it until a Pad is born in it.
    QStringList empty_bodies;
    // Optional, parts only: the work object (the classic Define In Work Object) as the body's uid or an empty
    // body's token; unset or unknown, the last body is the work object.
    QString work_body;
    // Optional, parts only: the body a feature was made in, by the feature's uid (the kernel keeps one
    // timeline and does not say it; the shell remembers where it made a Pad).
    QHash<QString, QString> feature_body;
    // Optional, parts only: the Geometrical Sets {"sets": [{id, name, parent ("root" or "body"), members[]}], "active": id}.
    QJsonObject geo_sets;
    // Optional: the kept measures [{id, label, type, visible}], listed in a "Measures" folder at the end of the tree.
    QJsonArray measures;
    // Optional: the document's drawings [{id, name}] (the `drawings` query), listed in a "Drawings" folder at the end of the tree.
    QJsonArray drawings;
    // Optional: the document's section analyses [{name, visible}] (the `analyses` query), in an "Analysis" folder at the end.
    QJsonArray analyses;
};

// STROM.md §1.4: the classic name of a feature, `Kind.number` (`Pad.1`, `Edge Fillet.3`), or "" for a
// kernel feature classic CAD has no feature of that kind for (box, cylinder ...: the kernel's name stays).
// `ordinal` counts the features of that classic CAD kind in timeline order, from 1; `operation` makes an
// extrude that cuts a Pocket and a revolve that cuts a Groove.
QString classic_feature_name(const QString &type, int ordinal, const QString &operation = QString());

// The classic name of a constraint by the kernel's row type: align -> Coincidence, angle -> Angle,
// tangent -> Contact; a row classic CAD has no single name for (insert, center ...) is `Constraint`
// until it is checked against classic CAD (README, "Ov��it u klasického CADu").
// The classic names ("Point.3") of the features a timeline still calls by the kernel's names, by uid. Numbered in the order the
// features were made (not the order they stand in), after the highest number a name of the same kind already holds.
// `operation_of` says what a feature's kind depends on ("cut", "surface" ...).
QHash<QString, QString> classic_labels(const QJsonArray &features, const std::function<QString(const QJsonObject &)> &operation_of);
QString classic_constraint_kind(const QString &row_type);

// The classic name of a constraint or dimension inside a sketch by the kernel's type: horizontal ->
// Horizontality, parallel -> Parallelism, length -> Length ...; an unknown type is written in words.
QString classic_sketch_constraint_kind(const QString &type);
// The icon of a sketch constraint's tree row: the sign the sketch draws for it, "dimension" for sizes and angles.
QString sketch_constraint_icon(const QString &type);

// The `bodies` query answers an array, or an object holding one; both are read.
QJsonArray bodies_of(const QJsonDocument &answer);

// STROM.md §1: the part's tree. Root, the three datums, the "Axis Systems"
// folder only when the timeline holds a coordinate system, the features in
// timeline order and each body under the feature that made it.
// The uid the tree gives the PartBody while nothing has been made in it: it can be the work object (the classic Define In Work
// Object) like any other body, and the next Pad is born in it.
inline const QString kEmptyPartBody = QStringLiteral("partbody:empty");

NgTreeNode build_part_tree(const QString &title, const NgTreeAnswers &answers);

// STROM.md §2: the product's tree. Root, every placement as `Name (Name.n)` with
// the component's own row under it, bodies and nested placements on that row.
NgTreeNode build_product_tree(const QString &title, const NgTreeAnswers &answers);

// The tree as indented text, one row per line - the form the tests compare and
// a person can read:  `Box1 [feature]` / `  Body1 [body]`. States other than
// Normal and flags are appended: `[feature suppressed]`, `[axis_folder closed]`.
QString dump_tree(const NgTreeNode &root);

// The same tree as `label: icon key` lines, for the test of the icon rules.
QString dump_icons(const NgTreeNode &root);

const char *kind_name(NgNodeKind kind);

// View > Tree Expansion (STROM.md section 3), as the classic tree shows it: is a row at `depth` (the root is 0)
// open when the tree is expanded to `max_depth`? Collapse All is 0 (only the root stays open), First
// Level 1 (the first level's rows open, so the second level shows), Second Level 2, All is any large
// number. The root is never closed.
inline bool open_at_depth(int depth, int max_depth) {
    return depth <= max_depth;
}

} // namespace cadcat
