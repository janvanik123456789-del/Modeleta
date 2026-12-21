// SPDX-License-Identifier: MIT
//! Polyline: the classic chain of straight segments through points, each corner
//! optionally rounded (CADCAT). The result is a curve
//! ([`FeatureOutput::curve`], `{"feature": "F7"}`): its pieces `F7:curve1`,
//! ... are the segments and arcs in order, its ends `"F7:start"`,
//! `"F7:end"`.
//!
//! A radius is given at a point (`points[i].radius`), or one for all corners
//! (`radius`, which then takes the place of the points' own). Each arc lies
//! in the plane of its two segments, so the points need not lie in one
//! plane. The ends of an open polyline have no corner.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::Vec3;
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{add, cross, distance, dot, norm, scale, sub, unit};

/// Lengths shorter than this (mm) are nothing.
const LINEAR: f64 = 1e-6;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PolylinePoint<P = ParamId> {
    pub point: GeomRef,
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub radius: Option<P>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PolylineDef<P = ParamId> {
    pub points: Vec<PolylinePoint<P>>,
    /// One radius for all corners.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub radius: Option<P>,
    #[serde(default, skip_serializing_if = "is_false")]
    pub closed: bool,
}

impl<P> PolylineDef<P> {
    pub const TYPE: &'static str = "polyline";
    pub const BASE_NAME: &'static str = "Polyline";

    // Written by hand: the radii map where they are given.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<PolylineDef<Q>, E> {
        let mut points = Vec::with_capacity(self.points.len());
        for (i, p) in self.points.iter().enumerate() {
            points.push(PolylinePoint {
                point: p.point.clone(),
                radius: p
                    .radius
                    .as_ref()
                    .map(|v| f(&format!("points[{i}].radius"), v))
                    .transpose()?,
            });
        }
        Ok(PolylineDef {
            points,
            radius: self
                .radius
                .as_ref()
                .map(|v| f("radius", v))
                .transpose()?,
            closed: self.closed,
        })
    }
}

