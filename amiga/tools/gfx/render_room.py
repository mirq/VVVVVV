#!/usr/bin/env python3
"""Reference tile-only render directly from rooms.pak + original PNGs.

No converted tile data is read. Black backdrop, no entities/scripts or animated
backgrounds; --ocs applies the one agreed colour rounding. Optional browser
border/label/player are independently composited from original PNG glyphs.
"""
import argparse
from pathlib import Path

from PIL import Image

from room_assets import (common_args, ocs, read_rooms, rgb12, room_metadata,
                         tile_images)


def render(levels, data, entry, ocs_round=False, tower_colour=0, row=0):
    values = read_rooms(levels / "rooms.pak")[entry]
    info = room_metadata(levels)[entry]
    tiles = tile_images(data)[info["tileset"]]
    height = min(30, len(values) // 40 - row) * 8
    if height <= 0:
        raise ValueError("row outside map")
    result = Image.new("RGBA", (320, height), (0, 0, 0, 255))
    for y in range(height // 8):
        for x in range(40):
            t = values[(row + y) * 40 + x]
            if t > 0 or info["tower_background"]:
                tile = tiles[t + (tower_colour * 30 if info["tileset"] == 2 else 0)].copy()
                if ocs_round:
                    tile.putdata([(*rgb12(ocs(p)), p[3]) for p in tile.getdata()])
                result.alpha_composite(tile, (x * 8, y * 8))
    return result.convert("RGB"), info


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    common_args(parser)
    parser.add_argument("--id", type=int, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--ocs", action="store_true")
    parser.add_argument("--tower-colour", type=int, default=0)
    parser.add_argument("--row", type=int, default=0, help="first tile row (tower)")
    parser.add_argument("--browser", action="store_true", help="256px, room name + player as in browser")
    parser.add_argument("--sprite-x", type=int, default=144)
    parser.add_argument("--sprite-y", type=int, default=176, help="game-area y")
    args = parser.parse_args()
    image, info = render(args.levels, args.data, args.id, args.ocs, args.tower_colour, args.row)
    if args.browser:
        canvas = Image.new("RGB", (320, 256))
        canvas.paste(image, (0, 8))
        font = Image.open(args.data / "graphics/font.png").convert("RGBA")
        name = info["name"].encode("ascii", "replace")[:39]
        x = (320 - len(name) * 8) // 2
        for c in name:
            glyph = font.crop((c % 16 * 8, c // 16 * 8, c % 16 * 8 + 8, c // 16 * 8 + 8))
            canvas.paste((255, 255, 255), (x, 248, x + 8, 256), glyph.getchannel("A"))
            x += 8
        sprite = Image.open(args.data / "graphics/sprites.png").convert("RGBA").crop((0, 0, 32, 32))
        alpha = sprite.getchannel("A").point(lambda a: 255 if a >= 128 else 0)
        canvas.paste(rgb12(0xAEE), (args.sprite_x, args.sprite_y + 8,
                                   args.sprite_x + 32, args.sprite_y + 40), alpha)
        image = canvas
    args.out.parent.mkdir(parents=True, exist_ok=True)
    image.save(args.out)
    print(f"{args.out}: entry {args.id}, ({info['x']},{info['y']}), {info['name']!r}")


if __name__ == "__main__":
    main()
