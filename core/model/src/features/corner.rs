// SPDX-License-Identifier: MIT
//! Corner: the classic rounding of two straight elements that lie in one plane
//! (CADCAT). The elements need not meet: the corner is where their lines
//! cross. The result is a curve ([`FeatureOutput::curve`], `{"feature":
//! "F7"}`): the arc alone, or with `trim1` / `trim2` the element, cut or
//! lengthened to the arc, joined to it. Its pieces are `F7:curve1`, ... in
//! order from element 1 to element 2, its ends `"F7:start"`, `"F7:end"`.
//!
//! Two crossing lines leave four corners. The one taken is on the side of
//! each element's middle; `flip1` and `flip2` take the other side of
//! element 1 and 2.

use serde::{Deserialize, Serialize};

use super::geom_ref::PathRef;
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::{PathParameter, Vec3};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{add, cross, distance, dot, norm, scale, sub, unit};

/// Lengths shorter than this (mm) are nothing.
const LINEAR: f64 = 1e-6;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CornerDef<P = ParamId> {
    pub element1: PathRef,
    pub element2: PathRef,
    pub radius: P,
    #[serde(default, skip_serializing_if = "is_false")]
    pub trim1: bool,
    #[serde(default, skip_serializing_if = "is_false")]
    pub trim2: bool,
    #[serde(default, skip_serializing_if = "is_false")]
    pub flip1: bool,
    #[serde(default, skip_serializing_if = "is_false")]
    pub flip2: bool,
}

impl<P> CornerDef<P> {
    pub const TYPE: &'static str = "corner";
    pub const BASE_NAME: &'static str = "Corner";

    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CornerDef<Q>, E> {
        Ok(CornerDef {
            element1: self.element1.clone(),
            element2: self.element2.clone(),
            radius: f("radius", &self.radius)?,
            trim1: self.trim1,
            trim2: self.trim2,
            flip1: self.flip1,
            flip2: self.flip2,
        })
    }
}

