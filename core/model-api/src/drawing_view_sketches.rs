// SPDX-License-Identifier: MIT
//! A view's layers that are sketches with constraints (Modeleta,
//! docs/VYKRESY-NACRT.md): `edit_view_sketch`.
//!
//! A layer is a sketch of the kernel's general sketch, kept in the drawing
//! (not in the part) in the view's coordinates. One command makes the
//! layer when it is not there yet and applies its `ops` in order; the
//! layer is solved after them and the whole command is one undo step. A
//! change that leaves the sketch unsolvable is refused and nothing changes.

use serde::Deserialize;
use serde_json::{Value, json};

use super::ApiError;
use mitcad_model::Document;
use mitcad_model::ValueInput;
use mitcad_model::drawing::annotate_def::{PenPattern, PenWidth};
use mitcad_model::drawing::view_sketch_def::{CurvePen, ViewSketch};
use mitcad_model::kernel::Kernel;
use mitcad_model::sketch::{
    ConstraintKind, ConstraintUid, DimensionKind, EntityKind, Ref,
};

/// A layer holds at most this many curves: their drawn items are numbered
/// within the layer's block of ids.
const MAX_CURVES: usize = 4000;

/// `edit_view_sketch`: the operations on one layer of a view, in order.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct EditViewSketchCommand {
    drawing: String,
    view: u32,
    /// The layer; the view's first one when left out, made if it has none.
    #[serde(default)]
    layer: Option<u32>,
    /// Makes a new layer instead of using one, with its name.
    #[serde(default)]
    new_layer: Option<String>,
    #[serde(default)]
    name: Option<String>,
    #[serde(default)]
    visible: Option<bool>,
    #[serde(default)]
    locked: Option<bool>,
    #[serde(default)]
    ops: Vec<Op>,
    /// True: the sketch commands and the `sketch` query work on this layer
    /// until false is given. The answer says where the layer's origin lies
    /// on the sheet and how many sheet mm one mm of it is.
    #[serde(default)]
    sketcher: Option<bool>,
    /// With `sketcher`: the pen the curves drawn by the sketch commands get.
    #[serde(default)]
    pen_width: Option<PenWidth>,
    #[serde(default)]
    pen_pattern: Option<PenPattern>,
    #[serde(default)]
    pen_color: Option<String>,
    /// Curves of the layer (`c3`) that take the `pen_*` given here; what is
    /// not given stays, an empty colour is the sheet's ink again.
    #[serde(default)]
    set_pen: Vec<String>,
    /// What the points of the ops are in: `view` (the view's coordinates,
    /// the default) or `sheet` (the sheet's mm, as the drawing tools click
    /// them; a rectangle's `corner`, `width` and `height` stay the view's).
    #[serde(default)]
    space: Space,
}

#[derive(Debug, Default, Deserialize, Clone, Copy, PartialEq)]
#[serde(rename_all = "snake_case")]
enum Space {
    #[default]
    View,
    Sheet,
}

/// One operation. Ids are those the answers of earlier operations gave
/// (`p3`, `c4`, `k5`).
#[derive(Debug, Deserialize)]
#[serde(tag = "op", rename_all = "snake_case", deny_unknown_fields)]
enum Op {
    /// A line between two free points.
    Line {
        from: [f64; 2],
        to: [f64; 2],
        #[serde(default)]
        construction: bool,
        #[serde(default)]
        width: Option<PenWidth>,
        #[serde(default)]
        pattern: Option<PenPattern>,
        #[serde(default)]
        color: Option<String>,
    },
    /// An arc counter-clockwise from `start` to `end` about `center`; the
    /// end is taken to lie on the circle through `start`.
    Arc {
        center: [f64; 2],
        start: [f64; 2],
        end: [f64; 2],
        #[serde(default)]
        construction: bool,
        #[serde(default)]
        width: Option<PenWidth>,
        #[serde(default)]
        pattern: Option<PenPattern>,
        #[serde(default)]
        color: Option<String>,
    },
    /// A circle.
    Circle {
        center: [f64; 2],
        radius: f64,
        #[serde(default)]
        construction: bool,
        #[serde(default)]
        width: Option<PenWidth>,
        #[serde(default)]
        pattern: Option<PenPattern>,
        #[serde(default)]
        color: Option<String>,
    },
    /// A rectangle from its lower left corner, dimensioned by width and
    /// height, the corner fixed.
    Rectangle {
        corner: [f64; 2],
        width: f64,
        height: f64,
    },
    /// A constraint as the sketch commands give it:
    /// `{"type": "horizontal", "line": "c1"}`.
    Constraint { constraint: ConstraintKind },
    /// A driving dimension: `{"type": "length", "line": "c1"}`, its value.
    Dimension { dimension: DimensionKind, value: f64 },
    /// A dimension's new value.
    Set { dimension: ConstraintUid, value: f64 },
    /// Removes entities, constraints or dimensions with what depends on
    /// them.
    Remove { items: Vec<String> },
}

