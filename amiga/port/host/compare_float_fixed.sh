#!/bin/sh
# Run every physics replay (replays/p_*.txt) with the float reference build and the
# fixed-point build; report first divergence tick + differing line, and rooms visited.
# usage: compare_float_fixed.sh <float-exe> <fixed-exe> [workdir]
FL=$1; FX=$2; W=${3:-/tmp/vvvvvv_cmp}; H=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W"; bad=0
for r in "$H"/replays/p_*.txt; do
  n=$(basename "$r" .txt)
  rm -rf "$W/sf" "$W/sx"
  VVVVVV_SAVEDIR="$W/sf" $FL --replay "$r" --trace "$W/$n.float.txt" --no-render 2>/dev/null
  VVVVVV_SAVEDIR="$W/sx" $FX --replay "$r" --trace "$W/$n.fixed.txt" --no-render 2>/dev/null
  rooms=$(awk '{print $4}' "$W/$n.fixed.txt" | sort -u | wc -l)
  dth=$(tail -1 "$W/$n.fixed.txt" | sed 's/.*deaths=\([0-9]*\).*/\1/')
  if cmp -s "$W/$n.float.txt" "$W/$n.fixed.txt"; then
    printf "%-24s ticks=%-5s rooms=%-3s deaths=%-3s IDENTICAL\n" $n $(wc -l < "$W/$n.fixed.txt") $rooms $dth
  else
    bad=1
    ln=$(diff "$W/$n.float.txt" "$W/$n.fixed.txt" | head -1 | sed 's/[^0-9].*//')
    printf "%-24s ticks=%-5s rooms=%-3s deaths=%-3s DIVERGES at tick %s\n" $n $(wc -l < "$W/$n.fixed.txt") $rooms $dth $((ln-1))
    echo "   float: $(sed -n ${ln}p "$W/$n.float.txt")"; echo "   fixed: $(sed -n ${ln}p "$W/$n.fixed.txt")"
  fi
done
exit $bad
