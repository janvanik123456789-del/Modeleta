// SPDX-License-Identifier: MIT
//! A DXF file read into a drawing's empty view (CADCAT): `import_drawing_dxf`.
//!
//! The file's lines, arcs, circles, polylines (already split into lines and
//! arcs by the reader), ellipses, splines (both as short lines), points (left
//! out) and texts become the view's own lines, arcs and texts
//! ([`SketchItem`]), in the view's coordinates, so that they move, scale and
//! turn with it. The view must be an empty one ([`Subject::Empty`]); its area
//! is taken from the drawing's extent.

use serde::Deserialize;
use serde_json::{Value, json};

use super::ApiError;
use mitcad_dxf::{Geometry, Point2};
use mitcad_model::Document;
use mitcad_model::kernel::Kernel;
use mitcad_model_drawing::annotate::{SketchItem, SketchPen};
use mitcad_model_drawing::def::Subject;

/// An import is refused past this many items: a file of thousands of
/// lines is not a drawing the tree and the sheet can follow.
const MAX_ITEMS: usize = 20_000;

/// `import_drawing_dxf`: a DXF file's entities as the lines, arcs and texts
/// of an empty view.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct ImportDxfCommand {
    drawing: String,
    /// An empty view of the drawing.
    view: u32,
    /// The `.dxf` file.
    path: String,
    /// The unit of a file that names none (`mm` by default).
    #[serde(default)]
    unit: Option<String>,
    /// Only the entities on these layers; all when left out.
    #[serde(default)]
    layers: Option<Vec<String>>,
}

pub(super) trait DrawingDxfOps<K: Kernel> {
    fn import_drawing_dxf(&mut self, c: ImportDxfCommand) -> Result<Value, ApiError>;
}

fn dxf_unit(unit: Option<&str>) -> Result<mitcad_dxf::Units, ApiError> {
    use mitcad_dxf::Units;
    Ok(match unit.unwrap_or("mm") {
        "mm" => Units::Millimeters,
        "cm" => Units::Centimeters,
        "m" => Units::Meters,
        "in" => Units::Inches,
        "ft" => Units::Feet,
        other => {
            return Err(ApiError(format!(
                "unknown drawing unit “{other}” (mm, cm, m, in, ft)"
            )));
        }
    })
}

/// The segments of a curve sampled at `points`, as lines.
fn polyline(points: &[Point2], items: &mut Vec<(Piece, [f64; 2])>) {
    for pair in points.windows(2) {
        let (a, b) = ([pair[0].x, pair[0].y], [pair[1].x, pair[1].y]);
        if (a[0] - b[0]).hypot(a[1] - b[1]) > 1e-9 {
            items.push((Piece::Line(a, b), a));
        }
    }
}

/// An item before it has an id.
enum Piece {
    Line([f64; 2], [f64; 2]),
    Arc([f64; 2], f64, f64, f64),
    Text(String, [f64; 2], f64),
}

