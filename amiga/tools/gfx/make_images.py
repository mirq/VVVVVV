#!/usr/bin/env python3
"""Convert the large images to V6IM packs (format in FORMATS.md).

Runtime-tinted alpha art becomes 1bpp masks, exactly like sprites.bin:
teleporter.png (10 frames of 96x96, tinted at runtime), the four 320x48
completion banners and elephant.png (464x320, single opaque colour). Alpha
>= 128 is opaque; these sheets contain binary alpha only, and their RGB is
dropped (the original code tints/whitens at runtime). Opaque art with its
own palette becomes 4bpp planar: minimap.png (quantised to at most 15
nonblack colours + black with the shared reduce_palette()) and ending.png
(12 nonblack + black, fits unchanged). Everything is big-endian and every
file is decoded back from disk: pixel-exact against source OCS values.
"""
import argparse
from pathlib import Path
import struct
import sys
from math import isqrt

sys.path.insert(0, str(Path(__file__).resolve().parent))
from PIL import Image

from room_assets import data_path, ocs, reduce_palette, rgb12

KIND_MASK = 0
KIND_PLANAR = 1
HEADER = ">4sHHHHH"  # magic V6IM, version, kind, width, height, frames
HEADER_SIZE = struct.calcsize(HEADER)

# name, kind, frame width, frame height (0 = whole image is one frame)
IMAGES = (
    ("teleporter.png", KIND_MASK, 96, 96),
    ("minimap.png", KIND_PLANAR, 0, 0),
    ("gamecomplete.png", KIND_MASK, 320, 48),
    ("levelcomplete.png", KIND_MASK, 320, 48),
    ("flipgamecomplete.png", KIND_MASK, 320, 48),
    ("fliplevelcomplete.png", KIND_MASK, 320, 48),
    ("ending.png", KIND_PLANAR, 0, 0),
    ("elephant.png", KIND_MASK, 464, 320),
)


def row_bytes(width):
    """Blitter rows want word-aligned starts: pad every row to 16 pixels."""
    return (width + 15) // 16 * 2


def encode_mask(path, width, height):
    im = Image.open(path).convert("RGBA")
    if im.width % width or im.height % height or width % 8:
        raise ValueError(f"{path.name}: unaligned {width}x{height} mask grid")
    pixels = list(im.getdata())
    partial = sum(1 for p in pixels if 0 < p[3] < 255)
    if partial:
        raise ValueError(f"{path.name}: {partial} partial-alpha pixels; masks need binary alpha")
    frames = im.width // width * (im.height // height)
    rb = row_bytes(width)
    out = bytearray(struct.pack(HEADER, b"V6IM", 1, KIND_MASK, width, height, frames))
    for y0 in range(0, im.height, height):
        for x0 in range(0, im.width, width):
            for y in range(height):
                row = bytearray(rb)
                base = (y0 + y) * im.width + x0
                for x in range(width):
                    if pixels[base + x][3] >= 128:
                        row[x >> 3] |= 128 >> (x & 7)
                out += row
    return bytes(out)


def encode_planar(path):
    im = Image.open(path).convert("RGB")
    pixels = list(im.getdata())
    counts = {}
    for p in pixels:
        key = ocs(p)
        counts[key] = counts.get(key, 0) + 1
    counts.pop(0, None)  # black stays slot 0, out of the clustering
    if len(counts) > 15:
        final, remap, error = reduce_palette(counts)
        note = (f", reduced {len(counts)} -> {len(final)} colours, "
                f"max colour error {isqrt(error)}")
    else:
        final = sorted(counts)
        remap = None
        note = f", {len(final)} nonblack colours"
    palette = [0] + final
    index = {v: n for n, v in enumerate(palette)}
    width, height = im.size
    rb = row_bytes(width)
    out = bytearray(struct.pack(HEADER, b"V6IM", 1, KIND_PLANAR, width, height, 1))
    out += struct.pack(">16H", *(palette + [0] * (16 - len(palette))))
    values = [index[(remap or {}).get(ocs(p), ocs(p))] for p in pixels]
    for y in range(height):
        row = values[y * width:(y + 1) * width]
        # Plane-sequential per row: row y emits plane 0..3 back to back.
        for plane in range(4):
            packed = bytearray(rb)
            for x, v in enumerate(row):
                if (v >> plane) & 1:
                    packed[x >> 3] |= 128 >> (x & 7)
            out += packed
    return bytes(out), note


