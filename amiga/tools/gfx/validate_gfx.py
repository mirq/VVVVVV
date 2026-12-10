#!/usr/bin/env python3
"""Independently read emitted binaries and compare all used tiles/masks to PNGs."""
import argparse
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from PIL import Image

from room_assets import (common_args, ocs, read_rooms, reduce_palette, room_metadata,
                         room_colours, tile_images, tile_pixel_counts, used_tiles)


def check(levels, data, out):
    rooms, meta, tiles = read_rooms(levels / "rooms.pak"), room_metadata(levels), tile_images(data)
    rg = (out / "roomgfx.pak").read_bytes()
    assert struct.unpack_from(">4sHH", rg) == (b"V6RG", 1, len(rooms))
    packed = []
    for ts in range(3):
        blob = (out / f"tiles{ts}.bin").read_bytes()
        magic, version, count = struct.unpack_from(">4sHH", blob)
        assert (magic, version, len(blob)) == (b"V6TL", 1, 8 + count * 40)
        packed.append([blob[8 + i * 40:48 + i * 40] for i in range(count)])
    checked = 0
    reduced = []
    for i, (values, info) in enumerate(zip(rooms, meta)):
        offset = struct.unpack_from(">I", rg, 8 + 4 * i)[0]
        area, ts, flags, x, y, count, colours = struct.unpack_from(">BBHhhHH", rg, offset)
        assert (area, ts, x, y) == (info["area"], info["tileset"], info["x"], info["y"])
        expected = room_colours(values, info, tiles) - {0}
        assert bool(flags & 2) == info["tower_background"]
        assert not flags & 1, "flag bit 0 belonged to the removed unsupported mode"
        palette = struct.unpack_from(">16H", rg, offset + 12)
        assert palette[0] == 0
        remap = None
        if len(expected) > 15:
            # Recompute the deterministic reduction from source pixels.
            final, remap, _ = reduce_palette(tile_pixel_counts(values, info, tiles))
            assert colours == len(final) and list(palette) == [0] + final, i
            reduced.append(i)
        else:
            assert colours == len(expected)
            assert set(palette) - {0} == expected
        pairs = dict(struct.unpack_from(">HH", rg, offset + 84 + n * 4) for n in range(count))
        assert len(pairs) == count and set(pairs) == used_tiles(values, info)
        for tile, variant in pairs.items():
            blob = packed[ts][variant]
            source = list(tiles[ts][tile].getdata())
            for y in range(8):
                for x in range(8):
                    pixel = source[y * 8 + x]
                    index = sum(((blob[p * 8 + y] >> (7 - x)) & 1) << p for p in range(4))
                    target = ocs(pixel)
                    if remap is not None:
                        target = remap.get(target, target)
                    assert palette[index] == (target if pixel[3] else 0), (i, tile, x, y)
                    assert bool(blob[32 + y] & (128 >> x)) == bool(pixel[3]), (i, tile, x, y)
            checked += 1
    tower = (out / "tower.bin").read_bytes()
    assert struct.unpack_from(">4sHH", tower) == (b"V6TW", 1, 30)
    assert len(tower) == 8 + 30 * 32 + 30 * 40
    for state in range(30):
        palette = struct.unpack_from(">16H", tower, 8 + state * 32)
        assert palette[0] == 0
        for tile in range(30):
            blob = tower[968 + tile * 40:1008 + tile * 40]
            source = list(tiles[2][state * 30 + tile].getdata())
            for y in range(8):
                for x in range(8):
                    pixel = source[y * 8 + x]
                    index = sum(((blob[p * 8 + y] >> (7 - x)) & 1) << p for p in range(4))
                    assert palette[index] == (ocs(pixel) if pixel[3] else 0), (state, tile, x, y)
                    assert bool(blob[32 + y] & (128 >> x)) == bool(pixel[3]), (state, tile, x, y)
    repo_font = Path(__file__).resolve().parents[3] / "desktop_version" / "fonts" / "font.png"
    for name, size in (("sprites", 32), ("flipsprites", 32), ("font", 8)):
        # the font comes from the game's own fonts/font.png, first 352 glyphs (make_masks.py)
        src = repo_font if name == "font" else data / "graphics" / (name + ".png")
        im = Image.open(src).convert("RGBA")
        blob = (out / (name + ".bin")).read_bytes()
        magic, version, count, width, height = struct.unpack_from(">4sHHHH", blob)
        assert (magic, version, width, height) == (b"V6MS", 1, size, size)
        expect = im.width // size * (im.height // size)
        assert count == (min(expect, 352) if name == "font" else expect)
        assert len(blob) == 12 + count * size * size // 8
        for f in range(count):
            x0, y0 = (f % (im.width // size)) * size, (f // (im.width // size)) * size
            for y in range(size):
                for x in range(size):
                    byte = blob[12 + f * size * size // 8 + y * size // 8 + x // 8]
                    assert bool(byte & (128 >> (x & 7))) == (im.getpixel((x0 + x, y0 + y))[3] >= 128)
    print(f"PASS: {len(rooms)} room metadata records; {checked} room/tile mappings; "
          f"640 masks; 30 tower palettes x 30 tiles; reduced rooms {reduced}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    common_args(parser)
    parser.add_argument("--out", type=Path, required=True, help="directory containing converted assets")
    args = parser.parse_args()
    check(args.levels, args.data, args.out)


if __name__ == "__main__":
    main()
