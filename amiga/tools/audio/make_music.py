#!/usr/bin/env python3
"""Convert VVVVVV's soundtrack to streamable 8-bit mono files for the Amiga.

The A500 cannot hold minutes of music in RAM, and ProTracker arrangements cannot be made
automatically, so the hard-disk build streams raw 8-bit samples from disk: about
RATE bytes per second, double-buffered in chip RAM, played on two Paula channels
(left + right) while the other two play sound effects.

Input : $VVVVVV_DATA/vvvvvvmusic.vvv (the game's music blob: 128 headers of
        {char name[48]; i32 start; i32 size; u8 valid; pad} = 60 bytes each,
        little-endian, followed by the OGG files back to back)
Output: <out>/music/NN.v6m, NN = the game's track index (BinaryBlob.h TRACK_NAMES order)

.v6m layout (big-endian):
    char magic[4] "V6MU"
    u16  version  1
    u16  rate     sample rate in Hz
    u32  length   number of samples (bytes) that follow
    u32  loop     sample index where playback restarts after the end (0 = whole track)
    s8   data[length]    padded with zeros to a multiple of 512 bytes (not counted in length)

Needs ffmpeg on the host for OGG decoding.
"""
import argparse
import os
import struct
import subprocess
import sys

import numpy as np

TRACKS = ["0levelcomplete", "1pushingonwards", "2positiveforce", "3potentialforanything",
          "4passionforexploring", "5intermission", "6presentingvvvvvv", "7gamecomplete",
          "8predestinedfate", "9positiveforcereversed", "10popularpotpourri",
          "11pipedream", "12pressurecooker", "13pacedenergy", "14piercingthesky",
          "predestinedfatefinallevel"]
HEADER_SIZE = 60
HEADER_COUNT = 128


def read_blob(path):
    d = open(path, "rb").read()
    off = HEADER_SIZE * HEADER_COUNT
    files = {}
    for i in range(HEADER_COUNT):
        h = d[i * HEADER_SIZE:(i + 1) * HEADER_SIZE]
        if not h[56]:
            continue
        name = h[:48].split(b"\0")[0].decode()
        size = struct.unpack("<i", h[52:56])[0]
        files[os.path.splitext(os.path.basename(name))[0]] = d[off:off + size]
        off += size
    return files


def decode(ogg, rate):
    p = subprocess.run(["ffmpeg", "-v", "error", "-i", "pipe:0", "-ac", "1", "-ar", str(rate),
                        "-af", "lowpass=f=%d" % (rate * 45 // 100),
                        "-f", "s16le", "pipe:1"], input=ogg, capture_output=True, check=True)
    return np.frombuffer(p.stdout, dtype="<i2").astype(np.float64) / 32768.0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", default=os.environ.get(
        "VVVVVV_DATA", os.path.expanduser("~/vvvvvv-data/data")))
    ap.add_argument("--out", required=True)
    ap.add_argument("--rate", type=int, default=8000)
    args = ap.parse_args()

    files = read_blob(os.path.join(args.data, "vvvvvvmusic.vvv"))
    outdir = os.path.join(args.out, "music")
    os.makedirs(outdir, exist_ok=True)
    total = 0
    for idx, name in enumerate(TRACKS):
        if name not in files:
            sys.exit("track %s missing from blob" % name)
        x = decode(files[name], args.rate)
        peak = np.percentile(np.abs(x), 99.9) or 1.0
        s = np.clip(np.round(x / peak * 120), -128, 127).astype(np.int8)
        pad = (-len(s)) % 512
        with open(os.path.join(outdir, "%02d.v6m" % idx), "wb") as f:
            f.write(struct.pack(">4sHHII", b"V6MU", 1, args.rate, len(s), 0))
            f.write(s.tobytes())
            f.write(bytes(pad))
        total += 16 + len(s) + pad
        print("%02d %-28s %7.1f s %9d bytes" % (idx, name, len(s) / args.rate, len(s)))
    print("total %d bytes" % total)


if __name__ == "__main__":
    main()