pub(super) trait DrawingViewSketchOps<K: Kernel> {
    fn edit_view_sketch(&mut self, c: EditViewSketchCommand) -> Result<Value, ApiError>;
}

impl<K: Kernel> DrawingViewSketchOps<K> for Document<K> {
    fn edit_view_sketch(&mut self, c: EditViewSketchCommand) -> Result<Value, ApiError> {
        let old = self.find_drawing(&c.drawing)?.clone();
        let (si, view) = old
            .find_view(c.view)
            .ok_or_else(|| ApiError(format!("{} has no view {}", old.name, c.view)))?;
        if let Some(open) = c.sketcher {
            let map = super::drawings::view_map(&old.sheets[si], view);
            if open && !map.breaks.is_empty() {
                return Err(ApiError("a broken view cannot be sketched in yet".to_owned()));
            }
            let layer = c
                .layer
                .or_else(|| view.sketches.first().map(|l| l.id))
                .unwrap_or(1);
            let color = match &c.pen_color {
                Some(code) => super::drawing_annotations::parse_color(code)?,
                None => None,
            };
            self.set_view_layer(open.then(|| (c.drawing.clone(), c.view, layer)));
            self.set_view_pen(open.then(|| CurvePen {
                curve: 0,
                width: c.pen_width,
                pattern: c.pen_pattern,
                color,
            }));
            return Ok(json!({"drawing": old.uid, "view": c.view, "layer": layer,
                             "origin": map.at([0.0, 0.0]), "scale": map.scale}));
        }
        let mut changed = old.clone();
        let vi = changed.sheets[si].view_index(view.id).expect("found above");
        let layers = &mut changed.sheets[si].views[vi].sketches;
        let at = match (c.layer, &c.new_layer) {
            (Some(id), None) => layers
                .iter()
                .position(|l| l.id == id)
                .ok_or_else(|| ApiError(format!("view {} has no layer {id}", c.view)))?,
            (Some(_), Some(_)) => {
                return Err(ApiError("a layer or a new layer, not both".to_owned()));
            }
            (None, Some(name)) => {
                layers.push(ViewSketch::new(next_layer(layers), name));
                layers.len() - 1
            }
            (None, None) => {
                if layers.is_empty() {
                    layers.push(ViewSketch::new(1, "Sketch"));
                }
                0
            }
        };
        let layer = &mut layers[at];
        if let Some(name) = &c.name {
            layer.name.clone_from(name);
        }
        if let Some(visible) = c.visible {
            layer.visible = visible;
        }
        if let Some(locked) = c.locked {
            layer.locked = locked;
        }
        if layer.locked && !c.ops.is_empty() {
            return Err(ApiError(format!(
                "layer {} is locked: unlock it to change it",
                layer.id
            )));
        }
        let mut made: Vec<String> = Vec::new();
        let mut pens: Vec<CurvePen> = Vec::new();
        let mut curves: Vec<u32> = Vec::new();
        if !c.ops.is_empty() {
            let mut ops = c.ops;
            if c.space == Space::Sheet {
                let map = super::drawings::view_map(&old.sheets[si], view);
                for op in &mut ops {
                    op.in_view(&|p| map.view_point(p));
                }
            }
            layer
                .edit(|edit| {
                    for op in ops {
                        apply(edit, op, &mut made, &mut pens, &mut curves)?;
                    }
                    if edit
                        .def
                        .entities
                        .iter()
                        .filter(|e| !e.is_point())
                        .count()
                        > MAX_CURVES
                    {
                        return Err(format!("a layer holds at most {MAX_CURVES} curves"));
                    }
                    Ok(())
                })
                .map_err(ApiError)?;
            layer.pens.extend(pens);
            // Each new curve is the next annotation of the drawing.
            let mut next = old.next_annotation_id();
            for curve in curves {
                layer.ids.push([curve, next]);
                next += 1;
            }
        }
        if !c.set_pen.is_empty() {
            let color = match &c.pen_color {
                Some(code) => Some(super::drawing_annotations::parse_color(code)?),
                None => None,
            };
            for name in &c.set_pen {
                let curve = name
                    .strip_prefix('c')
                    .and_then(|n| n.parse::<u32>().ok())
                    .filter(|n| layer.ids.iter().any(|p| p[0] == *n))
                    .ok_or_else(|| ApiError(format!("the layer has no curve {name}")))?;
                layer.set_pen(curve, c.pen_width, c.pen_pattern, color);
            }
        }
        let id = layer.id;
        let status = layer_status(layer);
        self.set_drawing(
            old.uid,
            format!("Sketch in view {} of {}", c.view, old.name),
            changed,
        )?;
        Ok(json!({"drawing": old.uid, "view": c.view, "layer": id, "made": made,
                  "status": status}))
    }
}

