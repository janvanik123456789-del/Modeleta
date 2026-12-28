// SPDX-License-Identifier: MIT
//! A trial for drawing in a view as a sketch with a solver (Modeleta,
//! docs/VYKRESY-NACRT.md): the general sketch of the kernel solves lines
//! with constraints in the plane of an empty view, and what it solves can
//! be drawn into that view as it is today. Nothing here is stored in the
//! drawing yet: this proves the solver path before the storage is built.

use serde_json::{Value, json};

use mitcad_model::Document;
use mitcad_model::ids::FeatureUid;
use mitcad_model::parameters::Parameters;
use mitcad_model::sketch::def::SketchDef;
use mitcad_model::sketch::edit::SketchEdit;
use mitcad_model::sketch::{ConstraintKind, ConstraintUid, DimensionKind, EntityKind};
use mitcad_model::testing::MockKernel;
use mitcad_model::ValueInput;
use mitcad_model_api::DocumentApi;

type P2 = [f64; 2];

/// A rectangle 40 x 25 from a fixed corner, and a line from its upper right
/// corner that stays horizontal and 15 long: the finished definition, its
/// parameters and the width dimension.
fn rectangle_with_a_tail() -> (SketchDef, Parameters, ConstraintUid) {
    let mut params = Parameters::default();
    let mut edit = SketchEdit::new(SketchDef::default(), &mut params, FeatureUid(1), "Sketch1");
    let lines = edit
        .dimensioned_rectangle(
            [10.0, 10.0],
            &ValueInput::Number(40.0),
            &ValueInput::Number(25.0),
        )
        .unwrap();
    // The upper right corner is the end of the second line.
    let corner = match edit.curve(lines[1]).unwrap().kind {
        EntityKind::Line { end, .. } => end,
        _ => unreachable!("the rectangle's sides are lines"),
    };
    let tip = edit.add_point([70.0, 40.0]);
    let tail = edit.add_curve(EntityKind::Line {
        start: corner,
        end: tip,
        centerline: false,
    });
    edit.add_constraint(ConstraintKind::Horizontal { line: tail });
    edit.add_dimension(
        DimensionKind::Length { line: tail },
        Some(&ValueInput::Number(15.0)),
        false,
        Some("tail"),
    )
    .unwrap();
    let width = edit.def.dimensions[0].id;
    let (def, _) = edit.finish().unwrap();
    (def, params, width)
}

/// The lines of a finished sketch, each as its two ends (a finished edit
/// stores the solution in the points).
fn lines_of(def: &SketchDef) -> Vec<[P2; 2]> {
    let at = |id| match def.entity(id).map(|e| &e.kind) {
        Some(EntityKind::Point { at }) => *at,
        other => panic!("not a point: {other:?}"),
    };
    def.entities
        .iter()
        .filter_map(|e| match e.kind {
            EntityKind::Line { start, end, .. } => Some([at(start), at(end)]),
            _ => None,
        })
        .collect()
}

fn close(a: P2, b: P2) -> bool {
    (a[0] - b[0]).abs() < 1e-6 && (a[1] - b[1]).abs() < 1e-6
}

#[test]
fn lines_of_a_view_keep_their_constraints_when_a_dimension_changes() {
    let (def, mut params, width) = rectangle_with_a_tail();
    let lines = lines_of(&def);
    // The rectangle's four sides and the tail, as dimensioned.
    assert_eq!(lines.len(), 5, "{lines:?}");
    assert!(
        lines
            .iter()
            .any(|l| close(l[0], [50.0, 35.0]) && close(l[1], [65.0, 35.0])),
        "the tail leaves the upper right corner, horizontal, 15 long: {lines:?}"
    );

    // The width becomes 60: the corner moves and the tail goes with it.
    let mut edit = SketchEdit::new(def, &mut params, FeatureUid(1), "Sketch1");
    edit.set_dimension(width, &ValueInput::Number(60.0))
        .unwrap();
    let (wider, _) = edit.finish().unwrap();
    let lines = lines_of(&wider);
    assert!(
        lines
            .iter()
            .any(|l| close(l[0], [70.0, 35.0]) && close(l[1], [85.0, 35.0])),
        "the tail followed the corner: {lines:?}"
    );
}

