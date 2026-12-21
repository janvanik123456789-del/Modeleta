// SPDX-License-Identifier: MIT
//! Intersect: the classic Intersection (CADCAT) of surfaces, solids' faces and
//! planes. A curve where the two meet; with `extrapolate` it is carried on,
//! from where it ends, across the first element to that element's side.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false};
use crate::ids::BodyUid;
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{cross, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct IntersectElement {
    /// A body (a surface or a solid), whole.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub body: Option<BodyUid>,
    /// Or a plane: an origin plane, a construction plane, a flat face.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub plane: Option<GeomRef>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct IntersectDef<P = ParamId> {
    pub first: IntersectElement,
    pub second: IntersectElement,
    /// The curve is carried on across the first element (a body) to its side.
    #[serde(default, skip_serializing_if = "is_false")]
    pub extrapolate: bool,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> IntersectDef<P> {
    pub const TYPE: &'static str = "intersect";
    pub const BASE_NAME: &'static str = "Intersect";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<IntersectDef<Q>, E> {
        Ok(IntersectDef {
            first: self.first.clone(),
            second: self.second.clone(),
            extrapolate: self.extrapolate,
            values: std::marker::PhantomData,
        })
    }
}

impl IntersectElement {
    fn add_to(&self, references: &mut References) {
        if let Some(body) = self.body {
            references.body(body);
        }
        if let Some(plane) = &self.plane {
            plane.add_to(references);
        }
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        match (self.body, &self.plane) {
            (Some(body), None) => ctx.body(body),
            (None, Some(plane)) => plane.check(ctx, Want::Plane),
            _ => Err("an element of an intersection is a body or a plane".to_owned()),
        }
    }
}

impl FeatureInfo for IntersectDef {
    fn references(&self) -> References {
        let mut references = References::default();
        self.first.add_to(&mut references);
        self.second.add_to(&mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        self.first.check(ctx)?;
        self.second.check(ctx)?;
        if self.first.body.is_none() && self.second.body.is_none() {
            return Err("one of the two elements must be a surface or a solid".to_owned());
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for IntersectDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut shapes = Vec::new();
        // Per element: 0 and nothing (a body, in `shapes`), or 1, the
        // plane's origin and normal; then whether to extrapolate.
        let mut data = Vec::with_capacity(15);
        for element in [&self.first, &self.second] {
            if let Some(body) = element.body {
                shapes.push(ctx.body(body)?);
                data.extend_from_slice(&[0.0; 7]);
            } else {
                let reference = element.plane.as_ref().ok_or("an element is missing")?;
                let plane = ctx.plane(reference)?;
                let normal = unit(cross(plane.x_axis, plane.y_axis)).ok_or("a plane has no normal")?;
                data.push(1.0);
                data.extend_from_slice(&plane.origin);
                data.extend_from_slice(&normal);
            }
        }
        data.push(f64::from(u8::from(self.extrapolate)));
        let parts: Vec<&K::Shape> = shapes.iter().collect();
        let result = ctx
            .kernel
            .surface_intersection(&parts, &data)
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