/// What the solver says of a layer, for answers and the `drawing` query:
/// `dof` (remaining degrees of freedom, 0 when fully constrained),
/// `fully_constrained`, the `conflicts` (sets of constraints that
/// contradict each other) and `redundant` ones, in words.
pub(super) fn layer_status(layer: &ViewSketch) -> Value {
    match layer.status() {
        Ok(status) => {
            let words = |items: &[mitcad_model::sketch::solve::SolverItem]| {
                items.iter().map(|i| format!("{i:?}")).collect::<Vec<_>>()
            };
            json!({
                "dof": status.dof,
                "fully_constrained": status.dof == 0,
                "conflicts": status.conflicts.iter().map(|set| words(set)).collect::<Vec<_>>(),
                "redundant": words(&status.redundant),
            })
        }
        Err(error) => json!({"error": error}),
    }
}

/// A layer as the `drawing` query lists it: its number, name, flags, its
/// status, and its curves, constraints and dimensions with their ids.
pub(super) fn layer_entry(layer: &ViewSketch, map: &mitcad_model_drawing::clip::ViewMap) -> Value {
    let def = &layer.sketch;
    let at = |id| match def.entity(id).map(|e| &e.kind) {
        Some(EntityKind::Point { at }) => json!(at),
        _ => Value::Null,
    };
    let curves: Vec<Value> = def
        .entities
        .iter()
        .filter(|e| !e.is_point())
        .map(|e| {
            let points: Vec<Value> = e.kind.points().into_iter().map(at).collect();
            json!({"id": Ref::Curve(e.id).to_string(), "kind": e.kind.type_name(),
                   "construction": e.construction, "points": points})
        })
        .collect();
    let points: Vec<Value> = def
        .entities
        .iter()
        .filter(|e| e.is_point())
        .map(|e| json!({"id": Ref::Point(e.id).to_string(), "at": at(e.id)}))
        .collect();
    let constraints: Vec<Value> = def
        .constraints
        .iter()
        .map(|c| {
            let mut v = serde_json::to_value(&c.kind).unwrap_or(Value::Null);
            v["id"] = json!(c.id.to_string());
            v
        })
        .collect();
    let dimensions: Vec<Value> = def
        .dimensions
        .iter()
        .map(|d| {
            let mut v = serde_json::to_value(&d.kind).unwrap_or(Value::Null);
            v["id"] = json!(d.id.to_string());
            v["value"] = json!(d.value);
            v["active"] = json!(d.active);
            v
        })
        .collect();
    json!({"layer": layer.id, "name": layer.name, "visible": layer.visible,
           "locked": layer.locked, "status": layer_status(layer),
           "points": points, "curves": curves,
           "constraints": constraints, "dimensions": dimensions,
           "marks": marks(layer, map)})
}

