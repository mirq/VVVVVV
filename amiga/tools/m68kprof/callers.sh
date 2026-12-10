#!/bin/sh
# Who calls these functions? usage: callers.sh <m68kprof> <bench.elf> <root> <ticks> SYMBOL...
# (symbol names as in objdump -t, e.g. __mulsi3 or a mangled C++ name)
set -eu
PROF=$1; ELF=$2; ROOT=$3; TICKS=$4; shift 4
O=${OBJDUMP:-$HOME/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux/opt/bin/m68k-amiga-elf-objdump}
ADDRS=""
for s in "$@"; do
    a=$($O -t "$ELF" | awk -v s="$s" '$NF==s {print $1; exit}')
    [ -n "$a" ] || { echo "no symbol $s" >&2; exit 1; }
    ADDRS="$ADDRS${ADDRS:+,}$a"
done
OUT=$(mktemp -d)
"$PROF" "$ELF" --root "$ROOT" --out "$OUT/p.bin" --quiet --callers "$ADDRS" 2>/dev/null
python3 -I - "$ELF" "$OUT/p.bin.callers" "$TICKS" "$O" <<'PY'
import bisect, collections, subprocess, sys
elf, path, ticks, objdump = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
syms = []
for line in subprocess.run([objdump, "-t", "-C", elf], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if ".text" in p:
        i = p.index(".text")
        try:
            syms.append((int(p[0], 16), int(p[i + 1], 16), " ".join(p[i + 2:])))
        except (ValueError, IndexError):
            pass
syms.sort()
st = [x[0] for x in syms]
def name(a):
    i = bisect.bisect_right(st, a) - 1
    return syms[i][2][:90] if i >= 0 else "?"
agg = collections.Counter()
for line in open(path):
    fn, ret, c = line.split()
    agg[(name(int(fn, 16)), name(int(ret, 16)))] += int(c)
for (f, c), n in agg.most_common(25):
    print("%8.1f/tick %-24s <- %s" % (n / ticks, f[:24], c))
PY
rm -rf "$OUT"
