// SPDX-License-Identifier: MIT
//! Spline: a smooth 3D curve through points (CADCAT). It is a path for the
//! features after it as a Line is ([`FeatureOutput::curve`], `{"feature":
//! "F5"}`; its one piece is `F5:curve1`, its ends the points `"F5:start"`
//! and `"F5:end"`).
//!
//! The shape is the classic: a quintic spline, each stretch between two points
//! parameterized by their distance, that of all curves through the points
//! has the least `∫ |C'''(t)|² dt`. So it is C4 at a point without a
//! condition, and at a free end `C''' = C'''' = 0`. A tangent imposed at a
//! point is the derivative there, a unit direction times its tension. With
//! two points and no tangent it is the straight line between them. A closed
//! spline runs on from the last point back to the first.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, PathRef, Want};
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::{PathParameter, Vec3};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{add, distance, scale, sub, unit};

/// Points closer than this (mm) are one point.
const LINEAR: f64 = 1e-6;

/// The tangent imposed at a point: parallel to `line` (an axis, a line, a
/// straight edge; a plane gives its normal), or the tangent `curve` has
/// where it passes nearest the point.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SplineTangent {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub line: Option<GeomRef>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub curve: Option<PathRef>,
    /// The other way along it.
    #[serde(default, skip_serializing_if = "is_false")]
    pub reverse: bool,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SplinePoint<P = ParamId> {
    pub point: GeomRef,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub tangent: Option<SplineTangent>,
    /// The tangent's length (the classic Tangent Tension); none is 1.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub tension: Option<P>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SplineDef<P = ParamId> {
    pub points: Vec<SplinePoint<P>>,
    #[serde(default, skip_serializing_if = "is_false")]
    pub closed: bool,
}

impl<P> SplineDef<P> {
    pub const TYPE: &'static str = "spline";
    pub const BASE_NAME: &'static str = "Spline";

    // Written by hand: the tensions map where they are given.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<SplineDef<Q>, E> {
        let mut points = Vec::with_capacity(self.points.len());
        for (i, p) in self.points.iter().enumerate() {
            points.push(SplinePoint {
                point: p.point.clone(),
                tangent: p.tangent.clone(),
                // A tension is a unitless factor (a slot named `…weight`).
                tension: p
                    .tension
                    .as_ref()
                    .map(|v| f(&format!("points[{i}].tension_weight"), v))
                    .transpose()?,
            });
        }
        Ok(SplineDef {
            points,
            closed: self.closed,
        })
    }
}

