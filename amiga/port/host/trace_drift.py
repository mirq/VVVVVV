#!/usr/bin/env python3
"""Drift between a float and a fixed trace: first tick where player position/room/entity
sum differ, then ticks differing and max |dx|,|dy| of the player afterwards.
usage: trace_drift.py float.txt fixed.txt"""
import re, sys
def rd(p):
    out = []
    for l in open(p):
        if l.startswith('#'): continue
        m = re.match(r'(\d+) gs=(\d+) menu=\S+ room=(\d+),(\d+) p=(-?\d+),(-?\d+) v=(-?\d+),(-?\d+) ents=(\d+) deaths=(\d+) g=(\d+) es=(-?\d+)', l)
        out.append(tuple(int(x) for x in m.groups()))
    return out
a, b = rd(sys.argv[1]), rd(sys.argv[2])
first = None; nd = 0; mx = my = 0; roomdiff = 0
for x, y in zip(a, b):
    if x[2:6] != y[2:6] or x[11] != y[11]:
        if first is None: first = x[0]
        nd += 1; mx = max(mx, abs(x[4] - y[4])); my = max(my, abs(x[5] - y[5])); roomdiff += x[2:4] != y[2:4]
print("first pos/room/entity divergence tick:", first, " ticks differing:", nd, "/", len(a), " max |dx|,|dy|:", mx, my, " ticks in different room:", roomdiff)
