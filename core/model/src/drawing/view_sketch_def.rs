// SPDX-License-Identifier: MIT
//! A sketch drawn in a drawing's view (Modeleta, docs/VYKRESY-NACRT.md): a
//! layer of the view that is a sketch of the kernel's general sketch, with
//! constraints and dimensions, kept in the drawing and not in the part.
//!
//! The coordinates are the view's (model mm), as those of the view's
//! [`SketchItem`]s are, so that the layer moves, scales and turns with the
//! view. A dimension's value is a plain number here: a drawing has no
//! parameter table. To edit, [`ViewSketch::edit`] gives the sketch the
//! parameters of its dimensions for as long as the edit lasts and keeps
//! their values after it.

use serde::{Deserialize, Serialize};

use mitcad_model_base::ids::{EntityUid, FeatureUid};
use mitcad_model_base::parameters::{ParamId, Parameters};
use mitcad_model_base::values::{ValueInput, resolve_value};
use mitcad_sketch::def::SketchDef;
use mitcad_sketch::edit::{EditReport, SketchEdit};
use mitcad_sketch::EntityKind;
use mitcad_sketch::solve::SketchStatus;

use super::P2;
use super::annotate_def::{PenPattern, PenWidth, SketchItem, SketchPen, TextFormat};

/// The ids of the items a layer draws: from here, a block of 4096 for each
/// layer, so that they never meet the annotation ids (which count up from
/// 1) however a layer grows.
pub const ITEM_BASE: u32 = 1_000_000;
pub const ITEM_BLOCK: u32 = 4096;

/// The owner the dimensions' parameters have while a layer is edited.
const OWNER: FeatureUid = FeatureUid(1);

/// One layer of a view that is a sketch.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ViewSketch {
    /// Its number in its view (from 1); the lines it draws are numbered
    /// from `ITEM_BASE + id * ITEM_BLOCK`.
    pub id: u32,
    pub name: String,
    /// Not drawn when false.
    #[serde(default = "yes", skip_serializing_if = "is_true")]
    pub visible: bool,
    /// Not edited when true.
    #[serde(default, skip_serializing_if = "is_false")]
    pub locked: bool,
    pub sketch: SketchDef<f64>,
    /// The pens chosen for single curves (by the curve's number); the
    /// others are drawn with the thin continuous pen.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub pens: Vec<CurvePen>,
    /// The annotation id each curve is drawn as, `[curve, id]`, taken from
    /// the drawing's own count when the curve is made, so that what is drawn
    /// last has the highest id as it does everywhere else.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub ids: Vec<[u32; 2]>,
}

/// The pen chosen for one curve of a layer.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CurvePen {
    pub curve: u32,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub width: Option<PenWidth>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub pattern: Option<PenPattern>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub color: Option<[u8; 3]>,
}

impl CurvePen {
    /// The pen it is, on top of `base`.
    pub fn on(&self, base: SketchPen) -> SketchPen {
        SketchPen {
            width: self.width.unwrap_or(base.width),
            pattern: self.pattern.unwrap_or(base.pattern),
            color: self.color.or(base.color),
        }
    }
}

fn yes() -> bool {
    true
}

fn is_true(v: &bool) -> bool {
    *v
}

fn is_false(v: &bool) -> bool {
    !*v
}

impl ViewSketch {
    pub fn new(id: u32, name: &str) -> Self {
        Self {
            id,
            name: name.to_owned(),
            visible: true,
            locked: false,
            sketch: SketchDef::default(),
            pens: Vec::new(),
            ids: Vec::new(),
        }
    }

    /// The sketch with its dimensions' parameters, for the solver.
    /// The sketch with a parameter for each dimension's value, as the
    /// editor and the `sketch` query take it.
    pub fn opened(&self) -> Result<(SketchDef, Parameters), String> {
        let mut params = Parameters::default();
        let def = self.sketch.map_params(&mut |slot, value: &f64| {
            resolve_value(
                &mut params,
                slot,
                &ValueInput::Number(*value),
                OWNER,
                "view sketch",
                None,
            )
            .map(|(id, _)| id)
            .map_err(|e| e.to_string())
        })?;
        Ok((def, params))
    }

