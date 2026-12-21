// SPDX-License-Identifier: MIT
//! Curve Copy: a pasted curve (CADCAT). With `source` it is the curve of
//! another feature and follows it; with `curves` it is fixed where it was
//! copied, with no history. Pieces `F7:curve1`, ...

use serde::{Deserialize, Serialize};

use super::geom_ref::FixedCurve;
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References};
use crate::ids::FeatureUid;
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CurveCopyDef<P = ParamId> {
    /// The feature whose curve is followed.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub source: Option<FeatureUid>,
    /// Or the curves as they stand.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub curves: Vec<FixedCurve>,
    /// The definition holds no values.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> CurveCopyDef<P> {
    pub const TYPE: &'static str = "curve_copy";
    pub const BASE_NAME: &'static str = "Curve";

    // Written by hand: there is no value to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CurveCopyDef<Q>, E> {
        Ok(CurveCopyDef {
            source: self.source,
            curves: self.curves.clone(),
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for CurveCopyDef {
    fn references(&self) -> References {
        let mut references = References::default();
        if let Some(source) = self.source {
            references.features.insert(source);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        match self.source {
            Some(uid) if self.curves.is_empty() => {
                let entry = ctx.feature(uid)?;
                if !entry.def.makes_curve() {
                    return Err(format!("{} ({uid}) makes no curve", entry.name));
                }
                Ok(())
            }
            None if !self.curves.is_empty() => {
                for (i, curve) in self.curves.iter().enumerate() {
                    curve
                        .check()
                        .map_err(|e| format!("curve {}: {e}", i + 1))?;
                }
                Ok(())
            }
            _ => Err("a curve copy takes a source or its own curves, one of the two".to_owned()),
        }
    }
}

impl<K: Kernel> Evaluate<K> for CurveCopyDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let pieces: Vec<Curve3> = match self.source {
            Some(source) => ctx
                .feature_curve(source)?
                .iter()
                .map(|piece| piece.curve.clone())
                .collect(),
            None => self.curves.iter().map(FixedCurve::curve).collect(),
        };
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
