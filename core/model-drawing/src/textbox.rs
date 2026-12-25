// SPDX-License-Identifier: MIT
//! Text boxes (Modeleta): the paragraphs of a drawn text or a view's label
//! laid out on the sheet: broken into lines at the box's width, each line
//! left, centred, right or justified, every run in its own letters. The
//! result is groups of texts, one group for each look (font, weight, slant,
//! underline, strike, colour) so that the writers need to know nothing of
//! boxes, and the lines of the drawing symbols ISO drawings use (the
//! diameter sign, the signs of geometric tolerances, of holes) as vectors
//! in the same place the letters stand: the standard faces of a PDF reader
//! have no such glyphs.
//!
//! Greek letters and the common mathematical signs are written in the
//! Symbol face (`TextFont::Symbol`), which every reader has.

use std::f64::consts::TAU;

use mitcad_model::Characteristic;
use mitcad_model::drawing::annotate_def::{TextAlign, TextFont, TextFormat, TextParagraph};

use super::P2;
use super::annotate::symbol;
use super::compose::Bounds;
use super::sheet::{Anchor, Group, Item, Pen, font_size_of, text_width_of};

/// What a box is laid out from.
pub struct BoxSpec<'a> {
    /// Where the first line's baseline starts on the sheet, mm.
    pub at: P2,
    /// Where lines break, mm; none: at the text's own breaks.
    pub width: Option<f64>,
    /// The paragraphs; when empty, `plain` is the words (a line each) in
    /// `format`.
    pub paragraphs: &'a [TextParagraph],
    pub plain: &'a str,
    pub format: TextFormat,
    /// The height of capitals the runs leave out, mm.
    pub height: f64,
    pub color: Option<[u8; 3]>,
    /// How the plain paragraphs lie.
    pub align: TextAlign,
    pub class: &'static str,
    pub id: Option<String>,
}

/// A box laid out: its groups (the first always there) and its box.
pub struct BoxLaid {
    pub groups: Vec<Group>,
    pub bounds: Bounds,
}

/// Whether a text needs the box's layout: its own paragraphs or width, or
/// signs the faces of a PDF do not have.
pub fn needs_box(plain: &str, paragraphs: &[TextParagraph], width: Option<f64>, format: TextFormat) -> bool {
    !paragraphs.is_empty()
        || width.is_some()
        || format.font == TextFont::Stroke
        || plain.chars().any(|c| special(c, format) != Special::None)
}

#[derive(Clone, Copy, PartialEq)]
struct Style {
    format: TextFormat,
    height: f64,
    color: Option<[u8; 3]>,
}

#[derive(Clone, Copy, PartialEq, Debug)]
enum Special {
    None,
    /// A letter or sign of the Symbol face, by its code there.
    Symbol(u8),
    /// A sign drawn as lines.
    Glyph,
    /// A character of another font of the program.
    Fallback(TextFont),
}

/// The Symbol face's code of a Greek letter or mathematical sign.
pub fn symbol_code(c: char) -> Option<u8> {
    const GREEK: &str = "αβχδεφγηιϕκλμνοπθρστυϖωξψζ";
    const GREEK_CODES: [u8; 27] = [
        0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
        0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7a,
    ];
    if let Some(i) = GREEK.chars().position(|g| g == c) {
        return Some(GREEK_CODES[i]);
    }
    const CAPITALS: &str = "ΑΒΧΔΕΦΓΗΙϑΚΛΜΝΟΠΘΡΣΤΥςΩΞΨΖ";
    const CAPITAL_CODES: [u8; 26] = [
        0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
        0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a,
    ];
    if let Some(i) = CAPITALS.chars().position(|g| g == c) {
        return Some(CAPITAL_CODES[i]);
    }
    Some(match c {
        '≤' => 0xa3,
        '≥' => 0xb3,
        '≠' => 0xb9,
        '≈' => 0xbb,
        '≡' => 0xba,
        '∞' => 0xa5,
        '√' => 0xd6,
        '∂' => 0xb6,
        '∑' => 0xe5,
        '∏' => 0xd5,
        '∫' => 0xf2,
        '∝' => 0xb5,
        '∈' => 0xce,
        '←' => 0xac,
        '↑' => 0xad,
        '→' => 0xae,
        '↓' => 0xaf,
        '↔' => 0xab,
        '⇒' => 0xde,
        '∪' => 0xc8,
        '∩' => 0xc7,
        '∅' => return None,
        _ => return None,
    })
}

