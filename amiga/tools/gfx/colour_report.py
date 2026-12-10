#!/usr/bin/env python3
"""Measure original room tile colours after nearest-OCS rounding."""
import argparse
from collections import Counter
from pathlib import Path

from PIL import Image

from room_assets import (AREAS, common_args, read_rooms, room_metadata,
                         room_colours, tile_images)


def sheet_facts(data, filename, size):
    im = Image.open(data / "graphics" / filename).convert("RGBA")
    counts = Counter(im.getdata())
    colours = sorted({p[:3] for p in counts if p[3]})
    partial = sum(n for p, n in counts.items() if 0 < p[3] < 255)
    exceptions = []
    for y in range(0, im.height, size):
        for x in range(0, im.width, size):
            pixels = list(im.crop((x, y, x + size, y + size)).getdata())
            visible = {p[:3] for p in pixels if p[3]}
            if visible - {(255, 255, 255)}:
                exceptions.append((y // size * (im.width // size) + x // size, len(visible)))
    return [
        f"{filename}: {im.width}x{im.height}, {im.width // size * (im.height // size)} "
        f"{size}x{size} frames; {len(colours)} nontransparent RGB colours; {partial} partial-alpha pixels.",
        f"  All nontransparent pixels white? {'NO' if exceptions else 'YES'}",
        "  Non-white frames (index:number of RGB colours): " +
        (", ".join(f"{i}:{n}" for i, n in exceptions) or "none"),
        "  RGB: " + ", ".join("#%02X%02X%02X" % c for c in colours),
    ]


def report(levels, data):
    rooms, meta, tiles = read_rooms(levels / "rooms.pak"), room_metadata(levels), tile_images(data)
    palettes = [room_colours(v, m, tiles) for v, m in zip(rooms, meta)]
    n = [len(c - {0}) for c in palettes]
    actual = [len(c) for c in palettes]
    bad = [i for i, value in enumerate(n) if value > 15]
    distinct = {tuple(sorted(c - {0})) for c in palettes}
    out = [
        "VVVVVV -> OCS colour measurement (nearest n*17, alpha==255 only)",
        "Source: original tiles; tile zero skipped except tower background. Black uses slot 0.",
        "422 room arrays (including 5 fallbacks), 4 tower maps, tower colstate=0.",
        f"All 426 entries: opaque distinct max={max(actual)}, avg={sum(actual)/len(actual):.3f}; "
        f"nonblack max={max(n)}, avg={sum(n)/len(n):.3f}.",
        f"422 rooms only: nonblack max={max(n[:422])}, avg={sum(n[:422])/422:.3f}.",
        f"Entries needing >15 NONBLACK colours: {len(bad)}: " + (", ".join(map(str, bad)) or "none"),
        f"Distinct exact nonblack palette sets (no merging): {len(distinct)}.",
        f"Distinct sets fitting 15 slots: {sum(len(c) <= 15 for c in distinct)}.",
        "This counts exact palette sets, not an NP-hard minimum covering palettes with extra colours.",
        "",
    ]
    for area, name in enumerate(AREAS):
        indexes = [m["id"] for m in meta if m["area"] == area]
        out.append(f"{name}: entries={len(indexes)}, nonblack max={max(n[i] for i in indexes)}, "
                   f"avg={sum(n[i] for i in indexes)/len(indexes):.3f}")
    out += ["", "id area game_x game_y tileset opaque nonblack colours (12-bit) name"]
    for m, c in zip(meta, palettes):
        out.append(f"{m['id']:3} {AREAS[m['area']]:12} {m['x']:6} {m['y']:6} "
                   f"{m['tileset']} {len(c):2} {len(c-{0}):2} "
                   f"{' '.join(f'{v:03X}' for v in sorted(c))} | {m['name']}")
    out += ["", "Tower colour states (drawtile3 uses tile + colstate*30):"]
    for state in range(30):
        cs = [room_colours(rooms[i], meta[i], tiles, state) for i in range(422, 426)]
        combined = [len((cs[i] | cs[2]) - {0}) for i in (0, 1, 3)]
        out.append(f"colstate {state:2}: maps nonblack "
                   f"{','.join(str(len(c-{0})) for c in cs)}; "
                   f"foreground+background nonblack {combined}")
    out += ["", "Sprites/font (raw PNG facts, not an assumption):"]
    for name, size in (("sprites.png", 32), ("flipsprites.png", 32), ("font.png", 8)):
        out += sheet_facts(data, name, size)
    out += [
        "",
        "Scope: static tile pixels only; entities, teleporter/minimap/endings, dynamic",
        "backgrounds and one-way recolouring are not included. Finalclass room arrays",
        "are measured before Map::changefinalcol/finalat runtime index shifts; these",
        "must be incorporated when the gameplay renderer is connected.",
        "Spacestation2 rn(50,50) = game (112,114), Outer Hull (entry 0).",
        "Game::start() sets game save default (104,110), Otherlevel entry 134,",
        "not Spacestation2. Other start modes/scripts may use different positions.",
        "GraphicsResources::LoadSprites whitens raw sprite RGB with TEX_WHITE",
        "before tinting. Alpha masks are valid despite the raw non-white colours;",
        "33 partially opaque normal-sheet pixels become opaque in the 1bpp output.",
        "Names are the first source literal; conditional/scripted names are not evaluated.",
    ]
    return "\n".join(out) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    common_args(parser)
    parser.add_argument("--out", type=Path, default=Path(__file__).with_suffix(".txt"))
    args = parser.parse_args()
    text = report(args.levels, args.data)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text)
    print("\n".join(text.splitlines()[:16]))
    print(f"Full report: {args.out}")


if __name__ == "__main__":
    main()
