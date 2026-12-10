#!/usr/bin/env python3
"""Map an Amiga profile.bin (amiga/game/src/platform/prof.c) to functions.

usage: prof_report.py profile.bin vvvvvv.elf [--top N] [--lines]
Needs the Bartman objdump (VSCode extension) to read the ELF symbol table.
"""
import argparse
import bisect
import os
import struct
import subprocess

OBJDUMP = os.path.expanduser(
    "~/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux/opt/bin/m68k-amiga-elf-objdump")


def symbols(elf):
    out = subprocess.run([OBJDUMP, "-t", "-C", elf], capture_output=True, text=True,
                         check=True).stdout
    syms = []
    for line in out.splitlines():
        parts = line.split()
        # addr flags... section size name
        if len(parts) < 5 or ".text" not in parts:
            continue
        try:
            addr = int(parts[0], 16)
            size = int(parts[parts.index(".text") + 1], 16)
        except ValueError:
            continue
        name = " ".join(parts[parts.index(".text") + 2:])
        if size:
            syms.append((addr, size, name))
    syms.sort()
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("profile", help="profile.bin, or '-' with --addr")
    ap.add_argument("elf")
    ap.add_argument("--addr", nargs="*", help="hex .text offsets (from the overlay) to name")
    ap.add_argument("--top", type=int, default=30)
    args = ap.parse_args()

    if args.addr:
        syms = symbols(args.elf)
        starts = [x[0] for x in syms]
        for a in args.addr:
            v = int(a, 16)
            i = bisect.bisect_right(starts, v) - 1
            name = syms[i][2] if i >= 0 and v < syms[i][0] + syms[i][1] + 16 else "?"
            print("%05x  %s+0x%x" % (v, name, v - syms[i][0] if i >= 0 else 0))
        return
    d = open(args.profile, "rb").read()
    magic, code, shift, nb, samples, outside = struct.unpack(">4sIIIII", d[:24])
    assert magic == b"V6PF", magic
    counts = struct.unpack(">%dH" % nb, d[24:24 + 2 * nb])
    syms = symbols(args.elf)
    starts = [s[0] for s in syms]
    per = {}
    unknown = 0
    for b, c in enumerate(counts):
        if not c:
            continue
        addr = b << shift
        i = bisect.bisect_right(starts, addr) - 1
        if i >= 0 and addr < syms[i][0] + syms[i][1] + (1 << shift):
            per[syms[i][2]] = per.get(syms[i][2], 0) + c
        else:
            unknown += c
    total = samples + outside
    print("samples in our code %d, outside (OS/ROM/idle) %d, total %d (%.1f s at 50 Hz)"
          % (samples, outside, total, total / 50.0))
    for name, c in sorted(per.items(), key=lambda kv: -kv[1])[:args.top]:
        print("%6d %5.1f%%  %s" % (c, 100.0 * c / max(1, total), name))
    if unknown:
        print("%6d        (no symbol)" % unknown)


if __name__ == "__main__":
    main()
