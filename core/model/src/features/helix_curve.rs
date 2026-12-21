// SPDX-License-Identifier: MIT
//! Helix Curve (mitcad#1777): a helical 3D curve about an axis, a path for
//! the features after it as an Intersection Curve's curve is
//! ([`FeatureOutput::curve`], `{"feature": "F5"}`; its pieces named
//! `F5:curve1`, ...). The axis is an origin or construction axis, a straight
//! or circular edge, a sketch line or a cylindrical or conical face; on such
//! a face the curve starts where the face starts along the axis (the way
//! it rises), and without a radius of its own takes the face's, so that it
//! lies on the face; on a cone it then also moves out or in as the cone
//! widens or narrows. A growth makes it a conical helix about any axis.
//!
//! A helix that keeps its radius is exact ([`Curve3::Helix`]); one that
//! grows comes from the geometry kernel ([`Kernel::helix_curve`]), a curve
//! on the cone its turns lie on.
//!
//! CADCAT, the classic Helix Curve Definition: a starting point gives the radius,
//! the place along the axis and the zero of the start angle; two of pitch,
//! revolutions and height give the third; a taper angle opens (positive) or
//! closes (negative) the helix. A closing helix goes on through the axis and
//! opens again on the other side, an hourglass, as the classic one does.
//!
//! CADCAT, closing end radii: at either end an arc may carry the curve on,
//! tangent to it, in the plane of that tangent and the square from the end
//! to the axis, bending towards the axis; its radius and its chord give it.

