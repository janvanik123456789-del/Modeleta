// SPDX-License-Identifier: MIT
//! The fonts a drawing embeds (Modeleta): only fonts of the program, under the
//! SIL OFL 1.1 or the Apache License 2.0 (`third_party/fonts/`), so that a
//! drawing looks the same on every computer: Liberation Sans, Serif and Mono,
//! Droid Sans, Noto Sans, Serif and Sans Mono, Roboto, IBM Plex Sans and
//! Mono, and STIX Two Math for the technical signs. Their glyph widths and
//! cap heights are the real ones, so that a text box breaks, centres and
//! justifies as the reader draws it; the PDF writer embeds the font file
//! (Identity-H, the glyphs by number).

use mitcad_model::drawing::annotate_def::{TextFont, TextFormat};
use skrifa::instance::{LocationRef, Size};
use skrifa::{FontRef, GlyphId, MetadataProvider};

macro_rules! font {
    ($dir:literal, $file:expr) => {
        include_bytes!(concat!("../../../third_party/fonts/", $dir, "/", $file))
    };
}

/// An embedded face: a font file of [`ENTRIES`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Face(pub u8);

struct Entry {
    name: &'static str,
    data: &'static [u8],
}

macro_rules! entry {
    ($name:literal, $dir:literal) => {
        Entry {
            name: $name,
            data: font!($dir, concat!($name, ".ttf")),
        }
    };
}

/// Every font file embedded. A family's cuts (regular, bold, italic, bold
/// italic) are in [`cuts`].
static ENTRIES: [Entry; 37] = [
    entry!("LiberationSans-Regular", "liberation"),
    entry!("LiberationSans-Bold", "liberation"),
    entry!("LiberationSans-Italic", "liberation"),
    entry!("LiberationSans-BoldItalic", "liberation"),
    entry!("LiberationSerif-Regular", "liberation"),
    entry!("LiberationSerif-Bold", "liberation"),
    entry!("LiberationSerif-Italic", "liberation"),
    entry!("LiberationSerif-BoldItalic", "liberation"),
    entry!("LiberationMono-Regular", "liberation"),
    entry!("LiberationMono-Bold", "liberation"),
    entry!("LiberationMono-Italic", "liberation"),
    entry!("LiberationMono-BoldItalic", "liberation"),
    Entry { name: "DroidSans", data: font!("droid-sans", "DroidSans.ttf") },
    Entry { name: "DroidSans-Bold", data: font!("droid-sans", "DroidSans-Bold.ttf") },
    entry!("NotoSans-Regular", "noto"),
    entry!("NotoSans-Bold", "noto"),
    entry!("NotoSans-Italic", "noto"),
    entry!("NotoSans-BoldItalic", "noto"),
    entry!("NotoSerif-Regular", "noto"),
    entry!("NotoSerif-Bold", "noto"),
    entry!("NotoSerif-Italic", "noto"),
    entry!("NotoSerif-BoldItalic", "noto"),
    entry!("NotoSansMono-Regular", "noto"),
    entry!("NotoSansMono-Bold", "noto"),
    entry!("Roboto-Regular", "roboto"),
    entry!("Roboto-Bold", "roboto"),
    entry!("Roboto-Italic", "roboto"),
    entry!("Roboto-BoldItalic", "roboto"),
    entry!("IBMPlexSans-Regular", "plex"),
    entry!("IBMPlexSans-Bold", "plex"),
    entry!("IBMPlexSans-Italic", "plex"),
    entry!("IBMPlexSans-BoldItalic", "plex"),
    entry!("IBMPlexMono-Regular", "plex"),
    entry!("IBMPlexMono-Bold", "plex"),
    entry!("IBMPlexMono-Italic", "plex"),
    entry!("IBMPlexMono-BoldItalic", "plex"),
    entry!("STIXTwoMath-Regular", "stix"),
];

/// How many faces there are.
pub const COUNT: usize = 37;

/// Every face, in the order of [`Face::index`].
pub fn all() -> impl Iterator<Item = Face> {
    (0..COUNT as u8).map(Face)
}

