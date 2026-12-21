// SPDX-License-Identifier: MIT
//! Line (CADCAT) with the mock kernel: a finite straight curve that is also
//! the axis along itself, its start and end parameters, its definitions,
//! saved and read back, and its refusals.

use serde_json::{Value, json};

use mitcad_model::Document;
use mitcad_model::FeatureStatus;
use mitcad_model::ids::FeatureUid;
use mitcad_model::kernel::Curve3;
use mitcad_model::testing::MockKernel;
use mitcad_model_api::DocumentApi;

fn command(doc: &mut Document<MockKernel>, value: Value) -> Value {
    let result = doc
        .command(&value.to_string())
        .unwrap_or_else(|e| panic!("{value}: {e}"));
    serde_json::from_str(&result).unwrap()
}

fn query(doc: &Document<MockKernel>, value: Value) -> Value {
    let result = doc
        .query(&value.to_string())
        .unwrap_or_else(|e| panic!("{value}: {e}"));
    serde_json::from_str(&result).unwrap()
}

fn add(doc: &mut Document<MockKernel>, def: Value) -> String {
    command(doc, json!({"cmd": "add_feature", "def": def}))["uid"]
        .as_str()
        .expect("a uid")
        .to_owned()
}

fn uid(name: &str) -> FeatureUid {
    name.parse().unwrap()
}

/// The two ends of the line `feature`.
fn ends(doc: &Document<MockKernel>, feature: &str) -> ([f64; 3], [f64; 3]) {
    let curve = doc
        .feature_curve(uid(feature))
        .unwrap_or_else(|| panic!("{feature}: no curve, {:?}", doc.status(uid(feature))));
    assert_eq!(curve.len(), 1);
    assert_eq!(curve[0].name, format!("{feature}:curve1"));
    match &curve[0].curve {
        Curve3::Line { start, end } => (*start, *end),
        other => panic!("not a line: {other:?}"),
    }
}

fn near(a: [f64; 3], b: [f64; 3]) -> bool {
    (0..3).all(|k| (a[k] - b[k]).abs() <= 1e-9)
}

fn two_points(a: [f64; 3], b: [f64; 3]) -> Value {
    json!({"type": "two_points", "point1": {"point": a}, "point2": {"point": b}})
}

#[test]
fn a_line_between_two_points_with_a_start_and_an_end() {
    let mut doc = Document::new(MockKernel::default());
    let line = add(
        &mut doc,
        json!({"type": "line", "definition": two_points([0.0, 0.0, 0.0], [10.0, 0.0, 0.0]),
               "start": 2, "end": 3}),
    );
    let (from, to) = ends(&doc, &line);
    assert!(near(from, [-2.0, 0.0, 0.0]) && near(to, [13.0, 0.0, 0.0]), "{from:?} {to:?}");

    // The axis along it, drawn between its ends.
    let datum = query(&doc, json!({"query": "datum", "uid": line}));
    assert_eq!(datum["type"], "axis", "{datum}");
    assert_eq!(datum["drawn"]["segment"]["end"], json!([13.0, 0.0, 0.0]), "{datum}");

    // Its lengths are parameters: changing one moves that end.
    let parameters = query(&doc, json!({"query": "parameters"}));
    let name = parameters.as_array().unwrap()[1]["name"].as_str().unwrap().to_owned();
    command(&mut doc, json!({"cmd": "set_parameter", "name": name, "expression": "10 mm"}));
    assert!(near(ends(&doc, &line).1, [20.0, 0.0, 0.0]));
}