/// What the screen shows of a layer's constraints and dimensions and not
/// the paper (the sheet's file, print and exports never read it): one mark
/// for each constraint and dimension and one for each point where curves
/// join, at a point of what it names, in sheet mm.
fn marks(layer: &ViewSketch, map: &mitcad_model_drawing::clip::ViewMap) -> Vec<Value> {
    let def = &layer.sketch;
    let at = |id: mitcad_model::ids::EntityUid| match def.entity(id).map(|e| &e.kind) {
        Some(EntityKind::Point { at }) => Some(*at),
        _ => None,
    };
    // Where an entity is: a point itself, a line's middle, an arc's chord's
    // middle, a circle's centre.
    let place = |name: &str| -> Option<[f64; 2]> {
        let target: Ref = name.parse().ok()?;
        let entity = def.entity(target.uid())?;
        let points: Vec<[f64; 2]> = match &entity.kind {
            EntityKind::Point { at } => vec![*at],
            EntityKind::Circle { center, .. } => at(*center).into_iter().collect(),
            kind => kind.points().into_iter().filter_map(at).collect(),
        };
        let (first, last) = (points.first()?, points.last()?);
        Some([(first[0] + last[0]) / 2.0, (first[1] + last[1]) / 2.0])
    };
    // The first entity a constraint's or a dimension's JSON names.
    let named = |v: &Value| -> Option<[f64; 2]> {
        v.as_object()?
            .iter()
            .filter(|(k, _)| k.as_str() != "id" && k.as_str() != "type")
            .filter_map(|(_, x)| x.as_str())
            .find_map(&place)
    };
    let mut marks = Vec::new();
    for c in &def.constraints {
        let v = serde_json::to_value(&c.kind).unwrap_or(Value::Null);
        if let Some(p) = named(&v) {
            marks.push(json!({"id": c.id.to_string(), "type": v["type"], "at": map.at(p)}));
        }
    }
    for d in &def.dimensions {
        let v = serde_json::to_value(&d.kind).unwrap_or(Value::Null);
        if let Some(p) = named(&v) {
            marks.push(json!({"id": d.id.to_string(), "type": v["type"], "dimension": true,
                              "value": d.value, "at": map.at(p)}));
        }
    }
    // Curves that meet in a point.
    for e in def.entities.iter().filter(|e| e.is_point()) {
        let used = def
            .entities
            .iter()
            .filter(|c| !c.is_point() && c.kind.points().contains(&e.id))
            .count();
        if used >= 2
            && let Some(p) = at(e.id)
        {
            marks.push(json!({"id": Ref::Point(e.id).to_string(), "type": "joined", "at": map.at(p)}));
        }
    }
    marks
}

/// Takes the curves the annotation `ids` are out of the layers that hold
/// them, with the points only they use and the constraints and dimensions
/// that named them.
pub(super) fn remove_layer_items(
    drawing: &mut mitcad_model::drawing::def::Drawing,
    ids: &[u32],
) -> Result<(), ApiError> {
    for sheet in &mut drawing.sheets {
        for view in &mut sheet.views {
            for layer in &mut view.sketches {
                let curves: Vec<u32> = ids.iter().filter_map(|id| layer.curve_of(*id)).collect();
                if curves.is_empty() {
                    continue;
                }
                layer
                    .edit(|edit| {
                        for curve in &curves {
                            let name = Ref::Curve(mitcad_model::ids::EntityUid(*curve)).to_string();
                            // (a curve an earlier removal took is gone already)
                            if edit.def.entity(mitcad_model::ids::EntityUid(*curve)).is_some() {
                                remove(edit, &name)?;
                            }
                        }
                        Ok(())
                    })
                    .map_err(ApiError)?;
                layer.ids.retain(|p| !curves.contains(&p[0]));
                layer.pens.retain(|p| !curves.contains(&p.curve));
            }
        }
    }
    Ok(())
}

fn next_layer(layers: &[ViewSketch]) -> u32 {
    layers.iter().map(|l| l.id).max().map_or(1, |m| m + 1)
}

impl Op {
    /// Its points taken from the sheet into the view's coordinates.
    fn in_view(&mut self, to_view: &dyn Fn([f64; 2]) -> [f64; 2]) {
        match self {
            Op::Line { from, to, .. } => {
                *from = to_view(*from);
                *to = to_view(*to);
            }
            Op::Arc {
                center, start, end, ..
            } => {
                *center = to_view(*center);
                *start = to_view(*start);
                *end = to_view(*end);
            }
            Op::Circle { center, radius, .. } => {
                // The radius is a length on the sheet: as long in the view.
                let edge = to_view([center[0] + *radius, center[1]]);
                let middle = to_view(*center);
                *radius = (edge[0] - middle[0]).hypot(edge[1] - middle[1]);
                *center = middle;
            }
            _ => {}
        }
    }
}

