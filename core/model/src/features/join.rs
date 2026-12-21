// SPDX-License-Identifier: MIT
//! Join: the classic Join (CADCAT). `join` makes surfaces - whole surface bodies
//! or single faces of any body - one surface; `join_curve` makes curves -
//! curves of features or edges - one curve. Boundaries closer than `merge`
//! are the same; the checks refuse a result in several pieces, one that is
//! not manifold, or one that is not tangent.

use serde::{Deserialize, Serialize};

use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
    is_false,
};
use crate::ids::{BodyUid, FeatureUid};
use crate::kernel::{Curve3, EdgeMiddle, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use crate::topo::TopoName;

/// 0.5 degrees, the angle the tangency check allows.
const ANGLE: f64 = 0.008_726_646;

fn yes() -> bool {
    true
}

fn is_true(value: &bool) -> bool {
    *value
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct JoinElement {
    /// A body: all its faces, or `face` or `edge` of it.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub body: Option<BodyUid>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub face: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<String>,
    /// Where the edge was picked: the edge nearest to it is taken when `edge` is gone.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub near: Option<[f64; 3]>,
    /// Or the curve of a feature.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub feature: Option<FeatureUid>,
}

macro_rules! join_def {
    ($name:ident, $kind:literal, $doc:literal) => {
        #[doc = $doc]
        #[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
        #[serde(deny_unknown_fields)]
        pub struct $name<P = ParamId> {
            pub elements: Vec<JoinElement>,
            /// Boundaries closer than this (mm) are the same; 0: 0.001.
            #[serde(default)]
            pub merge: f64,
            #[serde(default = "yes", skip_serializing_if = "is_true")]
            pub check_connexity: bool,
            #[serde(default = "yes", skip_serializing_if = "is_true")]
            pub check_manifold: bool,
            #[serde(default, skip_serializing_if = "is_false")]
            pub check_tangency: bool,
            #[serde(default, skip_serializing_if = "is_false")]
            pub simplify: bool,
            /// The definition holds no values.
            #[serde(skip)]
            pub values: std::marker::PhantomData<P>,
        }

        impl<P> $name<P> {
            pub const TYPE: &'static str = $kind;
            pub const BASE_NAME: &'static str = "Join";

            // Written by hand: there is no value to map.
            pub fn map_params<Q, E>(
                &self,
                _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
            ) -> Result<$name<Q>, E> {
                Ok($name {
                    elements: self.elements.clone(),
                    merge: self.merge,
                    check_connexity: self.check_connexity,
                    check_manifold: self.check_manifold,
                    check_tangency: self.check_tangency,
                    simplify: self.simplify,
                    values: std::marker::PhantomData,
                })
            }

            fn options(&self) -> [f64; 6] {
                let flag = |on: bool| if on { 1.0 } else { 0.0 };
                [
                    if self.merge > 0.0 { self.merge } else { 0.001 },
                    flag(self.check_connexity),
                    flag(self.check_manifold),
                    flag(self.check_tangency),
                    ANGLE,
                    flag(self.simplify),
                ]
            }
        }
    };
}

join_def!(JoinDef, "join", "Join of surfaces.");
join_def!(JoinCurveDef, "join_curve", "Join of curves.");

fn references_of(elements: &[JoinElement]) -> References {
    let mut references = References::default();
    for element in elements {
        if let Some(body) = element.body {
            references.body(body);
        }
        if let Some(feature) = element.feature {
            references.features.insert(feature);
        }
    }
    references
}

impl FeatureInfo for JoinDef {
    fn references(&self) -> References {
        references_of(&self.elements)
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.elements.is_empty() {
            return Err("nothing to join".to_owned());
        }
        for element in &self.elements {
            match (element.body, element.feature, &element.edge) {
                (Some(body), None, None) => ctx.body(body)?,
                _ => return Err("a surface join takes bodies and faces".to_owned()),
            }
        }
        Ok(())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl FeatureInfo for JoinCurveDef {
    fn references(&self) -> References {
        references_of(&self.elements)
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.elements.is_empty() {
            return Err("nothing to join".to_owned());
        }
        for element in &self.elements {
            match (element.body, element.feature, &element.edge) {
                (Some(body), None, Some(_)) => ctx.body(body)?,
                (None, Some(feature), None) => {
                    let entry = ctx.feature(feature)?;
                    if !entry.def.makes_curve() {
                        return Err(format!("{} ({feature}) makes no curve", entry.name));
                    }
                }
                _ => return Err("a curve join takes curves and edges".to_owned()),
            }
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for JoinDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut held = Vec::with_capacity(self.elements.len());
        for element in &self.elements {
            let body = element.body.ok_or("a surface join takes bodies and faces")?;
            held.push((ctx.body(body)?, element.face.clone().unwrap_or_default()));
        }
        let parts: Vec<(&K::Shape, String)> = held.iter().map(|(s, f)| (s, f.clone())).collect();
        let result = ctx
            .kernel
            .join_faces(ctx.uid, &parts, &self.options())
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

impl<K: Kernel> Evaluate<K> for JoinCurveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut curves: Vec<PathCurve> = Vec::new();
        for element in &self.elements {
            if let Some(feature) = element.feature {
                curves.extend(ctx.feature_curve(feature)?.iter().cloned());
            } else {
                let body = element.body.ok_or("a curve join takes curves and edges")?;
                let name = element.edge.as_deref().ok_or("an edge is missing")?;
                let shape = ctx.body(body)?;
                let mut found = match name.parse::<TopoName>() {
                    Ok(parsed) => ctx
                        .kernel
                        .curves_of(&shape, &parsed)
                        .map_err(|e| e.to_string())?,
                    Err(_) => Vec::new(),
                };
                if found.is_empty() {
                    // the name is gone: the edge whose middle is nearest the picked point
                    if let Some(near) = element.near {
                        let middles = ctx
                            .kernel
                            .edge_middles(&shape)
                            .map_err(|e| e.to_string())?;
                        let dist = |m: &&EdgeMiddle| {
                            (0..3).map(|i| (m.point[i] - near[i]).powi(2)).sum::<f64>()
                        };
                        let best = middles
                            .iter()
                            .min_by(|a, b| dist(a).total_cmp(&dist(b)));
                        if let Some(best) = best {
                            if let Ok(parsed) = best.name.parse::<TopoName>() {
                                found = ctx
                                    .kernel
                                    .curves_of(&shape, &parsed)
                                    .map_err(|e| e.to_string())?;
                            }
                        }
                    }
                }
                if found.is_empty() {
                    return Err(format!("{name} is not an edge of the body any more"));
                }
                curves.extend(found.into_iter().map(|curve| PathCurve {
                    name: String::new(),
                    curve,
                }));
            }
        }
        let result = ctx
            .kernel
            .join_curves(ctx.uid, &curves, &self.options())
            .map_err(|e| e.to_string())?;
        let pieces: Vec<Curve3> = ctx
            .kernel
            .all_curves(&result)
            .map_err(|e| e.to_string())?;
        let uid = ctx.uid;
        Ok(FeatureOutput {
            curve: Some(
                pieces
                    .into_iter()
                    .enumerate()
                    .map(|(i, curve)| PathCurve {
                        name: format!("{uid}:curve{}", i + 1),
                        curve,
                    })
                    .collect(),
            ),
            ..FeatureOutput::default()
        })
    }
}
