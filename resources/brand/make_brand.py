"""Modeleta brand files from one geometry: the "cube M" mark.

    python resources/brand/make_brand.py

An isometric cube in three violet shades; a lime line runs along its edges as an M (left edge, the two lower
edges of the top face, right edge). Writes, next to this script:
  modeleta-logo.svg       the mark alone
  modeleta-wordmark.svg   the mark and the name
  png/modeleta-<N>.png    the mark at 16 ... 256 px (the M thicker at small sizes, so it still shows)
  modeleta.ico            the Windows icon of the application (16 ... 256 px)
  modeleta-wordmark.png   the mark and the name, 830 x 256 (Segoe UI Semibold, as the SVG asks for first)
"""
import math
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))

# Chosen by the user 2026-12-13: violet cube, a thicker darker-lime M.
FACE_TOP = "#C4B5FD"     # top face
FACE_LEFT = "#8B5CF6"    # left face
FACE_RIGHT = "#6D28D9"   # right face, "eta" of the name
ACCENT = "#84CC16"       # the M
INK = "#1E293B"          # the name

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def cube(size, margin):
    """The cube's corners for a square of `size`, kept `margin` from its edges."""
    c = size / 2.0
    r = c - margin
    dx, dy = r * math.sqrt(3) / 2.0, r / 2.0
    return {
        "top": (c, c - r), "ur": (c + dx, c - dy), "lr": (c + dx, c + dy),
        "bottom": (c, c + r), "ll": (c - dx, c + dy), "ul": (c - dx, c - dy), "c": (c, c),
    }


def stroke_ratio(px):
    """The M's width as a part of the icon: thicker when small."""
    if px <= 16:
        return 0.20
    if px <= 24:
        return 0.16
    if px <= 48:
        return 0.12
    return 0.095


def faces(p):
    return [
        ([p["top"], p["ur"], p["c"], p["ul"]], FACE_TOP),
        ([p["ul"], p["c"], p["bottom"], p["ll"]], FACE_LEFT),
        ([p["ur"], p["lr"], p["bottom"], p["c"]], FACE_RIGHT),
    ]


def m_line(p):
    return [p["ll"], p["ul"], p["c"], p["ur"], p["lr"]]


def svg_mark(size=256, stroke=None, ox=0.0, oy=0.0):
    stroke = stroke if stroke is not None else stroke_ratio(size) * size
    p = cube(size, stroke * 0.55 + size * 0.02)
    pts = lambda ps: " ".join(f"{x + ox:.2f},{y + oy:.2f}" for x, y in ps)
    out = [f'<polygon points="{pts(ps)}" fill="{col}"/>' for ps, col in faces(p)]
    out.append(f'<polyline points="{pts(m_line(p))}" fill="none" stroke="{ACCENT}" stroke-width="{stroke:.2f}" '
               f'stroke-linejoin="round" stroke-linecap="round"/>')
    return "\n  ".join(out)


def write(name, text):
    with open(os.path.join(HERE, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def png(px):
    """The mark drawn 8x larger and scaled down: smooth edges at every size."""
    k = 8
    big = px * k
    stroke = stroke_ratio(px) * big
    p = cube(big, stroke * 0.55 + big * 0.02)
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    for ps, col in faces(p):
        draw.polygon(ps, fill=col)
    line = m_line(p)
    w = int(round(stroke))
    draw.line(line, fill=ACCENT, width=w, joint="curve")
    for x, y in (line[0], line[-1]):      # round ends, as the SVG's
        draw.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], fill=ACCENT)
    return image.resize((px, px), Image.LANCZOS)


def wordmark_png():
    font_file = os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "Fonts", "seguisb.ttf")
    if not os.path.exists(font_file):
        return False
    image = Image.new("RGBA", (830, 256), (0, 0, 0, 0))
    image.alpha_composite(png(256))
    draw = ImageDraw.Draw(image)
    font = ImageFont.truetype(font_file, 118)
    baseline = 168
    x = 284
    for part, colour in (("Model", INK), ("eta", FACE_RIGHT)):
        draw.text((x, baseline), part, font=font, fill=colour, anchor="ls")
        x += draw.textlength(part, font=font) - 2
    image.save(os.path.join(HERE, "modeleta-wordmark.png"))
    return True


def main():
    write("modeleta-logo.svg",
          f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256">\n'
          f'  <title>Modeleta</title>\n  {svg_mark()}\n</svg>\n')
    write("modeleta-wordmark.svg",
          '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 830 256" width="830" height="256">\n'
          '  <title>Modeleta</title>\n'
          f'  {svg_mark()}\n'
          f'  <text x="284" y="168" font-family="Segoe UI, Inter, Helvetica, Arial, sans-serif" font-size="118" '
          f'font-weight="600" letter-spacing="-2" fill="{INK}">Model<tspan fill="{FACE_RIGHT}">eta</tspan></text>\n'
          '</svg>\n')
    os.makedirs(os.path.join(HERE, "png"), exist_ok=True)
    images = {px: png(px) for px in SIZES}
    for px, image in images.items():
        image.save(os.path.join(HERE, "png", f"modeleta-{px}.png"))
    images[256].save(os.path.join(HERE, "modeleta.ico"), sizes=[(px, px) for px in SIZES])
    wordmark_png()
    print("written:", ", ".join(["modeleta-logo.svg", "modeleta-wordmark.svg", "modeleta-wordmark.png", "modeleta.ico"] +
                                [f"png/modeleta-{px}.png" for px in SIZES]))


if __name__ == "__main__":
    main()