    /// What the solver says of the sketch now: its remaining degrees of
    /// freedom, what is determined, what contradicts or repeats.
    pub fn status(&self) -> Result<SketchStatus, String> {
        let (def, mut params) = self.opened()?;
        let edit = SketchEdit::new(def, &mut params, OWNER, &self.name);
        Ok(edit.solved()?.status)
    }

    /// Edits the sketch: `change` gets the edit, then the sketch is solved
    /// and stored with the dimensions' new values. A sketch that no longer
    /// solves rejects the change (the layer is left as it was).
    pub fn edit<R>(
        &mut self,
        change: impl FnOnce(&mut SketchEdit) -> Result<R, String>,
    ) -> Result<R, String> {
        self.edit_reported(change).map(|(result, _)| result)
    }

    /// [`ViewSketch::edit`] with what the edit made and removed.
    pub fn edit_reported<R>(
        &mut self,
        change: impl FnOnce(&mut SketchEdit) -> Result<R, String>,
    ) -> Result<(R, EditReport), String> {
        let (def, mut params) = self.opened()?;
        let mut edit = SketchEdit::new(def, &mut params, OWNER, &self.name);
        let result = change(&mut edit)?;
        let (def, report) = edit.finish()?;
        self.sketch = def.map_params(&mut |_, id: &ParamId| {
            params
                .value(*id)
                .ok_or_else(|| "a dimension lost its value".to_owned())
        })?;
        Ok((result, report))
    }

    /// The curve a drawn item with id `id` is.
    pub fn curve_of(&self, id: u32) -> Option<u32> {
        self.ids.iter().find(|p| p[1] == id).map(|p| p[0])
    }

    /// Chooses a pen for a curve: what is given changes, the rest stays
    /// (`color`: `Some(None)` is the sheet's ink again).
    pub fn set_pen(
        &mut self,
        curve: u32,
        width: Option<PenWidth>,
        pattern: Option<PenPattern>,
        color: Option<Option<[u8; 3]>>,
    ) {
        let at = match self.pens.iter().position(|p| p.curve == curve) {
            Some(at) => at,
            None => {
                self.pens.push(CurvePen {
                    curve,
                    width: None,
                    pattern: None,
                    color: None,
                });
                self.pens.len() - 1
            }
        };
        let pen = &mut self.pens[at];
        if let Some(width) = width {
            pen.width = Some(width);
        }
        if let Some(pattern) = pattern {
            pen.pattern = Some(pattern);
        }
        if let Some(color) = color {
            pen.color = color;
        }
    }

