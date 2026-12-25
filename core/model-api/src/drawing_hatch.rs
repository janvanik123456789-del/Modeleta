// SPDX-License-Identifier: MIT
//! How the parts a section cuts are hatched (CADCAT): each part's pattern
//! by its own choice, the section's, the drawing's choice for its material
//! or its material's class, and its lines' angle and spacing so that parts
//! that touch differ (ISO 128-50).

use mitcad_model::Document;
use mitcad_model::drawing::hatch_def::{HatchChoice, body_hatch};
use mitcad_model::ids::{BodyUid, OccurrenceUid};
use mitcad_model::drawing::def::{Drawing, HatchPattern, Hatching};
use mitcad_model::drawing::{P2, ViewProjection};
use mitcad_model::kernel::Kernel;
use mitcad_model::material::{MaterialClass, material_class};
use mitcad_model_drawing::compose::{HATCH_ANGLE, HatchStyle, PlacedView};
use serde_json::{Value, json};

use super::drawings::Shown;

/// The turn each part took in the sections of a sheet worked out so far:
/// a part is hatched the same in all of them (as Mitcad 0.82 does,
/// mitcad#3135).
pub(super) type Turns = Vec<(BodyUid, Vec<OccurrenceUid>, usize)>;

/// How far apart two cut faces may lie and still touch, model mm.
const TOUCH: f64 = 0.05;

/// The spacing when none is chosen, paper mm.
const SPACING: f64 = 2.5;

fn class_pattern(class: MaterialClass) -> HatchPattern {
    match class {
        MaterialClass::Plastic | MaterialClass::FdmPlastic | MaterialClass::Resin => {
            HatchPattern::Cross
        }
        _ => HatchPattern::Lines,
    }
}

