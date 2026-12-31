// SPDX-License-Identifier: MIT
//! Fill: the classic Fill (CADCAT). A new surface body in a closed boundary of
//! edges and curves, tangent to the surfaces beside the edges where asked,
//! through given points. Face `<feature>:fill`.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::path::{SketchCurves, construction_curves};
use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
    is_false,
};
use crate::ids::{BodyUid, FeatureUid};
use crate::kernel::Kernel;
use crate::parameters::ParamId;
use crate::sweeps::{FillSide, PathCurve};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FillElement {
    /// An edge of this body: `edge` by name, else the one nearest `near`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub body: Option<BodyUid>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub near: Option<[f64; 3]>,
    /// Or the curve of a feature.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub feature: Option<FeatureUid>,
    /// Or a sketch: all its curves but the construction ones.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sketch: Option<FeatureUid>,
    /// Tangent to the face beside the edge.
    #[serde(default, skip_serializing_if = "is_false")]
    pub tangent: bool,
    /// The face to be tangent to, when the edge has two.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub face: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FillDef<P = ParamId> {
    pub boundary: Vec<FillElement>,
    /// Points the surface passes through.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub points: Vec<GeomRef>,
    /// The definition holds no values.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> FillDef<P> {
    pub const TYPE: &'static str = "fill";
    pub const BASE_NAME: &'static str = "Fill";

    // Written by hand: there is no value to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<FillDef<Q>, E> {
        Ok(FillDef {
            boundary: self.boundary.clone(),
            points: self.points.clone(),
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for FillDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for side in &self.boundary {
            if let Some(body) = side.body {
                references.body(body);
            }
            if let Some(feature) = side.feature.or(side.sketch) {
                references.features.insert(feature);
            }
        }
        for point in &self.points {
            point.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.boundary.is_empty() {
            return Err("no boundary".to_owned());
        }
        for side in &self.boundary {
            match (side.body, side.feature) {
                (None, None) if side.sketch.is_some() && !side.tangent => {
                    if let Some(sketch) = side.sketch {
                        ctx.sketch(sketch)?;
                    }
                }
                _ if side.sketch.is_some() => {
                    return Err("a sketch is a boundary of its own".to_owned());
                }
                (Some(body), None) if side.edge.is_some() || side.near.is_some() => ctx.body(body)?,
                (None, Some(feature)) if !side.tangent => {
                    let entry = ctx.feature(feature)?;
                    if !entry.def.makes_curve() {
                        return Err(format!("{} ({feature}) makes no curve", entry.name));
                    }
                }
                _ => {
                    return Err(
                        "a boundary is an edge of a body, a curve or a sketch (tangent: an edge only)"
                            .to_owned(),
                    );
                }
            }
        }
        for point in &self.points {
            point.check(ctx, Want::Point)?;
        }
        Ok(())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

/// A side as read for the kernel.
enum Held<S> {
    Edge(S, String, [f64; 3], bool, String),
    Curve(Vec<PathCurve>),
}

impl<K: Kernel> Evaluate<K> for FillDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut held = Vec::with_capacity(self.boundary.len());
        for side in &self.boundary {
            held.push(match (side.body, side.feature) {
                (Some(body), _) => Held::Edge(
                    ctx.body(body)?,
                    side.edge.clone().unwrap_or_default(),
                    side.near.unwrap_or_default(),
                    side.tangent,
                    side.face.clone().unwrap_or_default(),
                ),
                (None, Some(feature)) => Held::Curve(ctx.feature_curve(feature)?.to_vec()),
                (None, None) => {
                    let sketch = side.sketch.ok_or("a boundary is missing")?;
                    let construction = construction_curves(ctx, sketch);
                    let curves: Vec<_> = ctx
                        .sketch(sketch)?
                        .solved
                        .curves
                        .keys()
                        .filter(|id| !construction.contains(id))
                        .copied()
                        .collect();
                    if curves.is_empty() {
                        return Err(format!("{} has no curves", ctx.feature_name(sketch)));
                    }
                    let set = SketchCurves {
                        sketch,
                        curves,
                        chain: false,
                        reversed: false,
                    };
                    Held::Curve(set.curves(ctx)?.1)
                }
            });
        }
        let mut through = Vec::with_capacity(self.points.len());
        for point in &self.points {
            through.push(ctx.point(point)?);
        }
        let sides: Vec<FillSide<'_, K::Shape>> = held
            .iter()
            .map(|side| match side {
                Held::Edge(body, name, near, tangent, face) => FillSide::Edge {
                    body,
                    name: name.clone(),
                    near: *near,
                    tangent: *tangent,
                    face: face.clone(),
                },
                Held::Curve(path) => FillSide::Curve(path),
            })
            .collect();
        let result = ctx
            .kernel
            .fill_surface(ctx.uid, &sides, &through)
            .map_err(|e| e.to_string())?;
        let kept = ctx.new_body();
        let mut output = FeatureOutput {
            tool: Some(result.clone()),
            ..FeatureOutput::default()
        };
        output.changes.push(BodyChange::Set(kept, result));
        Ok(output)
    }
}
