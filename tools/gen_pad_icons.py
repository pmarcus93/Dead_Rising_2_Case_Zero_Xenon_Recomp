#!/usr/bin/env python3
"""Draw the button prompts for pads that are not Xbox pads, as finished texel blobs.

WHY THIS EXISTS. The game ships Xbox art for its button prompts. With CONTROLLER LAYOUT
on another pad (host/settings.h), cpu/native_kbm.cpp overwrites those glyphs in guest
memory with the blobs written here, the same way it shows key caps for a keyboard. A
glyph with no blob keeps the Xbox art, which is right for the sticks and the D-pad: they
carry no lettering.

THE ART IS OURS. It is drawn below from circles, polygons and strokes, letters included,
so no font, no maker's artwork and no byte of the game goes into it, and the output is the
same on every machine.

A BLOB'S NAME IS THE XBOX BUTTON'S, because that is the glyph it replaces. Pads are read
by position, so nintendo/a_button (the bottom button) shows a B.

SIZES, from the shipped bank (gen_kbm_icons.py has the container): menu glyphs use 32x32
of a 64x64 canvas, the in-game (_ig) ones and Start/Back 64x64 of a 128x128 one. The game
samples only the used corner, so the art has to stay inside it.

Usage:
    python3 tools/gen_pad_icons.py                    # tools/release/pad_chips/<layout>/*.dxt
    python3 tools/gen_pad_icons.py --preview DIR      # also DIR/<layout>.png, beside the game's own
"""
import argparse
import math
import struct
from pathlib import Path

from PIL import Image, ImageDraw

from gen_kbm_icons import encode_dxt5_tiled, swap16, tiled2d

REPO = Path(__file__).resolve().parent.parent
OUT = REPO / "tools" / "release" / "pad_chips"
SS = 16          # drawn this much larger, then averaged down


def arc(cx, cy, rx, ry, a0, a1, n=24):
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


# Strokes in a box 1 high and WIDTH[c] wide, y down.
WIDTH = {"A": 0.84, "B": 0.66, "X": 0.76, "Y": 0.78, "L": 0.54, "R": 0.66, "Z": 0.70,
         "+": 1.0, "-": 1.0}
STROKES = {
    "A": [[(0, 1), (0.42, 0), (0.84, 1)], [(0.15, 0.66), (0.69, 0.66)]],
    "B": [[(0.40, 0), (0, 0), (0, 1), (0.42, 1)], [(0, 0.48), (0.42, 0.48)],
          arc(0.40, 0.24, 0.22, 0.24, -90, 90), arc(0.42, 0.74, 0.24, 0.26, -90, 90)],
    "X": [[(0, 0), (0.76, 1)], [(0.76, 0), (0, 1)]],
    "Y": [[(0, 0), (0.39, 0.52), (0.78, 0)], [(0.39, 0.52), (0.39, 1)]],
    "L": [[(0, 0), (0, 1), (0.54, 1)]],
    "R": [[(0.38, 0), (0, 0), (0, 1)], [(0, 0.54), (0.38, 0.54)],
          arc(0.38, 0.27, 0.26, 0.27, -90, 90), [(0.34, 0.54), (0.66, 1)]],
    "Z": [[(0.02, 0), (0.70, 0), (0, 1), (0.70, 1)]],
    "+": [[(0, 0.5), (1, 0.5)], [(0.5, 0), (0.5, 1)]],
    "-": [[(0, 0.5), (1, 0.5)]],
}


def text(dr, s, cx, cy, height, weight, fill):
    """Centre s on (cx, cy). Round joints and ends, so no corner of a stroke is notched."""
    gap = 0.30
    x = cx - (sum(WIDTH[c] for c in s) + gap * (len(s) - 1)) * height / 2
    for c in s:
        for line in STROKES[c]:
            pts = [(x + px * height, cy + (py - 0.5) * height) for px, py in line]
            dr.line(pts, fill=fill, width=round(weight))
            for px, py in pts:
                r = weight / 2
                dr.ellipse((px - r, py - r, px + r, py + r), fill=fill)
        x += (WIDTH[c] + gap) * height


