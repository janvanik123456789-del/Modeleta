// SPDX-License-Identifier: MIT
//! Connect Curve: the classic curve from a point of one curve to a point of
//! another (CADCAT). The result is a curve ([`FeatureOutput::curve`],
//! `{"feature": "F7"}`): one Bezier span of degree 5, `F7:curve1`, from the
//! first end to the second.
//!
//! At each end the continuity is `point`, `tangency` or `curvature`. The
//! derivative at a tangent end (the curve run through 0..1) is the tension
//! times the distance between the two points; by default it leaves the first
//! curve as that curve runs out of its end, and arrives into the second the
//! way that curve runs inwards (`reversed` turns the direction over). What the
//! continuity leaves free is chosen so that the third derivative is smallest
//! (the integral of its square), which is what the classic curves are.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, PathRef, Want};
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false};
use crate::datum::{PathParameter, Vec3};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{add, distance, dot, norm, scale, sub};

/// Lengths shorter than this (mm) are nothing.
const LINEAR: f64 = 1e-6;
/// How far the point may be from its curve (mm).
const ON_CURVE: f64 = 1e-3;
/// The step the curvature of an element is read over (mm).
const STEP: f64 = 1e-3;

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Continuity {
    Point,
    #[default]
    Tangency,
    Curvature,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ConnectEnd<P = ParamId> {
    pub curve: PathRef,
    /// A point of the curve, usually one of its ends.
    pub at: GeomRef,
    #[serde(default)]
    pub continuity: Continuity,
    pub tension: P,
    #[serde(default, skip_serializing_if = "is_false")]
    pub reversed: bool,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ConnectCurveDef<P = ParamId> {
    pub first: ConnectEnd<P>,
    pub second: ConnectEnd<P>,
}

impl<P> ConnectCurveDef<P> {
    pub const TYPE: &'static str = "connect_curve";
    pub const BASE_NAME: &'static str = "Connect";

    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<ConnectCurveDef<Q>, E> {
        let mut end = |name: &str, from: &ConnectEnd<P>| {
            Ok(ConnectEnd {
                curve: from.curve.clone(),
                at: from.at.clone(),
                continuity: from.continuity,
                tension: f(name, &from.tension)?,
                reversed: from.reversed,
            })
        };
        Ok(ConnectCurveDef {
            first: end("first.tension", &self.first)?,
            second: end("second.tension", &self.second)?,
        })
    }
}

impl FeatureInfo for ConnectCurveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for end in [&self.first, &self.second] {
            end.curve.add_to(&mut references);
            end.at.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        for end in [&self.first, &self.second] {
            end.curve.check(ctx)?;
            end.at.check(ctx, Want::Point)?;
        }
        Ok(())
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        for end in [&self.first, &self.second] {
            let tension = value(end.tension);
            if !(tension > 0.0 && tension.is_finite()) {
                return Err(format!("the tension must be more than zero, got {tension}"));
            }
        }
        Ok(())
    }
}

/// What an element gives at the point: where it is, the way the curve leaves
/// the element there and the element's curvature vector.
#[derive(Debug, Clone, Copy)]
pub(crate) struct Support {
    pub point: Vec3,
    pub out: Vec3,
    pub curvature: Vec3,
}

impl<K: Kernel> Evaluate<K> for ConnectCurveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let first_tension = ctx.param(self.first.tension)?;
        let second_tension = ctx.param(self.second.tension)?;
        let first = support(ctx, &self.first, 1)?;
        let second = support(ctx, &self.second, 2)?;
        let curve = connect(
            first,
            second,
            [self.first.continuity, self.second.continuity],
            [first_tension, second_tension],
        )?;
        let uid = ctx.uid;
        Ok(FeatureOutput {
            curve: Some(vec![PathCurve {
                name: format!("{uid}:curve1"),
                curve,
            }]),
            ..FeatureOutput::default()
        })
    }
}