/// Points closer than this (view mm) are one point: a line that starts
/// where another ends joins it.
const JOIN: f64 = 1e-6;

/// The point at `at`: an existing one (a joined end) or a new one.
fn point_at(
    edit: &mut mitcad_model::sketch::edit::SketchEdit,
    at: [f64; 2],
    made: &mut Vec<String>,
) -> mitcad_model::ids::EntityUid {
    let found = edit.def.entities.iter().find_map(|e| match e.kind {
        EntityKind::Point { at: p } if (p[0] - at[0]).hypot(p[1] - at[1]) < JOIN => Some(e.id),
        _ => None,
    });
    found.unwrap_or_else(|| {
        let id = edit.add_point(at);
        made.push(Ref::Point(id).to_string());
        id
    })
}

/// The pen a new curve is drawn with, when one is asked for.
fn note_pen(
    pens: &mut Vec<CurvePen>,
    curve: u32,
    width: Option<PenWidth>,
    pattern: Option<PenPattern>,
    color: Option<String>,
) -> Result<(), String> {
    let color = match color {
        Some(code) => super::drawing_annotations::parse_color(&code).map_err(|e| e.0)?,
        None => None,
    };
    if width.is_some() || pattern.is_some() || color.is_some() {
        pens.push(CurvePen {
            curve,
            width,
            pattern,
            color,
        });
    }
    Ok(())
}

fn apply(
    edit: &mut mitcad_model::sketch::edit::SketchEdit,
    op: Op,
    made: &mut Vec<String>,
    pens: &mut Vec<CurvePen>,
    curves: &mut Vec<u32>,
) -> Result<(), String> {
    match op {
        Op::Line {
            from,
            to,
            construction,
            width,
            pattern,
            color,
        } => {
            if (to[0] - from[0]).hypot(to[1] - from[1]) < JOIN {
                return Err("a line needs two different ends".to_owned());
            }
            let (start, end) = (point_at(edit, from, made), point_at(edit, to, made));
            let line = edit.add_curve(EntityKind::Line {
                start,
                end,
                centerline: false,
            });
            if construction && let Some(e) = edit.def.entity_mut(line) {
                e.construction = true;
            }
            made.push(Ref::Curve(line).to_string());
            curves.push(line.0);
            note_pen(pens, line.0, width, pattern, color)?;
            // A line drawn along an axis stays along it.
            if (to[1] - from[1]).abs() < JOIN {
                let k = edit.add_constraint(ConstraintKind::Horizontal { line });
                made.push(k.to_string());
            } else if (to[0] - from[0]).abs() < JOIN {
                let k = edit.add_constraint(ConstraintKind::Vertical { line });
                made.push(k.to_string());
            }
        }
        Op::Arc {
            center,
            start,
            end,
            construction,
            width,
            pattern,
            color,
        } => {
            let radius = (start[0] - center[0]).hypot(start[1] - center[1]);
            let reach = (end[0] - center[0]).hypot(end[1] - center[1]);
            if radius < JOIN || reach < JOIN {
                return Err("an arc needs a radius".to_owned());
            }
            // An end where the start is (as far as clicking gets) is a whole
            // circle.
            if (end[0] - start[0]).hypot(end[1] - start[1]) < 1e-5 * radius.max(1.0) {
                return apply(
                    edit,
                    Op::Circle {
                        center,
                        radius,
                        construction,
                        width,
                        pattern,
                        color,
                    },
                    made,
                    pens,
                    curves,
                );
            }
            // The end on the circle through the start.
            let end = [
                center[0] + (end[0] - center[0]) * radius / reach,
                center[1] + (end[1] - center[1]) * radius / reach,
            ];
            let (c, s, e) = (
                point_at(edit, center, made),
                point_at(edit, start, made),
                point_at(edit, end, made),
            );
            let arc = edit.add_curve(EntityKind::Arc {
                center: c,
                start: s,
                end: e,
            });
            if construction && let Some(x) = edit.def.entity_mut(arc) {
                x.construction = true;
            }
            made.push(Ref::Curve(arc).to_string());
            curves.push(arc.0);
            note_pen(pens, arc.0, width, pattern, color)?;
        }
        Op::Circle {
            center,
            radius,
            construction,
            width,
            pattern,
            color,
        } => {
            if radius < JOIN {
                return Err("a circle needs a radius".to_owned());
            }
            let c = point_at(edit, center, made);
            let circle = edit.add_curve(EntityKind::Circle {
                center: c,
                radius,
                start: 0.0,
            });
            if construction && let Some(x) = edit.def.entity_mut(circle) {
                x.construction = true;
            }
            made.push(Ref::Curve(circle).to_string());
            curves.push(circle.0);
            note_pen(pens, circle.0, width, pattern, color)?;
        }
        Op::Rectangle {
            corner,
            width,
            height,
        } => {
            let lines = edit.dimensioned_rectangle(
                corner,
                &ValueInput::Number(width),
                &ValueInput::Number(height),
            )?;
            made.extend(lines.iter().map(|l| Ref::Curve(*l).to_string()));
            // The dimensions it made, width first.
            made.extend(
                edit.def
                    .dimensions
                    .iter()
                    .rev()
                    .take(2)
                    .rev()
                    .map(|d| d.id.to_string()),
            );
        }
        Op::Constraint { constraint } => {
            let id = edit.add_constraint(constraint);
            made.push(id.to_string());
        }
        Op::Dimension { dimension, value } => {
            let id = edit.add_dimension(dimension, Some(&ValueInput::Number(value)), false, None)?;
            made.push(id.to_string());
        }
        Op::Set { dimension, value } => {
            edit.set_dimension(dimension, &ValueInput::Number(value))?;
        }
        Op::Remove { items } => {
            for item in items {
                remove(edit, &item)?;
            }
        }
    }
    Ok(())
}

