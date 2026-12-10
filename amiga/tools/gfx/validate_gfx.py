#!/usr/bin/env python3
"""Independently read emitted binaries and compare all used tiles/masks to PNGs."""
import argparse
from pathlib import Path
import struct

from PIL import Image

from room_assets import (common_args, ocs, read_rooms, room_metadata, room_colours,
                         tile_images, used_tiles)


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
    skipped = []
    for i, (values, info) in enumerate(zip(rooms, meta)):
        offset = struct.unpack_from(">I", rg, 8 + 4 * i)[0]
        area, ts, flags, x, y, count, colours = struct.unpack_from(">BBHhhHH", rg, offset)
        assert (area, ts, x, y) == (info["area"], info["tileset"], info["x"], info["y"])
        expected = room_colours(values, info, tiles) - {0}
        assert colours == len(expected)
        assert bool(flags & 2) == info["tower_background"]
        palette = struct.unpack_from(">16H", rg, offset + 12)
        assert palette[0] == 0
        if flags & 1:
            assert colours > 15 and count == 0
            skipped.append(i)
            continue
        assert colours <= 15 and set(palette) - {0} == expected
        pairs = dict(struct.unpack_from(">HH", rg, offset + 84 + n * 4) for n in range(count))
        assert len(pairs) == count and set(pairs) == used_tiles(values, info)
        for tile, variant in pairs.items():
            blob = packed[ts][variant]
            source = list(tiles[ts][tile].getdata())
            for y in range(8):
                for x in range(8):
                    pixel = source[y * 8 + x]
                    index = sum(((blob[p * 8 + y] >> (7 - x)) & 1) << p for p in range(4))
                    assert palette[index] == (ocs(pixel) if pixel[3] else 0), (i, tile, x, y)
                    assert bool(blob[32 + y] & (128 >> x)) == bool(pixel[3]), (i, tile, x, y)
            checked += 1
    for name, size in (("sprites", 32), ("flipsprites", 32), ("font", 8)):
        im = Image.open(data / "graphics" / (name + ".png")).convert("RGBA")
        blob = (out / (name + ".bin")).read_bytes()
        magic, version, count, width, height = struct.unpack_from(">4sHHHH", blob)
        assert (magic, version, width, height) == (b"V6MS", 1, size, size)
        assert count == im.width // size * (im.height // size)
        assert len(blob) == 12 + count * size * size // 8
        for f in range(count):
            x0, y0 = (f % (im.width // size)) * size, (f // (im.width // size)) * size
            for y in range(size):
                for x in range(size):
                    byte = blob[12 + f * size * size // 8 + y * size // 8 + x // 8]
                    assert bool(byte & (128 >> (x & 7))) == (im.getpixel((x0 + x, y0 + y))[3] >= 128)
    print(f"PASS: {len(rooms)} room metadata records; {checked} room/tile mappings; "
          f"640 masks; explicit unsupported rooms {skipped}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    common_args(parser)
    parser.add_argument("--out", type=Path, required=True, help="directory containing converted assets")
    args = parser.parse_args()
    check(args.levels, args.data, args.out)


if __name__ == "__main__":
    main()
