// SPDX-License-Identifier: MIT
//! Line: a finite straight 3D curve. It is a path for the features after it
//! as a Helix Curve's curve is ([`FeatureOutput::curve`], `{"feature":
//! "F5"}`; its one piece is `F5:curve1`), and an axis datum along itself, so
//! that whatever takes a construction axis takes it too.
//!
//! The definition gives the base points and the direction; `start` and `end`
//! lengthen the line beyond them (`start` backwards from the first, `end`
//! onwards from the second). With a single base point the line runs from
//! `start` behind it to `end` ahead of it.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::{
    CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References, is_false,
};
use crate::datum::{Datum, DatumAxis, Vec3};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{add, distance, dot, scale, sub, unit};

/// Lines shorter than this (mm) are no lines.
const LINEAR: f64 = 1e-6;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case", deny_unknown_fields)]
pub enum LineDefinition {
    /// From one point to another.
    TwoPoints { point1: GeomRef, point2: GeomRef },
    /// Through a point along a line: an axis, a straight edge, a sketch
    /// line or a fixed axis (only its direction counts).
    PointDirection { point: GeomRef, direction: GeomRef },
    /// Through a point along the normal of a plane or a face.
    NormalToFaceAtPoint { face: GeomRef, point: GeomRef },
    /// Normal to a face, from the face point nearest to the point.
    PerpendicularAtPoint { face: GeomRef, point: GeomRef },
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct LineDef<P = ParamId> {
    pub definition: LineDefinition,
    /// How far it runs back beyond the first base point; negative starts it
    /// further on. None: 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub start: Option<P>,
    /// How far it runs on beyond the last base point. None: 0.
    #[serde(
        default = "super::pattern::none",
        skip_serializing_if = "Option::is_none"
    )]
    pub end: Option<P>,
    /// Turns it the other way: the start and the end change places.
    #[serde(default, skip_serializing_if = "is_false")]
    pub flip: bool,
}

impl<P> LineDef<P> {
    pub const TYPE: &'static str = "line";
    pub const BASE_NAME: &'static str = "Line";

    // Written by hand: the optional values map when they are there.
    pub fn map_params<Q, E>(
        &self,
        f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<LineDef<Q>, E> {
        Ok(LineDef {
            definition: self.definition.clone(),
            start: self.start.as_ref().map(|v| f("start", v)).transpose()?,
            end: self.end.as_ref().map(|v| f("end", v)).transpose()?,
            flip: self.flip,
        })
    }
}

impl LineDef {
    fn inputs(&self) -> [(&GeomRef, Want); 2] {
        use LineDefinition as D;
        match &self.definition {
            D::TwoPoints { point1, point2 } => [(point1, Want::Point), (point2, Want::Point)],
            D::PointDirection { point, direction } => {
                [(point, Want::Point), (direction, Want::Line)]
            }
            D::NormalToFaceAtPoint { face, point } => {
                [(face, Want::FaceOrPlane), (point, Want::Point)]
            }
            D::PerpendicularAtPoint { face, point } => {
                [(face, Want::Face), (point, Want::Point)]
            }
        }
    }
}

fn finite(value: f64, what: &str) -> Result<f64, String> {
    if value.is_finite() {
        Ok(value)
    } else {
        Err(format!(
            "the line's {what} must be a finite number, got {value}"
        ))
    }
}

/// The ends of a line, and its direction from the one to the other, from its
/// base points `first` and `last` along the unit `direction`, lengthened by
/// `start` and `end`; `flip` turns it round.
fn ends(
    first: Vec3,
    last: Vec3,
    direction: Vec3,
    (start, end): (f64, f64),
    flip: bool,
) -> Result<(Vec3, Vec3, Vec3), String> {
    let (first, last, direction) = if flip {
        (last, first, scale(direction, -1.0))
    } else {
        (first, last, direction)
    };
    let from = sub(first, scale(direction, start));
    let to = add(last, scale(direction, end));
    let length = dot(sub(to, from), direction);
    if length < LINEAR {
        return Err(format!(
            "the line has no length: it comes to {length:.6} mm; lengthen its start or end"
        ));
    }
    Ok((from, to, direction))
}

impl FeatureInfo for LineDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for (reference, _) in self.inputs() {
            reference.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let inputs = self.inputs();
        for (reference, want) in &inputs {
            reference.check(ctx, *want)?;
        }
        super::construction::distinct(&inputs.map(|(r, _)| r))
    }

