// SPDX-License-Identifier: MIT
//! Modeleta Stroke (Modeleta): a single-line font of the program's own, set as
//! real lines and arcs, so that a text in it is the same in a PDF, an SVG and a
//! DXF, needs no font file and can be milled as it is drawn. The glyphs are in
//! `third_party/fonts/modeleta-stroke/ModeletaStroke.json` on a grid where the
//! capitals are 100 high.

use std::collections::HashMap;
use std::f64::consts::TAU;
use std::sync::OnceLock;

use mitcad_model::drawing::annotate_def::TextFormat;

use super::P2;
use super::sheet::{Group, Item, Pen};

/// The embedded font file.
const FILE: &str = include_str!("../../../third_party/fonts/modeleta-stroke/ModeletaStroke.json");

/// The height of the capitals on the font's grid.
const CAP: f64 = 100.0;

enum Seg {
    Line(P2, P2),
    /// Centre, radius, from and to in degrees; `to < from` runs clockwise.
    Arc(P2, f64, f64, f64),
    Spline([P2; 4]),
    Dot(P2),
}

struct Glyph {
    advance: f64,
    paths: Vec<Vec<Seg>>,
}

fn font() -> &'static HashMap<char, Glyph> {
    static FONT: OnceLock<HashMap<char, Glyph>> = OnceLock::new();
    FONT.get_or_init(|| {
        let root: serde_json::Value = serde_json::from_str(FILE).unwrap_or_default();
        let mut glyphs = HashMap::new();
        let Some(map) = root["glyphs"].as_object() else {
            return glyphs;
        };
        let point = |v: &serde_json::Value| -> Option<P2> { Some([v[0].as_f64()?, v[1].as_f64()?]) };
        for (key, value) in map {
            let Some(c) = key.chars().next() else { continue };
            let mut paths = Vec::new();
            for path in value["paths"].as_array().into_iter().flatten() {
                let mut segs = Vec::new();
                for s in path.as_array().into_iter().flatten() {
                    let seg = match s["t"].as_str() {
                        Some("line") => point(&s["p"][0]).zip(point(&s["p"][1])).map(|(a, b)| Seg::Line(a, b)),
                        Some("arc") => point(&s["c"]).zip(s["r"].as_f64()).zip(s["a0"].as_f64().zip(s["a1"].as_f64()))
                            .map(|((c, r), (a0, a1))| Seg::Arc(c, r, a0, a1)),
                        Some("spline") => {
                            let p: Vec<P2> = (0..4).filter_map(|i| point(&s["p"][i])).collect();
                            <[P2; 4]>::try_from(p).ok().map(Seg::Spline)
                        }
                        Some("dot") => point(&s["p"][0]).map(Seg::Dot),
                        _ => None,
                    };
                    segs.extend(seg);
                }
                paths.push(segs);
            }
            glyphs.insert(c, Glyph { advance: value["advance"].as_f64().unwrap_or(60.0), paths });
        }
        glyphs
    })
}

/// Whether the font has a character.
pub fn has(c: char) -> bool {
    font().contains_key(&c)
}

/// The advance of a character in capital heights.
pub fn advance(c: char) -> f64 {
    font().get(&c).map_or(0.6, |g| g.advance / CAP)
}

/// How wide a text is when the capitals are `height` tall.
pub fn text_width(text: &str, height: f64) -> f64 {
    text.chars().map(advance).sum::<f64>() * height
}