/// The fonts whose characters stand in for those a text's font lacks, in turn.
pub const FALLBACKS: [TextFont; 11] = [
    TextFont::Droid,
    TextFont::Sans,
    TextFont::Serif,
    TextFont::Mono,
    TextFont::Noto,
    TextFont::NotoSerif,
    TextFont::NotoMono,
    TextFont::Roboto,
    TextFont::Plex,
    TextFont::PlexMono,
    TextFont::Stix,
];

/// The four cuts of a family (regular, bold, italic, bold italic) as indexes
/// of [`ENTRIES`] with whether an italic is the upright cut leaned by the
/// writer (the family has no italic of its own).
fn cuts(font: TextFont) -> Option<[(u8, bool); 4]> {
    let four = |first: u8| [(first, false), (first + 1, false), (first + 2, false), (first + 3, false)];
    Some(match font {
        TextFont::Sans => four(0),
        TextFont::Serif => four(4),
        TextFont::Mono => four(8),
        TextFont::Droid => [(12, false), (13, false), (12, true), (13, true)],
        TextFont::Noto => four(14),
        TextFont::NotoSerif => four(18),
        TextFont::NotoMono => [(22, false), (23, false), (22, true), (23, true)],
        TextFont::Roboto => four(24),
        TextFont::Plex => four(28),
        TextFont::PlexMono => four(32),
        TextFont::Stix => [(36, false), (36, false), (36, true), (36, true)],
        TextFont::Symbol | TextFont::Stroke => return None,
    })
}

impl Face {
    pub fn index(self) -> usize {
        usize::from(self.0)
    }

    /// The name of its font in a PDF.
    pub fn name(self) -> &'static str {
        ENTRIES[self.index()].name
    }

    /// Its font file.
    pub fn data(self) -> Option<&'static [u8]> {
        ENTRIES.get(self.index()).map(|e| e.data)
    }

    fn font(self) -> Option<FontRef<'static>> {
        FontRef::new(self.data()?).ok()
    }
}

/// The face a text's format asks for: none for the Symbol face (a standard
/// face of a PDF).
pub fn face_for(format: TextFormat) -> Option<Face> {
    let style = usize::from(format.bold) + 2 * usize::from(format.italic);
    cuts(format.font).map(|c| Face(c[style].0))
}

/// Whether the writer leans the face for the italic of a format: the font has
/// no italic cut.
pub fn leans(format: TextFormat) -> bool {
    let style = usize::from(format.bold) + 2 * usize::from(format.italic);
    format.italic && cuts(format.font).is_some_and(|c| c[style].1)
}

/// A text as the hex string a PDF writes it in (Identity-H): each character's
/// glyph number in two bytes; none, the empty glyph.
pub fn glyph_hex(face: Face, text: &str) -> String {
    let mut out = String::from("<");
    for c in text.chars() {
        let gid = glyph(face, c).map_or(0, |g| g.to_u32());
        out.push_str(&format!("{gid:04X}"));
    }
    out.push('>');
    out
}

/// The capitals' height per em.
pub fn cap_height(face: Face) -> f64 {
    face.font()
        .and_then(|f| {
            f.metrics(Size::unscaled(), LocationRef::default())
                .cap_height
                .map(f64::from)
                .zip(Some(f.metrics(Size::unscaled(), LocationRef::default()).units_per_em))
        })
        .map_or(0.72, |(cap, units)| cap / f64::from(units))
}

/// The glyph of a character in the face, when it has one.
pub fn glyph(face: Face, c: char) -> Option<GlyphId> {
    face.font()?.charmap().map(c)
}

/// Whether the face draws the character.
pub fn has(face: Face, c: char) -> bool {
    glyph(face, c).is_some()
}

