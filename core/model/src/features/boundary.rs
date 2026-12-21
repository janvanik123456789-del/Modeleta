// SPDX-License-Identifier: MIT
//! Boundary: the classic Boundary (CADCAT). A curve: the free edges of a surface,
//! all of them or the run from one edge on.

use serde::{Deserialize, Serialize};

use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
};
use crate::ids::BodyUid;
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct BoundaryDef<P = ParamId> {
    /// The surface.
    pub body: BodyUid,
    /// The edge picked: by name, else the one nearest `near`; none for the
    /// whole boundary.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub near: Option<[f64; 3]>,
    /// 0 complete, 1 point continuity, 2 tangent continuity, 3 none.
    #[serde(default)]
    pub propagation: u8,
    /// Vertices where the run ends.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub limits: Vec<[f64; 3]>,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> BoundaryDef<P> {
    pub const TYPE: &'static str = "boundary";
    pub const BASE_NAME: &'static str = "Boundary";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<BoundaryDef<Q>, E> {
        Ok(BoundaryDef {
            body: self.body,
            edge: self.edge.clone(),
            near: self.near,
            propagation: self.propagation,
            limits: self.limits.clone(),
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for BoundaryDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.body(self.body);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.propagation > 3 || self.limits.len() > 2 {
            return Err("the propagation or the limits are out of range".to_owned());
        }
        ctx.body(self.body)
    }
}

impl<K: Kernel> Evaluate<K> for BoundaryDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let shape = ctx.body(self.body)?;
        let result = ctx
            .kernel
            .surface_boundary(
                &shape,
                self.edge.as_deref().unwrap_or_default(),
                self.near,
                self.propagation,
                &self.limits,
            )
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