impl FeatureInfo for CornerDef {
    fn references(&self) -> References {
        let mut references = References::default();
        self.element1.add_to(&mut references);
        self.element2.add_to(&mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        self.element1.check(ctx)?;
        self.element2.check(ctx)?;
        if self.element1 == self.element2 {
            return Err("the corner needs two different elements".to_owned());
        }
        Ok(())
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        let radius = value(self.radius);
        if !(radius > LINEAR && radius.is_finite()) {
            return Err(format!("the radius must be more than zero, got {radius}"));
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for CornerDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let radius = ctx.param(self.radius)?;
        let first = straight(ctx, &self.element1, 1)?;
        let second = straight(ctx, &self.element2, 2)?;
        let pieces = corner(
            first,
            second,
            radius,
            [self.trim1, self.trim2],
            [self.flip1, self.flip2],
        )?;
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

/// The two ends of a straight element.
fn straight<K: Kernel>(
    ctx: &mut EvalContext<'_, K>,
    path: &PathRef,
    which: usize,
) -> Result<[Vec3; 2], String> {
    let a = ctx.path_point(path, PathParameter::Fraction(0.0))?.point;
    let middle = ctx.path_point(path, PathParameter::Fraction(0.5))?.point;
    let b = ctx.path_point(path, PathParameter::Fraction(1.0))?.point;
    let length = distance(a, b);
    if length < LINEAR || distance(middle, scale(add(a, b), 0.5)) > 1e-6 * length.max(1.0) {
        return Err(format!("element {which} is not a straight line"));
    }
    Ok([a, b])
}

/// The pieces of the corner of the lines through `first` and `second`.
pub(crate) fn corner(
    first: [Vec3; 2],
    second: [Vec3; 2],
    radius: f64,
    trim: [bool; 2],
    flip: [bool; 2],
) -> Result<Vec<Curve3>, String> {
    let d1 = unit(sub(first[1], first[0])).ok_or("element 1 has no length")?;
    let d2 = unit(sub(second[1], second[0])).ok_or("element 2 has no length")?;
    let normal = cross(d1, d2);
    let sine = norm(normal);
    if sine < 1e-9 {
        return Err("the two elements are parallel: they make no corner".to_owned());
    }
    let between = sub(second[0], first[0]);
    let apart = dot(between, scale(normal, 1.0 / sine)).abs();
    let size = distance(first[0], first[1])
        .max(distance(second[0], second[1]))
        .max(1.0);
    if apart > 1e-6 * size {
        return Err(format!(
            "the two elements do not lie in one plane (they pass {apart:.6} mm apart)"
        ));
    }
    // Where their lines cross.
    let at = add(
        first[0],
        scale(d1, dot(cross(between, d2), normal) / (sine * sine)),
    );
    // Into the corner along each line: toward the element's middle.
    let toward = |ends: [Vec3; 2], d: Vec3, flipped: bool| {
        let middle = scale(add(ends[0], ends[1]), 0.5);
        let side = if dot(sub(middle, at), d) < -LINEAR {
            -1.0
        } else {
            1.0
        };
        scale(d, if flipped { -side } else { side })
    };
    let u1 = toward(first, d1, flip[0]);
    let u2 = toward(second, d2, flip[1]);
    let angle = dot(u1, u2).clamp(-1.0, 1.0).acos();
    let reach = radius / (angle / 2.0).tan();
    let centre = add(
        at,
        scale(
            unit(add(u1, u2)).ok_or("the two elements make no corner")?,
            radius / (angle / 2.0).sin(),
        ),
    );
    let t1 = add(at, scale(u1, reach));
    let t2 = add(at, scale(u2, reach));
    // The element's end that stays: the farthest into the corner.
    let far = |ends: [Vec3; 2], u: Vec3, which: usize| {
        let along = |p: Vec3| dot(sub(p, at), u);
        let end = if along(ends[0]) > along(ends[1]) {
            ends[0]
        } else {
            ends[1]
        };
        if along(end) > reach + LINEAR {
            Ok(end)
        } else {
            Err(format!(
                "the radius is too large: nothing of element {which} is left beyond the arc"
            ))
        }
    };
    let mut pieces = Vec::with_capacity(3);
    if trim[0] {
        pieces.push(Curve3::Line {
            start: far(first, u1, 1)?,
            end: t1,
        });
    }
    let x_axis = unit(sub(t1, centre)).ok_or("the radius is too small")?;
    let turn = unit(cross(sub(t1, centre), sub(t2, centre))).ok_or("the arc has no plane")?;
    pieces.push(Curve3::Conic {
        center: centre,
        normal: turn,
        x_axis,
        major: radius,
        minor: radius,
        start: 0.0,
        end: std::f64::consts::PI - angle,
        closed: false,
    });
    if trim[1] {
        pieces.push(Curve3::Line {
            start: t2,
            end: far(second, u2, 2)?,
        });
    }
    Ok(pieces)
}

#[cfg(test)]
mod tests {
    use super::*;

    const X: [Vec3; 2] = [[0.0, 0.0, 0.0], [40.0, 0.0, 0.0]];
    const Y: [Vec3; 2] = [[0.0, 0.0, 0.0], [0.0, 40.0, 0.0]];

    fn line(curve: &Curve3) -> (Vec3, Vec3) {
        match curve {
            Curve3::Line { start, end } => (*start, *end),
            other => panic!("not a line: {other:?}"),
        }
    }

    /// The arc's centre and its two ends.
    fn arc(curve: &Curve3) -> (Vec3, Vec3, Vec3) {
        match *curve {
            Curve3::Conic {
                center,
                normal,
                x_axis,
                major,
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
                (center, at(0.0), at(end))
            }
            ref other => panic!("not an arc: {other:?}"),
        }
    }

    fn near(a: Vec3, b: Vec3) {
        assert!(distance(a, b) < 1e-9, "{a:?} {b:?}");
    }

    #[test]
    fn a_square_corner_is_trimmed_on_both_sides() {
        let pieces = corner(X, Y, 8.0, [true, true], [false, false]).unwrap();
        assert_eq!(pieces.len(), 3);
        near(line(&pieces[0]).0, [40.0, 0.0, 0.0]);
        near(line(&pieces[0]).1, [8.0, 0.0, 0.0]);
        let (centre, from, to) = arc(&pieces[1]);
        near(centre, [8.0, 8.0, 0.0]);
        near(from, [8.0, 0.0, 0.0]);
        near(to, [0.0, 8.0, 0.0]);
        near(line(&pieces[2]).0, [0.0, 8.0, 0.0]);
        near(line(&pieces[2]).1, [0.0, 40.0, 0.0]);
    }

    #[test]
    fn without_trim_it_is_the_arc_alone_and_lines_need_not_meet() {
        let short_x = [[40.0, 0.0, 0.0], [15.0, 0.0, 0.0]];
        let short_y = [[0.0, 20.0, 0.0], [0.0, 40.0, 0.0]];
        let pieces = corner(short_x, short_y, 8.0, [false, false], [false, false]).unwrap();
        assert_eq!(pieces.len(), 1);
        near(arc(&pieces[0]).0, [8.0, 8.0, 0.0]);
        // Trimmed, the elements are lengthened to the arc.
        let pieces = corner(short_x, short_y, 8.0, [true, true], [false, false]).unwrap();
        near(line(&pieces[0]).0, [40.0, 0.0, 0.0]);
        near(line(&pieces[0]).1, [8.0, 0.0, 0.0]);
        near(line(&pieces[2]).1, [0.0, 40.0, 0.0]);
    }

    #[test]
    fn crossing_lines_have_a_corner_on_each_side() {
        let long_x = [[-10.0, 0.0, 0.0], [40.0, 0.0, 0.0]];
        let long_y = [[0.0, -10.0, 0.0], [0.0, 40.0, 0.0]];
        let mine = corner(long_x, long_y, 4.0, [true, true], [false, false]).unwrap();
        near(arc(&mine[1]).0, [4.0, 4.0, 0.0]);
        let other = corner(long_x, long_y, 4.0, [true, true], [true, false]).unwrap();
        near(arc(&other[1]).0, [-4.0, 4.0, 0.0]);
        near(line(&other[0]).0, [-10.0, 0.0, 0.0]);
    }

    #[test]
    fn what_makes_no_corner_is_refused() {
        let parallel = [[0.0, 5.0, 0.0], [40.0, 5.0, 0.0]];
        let skew = [[0.0, 0.0, 5.0], [0.0, 40.0, 5.0]];
        for (second, radius, said) in [
            (parallel, 8.0, "parallel"),
            (skew, 8.0, "one plane"),
            (Y, 45.0, "too large"),
        ] {
            let error = corner(X, second, radius, [true, true], [false, false]).unwrap_err();
            assert!(error.contains(said), "{error}");
        }
    }
}
