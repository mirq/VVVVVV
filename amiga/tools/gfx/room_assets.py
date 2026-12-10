#!/usr/bin/env python3
"""Shared, read-only room-pack/PNG/metadata helpers for the graphics tools.

The generated sources, NOT hand-maintained ID ranges, identify each room.
Coordinate inverses below mirror the five loadlevel() prologues. Metadata is
for an asset browser, not a replacement for conditional original level logic.
"""
import json
import os
from pathlib import Path
import re
import struct

from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
DEFAULT_LEVELS = ROOT / "amiga/build/levels"
AREAS = ("spacestation", "other", "lab", "warp", "final", "tower")
FILES = ("Spacestation2.cpp", "Otherlevel.cpp", "Labclass.cpp",
         "WarpClass.cpp", "Finalclass.cpp", "Tower.cpp")
TILE_FILES = ("tiles.png", "tiles2.png", "tiles3.png")


def data_path(value=None):
    return Path(value or os.environ.get("VVVVVV_DATA", "~/vvvvvv-data/data")).expanduser()


def ocs(rgb):
    """Nearest 12-bit OCS colour. No floating point or banker's rounding."""
    r, g, b = ((v + 8) // 17 for v in rgb[:3])
    return (r << 8) | (g << 4) | b


def rgb12(value):
    return ((value >> 8) * 17, ((value >> 4) & 15) * 17, (value & 15) * 17)


def reduce_palette(counts, max_colours=15):
    """Deterministic reduction of an over-budget OCS palette.

    Used ONLY when a room (Lab entries 337/338) or an image (minimap.png)
    needs more than `max_colours` nonblack colours. `counts` maps OCS colours
    to opaque pixel counts; black (0x000) is ignored, it stays slot 0.
    Repeatedly merges the two closest colours by Euclidean RGB distance on
    the n*17 channels, ties keeping the lowest-index pair; the merged colour
    is the pixel-count-weighted average rounded to the nearest n*17 (halves
    up, like ocs()). A merged colour that equals a surviving cluster joins
    it. Clusters stay sorted by colour.
    Returns (final sorted colours, {original colour: final colour},
    max squared 8-bit RGB error over the mapped originals).
    """
    clusters = [[c, counts[c], [c]] for c in sorted(counts) if c and counts[c] > 0]
    while len(clusters) > max_colours:
        best = None
        for i, (c1, _, _) in enumerate(clusters):
            r1, g1, b1 = rgb12(c1)
            for j in range(i + 1, len(clusters)):
                r2, g2, b2 = rgb12(clusters[j][0])
                dist = (r1 - r2) ** 2 + (g1 - g2) ** 2 + (b1 - b2) ** 2
                if best is None or dist < best[0]:
                    best = (dist, i, j)
        _, i, j = best
        n = clusters[i][1] + clusters[j][1]
        merged = 0
        for shift in (8, 4, 0):
            total = (clusters[i][1] * ((clusters[i][0] >> shift) & 15) +
                     clusters[j][1] * ((clusters[j][0] >> shift) & 15))
            merged |= ((total * 2 + n) // (n * 2)) << shift
        originals = clusters[i][2] + clusters[j][2]
        del clusters[j], clusters[i]
        slot = next((k for k, c in enumerate(clusters) if c[0] == merged), None)
        if slot is None:
            slot = next((k for k, c in enumerate(clusters) if c[0] > merged),
                        len(clusters))
            clusters.insert(slot, [merged, n, originals])
        else:
            clusters[slot][1] += n
            clusters[slot][2] += originals
    mapping = {o: c for c, _, originals in clusters for o in originals}
    error = max((sum((a - b) ** 2 for a, b in zip(rgb12(o), rgb12(mapping[o])))
                 for o in mapping), default=0)
    return [c for c, _, _ in clusters], mapping, error


def read_rooms(path):
    """Strict independent Python decoder; the runtime uses existing roompack.c."""
    data = Path(path).read_bytes()
    if len(data) < 8:
        raise ValueError("short room pack")
    magic, version, count = struct.unpack_from(">4sHH", data)
    if magic != b"V6RP" or version != 1 or len(data) < 8 + count * 8:
        raise ValueError("bad room pack header")
    entries = [struct.unpack_from(">IHH", data, 8 + i * 8) for i in range(count)]
    rooms = []
    for i, (offset, nshorts, reserved) in enumerate(entries):
        end = entries[i + 1][0] if i + 1 < count else len(data)
        if reserved or not 8 + count * 8 <= offset < end <= len(data):
            raise ValueError(f"bad directory entry {i}")
        values = []
        p = offset
        while p < end and len(values) < nshorts:
            c = data[p]
            p += 1
            n = c + 1 if c < 64 else (c - 64 + 1 if c < 128 else c - 128 + 2)
            if len(values) + n > nshorts:
                raise ValueError(f"overlong entry {i}")
            if c < 64:
                if p + n * 2 > end:
                    raise ValueError(f"truncated literal {i}")
                values.extend(struct.unpack_from(f">{n}h", data, p))
                p += n * 2
            elif c < 128:
                if len(values) < 40:
                    raise ValueError(f"invalid copy-up {i}")
                for _ in range(n):
                    values.append(values[-40])
            else:
                if p + 2 > end:
                    raise ValueError(f"truncated run {i}")
                value = struct.unpack_from(">h", data, p)[0]
                p += 2
                values.extend([value] * n)
        if len(values) != nshorts or p != end:
            raise ValueError(f"entry {i} length mismatch")
        rooms.append(values)
    return rooms


def uncomment(text):
    # Keep quoted strings; remove comments which sometimes contain roomnames.
    return re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/',
                  lambda m: m[0] if m[0].startswith('"') else " ",
                  text, flags=re.S)


def game_coords(area, x, y):
    if area == 0:
        return x + 62, y + 64
    if area == 1:
        return x + 100, y + 100
    if area == 2:
        return x + 52, (y + 46 if y >= 54 else y + 66)
    if area == 3:
        return x + 64, y + 51
    return x, y


def room_metadata(levels=DEFAULT_LEVELS):
    levels = Path(levels)
    manifest = json.loads((levels / "rooms.json").read_text())
    result = [None] * len(manifest)
    for area, filename in enumerate(FILES):
        text = uncomment((levels / "src" / filename).read_text())
        if area == 5:
            names = ("Panic Room", "The Final Challenge", "Tower background", "The Tower")
            for name, match in zip(names, re.finditer(r"roompack_load\((\d+),", text)):
                entry = int(match[1])
                result[entry] = dict(id=entry, area=area, tileset=2, x=-32768,
                                     y=-32768, name=name, tower_background=name == names[2])
            continue
        labels = list(re.finditer(r"case\s+rn\(\s*(-?\d+)\s*,\s*(-?\d+)\s*\)\s*:|default\s*:", text))
        for i, label in enumerate(labels):
            block = text[label.end():labels[i + 1].start() if i + 1 < len(labels) else len(text)]
            calls = list(re.finditer(r"roompack_get\((\d+)\)", block))
            if not calls:
                continue
            x, y = game_coords(area, int(label[1]), int(label[2])) if label[1] else (-32768, -32768)
            ts = re.findall(r"\broomtileset\s*=\s*(\d+)\s*;", block)
            tileset = int(ts[-1]) if area == 1 and ts else (0 if area == 0 else 1)
            names = re.findall(r'\broomname\s*=\s*("(?:\\.|[^"\\])*")', block)
            # First literal is a reproducible browser label, not a simulated script.
            name = json.loads(names[0]) if names else ("" if area == 1 else "Untitled room")
            for match in calls:
                entry = int(match[1])
                result[entry] = dict(id=entry, area=area, tileset=tileset,
                                     x=x, y=y, name=name, tower_background=False)
    if any(v is None for v in result):
        raise ValueError(f"unmapped entries {[i for i, v in enumerate(result) if v is None]}")
    for info, source in zip(result, manifest):
        info.update(file=source["file"], line=source["line"], nshorts=source["nshorts"])
    return result


def tile_images(data=None):
    sheets = [Image.open(data_path(data) / "graphics" / name).convert("RGBA") for name in TILE_FILES]
    return [[im.crop((x, y, x + 8, y + 8))
             for y in range(0, im.height, 8) for x in range(0, im.width, 8)] for im in sheets]


def used_tiles(values, info, tower_colour=0):
    """drawmap/drawtowermap skip <=0; updatetowerbackground DOES draw zero."""
    return {t + (tower_colour * 30 if info["tileset"] == 2 else 0)
            for t in values if t > 0 or info["tower_background"]}


def tile_colours(tile):
    return {ocs(p) for p in tile.getdata() if p[3] == 255}


def tile_pixel_counts(values, info, tiles):
    """Opaque pixel counts per OCS colour over the room's used tiles.

    Input to reduce_palette(); the weight is source pixel multiplicity, so a
    hue used by one tile merges before a room-filling hue does.
    """
    counts = {}
    for tile in used_tiles(values, info):
        for p in tiles[info["tileset"]][tile].getdata():
            if p[3] == 255:
                key = ocs(p)
                counts[key] = counts.get(key, 0) + 1
    return counts


def room_colours(values, info, tiles, tower_colour=0):
    colours = set()
    for tile in used_tiles(values, info, tower_colour):
        if tile < 0 or tile >= len(tiles[info["tileset"]]):
            raise ValueError(f"entry {info['id']}: tile {tile} outside tileset")
        colours.update(tile_colours(tiles[info["tileset"]][tile]))
    return colours


def common_args(parser):
    parser.add_argument("--levels", type=Path, default=DEFAULT_LEVELS,
                        help="extract_rooms.py output (rooms.pak/json and src/)")
    parser.add_argument("--data", type=Path, default=data_path(), help="original data directory")
