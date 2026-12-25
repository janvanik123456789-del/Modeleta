// SPDX-License-Identifier: MIT
//! Curve Move: the classic Translate of a curve (CADCAT). A new curve, the
//! source's moved by a motion as a body's Move takes it; it follows its
//! source. Pieces `F7:curve1`, ...

use serde::{Deserialize, Serialize};

use super::moves::MoveSpec;
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References};
use crate::ids::FeatureUid;
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use crate::transform::Transform;
use mitcad_vec3::{cross, dot, norm, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CurveMoveDef<P = ParamId> {
    /// The feature whose curve is moved.
    pub source: FeatureUid,
    pub transform: MoveSpec<P>,
}

impl<P> CurveMoveDef<P> {
    pub const TYPE: &'static str = "curve_move";
    pub const BASE_NAME: &'static str = "CurveMove";

    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<CurveMoveDef<Q>, E> {
        Ok(CurveMoveDef {
            source: self.source,
            transform: self.transform.map_params(f)?,
        })
    }
}

impl FeatureInfo for CurveMoveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.features.insert(self.source);
        self.transform.add_references(&mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let entry = ctx.feature(self.source)?;
        if !entry.def.makes_curve() {
            return Err(format!("{} ({}) makes no curve", entry.name, self.source));
        }
        self.transform.check(ctx)
    }
}

impl<K: Kernel> Evaluate<K> for CurveMoveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let transform = self.transform.resolve(ctx, None, super::moves::Moving::Faces)?;
        let source: Vec<PathCurve> = ctx.feature_curve(self.source)?.to_vec();
        let uid = ctx.uid;
        let mut pieces = Vec::with_capacity(source.len());
        for (i, piece) in source.into_iter().enumerate() {
            pieces.push(PathCurve {
                name: format!("{uid}:curve{}", i + 1),
                curve: moved(piece.curve, &transform)?,
            });
        }
        Ok(FeatureOutput {
            curve: Some(pieces),
            ..FeatureOutput::default()
        })
    }
}