/// The Characteristic a symbol stands for (ISO 1101).
fn characteristic(c: char) -> Option<Characteristic> {
    Some(match c {
        '⏤' => Characteristic::Straightness,
        '⏥' | '▱' => Characteristic::Flatness,
        '○' | '◯' => Characteristic::Circularity,
        '⌭' => Characteristic::Cylindricity,
        '⌒' => Characteristic::LineProfile,
        '⌓' => Characteristic::SurfaceProfile,
        '∥' | '⫽' => Characteristic::Parallelism,
        '⟂' | '⊥' => Characteristic::Perpendicularity,
        '∠' => Characteristic::Angularity,
        '⌖' => Characteristic::Position,
        '◎' => Characteristic::Concentricity,
        '⌯' => Characteristic::Symmetry,
        '↗' => Characteristic::CircularRunout,
        '⌰' => Characteristic::TotalRunout,
        _ => return None,
    })
}

/// What a character needs in a face: nothing when the face draws it.
fn special(c: char, format: TextFormat) -> Special {
    if format.font == TextFont::Stroke {
        // The program's own line font: its characters as they are, else the signs
        // drawn as lines, else another font of the program.
        if super::stroke::has(c) {
            return Special::None;
        }
        if drawn_sign(c) {
            return Special::Glyph;
        }
    }
    if let Some(face) = super::fonts::face_for(format)
        && super::fonts::has(face, c)
    {
        return Special::None;
    }
    if let Some(font) = fallback_font(c, format) {
        Special::Fallback(font)
    } else if drawn_sign(c) {
        Special::Glyph
    } else if let Some(code) = symbol_code(c) {
        Special::Symbol(code)
    } else {
        Special::None
    }
}

/// Whether a sign is one the layout draws as lines.
fn drawn_sign(c: char) -> bool {
    characteristic(c).is_some() || matches!(c, '⌀' | '∅' | '⌴' | '⌵' | '↧' | '⌶' | 'Ⓜ' | 'Ⓛ' | 'Ⓕ' | 'Ⓟ' | 'Ⓢ' | 'Ⓣ' | 'Ⓤ')
}

/// Another font of the program that draws a character the text's font does
/// not (the same weight and slant): Droid Sans, then Liberation Sans, Serif, Mono.
fn fallback_font(c: char, format: TextFormat) -> Option<TextFont> {
    let own = super::fonts::face_for(format);
    if own.is_none() && format.font != TextFont::Stroke {
        return None;
    }
    super::fonts::FALLBACKS
        .into_iter()
        .filter(|font| *font != format.font)
        .find(|font| {
            let other = TextFormat { font: *font, ..format };
            super::fonts::face_for(other).is_some_and(|face| Some(face) != own && super::fonts::has(face, c))
        })
}

/// The width of a drawn sign in capital heights.
fn glyph_advance(c: char) -> f64 {
    if characteristic(c).is_some() {
        1.35
    } else if matches!(c, '⌀' | '∅') {
        1.15
    } else if c == '⌶' {
        1.0
    } else {
        1.25
    }
}

#[derive(Clone, Copy, PartialEq)]
enum Kind {
    Word,
    Space,
    Symbol,
    Glyph,
    /// Set in another font of the program, which has the character.
    Alt(TextFont),
}

struct Token {
    kind: Kind,
    text: String,
    style: Style,
    width: f64,
}

fn symbol_format(of: TextFormat) -> TextFormat {
    TextFormat {
        font: TextFont::Symbol,
        ..of
    }
}

