// SPDX-License-Identifier: MIT
//! Multi-sections Surface (CADCAT): the classic, through two or more section
//! curves anywhere in space, optionally along guide curves that run through
//! the sections' ends. A section or a guide is a sketch's curves, the curve
//! of a feature or an edge of a body.

use serde::{Deserialize, Serialize};

use super::path::SketchCurves;
use super::project_curve::ProjectEdge;
use super::surface_sweeps;
use super::{CheckContext, EvalContext, Evaluate, FeatureInfo, FeatureOutput, References};
use crate::ids::FeatureUid;
use crate::kernel::Kernel;
use crate::parameters::ParamId;
use crate::sweeps::PathCurve;

/// One of the three.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct LoftCurve {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sketch: Option<SketchCurves>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub curve: Option<FeatureUid>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub edge: Option<ProjectEdge>,
    /// The first or the last section, an edge: the surface goes on from the
    /// faces beside it tangentially.
    #[serde(default, skip_serializing_if = "super::is_false")]
    pub tangent: bool,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MultiLoftDef<P = ParamId> {
    /// In the order the surface runs through them.
    pub sections: Vec<LoftCurve>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub guides: Vec<LoftCurve>,
    /// Closed sections keep the points they start at; else each is turned so
    /// that it lies nearest to the one before it.
    #[serde(default, skip_serializing_if = "super::is_false")]
    pub keep_closing_points: bool,
    /// The definition holds no parameters.
    #[serde(skip)]
    pub values: std::marker::PhantomData<P>,
}

impl<P> MultiLoftDef<P> {
    pub const TYPE: &'static str = "multi_loft";
    pub const BASE_NAME: &'static str = "MultiLoft";

    // Written by hand: there is no parameter to map.
    pub fn map_params<Q, E>(
        &self,
        _f: &mut dyn FnMut(&str, &P) -> Result<Q, E>,
    ) -> Result<MultiLoftDef<Q>, E> {
        Ok(MultiLoftDef {
            sections: self.sections.clone(),
            guides: self.guides.clone(),
            keep_closing_points: self.keep_closing_points,
            values: std::marker::PhantomData,
        })
    }
}

impl LoftCurve {
    fn add_to(&self, references: &mut References) {
        if let Some(sketch) = &self.sketch {
            sketch.add_references(references);
        }
        if let Some(curve) = self.curve {
            references.features.insert(curve);
        }
        if let Some(edge) = &self.edge {
            references.body(edge.body);
        }
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        let given = usize::from(self.sketch.is_some())
            + usize::from(self.curve.is_some())
            + usize::from(self.edge.is_some());
        if given != 1 {
            return Err("a section or a guide is a sketch, a curve or an edge".to_owned());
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
        Ok(())
    }
}

impl FeatureInfo for MultiLoftDef {
    fn references(&self) -> References {
        let mut references = References::default();
        for curve in self.sections.iter().chain(&self.guides) {
            curve.add_to(&mut references);
        }
        references
    }

    fn check(&self, ctx: &CheckContext<'_>) -> Result<(), String> {
        if self.sections.len() < 2 {
            return Err("pick two or more sections".to_owned());
        }
        for (i, section) in self.sections.iter().enumerate() {
            if self.sections[..i].contains(section) {
                return Err(format!("section {} is listed more than once", i + 1));
            }
            section.check(ctx)?;
        }
        for guide in &self.guides {
            guide.check(ctx)?;
        }
        if self.sections.iter().any(|s| s.tangent && s.edge.is_none()) {
            return Err("only a section that is an edge can be held tangent".to_owned());
        }
        Ok(())
    }

    fn creates_bodies(&self) -> bool {
        true
    }
}

impl<K: Kernel> Evaluate<K> for MultiLoftDef {
    fn evaluate(&self, ctx: &mut EvalContext<'_, K>) -> Result<FeatureOutput<K::Shape>, String> {
        // The curves of all elements after each other; per element in `data`
        // how many are its own, or 0 and the point near its edge, whose body
        // follows in `shapes` and name in `names`.
        let mut curves: Vec<PathCurve> = Vec::new();
        let mut shapes = Vec::new();
        let mut names = Vec::new();
        let mut data = vec![
            self.sections.len() as f64,
            self.guides.len() as f64,
            f64::from(u8::from(self.keep_closing_points)),
        ];
        for element in self.sections.iter().chain(&self.guides) {
            if let Some(edge) = &element.edge {
                data.push(0.0);
                data.extend_from_slice(&edge.near.unwrap_or_default());
                data.push(f64::from(u8::from(element.tangent)));
                shapes.push(ctx.body(edge.body)?);
                names.push(edge.edge.clone().unwrap_or_default());
                continue;
            }
            let mut own: Vec<PathCurve> = Vec::new();
            if let Some(sketch) = &element.sketch {
                let frame = ctx.sketch(sketch.sketch)?.frame;
                for chain in surface_sweeps::chains(ctx, sketch, &frame)? {
                    own.extend(chain);
                }
            }
            if let Some(curve) = element.curve {
                own.extend(ctx.feature_curve(curve)?.iter().cloned());
            }
            if own.is_empty() {
                return Err("an element has no curve".to_owned());
            }
            data.push(own.len() as f64);
            data.extend_from_slice(&[0.0; 4]);
            curves.extend(own);
        }
        for (i, piece) in curves.iter_mut().enumerate() {
            piece.name = format!("c{}", i + 1);
        }
        let parts: Vec<&K::Shape> = shapes.iter().collect();
        let sheet = ctx
            .kernel
            .multi_loft(ctx.uid, &curves, &parts, &names, &data)
            .map_err(|e| e.to_string())?;
        surface_sweeps::output(ctx, vec![sheet])
    }
}
