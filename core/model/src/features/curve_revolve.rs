// SPDX-License-Identifier: MIT
//! Curve Revolve: a surface turned from the curve of a feature (a Line, a
//! Spline, a Circle, a Polyline) about an axis, as a new surface body: the classic
//! Revolve for a profile that is no sketch. Faces `<feature>:side(c1)`, ...
//! one per piece of the curve.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::surface_sweeps;
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References};
use crate::ids::FeatureUid;
use crate::kernel::{Axis, Kernel, RevolveSpec};
use crate::parameters::ParamId;
use crate::profile::SketchFrame;
use crate::sweeps::PathCurve;

const FULL_TURN: f64 = std::f64::consts::TAU;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CurveRevolveDef<P = ParamId> {
    /// The feature whose curve is turned.
    pub curve: FeatureUid,
    /// The axis: an axis, a line, a straight edge, a sketch line or a fixed axis.
    pub axis: GeomRef,
    /// The turn the positive way about the axis (radians, not negative).
    pub angle1: P,
    /// The turn the other way. None: 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub angle2: Option<P>,
}

impl<P> CurveRevolveDef<P> {
    pub const TYPE: &'static str = "curve_revolve";
    pub const BASE_NAME: &'static str = "Revolve";

    // Written by hand: the optional value maps when it is there.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CurveRevolveDef<Q>, E> {
        Ok(CurveRevolveDef {
            curve: self.curve,
            axis: self.axis.clone(),
            angle1: f("angle1", &self.angle1)?,
            angle2: self.angle2.as_ref().map(|v| f("angle2", v)).transpose()?,
        })
    }
}

/// The two turns: neither negative, together more than 0 and at most a full turn.
fn turns(angle1: f64, angle2: Option<f64>) -> Result<(f64, f64), String> {
    let other = angle2.unwrap_or(0.0);
    let total = angle1 + other;
    if !(angle1 >= 0.0 && other >= 0.0 && total > 0.0 && total <= FULL_TURN + 1.0e-9) {
        return Err(format!(
            "the revolution's angles must not be negative and add up to more than zero and at \
             most 360 degrees, got {:.3} and {:.3} degrees",
            angle1.to_degrees(),
            other.to_degrees()
        ));
    }
    Ok((angle1, other))
}

impl FeatureInfo for CurveRevolveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.features.insert(self.curve);
        self.axis.add_to(&mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let entry = ctx.feature(self.curve)?;
        if !entry.def.makes_curve() {
            return Err(format!(
                "{} ({}) makes no curve: name a line, a spline, a circle or a polyline",
                entry.name, self.curve
            ));
        }
        self.axis.check(ctx, Want::Line)
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        turns(value(self.angle1), self.angle2.map(value)).map(|_| ())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for CurveRevolveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let angle1 = ctx.param(self.angle1)?;
        let angle2 = match self.angle2 {
            Some(id) => Some(ctx.param(id)?),
            None => None,
        };
        let (one, two) = turns(angle1, angle2)?;
        let datum = ctx.axis(&self.axis)?;
        let axis = Axis {
            origin: datum.origin,
            direction: datum.direction,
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
        let spec = RevolveSpec {
            feature: ctx.uid,
            // The curve lies in space already: no sketch frame places it.
            frame: SketchFrame::XY,
            regions: &[],
            axis,
            angle1: one,
            angle2: (two > 0.0).then_some(two),
            target: None,
        };
        let sheet = ctx
            .kernel
            .revolve_sheet(&spec, &[chain])
            .map_err(|e| e.to_string())?;
        surface_sweeps::output(ctx, vec![sheet])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_turns_add_up_to_at_most_a_full_one() {
        assert_eq!(turns(FULL_TURN, None).unwrap(), (FULL_TURN, 0.0));
        assert!(turns(1.0, Some(1.0)).is_ok());
        assert!(turns(0.0, None).is_err());
        assert!(turns(FULL_TURN, Some(0.1)).is_err());
        assert!(turns(-1.0, Some(2.0)).is_err());
    }
}
