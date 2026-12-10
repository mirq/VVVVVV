#!/bin/sh
# Produce draw stats + a few frames for the scenarios described in amiga/port/RENDER_NOTES.md.
# usage: run_render_scenarios.sh <host-exe> <outdir>
EXE=$1; OUT=$2; H=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
run() { # name args...
  n=$1; shift; mkdir -p "$OUT/$n"
  rm -rf "$OUT/sav_$n"; VVVVVV_SAVEDIR="$OUT/sav_$n" $EXE "$@" --draw-stats "$OUT/$n/stats.txt" --dump-frames "$OUT/$n" --every 20 2>&1 | tail -1
}
run title      --replay $H/replays/title_menu.txt --ticks 120
run room       --start 113,105,60,161,0 --replay $H/replays/idle.txt --ticks 100
run warp_bg3   --start 115,101,160,100,0 --replay $H/replays/idle.txt --ticks 100
run warp_bg4   --start 114,101,160,100,0 --replay $H/replays/idle.txt --ticks 100
run warp_bg5   --start 115,100,160,100,0 --replay $H/replays/idle.txt --ticks 100
run tower      --start 109,110,160,170,0 --replay $H/replays/idle.txt --ticks 100
run lab        --start 104,104,100,100,0 --replay $H/replays/idle.txt --ticks 100
run textbox    --replay $H/replays/spacestation_walk.txt --ticks 220
run map        --start 113,105,60,161,0 --replay $H/replays/map_screen.txt --ticks 150