fn run(doc: &mut Document<MockKernel>, command: Value) -> Result<Value, String> {
    doc.command(&command.to_string())
        .map(|r| serde_json::from_str(&r).unwrap())
        .map_err(|e| e.to_string())
}

#[test]
fn what_the_sketch_solves_is_drawn_into_an_empty_view() {
    let (def, _, _) = rectangle_with_a_tail();
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    let made = run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    let view = made["view"].as_u64().unwrap_or(1);
    for [a, b] in lines_of(&def) {
        run(
            &mut doc,
            json!({"cmd": "add_drawing_annotation", "drawing": "D1", "view": view,
                   "type": "line", "points": [a, b]}),
        )
        .unwrap();
    }
    let drawing: Value = serde_json::from_str(
        &doc.query(&json!({"query": "drawing", "drawing": "D1"}).to_string())
            .unwrap(),
    )
    .unwrap();
    let text = drawing.to_string();
    assert!(text.matches("\"type\":\"line\"").count() >= 5, "{text}");
}

#[test]
fn a_view_sketch_keeps_its_constraints_through_the_file_and_the_next_edit() {
    use mitcad_model::drawing::annotate_def::SketchPen;
    use mitcad_model::drawing::annotate_def::SketchItem;
    use mitcad_model::drawing::view_sketch_def::ViewSketch;

    let mut layer = ViewSketch::new(100, "Drawing 1");
    let width = layer
        .edit(|edit| {
            edit.dimensioned_rectangle(
                [10.0, 10.0],
                &ValueInput::Number(40.0),
                &ValueInput::Number(25.0),
            )?;
            Ok(edit.def.dimensions[0].id)
        })
        .unwrap();
    let ends = |layer: &ViewSketch| -> Vec<[P2; 2]> {
        layer
            .items(SketchPen::default())
            .into_iter()
            .filter_map(|i| match i {
                SketchItem::Line { from, to, .. } => Some([from, to]),
                _ => None,
            })
            .collect()
    };
    assert_eq!(ends(&layer).len(), 4);

    // Through the file as it is written and read.
    let text = serde_json::to_string(&layer).unwrap();
    let mut back: ViewSketch = serde_json::from_str(&text).unwrap();
    assert_eq!(back, layer, "{text}");

    // The constraints are still there: the width changes, the sides follow.
    back.edit(|edit| edit.set_dimension(width, &ValueInput::Number(60.0)))
        .unwrap();
    assert!(
        ends(&back)
            .iter()
            .any(|l| close(l[0], [70.0, 35.0]) && close(l[1], [10.0, 35.0])),
        "{:?}",
        ends(&back)
    );
    assert!(
        ends(&back)
            .iter()
            .any(|l| close(l[0], [70.0, 10.0]) && close(l[1], [70.0, 35.0])),
        "{:?}",
        ends(&back)
    );
}

fn drawing_query(doc: &Document<MockKernel>) -> Value {
    serde_json::from_str(
        &doc.query(&json!({"query": "drawing", "drawing": "D1"}).to_string())
            .unwrap(),
    )
    .unwrap()
}

/// The ends of the lines a view's layer is drawn with, as the `drawing`
/// query lists them.
fn drawn_lines(drawing: &Value) -> Vec<[P2; 2]> {
    let mut found = Vec::new();
    fn walk(v: &Value, found: &mut Vec<[P2; 2]>) {
        match v {
            Value::Object(map) => {
                if map.get("type") == Some(&json!("line")) && map.contains_key("layer") {
                    let from = map["from"].as_array().map(|a| [a[0].as_f64().unwrap(), a[1].as_f64().unwrap()]);
                    let to = map["to"].as_array().map(|a| [a[0].as_f64().unwrap(), a[1].as_f64().unwrap()]);
                    if let (Some(from), Some(to)) = (from, to) {
                        found.push([from, to]);
                    }
                }
                map.values().for_each(|v| walk(v, found));
            }
            Value::Array(items) => items.iter().for_each(|v| walk(v, found)),
            _ => {}
        }
    }
    walk(drawing, &mut found);
    found
}