/// Draws a text with its baseline starting at `(x, y)` into the group: lines and
/// arcs (a leaned text as lines throughout, since an arc leaned is no arc);
/// bold in the extra thick pen, else the thick one, an underline and a strike-through as lines.
pub fn draw_text(g: &mut Group, text: &str, x: f64, y: f64, height: f64, format: TextFormat) {
    let pen = if format.bold { Pen::ExtraThick } else { Pen::Thick };
    let k = height / CAP;
    let lean = if format.italic { 0.2 } else { 0.0 };
    let put = |origin: f64, p: P2| [x + origin + (p[0] + lean * p[1]) * k, y + p[1] * k];
    let mut pen_x = 0.0;
    for c in text.chars() {
        if let Some(glyph) = font().get(&c) {
            let origin = pen_x;
            for path in &glyph.paths {
                for seg in path {
                    match seg {
                        Seg::Line(a, b) => g.line(pen, put(origin, *a), put(origin, *b)),
                        Seg::Arc(c, r, a0, a1) if lean == 0.0 => {
                            let (from, to) = if a1 >= a0 { (*a0, *a1) } else { (*a1, *a0) };
                            g.items.push(Item::Arc {
                                pen,
                                center: put(origin, *c),
                                radius: r * k,
                                start: from.to_radians(),
                                end: to.to_radians(),
                            });
                        }
                        Seg::Arc(c, r, a0, a1) => {
                            let pieces = (((a1 - a0).abs() / 6.0).ceil() as usize).max(2);
                            let points = (0..=pieces)
                                .map(|i| {
                                    let t = (a0 + (a1 - a0) * i as f64 / pieces as f64).to_radians();
                                    put(origin, [c[0] + r * t.cos(), c[1] + r * t.sin()])
                                })
                                .collect();
                            g.items.push(Item::Polyline { pen, points, closed: false });
                        }
                        Seg::Spline(p) => {
                            let points = (0..=16)
                                .map(|i| {
                                    let (t, u) = (f64::from(i) / 16.0, 1.0 - f64::from(i) / 16.0);
                                    let f = |k: usize| {
                                        u * u * u * p[0][k] + 3.0 * u * u * t * p[1][k] + 3.0 * u * t * t * p[2][k] + t * t * t * p[3][k]
                                    };
                                    put(origin, [f(0), f(1)])
                                })
                                .collect();
                            g.items.push(Item::Polyline { pen, points, closed: false });
                        }
                        Seg::Dot(p) => g.items.push(Item::Arc {
                            pen,
                            center: put(origin, *p),
                            radius: 2.5 * k,
                            start: 0.0,
                            end: TAU,
                        }),
                    }
                }
            }
        }
        pen_x += advance(c) * height + format.spacing_mm(height);
    }
    for (on, level) in [(format.underline, -0.18), (format.strike, 0.35)] {
        if on {
            g.line(pen, [x, y + level * height], [x + pen_x, y + level * height]);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::textbox::{BoxSpec, lay_out};
    use mitcad_model::drawing::annotate_def::{TextAlign, TextFont};

    fn laid(plain: &str, format: TextFormat, width: Option<f64>) -> crate::textbox::BoxLaid {
        lay_out(&BoxSpec {
            at: [0.0, 0.0],
            width,
            paragraphs: &[],
            plain,
            format,
            height: 10.0,
            color: None,
            align: TextAlign::Left,
            class: "text",
            id: None,
        })
    }

    #[test]
    fn the_font_has_what_a_drawing_needs() {
        for c in "ABCXYZabcxyz0123456789.,:;-+=/()[]<>%&@#Ø±°ÁČĎÉĚÍŇÓŘŠŤÚŮÝŽáčďéěíňóřšťúůýž?!".chars() {
            assert!(has(c), "{c}");
        }
    }

    #[test]
    fn a_text_in_the_font_is_lines_and_arcs_of_its_own_width() {
        let format = TextFormat { font: TextFont::Stroke, ..TextFormat::default() };
        let boxed = laid("Ahoj 12", format, None);
        let items = &boxed.groups[0].items;
        assert!(!items.iter().any(|i| matches!(i, Item::Text { .. })), "no font text");
        assert!(items.iter().any(|i| matches!(i, Item::Line { .. })));
        assert!(items.iter().any(|i| matches!(i, Item::Arc { .. })));
        let want = text_width("Ahoj 12", 10.0);
        assert!((boxed.bounds.width() - want).abs() < 1e-9, "{} {want}", boxed.bounds.width());
        // Bold in the extra thick pen, leaned as lines only.
        let bold = laid("O", TextFormat { bold: true, ..format }, None);
        assert!(bold.groups[0].items.iter().all(|i| !matches!(i, Item::Line { pen, .. } | Item::Arc { pen, .. } if *pen == Pen::Thick)));
        let leaned = laid("O", TextFormat { italic: true, ..format }, None);
        assert!(!leaned.groups[0].items.iter().any(|i| matches!(i, Item::Arc { .. })));
        // A sign the font lacks is drawn as lines; a letter it lacks comes from another font.
        let signs = laid("⌀5 λ", format, None);
        assert!(signs.groups.iter().any(|g| g.items.iter().any(|i| matches!(i, Item::Arc { .. }))));
        // It wraps at a given width.
        let narrow = laid("Ahoj svete ahoj svete", format, Some(40.0));
        assert!(narrow.bounds.height() > laid("Ahoj", format, None).bounds.height());
    }
}
