#!/usr/bin/env python3
"""Per-function cycle report for m68kprof output.

usage: report.py prof.bin bench.elf [--top N] [--ticks T] [--lines FUNC]
  --ticks T   divide by T to show cycles per tick (and raster lines: 454 cycles per PAL line)
  --lines F   also list the hottest instructions inside functions matching F (substring)
"""
import argparse
import bisect
import os
import struct
import subprocess

TOOLBIN = os.path.expanduser("~/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux/opt/bin")
OBJDUMP = os.path.join(TOOLBIN, "m68k-amiga-elf-objdump")
CYCLES_PER_LINE = 454.0


def symbols(elf):
    out = subprocess.run([OBJDUMP, "-t", "-C", elf], capture_output=True, text=True, check=True).stdout
    syms = []
    for line in out.splitlines():
        parts = line.split()
        if ".text" not in parts:
            continue
        i = parts.index(".text")
        try:
            addr = int(parts[0], 16)
            size = int(parts[i + 1], 16)
        except (ValueError, IndexError):
            continue
        if size:
            syms.append((addr, size, " ".join(parts[i + 2:])))
    syms.sort()
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("prof")
    ap.add_argument("elf")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--ticks", type=int, default=0)
    ap.add_argument("--lines", default=None)
    a = ap.parse_args()
    d = open(a.prof, "rb").read()
    (n,) = struct.unpack(">I", d[:4])
    pcs = struct.unpack(">%dI" % (2 * n), d[4:4 + 8 * n])
    samples = list(zip(pcs[0::2], pcs[1::2]))
    syms = symbols(a.elf)
    starts = [s[0] for s in syms]
    per = {}
    total = 0
    hot = []
    for pc, c in samples:
        total += c
        i = bisect.bisect_right(starts, pc) - 1
        name = syms[i][2] if i >= 0 and pc < syms[i][0] + syms[i][1] else "?"
        per[name] = per.get(name, 0) + c
        if a.lines and a.lines in name:
            hot.append((c, pc, name))
    div = a.ticks or 1
    unit = "cycles/tick" if a.ticks else "cycles"
    print("total %d cycles%s" % (total, (", %.0f per tick = %.0f raster lines" %
                                          (total / div, total / div / CYCLES_PER_LINE)) if a.ticks else ""))
    print("%12s %6s  function" % (unit, "%"))
    for name, c in sorted(per.items(), key=lambda kv: -kv[1])[:a.top]:
        print("%12.0f %5.1f%%  %s" % (c / div, 100.0 * c / total, name))
    if hot:
        print("\nhottest instructions in *%s*:" % a.lines)
        for c, pc, name in sorted(hot, reverse=True)[:30]:
            print("%12.0f  %06x  %s" % (c / div, pc, name))


if __name__ == "__main__":
    main()