/// A glyph's contours as closed polylines in ems (y up), the curves cut into
/// straight pieces that stay within `tolerance` ems of them.
pub fn outline(face: Face, c: char, tolerance: f64) -> Option<Vec<Vec<[f64; 2]>>> {
    use skrifa::outline::{DrawSettings, OutlinePen};

    struct Flatten {
        scale: f64,
        tolerance: f64,
        out: Vec<Vec<[f64; 2]>>,
        now: Vec<[f64; 2]>,
    }
    impl Flatten {
        fn p(&self, x: f32, y: f32) -> [f64; 2] {
            [f64::from(x) * self.scale, f64::from(y) * self.scale]
        }
        fn last(&self) -> [f64; 2] {
            self.now.last().copied().unwrap_or([0.0, 0.0])
        }
        /// A cubic cut by the number of pieces its control polygon's bend asks for.
        fn cubic(&mut self, a: [f64; 2], b: [f64; 2], c: [f64; 2], d: [f64; 2]) {
            let bend = |p: [f64; 2], q: [f64; 2], r: [f64; 2]| {
                ((p[0] - 2.0 * q[0] + r[0]).powi(2) + (p[1] - 2.0 * q[1] + r[1]).powi(2)).sqrt()
            };
            let deviation = bend(a, b, c).max(bend(b, c, d));
            let pieces = ((0.75 * deviation / self.tolerance).sqrt().ceil() as usize).clamp(1, 64);
            for i in 1..=pieces {
                let t = i as f64 / pieces as f64;
                let u = 1.0 - t;
                let f = |k: usize| {
                    u * u * u * a[k] + 3.0 * u * u * t * b[k] + 3.0 * u * t * t * c[k] + t * t * t * d[k]
                };
                self.now.push([f(0), f(1)]);
            }
        }
    }
    impl OutlinePen for Flatten {
        fn move_to(&mut self, x: f32, y: f32) {
            self.close();
            self.now.push(self.p(x, y));
        }
        fn line_to(&mut self, x: f32, y: f32) {
            let p = self.p(x, y);
            self.now.push(p);
        }
        fn quad_to(&mut self, cx: f32, cy: f32, x: f32, y: f32) {
            let (a, q, d) = (self.last(), self.p(cx, cy), self.p(x, y));
            let b = [a[0] + 2.0 / 3.0 * (q[0] - a[0]), a[1] + 2.0 / 3.0 * (q[1] - a[1])];
            let c = [d[0] + 2.0 / 3.0 * (q[0] - d[0]), d[1] + 2.0 / 3.0 * (q[1] - d[1])];
            self.cubic(a, b, c, d);
        }
        fn curve_to(&mut self, ax: f32, ay: f32, bx: f32, by: f32, x: f32, y: f32) {
            let (a, b, c, d) = (self.last(), self.p(ax, ay), self.p(bx, by), self.p(x, y));
            self.cubic(a, b, c, d);
        }
        fn close(&mut self) {
            if self.now.len() > 1 {
                self.out.push(std::mem::take(&mut self.now));
            } else {
                self.now.clear();
            }
        }
    }

    let font = face.font()?;
    let gid = font.charmap().map(c)?;
    let units = f64::from(font.metrics(Size::unscaled(), LocationRef::default()).units_per_em);
    let glyph = font.outline_glyphs().get(gid)?;
    let mut pen = Flatten { scale: 1.0 / units, tolerance, out: Vec::new(), now: Vec::new() };
    glyph.draw(DrawSettings::unhinted(Size::unscaled(), LocationRef::default()), &mut pen).ok()?;
    pen.close();
    Some(pen.out)
}

/// The advance of a character per em; a missing glyph has its notdef's.
pub fn advance(face: Face, c: char) -> f64 {
    let Some(font) = face.font() else {
        return 0.55;
    };
    let units = f64::from(font.metrics(Size::unscaled(), LocationRef::default()).units_per_em);
    let gid = font.charmap().map(c).unwrap_or(GlyphId::new(0));
    font.glyph_metrics(Size::unscaled(), LocationRef::default())
        .advance_width(gid)
        .map_or(0.55, |w| f64::from(w) / units)
}

/// What a PDF font descriptor needs: units per em, ascent, descent, the box, the glyphs.
pub struct Metrics {
    pub units: f64,
    pub ascent: f64,
    pub descent: f64,
    pub bbox: [f64; 4],
    pub cap: f64,
    pub glyphs: u16,
}