#[test]
fn the_edit_view_sketch_command_draws_solves_and_undoes() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();

    // A rectangle 40 x 25 and a line from its upper right corner.
    let made = run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "ops": [
            {"op": "rectangle", "corner": [10, 10], "width": 40, "height": 25}]}),
    )
    .unwrap();
    let made = made["made"].as_array().unwrap();
    // Four sides, then the width and height dimensions.
    assert_eq!(made.len(), 6, "{made:?}");
    let (side, width) = (made[1].as_str().unwrap(), made[4].as_str().unwrap());
    let first = drawing_query(&doc);
    assert_eq!(drawn_lines(&first).len(), 4, "{first}");

    // The width changes: the sides follow.
    run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "layer": 1,
               "ops": [{"op": "set", "dimension": width, "value": 60}]}),
    )
    .unwrap();
    let wider = drawn_lines(&drawing_query(&doc));
    assert!(
        wider.iter().any(|l| close(l[0], [70.0, 10.0]) && close(l[1], [70.0, 35.0])),
        "the right side moved to x = 70: {wider:?}"
    );

    // A conflicting dimension is refused and nothing changes.
    let before = drawing_query(&doc);
    let refused = run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "layer": 1,
               "ops": [{"op": "dimension", "dimension": {"type": "length", "line": side}, "value": 99}]}),
    );
    assert!(refused.is_err(), "a second length on a side is a conflict");
    assert_eq!(drawing_query(&doc), before);

    // One undo step brings the rectangle back to 40 wide.
    run(&mut doc, json!({"cmd": "undo"})).unwrap();
    let undone = drawn_lines(&drawing_query(&doc));
    assert!(
        undone.iter().any(|l| close(l[0], [50.0, 10.0]) && close(l[1], [50.0, 35.0])),
        "{undone:?}"
    );
}

#[test]
fn the_answer_and_the_query_tell_an_ai_what_the_solver_holds() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    // A rectangle is dimensioned but its corner is fixed: nothing is free.
    let made = run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "ops": [
            {"op": "rectangle", "corner": [10, 10], "width": 40, "height": 25}]}),
    )
    .unwrap();
    assert_eq!(made["status"]["dof"], 0, "{made}");
    assert_eq!(made["status"]["fully_constrained"], true);
    // A loose line has freedom left, and the answer says so.
    let loose = run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "ops": [
            {"op": "line", "from": [0, 0], "to": [5, 5]}]}),
    )
    .unwrap();
    assert!(loose["status"]["dof"].as_u64().unwrap() > 0, "{loose}");

    // The query lists the layer with the ids an AI names in its next ops.
    let drawing = drawing_query(&doc);
    let view = &drawing["sheets"][0]["views"][0];
    let layer = &view["sketches"][0];
    assert_eq!(layer["layer"], 1, "{drawing}");
    assert_eq!(layer["constraints"].as_array().unwrap().len(), 4, "{layer}");
    assert_eq!(layer["dimensions"].as_array().unwrap().len(), 2, "{layer}");
    assert_eq!(layer["curves"].as_array().unwrap().len(), 5, "{layer}");
    assert!(layer["dimensions"][0]["value"].as_f64().is_some(), "{layer}");
}

#[test]
fn lines_clicked_on_the_sheet_join_at_their_ends_and_keep_their_direction() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:2", "at": [100, 100]}),
    )
    .unwrap();
    // Two clicks' lines in sheet mm: a horizontal one, then one from its
    // end going up, then a quarter arc and a circle.
    let made = run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "space": "sheet", "ops": [
            {"op": "line", "from": [90, 100], "to": [110, 100]},
            {"op": "line", "from": [110, 100], "to": [110, 120]},
            {"op": "arc", "center": [110, 120], "start": [120, 120], "end": [110, 130]},
            {"op": "circle", "center": [90, 120], "radius": 3}]}),
    )
    .unwrap();
    let ids: Vec<&str> = made["made"].as_array().unwrap().iter().map(|v| v.as_str().unwrap()).collect();
    // The first line makes two points, the second only its far end (it
    // starts where the first ended), the arc its start and end (its centre
    // is the second line's end), the circle its centre: six points, and
    // the horizontal and the vertical.
    assert_eq!(ids.iter().filter(|i| i.starts_with('k')).count(), 2, "{ids:?}");
    assert_eq!(ids.iter().filter(|i| i.starts_with('p')).count(), 6, "{ids:?}");
    let drawing = drawing_query(&doc);
    let lines = drawn_lines(&drawing);
    // The scale 1:2 puts the sheet's 20 mm at 40 mm of the view.
    assert!(
        lines.iter().any(|l| (l[1][0] - l[0][0]).abs() > 39.9 && (l[1][0] - l[0][0]).abs() < 40.1),
        "{lines:?}"
    );
    assert_eq!(drawing["sheets"][0]["views"][0]["sketches"][0]["status"]["conflicts"], json!([]));
    // The circle of 3 mm on the sheet is 6 mm in a view drawn at 1:2.
    assert!(drawing.to_string().contains("\"radius\":6.0"), "{drawing}");
}