fn tokens(paragraph: &[(String, Style)]) -> Vec<Token> {
    let mut out: Vec<Token> = Vec::new();
    for (text, style) in paragraph {
        let mut word = String::new();
        let flush = |word: &mut String, out: &mut Vec<Token>| {
            if !word.is_empty() {
                out.push(Token {
                    kind: Kind::Word,
                    width: text_width_of(word, style.height, style.format),
                    text: std::mem::take(word),
                    style: *style,
                });
            }
        };
        for c in text.chars() {
            match (c, special(c, style.format)) {
                (' ', _) => {
                    flush(&mut word, &mut out);
                    out.push(Token {
                        kind: Kind::Space,
                        text: " ".to_owned(),
                        style: *style,
                        width: text_width_of(" ", style.height, style.format),
                    });
                }
                (_, Special::Glyph) => {
                    flush(&mut word, &mut out);
                    out.push(Token {
                        kind: Kind::Glyph,
                        text: c.to_string(),
                        style: *style,
                        width: glyph_advance(c) * style.height,
                    });
                }
                (_, Special::Fallback(font)) => {
                    flush(&mut word, &mut out);
                    let format = TextFormat { font, ..style.format };
                    out.push(Token {
                        kind: Kind::Alt(font),
                        text: c.to_string(),
                        style: *style,
                        width: text_width_of(&c.to_string(), style.height, format),
                    });
                }
                (_, Special::Symbol(_)) => {
                    flush(&mut word, &mut out);
                    // About 0.6 em in the Symbol face.
                    let format = symbol_format(style.format);
                    out.push(Token {
                        kind: Kind::Symbol,
                        text: c.to_string(),
                        style: *style,
                        width: 0.6 * font_size_of(style.height, format) + style.format.spacing_mm(style.height),
                    });
                }
                _ => word.push(c),
            }
        }
        flush(&mut word, &mut out);
    }
    out
}

struct Line {
    tokens: Vec<Token>,
    width: f64,
    align: TextAlign,
    last: bool,
    /// The height of its tallest letters.
    height: f64,
}

fn trimmed(mut tokens: Vec<Token>) -> (Vec<Token>, f64) {
    while tokens.last().is_some_and(|t| t.kind == Kind::Space) {
        tokens.pop();
    }
    let width = tokens.iter().map(|t| t.width).sum();
    (tokens, width)
}

fn lines_of(spec: &BoxSpec<'_>) -> Vec<Line> {
    let base = Style {
        format: spec.format,
        height: spec.height,
        color: spec.color,
    };
    // The paragraphs as runs in their resolved looks.
    let mut paragraphs: Vec<(TextAlign, Vec<(String, Style)>)> = Vec::new();
    if spec.paragraphs.is_empty() {
        for line in spec.plain.split('\n') {
            paragraphs.push((spec.align, vec![(line.trim_end().to_owned(), base)]));
        }
    } else {
        for paragraph in spec.paragraphs {
            let runs = paragraph
                .runs
                .iter()
                .map(|run| {
                    (
                        run.text.clone(),
                        Style {
                            format: TextFormat {
                                font: run.font.unwrap_or(base.format.font),
                                bold: base.format.bold || run.bold,
                                italic: base.format.italic || run.italic,
                                underline: base.format.underline || run.underline,
                                strike: base.format.strike || run.strike,
                                spacing: run.spacing.unwrap_or(base.format.spacing),
                            },
                            height: run.height.unwrap_or(base.height),
                            color: run.color.or(base.color),
                        },
                    )
                })
                .collect();
            paragraphs.push((paragraph.align, runs));
        }
    }
    let mut lines: Vec<Line> = Vec::new();
    for (align, runs) in paragraphs {
        let first = runs.first().map_or(base.height, |(_, s)| s.height);
        let all = tokens(&runs);
        let mut current: Vec<Token> = Vec::new();
        let mut width = 0.0;
        let mut wrapped = false;
        let finish = |tokens: Vec<Token>, last: bool, lines: &mut Vec<Line>| {
            let (tokens, width) = trimmed(tokens);
            let height = tokens.iter().map(|t| t.style.height).fold(first, f64::max);
            lines.push(Line {
                tokens,
                width,
                align,
                last,
                height,
            });
        };
        for token in all {
            let breaks = spec
                .width
                .is_some_and(|w| token.kind != Kind::Space && width + token.width > w + 1e-9)
                && current.iter().any(|t| t.kind != Kind::Space);
            if breaks {
                finish(std::mem::take(&mut current), false, &mut lines);
                width = 0.0;
                wrapped = true;
            }
            // A line broken at a space does not start with one.
            if token.kind == Kind::Space && current.is_empty() && wrapped {
                continue;
            }
            width += token.width;
            current.push(token);
        }
        finish(current, true, &mut lines);
    }
    lines
}