use std::marker::PhantomData;

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Resolver, Want};
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::{SurfaceGeometry, Vec3};
use crate::kernel::{Curve3, HelixCurveSpec, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use crate::topo::TopoName;
use mitcad_vec3::{add, cross, dot, scale, sub, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct HelixCurveDef<P = ParamId> {
    /// What it turns about: an origin or construction axis, a straight or
    /// circular edge, a sketch line, circle or arc, a cylindrical or conical
    /// face (its axis), or a fixed axis.
    pub axis: GeomRef,
    /// A point the helix starts at: its distance from the axis is the
    /// radius, its place along the axis where the helix starts and its
    /// direction from the axis where the start angle is 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start_point: Option<GeomRef>,
    /// The distance from the axis where it starts; none: the picked face's
    /// there (a cylindrical or conical face), or the starting point's.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub radius: Option<P>,
    /// The rise per turn along the axis. Two of this, the revolutions and
    /// the height are given.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub pitch: Option<P>,
    /// The turns (need not be whole).
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub revolutions: Option<P>,
    /// The whole rise along the axis.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub height: Option<P>,
    /// Turns left-handed about the way it rises instead of right-handed.
    #[serde(default, skip_serializing_if = "is_false")]
    pub left_handed: bool,
    /// Rises against the axis direction.
    #[serde(default, skip_serializing_if = "is_false")]
    pub flip: bool,
    /// Where it starts round the axis (an angle, right-handed about the way
    /// it rises), from the model X axis seen along the axis (Y where the
    /// axis lies along X); none: 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start_angle: Option<P>,
    /// How far it moves out from the axis per turn (a conical helix);
    /// negative narrows it. None: 0, or on a conical face whose radius it
    /// takes, the cone's.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub growth: Option<P>,
    /// The half angle of the cone it turns on, positive opening, negative
    /// closing, in place of a growth.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub taper_angle: Option<P>,
    /// The arc before the helix' start: its radius.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start_radius: Option<P>,
    /// The straight distance between that arc's ends.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start_chord: Option<P>,
    /// The arc after the helix' end: its radius.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub end_radius: Option<P>,
    /// The straight distance between that arc's ends.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub end_chord: Option<P>,
    #[serde(skip)]
    pub values: PhantomData<P>,
}

impl<P> HelixCurveDef<P> {
    pub const TYPE: &'static str = "helix_curve";
    pub const BASE_NAME: &'static str = "HelixCurve";

    // Written by hand: the optional values map when they are there.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<HelixCurveDef<Q>, E> {
        Ok(HelixCurveDef {
            axis: self.axis.clone(),
            start_point: self.start_point.clone(),
            radius: self.radius.as_ref().map(|r| f("radius", r)).transpose()?,
            pitch: self.pitch.as_ref().map(|v| f("pitch", v)).transpose()?,
            revolutions: self
                .revolutions
                .as_ref()
                .map(|v| f("revolutions", v))
                .transpose()?,
            height: self.height.as_ref().map(|v| f("height", v)).transpose()?,
            left_handed: self.left_handed,
            flip: self.flip,
            start_angle: self
                .start_angle
                .as_ref()
                .map(|a| f("start_angle", a))
                .transpose()?,
            growth: self.growth.as_ref().map(|g| f("growth", g)).transpose()?,
            taper_angle: self
                .taper_angle
                .as_ref()
                .map(|a| f("taper_angle", a))
                .transpose()?,
            start_radius: self
                .start_radius
                .as_ref()
                .map(|v| f("start_radius", v))
                .transpose()?,
            start_chord: self
                .start_chord
                .as_ref()
                .map(|v| f("start_chord", v))
                .transpose()?,
            end_radius: self
                .end_radius
                .as_ref()
                .map(|v| f("end_radius", v))
                .transpose()?,
            end_chord: self
                .end_chord
                .as_ref()
                .map(|v| f("end_chord", v))
                .transpose()?,
            values: PhantomData,
        })
    }
}

fn positive(value: f64, what: &str) -> Result<f64, String> {
    if value > 0.0 && value.is_finite() {
        Ok(value)
    } else {
        Err(format!(
            "the helix curve's {what} must be greater than zero, got {value}"
        ))
    }
}

fn finite(value: f64, what: &str) -> Result<f64, String> {
    if value.is_finite() {
        Ok(value)
    } else {
        Err(format!(
            "the helix curve's {what} must be a finite number, got {value}"
        ))
    }
}

impl FeatureInfo for HelixCurveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        self.axis.add_to(&mut references);
        if let Some(point) = &self.start_point {
            point.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        self.axis.check(ctx, Want::Axis)?;
        if let Some(point) = &self.start_point {
            point.check(ctx, Want::Point)?;
            if self.radius.is_some() {
                return Err("a helix curve through a starting point takes its radius".to_owned());
            }
        }
        let given = [self.pitch, self.revolutions, self.height]
            .iter()
            .filter(|v| v.is_some())
            .count();
        if given != 2 {
            return Err("a helix curve takes two of pitch, revolutions and height".to_owned());
        }
        if self.growth.is_some() && self.taper_angle.is_some() {
            return Err("a helix curve takes a growth or a taper angle, not both".to_owned());
        }
        if self.start_radius.is_some() != self.start_chord.is_some()
            || self.end_radius.is_some() != self.end_chord.is_some()
        {
            return Err("a helix curve's end arc takes a radius and a chord".to_owned());
        }
        Ok(())
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        if let Some(v) = self.pitch {
            positive(value(v), "pitch")?;
        }
        if let Some(v) = self.revolutions {
            positive(value(v), "revolutions")?;
        }
        if let Some(v) = self.height {
            positive(value(v), "height")?;
        }
        // (Its range is checked when evaluated: here it is not in radians.)
        if let Some(a) = self.taper_angle {
            finite(value(a), "taper angle")?;
        }
        if let Some(r) = self.radius {
            positive(value(r), "radius")?;
        }
        if let Some(a) = self.start_angle {
            finite(value(a), "start angle")?;
        }
        if let Some(g) = self.growth {
            finite(value(g), "growth")?;
        }
        for (radius, chord) in [
            (self.start_radius, self.start_chord),
            (self.end_radius, self.end_chord),
        ] {
            if let (Some(radius), Some(chord)) = (radius, chord) {
                arc_angle(value(radius), value(chord))?;
            }
        }
        Ok(())
    }
}

/// A taper angle (radians) short of a right angle either way.
fn taper(angle: f64) -> Result<f64, String> {
    if angle.is_finite() && angle.abs() < std::f64::consts::FRAC_PI_2 - 1e-6 {
        Ok(angle)
    } else {
        Err("the helix curve's taper angle must be between -90 and 90 degrees".to_owned())
    }
}

