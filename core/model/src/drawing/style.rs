// SPDX-License-Identifier: MIT
//! A drawing's dimension style (Modeleta): the letters, the terminators of
//! the dimension lines, the extension lines and how values are written.
//!
//! The style is kept in the drawing ([`super::def::DrawingDefaults::style`]).
//! While a sheet is drawn it is the thread's style ([`apply`]), which the
//! layout of dimensions reads; a drawing without one is drawn as before.

use std::cell::Cell;

use serde::{Deserialize, Serialize};

/// How a dimension line ends.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Terminator {
    /// A closed filled arrowhead (ISO 129-1).
    #[default]
    Filled,
    /// An arrowhead of two lines.
    Open,
    /// A stroke at 45 degrees (ISO 129-1's oblique stroke, building drawings).
    Tick,
    /// A filled dot.
    Dot,
    /// Nothing: the dimension line just ends.
    None,
}

/// Lengths in paper millimetres.
#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields, default)]
pub struct DimensionStyle {
    /// The height of the values' letters.
    pub text_height: f64,
    pub terminator: Terminator,
    /// An arrowhead's or a stroke's length; a dot is half as wide.
    pub terminator_size: f64,
    /// How far an extension line runs past the dimension line.
    pub extension_beyond: f64,
    /// The gap between the part and where an extension line starts.
    pub extension_gap: f64,
    /// The gap between a value and its dimension line.
    pub text_gap: f64,
    /// The most decimals of a value without its own; no trailing zeros.
    pub decimals: u8,
    /// Values written with a decimal comma.
    pub decimal_comma: bool,
    /// ISO: values along the line; ASME: horizontal, in a break of it.
    pub standard: super::Standard,
}

impl Default for DimensionStyle {
    fn default() -> Self {
        Self {
            text_height: 3.5,
            terminator: Terminator::Filled,
            terminator_size: 3.0,
            extension_beyond: 2.0,
            extension_gap: 1.0,
            text_gap: 1.0,
            decimals: 2,
            decimal_comma: true,
            standard: super::Standard::Iso,
        }
    }
}

impl DimensionStyle {
    pub fn check(&self) -> Result<(), String> {
        super::annotate_def::check_height(self.text_height)?;
        for (what, value, least) in [
            ("terminator_size", self.terminator_size, 0.5),
            ("extension_beyond", self.extension_beyond, 0.0),
            ("extension_gap", self.extension_gap, 0.0),
            ("text_gap", self.text_gap, 0.0),
        ] {
            if !(least..=50.0).contains(&value) {
                return Err(format!(
                    "a dimension style's {what} is from {least} to 50 mm"
                ));
            }
        }
        if self.decimals > 6 {
            return Err("a dimension style has at most 6 decimals".to_owned());
        }
        Ok(())
    }
}

thread_local! {
    static CURRENT: Cell<Option<DimensionStyle>> = const { Cell::new(None) };
}

/// Puts back the thread's style from before, when dropped.
pub struct Applied(Option<DimensionStyle>);

impl Drop for Applied {
    fn drop(&mut self) {
        CURRENT.set(self.0);
    }
}

/// Makes `style` (or none) the thread's until the result is dropped.
#[must_use]
pub fn apply(style: Option<DimensionStyle>) -> Applied {
    Applied(CURRENT.replace(style))
}

/// The thread's style, when a sheet with one is being drawn.
pub fn current() -> Option<DimensionStyle> {
    CURRENT.get()
}

/// A value's text with the thread's decimal separator: a point between two
/// digits becomes a comma where the style says so.
pub fn localized(text: String) -> String {
    if !current().is_some_and(|s| s.decimal_comma) || !text.contains('.') {
        return text;
    }
    let chars: Vec<char> = text.chars().collect();
    chars
        .iter()
        .enumerate()
        .map(|(i, &c)| {
            let after_digit = i > 0 && chars[i - 1].is_ascii_digit();
            let before_digit = chars.get(i + 1).is_some_and(char::is_ascii_digit);
            if c == '.' && after_digit && before_digit {
                ','
            } else {
                c
            }
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::drawing::Units;

    #[test]
    fn values_follow_the_style_only_while_it_is_applied() {
        assert_eq!(Units::MM.length(69.282), "69.28");
        {
            let _style = apply(Some(DimensionStyle {
                decimals: 1,
                ..DimensionStyle::default()
            }));
            assert_eq!(Units::MM.length(69.282), "69,3");
            assert_eq!(Units::MM.length(100.0), "100");
            assert_eq!(localized("R. 2.5".to_owned()), "R. 2,5");
        }
        assert_eq!(Units::MM.length(69.282), "69.28");
    }

    #[test]
    fn a_style_reads_with_defaults_and_is_checked() {
        let style: DimensionStyle = serde_json::from_str(r#"{"terminator": "tick"}"#).unwrap();
        assert_eq!(style.terminator, Terminator::Tick);
        assert_eq!(style.text_height, 3.5);
        style.check().unwrap();
        let wild = DimensionStyle {
            terminator_size: 500.0,
            ..style
        };
        assert!(wild.check().is_err());
    }
}