#[test]
fn a_line_through_a_point_follows_it_and_turns_round() {
    let mut doc = Document::new(MockKernel::default());
    let point = add(
        &mut doc,
        json!({"type": "construction_point",
               "definition": {"type": "fixed", "point": [1, 2, 3]}}),
    );
    let line = add(
        &mut doc,
        json!({"type": "line", "end": 20, "flip": true,
               "definition": {"type": "point_direction", "point": point, "direction": "z"}}),
    );
    let (from, to) = ends(&doc, &line);
    assert!(near(from, [1.0, 2.0, 3.0]) && near(to, [1.0, 2.0, -17.0]), "{from:?} {to:?}");

    command(
        &mut doc,
        json!({"cmd": "edit_feature", "uid": point, "def": {"type": "construction_point",
               "definition": {"type": "fixed", "point": [5, 0, 0]}}}),
    );
    assert!(near(ends(&doc, &line).0, [5.0, 0.0, 0.0]));

    // It serves as an axis for another line.
    let along = add(
        &mut doc,
        json!({"type": "line", "end": 4,
               "definition": {"type": "point_direction", "point": {"point": [0, 0, 0]},
                              "direction": line}}),
    );
    assert!(near(ends(&doc, &along).1, [0.0, 0.0, -4.0]));

    // Saved and read back it is the same line.
    let saved = doc.to_json();
    let mut again = Document::from_json(&saved, MockKernel::default()).expect("read back");
    again.recompute();
    assert!(near(ends(&again, &line).0, [5.0, 0.0, 0.0]));
}

#[test]
fn a_line_without_length_or_between_one_point_is_refused() {
    let mut doc = Document::new(MockKernel::default());
    for def in [
        json!({"type": "line", "definition": two_points([1.0, 1.0, 1.0], [1.0, 1.0, 1.0])}),
        json!({"type": "line", "definition": {"type": "point_direction",
               "point": {"point": [0, 0, 0]}, "direction": "x"}}),
    ] {
        let command = json!({"cmd": "add_feature", "def": def}).to_string();
        match doc.command(&command) {
            Err(_) => {}
            Ok(answer) => {
                let answer: Value = serde_json::from_str(&answer).unwrap();
                let made = answer["uid"].as_str().expect("a uid");
                assert!(
                    matches!(doc.status(uid(made)), Some(FeatureStatus::Failed(_))),
                    "{answer}"
                );
            }
        }
    }
}

#[test]
fn a_surface_is_swept_from_a_line() {
    let mut doc = Document::new(MockKernel::default());
    let line = add(
        &mut doc,
        json!({"type": "line", "definition": two_points([0.0, 0.0, 0.0], [10.0, 0.0, 5.0])}),
    );
    let surface = add(
        &mut doc,
        json!({"type": "curve_extrude", "curve": line, "direction": "z", "distance": 20,
               "distance2": 5}),
    );
    assert!(
        !matches!(doc.status(uid(&surface)), Some(FeatureStatus::Failed(_))),
        "{:?}",
        doc.status(uid(&surface))
    );
    let bodies = query(&doc, json!({"query": "bodies"}));
    assert_eq!(bodies.as_array().unwrap().len(), 1, "{bodies}");
    assert!(
        doc.kernel()
            .specs
            .borrow()
            .iter()
            .any(|s| s.starts_with("extrude_sheet(")),
    );

    // Along the line itself there is no surface to make.
    let flat = add(
        &mut doc,
        json!({"type": "line", "definition": two_points([0.0, 0.0, 0.0], [0.0, 0.0, 8.0])}),
    );
    let along = json!({"cmd": "add_feature", "def": {"type": "curve_extrude", "curve": flat,
                       "direction": "z", "distance": 4}});
    match doc.command(&along.to_string()) {
        Err(_) => {}
        Ok(answer) => {
            let answer: Value = serde_json::from_str(&answer).unwrap();
            let made = answer["uid"].as_str().expect("a uid");
            assert!(
                matches!(doc.status(uid(made)), Some(FeatureStatus::Failed(_))),
                "{answer}"
            );
        }
    }

    // Along the normal of a plane too; a point is no curve.
    add(
        &mut doc,
        json!({"type": "curve_extrude", "curve": line, "direction": "xy", "distance": 4,
               "symmetric": true}),
    );
    let point = add(
        &mut doc,
        json!({"type": "construction_point",
               "definition": {"type": "fixed", "point": [1, 2, 3]}}),
    );
    let refused = json!({"cmd": "add_feature", "def": {"type": "curve_extrude",
                         "curve": point, "direction": "z", "distance": 4}});
    match doc.command(&refused.to_string()) {
        Err(_) => {}
        Ok(answer) => {
            let answer: Value = serde_json::from_str(&answer).unwrap();
            assert!(!answer["error"].is_null(), "{answer}");
        }
    }
}
