# Modeleta Stroke

A single-line (centre line) font of Modeleta's own: 120 characters (A-Z, a-z, 0-9, punctuation, `& @ ° Ø ±` and the Czech
letters with their marks), drawn as lines, arcs, one cubic spline (`?`) and dots on a grid where capitals are 100 high, small
letters 70 high and descenders reach -30. The kernel (`core/model-drawing/src/stroke.rs`) sets a text in it as real lines and
arcs, so it needs no font file in a PDF, an SVG or a DXF and it can be milled as it is drawn.

`ModeletaStroke.json` is the file the program embeds (`font.json` of the generator, unchanged). Format: `glyphs[char] =
{advance, paths}`, a path a list of segments `{"t": "line", "p": [[x, y], [x, y]]}`, `{"t": "arc", "c": [x, y], "r": r, "a0": deg,
"a1": deg}` (`a1 < a0` runs clockwise), `{"t": "spline", "p": [4 points]}` and `{"t": "dot", "p": [[x, y]]}`.

Licence: the same as the program (MIT); the shapes were made for it and are not taken from any other font.