def decode(path):
    """Independent read-back of an emitted file.

    Returns (kind, palette, width, height, frames) with frames[f][y][x]
    holding palette indices (kind 1) or 0/1 opacity (kind 0).
    """
    blob = Path(path).read_bytes()
    magic, version, kind, width, height, frames = struct.unpack_from(HEADER, blob)
    if magic != b"V6IM" or version != 1 or kind not in (KIND_MASK, KIND_PLANAR):
        raise ValueError(f"{path}: bad V6IM header")
    rb = row_bytes(width)
    base = HEADER_SIZE
    palette = None
    if kind == KIND_PLANAR:
        palette = struct.unpack_from(">16H", blob, base)
        base += 32
        planes = 4
    else:
        planes = 1
    assert len(blob) == base + frames * height * rb * planes, path
    result = []
    for f in range(frames):
        fbase = base + f * height * rb * planes
        frame = []
        for y in range(height):
            row = []
            for x in range(width):
                if kind == KIND_MASK:
                    row.append(1 if blob[fbase + y * rb + (x >> 3)] & (128 >> (x & 7)) else 0)
                else:
                    value = 0
                    for plane in range(4):
                        byte = blob[fbase + (y * 4 + plane) * rb + (x >> 3)]
                        value |= ((byte >> (7 - (x & 7))) & 1) << plane
                    row.append(value)
            frame.append(row)
        result.append(frame)
    return kind, palette, width, height, result


def verify(path, source):
    """Decode the written file and compare every pixel with the source PNG."""
    kind, palette, fw, fh, frames = decode(path)
    im = Image.open(source)
    pixels = list(im.convert("RGBA").getdata())
    remap = None
    if kind == KIND_PLANAR:
        # Recompute the deterministic reduction, as the emitter did.
        counts = {}
        for p in pixels:
            key = ocs(p)
            counts[key] = counts.get(key, 0) + 1
        counts.pop(0, None)
        if len(counts) > 15:
            _, remap, _ = reduce_palette(counts)
    across = im.width // fw
    for f, frame in enumerate(frames):
        x0, y0 = (f % across) * fw, (f // across) * fh
        for y in range(fh):
            for x in range(fw):
                p = pixels[(y0 + y) * im.width + x0 + x]
                if kind == KIND_MASK:
                    assert not 0 < p[3] < 255, f"{path.name}: unexpected partial alpha"
                    assert frame[y][x] == (p[3] >= 128), (path.name, f, x, y)
                else:
                    target = ocs(p)
                    if remap is not None:
                        target = remap.get(target, target)
                    assert palette[frame[y][x]] == target, (path.name, f, x, y)
    if kind == KIND_MASK:
        return f"{len(frames)} x {fw}x{fh} mask"
    return f"{fw}x{fh} planar, palette {sum(1 for v in palette if v)} used"


def preview(path, source, out_dir):
    """Write a PNG decoded from the emitted binary; measure error vs source."""
    kind, palette, fw, fh, frames = decode(path)
    im = Image.open(source)
    across = im.width // fw
    sheet = Image.new("RGBA" if kind == KIND_MASK else "RGB", im.size)
    worst = (0, None)
    for f, frame in enumerate(frames):
        x0, y0 = (f % across) * fw, (f // across) * fh
        box = Image.new("RGBA" if kind == KIND_MASK else "RGB", (fw, fh))
        if kind == KIND_MASK:
            box.putdata([(255, 255, 255, 255 * bit) for row in frame for bit in row])
            sheet.paste(box, (x0, y0), box)
        else:
            rgb_source = im.convert("RGB")
            data = []
            for y in range(fh):
                for x in range(fw):
                    rgb = rgb12(palette[frame[y][x]])
                    data.append(rgb)
                    p = rgb_source.getpixel((x0 + x, y0 + y))
                    d = sum((a - b) ** 2 for a, b in zip(rgb, p))
                    if d > worst[0]:
                        worst = (d, (x0 + x, y0 + y, p))
            box.putdata(data)
            sheet.paste(box, (x0, y0))
    sheet.save(out_dir / (path.stem + "-preview.png"))
    if kind == KIND_MASK:
        return f"{path.name} preview: {len(frames)} frame(s), mask alpha mismatches 0"
    d, (x, y, p) = worst
    got = sheet.getpixel((x, y))
    return (f"{path.name} preview: {im.width}x{im.height}, max per-pixel colour error "
            f"{isqrt(d)}/255 at ({x},{y}) #{'%02X%02X%02X' % p} -> #{'%02X%02X%02X' % got}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=data_path())
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--preview", type=Path,
                        help="also write decoded-back preview PNGs here")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    if args.preview:
        args.preview.mkdir(parents=True, exist_ok=True)
    for name, kind, width, height in IMAGES:
        source = args.data / "graphics" / name
        if kind == KIND_MASK:
            blob = encode_mask(source, width, height)
        else:
            blob, note = encode_planar(source)
        target = args.out / (source.stem + ".bin")
        target.write_bytes(blob)
        shape = verify(target, source)
        print(f"{target.name}: {shape}, {len(blob)} bytes; decode roundtrip PASS"
              + (note if kind == KIND_PLANAR else ""))
        if args.preview:
            print(f"  {preview(target, source, args.preview)}")


if __name__ == "__main__":
    main()
