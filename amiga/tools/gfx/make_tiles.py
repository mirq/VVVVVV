#!/usr/bin/env python3
"""Convert room-local OCS palettes and shared 4-plane 8x8 tile variants.

Lossless apart from the specified nearest-OCS rounding. By default palette
overflow is fatal. --allow-unsupported explicitly emits flagged, empty records
for over-budget rooms so the room browser can identify them, never fake them.
"""
import argparse
import json
from pathlib import Path
import shutil
import struct

from room_assets import (common_args, ocs, read_rooms, room_metadata, room_colours,
                         tile_images, used_tiles)


def encode_tile(tile, palette):
    pixels = list(tile.getdata())
    if any(p[3] not in (0, 255) for p in pixels):
        raise ValueError("partial alpha in tiles cannot be represented losslessly")
    index = {v: i for i, v in enumerate(palette)}
    values = [index[ocs(p)] if p[3] else 0 for p in pixels]
    out = bytearray()
    for plane in range(4):
        for y in range(8):
            out.append(sum(((values[y * 8 + x] >> plane) & 1) << (7 - x) for x in range(8)))
    # Separate opacity mask, not a fifth colour bitplane.
    for y in range(8):
        out.append(sum(bool(pixels[y * 8 + x][3]) << (7 - x) for x in range(8)))
    # Independent pixel decode validates plane order, bit order and transparency.
    for y in range(8):
        for x in range(8):
            v = sum(((out[plane * 8 + y] >> (7 - x)) & 1) << plane for plane in range(4))
            assert palette[v] == (ocs(pixels[y * 8 + x]) if pixels[y * 8 + x][3] else 0)
            assert bool(out[32 + y] & (128 >> x)) == bool(pixels[y * 8 + x][3])
    return bytes(out)


def convert(levels, data, out, allow_unsupported=False):
    rooms, meta, tiles = read_rooms(levels / "rooms.pak"), room_metadata(levels), tile_images(data)
    palettes = [sorted(room_colours(v, m, tiles) - {0}) for v, m in zip(rooms, meta)]
    bad = [i for i, p in enumerate(palettes) if len(p) > 15]
    if bad and not allow_unsupported:
        raise ValueError(f"rooms {bad} exceed 15 nonblack colours; see colour_report.txt; "
                         "use --allow-unsupported ONLY for explicitly flagged browser placeholders")
    out.mkdir(parents=True, exist_ok=True)
    variants = [[bytes(40)] for _ in range(3)]
    lookup = [{bytes(40): 0} for _ in range(3)]
    records = []
    pairs_total = 0
    for values, info, colours in zip(rooms, meta, palettes):
        unsupported = len(colours) > 15
        palette = [0] + colours if not unsupported else [0]
        pairs = []
        if not unsupported:
            ts = info["tileset"]
            for tile in sorted(used_tiles(values, info)):
                blob = encode_tile(tiles[ts][tile], palette)
                if blob not in lookup[ts]:
                    lookup[ts][blob] = len(variants[ts])
                    variants[ts].append(blob)
                pairs.append((tile, lookup[ts][blob]))
        pairs_total += len(pairs)
        name = info["name"].encode("ascii", "replace")
        # 40 characters is wider than the screen anyway; leave a NUL in byte 39.
        name = name[:39].ljust(40, b"\0")
        flags = int(unsupported) | (2 if info["tower_background"] else 0)
        record = struct.pack(">BBHhhHH", info["area"], info["tileset"], flags,
                             info["x"], info["y"], len(pairs), len(colours))
        record += struct.pack(">16H", *(palette + [0] * (16 - len(palette)))) + name
        record += b"".join(struct.pack(">HH", *pair) for pair in pairs)
        assert len(record) == 84 + 4 * len(pairs)
        records.append(record)
    offset = 8 + len(records) * 4
    directory = bytearray()
    for record in records:
        directory += struct.pack(">I", offset)
        offset += len(record)
    (out / "roomgfx.pak").write_bytes(struct.pack(">4sHH", b"V6RG", 1, len(records)) +
                                    directory + b"".join(records))
    for ts, blobs in enumerate(variants):
        (out / f"tiles{ts}.bin").write_bytes(struct.pack(">4sHH", b"V6TL", 1, len(blobs)) + b"".join(blobs))
    if (levels / "rooms.pak").resolve() != (out / "rooms.pak").resolve():
        shutil.copyfile(levels / "rooms.pak", out / "rooms.pak")
    (out / "rooms-meta.json").write_text(json.dumps(meta, indent=1) + "\n")
    variant_bytes = sum(len(v) * 40 for v in variants)
    stats = dict(unsupported=bad, variants=[len(v) for v in variants],
                 tile_bytes=variant_bytes + 24, roomgfx_bytes=offset,
                 sparse_pairs=pairs_total, shared_tile_and_remap_bytes=variant_bytes + pairs_total * 4,
                 per_room_tile_and_key_bytes=pairs_total * 42,
                 dense_remap_bytes=sum((max(v) + 1) * 2 for v in rooms))
    (out / "gfx-stats.json").write_text(json.dumps(stats, indent=2) + "\n")
    print(json.dumps(stats, indent=2))
    print("PASS: every emitted tile decoded back to source OCS colour + opacity")
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    common_args(parser)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--allow-unsupported", action="store_true")
    args = parser.parse_args()
    convert(args.levels, args.data, args.out, args.allow_unsupported)


if __name__ == "__main__":
    main()
