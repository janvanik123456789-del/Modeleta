// SPDX-License-Identifier: MIT
//! Spiral: the classic Spiral Curve Definition (CADCAT), a flat curve whose
//! radius changes evenly with the angle (an Archimedean spiral) about a
//! centre on a support plane. The result is a curve
//! ([`FeatureOutput::curve`], `{"feature": "F7"}`) of one piece,
//! `F7:curve1`.
//!
//! Two of the revolutions, the pitch (the change of radius per turn) and the
//! end radius are given: the classic Angle & Radius, Angle & Pitch and Radius &
//! Pitch. The geometry comes from [`Kernel::helix_curve`] with no rise.
//!
//! Where it begins can be moved: the centre by an offset along the support's
//! two directions, the first point by the start radius and the start angle.
//!
//! On a surface it is wound along it: the support's normal through the
//! centre is the axis, and in every half plane through the axis the point
//! lies the radius along the surface from where the axis meets it, so the
//! turns stand a pitch apart measured on the surface.

use std::marker::PhantomData;

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::DatumPlane;
use crate::ids::BodyUid;
use crate::kernel::{HelixCurveSpec, Kernel, SectionPart};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use crate::topo::FaceName;
use mitcad_vec3::{add, cross, dot, scale, sub, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SpiralSurface {
    pub body: BodyUid,
    /// Those faces of it; none: all of it.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub faces: Vec<FaceName>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SpiralCurveDef<P = ParamId> {
    /// The plane it lies parallel to (a plane or a flat face).
    pub support: GeomRef,
    /// Its centre; a point off the support keeps its own height. None: the
    /// model's origin taken onto the support.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub center: Option<GeomRef>,
    /// The centre moved along the support's first and second direction.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub offset_x: Option<P>,
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub offset_y: Option<P>,
    /// The angle it starts at, from the reference, the way it turns.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start_angle: Option<P>,
    /// Where the angle is 0, seen on the support; none: the support's usual
    /// first direction.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub reference: Option<GeomRef>,
    /// The surface it is wound on; none: flat.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub surface: Option<SpiralSurface>,
    /// The radius it starts with; none: 0, the centre.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start_radius: Option<P>,
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub end_radius: Option<P>,
    /// The turns (need not be whole).
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub revolutions: Option<P>,
    /// The change of the radius per turn.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub pitch: Option<P>,
    /// Clockwise seen against the support's normal.
    #[serde(default, skip_serializing_if = "is_false")]
    pub clockwise: bool,
    #[serde(skip)]
    pub values: PhantomData<P>,
}

impl<P> SpiralCurveDef<P> {
    pub const TYPE: &'static str = "spiral_curve";
    pub const BASE_NAME: &'static str = "Spiral";

    // Written by hand: the optional values map when they are there.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<SpiralCurveDef<Q>, E> {
        Ok(SpiralCurveDef {
            support: self.support.clone(),
            center: self.center.clone(),
            offset_x: self
                .offset_x
                .as_ref()
                .map(|v| f("offset_x", v))
                .transpose()?,
            offset_y: self
                .offset_y
                .as_ref()
                .map(|v| f("offset_y", v))
                .transpose()?,
            start_angle: self
                .start_angle
                .as_ref()
                .map(|v| f("start_angle", v))
                .transpose()?,
            reference: self.reference.clone(),
            surface: self.surface.clone(),
            start_radius: self
                .start_radius
                .as_ref()
                .map(|v| f("start_radius", v))
                .transpose()?,
            end_radius: self
                .end_radius
                .as_ref()
                .map(|v| f("end_radius", v))
                .transpose()?,
            revolutions: self
                .revolutions
                .as_ref()
                .map(|v| f("revolutions", v))
                .transpose()?,
            pitch: self.pitch.as_ref().map(|v| f("pitch", v)).transpose()?,
            clockwise: self.clockwise,
            values: PhantomData,
        })
    }
}

fn positive(value: f64, what: &str) -> Result<f64, String> {
    if value > 0.0 && value.is_finite() {
        Ok(value)
    } else {
        Err(format!(
            "the spiral's {what} must be greater than zero, got {value}"
        ))
    }
}

fn radius(value: f64, what: &str) -> Result<f64, String> {
    if value >= 0.0 && value.is_finite() {
        Ok(value)
    } else {
        Err(format!("the spiral's {what} must not be negative, got {value}"))
    }
}

