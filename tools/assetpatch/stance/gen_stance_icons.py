#!/usr/bin/env python3
# Pack the stance-badge glyphs into the shipped atlas texture.
# Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
# Copyright 2026 Retro42
#
# This program is free software: you can redistribute it and/or modify it under the terms of
# the GNU General Public License as published by the Free Software Foundation, either
# version 3 of the License, or (at your option) any later version. It is distributed WITHOUT
# ANY WARRANTY; see <http://www.gnu.org/licenses/> for the full license text.
"""Build the unit-stance badge atlas from the source glyph PNGs.

The source icons are 512x512 with an all-BLACK RGB channel and the glyph carried entirely in
alpha. That matters: Display::drawImage() MULTIPLIES the image by a colour, so black RGB stays
black whatever colour you ask for -- the badges could only ever vary in opacity and would vanish
against a dark portrait. So we keep the alpha and force RGB to WHITE, which lets the draw code
tint one badge bright (active) and the others dim (inactive) from a single set of art.

Each glyph is trimmed to its alpha bounding box and re-fitted into its cell, because the source
art is wildly inconsistent in scale (the bullet nearly fills its canvas, the gears sit small).

Output: gx_stance.tga, a 256x128 RGBA atlas, six 64x64 cells:

      col 0        col 1        col 2
row 0 combat/Engage combat/Hold  combat/Avoid     (bullet, beacon, crossed bullet)
row 1 econ/Engage   econ/Hold    econ/Avoid       (flattened bullet, gears, runner)

Usage:  ./gen_stance_icons.py [--src DIR] [--out DIR]
"""

import argparse
import os
from PIL import Image

CELL = 64
COLS, ROWS = 4, 2          # atlas is 256x128; cols 3 is spare
MARGIN = 4                 # px of breathing room inside each cell

# (row, col) -> source file. Row 0 = combat art, row 1 = economy art; column = rung.
LAYOUT = [
    ((0, 0), "01_normal_bullet.png"),
    ((0, 1), "02_stand_ground_beacon.png"),
    ((0, 2), "03_hold_fire_bullet_crossed.png"),
    ((1, 0), "04_crush_bullet_flattened.png"),
    ((1, 1), "05_keep_working_gears.png"),
    ((1, 2), "06_flee_running_figure.png"),
]


def fit_glyph(path):
    """Trim to the alpha bbox, scale to fit CELL-2*MARGIN keeping aspect, force RGB white."""
    src = Image.open(path).convert("RGBA")
    alpha = src.getchannel("A")
    bbox = alpha.getbbox()
    if bbox:
        src = src.crop(bbox)

    inner = CELL - 2 * MARGIN
    w, h = src.size
    scale = min(inner / w, inner / h)
    src = src.resize((max(1, round(w * scale)), max(1, round(h * scale))), Image.LANCZOS)

    # white RGB, original alpha
    white = Image.new("RGBA", src.size, (255, 255, 255, 0))
    white.putalpha(src.getchannel("A"))

    cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0))
    cell.paste(white, ((CELL - white.width) // 2, (CELL - white.height) // 2))
    return cell


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "src"),
                    help="directory holding the six source PNGs")
    ap.add_argument("--out", default=here, help="where to write gx_stance.tga")
    args = ap.parse_args()

    atlas = Image.new("RGBA", (CELL * COLS, CELL * ROWS), (255, 255, 255, 0))
    for (row, col), name in LAYOUT:
        atlas.paste(fit_glyph(os.path.join(args.src, name)), (col * CELL, row * CELL))

    tga = os.path.join(args.out, "gx_stance.tga")
    atlas.save(tga)
    print(f"wrote {tga}  ({atlas.width}x{atlas.height}, {len(LAYOUT)} glyphs, {CELL}px cells)")

    # A dark-background preview, because white-on-transparent is invisible in most viewers and
    # the point of the conversion is exactly how it reads against a dark portrait.
    prev = Image.new("RGBA", atlas.size, (32, 34, 38, 255))
    prev.alpha_composite(atlas)
    png = os.path.join(args.out, "gx_stance_preview.png")
    prev.convert("RGB").save(png)
    print(f"wrote {png} (preview on a dark background)")


if __name__ == "__main__":
    main()
