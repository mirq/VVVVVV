#!/usr/bin/env python3
"""Convert VVVVVV's sound effects to ACE ptplayer .sfx files (format v2, uncompressed).

Input : $VVVVVV_DATA/sounds/*.wav (44.1 kHz 16-bit, mono or stereo)
Output: <out>/sfx/NN.sfx, NN = the game's sound index (Music.cpp add_builtin_sound order,
        Music.h Sound_* enum), plus <out>/sfx/manifest.txt with sizes.

.sfx v2 layout (big-endian, read by ptplayerSfxCreateFromFd in ACE ptplayer.c):
    u8  version = 2
    u16 length in words
    u16 sample rate in Hz
    u32 compressed size (0 = raw data follows)
    s8  data[length * 2]   first word is zero (ptplayer loops it after playback)

Effects longer than ptplayer's 64K-word limit or the chip budget are resampled lower
(per-sound rate table below).
"""
import argparse
import os
import struct
import sys
import wave

import numpy as np

# Game sound index -> file name (desktop_version/src/Music.cpp, add_builtin_sound order).
SOUNDS = ["jump", "jump2", "hurt", "souleyeminijingle", "coin", "save", "crumble",
          "vanish", "blip", "preteleport", "teleport", "crew1", "crew2", "crew3",
          "crew4", "crew5", "crew6", "terminal", "gamesaved", "crashing", "blip2",
          "countdown", "go", "crash", "combine", "newrecord", "trophy", "rescue"]

DEFAULT_RATE = 11025
# Long, non-critical jingles get a lower rate to save chip RAM.
RATE_OVERRIDE = {"souleyeminijingle": 8000, "rescue": 8000, "combine": 8000,
                 "teleport": 8000}


def load_wav(path):
    with wave.open(path) as w:
        if w.getsampwidth() != 2:
            sys.exit("%s: expected 16-bit samples" % path)
        ch, rate, n = w.getnchannels(), w.getframerate(), w.getnframes()
        data = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64)
    if ch > 1:
        data = data.reshape(-1, ch).mean(axis=1)
    return data / 32768.0, rate


def resample(x, src, dst):
    """Box-filter to the destination rate then linear interpolation (anti-alias enough for
    8-bit Paula output)."""
    ratio = src / dst
    k = max(1, int(round(ratio)))
    if k > 1:
        kernel = np.ones(k) / k
        x = np.convolve(x, kernel, mode="same")
    n_out = int(len(x) / ratio)
    t = np.arange(n_out) * ratio
    return np.interp(t, np.arange(len(x)), x)


def to_s8(x):
    peak = np.max(np.abs(x)) if len(x) else 0
    if peak > 0:
        x = x * (0.98 / peak)        # normalise: Paula has no headroom to spare at 8 bits
    return np.clip(np.round(x * 127), -128, 127).astype(np.int8)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", default=os.environ.get(
        "VVVVVV_DATA", os.path.expanduser("~/vvvvvv-data/data")))
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    outdir = os.path.join(args.out, "sfx")
    os.makedirs(outdir, exist_ok=True)
    total = 0
    lines = []
    for idx, name in enumerate(SOUNDS):
        x, rate = load_wav(os.path.join(args.data, "sounds", name + ".wav"))
        dst = RATE_OVERRIDE.get(name, DEFAULT_RATE)
        s = to_s8(resample(x, rate, dst))
        s = np.concatenate([np.zeros(2, np.int8), s])
        if len(s) & 1:
            s = np.concatenate([s, np.zeros(1, np.int8)])
        words = len(s) // 2
        if words > 0xFFFF:
            sys.exit("%s: %d words exceeds the 64K-word limit" % (name, words))
        with open(os.path.join(outdir, "%02d.sfx" % idx), "wb") as f:
            f.write(struct.pack(">BHHI", 2, words, dst, 0))
            f.write(s.tobytes())
        total += len(s)
        lines.append("%02d %-18s %5d Hz %7d bytes" % (idx, name, dst, len(s)))
    lines.append("total sample bytes (chip): %d" % total)
    with open(os.path.join(outdir, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
