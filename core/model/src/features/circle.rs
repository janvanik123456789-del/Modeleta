// SPDX-License-Identifier: MIT
//! Circle: the classic Circle Definition, full circles (CADCAT). The result is a
//! curve ([`FeatureOutput::curve`], `{"feature": "F7"}`) of one piece,
//! `F7:curve1`.
//!
//! A circle lies on a support - a plane or a face - except one through three
//! points: its plane goes through the centre (two points: through the first)
//! and is parallel to the support, on a curved face to the tangent plane
//! nearest to that point. Other points are taken at their projections onto it.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, PathRef, Want};
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::{DatumPlane, PathParameter, Vec3};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{add, cross, distance, dot, norm, scale, sub, unit};

/// Lengths shorter than this (mm) are nothing.
const LINEAR: f64 = 1e-6;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum CircleMode {
    CenterRadius,
    CenterPoint,
    TwoPointsRadius,
    ThreePoints,
    CenterTangent,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CircleDef<P = ParamId> {
    pub mode: CircleMode,
    /// The points of the mode, in its order.
    pub points: Vec<GeomRef>,
    /// A plane or a face; none for three points.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub support: Option<GeomRef>,
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub radius: Option<P>,
    /// The curve a `center_tangent` circle touches.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub tangent: Option<PathRef>,
    /// The other of the two circles through two points.
    #[serde(default, skip_serializing_if = "is_false")]
    pub other: bool,
}

impl<P> CircleDef<P> {
    pub const TYPE: &'static str = "circle";
    pub const BASE_NAME: &'static str = "Circle";

    // Written by hand: the radius is there in some modes only.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CircleDef<Q>, E> {
        Ok(CircleDef {
            mode: self.mode,
            points: self.points.clone(),
            support: self.support.clone(),
            radius: self
                .radius
                .as_ref()
                .map(|v| f("radius", v))
                .transpose()?,
            tangent: self.tangent.clone(),
            other: self.other,
        })
    }
}

impl CircleMode {
    fn points(self) -> usize {
        match self {
            Self::CenterRadius | Self::CenterTangent => 1,
            Self::CenterPoint | Self::TwoPointsRadius => 2,
            Self::ThreePoints => 3,
        }
    }

    fn takes_radius(self) -> bool {
        matches!(self, Self::CenterRadius | Self::TwoPointsRadius)
    }
}

impl FeatureInfo for CircleDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for point in &self.points {
            point.add_to(&mut references);
        }
        if let Some(support) = &self.support {
            support.add_to(&mut references);
        }
        if let Some(tangent) = &self.tangent {
            tangent.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let mode = self.mode;
        if self.points.len() != mode.points() {
            return Err(format!("this circle takes {} point(s)", mode.points()));
        }
        for point in &self.points {
            point.check(ctx, Want::Point)?;
        }
        match &self.support {
            Some(support) if mode != CircleMode::ThreePoints => support
                .check(ctx, Want::Face)
                .or_else(|_| support.check(ctx, Want::Plane))?,
            None if mode != CircleMode::ThreePoints => {
                return Err("the circle needs a support: a plane or a face".to_owned());
            }
            Some(_) => return Err("a circle through three points takes no support".to_owned()),
            None => {}
        }
        if self.radius.is_some() != mode.takes_radius() {
            return Err(if mode.takes_radius() {
                "the circle needs a radius".to_owned()
            } else {
                "this circle's radius follows from its elements".to_owned()
            });
        }
        match &self.tangent {
            Some(tangent) if mode == CircleMode::CenterTangent => tangent.check(ctx),
            None if mode != CircleMode::CenterTangent => Ok(()),
            _ => Err("a tangent curve goes with the centre and tangent circle only".to_owned()),
        }
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        if let Some(id) = self.radius {
            let radius = value(id);
            if !(radius > LINEAR && radius.is_finite()) {
                return Err(format!("the radius must be more than zero, got {radius}"));
            }
        }
        Ok(())
    }
}

/// `p` taken onto the plane through `origin` square to the unit `normal`.
fn onto(p: Vec3, origin: Vec3, normal: Vec3) -> Vec3 {
    sub(p, scale(normal, dot(sub(p, origin), normal)))
}

/// The two circles of `radius` through `a` and `b` in the plane square to
/// `normal`: the centre to the left of `a`-`b` seen from the normal, or with
/// `other` to the right.
pub(crate) fn through_two(
    a: Vec3,
    b: Vec3,
    normal: Vec3,
    radius: f64,
    other: bool,
) -> Result<Vec3, String> {
    let half = distance(a, b) / 2.0;
    if half < LINEAR {
        return Err("the two points fall together on the support".to_owned());
    }
    if radius < half - LINEAR {
        return Err(format!(
            "the radius is too small: the points are {:.6} mm apart on the support",
            2.0 * half
        ));
    }
    let left = unit(cross(normal, sub(b, a))).ok_or("the points make no direction")?;
    let aside = (radius * radius - half * half).max(0.0).sqrt();
    Ok(add(
        scale(add(a, b), 0.5),
        scale(left, if other { -aside } else { aside }),
    ))
}