impl FeatureInfo for SplineDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for p in &self.points {
            p.point.add_to(&mut references);
            if let Some(tangent) = &p.tangent {
                if let Some(line) = &tangent.line {
                    line.add_to(&mut references);
                }
                if let Some(curve) = &tangent.curve {
                    curve.add_to(&mut references);
                }
            }
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let least = if self.closed { 3 } else { 2 };
        if self.points.len() < least {
            return Err(format!(
                "a {}spline needs at least {least} points",
                if self.closed { "closed " } else { "" }
            ));
        }
        for p in &self.points {
            p.point.check(ctx, Want::Point)?;
            let Some(tangent) = &p.tangent else {
                continue;
            };
            match (&tangent.line, &tangent.curve) {
                (Some(line), None) => crate::features::coordinate_system::check_direction(ctx, line)?,
                (None, Some(curve)) => curve.check(ctx)?,
                _ => return Err("a tangent takes either a line or a curve".to_owned()),
            }
        }
        Ok(())
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        for (i, p) in self.points.iter().enumerate() {
            if let Some(tension) = p.tension {
                let tension = value(tension);
                if !(tension > 0.0 && tension.is_finite()) {
                    return Err(format!(
                        "the tension at point {} must be a positive number, got {tension}",
                        i + 1
                    ));
                }
            }
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for SplineDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut points = Vec::with_capacity(self.points.len());
        let mut tangents = Vec::with_capacity(self.points.len());
        for p in &self.points {
            let at = ctx.point(&p.point)?;
            let tension = match p.tension {
                Some(v) => ctx.param(v)?,
                None => 1.0,
            };
            let along = match &p.tangent {
                None => None,
                Some(tangent) => {
                    let direction = match (&tangent.line, &tangent.curve) {
                        (Some(line), _) => {
                            crate::features::coordinate_system::direction(ctx, line, at)?
                        }
                        (None, Some(curve)) => {
                            ctx.path_point(curve, PathParameter::Near(at))?.tangent
                        }
                        (None, None) => return Err("the tangent has no direction".to_owned()),
                    };
                    let direction = unit(direction).ok_or("the tangent has no direction")?;
                    let sense = if tangent.reverse { -1.0 } else { 1.0 };
                    Some(scale(direction, sense * tension))
                }
            };
            points.push(at);
            tangents.push(along);
        }
        let curve = interpolate(&points, &tangents, self.closed)?;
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

/// The values at both ends of a stretch of length `h` (point, first and
/// second derivative at its start, then at its end) as the six Bezier
/// points of the quintic: row i is Bezier point i.
fn bezier_rows(h: f64) -> [[f64; 6]; 6] {
    let (a, b, c) = (h / 5.0, 2.0 * h / 5.0, h * h / 20.0);
    [
        [1.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        [1.0, a, 0.0, 0.0, 0.0, 0.0],
        [1.0, b, c, 0.0, 0.0, 0.0],
        [0.0, 0.0, 0.0, 1.0, -b, c],
        [0.0, 0.0, 0.0, 1.0, -a, 0.0],
        [0.0, 0.0, 0.0, 1.0, 0.0, 0.0],
    ]
}

/// `∫ |C'''|² dt` of a stretch as a quadratic form of its end values.
fn energy(h: f64) -> [[f64; 6]; 6] {
    let bezier = bezier_rows(h);
    // The third differences of the Bezier points ...
    let mut third = [[0.0; 6]; 3];
    for (i, row) in third.iter_mut().enumerate() {
        for (k, value) in row.iter_mut().enumerate() {
            *value = -bezier[i][k] + 3.0 * bezier[i + 1][k] - 3.0 * bezier[i + 2][k]
                + bezier[i + 3][k];
        }
    }
    // ... are the control points of C''' = 60 / h³ (a quadratic Bezier),
    // whose products integrate by this matrix.
    let gram = [
        [1.0 / 5.0, 1.0 / 10.0, 1.0 / 30.0],
        [1.0 / 10.0, 2.0 / 15.0, 1.0 / 10.0],
        [1.0 / 30.0, 1.0 / 10.0, 1.0 / 5.0],
    ];
    let factor = (60.0 / (h * h * h)).powi(2) * h;
    let mut out = [[0.0; 6]; 6];
    for (r, row) in out.iter_mut().enumerate() {
        for (c, value) in row.iter_mut().enumerate() {
            for i in 0..3 {
                for j in 0..3 {
                    *value += factor * third[i][r] * gram[i][j] * third[j][c];
                }
            }
        }
    }
    out
}

/// How far from the diagonal the equations reach: a stretch ties the free
/// values of two points, and in the order of [`order`] its points stand at
/// most two places apart.
const BAND: usize = 8;

/// The points in the order their values are solved in. A closed spline ties
/// its last point to its first, so it is taken from both ends in turn (0,
/// n - 1, 1, n - 2 ...), which keeps neighbours near each other.
fn order(n: usize, closed: bool) -> Vec<usize> {
    if !closed {
        return (0..n).collect();
    }
    (0..n)
        .map(|i| if i % 2 == 0 { i / 2 } else { n - 1 - i / 2 })
        .collect()
}

/// Solves the symmetric positive definite banded system `a x = b` for three
/// right sides at once (LDLᵀ, so the time grows with the number of points,
/// not with its cube). `a[i][d]` is the entry of row `i` and column `i - d`.
/// None for a singular system.
fn solve(mut a: Vec<[f64; BAND + 1]>, mut b: Vec<Vec3>) -> Option<Vec<Vec3>> {
    let n = b.len();
    // Scaled to a unit diagonal: long and short stretches differ by orders
    // of magnitude.
    let mut by = Vec::with_capacity(n);
    for row in &a {
        if !(row[0] > 0.0 && row[0].is_finite()) {
            return None;
        }
        by.push(1.0 / row[0].sqrt());
    }
    for i in 0..n {
        for d in 0..=BAND.min(i) {
            a[i][d] *= by[i] * by[i - d];
        }
        b[i] = scale(b[i], by[i]);
    }
    // a = L D Lᵀ, in place: a[i][0] becomes D, a[i][d] becomes L[i][i - d].
    for i in 0..n {
        for d in (1..=BAND.min(i)).rev() {
            let j = i - d;
            let mut value = a[i][d];
            for k in i.saturating_sub(BAND)..j {
                value -= a[i][i - k] * a[j][j - k] * a[k][0];
            }
            a[i][d] = value / a[j][0];
        }
        for d in 1..=BAND.min(i) {
            a[i][0] -= a[i][d] * a[i][d] * a[i - d][0];
        }
        if !(a[i][0] > 1e-14) {
            return None;
        }
    }
    for i in 0..n {
        for d in 1..=BAND.min(i) {
            b[i] = sub(b[i], scale(b[i - d], a[i][d]));
        }
    }
    for i in 0..n {
        b[i] = scale(b[i], 1.0 / a[i][0]);
    }
    for i in (0..n).rev() {
        for d in 1..=BAND.min(n - 1 - i) {
            b[i] = sub(b[i], scale(b[i + d], a[i + d][d]));
        }
    }
    Some(b.iter().zip(&by).map(|(&v, &f)| scale(v, f)).collect())
}

/// The spline through `points` with the derivative `tangents` give at
/// their points, as a B-spline of degree 5 with interior knots of
/// multiplicity 3 (C2 whatever is imposed), its parameter the length along
/// the chords.
pub(crate) fn interpolate(
    points: &[Vec3],
    tangents: &[Option<Vec3>],
    closed: bool,
) -> Result<Curve3, String> {
    let n = points.len();
    if n < if closed { 3 } else { 2 } {
        return Err("the spline has too few points".to_owned());
    }
    let stretches = if closed { n } else { n - 1 };
    let mut lengths = Vec::with_capacity(stretches);
    for s in 0..stretches {
        let h = distance(points[s], points[(s + 1) % n]);
        if !(h > LINEAR && h.is_finite()) {
            return Err(format!(
                "points {} and {} of the spline are the same point",
                s + 1,
                (s + 1) % n + 1
            ));
        }
        lengths.push(h);
    }

    // Three values a point: itself, C' and C''.
    let mut values = vec![[0.0; 3]; 3 * n];
    let mut known = vec![false; 3 * n];
    for i in 0..n {
        values[3 * i] = points[i];
        known[3 * i] = true;
        if let Some(tangent) = tangents.get(i).copied().flatten() {
            values[3 * i + 1] = tangent;
            known[3 * i + 1] = true;
        }
    }
    if !closed && n == 2 && tangents.iter().all(Option::is_none) {
        // Nothing bends it: the straight line.
        let chord = scale(sub(points[1], points[0]), 1.0 / lengths[0]);
        values[1] = chord;
        values[4] = chord;
        known.fill(true);
    }

    // The unknown values in the order they are solved in.
    let free: Vec<usize> = order(n, closed)
        .into_iter()
        .flat_map(|i| [3 * i + 1, 3 * i + 2])
        .filter(|&i| !known[i])
        .collect();
    if !free.is_empty() {
        let mut place = vec![None; 3 * n];
        for (at, &i) in free.iter().enumerate() {
            place[i] = Some(at);
        }
        let mut matrix = vec![[0.0; BAND + 1]; free.len()];
        let mut right = vec![[0.0; 3]; free.len()];
        for (s, &h) in lengths.iter().enumerate() {
            let k = energy(h);
            let next = (s + 1) % n;
            let index = [
                3 * s,
                3 * s + 1,
                3 * s + 2,
                3 * next,
                3 * next + 1,
                3 * next + 2,
            ];
            for r in 0..6 {
                let Some(row) = place[index[r]] else {
                    continue;
                };
                for c in 0..6 {
                    match place[index[c]] {
                        Some(column) if column <= row => matrix[row][row - column] += k[r][c],
                        Some(_) => {}
                        None => {
                            right[row] = sub(right[row], scale(values[index[c]], k[r][c]));
                        }
                    }
                }
            }
        }
        let solved =
            solve(matrix, right).ok_or("the spline cannot be worked out from these points")?;
        for (&i, value) in free.iter().zip(solved) {
            values[i] = value;
        }
    }

    // The stretches as Bezier points, then as one B-spline.
    let mut starts = vec![0.0];
    for h in &lengths {
        starts.push(starts.last().copied().unwrap_or(0.0) + h);
    }
    let beziers: Vec<[Vec3; 6]> = lengths
        .iter()
        .enumerate()
        .map(|(s, &h)| {
            let next = (s + 1) % n;
            let ends = [
                values[3 * s],
                values[3 * s + 1],
                values[3 * s + 2],
                values[3 * next],
                values[3 * next + 1],
                values[3 * next + 2],
            ];
            bezier_rows(h).map(|row| {
                row.iter()
                    .zip(&ends)
                    .fold([0.0; 3], |sum, (&w, &v)| add(sum, scale(v, w)))
            })
        })
        .collect();
    let mut knots = Vec::with_capacity(3 * stretches + 9);
    for (j, &t) in starts.iter().enumerate() {
        let times = if j == 0 || j == stretches { 6 } else { 3 };
        knots.extend(std::iter::repeat_n(t, times));
    }
    let count = knots.len() - 6;
    let poles = (0..count)
        .map(|i| {
            // Pole i is the blossom of a stretch it acts on, taken at the
            // five knots after the i-th.
            let s = starts[..stretches]
                .partition_point(|&t| t < knots[i])
                .min(stretches - 1);
            let mut level = beziers[s];
            for r in 1..6 {
                let u = (knots[i + r] - starts[s]) / lengths[s];
                for j in 0..6 - r {
                    level[j] = add(scale(level[j], 1.0 - u), scale(level[j + 1], u));
                }
            }
            level[0]
        })
        .collect::<Vec<_>>();
    if !poles.iter().flatten().all(|v| v.is_finite()) {
        return Err("the spline's points must be finite".to_owned());
    }
    Ok(Curve3::BSpline {
        degree: 5,
        poles,
        weights: Vec::new(),
        knots,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn parts(curve: Curve3) -> (Vec<Vec3>, Vec<f64>) {
        match curve {
            Curve3::BSpline { poles, knots, .. } => (poles, knots),
            other => panic!("not a B-spline: {other:?}"),
        }
    }

    /// V5-6R2014's Spline through four points with a tangent of
    /// tension 1 at the first, as its STEP export writes it.
    #[test]
    fn it_is_the_reference_spline() {
        let points = [
            [0.0, 0.0, 0.0],
            [50.0, 0.0, 0.0],
            [50.0, 50.0, 0.0],
            [50.0, 50.0, 50.0],
        ];
        let tangents = [Some([0.0, -1.0, 0.0]), None, None, None];
        let (poles, knots) = parts(interpolate(&points, &tangents, false).unwrap());
        let reference = [
            [0.0, 0.0, 0.0],
            [0.0, -10.0, 0.0],
            [8.58808933002, -14.5856079404, 0.334987593052],
            [25.7642679901, -13.7568238213, 1.00496277916],
            [55.158808933, -2.85856079404, 0.533498759305],
            [63.9181141439, 19.4739454094, -2.07196029777],
            [60.459057072, 31.7369727047, -3.53598014888],
            [49.2779156328, 52.9975186104, -2.81637717122],
            [40.9851116625, 62.2679900744, 9.16873449132],
            [40.4143920596, 62.540942928, 18.9702233251],
            [43.4193548387, 58.4516129032, 32.5806451613],
            [50.0, 50.0, 50.0],
        ];
        assert_eq!(poles.len(), reference.len());
        for (pole, expected) in poles.iter().zip(reference) {
            assert!(distance(*pole, expected) < 1e-8, "{pole:?} {expected:?}");
        }
        let expected = [
            0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 50.0, 50.0, 50.0, 100.0, 100.0, 100.0, 150.0, 150.0,
            150.0, 150.0, 150.0, 150.0,
        ];
        assert_eq!(knots, expected);
    }

    #[test]
    fn two_points_make_a_straight_line() {
        let (poles, _) = parts(
            interpolate(&[[0.0; 3], [10.0, 0.0, 0.0]], &[None, None], false).unwrap(),
        );
        for (i, pole) in poles.iter().enumerate() {
            assert!(distance(*pole, [2.0 * i as f64, 0.0, 0.0]) < 1e-12);
        }
    }

    #[test]
    fn a_closed_spline_comes_back_to_where_it_starts() {
        let points = [
            [10.0, 0.0, 0.0],
            [0.0, 10.0, 0.0],
            [-10.0, 0.0, 0.0],
            [0.0, -10.0, 0.0],
        ];
        let (poles, _) = parts(interpolate(&points, &[None; 4], true).unwrap());
        let (first, last) = (poles[0], poles[poles.len() - 1]);
        assert!(distance(first, points[0]) < 1e-9 && distance(last, points[0]) < 1e-9);
        // Smooth where it closes: the same direction in and out.
        let out = unit(sub(poles[1], first)).unwrap();
        let into = unit(sub(last, poles[poles.len() - 2])).unwrap();
        assert!(distance(out, into) < 1e-9, "{out:?} {into:?}");
    }

    /// Many points, open and closed: the curve goes through every one.
    #[test]
    fn many_points_are_gone_through() {
        for (n, closed) in [(3, true), (4, false), (7, true), (2000, false), (2001, true)] {
            let points: Vec<Vec3> = (0..n)
                .map(|i| {
                    let t = i as f64 * std::f64::consts::TAU / n as f64;
                    [100.0 * t.cos(), 100.0 * t.sin(), (i % 5) as f64]
                })
                .collect();
            let (poles, knots) = parts(interpolate(&points, &vec![None; n], closed).unwrap());
            let mut t = 0.0;
            for i in 0..n {
                let at = de_boor(&poles, &knots, t);
                assert!(distance(at, points[i]) < 1e-6, "{n} {closed} {i} {at:?}");
                if i + 1 < n {
                    t += distance(points[i], points[i + 1]);
                }
            }
        }
    }

    fn de_boor(poles: &[Vec3], knots: &[f64], t: f64) -> Vec3 {
        let k = knots.partition_point(|&u| u <= t).clamp(6, poles.len()) - 1;
        let mut d: Vec<Vec3> = poles[k - 5..=k].to_vec();
        for r in 1..=5 {
            for j in (r..=5).rev() {
                let i = j + k - 5;
                let a = (t - knots[i]) / (knots[i + 6 - r] - knots[i]);
                d[j] = add(scale(d[j - 1], 1.0 - a), scale(d[j], a));
            }
        }
        d[5]
    }

    #[test]
    #[ignore = "a measurement, not a check"]
    fn how_long_it_takes() {
        for n in [10, 100, 1000, 10_000] {
            let points: Vec<Vec3> = (0..n)
                .map(|i| [i as f64, (i as f64 * 0.3).sin() * 10.0, (i % 7) as f64])
                .collect();
            let start = std::time::Instant::now();
            interpolate(&points, &vec![None; n], false).unwrap();
            println!("{n} points: {:?}", start.elapsed());
        }
    }

    #[test]
    fn the_same_point_twice_is_refused() {
        let error = interpolate(&[[0.0; 3], [0.0; 3]], &[None, None], false).unwrap_err();
        assert!(error.contains("same point"), "{error}");
    }
}