/// Where the helix turns: its axis' start and the way it rises, and the
/// round face it was picked on (a cylinder or a cone, its axis as the
/// kernel gives it).
struct Placement {
    start: Vec3,
    direction: Vec3,
    face: Option<SurfaceGeometry>,
}

impl HelixCurveDef {
    /// The axis, the start along it and the round face, if one was picked.
    fn placement<K: Kernel>(&self, ctx: &mut EvalContext<'_, K>) -> Result<Placement, String> {
        let sign = if self.flip { -1.0 } else { 1.0 };
        if let GeomRef::Face { body, face } = &self.axis {
            let surface = ctx.surface(&self.axis)?;
            let (origin, axis) = match &surface {
                SurfaceGeometry::Cylinder { origin, axis, .. }
                | SurfaceGeometry::Cone { origin, axis, .. } => (*origin, *axis),
                _ if self.radius.is_some() => return self.on_axis(ctx, sign),
                _ => {
                    return Err(crate::notice::placed(
                        "the face is neither cylindrical nor conical: give the helix curve a \
                         radius, or pick a cylindrical or conical face",
                        crate::notice::NoticePlace::face(face.to_string())
                            .in_body(&body.to_string()),
                        format!(
                            "face {face} is {}, not a cylinder or a cone",
                            surface.kind()
                        ),
                    ));
                }
            };
            let direction = scale(unit(axis).ok_or("the face's axis has no direction")?, sign);
            // Where the face starts along the way the helix rises: its
            // boundary's lowest point that way.
            let shape = Resolver::shape(&mut *ctx, *body)?;
            let found = super::renamed::face_for(&mut *ctx, &shape, face)?;
            let boundary = ctx
                .kernel
                .curves_of(&shape, &TopoName::Face(found))
                .map_err(|e| e.to_string())?;
            let pieces: Vec<PathCurve> = boundary
                .into_iter()
                .map(|curve| PathCurve {
                    name: String::new(),
                    curve,
                })
                .collect();
            let low = super::intersection_curve::curve_polyline(&pieces)
                .into_iter()
                .map(|p| dot(sub(p, origin), direction))
                .min_by(f64::total_cmp)
                .unwrap_or(0.0);
            return Ok(Placement {
                start: add(origin, scale(direction, low)),
                direction,
                face: Some(surface),
            });
        }
        self.on_axis(ctx, sign)
    }

    /// The axis alone: the helix starts at its origin.
    fn on_axis<K: Kernel>(
        &self,
        ctx: &mut EvalContext<'_, K>,
        sign: f64,
    ) -> Result<Placement, String> {
        let line = ctx.axis(&self.axis)?;
        let direction = scale(
            unit(line.direction).ok_or("the helix curve's axis has no direction")?,
            sign,
        );
        Ok(Placement {
            start: line.origin,
            direction,
            face: None,
        })
    }
}

/// The angle an arc of this radius turns through between ends this far
/// apart: half a turn at most.
fn arc_angle(radius: f64, chord: f64) -> Result<f64, String> {
    positive(radius, "end radius")?;
    positive(chord, "end chord")?;
    if chord > 2.0 * radius * (1.0 + 1e-9) {
        return Err("the helix curve's end chord must not be longer than twice its radius".to_owned());
    }
    Ok(2.0 * (chord / (2.0 * radius)).min(1.0).asin())
}

/// The helix as its formula, for its ends: out from the axis
/// `radius + growth t / 2π` at the angle `t` from `x` towards `y`, risen
/// `pitch t / 2π` along `direction`.
struct Turns {
    start: Vec3,
    direction: Vec3,
    x: Vec3,
    y: Vec3,
    radius: f64,
    growth: f64,
    pitch: f64,
}

