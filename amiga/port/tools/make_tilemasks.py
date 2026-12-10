#!/usr/bin/env python3
"""Per-tile 1bpp opacity masks + dominant colour for tiles.png / tiles2.png / tiles3.png.

The V6TL packs (amiga/tools/gfx) only hold the tiles a room's map uses, remapped to the
room palette. The game also draws tiles that are NOT in any room map: text box frames
(tiles 40-47), platforms, conveyors, disappearing/crumbling platforms. Those are drawn
from these masks: the original draws them white-or-grey and tints them, so mask + one colour
is exactly what is needed.

Output <out>/tilemask{0,1,2}.bin, big-endian:
    char magic[4] "V6TM"; u16 version=1; u16 count; u16 cols; u16 0
    u8   mask[count][8]   row-major 1bpp, bit 7 = leftmost, alpha >= 128 opaque
    u16  rgb[count]       dominant opaque colour as OCS 0x0RGB (0 if the tile is empty)
Tile index = (y/8)*cols + x/8, i.e. the index the game passes to draw_grid_tile.
"""
import argparse, os, struct
from collections import Counter
from PIL import Image

def ocs(c):
    return (c + 8) // 17

def convert(png, out):
    im = Image.open(png).convert("RGBA")
    w, h = im.size
    cols, rows = w // 8, h // 8
    px = im.load()
    masks = bytearray(); rgbs = bytearray()
    for t in range(cols * rows):
        tx, ty = (t % cols) * 8, (t // cols) * 8
        cnt = Counter()
        for y in range(8):
            row = 0
            for x in range(8):
                r, g, b, a = px[tx + x, ty + y]
                if a >= 128:
                    row |= 0x80 >> x
                    cnt[(ocs(r), ocs(g), ocs(b))] += 1
            masks.append(row)
        if cnt:
            r, g, b = cnt.most_common(1)[0][0]
            rgbs += struct.pack(">H", (r << 8) | (g << 4) | b)
        else:
            rgbs += struct.pack(">H", 0)
    with open(out, "wb") as f:
        f.write(b"V6TM" + struct.pack(">HHHH", 1, cols * rows, cols, 0))
        f.write(masks); f.write(rgbs)

ap = argparse.ArgumentParser()
ap.add_argument("--data", default=os.path.expanduser("~/vvvvvv-data/data"))
ap.add_argument("--out", required=True)
a = ap.parse_args()
os.makedirs(a.out, exist_ok=True)
for i, n in enumerate(["tiles", "tiles2", "tiles3"]):
    convert(os.path.join(a.data, "graphics", n + ".png"), os.path.join(a.out, "tilemask%d.bin" % i))
print("tilemasks written")