#[test]
fn a_curve_of_a_layer_keeps_the_pen_it_was_drawn_with() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "ops": [
            {"op": "line", "from": [0, 0], "to": [10, 0], "width": "thick", "color": "#c80000"},
            {"op": "line", "from": [0, 5], "to": [10, 5]}]}),
    )
    .unwrap();
    let text = drawing_query(&doc).to_string();
    // The first line has its pen in the file form of an annotation; the
    // second the thin continuous one.
    assert_eq!(text.matches("#c80000").count() >= 1, true, "{text}");
    assert!(text.contains("thick"), "{text}");
}

#[test]
fn a_line_then_a_half_circle_from_its_end_are_both_drawn() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "space": "sheet", "ops": [
            {"op": "line", "from": [30, 265], "to": [60, 265]}]}),
    )
    .unwrap();
    let made = run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "space": "sheet", "ops": [
            {"op": "arc", "center": [60, 275], "start": [60, 265], "end": [60, 285]}]}),
    )
    .unwrap();
    let drawing = drawing_query(&doc);
    let entries = drawing["sheets"][0]["annotations"].to_string();
    eprintln!("{made}\n{}", drawing["sheets"][0]["views"][0]["sketches"]);
    eprintln!("{entries}");
    assert!(entries.contains("\"arc\""), "{entries}");
}

#[test]
fn a_circle_of_a_layer_is_one_arc_with_a_box_around_it() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "space": "sheet", "ops": [
            {"op": "arc", "center": [255, 180], "start": [240, 180], "end": [240.0000001, 180]}]}),
    )
    .unwrap();
    let drawing = drawing_query(&doc);
    let entries = &drawing["sheets"][0]["annotations"];
    eprintln!("{entries}");
    assert_eq!(entries.as_array().unwrap().len(), 1, "{entries}");
    let b = &entries[0]["box"];
    assert!(b[0][0].as_f64().unwrap() <= 240.01 && b[1][1].as_f64().unwrap() >= 194.99, "{entries}");
}

#[test]
fn a_layer_curve_is_picked_by_its_id_changed_in_pen_and_deleted_with_what_hangs_on_it() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    run(
        &mut doc,
        json!({"cmd": "edit_view_sketch", "drawing": "D1", "view": 1, "ops": [
            {"op": "line", "from": [0, 0], "to": [20, 0]},
            {"op": "line", "from": [20, 0], "to": [20, 15]}]}),
    )
    .unwrap();
    let drawing = drawing_query(&doc);
    // What the screen shows: the horizontal, the vertical and the joint.
    let layer = &drawing["sheets"][0]["views"][0]["sketches"][0];
    let kinds: Vec<&str> = layer["marks"]
        .as_array()
        .unwrap()
        .iter()
        .map(|m| m["type"].as_str().unwrap())
        .collect();
    assert_eq!(kinds, ["horizontal", "vertical", "joined"], "{layer}");
    // They are in no drawn group: the paper has none of them.
    assert!(!drawing["sheets"][0]["annotations"].to_string().contains("marks"));

    let ids: Vec<u64> = drawing["sheets"][0]["annotations"]
        .as_array()
        .unwrap()
        .iter()
        .map(|a| a["id"].as_u64().unwrap())
        .collect();
    assert_eq!(ids.len(), 2, "{drawing}");

    // A pen chosen as for any drawn line.
    run(
        &mut doc,
        json!({"cmd": "edit_drawing_annotation", "drawing": "D1", "annotation": ids[0], "width": "thick"}),
    )
    .unwrap();
    assert!(drawing_query(&doc).to_string().contains("\"width\":\"thick\""));
    // It does not move: its shape is the layer's.
    assert!(
        run(
            &mut doc,
            json!({"cmd": "edit_drawing_annotation", "drawing": "D1", "annotation": ids[0], "shift": [5, 5]}),
        )
        .is_err()
    );

    // The first line deleted: its horizontal and the joint go with it.
    run(
        &mut doc,
        json!({"cmd": "delete_drawing_annotation", "drawing": "D1", "annotation": ids[0]}),
    )
    .unwrap();
    let after = drawing_query(&doc);
    let layer = &after["sheets"][0]["views"][0]["sketches"][0];
    assert_eq!(layer["curves"].as_array().unwrap().len(), 1, "{layer}");
    assert_eq!(layer["points"].as_array().unwrap().len(), 2, "{layer}");
    let kinds: Vec<&str> = layer["marks"]
        .as_array()
        .unwrap()
        .iter()
        .map(|m| m["type"].as_str().unwrap())
        .collect();
    assert_eq!(kinds, ["vertical"], "{layer}");
    assert_eq!(drawn_lines(&after).len(), 1);
    run(&mut doc, json!({"cmd": "undo"})).unwrap();
    assert_eq!(drawn_lines(&drawing_query(&doc)).len(), 2);
}

