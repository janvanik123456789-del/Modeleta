// SPDX-License-Identifier: MIT
//! The kind of a design file (CAD_CAT, docs/SOUBOROVY-SYSTEM.md): a file
//! without `kind` is Mixed and writes none, Part and Product are read and
//! written back, anything else is refused.

use serde_json::{Value, json};

use mitcad_model::Document;
use mitcad_model::assembly::DesignKind;
use mitcad_model::features::SketchPlane;
use mitcad_model::ids::ComponentUid;
use mitcad_model::test_support::{def, num};
use mitcad_model::testing::MockKernel;
use mitcad_model::transform::Transform;
use mitcad_model_api::DocumentApi;

fn command(doc: &mut Document<MockKernel>, command: Value) -> Value {
    serde_json::from_str(&doc.command(&command.to_string()).unwrap()).unwrap()
}

fn query(doc: &Document<MockKernel>, query: Value) -> Value {
    serde_json::from_str(&doc.query(&query.to_string()).unwrap()).unwrap()
}

fn loaded(kind: Option<Value>) -> Result<Document<MockKernel>, String> {
    let doc = Document::new_design(MockKernel::default());
    let mut file: Value = serde_json::from_str(&doc.to_json()).unwrap();
    if let Some(kind) = kind {
        file["kind"] = kind;
    }
    Document::from_json(&file.to_string(), MockKernel::default()).map_err(|e| e.to_string())
}

#[test]
fn a_design_without_kind_is_mixed_and_writes_none() {
    let doc = loaded(None).unwrap();
    assert_eq!(doc.design_kind(), DesignKind::Mixed);
    let saved: Value = serde_json::from_str(&doc.to_json()).unwrap();
    assert!(saved.get("kind").is_none(), "{saved}");
    // Mixed spelled out reads the same and is not written either.
    let spelled = loaded(Some(json!("mixed"))).unwrap();
    assert_eq!(spelled.design_kind(), DesignKind::Mixed);
    let saved: Value = serde_json::from_str(&spelled.to_json()).unwrap();
    assert!(saved.get("kind").is_none(), "{saved}");
}

#[test]
fn part_and_product_are_kept_through_a_save() {
    for (name, kind) in [("part", DesignKind::Part), ("product", DesignKind::Product)] {
        let doc = loaded(Some(json!(name))).unwrap();
        assert_eq!(doc.design_kind(), kind);
        let saved: Value = serde_json::from_str(&doc.to_json()).unwrap();
        assert_eq!(saved["kind"], name, "{saved}");
        let again = Document::from_json(&doc.to_json(), MockKernel::default()).unwrap();
        assert_eq!(again.design_kind(), kind);
        assert_eq!(again.to_json(), doc.to_json());
    }
}

#[test]
fn an_unknown_kind_is_refused() {
    let error = loaded(Some(json!("assembly"))).err().expect("refused");
    assert!(error.contains("kind"), "{error}");
    let error = loaded(Some(json!(7))).err().expect("refused");
    assert!(error.contains("kind"), "{error}");
}

#[test]
fn the_names_are_the_ones_in_the_file() {
    assert_eq!(DesignKind::Mixed.name(), "mixed");
    assert_eq!(DesignKind::Part.name(), "part");
    assert_eq!(DesignKind::Product.name(), "product");
    assert!(DesignKind::default().is_mixed());
}

#[test]
fn set_design_kind_is_one_undo_step_and_the_components_query_says_it() {
    let mut doc = Document::new_design(MockKernel::default());
    assert_eq!(query(&doc, json!({"query": "components"}))["kind"], "mixed");
    let depth = doc.undo_depth();
    let result = command(&mut doc, json!({"cmd": "set_design_kind", "kind": "part"}));
    assert_eq!(result["kind"], "part");
    assert_eq!(doc.design_kind(), DesignKind::Part);
    assert_eq!(doc.undo_depth(), depth + 1);
    assert_eq!(query(&doc, json!({"query": "components"}))["kind"], "part");
    // The same kind again changes nothing.
    command(&mut doc, json!({"cmd": "set_design_kind", "kind": "part"}));
    assert_eq!(doc.undo_depth(), depth + 1);
    command(&mut doc, json!({"cmd": "undo"}));
    assert_eq!(doc.design_kind(), DesignKind::Mixed);
    command(&mut doc, json!({"cmd": "redo"}));
    assert_eq!(doc.design_kind(), DesignKind::Part);
    // Saved with the design.
    let again = Document::from_json(&doc.to_json(), MockKernel::default()).unwrap();
    assert_eq!(again.design_kind(), DesignKind::Part);
    // Anything else is refused and changes nothing.
    let refused = doc.command(&json!({"cmd": "set_design_kind", "kind": "assembly"}).to_string());
    assert!(refused.is_err());
    assert_eq!(doc.design_kind(), DesignKind::Part);
}

#[test]
fn a_component_saved_as_a_design_gets_the_kind_asked_for() {
    let dir = mitcad_model::testing::unique_temp_dir("kind-save");
    let mut doc = Document::new(MockKernel::default());
    let (component, _) = doc
        .create_component(Some("Box"), Transform::IDENTITY, true)
        .unwrap();
    let sketch = doc.add_sketch(SketchPlane::Xy).unwrap().uid;
    let region = doc
        .add_rectangle(sketch, [0.0, 0.0], &num(10.0), &num(10.0))
        .unwrap()
        .region;
    let extrude = def(json!({"type": "extrude",
        "profiles": [{"sketch": sketch, "region": region}],
        "extent": {"type": "distance", "distance": "10"},
        "operation": "new_body", "participants": []}));
    doc.add_feature(&extrude, None).unwrap();
    doc.activate_component(ComponentUid::ROOT).unwrap();

    for (kind, written) in [(Some("part"), Some("part")), (Some("product"), Some("product")), (None, None)] {
        let path = dir.join(format!("Box-{}.mitcad", kind.unwrap_or("none")));
        let mut asked = json!({"cmd": "save_component_as_design", "component": component,
                               "path": path, "base": dir});
        if let Some(kind) = kind {
            asked["kind"] = json!(kind);
        }
        command(&mut doc, asked);
        let saved: Value = serde_json::from_str(&std::fs::read_to_string(&path).unwrap()).unwrap();
        assert_eq!(saved.get("kind").and_then(Value::as_str), written, "{saved}");
        let opened = Document::from_json(&saved.to_string(), MockKernel::default()).unwrap();
        let expected = match written {
            Some("part") => DesignKind::Part,
            Some(_) => DesignKind::Product,
            None => DesignKind::Mixed,
        };
        assert_eq!(opened.design_kind(), expected);
    }
    let _ = std::fs::remove_dir_all(&dir);
}
