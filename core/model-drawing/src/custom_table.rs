// SPDX-License-Identifier: MIT
//! A custom table of a sheet laid out (mitcad#5430, Custom Table): its
//! border and its cells' lines in the drawing's thin line, each cell's text
//! in its style at its alignment, the lines of a text stacked as a note's
//! and their block in the middle of the cell's height. A text keeps the
//! table's text height: one wider than its cell runs over the cell's edge
//! until its column is widened. The table's definition is the model's
//! (`mitcad_model::drawing::custom_table_def`).

use super::P2;
use super::sheet::{Anchor, Group, Item, Pen};
use super::tables::CellAlign;
use mitcad_model::drawing::annotate_def::TextFormat;
use mitcad_model::drawing::custom_table_def::{CustomTable, cell_colour};

/// How far a text at the left or the right of its cell stands off the
/// cell's edge, mm (as a title block field's, mitcad#4505).
pub const CELL_PADDING: f64 = 1.5;
/// The pitch of a cell's lines per height of capitals (a note's).
const LINE_PITCH: f64 = 1.6;

/// A table's borders on the sheet: `x` its columns' from left to right,
/// `y` its rows' from top to bottom (sheet mm, `y` falling).
#[derive(Debug, Clone, PartialEq)]
pub struct Edges {
    pub x: Vec<f64>,
    pub y: Vec<f64>,
}

/// Where a table whose upper left corner is `at` has its borders.
pub fn edges(table: &CustomTable, at: P2) -> Edges {
    let mut x = vec![at[0]];
    for c in &table.columns {
        x.push(x.last().copied().unwrap_or(at[0]) + c.width);
    }
    let mut y = vec![at[1]];
    for r in &table.rows {
        y.push(y.last().copied().unwrap_or(at[1]) - r.height);
    }
    Edges { x, y }
}

/// The cell under a sheet point, its row and column; None outside the
/// table.
pub fn cell_at(table: &CustomTable, at: P2, p: P2) -> Option<(usize, usize)> {
    let e = edges(table, at);
    let column = e.x.windows(2).position(|w| p[0] >= w[0] && p[0] <= w[1])?;
    let row = e.y.windows(2).position(|w| p[1] <= w[0] && p[1] >= w[1])?;
    Some((row, column))
}

/// The table's groups (`custom-table`, `A<id>`): its upper left corner at
/// `at`, its texts `height` high but where a cell says otherwise. The first
/// has its lines and its plain texts; the others its filled cells and the
/// texts of another font or colour (CADCAT), in the order they are drawn.
pub fn lay_out(id: u32, table: &CustomTable, at: P2, height: f64) -> Vec<Group> {
    let group = || {
        let mut g = Group::new("custom-table");
        g.id = Some(format!("A{id}"));
        g
    };
    let mut g = group();
    let mut fills: Vec<Group> = Vec::new();
    let mut looks: Vec<Group> = Vec::new();
    let e = edges(table, at);
    let (left, right) = (e.x[0], e.x[e.x.len() - 1]);
    let (top, bottom) = (e.y[0], e.y[e.y.len() - 1]);
    g.rect(Pen::Thin, [left, bottom], [right, top]);
    for x in &e.x[1..e.x.len() - 1] {
        g.line(Pen::Thin, [*x, bottom], [*x, top]);
    }
    for y in &e.y[1..e.y.len() - 1] {
        g.line(Pen::Thin, [left, *y], [right, *y]);
    }
    for (r, row) in table.rows.iter().enumerate() {
        let middle = (e.y[r] + e.y[r + 1]) / 2.0;
        for (c, cell) in row.cells.iter().enumerate() {
            if let Some(ink) = cell.fill.as_deref().and_then(cell_colour) {
                let at = fills.iter().position(|f| f.ink == Some(ink)).unwrap_or_else(|| {
                    let mut f = group();
                    f.ink = Some(ink);
                    fills.push(f);
                    fills.len() - 1
                });
                fills[at].items.push(Item::Fill {
                    points: vec![
                        [e.x[c], e.y[r + 1]],
                        [e.x[c + 1], e.y[r + 1]],
                        [e.x[c + 1], e.y[r]],
                        [e.x[c], e.y[r]],
                    ],
                });
            }
            let lines: Vec<&str> = cell.text.lines().map(str::trim_end).collect();
            if lines.iter().all(|l| l.trim().is_empty()) {
                continue;
            }
            let (x, anchor) = match table.align_of(r, c) {
                CellAlign::Left => (e.x[c] + CELL_PADDING, Anchor::Start),
                CellAlign::Center => ((e.x[c] + e.x[c + 1]) / 2.0, Anchor::Middle),
                CellAlign::Right => (e.x[c + 1] - CELL_PADDING, Anchor::End),
            };
            let height = cell.height.unwrap_or(height);
            let ink = cell.color.as_deref().and_then(cell_colour);
            let format = TextFormat {
                font: cell.font,
                ..TextFormat::default()
            };
            let into = if ink.is_none() && format.is_plain() {
                &mut g
            } else {
                let at = looks
                    .iter()
                    .position(|l| l.ink == ink && l.text_format == format)
                    .unwrap_or_else(|| {
                        let mut l = group();
                        l.ink = ink;
                        l.text_format = format;
                        looks.push(l);
                        looks.len() - 1
                    });
                &mut looks[at]
            };
            // The block of lines from its first line's capitals to its
            // last line's baseline, in the middle of the row.
            let block = height + (lines.len() - 1) as f64 * height * LINE_PITCH;
            let first = middle + block / 2.0 - height;
            for (i, line) in lines.iter().enumerate() {
                if line.trim().is_empty() {
                    continue;
                }
                into.text_in_style(
                    [x, first - i as f64 * height * LINE_PITCH],
                    height,
                    0.0,
                    anchor,
                    *line,
                    cell.style,
                );
            }
        }
    }
    fills.push(g);
    fills.append(&mut looks);
    fills
}