/// The part's own sketch commands draw, constrain and drag in a view's layer
/// (the trial of docs/VYKRESY-NACRT-NASTROJE.md).
#[test]
fn the_sketch_commands_work_in_a_layer_of_a_view() {
    let mut doc = Document::new(MockKernel::default());
    run(&mut doc, json!({"cmd": "add_drawing"})).unwrap();
    run(
        &mut doc,
        json!({"cmd": "add_drawing_view", "drawing": "D1", "type": "base",
               "subject": {"type": "empty"}, "scale": "1:1", "at": [100, 100]}),
    )
    .unwrap();
    doc.set_view_layer(Some(("D1".to_owned(), 1, 1)));
    run(
        &mut doc,
        json!({"cmd": "sketch.add_line", "sketch": "F999999", "start": [0, 0], "end": [30, 4]}),
    )
    .unwrap();
    let layer = |doc: &Document<MockKernel>| {
        drawing_query(doc)["sheets"][0]["views"][0]["sketches"][0].clone()
    };
    let drawn = layer(&doc);
    let line = drawn["curves"][0]["id"].clone();
    run(
        &mut doc,
        json!({"cmd": "sketch.add_constraint", "sketch": "F999999",
               "constraint": {"type": "horizontal", "line": line}}),
    )
    .unwrap();
    let level = layer(&doc);
    let ends = level["curves"][0]["points"].clone();
    assert!((ends[0][1].as_f64().unwrap() - ends[1][1].as_f64().unwrap()).abs() < 1e-9, "{ends}");
    let end_point = level["points"][1]["id"].clone();
    run(
        &mut doc,
        json!({"cmd": "sketch.drag", "sketch": "F999999", "entity": end_point, "to": [50, 20]}),
    )
    .unwrap();
    // The sketcher reads the layer with the part's own query.
    let read: Value = serde_json::from_str(
        &doc.query(&json!({"query": "sketch", "uid": "F999999"}).to_string())
            .unwrap(),
    )
    .unwrap();
    let kinds: Vec<&str> = read["entities"]
        .as_array()
        .unwrap()
        .iter()
        .map(|e| e["type"].as_str().unwrap())
        .collect();
    assert_eq!(kinds.iter().filter(|k| **k == "line").count(), 1, "{kinds:?}");
    assert_eq!(kinds.iter().filter(|k| **k == "point").count(), 2, "{kinds:?}");
    assert_eq!(read["constraints"].as_array().unwrap().len(), 1, "{read}");
    let ends = layer(&doc)["curves"][0]["points"].clone();
    assert!((ends[1][0].as_f64().unwrap() - 50.0).abs() < 1e-9, "{ends}");
    assert!((ends[0][1].as_f64().unwrap() - 20.0).abs() < 1e-9, "the line stays level: {ends}");
    assert_eq!(drawn_lines(&drawing_query(&doc)).len(), 1);
    run(&mut doc, json!({"cmd": "undo"})).unwrap();
    let back = layer(&doc)["curves"][0]["points"].clone();
    assert!((back[1][0].as_f64().unwrap() - 30.0).abs() < 1e-9, "{back}");
    doc.set_view_layer(None);
}