impl FeatureInfo for PolylineDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for p in &self.points {
            p.point.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let least = if self.closed { 3 } else { 2 };
        if self.points.len() < least {
            return Err(format!(
                "a {}polyline needs at least {least} points",
                if self.closed { "closed " } else { "" }
            ));
        }
        for p in &self.points {
            p.point.check(ctx, Want::Point)?;
        }
        Ok(())
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        let given = self
            .points
            .iter()
            .filter_map(|p| p.radius)
            .chain(self.radius);
        for id in given {
            let radius = value(id);
            if !(radius >= 0.0 && radius.is_finite()) {
                return Err(format!("a radius cannot be {radius}"));
            }
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for PolylineDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let common = match self.radius {
            Some(id) => Some(ctx.param(id)?),
            None => None,
        };
        let mut points = Vec::with_capacity(self.points.len());
        let mut radii = Vec::with_capacity(self.points.len());
        for p in &self.points {
            points.push(ctx.point(&p.point)?);
            radii.push(match (common, p.radius) {
                (Some(radius), _) => radius,
                (None, Some(id)) => ctx.param(id)?,
                (None, None) => 0.0,
            });
        }
        let pieces = polyline(&points, &radii, self.closed)?;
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

/// The rounding of one corner: how far along each segment it reaches, and
/// the arc from the incoming segment to the outgoing one.
struct Round {
    reach: f64,
    from: Vec3,
    to: Vec3,
    arc: Curve3,
}

/// The arc of `radius` at `at`, between the segments to `before` and
/// `after`; none where the polyline goes straight on.
fn round(
    before: Vec3,
    at: Vec3,
    after: Vec3,
    radius: f64,
    number: usize,
) -> Result<Option<Round>, String> {
    let u1 = unit(sub(before, at)).ok_or("two points of the polyline are the same")?;
    let u2 = unit(sub(after, at)).ok_or("two points of the polyline are the same")?;
    let sine = norm(cross(u1, u2));
    if sine < 1e-9 {
        if dot(u1, u2) < 0.0 {
            return Ok(None); // straight on: nothing to round
        }
        return Err(format!(
            "the polyline turns back on itself at point {number}: no radius fits there"
        ));
    }
    let angle = sine.atan2(dot(u1, u2));
    let reach = radius / (angle / 2.0).tan();
    let centre = add(
        at,
        scale(
            unit(add(u1, u2)).ok_or("a corner of the polyline has no middle")?,
            radius / (angle / 2.0).sin(),
        ),
    );
    let from = add(at, scale(u1, reach));
    let to = add(at, scale(u2, reach));
    let x_axis = unit(sub(from, centre)).ok_or("a radius is too small")?;
    let normal = unit(cross(sub(from, centre), sub(to, centre))).ok_or("an arc has no plane")?;
    Ok(Some(Round {
        reach,
        from,
        to,
        arc: Curve3::Conic {
            center: centre,
            normal,
            x_axis,
            major: radius,
            minor: radius,
            start: 0.0,
            end: std::f64::consts::PI - angle,
            closed: false,
        },
    }))
}

/// The segments and arcs of the polyline through `points` with `radii` (0:
/// a sharp corner).
pub(crate) fn polyline(
    points: &[Vec3],
    radii: &[f64],
    closed: bool,
) -> Result<Vec<Curve3>, String> {
    let n = points.len();
    if n < if closed { 3 } else { 2 } {
        return Err("the polyline has too few points".to_owned());
    }
    let segments = if closed { n } else { n - 1 };
    for i in 0..segments {
        if distance(points[i], points[(i + 1) % n]) < LINEAR {
            return Err(format!(
                "points {} and {} are the same",
                i + 1,
                (i + 1) % n + 1
            ));
        }
    }
    let mut rounds = Vec::with_capacity(n);
    for i in 0..n {
        let corner = closed || (i > 0 && i + 1 < n);
        rounds.push(if corner && radii[i] > LINEAR {
            round(
                points[(i + n - 1) % n],
                points[i],
                points[(i + 1) % n],
                radii[i],
                i + 1,
            )?
        } else {
            None
        });
    }
    let mut pieces = Vec::with_capacity(2 * segments);
    for i in 0..segments {
        let j = (i + 1) % n;
        let length = distance(points[i], points[j]);
        let taken = rounds[i].as_ref().map_or(0.0, |r| r.reach)
            + rounds[j].as_ref().map_or(0.0, |r| r.reach);
        if taken > length + LINEAR {
            let at = match (&rounds[i], &rounds[j]) {
                (Some(a), Some(b)) if b.reach >= a.reach => j,
                (Some(_), _) => i,
                _ => j,
            };
            return Err(format!("the radius at point {} is too large", at + 1));
        }
        // Two arcs may take the whole segment: they meet without a line.
        if length - taken > LINEAR {
            pieces.push(Curve3::Line {
                start: rounds[i].as_ref().map_or(points[i], |r| r.to),
                end: rounds[j].as_ref().map_or(points[j], |r| r.from),
            });
        }
        if let Some(r) = &rounds[j] {
            pieces.push(r.arc.clone());
        }
    }
    Ok(pieces)
}

#[cfg(test)]
mod tests {
    use super::*;

    const SQUARE: [Vec3; 4] = [
        [0.0, 0.0, 0.0],
        [40.0, 0.0, 0.0],
        [40.0, 40.0, 0.0],
        [0.0, 40.0, 0.0],
    ];

    fn ends(curve: &Curve3) -> (Vec3, Vec3) {
        match *curve {
            Curve3::Line { start, end } => (start, end),
            Curve3::Conic {
                center,
                normal,
                x_axis,
                major,
                start,
                end,
                ..
            } => {
                let y = cross(normal, x_axis);
                let at = |t: f64| {
                    add(
                        center,
                        add(scale(x_axis, major * t.cos()), scale(y, major * t.sin())),
                    )
                };
                (at(start), at(end))
            }
            ref other => panic!("neither a line nor an arc: {other:?}"),
        }
    }

    fn joined(pieces: &[Curve3]) {
        for pair in pieces.windows(2) {
            assert!(
                distance(ends(&pair[0]).1, ends(&pair[1]).0) < 1e-9,
                "{pair:?}"
            );
        }
    }

    #[test]
    fn without_radii_it_is_the_segments() {
        let pieces = polyline(&SQUARE, &[0.0; 4], false).unwrap();
        assert_eq!(pieces.len(), 3);
        joined(&pieces);
        let pieces = polyline(&SQUARE, &[0.0; 4], true).unwrap();
        assert_eq!(pieces.len(), 4);
        assert!(distance(ends(&pieces[3]).1, SQUARE[0]) < 1e-9);
    }

    #[test]
    fn a_radius_rounds_its_point_and_the_ends_have_none() {
        let pieces = polyline(&SQUARE, &[5.0, 8.0, 0.0, 5.0], false).unwrap();
        // line, arc, line, line
        assert_eq!(pieces.len(), 4);
        joined(&pieces);
        assert!(distance(ends(&pieces[0]).0, SQUARE[0]) < 1e-9);
        assert!(distance(ends(&pieces[0]).1, [32.0, 0.0, 0.0]) < 1e-9);
        assert!(distance(ends(&pieces[1]).1, [40.0, 8.0, 0.0]) < 1e-9);
        assert!(distance(ends(&pieces[3]).1, SQUARE[3]) < 1e-9);
    }

    #[test]
    fn a_closed_polyline_rounds_every_point_also_out_of_plane() {
        let pieces = polyline(&SQUARE, &[8.0; 4], true).unwrap();
        assert_eq!(pieces.len(), 8);
        joined(&pieces);
        assert!(distance(ends(&pieces[7]).1, ends(&pieces[0]).0) < 1e-9);
        let mut skew = SQUARE;
        skew[2][2] = 25.0;
        joined(&polyline(&skew, &[6.0; 4], true).unwrap());
    }

    #[test]
    fn arcs_may_take_a_whole_segment_but_no_more() {
        let pieces = polyline(&SQUARE, &[20.0; 4], true).unwrap();
        // A circle of four quarters.
        assert_eq!(pieces.len(), 4);
        joined(&pieces);
        let error = polyline(&SQUARE, &[0.0, 41.0, 0.0, 0.0], false).unwrap_err();
        assert!(error.contains("at point 2 is too large"), "{error}");
        let error = polyline(&SQUARE, &[0.0, 25.0, 25.0, 0.0], false).unwrap_err();
        assert!(error.contains("too large"), "{error}");
    }

    #[test]
    fn straight_on_needs_no_arc_and_turning_back_takes_none() {
        let on = [[0.0, 0.0, 0.0], [10.0, 0.0, 0.0], [25.0, 0.0, 0.0]];
        assert_eq!(polyline(&on, &[0.0, 3.0, 0.0], false).unwrap().len(), 2);
        let back = [[0.0, 0.0, 0.0], [10.0, 0.0, 0.0], [4.0, 0.0, 0.0]];
        assert!(polyline(&back, &[0.0, 3.0, 0.0], false).is_err());
        let same = [[0.0, 0.0, 0.0], [0.0, 0.0, 0.0]];
        assert!(polyline(&same, &[0.0, 0.0], false).is_err());
    }
}
