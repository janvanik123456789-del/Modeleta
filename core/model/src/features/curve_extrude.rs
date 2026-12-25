// SPDX-License-Identifier: MIT
//! Curve Extrude: a surface swept straight from the curve of a feature (a
//! Line, a Helix Curve, an Intersection Curve) along a direction, as a new
//! surface body. Unlike a surface Extrude it needs no sketch: the curve may
//! lie anywhere in space, so the direction is always given. Faces
//! `<feature>:side(c1)`, ... one per piece of the curve.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::surface_sweeps;
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::ids::FeatureUid;
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::profile::SketchFrame;
use crate::sweeps::PathCurve;
use crate::{ExtrudeFeatureSpec, ExtrudeSide, ExtrudeStart, SideEnd};
use mitcad_vec3::{cross, dot, scale, sub, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CurveExtrudeDef<P = ParamId> {
    /// The feature whose curve is swept.
    pub curve: FeatureUid,
    /// A line (an axis, a straight edge, a sketch line, a fixed axis): along
    /// it; a plane or a planar face: along its normal.
    pub direction: GeomRef,
    /// How far along the direction (mm, not negative).
    pub distance: P,
    /// How far against it (mm, not negative). None: 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub distance2: Option<P>,
    /// `distance` on both sides of the curve; no `distance2` then.
    #[serde(default, skip_serializing_if = "is_false")]
    pub symmetric: bool,
    /// Turns the direction round.
    #[serde(default, skip_serializing_if = "is_false")]
    pub flip: bool,
    /// The draft: how the wall of the first side leans from the direction,
    /// positive outwards. None: 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub draft_angle: Option<P>,
    /// The second side's own draft; not with `draft_through`.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub draft2_angle: Option<P>,
    /// The second side carries the first side's wall straight on through the
    /// profile.
    #[serde(default, skip_serializing_if = "is_false")]
    pub draft_through: bool,
}

impl<P> CurveExtrudeDef<P> {
    pub const TYPE: &'static str = "curve_extrude";
    pub const BASE_NAME: &'static str = "CurveExtrude";

    // Written by hand: the optional value maps when it is there.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CurveExtrudeDef<Q>, E> {
        Ok(CurveExtrudeDef {
            curve: self.curve,
            direction: self.direction.clone(),
            distance: f("distance", &self.distance)?,
            distance2: self
                .distance2
                .as_ref()
                .map(|v| f("distance2", v))
                .transpose()?,
            symmetric: self.symmetric,
            flip: self.flip,
            draft_angle: self
                .draft_angle
                .as_ref()
                .map(|v| f("draft_angle", v))
                .transpose()?,
            draft2_angle: self
                .draft2_angle
                .as_ref()
                .map(|v| f("draft2_angle", v))
                .transpose()?,
            draft_through: self.draft_through,
        })
    }
}

/// The distances of the two sides: neither negative, together more than 0.
fn sides(distance: f64, distance2: Option<f64>, symmetric: bool) -> Result<(f64, f64), String> {
    let other = if symmetric {
        distance
    } else {
        distance2.unwrap_or(0.0)
    };
    if !(distance >= 0.0 && other >= 0.0 && distance + other > 0.0)
        || !(distance + other).is_finite()
    {
        return Err(format!(
            "the extrusion's distances must not be negative and add up to more than zero, got \
             {distance} and {other}"
        ));
    }
    Ok((distance, other))
}

/// Whether `v` runs along the unit `direction`, either way.
fn along(v: [f64; 3], direction: [f64; 3]) -> bool {
    unit(v).is_none_or(|v| dot(v, direction).abs() > 1.0 - 1e-12)
}

impl FeatureInfo for CurveExtrudeDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.features.insert(self.curve);
        self.direction.add_to(&mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let entry = ctx.feature(self.curve)?;
        if !entry.def.makes_curve() {
            return Err(format!(
                "{} ({}) makes no curve: name a line, a helix curve or an intersection curve",
                entry.name, self.curve
            ));
        }
        if self.draft_through && self.draft2_angle.is_some() {
            return Err("a draft carried through takes no second angle".to_owned());
        }
        if self.symmetric && self.distance2.is_some() {
            return Err("a symmetric extrusion takes no second distance".to_owned());
        }
        self.direction
            .check(ctx, Want::Line)
            .or_else(|_| self.direction.check(ctx, Want::Plane))
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        sides(
            value(self.distance),
            self.distance2.map(value),
            self.symmetric,
        )
        .map(|_| ())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for CurveExtrudeDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let distance = ctx.param(self.distance)?;
        let distance2 = match self.distance2 {
            Some(id) => Some(ctx.param(id)?),
            None => None,
        };
        let (one, two) = sides(distance, distance2, self.symmetric)?;
        let draft = match self.draft_angle {
            Some(id) => ctx.param(id)?,
            None => 0.0,
        };
        let draft2 = if self.draft_through {
            -draft
        } else {
            match self.draft2_angle {
                Some(id) => ctx.param(id)?,
                None => 0.0,
            }
        };
        let direction = match ctx.axis(&self.direction) {
            Ok(axis) => axis.direction,
            Err(_) => {
                let plane = ctx.plane(&self.direction)?;
                cross(plane.x_axis, plane.y_axis)
            }
        };
        let direction = unit(direction).ok_or("the extrusion has no direction")?;
        let direction = if self.flip {
            scale(direction, -1.0)
        } else {
            direction
        };
        // The pieces under a sketch curve's names: they name the faces.
        let chain: Vec<PathCurve> = ctx
            .feature_curve(self.curve)?
            .iter()
            .enumerate()
            .map(|(i, piece)| PathCurve {
                name: format!("c{}", i + 1),
                curve: piece.curve.clone(),
            })
            .collect();
        // Straight pieces along the direction sweep no area.
        if chain.iter().all(|piece| match piece.curve {
            Curve3::Line { start, end } => along(sub(end, start), direction),
            _ => false,
        }) {
            return Err(
                "the line runs along the extrusion direction, so the surface would have no area:                  pick another direction"
                    .to_owned(),
            );
        }
        let side = |distance: f64, taper: f64| ExtrudeSide {
            end: SideEnd::Distance(distance),
            taper,
            thin: None, walls: Default::default() };
        let spec = ExtrudeFeatureSpec {
            feature: ctx.uid,
            // Only the start's offset reads the frame, and there is none.
            frame: SketchFrame::XY,
            regions: &[],
            direction,
            start: ExtrudeStart::Offset(0.0),
            side1: side(one, draft),
            side2: (two > 0.0).then(|| side(two, draft2)),
        };
        let sheet = ctx
            .kernel
            .extrude_sheet(&spec, &[chain])
            .map_err(|e| e.to_string())?;
        surface_sweeps::output(ctx, vec![sheet])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn symmetric_takes_the_distance_both_ways() {
        assert_eq!(sides(5.0, None, true).unwrap(), (5.0, 5.0));
        assert_eq!(sides(0.0, Some(3.0), false).unwrap(), (0.0, 3.0));
        assert!(sides(0.0, None, false).is_err());
        assert!(sides(-1.0, Some(3.0), false).is_err());
    }
}