    fn check_values(&self, value: &dyn Fn(ParamId) -> f64) -> Result<(), String> {
        if let Some(v) = self.start {
            finite(value(v), "start")?;
        }
        if let Some(v) = self.end {
            finite(value(v), "end")?;
        }
        Ok(())
    }
}

impl<K: Kernel> Evaluate<K> for LineDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        use LineDefinition as D;
        let start = match self.start {
            Some(v) => finite(ctx.param(v)?, "start")?,
            None => 0.0,
        };
        let end = match self.end {
            Some(v) => finite(ctx.param(v)?, "end")?,
            None => 0.0,
        };
        let (first, last, direction) = match &self.definition {
            D::TwoPoints { point1, point2 } => {
                let (a, b) = (ctx.point(point1)?, ctx.point(point2)?);
                if distance(a, b) < LINEAR {
                    return Err("the two points are the same point".to_owned());
                }
                (a, b, sub(b, a))
            }
            D::PointDirection { point, direction } => {
                let at = ctx.point(point)?;
                (at, at, ctx.axis(direction)?.direction)
            }
            D::NormalToFaceAtPoint { face, point } => {
                let at = ctx.point(point)?;
                (at, at, ctx.face_point(face, at)?.normal)
            }
            D::PerpendicularAtPoint { face, point } => {
                let at = ctx.point(point)?;
                let on = ctx.face_point(face, at)?;
                (on.point, on.point, on.normal)
            }
        };
        let direction = unit(direction).ok_or("the line has no direction")?;
        let (from, to, direction) = ends(first, last, direction, (start, end), self.flip)?;
        if !from.iter().chain(&to).all(|v| v.is_finite()) {
            return Err("the line's ends must be finite".to_owned());
        }
        let uid = ctx.uid;
        Ok(FeatureOutput {
            curve: Some(vec![PathCurve {
                name: format!("{uid}:curve1"),
                curve: Curve3::Line {
                    start: from,
                    end: to,
                },
            }]),
            datum: Some(Datum::Axis(DatumAxis {
                origin: from,
                direction,
            })),
            drawn: Some(super::construction::DrawnExtent::Segment {
                start: from,
                end: to,
                margin: 0.0,
            }),
            ..FeatureOutput::default()
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const X: Vec3 = [1.0, 0.0, 0.0];

    #[test]
    fn start_and_end_lengthen_beyond_the_points() {
        let (from, to, _) = ends([0.0; 3], [10.0, 0.0, 0.0], X, (2.0, 3.0), false).unwrap();
        assert_eq!((from, to), ([-2.0, 0.0, 0.0], [13.0, 0.0, 0.0]));
    }

    #[test]
    fn flip_turns_the_line_round() {
        let (from, to, direction) = ends([0.0; 3], [0.0; 3], X, (0.0, 20.0), true).unwrap();
        assert!(distance(from, [0.0; 3]) < 1e-12);
        assert!(distance(to, [-20.0, 0.0, 0.0]) < 1e-12);
        assert!(distance(direction, [-1.0, 0.0, 0.0]) < 1e-12);
    }

    #[test]
    fn a_line_of_no_length_is_refused() {
        assert!(ends([0.0; 3], [0.0; 3], X, (0.0, 0.0), false).is_err());
        assert!(ends([0.0; 3], [0.0; 3], X, (-5.0, 0.0), false).is_err());
    }
}
