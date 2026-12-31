// SPDX-License-Identifier: MIT
//! Trim: two surfaces, or two curves, cut by each other; of each the chosen
//! side stays and the two parts are joined into one. Each is cut by the whole
//! of the other, not by what is left of it, so the order does not matter. A
//! surface too narrow to cut the other apart is continued past its boundary
//! for the cut only.
//! `trim` gives a new surface body, `trim_curve` the feature's own curve
//! (`F7:curve1`, ...); the sources are left as they are.

use serde::{Deserialize, Serialize};

use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
    is_false,
};
use crate::exchange::BodyKind;
use crate::ids::{BodyUid, FeatureUid};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::surface_modelling::{ExtendMode, OpeningEdges};
use crate::sweeps::{PathCurve, SplitCut, SplitElement, SplitKnife};

/// The join's options as Join has them by default: merge below 0.001 mm,
/// one manifold piece, tangency not asked for.
const JOIN: [f64; 6] = [0.001, 1.0, 1.0, 0.0, 0.008_726_646, 0.0];

macro_rules! trim_def {
    ($name:ident, $id:ty, $kind:literal, $doc:literal) => {
        #[doc = $doc]
        #[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
        #[serde(deny_unknown_fields)]
        pub struct $name<P = ParamId> {
            pub first: $id,
            pub second: $id,
            /// The other side of the first element stays.
            #[serde(default, skip_serializing_if = "is_false")]
            pub first_other: bool,
            #[serde(default, skip_serializing_if = "is_false")]
            pub second_other: bool,
            /// The definition holds no values.
            #[serde(skip)]
            pub values: std::marker::PhantomData<P>,
        }

        impl<P> $name<P> {
            pub const TYPE: &'static str = $kind;
            pub const BASE_NAME: &'static str = "Trim";

            // Written by hand: there is no value to map.
            pub fn map_params<Q, E>(
                &self,
                _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
            ) -> Result<$name<Q>, E> {
                Ok($name {
                    first: self.first,
                    second: self.second,
                    first_other: self.first_other,
                    second_other: self.second_other,
                    values: std::marker::PhantomData,
                })
            }
        }
    };
}

trim_def!(TrimDef, BodyUid, "trim", "Trim of two surfaces.");
trim_def!(TrimCurveDef, FeatureUid, "trim_curve", "Trim of two curves.");

impl FeatureInfo for TrimDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.body(self.first);
        references.body(self.second);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.first == self.second {
            return Err("an element cannot trim itself".to_owned());
        }
        ctx.body(self.first)?;
        ctx.body(self.second)
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl FeatureInfo for TrimCurveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.features.insert(self.first);
        references.features.insert(self.second);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.first == self.second {
            return Err("an element cannot trim itself".to_owned());
        }
        for uid in [self.first, self.second] {
            let entry = ctx.feature(uid)?;
            if !entry.def.makes_curve() {
                return Err(format!("{} ({uid}) makes no curve", entry.name));
            }
        }
        Ok(())
    }
}

/// How far a knife that does not reach is continued, as parts of the size of
/// the two elements: the least that works is taken, since a curved surface
/// continued far may turn back.
const REACH: [f64; 5] = [0.1, 0.2, 0.35, 0.6, 1.0];

/// The diagonal of the box about both shapes.
fn size_of<K: Kernel>(ctx: &mut EvalContext<'_, K>, shapes: [&K::Shape; 2]) -> f64 {
    let mut low = [f64::MAX; 3];
    let mut high = [f64::MIN; 3];
    for shape in shapes {
        if let Ok(Some(bounds)) = ctx.kernel.enclosing_box(shape) {
            for i in 0..3 {
                low[i] = low[i].min(bounds.min[i]);
                high[i] = high[i].max(bounds.max[i]);
            }
        }
    }
    (0..3)
        .map(|i| (high[i] - low[i]).max(0.0).powi(2))
        .sum::<f64>()
        .sqrt()
}

/// The element cut by the other; when that one does not cut it apart, by the
/// other continued past all its edges. The refusal is the first one.
fn cut_by<K: Kernel>(
    ctx: &mut EvalContext<'_, K>,
    element: &K::Shape,
    knife: &K::Shape,
    other: bool,
) -> Result<K::Shape, String> {
    let split = |ctx: &mut EvalContext<'_, K>, knife: &K::Shape| {
        let cuts = [SplitCut {
            knife: SplitKnife::Faces(knife),
            other,
        }];
        ctx.kernel
            .split_element(ctx.uid, SplitElement::Shape(element), &cuts, false)
            .map_err(|e| e.to_string())
    };
    let refused = match split(ctx, knife) {
        Ok(part) => return Ok(part),
        Err(error) if error.contains("does not cut the element apart") => error,
        Err(error) => return Err(error),
    };
    let size = size_of(ctx, [element, knife]);
    // Free edges have no names of their own: every open boundary of the knife.
    let loops = ctx
        .kernel
        .open_boundaries(knife)
        .map_err(|e| e.to_string())?
        .len();
    let openings: Vec<OpeningEdges> = (0..loops)
        .map(|index| OpeningEdges {
            index,
            faces: &[],
            at: &[],
        })
        .collect();
    // The surface's own shape first; straight on where that runs away.
    for part in REACH {
        for mode in [ExtendMode::Natural, ExtendMode::Tangent] {
            let Ok(longer) = ctx
                .kernel
                .extend_surface(knife, &[], &openings, part * size, mode)
            else {
                continue;
            };
            if let Ok(result) = split(ctx, &longer) {
                return Ok(result);
            }
        }
    }
    Err(refused)
}

impl<K: Kernel> Evaluate<K> for TrimDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let first = ctx.body(self.first)?;
        let second = ctx.body(self.second)?;
        for shape in [&first, &second] {
            if matches!(ctx.kernel.body_kind(shape), Ok(BodyKind::Solid)) {
                return Err("trim takes surfaces, not solids".to_owned());
            }
        }
        let mut parts = Vec::with_capacity(2);
        for (element, knife, other) in [
            (&first, &second, self.first_other),
            (&second, &first, self.second_other),
        ] {
            parts.push(cut_by(ctx, element, knife, other)?);
        }
        let joined: Vec<(&K::Shape, String)> = parts.iter().map(|p| (p, String::new())).collect();
        let result = ctx
            .kernel
            .join_faces(ctx.uid, &joined, &JOIN)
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

impl<K: Kernel> Evaluate<K> for TrimCurveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let first: Vec<PathCurve> = ctx.feature_curve(self.first)?.to_vec();
        let second: Vec<PathCurve> = ctx.feature_curve(self.second)?.to_vec();
        let mut kept: Vec<PathCurve> = Vec::new();
        for (element, knife, other) in [
            (&first, &second, self.first_other),
            (&second, &first, self.second_other),
        ] {
            let cuts: [SplitCut<'_, K::Shape>; 1] = [SplitCut {
                knife: SplitKnife::Curve(knife),
                other,
            }];
            let part = ctx
                .kernel
                .split_element(ctx.uid, SplitElement::Curve(element), &cuts, false)
                .map_err(|e| e.to_string())?;
            let pieces: Vec<Curve3> = ctx.kernel.all_curves(&part).map_err(|e| e.to_string())?;
            kept.extend(pieces.into_iter().map(|curve| PathCurve {
                name: String::new(),
                curve,
            }));
        }
        let result = ctx
            .kernel
            .join_curves(ctx.uid, &kept, &JOIN)
            .map_err(|e| e.to_string())?;
        let pieces: Vec<Curve3> = ctx.kernel.all_curves(&result).map_err(|e| e.to_string())?;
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
