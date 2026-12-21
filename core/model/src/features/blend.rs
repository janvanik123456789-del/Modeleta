// SPDX-License-Identifier: MIT
//! Blend: the classic Blend (CADCAT). A new surface body: a ruled surface joining
//! an edge of one surface to an edge of another, tangent or with the curvature
//! of those surfaces where asked. Face `<feature>:blend`.

use serde::{Deserialize, Serialize};

use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
};
use crate::ids::BodyUid;
use crate::kernel::Kernel;
use crate::parameters::ParamId;
use crate::sweeps::BlendInput;

fn one() -> f64 {
    1.0
}

fn is_one(value: &f64) -> bool {
    (value - 1.0).abs() < 1.0e-12
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct BlendSide {
    pub body: BodyUid,
    /// The edge by name, else the one nearest `near`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub near: Option<[f64; 3]>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub face: Option<String>,
    /// 0 point, 1 tangent, 2 curvature.
    #[serde(default)]
    pub continuity: u8,
    #[serde(default = "one", skip_serializing_if = "is_one")]
    pub tension: f64,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct BlendDef<P = ParamId> {
    pub first: BlendSide,
    pub second: BlendSide,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> BlendDef<P> {
    pub const TYPE: &'static str = "blend";
    pub const BASE_NAME: &'static str = "Blend";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<BlendDef<Q>, E> {
        Ok(BlendDef {
            first: self.first.clone(),
            second: self.second.clone(),
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for BlendDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.body(self.first.body);
        references.body(self.second.body);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        for side in [&self.first, &self.second] {
            if side.edge.is_none() && side.near.is_none() {
                return Err("a curve is missing".to_owned());
            }
            if side.continuity > 2 || !(side.tension > 0.0 && side.tension.is_finite()) {
                return Err("the continuity or the tension is out of range".to_owned());
            }
            ctx.body(side.body)?;
        }
        Ok(())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for BlendDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let first = ctx.body(self.first.body)?;
        let second = ctx.body(self.second.body)?;
        let input = |side: &BlendSide| (
            side.edge.clone().unwrap_or_default(),
            side.near.unwrap_or_default(),
            side.face.clone().unwrap_or_default(),
        );
        let (edge1, near1, face1) = input(&self.first);
        let (edge2, near2, face2) = input(&self.second);
        let sides = [
            BlendInput {
                body: &first,
                edge: edge1,
                near: near1,
                face: face1,
                continuity: self.first.continuity,
                tension: self.first.tension,
            },
            BlendInput {
                body: &second,
                edge: edge2,
                near: near2,
                face: face2,
                continuity: self.second.continuity,
                tension: self.second.tension,
            },
        ];
        let result = ctx
            .kernel
            .ruled_blend(ctx.uid, &sides)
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
