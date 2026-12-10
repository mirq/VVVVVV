#!/usr/bin/env python3
"""Convert sprite alpha and the original font to row-major 1bpp masks.

GraphicsResources::LoadSprites uses TEX_WHITE before runtime tinting: original
RGB does NOT belong in these files. Alpha>=128 becomes opaque. The original
sheet's 33 partially transparent pixels (247..254) therefore become fully
opaque; this is explicit, and never an RGB/luminance threshold.
"""
import argparse
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from PIL import Image

from room_assets import data_path


def convert_sheet(path, out, width, height):
    im = Image.open(path).convert("RGBA")
    if im.width % width or im.height % height or width % 8:
        raise ValueError("unaligned mask grid")
    count = im.width // width * (im.height // height)
    result = bytearray(struct.pack(">4sHHHH", b"V6MS", 1, count, width, height))
    for y0 in range(0, im.height, height):
        for x0 in range(0, im.width, width):
            for y in range(height):
                for x in range(0, width, 8):
                    byte = sum((im.getpixel((x0 + x + b, y0 + y))[3] >= 128) << (7 - b) for b in range(8))
                    result.append(byte)
                    for b in range(8):
                        assert bool(byte & (128 >> b)) == (im.getpixel((x0 + x + b, y0 + y))[3] >= 128)
    out.write_bytes(result)
    print(f"{out.name}: {count} x {width}x{height}, {len(result)} bytes; alpha roundtrip PASS")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=data_path())
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for name, size in (("sprites", 32), ("flipsprites", 32), ("font", 8)):
        convert_sheet(args.data / "graphics" / (name + ".png"), args.out / (name + ".bin"), size, size)


if __name__ == "__main__":
    main()