/// Where a drawn sign's lines go: `(x, y)` the baseline's start, `h` the
/// capital height.
fn draw_glyph(g: &mut Group, c: char, x: f64, y: f64, h: f64) {
    let p = |u: f64, v: f64| [x + u * h, y + v * h];
    if let Some(kind) = characteristic(c) {
        symbol(g, kind, p(0.675, 0.5), 0.95 * h);
        return;
    }
    let circle = |g: &mut Group, centre: P2, r: f64| {
        g.items.push(Item::Arc {
            pen: Pen::Thin,
            center: centre,
            radius: r,
            start: 0.0,
            end: TAU,
        })
    };
    match c {
        // The diameter sign and the empty set: a circle with a slash.
        '⌀' | '∅' => {
            circle(g, p(0.575, 0.5), 0.45 * h);
            g.line(Pen::Thin, p(0.1, -0.08), p(1.05, 1.08));
        }
        // A counterbore: a step cut down into the material.
        '⌴' => {
            g.items.push(Item::Polyline {
                pen: Pen::Thin,
                points: vec![p(0.05, 0.95), p(0.05, 0.0), p(1.1, 0.0), p(1.1, 0.95)],
                closed: false,
            });
            g.items.push(Item::Polyline {
                pen: Pen::Thin,
                points: vec![p(0.35, 0.95), p(0.35, 0.4), p(0.8, 0.4), p(0.8, 0.95)],
                closed: false,
            });
        }
        // A countersink: the cone.
        '⌵' => g.items.push(Item::Polyline {
            pen: Pen::Thin,
            points: vec![p(0.05, 0.95), p(0.6, 0.05), p(1.15, 0.95)],
            closed: false,
        }),
        // A depth: an arrow down onto a line.
        '↧' => {
            g.line(Pen::Thin, p(0.6, 1.0), p(0.6, 0.15));
            g.line(Pen::Thin, p(0.6, 0.15), p(0.35, 0.45));
            g.line(Pen::Thin, p(0.6, 0.15), p(0.85, 0.45));
            g.line(Pen::Thin, p(0.25, 0.0), p(0.95, 0.0));
        }
        // An I-beam: the profile of a rolled section.
        '⌶' => {
            g.line(Pen::Thin, p(0.1, 1.0), p(0.9, 1.0));
            g.line(Pen::Thin, p(0.1, 0.0), p(0.9, 0.0));
            g.line(Pen::Thin, p(0.5, 0.0), p(0.5, 1.0));
        }
        // The modifiers: a circle round their letter.
        'Ⓜ' | 'Ⓛ' | 'Ⓕ' | 'Ⓟ' | 'Ⓢ' | 'Ⓣ' | 'Ⓤ' => {
            circle(g, p(0.625, 0.5), 0.6 * h);
            let letter = match c {
                'Ⓜ' => "M",
                'Ⓛ' => "L",
                'Ⓕ' => "F",
                'Ⓟ' => "P",
                'Ⓢ' => "S",
                'Ⓣ' => "T",
                _ => "U",
            };
            g.items.push(Item::Text {
                at: p(0.625, 0.18),
                height: 0.7 * h,
                angle: 0.0,
                anchor: Anchor::Middle,
                text: letter.to_owned(), face: Default::default() });
        }
        _ => {}
    }
}

/// A piece of a line: letters in one look, or a drawn sign.
enum Seg {
    Text { style: Style, x: f64, y: f64, text: String },
    Glyph { style: Style, c: char, x: f64, y: f64 },
}