impl<K: Kernel> DrawingDxfOps<K> for Document<K> {
    fn import_drawing_dxf(&mut self, c: ImportDxfCommand) -> Result<Value, ApiError> {
        let old = self.find_drawing(&c.drawing)?.clone();
        let (si, view) = old
            .find_view(c.view)
            .ok_or_else(|| ApiError(format!("{} has no view {}", old.name, c.view)))?;
        if !matches!(view.subject, Some(Subject::Empty { .. })) {
            return Err(ApiError(format!(
                "view {} is not an empty view: a DXF file goes into an empty one",
                c.view
            )));
        }
        let scale = view.scale.unwrap_or(1.0);
        let unitless = dxf_unit(c.unit.as_deref())?;
        let mut file = mitcad_model::reader_guard::catch_panic(
            &c.path,
            || mitcad_dxf::read_file(&c.path).map_err(|e| ApiError(format!("{}: {e}", c.path))),
            ApiError,
        )?
        .to_millimeters(unitless);
        if let Some(layers) = &c.layers {
            let used = file.used_layers();
            if let Some(missing) = layers.iter().find(|l| !used.iter().any(|(n, _)| n == *l)) {
                return Err(ApiError(format!(
                    "{} has nothing on a layer {missing}",
                    c.path
                )));
            }
            file = file.on_layers(layers);
        }
        let mut pieces: Vec<(Piece, [f64; 2])> = Vec::new();
        let mut warnings = file.warnings.clone();
        let mut skipped = 0usize;
        for entity in &file.entities {
            match &entity.geometry {
                Geometry::Line { start, end } => polyline(&[*start, *end], &mut pieces),
                Geometry::Arc {
                    center,
                    radius,
                    start_angle,
                    end_angle,
                } => pieces.push((
                    Piece::Arc([center.x, center.y], *radius, *start_angle, *end_angle),
                    [center.x, center.y],
                )),
                Geometry::Circle { center, radius } => pieces.push((
                    Piece::Arc(
                        [center.x, center.y],
                        *radius,
                        0.0,
                        std::f64::consts::TAU,
                    ),
                    [center.x, center.y],
                )),
                Geometry::Ellipse { .. } | Geometry::Spline(_) => {
                    polyline(&entity.geometry.extent_points(), &mut pieces);
                }
                Geometry::Text(text) => pieces.push((
                    Piece::Text(
                        text.content.clone(),
                        [text.position.x, text.position.y],
                        text.height,
                    ),
                    [text.position.x, text.position.y],
                )),
                Geometry::Point(_) => skipped += 1,
            }
        }
        if skipped > 0 {
            warnings.push(format!("{skipped} points are left out"));
        }
        if pieces.is_empty() {
            return Err(ApiError(format!("{} holds nothing to draw", c.path)));
        }
        if pieces.len() > MAX_ITEMS {
            return Err(ApiError(format!(
                "{} holds {} lines, arcs and texts: more than the {MAX_ITEMS} a view keeps",
                c.path,
                pieces.len()
            )));
        }
        // Its extent: the entities' own, a text with its height.
        let mut low = [f64::INFINITY; 2];
        let mut high = [f64::NEG_INFINITY; 2];
        for entity in &file.entities {
            for p in entity.geometry.extent_points() {
                low = [low[0].min(p.x), low[1].min(p.y)];
                high = [high[0].max(p.x), high[1].max(p.y)];
            }
        }
        if !(low[0].is_finite() && high[0].is_finite() && low[1].is_finite() && high[1].is_finite())
        {
            return Err(ApiError(format!("{} has no extent", c.path)));
        }
        let mut changed = old.clone();
        let mut id = changed.next_annotation_id();
        let first = id;
        let mut items: Vec<SketchItem> = Vec::new();
        for (piece, _) in pieces {
            let item = match piece {
                Piece::Line(from, to) => SketchItem::Line {
                    id,
                    from,
                    to,
                    pen: SketchPen::default(), rectangle: None, refs: Vec::new() },
                Piece::Arc(center, radius, start, end) => {
                    let mut to = end;
                    while to <= start + 1e-12 {
                        to += std::f64::consts::TAU;
                    }
                    SketchItem::Arc {
                        id,
                        center,
                        radius,
                        start,
                        end: to,
                        pen: SketchPen::default(), refs: Vec::new() }
                }
                Piece::Text(text, at, height) => SketchItem::Text {
                    id,
                    text,
                    at,
                    // Paper millimetres: the file's height at the view's scale.
                    height: (height > 0.0).then_some(height * scale),
                    color: None,
                    format: Default::default(),
                    rich: Vec::new(),
                    width: None, style: Default::default() },
            };
            if item.check().is_err() {
                skipped += 1;
                continue;
            }
            items.push(item);
            id += 1;
        }
        let sheet = &mut changed.sheets[si];
        let i = sheet.view_index(c.view).expect("found above");
        sheet.views[i].sketch.extend(items.iter().cloned());
        sheet.views[i].subject = Some(Subject::Empty {
            bounds: [low, high],
        });
        self.set_drawing(
            old.uid,
            format!("Import DXF into view {} of {}", c.view, old.name),
            changed,
        )?;
        let ids: Vec<u32> = (first..id).collect();
        Ok(json!({
            "drawing": old.uid,
            "view": c.view,
            "items": items.len(),
            "annotations": ids,
            "bounds": [low, high],
            "skipped": skipped,
            "warnings": warnings,
        }))
    }
}
