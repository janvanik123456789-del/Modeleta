// SPDX-License-Identifier: MIT
//! Close Surface (CADCAT, the classic CloseSurface): a surface body made a
//! solid, a new body; the surface stays as it is. Its faces are sewn, and
//! an opening that lies in a plane is closed by a face of its own,
//! `<feature>:cap(<n>)`; the faces keep their names.

use serde::{Deserialize, Serialize};

use super::face_refs::kernel_error;
use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
};
use crate::exchange::BodyKind;
use crate::ids::BodyUid;
use crate::kernel::Kernel;
use crate::parameters::ParamId;

/// Edges this close are sewn (mm).
const SEWING: f64 = 1e-3;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CloseSurfaceDef<P = ParamId> {
    /// The surface body closed.
    pub body: BodyUid,
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> CloseSurfaceDef<P> {
    pub const TYPE: &'static str = "close_surface";
    pub const BASE_NAME: &'static str = "CloseSurface";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CloseSurfaceDef<Q>, E> {
        Ok(CloseSurfaceDef {
            body: self.body,
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for CloseSurfaceDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.body(self.body);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        ctx.body(self.body)?;
        Ok(())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for CloseSurfaceDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let shape = ctx.surface_body(self.body)?;
        if matches!(ctx.kernel.body_kind(&shape), Ok(BodyKind::Solid)) {
            return Err(format!(
                "body {} (from {}) is a solid already",
                self.body,
                ctx.feature_name(self.body.feature)
            ));
        }
        let solid = ctx
            .kernel
            .close_surface(ctx.uid, &shape, SEWING)
            .map_err(kernel_error)?;
        Ok(FeatureOutput {
            changes: vec![BodyChange::Set(ctx.new_body(), solid)],
            ..FeatureOutput::default()
        })
    }
}
