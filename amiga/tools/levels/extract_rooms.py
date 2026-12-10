#!/usr/bin/env python3
"""Move VVVVVV's room tile arrays out of the C++ sources into a packed file.

Input : the original level sources in desktop_version/src
        (Spacestation2, Otherlevel, Labclass, WarpClass, Finalclass, Tower .cpp).
Output: <out>/rooms.pak        big-endian room pack (format below)
        <out>/src/<File>.cpp   the same sources with every tile array replaced
                               by a call into the pack (roompack.h)
        <out>/rooms.json       per-entry manifest (file, line, length)

The original sources are not modified. Only the array literals change; the
room-setup code (entities, names, conditionals) is kept byte for byte.

Pack format, all integers big-endian:
    char  magic[4]   "V6RP"
    u16   version    1
    u16   count      number of entries
    count x { u32 offset; u16 nshorts; u16 reserved }   offset from file start
    data: one RLE stream per entry, decoding to nshorts signed 16-bit values
        control byte c:
          0x00-0x3F  literal: (c + 1) s16 values follow
          0x40-0x7F  copy-up: repeat (c - 0x40 + 1) values, each taken from
                     40 positions earlier in the output (the row above)
          0x80-0xFF  run: one s16 follows, repeated (c - 0x80 + 2) times
"""
import argparse
import json
import os
import re
import struct
import sys

LEVEL_FILES = ["Spacestation2.cpp", "Otherlevel.cpp", "Labclass.cpp",
               "WarpClass.cpp", "Finalclass.cpp", "Tower.cpp"]

# static const short contents[] = { ... };   /  contents[1200] = {0};
ROOM_RE = re.compile(
    r"static const short (contents|tmap)\[(\d*)\]\s*=\s*\{(.*?)\};", re.S)
# Tower copies its arrays into members: SDL_memcpy(member, tmap, sizeof(member));
TOWER_COPY_RE = re.compile(
    r"SDL_memcpy\((\w+),\s*tmap,\s*sizeof\(\1\)\);")

ROOM_SHORTS = 1200


def parse_values(body, declared):
    vals = [int(v) for v in re.split(r"[,\s]+", body.strip()) if v != ""]
    if declared:
        n = int(declared)
        if len(vals) > n:
            raise ValueError("initialiser longer than array")
        vals += [0] * (n - len(vals))
    return vals


ROW = 40   # every map in VVVVVV is 40 tiles wide


def rle_encode(vals):
    out = bytearray()
    lit = []

    def flush():
        if lit:
            out.append(len(lit) - 1)
            for v in lit:
                out.extend(struct.pack(">h", v))
            del lit[:]

    i, n = 0, len(vals)
    while i < n:
        j = i
        while j < n and vals[j] == vals[i] and j - i < 129:
            j += 1
        run = j - i
        k = i
        while k < n and k >= ROW and vals[k] == vals[k - ROW] and k - i < 64:
            k += 1
        up = k - i
        if up >= 2 and up >= run:
            flush()
            out.append(0x40 + up - 1)
            i = k
        elif run >= 2:
            flush()
            out.append(0x80 + run - 2)
            out.extend(struct.pack(">h", vals[i]))
            i = j
        else:
            lit.append(vals[i])
            i += 1
            if len(lit) == 64:
                flush()
    flush()
    return bytes(out)


def rle_decode(data, nshorts):
    out = []
    p = 0
    while len(out) < nshorts:
        c = data[p]
        p += 1
        if c < 0x40:
            for _ in range(c + 1):
                out.append(struct.unpack_from(">h", data, p)[0])
                p += 2
        elif c < 0x80:
            for _ in range(c - 0x40 + 1):
                out.append(out[len(out) - ROW])
        else:
            v = struct.unpack_from(">h", data, p)[0]
            p += 2
            out += [v] * (c - 0x80 + 2)
    if len(out) != nshorts:
        raise ValueError("RLE overrun")
    return out, p


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", required=True, help="desktop_version/src")
    ap.add_argument("--out", required=True, help="output directory")
    args = ap.parse_args()

    os.makedirs(os.path.join(args.out, "src"), exist_ok=True)
    entries = []      # (vals, manifest)
    for fname in LEVEL_FILES:
        text = open(os.path.join(args.src, fname), encoding="utf-8").read()
        pieces = []
        last = 0
        tower_pending = None
        for m in ROOM_RE.finditer(text):
            kind, declared, body = m.group(1), m.group(2), m.group(3)
            vals = parse_values(body, declared)
            idx = len(entries)
            line = text.count("\n", 0, m.start()) + 1
            if kind == "contents" and len(vals) != ROOM_SHORTS:
                sys.exit("%s:%d: room array has %d values, expected %d"
                         % (fname, line, len(vals), ROOM_SHORTS))
            entries.append((vals, {"id": idx, "file": fname, "line": line,
                                   "kind": kind, "nshorts": len(vals)}))
            pieces.append(text[last:m.start()])
            if kind == "contents":
                pieces.append("const short* contents = roompack_get(%d); /* %s:%d */"
                              % (idx, fname, line))
            else:
                pieces.append("/* tmap: roompack entry %d (%s:%d) */" % (idx, fname, line))
                tower_pending = idx
            last = m.end()
            if kind == "tmap":
                cm = TOWER_COPY_RE.search(text, last)
                if not cm:
                    sys.exit("%s:%d: no SDL_memcpy for tmap" % (fname, line))
                pieces.append(text[last:cm.start()])
                pieces.append("roompack_load(%d, %s, SDL_arraysize(%s));"
                              % (tower_pending, cm.group(1), cm.group(1)))
                last = cm.end()
        pieces.append(text[last:])
        new = "".join(pieces)
        # The pack accessors live in roompack.h; add it after the first include.
        new = new.replace('#include "', '#include "roompack.h"\n#include "', 1)
        if "static const short contents" in new or "static const short tmap" in new:
            sys.exit("%s: array left behind" % fname)
        with open(os.path.join(args.out, "src", fname), "w", encoding="utf-8") as f:
            f.write(new)

    # Pack
    header = struct.pack(">4sHH", b"V6RP", 1, len(entries))
    table_size = 8 * len(entries)
    blobs = []
    offset = len(header) + table_size
    table = bytearray()
    for vals, man in entries:
        blob = rle_encode(vals)
        dec, used = rle_decode(blob, len(vals))
        assert dec == vals and used == len(blob), "RLE self-check failed"
        table += struct.pack(">IHH", offset, len(vals), 0)
        man["offset"] = offset
        man["packed"] = len(blob)
        blobs.append(blob)
        offset += len(blob)
    with open(os.path.join(args.out, "rooms.pak"), "wb") as f:
        f.write(header)
        f.write(table)
        for b in blobs:
            f.write(b)
    with open(os.path.join(args.out, "rooms.json"), "w") as f:
        json.dump([m for _, m in entries], f, indent=1)

    raw = sum(2 * len(v) for v, _ in entries)
    print("entries %d, raw %d bytes, pack %d bytes" % (len(entries), raw, offset))


if __name__ == "__main__":
    main()