impl FeatureInfo for SpiralCurveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        self.support.add_to(&mut references);
        if let Some(center) = &self.center {
            center.add_to(&mut references);
        }
        if let Some(reference) = &self.reference {
            reference.add_to(&mut references);
        }
        if let Some(surface) = &self.surface {
            references.body(surface.body);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        self.support
            .check(ctx, Want::Face)
            .or_else(|_| self.support.check(ctx, Want::Plane))?;
        if let Some(center) = &self.center {
            center.check(ctx, Want::Point)?;
        }
        if let Some(reference) = &self.reference {
            reference.check(ctx, Want::Axis)?;
        }
        if let Some(surface) = &self.surface {
            ctx.body(surface.body)?;
        }
        let given = [self.end_radius, self.revolutions, self.pitch]
            .iter()
            .filter(|v| v.is_some())
            .count();
        if given != 2 {
            return Err("a spiral takes two of end radius, revolutions and pitch".to_owned());
        }
        Ok(())
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        if let Some(v) = self.start_radius {
            radius(value(v), "start radius")?;
        }
        if let Some(v) = self.end_radius {
            radius(value(v), "end radius")?;
        }
        if let Some(v) = self.revolutions {
            positive(value(v), "revolutions")?;
        }
        if let Some(v) = self.pitch {
            positive(value(v), "pitch")?;
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for SpiralCurveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let start = match self.start_radius {
            Some(v) => radius(ctx.param(v)?, "start radius")?,
            None => 0.0,
        };
        let end = match self.end_radius {
            Some(v) => Some(radius(ctx.param(v)?, "end radius")?),
            None => None,
        };
        let revolutions = match self.revolutions {
            Some(v) => Some(positive(ctx.param(v)?, "revolutions")?),
            None => None,
        };
        let pitch = match self.pitch {
            Some(v) => Some(positive(ctx.param(v)?, "pitch")?),
            None => None,
        };
        // The turns and how far the radius moves in each (inward: negative).
        let (revolutions, growth) = match (end, revolutions, pitch) {
            (Some(end), Some(n), None) => (n, (end - start) / n),
            (Some(end), None, Some(p)) => ((end - start).abs() / p, p * (end - start).signum()),
            (None, Some(n), Some(p)) => (n, p),
            _ => return Err("a spiral takes two of end radius, revolutions and pitch".to_owned()),
        };
        if growth.abs() * revolutions <= 1e-6 {
            return Err("the spiral's radius does not change: that is a circle".to_owned());
        }
        let mut value = |id: Option<ParamId>, what: &str| match id {
            Some(id) => {
                let v = ctx.param(id)?;
                if v.is_finite() {
                    Ok(v)
                } else {
                    Err(format!("the spiral's {what} must be a finite number, got {v}"))
                }
            }
            None => Ok::<f64, String>(0.0),
        };
        let offset = [
            value(self.offset_x, "offset")?,
            value(self.offset_y, "offset")?,
        ];
        let start_angle = value(self.start_angle, "start angle")?;
        let center = match &self.center {
            Some(center) => ctx.point(center)?,
            None => [0.0, 0.0, 0.0],
        };
        let touch = ctx.face_point(&self.support, center)?;
        let normal = unit(touch.normal).ok_or("the support has no normal")?;
        // (No centre: the origin dropped onto the support.)
        let center = match &self.center {
            Some(_) => center,
            None => scale(normal, dot(touch.point, normal)),
        };
        let plane = DatumPlane::from_normal(center, normal, None);
        let second = cross(normal, plane.x_axis);
        let center = add(
            center,
            add(scale(plane.x_axis, offset[0]), scale(second, offset[1])),
        );
        let x_axis = match &self.reference {
            Some(reference) => {
                let along = ctx.axis(reference)?.direction;
                unit(sub(along, scale(normal, dot(along, normal))))
                    .ok_or("the spiral's reference direction stands on its support")?
            }
            None => plane.x_axis,
        };
        // The start turned the way the spiral runs.
        let turn = if self.clockwise { -start_angle } else { start_angle };
        let x_axis = add(
            scale(x_axis, turn.cos()),
            scale(cross(normal, x_axis), turn.sin()),
        );
        let spec = HelixCurveSpec {
            origin: center,
            direction: normal,
            x_axis,
            radius: start,
            pitch: 0.0,
            revolutions,
            left_handed: self.clockwise,
            growth,
        };
        let pieces = match &self.surface {
            Some(surface) => {
                let shape = ctx.body(surface.body)?;
                ctx.kernel.spiral_on_surface(
                    &spec,
                    &[SectionPart {
                        shape: &shape,
                        faces: &surface.faces,
                    }],
                )
            }
            None => ctx.kernel.helix_curve(&spec),
        }
        .map_err(|e| format!("spiral: {e}"))?;
        if pieces.is_empty() {
            return Err("the spiral could not be made".to_owned());
        }
        let uid = ctx.uid;
        let curve = pieces
            .into_iter()
            .enumerate()
            .map(|(i, curve)| PathCurve {
                name: format!("{uid}:curve{}", i + 1),
                curve,
            })
            .collect();
        Ok(FeatureOutput {
            curve: Some(curve),
            ..FeatureOutput::default()
        })
    }
}