def vertical(size, top, bottom):
    img = Image.new("RGBA", (1, size[1]))
    for y in range(size[1]):
        t = y / max(1, size[1] - 1)
        img.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(top, bottom)) + (255,))
    return img.resize(size)


def fill_shape(img, draw_mask, top, bottom):
    mask = Image.new("L", img.size, 0)
    draw_mask(ImageDraw.Draw(mask))
    img.paste(vertical(img.size, top, bottom), (0, 0), mask)


# ---- Nintendo: charcoal buttons with light lettering, light grey shoulders with dark ----

BLACK = (0, 0, 0)
INK = (238, 238, 240, 255)


def round_button(n, legend, small):
    """A face button, or + and -. The pale ring is what the pad has as a moulded edge; it
    also keeps a dark button readable on the game's dark HUD."""
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))

    def disc(inset, top, bottom):
        e = n * inset
        fill_shape(img, lambda d: d.ellipse((e, e, n - e, n - e), fill=255), top, bottom)

    disc(0.02, BLACK, BLACK)
    disc(0.06, (176, 178, 184), (112, 114, 120))
    disc(0.115 if small else 0.10, (74, 76, 82), (36, 37, 41))
    symbol = legend in "+-"
    text(ImageDraw.Draw(img), legend, n / 2, n / 2, n * (0.44 if symbol else 0.46),
         n * (0.105 if small else 0.085), INK)
    return img


def shoulder(n, legend, small, trigger):
    """L/R: a low bar with its outer top corner swept away. ZL/ZR: a taller paddle that
    narrows downwards, as they look from the front of the pad."""
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    if trigger:
        shape = [(0.06, 0.16), (0.94, 0.08), (0.94, 0.66), (0.74, 0.93), (0.24, 0.93),
                 (0.06, 0.70)]
    else:
        shape = [(0.05, 0.50), (0.28, 0.23), (0.95, 0.20), (0.95, 0.79), (0.05, 0.79)]
    if legend.endswith("R"):
        shape = [(1 - x, y) for x, y in shape]

    def body(inset, top, bottom):
        # A polygon with round corners: shrunk by the radius, then stroked back out.
        r = n * 0.07
        cx, cy = 0.5 * n, sum(y for _, y in shape) / len(shape) * n
        pts = []
        for x, y in shape:
            px, py = x * n, y * n
            d = math.hypot(px - cx, py - cy)
            k = (d - r - inset * n) / d
            pts.append((cx + (px - cx) * k, cy + (py - cy) * k))

        def mask(d):
            d.polygon(pts, fill=255)
            d.line(pts + pts[:2], fill=255, width=round(2 * r))
            for px, py in pts:
                d.ellipse((px - r, py - r, px + r, py + r), fill=255)
        fill_shape(img, mask, top, bottom)

    body(0.0, BLACK, BLACK)
    body(0.05, (236, 237, 240), (166, 168, 174))
    text(ImageDraw.Draw(img), legend, n / 2, n * 0.51, n * (0.36 if trigger else 0.35),
         n * (0.10 if small else 0.085), (30, 30, 34, 255))
    return img


def nintendo():
    glyphs = {"butback": (64, round_button, ("-", False)),
              "butstart": (64, round_button, ("+", False))}
    for suffix, n in (("", 32), ("_ig", 64)):
        small = n == 32
        for xbox, legend in (("a", "B"), ("b", "A"), ("x", "Y"), ("y", "X")):
            glyphs[f"{xbox}_button{suffix}"] = (n, round_button, (legend, small))
        for xbox, legend in (("LB", "L"), ("RB", "R"), ("LT", "ZL"), ("RT", "ZR")):
            glyphs[f"{xbox}button{suffix}"] = (
                n, shoulder, (legend, small, len(legend) == 2))
    return glyphs