impl Turns {
    /// The point at `t`, the way the curve runs there and the way square to
    /// that towards the axis.
    fn at(&self, t: f64) -> Result<(Vec3, Vec3, Vec3), String> {
        let tau = std::f64::consts::TAU;
        let out = add(scale(self.x, t.cos()), scale(self.y, t.sin()));
        let round = add(scale(self.x, -t.sin()), scale(self.y, t.cos()));
        let radius = self.radius + self.growth * t / tau;
        let rise = scale(self.direction, self.pitch / tau);
        let point = add(
            add(self.start, scale(out, radius)),
            scale(self.direction, self.pitch * t / tau),
        );
        let along = add(add(scale(out, self.growth / tau), scale(round, radius)), rise);
        let along = unit(along).ok_or("the helix curve has no direction at its end")?;
        let axis = scale(out, -radius);
        let inward = unit(sub(axis, scale(along, dot(axis, along))))
            .filter(|_| radius.abs() > 1e-6)
            .ok_or("the helix curve ends on its axis: it takes no end arc there")?;
        Ok((point, along, inward))
    }

    /// The arc that runs into the curve at `t` (`before`) or on from it.
    fn arc(&self, t: f64, radius: f64, angle: f64, before: bool) -> Result<Curve3, String> {
        let (point, along, inward) = self.at(t)?;
        let outward = scale(inward, -1.0);
        // The conic's axes: at its parameter 0 the point `center + radius x`.
        let (x, y) = if before {
            (
                sub(scale(outward, angle.cos()), scale(along, angle.sin())),
                add(scale(outward, angle.sin()), scale(along, angle.cos())),
            )
        } else {
            (outward, along)
        };
        Ok(Curve3::Conic {
            center: add(point, scale(inward, radius)),
            normal: cross(x, y),
            x_axis: x,
            major: radius,
            minor: radius,
            start: 0.0,
            end: angle,
            closed: false,
        })
    }
}

/// `v` (at right angles to the unit vector `k`) turned by `angle` about
/// `k`, right-handed.
fn turned(v: Vec3, k: Vec3, angle: f64) -> Vec3 {
    add(scale(v, angle.cos()), scale(cross(k, v), angle.sin()))
}