    /// The ids its items have: their own where they have one.
    pub fn item_ids(&self) -> impl Iterator<Item = u32> + '_ {
        self.ids.iter().map(|p| p[1])
    }

    /// What it draws now: its lines and arcs (circles as arcs of a whole
    /// turn) as the view's [`SketchItem`]s, numbered from its block of ids. The
    /// construction curves are left out. The positions are the stored
    /// solution.
    pub fn items_at(&self, pen: SketchPen, scale: f64) -> Vec<SketchItem> {
        let mut items = self.items(pen);
        for item in &mut items {
            if let SketchItem::Text { height, .. } = item {
                *height = height.map(|h| h * scale);
            }
        }
        items
    }

    pub fn items(&self, pen: SketchPen) -> Vec<SketchItem> {
        let at = |id: EntityUid| -> Option<P2> {
            match self.sketch.entity(id).map(|e| &e.kind) {
                Some(EntityKind::Point { at }) => Some(*at),
                _ => None,
            }
        };
        let mut items = Vec::new();
        let mut next = ITEM_BASE + self.id * ITEM_BLOCK;
        let pen_of = |curve: u32| {
            self.pens
                .iter()
                .rev()
                .find(|p| p.curve == curve)
                .map_or(pen, |p| p.on(pen))
        };
        // A curve's own id; a layer written without them numbers its curves
        // in a block of its own.
        let own = |curve: u32| self.ids.iter().find(|p| p[0] == curve).map(|p| p[1]);
        let mut take = |curve: u32| {
            own(curve).unwrap_or_else(|| {
                let id = next;
                next += 1;
                id
            })
        };
        // The solved shapes of the curves that are neither straight nor round
        // (splines, ellipses): the sheet draws them as chains of short lines
        // under the curve's one id.
        let other = |kind: &EntityKind| {
            !matches!(
                kind,
                EntityKind::Point { .. }
                    | EntityKind::Line { .. }
                    | EntityKind::Circle { .. }
                    | EntityKind::Arc { .. }
            )
        };
        let solved = self
            .sketch
            .entities
            .iter()
            .any(|e| !e.construction && other(&e.kind))
            .then(|| {
                let (def, mut params) = self.opened().ok()?;
                let edit = SketchEdit::new(def, &mut params, OWNER, &self.name);
                edit.solved().ok()
            })
            .flatten();
        for entity in &self.sketch.entities {
            if entity.construction {
                continue;
            }
            match &entity.kind {
                EntityKind::Line { start, end, .. } => {
                    if let (Some(from), Some(to)) = (at(*start), at(*end)) {
                        items.push(SketchItem::Line {
                            id: take(entity.id.0),
                            from,
                            to,
                            pen: pen_of(entity.id.0), rectangle: None, refs: Vec::new() });
                    }
                }
                EntityKind::Circle { center, radius, .. } => {
                    if let Some(center) = at(*center) {
                        items.push(SketchItem::Arc {
                            id: take(entity.id.0),
                            center,
                            radius: *radius,
                            start: 0.0,
                            end: std::f64::consts::TAU,
                            pen: pen_of(entity.id.0), refs: Vec::new() });
                    }
                }
                EntityKind::Arc { center, start, end } => {
                    if let (Some(c), Some(s), Some(e)) = (at(*center), at(*start), at(*end)) {
                        let angle = |p: P2| (p[1] - c[1]).atan2(p[0] - c[0]);
                        let (a, b) = (angle(s), angle(e));
                        items.push(SketchItem::Arc {
                            id: take(entity.id.0),
                            center: c,
                            radius: (s[0] - c[0]).hypot(s[1] - c[1]),
                            start: a,
                            end: if b > a { b } else { b + std::f64::consts::TAU },
                            pen: pen_of(entity.id.0), refs: Vec::new() });
                    }
                }
                EntityKind::Point { .. } => {}
                _ => {
                    if let Some(curve) = solved.as_ref().and_then(|s| s.curves.get(&entity.id)) {
                        let (t0, t1) = curve.domain();
                        let points = curve.sample(t0, t1);
                        let id = take(entity.id.0);
                        for pair in points.windows(2) {
                            items.push(SketchItem::Line {
                                id,
                                from: pair[0],
                                to: pair[1],
                                pen: pen_of(entity.id.0), rectangle: None, refs: Vec::new() });
                        }
                    }
                }
            }
        }
        // Its texts as the drawing's own texts, which the sheet prints with
        // its fonts. Their height is in paper mm: the view's mm here, so the
        // caller scales it (`ViewSketch::items_at`).
        for text in &self.sketch.texts {
            items.push(SketchItem::Text {
                id: take(text.id.0),
                text: text.text.clone(),
                at: text.at,
                height: Some(text.height),
                style: Default::default(),
                color: pen.color,
                format: TextFormat { bold: text.bold, italic: text.italic, ..Default::default() },
                rich: Vec::new(),
                width: None,
            });
        }
        items
    }
}