/// A curve under a motion, a mirror or a scaling.
fn moved(curve: Curve3, t: &Transform) -> Result<Curve3, String> {
    Ok(match curve {
        Curve3::Point(p) => Curve3::Point(t.apply_point(p)),
        Curve3::Line { start, end } => Curve3::Line {
            start: t.apply_point(start),
            end: t.apply_point(end),
        },
        Curve3::Conic {
            center,
            normal,
            x_axis,
            major,
            minor,
            start,
            end,
            closed,
        } => {
            // The image of c + a cos t + b sin t is such a curve again, with
            // a and b the images of its semi-axes; they need not stand
            // square any more, so its own semi-axes are found anew.
            let y_axis = cross(normal, x_axis);
            let a = t.apply_vector(x_axis.map(|v| v * major));
            let b = t.apply_vector(y_axis.map(|v| v * minor));
            let turn = 0.5 * (2.0 * dot(a, b)).atan2(dot(a, a) - dot(b, b));
            let (sin, cos) = turn.sin_cos();
            let first: [f64; 3] = std::array::from_fn(|k| cos * a[k] + sin * b[k]);
            let second: [f64; 3] = std::array::from_fn(|k| cos * b[k] - sin * a[k]);
            let new_major = norm(first);
            let new_minor = norm(second);
            let x = unit(first).ok_or("the curve is scaled to nothing")?;
            let n = unit(cross(first, second)).ok_or("the curve is scaled to nothing")?;
            // a full circle keeps its start where it is
            Curve3::Conic {
                center: t.apply_point(center),
                normal: n,
                x_axis: x,
                major: new_major,
                minor: new_minor,
                start: start - turn,
                end: end - turn,
                closed,
            }
        }
        Curve3::BSpline {
            degree,
            poles,
            weights,
            knots,
        } => Curve3::BSpline {
            degree,
            poles: poles.into_iter().map(|p| t.apply_point(p)).collect(),
            weights,
            knots,
        },
        Curve3::Helix {
            center,
            axis,
            x_axis,
            radius,
            pitch,
            start,
            end,
        } => {
            // only a likeness keeps a helix a helix
            let factor = norm(t.apply_vector([1.0, 0.0, 0.0]));
            let images = [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]].map(|v| t.apply_vector(v));
            let like = (0..3).all(|i| {
                (norm(images[i]) - factor).abs() < 1e-9 && dot(images[i], images[(i + 1) % 3]).abs() < 1e-9
            });
            if !like {
                return Err("a helix cannot be stretched one way".to_owned());
            }
            let lx = t.apply_vector([1.0, 0.0, 0.0]);
            let ly = t.apply_vector([0.0, 1.0, 0.0]);
            let lz = t.apply_vector([0.0, 0.0, 1.0]);
            let hand = if dot(lx, cross(ly, lz)) < 0.0 { -1.0 } else { 1.0 };
            let turned = |v: [f64; 3]| unit(t.apply_vector(v)).ok_or("the helix is scaled to nothing");
            Curve3::Helix {
                center: t.apply_point(center),
                axis: turned(axis)?.map(|c| hand * c),
                x_axis: turned(x_axis)?,
                radius: factor * radius,
                pitch: hand * factor * pitch,
                start,
                end,
            }
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_mirrored_arc_keeps_its_ends() {
        let t = Transform::mirror([0.0; 3], [0.0, 1.0, 0.0]).unwrap();
        let at = |c: &Curve3, a: f64| match *c {
            Curve3::Conic {
                center,
                normal,
                x_axis,
                major,
                ..
            } => {
                let y = mitcad_vec3::cross(normal, x_axis);
                std::array::from_fn::<f64, 3, _>(|k| {
                    center[k] + major * (a.cos() * x_axis[k] + a.sin() * y[k])
                })
            }
            _ => panic!("not an arc"),
        };
        let arc = Curve3::Conic {
            center: [1.0, 2.0, 0.0],
            normal: [0.0, 0.0, 1.0],
            x_axis: [1.0, 0.0, 0.0],
            major: 5.0,
            minor: 5.0,
            start: 0.0,
            end: 1.0,
            closed: false,
        };
        let there = moved(arc.clone(), &t).unwrap();
        for a in [0.0, 0.4, 1.0] {
            let wanted = t.apply_point(at(&arc, a));
            // (the arc's own parameter may start elsewhere)
            let got = match there {
                Curve3::Conic { start, .. } => at(&there, start + a),
                _ => panic!("not an arc"),
            };
            assert!(mitcad_vec3::distance(wanted, got) < 1e-12, "{wanted:?} {got:?}");
        }
    }

    #[test]
    fn a_circle_stretched_one_way_is_an_ellipse() {
        // twice as far from the xz plane
        let t = Transform::scale([0.0; 3], [1.0, 2.0, 1.0]);
        let circle = Curve3::Conic {
            center: [3.0, 1.0, 0.0],
            normal: [0.0, 0.0, 1.0],
            x_axis: [std::f64::consts::FRAC_1_SQRT_2, std::f64::consts::FRAC_1_SQRT_2, 0.0],
            major: 5.0,
            minor: 5.0,
            start: 0.0,
            end: std::f64::consts::TAU,
            closed: true,
        };
        match moved(circle, &t).unwrap() {
            Curve3::Conic {
                center,
                major,
                minor,
                x_axis,
                ..
            } => {
                assert_eq!(center, [3.0, 2.0, 0.0]);
                assert!((major - 10.0).abs() < 1e-12 && (minor - 5.0).abs() < 1e-12);
                assert!(x_axis[0].abs() < 1e-12);
            }
            other => panic!("not an ellipse: {other:?}"),
        }
    }

    #[test]
    fn a_moved_line_goes_along() {
        let t = Transform::translation([0.0, 50.0, 0.0]);
        let line = Curve3::Line {
            start: [1.0, 2.0, 3.0],
            end: [4.0, 5.0, 6.0],
        };
        match moved(line, &t).unwrap() {
            Curve3::Line { start, end } => {
                assert_eq!(start, [1.0, 52.0, 3.0]);
                assert_eq!(end, [4.0, 55.0, 6.0]);
            }
            other => panic!("not a line: {other:?}"),
        }
    }
}
