#!/usr/bin/env python3
"""Convert room-local OCS palettes and shared 4-plane 8x8 tile variants.

Lossless apart from the specified nearest-OCS rounding and the deterministic
reduction of rooms whose source art needs more than 15 nonblack colours
(only Lab entries 337/338): closest-pair clustering, see FORMATS.md. Every
room converts; there is no unsupported-flag mode.
"""
import argparse
import json
from pathlib import Path
import shutil
import struct
import sys
from math import isqrt

sys.path.insert(0, str(Path(__file__).resolve().parent))
from room_assets import (common_args, ocs, read_rooms, reduce_palette, room_metadata,
                         room_colours, tile_images, tile_pixel_counts, used_tiles)


def encode_tile(tile, palette, remap=None):
    pixels = list(tile.getdata())
    if any(p[3] not in (0, 255) for p in pixels):
        raise ValueError("partial alpha in tiles cannot be represented losslessly")
    index = {v: i for i, v in enumerate(palette)}
    values = []
    for p in pixels:
        target = ocs(p)
        if remap is not None:
            target = remap.get(target, target)
        values.append(index[target] if p[3] else 0)
    out = bytearray()
    for plane in range(4):
        for y in range(8):
            out.append(sum(((values[y * 8 + x] >> plane) & 1) << (7 - x) for x in range(8)))
    # Separate opacity mask, not a fifth colour plane.
    for y in range(8):
        out.append(sum(bool(pixels[y * 8 + x][3]) << (7 - x) for x in range(8)))
    # Independent pixel decode validates plane order, bit order, reduction
    # mapping and transparency.
    for y in range(8):
        for x in range(8):
            v = sum(((out[plane * 8 + y] >> (7 - x)) & 1) << plane for plane in range(4))
            p = pixels[y * 8 + x]
            target = ocs(p)
            if remap is not None:
                target = remap.get(target, target)
            assert palette[v] == (target if p[3] else 0)
            assert bool(out[32 + y] & (128 >> x)) == bool(p[3])
    return bytes(out)


def tower_asset(tiles):
    """One indexed tower tileset, 30 palettes: colour changes never redraw pixels."""
    base = [0] + sorted({ocs(p) for tile in tiles[:30]
                         for p in tile.getdata() if p[3]} - {0})
    assert len(base) <= 16
    palettes = []
    for state in range(30):
        mapping = {0: 0}
        for tile in range(30):
            for a, b in zip(tiles[tile].getdata(), tiles[tile + state * 30].getdata()):
                assert a[3] == b[3], (state, tile, "tower opacity changed")
                if a[3]:
                    src, dst = ocs(a), ocs(b)
                    assert src not in mapping or mapping[src] == dst, (state, tile, src)
                    mapping[src] = dst
        palettes.extend([mapping[c] for c in base] + [0] * (16 - len(base)))
    return (struct.pack(">4sHH", b"V6TW", 1, 30) +
            struct.pack(">480H", *palettes) +
            b"".join(encode_tile(tile, base) for tile in tiles[:30]))


def final_palettes(values, ts, tiles, palette, remap):
    """Palettes (16 OCS words each) for final_mapcol 1..5: each slot's colour replaced by the
    colour the shifted tile (t - 3k, tiles >= 80 except the animated 740) has at the same
    pixels. Fails if a colour does not map consistently (then the palette swap would be wrong)."""
    result = []
    used = {t for t in values if t > 0}
    for k in range(1, 6):
        cmap = {}
        for t in used:
            t2 = t - 3 * k if t >= 80 and t != 740 else t
            for pa, pb in zip(tiles[ts][t].getdata(), tiles[ts][t2].getdata()):
                if (pa[3] == 255) != (pb[3] == 255):
                    raise ValueError(f"final tile {t} -> {t2}: shapes differ")
                if pa[3] == 255:
                    ca, cb = ocs(pa), ocs(pb)
                    if remap:
                        ca = remap.get(ca, ca)
                    if cmap.setdefault(ca, cb) != cb:
                        raise ValueError(f"final colour step {k}: colour {ca:03x} maps twice")
        pal = [cmap.get(c, c) if c else 0 for c in palette]
        result.append(pal + [0] * (16 - len(pal)))
    return result


def convert(levels, data, out):
    rooms, meta, tiles = read_rooms(levels / "rooms.pak"), room_metadata(levels), tile_images(data)
    palettes = [sorted(room_colours(v, m, tiles) - {0}) for v, m in zip(rooms, meta)]
    out.mkdir(parents=True, exist_ok=True)
    variants = [[bytes(40)] for _ in range(3)]
    lookup = [{bytes(40): 0} for _ in range(3)]
    records = []
    finals = []  # (room id, palettes for final_mapcol 1..5): the final stretch colour cycling
    reduced_ids = []
    pairs_total = 0
    for values, info, colours in zip(rooms, meta, palettes):
        remap = None
        if len(colours) > 15:
            final, remap, error = reduce_palette(tile_pixel_counts(values, info, tiles))
            palette = [0] + final
            reduced_ids.append(info["id"])
            print(f"reduced room {info['id']} ({info['x']},{info['y']}) '{info['name']}': "
                  f"{len(colours)} -> {len(final)} colours, max colour error {isqrt(error)}")
        else:
            palette = [0] + colours
        pairs = []
        ts = info["tileset"]
        if info["area"] == "final" or info["area"] == 4:
            finals.append((info["id"], final_palettes(values, ts, tiles, palette, remap)))
        for tile in sorted(used_tiles(values, info)):
            blob = encode_tile(tiles[ts][tile], palette, remap)
            if blob not in lookup[ts]:
                lookup[ts][blob] = len(variants[ts])
                variants[ts].append(blob)
            pairs.append((tile, lookup[ts][blob]))
        pairs_total += len(pairs)
        name = info["name"].encode("ascii", "replace")
        # 40 characters is wider than the screen anyway; leave a NUL in byte 39.
        name = name[:39].ljust(40, b"\0")
        flags = 2 if info["tower_background"] else 0
        record = struct.pack(">BBHhhHH", info["area"], info["tileset"], flags,
                             info["x"], info["y"], len(pairs), len(palette) - 1)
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
    (out / "tower.bin").write_bytes(tower_asset(tiles[2]))
    # finalpal.bin (V6FP): Map::finalat() shifts every tile >= 80 by -3 per colour step, and the
    # shifted tiles are the same artwork recoloured, so the Amiga keeps the unshifted tiles and
    # swaps the room palette instead
    fp = bytearray(struct.pack(">4sHH", b"V6FP", 1, len(finals)))
    for room_id, pals in finals:
        fp += struct.pack(">H", room_id)
        for pal in pals:
            fp += struct.pack(">16H", *pal)
    (out / "finalpal.bin").write_bytes(bytes(fp))
    print(f"finalpal.bin: {len(finals)} final-level rooms x 5 colour steps, {len(fp)} bytes")
    if (levels / "rooms.pak").resolve() != (out / "rooms.pak").resolve():
        shutil.copyfile(levels / "rooms.pak", out / "rooms.pak")
    (out / "rooms-meta.json").write_text(json.dumps(meta, indent=1) + "\n")
    variant_bytes = sum(len(v) * 40 for v in variants)
    stats = dict(reduced=reduced_ids, variants=[len(v) for v in variants],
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
    args = parser.parse_args()
    convert(args.levels, args.data, args.out)


if __name__ == "__main__":
    main()