fn segment_distance(p: P2, a: P2, b: P2) -> f64 {
    let (dx, dy) = (b[0] - a[0], b[1] - a[1]);
    let len = dx * dx + dy * dy;
    let t = if len > 0.0 {
        (((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / len).clamp(0.0, 1.0)
    } else {
        0.0
    };
    (p[0] - a[0] - t * dx).hypot(p[1] - a[1] - t * dy)
}

/// Whether two bodies' cut faces touch.
fn touching(a: &[&Vec<P2>], b: &[&Vec<P2>]) -> bool {
    let bounds = |l: &[P2]| {
        let mut r = [f64::INFINITY, f64::INFINITY, f64::NEG_INFINITY, f64::NEG_INFINITY];
        for p in l {
            r = [r[0].min(p[0]), r[1].min(p[1]), r[2].max(p[0]), r[3].max(p[1])];
        }
        r
    };
    let near = |from: &[P2], to: &[P2]| {
        from.iter().any(|p| {
            (0..to.len()).any(|k| segment_distance(*p, to[k], to[(k + 1) % to.len()]) <= TOUCH)
        })
    };
    a.iter().any(|x| {
        let bx = bounds(x);
        b.iter().any(|y| {
            let by = bounds(y);
            bx[0] <= by[2] + TOUCH
                && by[0] <= bx[2] + TOUCH
                && bx[1] <= by[3] + TOUCH
                && by[1] <= bx[3] + TOUCH
                && (near(x, y) || near(y, x))
        })
    })
}

/// The bodies a section leaves whole, by their index in `shown`: the
/// section's own choice for a part, else what the part itself says.
pub(super) fn uncut_of<K: Kernel>(
    doc: &Document<K>,
    hatching: &Hatching,
    shown: &[Shown],
) -> Vec<usize> {
    shown
        .iter()
        .enumerate()
        .filter(|(_, s)| {
            hatching
                .parts
                .iter()
                .find(|p| p.is_of(s.body, &s.path))
                .and_then(|p| p.uncut)
                .unwrap_or_else(|| doc.body_attributes(s.body).uncut)
        })
        .map(|(i, _)| i)
        .collect()
}

/// The hatching of each body a section's view shows, by its index in
/// `shown`. `projection`: the whole view's, before a detail's circle or a
/// break, so that a part is hatched the same in the section's details.
pub(super) fn styles<K: Kernel>(
    doc: &Document<K>,
    drawing: &Drawing,
    hatching: &Hatching,
    shown: &[Shown],
    projection: &ViewProjection,
    turns: &mut Turns,
    choices: &[HatchChoice],
) -> Vec<HatchStyle> {
    let mut loops: Vec<Vec<&Vec<P2>>> = vec![Vec::new(); shown.len()];
    for (face, source) in projection.cuts.iter().zip(&projection.cut_sources) {
        if let Some(of) = source.and_then(|s| loops.get_mut(s)) {
            of.extend(face.iter());
        }
    }
    // A part left whole keeps its turn too.
    for (source, face) in &projection.uncut_cuts {
        if let Some(of) = loops.get_mut(*source) {
            of.extend(face.iter());
        }
    }
    let base = hatching.angle.unwrap_or(HATCH_ANGLE);
    let spacing = hatching.spacing.unwrap_or(SPACING);
    // The turns and spacings parts take in order.
    let variants = [
        (0.0, 1.0),
        (90.0, 1.0),
        (0.0, 0.65),
        (90.0, 0.65),
        (0.0, 1.5),
        (90.0, 1.5),
    ];
    let mut taken: Vec<Option<usize>> = vec![None; shown.len()];
    let mut out = vec![HatchStyle::default(); shown.len()];
    for (i, s) in shown.iter().enumerate() {
        let own = hatching.parts.iter().find(|p| p.is_of(s.body, &s.path));
        let (material, _) = doc.body_material_under(s.body, drawing.component, &s.path);
        let pattern = own
            .and_then(|p| p.pattern)
            .or(hatching.pattern)
            .or_else(|| drawing.hatch_materials.get(&material.id).copied())
            .unwrap_or_else(|| class_pattern(material_class(material)));
        let mut variant = 0;
        // A part that is not hatched keeps its turn, so that leaving one
        // out does not change the others.
        if !loops[i].is_empty() {
            let near: Vec<usize> = (0..i)
                .filter(|j| taken[*j].is_some() && touching(&loops[i], &loops[*j]))
                .filter_map(|j| taken[j])
                .collect();
            let before = turns
                .iter()
                .find(|(body, path, _)| *body == s.body && *path == s.path)
                .map(|t| t.2);
            variant = match before {
                Some(v) => v,
                None => {
                    let v = (0..variants.len())
                        .find(|v| !near.contains(v))
                        .unwrap_or(0);
                    turns.push((s.body, s.path.clone(), v));
                    v
                }
            };
            taken[i] = Some(variant);
        }
        let (turn, times) = variants[variant];
        // A sheet's choice for the body (mitcad#3135, `edit_drawing_hatch`)
        // over what the section and the parts' turns give.
        let chosen = body_hatch(choices, s.body, &s.path);
        out[i] = HatchStyle {
            pattern,
            angle: chosen
                .angle
                .map(|a| a.degrees())
                .or_else(|| own.and_then(|p| p.angle))
                .unwrap_or(base + turn),
            spacing: chosen
                .spacing
                .or_else(|| own.and_then(|p| p.spacing))
                .unwrap_or(spacing * times),
        };
    }
    out
}

/// The parts a placed section view cuts, for the application: each with its
/// name, material, how it is hatched, what of that is its own, and its cut
/// faces on the sheet (to find the part under the pointer).
pub(super) fn parts_json<K: Kernel>(
    doc: &Document<K>,
    drawing: &Drawing,
    hatching: &Hatching,
    shown: &[Shown],
    view: &PlacedView,
) -> Value {
    let mut parts = Vec::new();
    for (i, s) in shown.iter().enumerate() {
        let whole = view.spec.uncut.contains(&i);
        let left = view
            .projection
            .uncut_cuts
            .iter()
            .filter(|(source, _)| *source == i)
            .map(|(_, face)| face);
        let faces: Vec<Vec<Vec<P2>>> = view
            .projection
            .cuts
            .iter()
            .zip(&view.projection.cut_sources)
            .filter(|(_, source)| **source == Some(i))
            .map(|(face, _)| face)
            .chain(left)
            .map(|face| {
                face.iter()
                    .map(|l| l.iter().map(|p| view.map.at(*p)).collect())
                    .collect()
            })
            .collect();
        if faces.is_empty() {
            continue;
        }
        let style = view.hatching.get(i).copied().unwrap_or_default();
        let (material, _) = doc.body_material_under(s.body, drawing.component, &s.path);
        let named = doc.body_material_named(s.body, (!s.path.is_empty()).then_some(&s.path[..]));
        let own = hatching.parts.iter().find(|p| p.is_of(s.body, &s.path));
        let mut part = json!({
            "body": s.body,
            "name": s.name,
            "material": material.id,
            "material_name": material.name,
            "material_assigned": named.is_some(),
            "pattern": style.pattern,
            "angle": style.angle,
            "spacing": style.spacing,
            "own": own.map(|p| json!({"pattern": p.pattern, "angle": p.angle, "spacing": p.spacing})),
            "faces": faces,
            "uncut": whole,
            "uncut_default": doc.body_attributes(s.body).uncut,
        });
        if !s.path.is_empty() {
            let path: Vec<String> = s.path.iter().map(ToString::to_string).collect();
            part["occurrence"] = json!(path.join("/"));
        }
        parts.push(part);
    }
    Value::Array(parts)
}

#[cfg(test)]
mod tests {
    use mitcad_model::drawing::def::ViewKind;
    use serde_json::json;

    /// A section's choices come back from a design file as they were kept,
    /// and a section from before them reads and is written as it was.
    #[test]
    fn hatching_is_kept_and_old_sections_read_as_before() {
        let old = json!({"type": "section", "parent": 1, "origin": [0.0, 0.0, 0.0],
                         "normal": [0.0, 1.0, 0.0], "letter": "A"});
        let kind: ViewKind = serde_json::from_value(old.clone()).unwrap();
        assert_eq!(serde_json::to_value(&kind).unwrap(), old);
        let mut chosen = old;
        chosen["hatching"] = json!({"pattern": "cross", "angle": 30.0, "spacing": 4.0,
            "parts": [{"body": "F2.b0", "occurrence": "O1/O4", "pattern": "none"}]});
        let kind: ViewKind = serde_json::from_value(chosen.clone()).unwrap();
        assert_eq!(serde_json::to_value(&kind).unwrap(), chosen);
    }
}
