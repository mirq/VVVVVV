#!/usr/bin/env python3
"""Summarise a --draw-stats file: per frame range, mean calls/pixels per
(target, op:source) and how many frames each target was cleared in.
usage: analyze_stats.py stats.txt [first_frame last_frame]"""
import re, sys, collections
path = sys.argv[1]
lo = int(sys.argv[2]) if len(sys.argv) > 2 else 0
hi = int(sys.argv[3]) if len(sys.argv) > 3 else 10**9
n = 0
calls = collections.Counter(); px = collections.Counter(); cleared = collections.Counter()
tags = collections.Counter()
for line in open(path):
    m = re.match(r'F(\d+) (.*?) \|(.*)', line)
    if not m: continue
    f = int(m.group(1))
    if f < lo or f > hi: continue
    n += 1
    tags[m.group(2)] += 1
    tgt = None
    for tok in m.group(3).split():
        if tok.startswith('['): tgt = tok.strip('[]'); continue
        mm = re.match(r'(\w+)(?::([^=]+))?=(\d+)\((\d+)px\)', tok)
        if not mm: continue
        kind, src, c, a = mm.group(1), mm.group(2), int(mm.group(3)), int(mm.group(4))
        key = (tgt, kind + (':' + src if src else ''))
        calls[key] += c; px[key] += a
        if kind == 'clear': cleared[tgt] += 1
print("frames %d..%d: %d frames; states: %s" % (lo, hi, n, dict(tags.most_common(3))))
for (t, k), c in sorted(calls.items(), key=lambda kv: (kv[0][0] or '', -kv[1])):
    print("  [%-10s] %-26s %8.1f calls/frame %10.0f px/frame" % (t, k, c / n, px[(t, k)] / n))
print("  frames in which a target was cleared:", {t: "%d/%d" % (c, n) for t, c in cleared.items()})
