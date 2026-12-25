// SPDX-License-Identifier: MIT
//! The `feature_curves` query (mitcad#1405, see `reference/sketch-3d.md`,
//! "intersection_curve"): the curves of the features that make one before
//! the timeline marker as polylines, for the view to draw them: every
//! curve feature (Intersection, Helix, Isoparametric, Blend, 3D Equation,
//! Offset and Composite Curves, Curve on Face, Curve Through Points,
//! Reference Edges), a cosmetic weld's runs and a Move of curves
//! (`Document::feature_curves`). It reads the results only: no geometry is
//! computed.

use serde_json::{Value, json};

use mitcad_model::Document;
use mitcad_model::features::intersection_curve::{curve_polyline, curve_polylines};
use mitcad_model::kernel::{Curve3, Kernel};
use mitcad_model::sweeps::PathCurve;

/// `[{"uid", "name", "points"}]` in timeline order: each feature that
/// makes a curve and evaluated, its curve as one polyline in its component's
/// coordinates. A curve whose pieces do not all join (an Isoparametric
/// Curve's several curves, mitcad#2522) also has `polylines`, one for
/// each run of pieces that join, which the view draws instead.
pub(crate) fn feature_curves_json<K: Kernel>(doc: &Document<K>) -> Value {
    Value::Array(
        doc.feature_curves()
            .into_iter()
            .map(|view| {
                let mut row = json!({"uid": view.uid, "name": view.name});
                add_polylines(&mut row, &view.curve);
                // A curve that is one B-spline is given exactly too, so that
                // it can be measured (CADCAT).
                if let [piece] = view.curve.as_slice()
                    && let Curve3::BSpline {
                        degree,
                        poles,
                        knots,
                        ..
                    } = &piece.curve
                {
                    row["bspline"] = json!({"degree": degree, "poles": poles, "knots": knots});
                }
                // Straight and round pieces likewise (a Corner).
                let pieces: Vec<Value> = view
                    .curve
                    .iter()
                    .filter_map(|piece| match &piece.curve {
                        Curve3::Line { start, end } => {
                            Some(json!({"line": {"start": start, "end": end}}))
                        }
                        Curve3::Conic {
                            center,
                            normal,
                            x_axis,
                            major,
                            minor,
                            start,
                            end,
                            ..
                        } if major == minor => Some(json!({"arc": {"center": center,
                            "normal": normal, "x_axis": x_axis, "radius": major,
                            "start": start, "end": end}})),
                        _ => None,
                    })
                    .collect();
                if pieces.len() == view.curve.len() {
                    row["pieces"] = json!(pieces);
                }
                // A curve of separate runs (a Join without its check): each
                // run's points, so that nothing is drawn across a gap (CADCAT).
                let mut runs: Vec<Vec<[f64; 3]>> = Vec::new();
                for piece in view.curve.iter() {
                    let points = curve_polyline(std::slice::from_ref(piece));
                    let Some(first) = points.first().copied() else {
                        continue;
                    };
                    let joined = runs.last().and_then(|run| run.last()).is_some_and(|end| {
                        (0..3).all(|k| (end[k] - first[k]).abs() < 1e-3)
                    });
                    if joined && let Some(run) = runs.last_mut() {
                        run.extend(points);
                    } else {
                        runs.push(points);
                    }
                }
                if runs.len() > 1 {
                    row["runs"] = json!(runs);
                }
                // Every piece exactly, as a `curve_copy` takes them (CADCAT).
                let fixed: Vec<_> = view
                    .curve
                    .iter()
                    .filter_map(|piece| mitcad_model::features::geom_ref::FixedCurve::of(&piece.curve))
                    .collect();
                if fixed.len() == view.curve.len() {
                    row["fixed"] = json!(fixed);
                }
                row
            })
            .collect(),
    )
}

/// `points` of the curve, and `polylines` when its pieces make more than
/// one run (also the preview's `curve`).
pub(crate) fn add_polylines(target: &mut Value, curve: &[PathCurve]) {
    target["points"] = json!(curve_polyline(curve));
    let runs = curve_polylines(curve);
    if runs.len() > 1 {
        target["polylines"] = json!(runs);
    }
}