pub fn metrics(face: Face) -> Option<Metrics> {
    let font = face.font()?;
    let m = font.metrics(Size::unscaled(), LocationRef::default());
    let units = f64::from(m.units_per_em);
    let scale = 1000.0 / units;
    let bounds = m.bounds.map_or([-200.0, -300.0, 1200.0, 1000.0], |b| {
        [
            f64::from(b.x_min) * scale,
            f64::from(b.y_min) * scale,
            f64::from(b.x_max) * scale,
            f64::from(b.y_max) * scale,
        ]
    });
    Some(Metrics {
        units,
        ascent: f64::from(m.ascent) * scale,
        descent: f64::from(m.descent) * scale,
        bbox: bounds,
        cap: m.cap_height.map_or(720.0, |c| f64::from(c) * scale),
        glyphs: m.glyph_count,
    })
}

/// Every glyph's advance in 1000ths of an em, by glyph number.
pub fn widths(face: Face) -> Vec<f64> {
    let Some(font) = face.font() else {
        return Vec::new();
    };
    let m = font.metrics(Size::unscaled(), LocationRef::default());
    let scale = 1000.0 / f64::from(m.units_per_em);
    let glyph_metrics = font.glyph_metrics(Size::unscaled(), LocationRef::default());
    (0..m.glyph_count)
        .map(|g| {
            glyph_metrics
                .advance_width(GlyphId::new(u32::from(g)))
                .map_or(0.0, |w| (f64::from(w) * scale).round())
        })
        .collect()
}

fn be16(d: &[u8], at: usize) -> Option<usize> {
    Some(usize::from(u16::from_be_bytes(d.get(at..at + 2)?.try_into().ok()?)))
}

fn be32(d: &[u8], at: usize) -> Option<usize> {
    Some(u32::from_be_bytes(d.get(at..at + 4)?.try_into().ok()?) as usize)
}

/// The face's file cut down to the glyphs `used` (and those a composite of them
/// needs): the outlines of the others are emptied and the tables a PDF reader
/// does not use are left out. Glyph numbers stay, so the text is written as it was.
/// The whole file when it cannot be read.
pub fn subset(face: Face, used: &std::collections::BTreeSet<u32>) -> Vec<u8> {
    let Some(data) = face.data() else {
        return Vec::new();
    };
    subset_data(data, used).unwrap_or_else(|| data.to_vec())
}