/// Removes `p3`, `c4` or `k5` with what uses it.
fn remove(edit: &mut mitcad_model::sketch::edit::SketchEdit, item: &str) -> Result<(), String> {
    if let Ok(k) = item.parse::<ConstraintUid>() {
        let before = edit.def.constraints.len() + edit.def.dimensions.len();
        edit.def.constraints.retain(|c| c.id != k);
        edit.def.dimensions.retain(|d| d.id != k);
        if before == edit.def.constraints.len() + edit.def.dimensions.len() {
            return Err(format!("there is no constraint or dimension {item}"));
        }
        return Ok(());
    }
    let target: Ref = item
        .parse()
        .map_err(|_| format!("{item} is no entity (p<n>), curve (c<n>), constraint or dimension (k<n>)"))?;
    let uid = target.uid();
    if edit.def.entity(uid).is_none() {
        return Err(format!("there is no {item}"));
    }
    // A curve takes the points only it uses; a point takes the curves
    // that use it.
    let gone: Vec<_> = match target {
        Ref::Curve(_) => {
            let points = edit.def.entity(uid).map(|e| e.kind.points()).unwrap_or_default();
            let mut gone = vec![uid];
            for p in points {
                let used_elsewhere = edit
                    .def
                    .entities
                    .iter()
                    .any(|e| e.id != uid && !e.is_point() && e.kind.points().contains(&p));
                if !used_elsewhere {
                    gone.push(p);
                }
            }
            gone
        }
        Ref::Mid(_) => return Err(format!("{item} is the middle of a curve: delete the curve")),
        Ref::Point(_) => {
            let mut gone = vec![uid];
            gone.extend(
                edit.def
                    .entities
                    .iter()
                    .filter(|e| !e.is_point() && e.kind.points().contains(&uid))
                    .map(|e| e.id),
            );
            gone
        }
    };
    edit.def.entities.retain(|e| !gone.contains(&e.id));
    // What named a removed entity goes too: a constraint or a dimension
    // that no longer finds its entities would make the sketch invalid.
    let text = |c: &ConstraintKind| serde_json::to_string(c).unwrap_or_default();
    let names: Vec<String> = gone
        .iter()
        .flat_map(|id| [format!("\"p{}\"", id.0), format!("\"c{}\"", id.0)])
        .collect();
    edit.def
        .constraints
        .retain(|c| !names.iter().any(|n| text(&c.kind).contains(n.as_str())));
    edit.def.dimensions.retain(|d| {
        let kind = serde_json::to_string(&d.kind).unwrap_or_default();
        !names.iter().any(|n| kind.contains(n.as_str()))
    });
    Ok(())
}
