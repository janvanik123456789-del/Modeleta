// SPDX-License-Identifier: MIT
//! Curve Sweep: the classic Swept Surface with an explicit profile. The curve of
//! one feature (the profile) is carried along the curve of another (the
//! guide) into a new surface body. How it turns on the way follows the
//! reference: a surface body, a direction, or nothing (the least rotation).
//! Faces `<feature>:side(c1)`, ... one per piece of the profile.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::surface_sweeps;
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References};
use crate::ids::{BodyUid, FeatureUid};
use crate::kernel::Kernel;
use crate::parameters::ParamId;
use crate::sweeps::{CurveSweepReference, PathCurve};
use mitcad_vec3::{cross, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CurveSweepDef<P = ParamId> {
    /// The feature whose curve is swept.
    pub profile: FeatureUid,
    /// The feature whose curve it is carried along.
    pub guide: FeatureUid,
    /// The reference surface.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub surface: Option<BodyUid>,
    /// The reference direction: a line (along it) or a plane (its normal).
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub direction: Option<GeomRef>,
    /// The definition holds no values.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> CurveSweepDef<P> {
    pub const TYPE: &'static str = "curve_sweep";
    pub const BASE_NAME: &'static str = "Sweep";

    // Written by hand: there is no value to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CurveSweepDef<Q>, E> {
        Ok(CurveSweepDef {
            profile: self.profile,
            guide: self.guide,
            surface: self.surface,
            direction: self.direction.clone(),
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for CurveSweepDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.features.insert(self.profile);
        references.features.insert(self.guide);
        if let Some(surface) = self.surface {
            references.body(surface);
        }
        if let Some(direction) = &self.direction {
            direction.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        for (what, uid) in [("profile", self.profile), ("guide", self.guide)] {
            let entry = ctx.feature(uid)?;
            if !entry.def.makes_curve() {
                return Err(format!(
                    "the {what} {} ({uid}) makes no curve: name a line, a polyline, a spline or \
                     another curve",
                    entry.name
                ));
            }
        }
        if self.profile == self.guide {
            return Err("the profile and the guide are the same curve".to_owned());
        }
        match (self.surface, &self.direction) {
            (Some(_), Some(_)) => Err("a sweep takes a surface or a direction, not both".to_owned()),
            (Some(surface), None) => ctx.body(surface),
            (None, Some(direction)) => direction
                .check(ctx, Want::Line)
                .or_else(|_| direction.check(ctx, Want::Plane)),
            (None, None) => Ok(()),
        }
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for CurveSweepDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let profile: Vec<PathCurve> = ctx
            .feature_curve(self.profile)?
            .iter()
            .enumerate()
            .map(|(i, piece)| PathCurve {
                name: format!("c{}", i + 1),
                curve: piece.curve.clone(),
            })
            .collect();
        let guide: Vec<PathCurve> = ctx.feature_curve(self.guide)?.to_vec();
        let direction = match &self.direction {
            None => None,
            Some(reference) => {
                let direction = match ctx.axis(reference) {
                    Ok(axis) => axis.direction,
                    Err(_) => {
                        let plane = ctx.plane(reference)?;
                        cross(plane.x_axis, plane.y_axis)
                    }
                };
                Some(unit(direction).ok_or("the reference has no direction")?)
            }
        };
        let surface = match self.surface {
            Some(body) => Some(ctx.body(body)?),
            None => None,
        };
        let reference = match (&surface, direction) {
            (Some(shape), _) => CurveSweepReference::Surface(shape),
            (None, Some(direction)) => CurveSweepReference::Direction(direction),
            (None, None) => CurveSweepReference::Least,
        };
        let sheet = ctx
            .kernel
            .curve_sweep_sheet(ctx.uid, &profile, &guide, reference)
            .map_err(|e| e.to_string())?;
        surface_sweeps::output(ctx, vec![sheet])
    }
}