fn subset_data(d: &[u8], used: &std::collections::BTreeSet<u32>) -> Option<Vec<u8>> {
    let count = be16(d, 4)?;
    let table = |tag: &[u8; 4]| -> Option<(usize, usize)> {
        (0..count).find_map(|i| {
            let r = 12 + 16 * i;
            (d.get(r..r + 4)? == tag).then(|| Some((be32(d, r + 8)?, be32(d, r + 12)?)))?
        })
    };
    let (head, _) = table(b"head")?;
    let long = be16(d, head + 50)? == 1;
    let (maxp, _) = table(b"maxp")?;
    let glyphs = be16(d, maxp + 4)?;
    let (loca, _) = table(b"loca")?;
    let (glyf, glyf_len) = table(b"glyf")?;
    let range = |g: usize| -> Option<(usize, usize)> {
        let at = |i: usize| if long { be32(d, loca + 4 * i) } else { be16(d, loca + 2 * i).map(|v| v * 2) };
        let (a, b) = (at(g)?, at(g + 1)?);
        (a <= b && b <= glyf_len).then_some((a, b))
    };
    // The glyphs to keep: those used, glyph 0, and the parts of composites.
    let mut keep = std::collections::BTreeSet::new();
    let mut todo: Vec<usize> = used.iter().map(|g| *g as usize).chain([0]).collect();
    while let Some(g) = todo.pop() {
        if g >= glyphs || !keep.insert(g) {
            continue;
        }
        let (a, b) = range(g)?;
        if b - a >= 10 && (be16(d, glyf + a)? as i16) < 0 {
            let mut at = glyf + a + 10;
            loop {
                let flags = be16(d, at)?;
                todo.push(be16(d, at + 2)?);
                at += 4 + if flags & 1 != 0 { 4 } else { 2 };
                at += if flags & 0x8 != 0 { 2 } else if flags & 0x40 != 0 { 4 } else if flags & 0x80 != 0 { 8 } else { 0 };
                if flags & 0x20 == 0 {
                    break;
                }
            }
        }
    }
    let mut new_glyf = Vec::new();
    let mut new_loca = Vec::with_capacity(4 * (glyphs + 1));
    for g in 0..glyphs {
        new_loca.extend_from_slice(&(new_glyf.len() as u32).to_be_bytes());
        if keep.contains(&g) {
            let (a, b) = range(g)?;
            new_glyf.extend_from_slice(&d[glyf + a..glyf + b]);
            while new_glyf.len() % 4 != 0 {
                new_glyf.push(0);
            }
        }
    }
    new_loca.extend_from_slice(&(new_glyf.len() as u32).to_be_bytes());
    let mut tables: Vec<([u8; 4], Vec<u8>)> = Vec::new();
    for tag in [b"OS/2", b"cvt ", b"fpgm", b"head", b"hhea", b"hmtx", b"maxp", b"prep"] {
        if let Some((o, l)) = table(tag) {
            let mut t = d.get(o..o + l)?.to_vec();
            if tag == b"head" {
                t[8..12].fill(0); // checkSumAdjustment
                t[50..52].copy_from_slice(&1u16.to_be_bytes()); // long offsets
            }
            tables.push((*tag, t));
        }
    }
    tables.push((*b"glyf", new_glyf));
    tables.push((*b"loca", new_loca));
    tables.sort_by_key(|(tag, _)| *tag);
    let n = tables.len();
    let mut out = Vec::new();
    out.extend_from_slice(&[0, 1, 0, 0]);
    out.extend_from_slice(&(n as u16).to_be_bytes());
    let mut pow = 1usize;
    while pow * 2 <= n {
        pow *= 2;
    }
    out.extend_from_slice(&((pow * 16) as u16).to_be_bytes());
    out.extend_from_slice(&(pow.trailing_zeros() as u16).to_be_bytes());
    out.extend_from_slice(&((n * 16 - pow * 16) as u16).to_be_bytes());
    let mut offset = 12 + 16 * n;
    let mut body = Vec::new();
    for (tag, t) in &tables {
        let sum = t.chunks(4).fold(0u32, |s, c| {
            let mut w = [0u8; 4];
            w[..c.len()].copy_from_slice(c);
            s.wrapping_add(u32::from_be_bytes(w))
        });
        out.extend_from_slice(tag);
        out.extend_from_slice(&sum.to_be_bytes());
        out.extend_from_slice(&(offset as u32).to_be_bytes());
        out.extend_from_slice(&(t.len() as u32).to_be_bytes());
        body.extend_from_slice(t);
        while body.len() % 4 != 0 {
            body.push(0);
        }
        offset = 12 + 16 * n + body.len();
    }
    out.extend_from_slice(&body);
    Some(out)
}

/// The characters the face draws, with their glyph numbers (the BMP only).
pub fn mappings(face: Face) -> Vec<(u32, u32)> {
    let Some(font) = face.font() else {
        return Vec::new();
    };
    let mut all: Vec<(u32, u32)> = font
        .charmap()
        .mappings()
        .filter(|(c, _)| *c <= 0xFFFF)
        .map(|(c, g)| (c, g.to_u32()))
        .collect();
    all.sort_unstable();
    all.dedup_by_key(|(_, g)| *g);
    all
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_embedded_font_holds_only_the_glyphs_the_texts_use() {
        for face in all() {
            let used: std::collections::BTreeSet<u32> =
                "4x Ø⌀Aä".chars().filter_map(|c| glyph(face, c).map(|g| g.to_u32())).collect();
            let whole = face.data().unwrap();
            let cut = subset(face, &used);
            assert!(cut.len() * 3 < whole.len(), "{}: {} of {}", face.name(), cut.len(), whole.len());
            // Still a font that reads, with every glyph number and the width of the used ones.
            let (a, b) = (FontRef::new(&cut).expect(face.name()), FontRef::new(whole).unwrap());
            let metrics = |f: &FontRef| f.metrics(Size::unscaled(), LocationRef::default()).glyph_count;
            assert_eq!(metrics(&a), metrics(&b), "{}", face.name());
            for g in &used {
                let advance = |f: &FontRef| f.glyph_metrics(Size::unscaled(), LocationRef::default()).advance_width(GlyphId::new(*g));
                assert_eq!(advance(&a), advance(&b));
            }
        }
    }
}
