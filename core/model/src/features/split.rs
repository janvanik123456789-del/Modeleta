// SPDX-License-Identifier: MIT
//! Split: the classic Split (CADCAT). A solid, a surface or a curve is cut by one
//! cutting element after another and one side of each is kept. A solid is
//! changed in place; a surface becomes a new surface body of the split and a
//! curve the split's own curve (`F7:curve1`, ...), the source left as it is.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::{
    BodyChange, CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References,
    is_false,
};
use crate::exchange::BodyKind;
use crate::ids::{BodyUid, FeatureUid};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::{PathCurve, SplitCut, SplitElement, SplitKnife};
use mitcad_vec3::{cross, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SplitTool {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub plane: Option<GeomRef>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub body: Option<BodyUid>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub curve: Option<FeatureUid>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub point: Option<GeomRef>,
    #[serde(default, skip_serializing_if = "is_false")]
    pub other: bool,
}

macro_rules! split_def {
    ($name:ident, $field:ident, $id:ty, $kind:literal, $base:literal, $doc:literal) => {
        #[doc = $doc]
        #[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
        #[serde(deny_unknown_fields)]
        pub struct $name<P = ParamId> {
            /// What is cut.
            pub $field: $id,
            pub tools: Vec<SplitTool>,
            /// Gives what the split would remove instead, as a body or curve
            /// of its own (the dialog's preview of the part that goes).
            #[serde(default, skip_serializing_if = "is_false")]
            pub rest: bool,
            /// The definition holds no values.
            #[serde(skip)]
            pub values: std::marker::PhantomData<P>,
        }

        impl<P> $name<P> {
            pub const TYPE: &'static str = $kind;
            pub const BASE_NAME: &'static str = $base;

            // Written by hand: there is no value to map.
            pub fn map_params<Q, E>(
                &self,
                _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
            ) -> Result<$name<Q>, E> {
                Ok($name {
                    $field: self.$field,
                    tools: self.tools.clone(),
                    rest: self.rest,
                    values: std::marker::PhantomData,
                })
            }
        }
    };
}

split_def!(SplitDef, body, BodyUid, "split", "Split", "Split of a solid or a surface.");
split_def!(SplitCurveDef, curve, FeatureUid, "split_curve", "Split", "Split of a curve.");

fn tool_references(tools: &[SplitTool], references: &mut References) {
    for tool in tools {
        if let Some(body) = tool.body {
            references.body(body);
        }
        if let Some(curve) = tool.curve {
            references.features.insert(curve);
        }
        for geom in tool.plane.iter().chain(&tool.point) {
            geom.add_to(references);
        }
    }
}

fn makes_curve(ctx: &CheckContext<'_>, uid: FeatureUid) -> Result<(), String> {
    let entry = ctx.feature(uid)?;
    if entry.def.makes_curve() {
        Ok(())
    } else {
        Err(format!("{} ({uid}) makes no curve", entry.name))
    }
}

fn check_tools(ctx: &CheckContext<'_>, tools: &[SplitTool], cut: Option<BodyUid>) -> Result<(), String> {
    if tools.is_empty() {
        return Err("no cutting element".to_owned());
    }
    for tool in tools {
        let named = usize::from(tool.plane.is_some())
            + usize::from(tool.body.is_some())
            + usize::from(tool.curve.is_some())
            + usize::from(tool.point.is_some());
        if named != 1 {
            return Err("a cutting element is a plane, a body, a curve or a point".to_owned());
        }
        if let Some(plane) = &tool.plane {
            plane
                .check(ctx, Want::Plane)
                .or_else(|_| plane.check(ctx, Want::Face))?;
        }
        if let Some(body) = tool.body {
            if Some(body) == cut {
                return Err("an element cannot cut itself".to_owned());
            }
            ctx.body(body)?;
        }
        if let Some(curve) = tool.curve {
            makes_curve(ctx, curve)?;
        }
        if let Some(point) = &tool.point {
            point.check(ctx, Want::Point)?;
        }
    }
    Ok(())
}

impl FeatureInfo for SplitDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.body(self.body);
        tool_references(&self.tools, &mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        ctx.body(self.body)?;
        check_tools(ctx, &self.tools, Some(self.body))
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl FeatureInfo for SplitCurveDef {
    fn references(&self) -> References {
        let mut references = References::default();
        references.features.insert(self.curve);
        tool_references(&self.tools, &mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        makes_curve(ctx, self.curve)?;
        check_tools(ctx, &self.tools, None)
    }
}

/// What a tool holds while the kernel borrows it.
enum Held<S> {
    Plane([f64; 3], [f64; 3]),
    Faces(S),
    Curve(Vec<PathCurve>),
    Point([f64; 3]),
}

/// The element cut by the tools.
fn cut<K: Kernel>(
    ctx: &mut EvalContext<'_, K>,
    tools: &[SplitTool],
    element: SplitElement<'_, K::Shape>,
    rest: bool,
) -> Result<K::Shape, String> {
    let mut held = Vec::with_capacity(tools.len());
    for tool in tools {
        let item = if let Some(reference) = &tool.plane {
            let plane = ctx.plane(reference)?;
            let normal = unit(cross(plane.x_axis, plane.y_axis)).ok_or("a plane without normal")?;
            Held::Plane(plane.origin, normal)
        } else if let Some(uid) = tool.body {
            Held::Faces(ctx.body(uid)?)
        } else if let Some(uid) = tool.curve {
            Held::Curve(ctx.feature_curve(uid)?.to_vec())
        } else if let Some(reference) = &tool.point {
            Held::Point(ctx.point(reference)?)
        } else {
            return Err("a cutting element is missing".to_owned());
        };
        held.push((item, tool.other));
    }
    let cuts: Vec<SplitCut<'_, K::Shape>> = held
        .iter()
        .map(|(item, other)| SplitCut {
            knife: match item {
                Held::Plane(origin, normal) => SplitKnife::Plane {
                    origin: *origin,
                    normal: *normal,
                },
                Held::Faces(shape) => SplitKnife::Faces(shape),
                Held::Curve(path) => SplitKnife::Curve(path),
                Held::Point(p) => SplitKnife::Point(*p),
            },
            other: *other,
        })
        .collect();
    ctx.kernel
        .split_element(ctx.uid, element, &cuts, rest)
        .map_err(|e| e.to_string())
}

impl<K: Kernel> Evaluate<K> for SplitDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let shape = ctx.body(self.body)?;
        let result = cut(ctx, &self.tools, SplitElement::Shape(&shape), self.rest)?;
        let solid = matches!(ctx.kernel.body_kind(&shape), Ok(BodyKind::Solid));
        // a solid is cut where it is, a surface gives a new one
        let kept = if solid && !self.rest {
            self.body
        } else {
            ctx.new_body()
        };
        let mut output = FeatureOutput {
            tool: Some(result.clone()),
            ..FeatureOutput::default()
        };
        output.changes.push(BodyChange::Set(kept, result));
        Ok(output)
    }
}

impl<K: Kernel> Evaluate<K> for SplitCurveDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let wire: Vec<PathCurve> = ctx.feature_curve(self.curve)?.to_vec();
        let result = cut(ctx, &self.tools, SplitElement::Curve(&wire), self.rest)?;
        let pieces: Vec<Curve3> = ctx
            .kernel
            .all_curves(&result)
            .map_err(|e| e.to_string())?;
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