fn support<K: Kernel>(
    ctx: &mut EvalContext<'_, K>,
    end: &ConnectEnd,
    which: usize,
) -> Result<Support, String> {
    let wanted = ctx.point(&end.at)?;
    let here = ctx.path_point(&end.curve, PathParameter::Near(wanted))?;
    if distance(here.point, wanted) > ON_CURVE {
        return Err(format!("point {which} does not lie on curve {which}"));
    }
    let start = ctx.path_point(&end.curve, PathParameter::Fraction(0.0))?.point;
    // At the curve's start it runs out against its own direction; anywhere else along it.
    let sign = if distance(here.point, start) < ON_CURVE {
        -1.0
    } else {
        1.0
    };
    let out = scale(here.tangent, sign);
    let mut curvature = [0.0; 3];
    if end.continuity == Continuity::Curvature {
        // The change of the unit tangent over two short steps back into the element.
        let mut tangents = [out; 3];
        for (i, tangent) in tangents.iter_mut().enumerate().skip(1) {
            let back = add(here.point, scale(out, -STEP * i as f64));
            *tangent = scale(ctx.path_point(&end.curve, PathParameter::Near(back))?.tangent, sign);
        }
        curvature = scale(
            add(
                sub(scale(tangents[0], 3.0), scale(tangents[1], 4.0)),
                tangents[2],
            ),
            0.5 / STEP,
        );
        // only across the tangent
        curvature = sub(curvature, scale(out, dot(curvature, out)));
    }
    Ok(Support {
        point: here.point,
        out: if end.reversed { scale(out, -1.0) } else { out },
        curvature,
    })
}

/// The connecting curve of two supports.
pub(crate) fn connect(
    first: Support,
    second: Support,
    continuity: [Continuity; 2],
    tension: [f64; 2],
) -> Result<Curve3, String> {
    let chord = distance(first.point, second.point);
    if chord < LINEAR {
        return Err("the two points are the same".to_owned());
    }
    let mut poles = [[0.0; 3]; 6];
    poles[0] = first.point;
    poles[5] = second.point;
    let mut free = [false, true, true, true, true, false];
    // The first end: the derivative runs the way out of the first curve. The second: into the second curve, so the
    // poles counted from that end go the way out of it as well.
    for (support, continuity, tension, near, next) in [
        (first, continuity[0], tension[0], 1usize, 2usize),
        (second, continuity[1], tension[1], 4, 3),
    ] {
        if continuity == Continuity::Point {
            continue;
        }
        let end = if near == 1 { poles[0] } else { poles[5] };
        let step = scale(support.out, tension * chord / 5.0);
        poles[near] = add(end, step);
        free[near] = false;
        if continuity == Continuity::Curvature {
            let speed = tension * chord;
            poles[next] = add(
                add(end, scale(step, 2.0)),
                scale(support.curvature, speed * speed / 20.0),
            );
            free[next] = false;
        }
    }
    if free[1] && free[4] {
        // both ends only meet: the straight line
        return Ok(Curve3::Line {
            start: first.point,
            end: second.point,
        });
    }
    smoothest(&mut poles, free)?;
    if (0..5).all(|i| norm(sub(poles[i + 1], poles[i])) < LINEAR) {
        return Err("the connecting curve has no length".to_owned());
    }
    let mut knots = vec![0.0; 6];
    knots.extend_from_slice(&[chord; 6]);
    Ok(Curve3::BSpline {
        degree: 5,
        poles: poles.to_vec(),
        weights: Vec::new(),
        knots,
    })
}