LAYOUTS = {"nintendo": nintendo}


# ---- the preview: the game's own icon beside ours ----------------------------------------

def decode(blob, n):
    """A blob back to the n x n corner the game samples: encode_dxt5_tiled in reverse, so
    the sheet shows what the compression left of the art and not the drawing itself."""
    data = swap16(blob)
    img = Image.new("RGBA", (n, n))
    px = img.load()
    blocks = len(data) // 16
    for by in range(n // 4):
        for bx in range(n // 4):
            b = data[tiled2d(bx, by, 32, 4) % blocks * 16:][:16]
            a0, a1 = b[0], b[1]
            if a0 > a1:
                alpha = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
            else:
                alpha = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
            abits = int.from_bytes(b[2:8], "little")
            c0, c1, cbits = struct.unpack("<HHI", b[8:])
            p, q = (((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31)
                    for c in (c0, c1))
            colour = [p, q, tuple((2 * u + v) // 3 for u, v in zip(p, q)),
                      tuple((u + 2 * v) // 3 for u, v in zip(p, q))]
            for i in range(16):
                px[bx * 4 + i % 4, by * 4 + i // 4] = (
                    colour[cbits >> 2 * i & 3] + (alpha[abits >> 3 * i & 7],))
    return img


def game_art():
    """The game's own texels by glyph name, from the sidecar the runtime generates."""
    data = (REPO / "assets/game_kbm/glyph_swap.bin").read_bytes()
    art, at = {}, 8
    for _ in range(struct.unpack_from("<I", data, 4)[0]):
        name_len, size = struct.unpack_from("<II", data, at)
        name = data[at + 8:at + 8 + name_len].decode()
        at += 8 + name_len + 16
        art[name] = data[at:at + size]
        at += 2 * size
    return art


def contact_sheet(blobs, path):
    """Each pair: the game's icon on the left, ours on the right. Pixels are kept square
    and sharp, and every icon is shown at the same size whatever its resolution."""
    stock = game_art()
    cols, cw, ch = 4, 320, 170
    sheet = Image.new("RGB", (cols * cw, 24 + -(-len(blobs) // cols) * ch), (92, 92, 92))
    dr = ImageDraw.Draw(sheet)
    dr.text((8, 6), "Each pair: the game's own icon, then the new one", fill="white")
    for i, (name, blob) in enumerate(sorted(blobs.items())):
        x, y = i % cols * cw + 12, 24 + i // cols * ch
        n = 32 if len(blob) == 8192 else 64
        for k, texels in enumerate((stock[name], blob)):
            big = decode(texels, n).resize((128, 128), Image.NEAREST)
            sheet.paste(big, (x + k * 144, y + 4), big)
        dr.text((x, y + 138), f"{name}  ({n}x{n})", fill="white")
    path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--preview", metavar="DIR", help="also write a sheet per layout: each icon beside the game's own")
    args = ap.parse_args()
    for layout, glyphs in LAYOUTS.items():
        out = OUT / layout
        out.mkdir(parents=True, exist_ok=True)
        seen, blobs = {}, {}
        for name, (n, draw, spec) in sorted(glyphs().items()):
            icon = draw(n * SS, *spec).resize((n, n), Image.BOX)
            canvas = Image.new("RGBA", (n * 2, n * 2), (0, 0, 0, 0))
            canvas.paste(icon, (0, 0))
            blob = encode_dxt5_tiled(canvas, n * n * 4 // 16 * (2 if n == 32 else 1))
            # The runtime finds a glyph by its texels, so two alike are one (gotcha 613).
            assert blob not in seen, f"{layout}: {name} and {seen[blob]} are identical"
            seen[blob] = name
            (out / f"{name}.dxt").write_bytes(blob)
            blobs[name] = blob
        print(f"{layout}: {len(blobs)} glyphs -> {out}")
        if args.preview:
            contact_sheet(blobs, Path(args.preview) / f"{layout}.png")


if __name__ == "__main__":
    main()
