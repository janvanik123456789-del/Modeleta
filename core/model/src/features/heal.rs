// SPDX-License-Identifier: MIT
//! Healing: the classic Healing (CADCAT). A new surface body: surfaces with the
//! gaps between them closed. Faces `<feature>:heal`.

use serde::{Deserialize, Serialize};

use super::join::JoinElement;
use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
};
use crate::kernel::Kernel;
use crate::parameters::ParamId;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct HealDef<P = ParamId> {
    /// Surfaces or their faces.
    pub elements: Vec<JoinElement>,
    /// Gaps up to this are closed (mm).
    pub merge: f64,
    /// The largest gap that may stay (mm).
    pub objective: f64,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> HealDef<P> {
    pub const TYPE: &'static str = "heal";
    pub const BASE_NAME: &'static str = "Healing";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<HealDef<Q>, E> {
        Ok(HealDef {
            elements: self.elements.clone(),
            merge: self.merge,
            objective: self.objective,
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for HealDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for element in &self.elements {
            if let Some(body) = element.body {
                references.body(body);
            }
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.elements.is_empty() {
            return Err("nothing to heal".to_owned());
        }
        if !(self.merge > 0.0 && self.objective > 0.0) {
            return Err("the distances must be more than zero".to_owned());
        }
        for element in &self.elements {
            match (element.body, element.feature, &element.edge) {
                (Some(body), None, None) => ctx.body(body)?,
                _ => return Err("healing takes surfaces and their faces".to_owned()),
            }
        }
        Ok(())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for HealDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut held = Vec::with_capacity(self.elements.len());
        for element in &self.elements {
            let body = element.body.ok_or("healing takes surfaces and their faces")?;
            held.push((ctx.body(body)?, element.face.clone().unwrap_or_default()));
        }
        let parts: Vec<(&K::Shape, String)> = held.iter().map(|(s, f)| (s, f.clone())).collect();
        let result = ctx
            .kernel
            .heal_faces(ctx.uid, &parts, self.merge, self.objective)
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
