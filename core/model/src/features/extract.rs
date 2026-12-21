// SPDX-License-Identifier: MIT
//! Extract: the classic Extract (CADCAT). Faces of a body (a solid or a surface)
//! made a surface of their own: the ones named, those that follow from them,
//! or all the others.

use serde::{Deserialize, Serialize};

use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
};
use crate::ids::BodyUid;
use crate::kernel::Kernel;
use crate::parameters::ParamId;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ExtractFace {
    /// The body the face is of.
    pub body: BodyUid,
    /// The face's name.
    pub face: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ExtractDef<P = ParamId> {
    /// The faces picked, all of one body.
    pub elements: Vec<ExtractFace>,
    /// 0 point continuity, 1 tangent continuity, 2 none.
    #[serde(default)]
    pub propagation: u8,
    /// Every face of the body but those.
    #[serde(default, skip_serializing_if = "super::is_false")]
    pub complementary: bool,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> ExtractDef<P> {
    pub const TYPE: &'static str = "extract";
    pub const BASE_NAME: &'static str = "Extract";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<ExtractDef<Q>, E> {
        Ok(ExtractDef {
            elements: self.elements.clone(),
            propagation: self.propagation,
            complementary: self.complementary,
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for ExtractDef {
    fn references(&self) -> References {
        let mut references = References::default();
        if let Some(first) = self.elements.first() {
            references.body(first.body);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let first = self.elements.first().ok_or("pick a face to extract")?;
        if self.propagation > 2 {
            return Err("the propagation is out of range".to_owned());
        }
        if self.elements.iter().any(|e| e.body != first.body) {
            return Err("the faces extracted together are faces of one body".to_owned());
        }
        ctx.body(first.body)
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for ExtractDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let first = self.elements.first().ok_or("pick a face to extract")?;
        let shape = ctx.body(first.body)?;
        let faces: Vec<String> = self.elements.iter().map(|e| e.face.clone()).collect();
        let result = ctx
            .kernel
            .extract_faces(ctx.uid, &shape, &faces, self.propagation, self.complementary)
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