impl<K: Kernel> Evaluate<K> for HelixCurveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut value = |id: Option<ParamId>, what: &str| match id {
            Some(id) => positive(ctx.param(id)?, what).map(Some),
            None => Ok(None),
        };
        let (pitch, revolutions) = match (
            value(self.pitch, "pitch")?,
            value(self.revolutions, "revolutions")?,
            value(self.height, "height")?,
        ) {
            (Some(p), Some(n), None) => (p, n),
            (Some(p), None, Some(h)) => (p, h / p),
            (None, Some(n), Some(h)) => (h / n, n),
            _ => {
                return Err("a helix curve takes two of pitch, revolutions and height".to_owned());
            }
        };
        let start_angle = match self.start_angle {
            Some(a) => finite(ctx.param(a)?, "start angle")?,
            None => 0.0,
        };
        let given_growth = match self.growth {
            Some(g) => Some(finite(ctx.param(g)?, "growth")?),
            None => None,
        };
        let tapered = match self.taper_angle {
            Some(a) => Some(pitch * taper(ctx.param(a)?)?.tan()),
            None => None,
        };
        let mut given_radius = match self.radius {
            Some(r) => Some(positive(ctx.param(r)?, "radius")?),
            None => None,
        };
        let Placement {
            mut start,
            direction,
            mut face,
        } = self.placement(ctx)?;
        let mut zero = mitcad_model_base::internal::datum::default_x_axis(direction);
        if let Some(point) = &self.start_point {
            // From the point: along the axis to its place, out to its radius.
            let point = ctx.point(point)?;
            start = add(start, scale(direction, dot(sub(point, start), direction)));
            let out = sub(point, start);
            let away = mitcad_vec3::norm(out);
            if away <= 1e-6 {
                return Err("the helix curve's starting point lies on its axis".to_owned());
            }
            zero = scale(out, 1.0 / away);
            given_radius = Some(away);
            face = None;
        }
        // The radius and the growth the face gives: a cylinder's radius; a
        // cone's radius where the helix starts, and its widening per pitch
        // risen.
        let (face_radius, face_growth) = match face {
            Some(SurfaceGeometry::Cylinder { radius, .. }) => (Some(radius), 0.0),
            Some(SurfaceGeometry::Cone {
                origin,
                axis,
                radius,
                half_angle,
            }) => {
                let along = unit(axis).unwrap_or(direction);
                let at = radius + dot(sub(start, origin), along) * half_angle.tan();
                (Some(at), pitch * dot(direction, along) * half_angle.tan())
            }
            _ => (None, 0.0),
        };
        let radius = match (given_radius, face_radius) {
            (Some(r), _) => r,
            (None, Some(r)) if r > 1e-9 => r,
            (None, Some(_)) => {
                return Err(
                    "the cone's radius is zero where the helix curve starts: give it a radius"
                        .to_owned(),
                );
            }
            (None, None) => {
                return Err(
                    "the helix curve needs a radius, or a cylindrical or conical face to take \
                     it from"
                        .to_owned(),
                );
            }
        };
        let growth = match given_growth.or(tapered) {
            Some(g) => g,
            None if given_radius.is_none() => face_growth,
            None => 0.0,
        };
        let mut ends = [None, None];
        for (i, (radius, chord)) in [
            (self.start_radius, self.start_chord),
            (self.end_radius, self.end_chord),
        ]
        .into_iter()
        .enumerate()
        {
            if let (Some(radius), Some(chord)) = (radius, chord) {
                let radius = ctx.param(radius)?;
                ends[i] = Some((radius, arc_angle(radius, ctx.param(chord)?)?));
            }
        }
        let x_axis = turned(zero, direction, start_angle);
        let hand = if self.left_handed { -1.0 } else { 1.0 };
        let turns = Turns {
            start,
            direction,
            x: x_axis,
            y: scale(cross(direction, x_axis), hand),
            radius,
            growth,
            pitch,
        };
        let pieces: Vec<Curve3> = if growth == 0.0 {
            let (axis, rise) = if self.left_handed {
                (scale(direction, -1.0), -pitch)
            } else {
                (direction, pitch)
            };
            vec![Curve3::Helix {
                center: start,
                axis,
                x_axis,
                radius,
                pitch: rise,
                start: 0.0,
                end: std::f64::consts::TAU * revolutions,
            }]
        } else {
            ctx.kernel
                .helix_curve(&HelixCurveSpec {
                    origin: start,
                    direction,
                    x_axis,
                    radius,
                    pitch,
                    revolutions,
                    left_handed: self.left_handed,
                    growth,
                })
                .map_err(|e| format!("helix curve: {e}"))?
        };
        if pieces.is_empty() {
            return Err("the helix curve could not be made".to_owned());
        }
        let uid = ctx.uid;
        let named = |i: usize, curve| PathCurve {
            name: format!("{uid}:curve{}", i + 1),
            curve,
        };
        let count = pieces.len();
        let mut curve: Vec<PathCurve> = pieces
            .into_iter()
            .enumerate()
            .map(|(i, curve)| named(i, curve))
            .collect();
        // The end arcs are numbered after the helix' own pieces, which keep
        // their names when an arc comes or goes.
        if let Some((radius, angle)) = ends[1] {
            let end = std::f64::consts::TAU * revolutions;
            curve.push(named(count, turns.arc(end, radius, angle, false)?));
        }
        if let Some((radius, angle)) = ends[0] {
            curve.insert(0, named(count + 1, turns.arc(0.0, radius, angle, true)?));
        }
        Ok(FeatureOutput {
            curve: Some(curve),
            ..FeatureOutput::default()
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_vector_turns_right_handed_about_its_axis() {
        let v = turned(
            [1.0, 0.0, 0.0],
            [0.0, 0.0, 1.0],
            std::f64::consts::FRAC_PI_2,
        );
        assert!(mitcad_vec3::distance(v, [0.0, 1.0, 0.0]) < 1e-12, "{v:?}");
        let v = turned(
            [1.0, 0.0, 0.0],
            [0.0, 0.0, -1.0],
            std::f64::consts::FRAC_PI_2,
        );
        assert!(mitcad_vec3::distance(v, [0.0, -1.0, 0.0]) < 1e-12, "{v:?}");
    }
}