/// The centre, unit normal and radius of the circle through three points.
pub(crate) fn through_three(a: Vec3, b: Vec3, c: Vec3) -> Result<(Vec3, Vec3, f64), String> {
    let u = sub(b, a);
    let v = sub(c, a);
    let w = cross(u, v);
    let area = norm(w);
    if area < 1e-9 * norm(u).max(norm(v)).max(1.0).powi(2) {
        return Err("the three points lie on a line: no circle goes through them".to_owned());
    }
    let from_a = scale(
        add(
            scale(cross(v, w), dot(u, u)),
            scale(cross(w, u), dot(v, v)),
        ),
        1.0 / (2.0 * area * area),
    );
    Ok((add(a, from_a), scale(w, 1.0 / area), norm(from_a)))
}

impl<K: Kernel> Evaluate<K> for CircleDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut points = Vec::with_capacity(self.points.len());
        for point in &self.points {
            points.push(ctx.point(point)?);
        }
        let given = match self.radius {
            Some(id) => Some(ctx.param(id)?),
            None => None,
        };
        let (center, normal, radius) = if self.mode == CircleMode::ThreePoints {
            through_three(points[0], points[1], points[2])?
        } else {
            let support = self.support.as_ref().ok_or("the circle has no support")?;
            let touch = ctx.face_point(support, points[0])?;
            let normal = unit(touch.normal).ok_or("the support has no normal there")?;
            let first = points[0];
            match self.mode {
                CircleMode::CenterRadius => {
                    (first, normal, given.ok_or("the circle has no radius")?)
                }
                CircleMode::CenterPoint => {
                    let radius = distance(first, onto(points[1], first, normal));
                    (first, normal, radius)
                }
                CircleMode::TwoPointsRadius => {
                    let radius = given.ok_or("the circle has no radius")?;
                    let second = onto(points[1], first, normal);
                    let center = through_two(first, second, normal, radius, self.other)?;
                    (center, normal, radius)
                }
                CircleMode::CenterTangent => {
                    let path = self.tangent.as_ref().ok_or("the circle has no tangent")?;
                    (first, normal, tangent_radius(ctx, path, first, normal)?)
                }
                CircleMode::ThreePoints => unreachable!("handled above"),
            }
        };
        if !(radius > LINEAR && radius.is_finite()) {
            return Err("the circle would have no radius".to_owned());
        }
        let x_axis = DatumPlane::from_normal(center, normal, None).x_axis;
        let uid = ctx.uid;
        Ok(FeatureOutput {
            curve: Some(vec![PathCurve {
                name: format!("{uid}:curve1"),
                curve: Curve3::Conic {
                    center,
                    normal,
                    x_axis,
                    major: radius,
                    minor: radius,
                    start: 0.0,
                    end: std::f64::consts::TAU,
                    closed: true,
                },
            }]),
            ..FeatureOutput::default()
        })
    }
}

/// The radius of the circle about `center` that touches the curve: its
/// distance from the centre. A straight element counts as its whole line.
fn tangent_radius<K: Kernel>(
    ctx: &mut EvalContext<'_, K>,
    path: &PathRef,
    center: Vec3,
    normal: Vec3,
) -> Result<f64, String> {
    let a = ctx.path_point(path, PathParameter::Fraction(0.0))?.point;
    let middle = ctx.path_point(path, PathParameter::Fraction(0.5))?.point;
    let b = ctx.path_point(path, PathParameter::Fraction(1.0))?.point;
    let length = distance(a, b);
    let straight =
        length > LINEAR && distance(middle, scale(add(a, b), 0.5)) <= 1e-6 * length.max(1.0);
    let touch = if straight {
        let along = unit(sub(b, a)).ok_or("the tangent line has no direction")?;
        add(a, scale(along, dot(sub(center, a), along)))
    } else {
        let near = ctx.path_point(path, PathParameter::Near(center))?;
        let toward = sub(near.point, center);
        if dot(toward, near.tangent).abs() > 1e-5 * norm(toward) * norm(near.tangent) {
            return Err(
                "no circle about this centre touches the curve: its nearest point is an end"
                    .to_owned(),
            );
        }
        near.point
    };
    let radius = distance(center, touch);
    if dot(sub(touch, center), normal).abs() > 1e-6 * radius.max(1.0) {
        return Err("the tangent curve does not lie in the circle's plane there".to_owned());
    }
    Ok(radius)
}