/// The group of a look, made when there is none.
fn group_index(
    groups: &mut Vec<(TextFormat, Option<[u8; 3]>, Group)>,
    spec: &BoxSpec<'_>,
    format: TextFormat,
    color: Option<[u8; 3]>,
) -> usize {
    if let Some(i) = groups.iter().position(|(f, c, _)| *f == format && *c == color) {
        return i;
    }
    let mut g = Group::new(spec.class);
    g.id.clone_from(&spec.id);
    g.text_format = format;
    g.ink = color;
    groups.push((format, color, g));
    groups.len() - 1
}

/// Lays a text box out.
pub fn lay_out(spec: &BoxSpec<'_>) -> BoxLaid {
    let lines = lines_of(spec);
    let natural = lines.iter().map(|l| l.width).fold(0.0, f64::max);
    let box_width = spec.width.unwrap_or(natural);
    let mut segs: Vec<Seg> = Vec::new();
    let mut bounds = Bounds::empty();
    let mut y = spec.at[1];
    for (n, line) in lines.iter().enumerate() {
        if n > 0 {
            y -= 1.6 * line.height;
        }
        let justify = line.align == TextAlign::Justify && !line.last && spec.width.is_some();
        let spaces = line.tokens.iter().filter(|t| t.kind == Kind::Space).count();
        let extra = if justify && spaces > 0 {
            (box_width - line.width).max(0.0) / spaces as f64
        } else {
            0.0
        };
        let mut x = spec.at[0]
            + match line.align {
                TextAlign::Center => (box_width - line.width) / 2.0,
                TextAlign::Right => box_width - line.width,
                _ => 0.0,
            };
        for token in &line.tokens {
            match token.kind {
                Kind::Word | Kind::Space => {
                    if justify && token.kind == Kind::Space {
                        x += token.width + extra;
                        continue;
                    }
                    // Letters of one look run on in one text, unless justified.
                    let joins = !justify
                        && matches!(segs.last(), Some(Seg::Text { style, y: sy, .. }) if *style == token.style && *sy == y);
                    if joins {
                        if let Some(Seg::Text { text, .. }) = segs.last_mut() {
                            text.push_str(&token.text);
                        }
                    } else {
                        segs.push(Seg::Text {
                            style: token.style,
                            x,
                            y,
                            text: token.text.clone(),
                        });
                    }
                    x += token.width;
                }
                Kind::Symbol => {
                    segs.push(Seg::Text {
                        style: Style {
                            format: symbol_format(token.style.format),
                            ..token.style
                        },
                        x,
                        y,
                        text: token.text.clone(),
                    });
                    x += token.width;
                }
                Kind::Alt(font) => {
                    segs.push(Seg::Text {
                        style: Style {
                            format: TextFormat { font, ..token.style.format },
                            ..token.style
                        },
                        x,
                        y,
                        text: token.text.clone(),
                    });
                    x += token.width;
                }
                Kind::Glyph => {
                    segs.push(Seg::Glyph {
                        style: token.style,
                        c: token.text.chars().next().unwrap_or(' '),
                        x,
                        y,
                    });
                    x += token.width;
                }
            }
        }
        bounds.add([spec.at[0], y - 0.3 * line.height]);
        bounds.add([spec.at[0] + box_width, y + line.height]);
    }
    if lines.is_empty() {
        bounds.add(spec.at);
    }
    let mut groups: Vec<(TextFormat, Option<[u8; 3]>, Group)> = Vec::new();
    for seg in segs {
        match seg {
            Seg::Text { style, x, y, text } => {
                let i = group_index(&mut groups, spec, style.format, style.color);
                if style.format.font == TextFont::Stroke {
                    super::stroke::draw_text(&mut groups[i].2, &text, x, y, style.height, style.format);
                    continue;
                }
                groups[i].2.items.push(Item::Text {
                    at: [x, y],
                    height: style.height,
                    angle: 0.0,
                    anchor: Anchor::Start,
                    text, face: Default::default() });
            }
            Seg::Glyph { style, c, x, y } => {
                let i = group_index(&mut groups, spec, TextFormat::default(), style.color);
                draw_glyph(&mut groups[i].2, c, x, y, style.height);
            }
        }
    }
    if groups.is_empty() {
        group_index(&mut groups, spec, spec.format, spec.color);
    }
    BoxLaid {
        groups: groups.into_iter().map(|(_, _, g)| g).collect(),
        bounds,
    }
}
