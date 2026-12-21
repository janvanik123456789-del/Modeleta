// SPDX-License-Identifier: MIT
//! Extrapolate: the classic Extrapolate (CADCAT). A new surface body: the surface
//! of a body continued past one edge of its open boundary by a length. Face
//! `<feature>:extrapolate`.

use serde::{Deserialize, Serialize};

use super::mapping::map_params;
use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
    is_false,
};
use crate::ids::BodyUid;
use crate::kernel::Kernel;
use crate::parameters::ParamId;

fn yes() -> bool {
    true
}

fn is_true(value: &bool) -> bool {
    *value
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ExtrapolateDef<P = ParamId> {
    /// The surface.
    pub body: BodyUid,
    /// The boundary: `edge` by name, else the edge nearest `near`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub near: Option<[f64; 3]>,
    pub length: P,
    /// Curvature continuity; else tangent.
    #[serde(default, skip_serializing_if = "is_false")]
    pub curvature: bool,
    /// The result holds the surface and what was added; else only the latter.
    #[serde(default = "yes", skip_serializing_if = "is_true")]
    pub assemble: bool,
}

impl<P> ExtrapolateDef<P> {
    pub const TYPE: &'static str = "extrapolate";
    pub const BASE_NAME: &'static str = "Extrapol";

    map_params! {
        ExtrapolateDef {
            body: copy,
            edge: clone,
            near: copy,
            length: param,
            curvature: copy,
            assemble: copy,
        }
    }
}

impl FeatureInfo for ExtrapolateDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.body(self.body);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.edge.is_none() && self.near.is_none() {
            return Err("no boundary".to_owned());
        }
        ctx.body(self.body)
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        let length = value(self.length);
        if length > 0.0 && length.is_finite() {
            Ok(())
        } else {
            Err(format!("the length must be more than zero, got {length}"))
        }
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for ExtrapolateDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let length = ctx.positive(self.length)?;
        let shape = ctx.surface_body(self.body)?;
        let result = ctx
            .kernel
            .extrapolate_surface(
                ctx.uid,
                &shape,
                self.edge.as_deref().unwrap_or_default(),
                self.near.unwrap_or_default(),
                length,
                self.curvature,
                self.assemble,
            )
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