/// Sets the free poles of a Bezier span of degree 5 so that the integral of
/// its third derivative's square is smallest.
fn smoothest(poles: &mut [Vec3; 6], free: [bool; 6]) -> Result<(), String> {
    // the third differences as rows, and the products of the Bernstein polynomials of degree 2 over 0..1 (times 30)
    const THIRD: [[f64; 6]; 3] = [
        [-1.0, 3.0, -3.0, 1.0, 0.0, 0.0],
        [0.0, -1.0, 3.0, -3.0, 1.0, 0.0],
        [0.0, 0.0, -1.0, 3.0, -3.0, 1.0],
    ];
    const GRAM: [[f64; 3]; 3] = [[6.0, 3.0, 1.0], [3.0, 4.0, 3.0], [1.0, 3.0, 6.0]];
    let mut q = [[0.0; 6]; 6];
    for (i, row) in q.iter_mut().enumerate() {
        for (j, cell) in row.iter_mut().enumerate() {
            for a in 0..3 {
                for b in 0..3 {
                    *cell += THIRD[a][i] * GRAM[a][b] * THIRD[b][j];
                }
            }
        }
    }
    let unknown: Vec<usize> = (0..6).filter(|&i| free[i]).collect();
    let n = unknown.len();
    for axis in 0..3 {
        let mut matrix: Vec<Vec<f64>> = unknown
            .iter()
            .map(|&i| {
                let mut row: Vec<f64> = unknown.iter().map(|&j| q[i][j]).collect();
                row.push(
                    -(0..6)
                        .filter(|&j| !free[j])
                        .map(|j| q[i][j] * poles[j][axis])
                        .sum::<f64>(),
                );
                row
            })
            .collect();
        for column in 0..n {
            let pivot = (column..n)
                .max_by(|&a, &b| matrix[a][column].abs().total_cmp(&matrix[b][column].abs()))
                .unwrap_or(column);
            matrix.swap(column, pivot);
            if matrix[column][column].abs() < 1e-9 {
                return Err("the connecting curve is not determined".to_owned());
            }
            for row in 0..n {
                if row != column {
                    let factor = matrix[row][column] / matrix[column][column];
                    for k in column..=n {
                        matrix[row][k] -= factor * matrix[column][k];
                    }
                }
            }
        }
        for (row, &i) in unknown.iter().enumerate() {
            poles[i][axis] = matrix[row][n] / matrix[row][row];
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    // The classic example (Connect_tangency.igs / Connect_curvature.igs): two straight lines ending 28.28 mm apart.
    fn line_end(from: Vec3, to: Vec3) -> Support {
        Support {
            point: to,
            out: scale(sub(to, from), 1.0 / distance(from, to)),
            curvature: [0.0; 3],
        }
    }

    fn ends() -> (Support, Support) {
        let h = 10.0 * std::f64::consts::SQRT_2;
        (
            line_end([-25.0, -25.0, 0.0], [-h, h, 50.0]),
            line_end([25.0, 25.0, 0.0], [h, h, 50.0]),
        )
    }

    fn poles(continuity: Continuity, tension: f64) -> Vec<Vec3> {
        let (a, b) = ends();
        match connect(a, b, [continuity; 2], [tension; 2]).unwrap() {
            Curve3::BSpline { poles, .. } => poles,
            other => panic!("not a spline: {other:?}"),
        }
    }

    fn near(a: Vec3, b: Vec3) {
        assert!(distance(a, b) < 2e-4, "{a:?} {b:?}");
    }

    #[test]
    fn tangency_is_the_reference_curve() {
        let p = poles(Continuity::Tangency, 1.0);
        near(p[1], [-13.18869, 17.57926, 54.39057]);
        near(p[2], [-6.43880, 17.56854, 56.96724]);
        near(p[3], [6.10752, 14.10997, 57.73000]);
        near(p[4], [12.96784, 12.96784, 55.40759]);
        let p = poles(Continuity::Tangency, 2.0);
        near(p[2], [-5.80654, 20.99495, 63.93448]);
        near(p[3], [5.14398, 14.07781, 65.46001]);
    }

    #[test]
    fn curvature_is_the_reference_curve() {
        let p = poles(Continuity::Curvature, 1.0);
        near(p[2], [-12.23525, 21.01639, 58.78114]);
        near(p[3], [11.79354, 11.79354, 60.81518]);
    }

    #[test]
    fn two_points_alone_are_joined_straight() {
        let (a, b) = ends();
        assert!(matches!(
            connect(a, b, [Continuity::Point; 2], [1.0; 2]).unwrap(),
            Curve3::Line { .. }
        ));
    }
}
