// SPDX-License-Identifier: MIT
//! Project: the classic Projection along a direction (CADCAT). A sketch's curves,
//! the curve of a feature or an edge of a body, projected onto a surface (or
//! a plane) along a direction: a curve.

use serde::{Deserialize, Serialize};

use super::geom_ref::{GeomRef, Want};
use super::intersect::IntersectElement;
use super::path::SketchCurves;
use super::surface_sweeps;
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References};
use crate::ids::{BodyUid, FeatureUid};
use crate::kernel::{Curve3, Kernel};
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;
use mitcad_vec3::{cross, unit};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ProjectEdge {
    pub body: BodyUid,
    /// The edge by name; a surface's boundary edge has none, it is the one
    /// nearest `near`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub near: Option<[f64; 3]>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ProjectDef<P = ParamId> {
    /// What is projected: one of the three.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sketch: Option<SketchCurves>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub curve: Option<FeatureUid>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<ProjectEdge>,
    /// Onto what.
    pub support: IntersectElement,
    /// A line (along it) or a plane (its normal).
    pub direction: GeomRef,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> ProjectDef<P> {
    pub const TYPE: &'static str = "project_curve";
    pub const BASE_NAME: &'static str = "Project";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<ProjectDef<Q>, E> {
        Ok(ProjectDef {
            sketch: self.sketch.clone(),
            curve: self.curve,
            edge: self.edge.clone(),
            support: self.support.clone(),
            direction: self.direction.clone(),
            values: std::marker::PhantomData,
        })
    }
}

impl FeatureInfo for ProjectDef {
    fn references(&self) -> References {
        let mut references = References::default();
        if let Some(sketch) = &self.sketch {
            sketch.add_references(&mut references);
        }
        if let Some(curve) = self.curve {
            references.features.insert(curve);
        }
        if let Some(edge) = &self.edge {
            references.body(edge.body);
        }
        if let Some(body) = self.support.body {
            references.body(body);
        }
        if let Some(plane) = &self.support.plane {
            plane.add_to(&mut references);
        }
        self.direction.add_to(&mut references);
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let given = usize::from(self.sketch.is_some())
            + usize::from(self.curve.is_some())
            + usize::from(self.edge.is_some());
        if given != 1 {
            return Err("project one thing: a sketch, a curve or an edge".to_owned());
        }
        if let Some(sketch) = &self.sketch {
            sketch.check(ctx)?;
        }
        if let Some(curve) = self.curve {
            let entry = ctx.feature(curve)?;
            if !entry.def.makes_curve() {
                return Err(format!("{} ({curve}) makes no curve", entry.name));
            }
        }
        if let Some(edge) = &self.edge {
            ctx.body(edge.body)?;
        }
        match (self.support.body, &self.support.plane) {
            (Some(body), None) => ctx.body(body)?,
            (None, Some(plane)) => plane.check(ctx, Want::Plane)?,
            _ => return Err("the support is a surface, a solid or a plane".to_owned()),
        }
        self.direction
            .check(ctx, Want::Line)
            .or_else(|_| self.direction.check(ctx, Want::Plane))
    }
}

impl<K: Kernel> Evaluate<K> for ProjectDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        let mut curves: Vec<PathCurve> = Vec::new();
        if let Some(sketch) = &self.sketch {
            let frame = ctx.sketch(sketch.sketch)?.frame;
            for chain in surface_sweeps::chains(ctx, sketch, &frame)? {
                curves.extend(chain);
            }
        }
        if let Some(curve) = self.curve {
            curves.extend(ctx.feature_curve(curve)?.iter().cloned());
        }
        // Per piece a name of its own: the kernel names nothing after them.
        for (i, piece) in curves.iter_mut().enumerate() {
            piece.name = format!("c{}", i + 1);
        }
        let direction = match ctx.axis(&self.direction) {
            Ok(axis) => axis.direction,
            Err(_) => {
                let plane = ctx.plane(&self.direction)?;
                cross(plane.x_axis, plane.y_axis)
            }
        };
        let direction = unit(direction).ok_or("the projection has no direction")?;
        // data: the direction; the support (0 a body, or 1, a plane's origin
        // and normal); whether an edge is projected. The shapes: the support
        // body, then the edge's body.
        let mut shapes = Vec::new();
        let mut names = Vec::new();
        let mut data = direction.to_vec();
        if let Some(body) = self.support.body {
            shapes.push(ctx.body(body)?);
            data.extend_from_slice(&[0.0; 7]);
        } else {
            let reference = self.support.plane.as_ref().ok_or("the support is missing")?;
            let plane = ctx.plane(reference)?;
            let normal = unit(cross(plane.x_axis, plane.y_axis)).ok_or("a plane has no normal")?;
            data.push(1.0);
            data.extend_from_slice(&plane.origin);
            data.extend_from_slice(&normal);
        }
        data.push(f64::from(u8::from(self.edge.is_some())));
        if let Some(edge) = &self.edge {
            shapes.push(ctx.body(edge.body)?);
            names.push(edge.edge.clone().unwrap_or_default());
            data.extend_from_slice(&edge.near.unwrap_or_default());
        }
        let parts: Vec<&K::Shape> = shapes.iter().collect();
        let result = ctx
            .kernel
            .curve_projection(&curves, &parts, &names, &data)
            .map_err(|e| e.to_string())?;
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
