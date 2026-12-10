#!/bin/sh
# Save round trip: process 1 plays a replay then telesaves+quicksaves and dumps a state
# snapshot; process 2 (fresh) loads both saves and compares with the snapshot.
# usage: run_save_test.sh <host-exe> [workdir]
EXE=$1; W=${2:-/tmp/vvvvvv_savetest}; H=$(cd "$(dirname "$0")" && pwd); rc=0
for r in p_death_respawn p_flips_floor_ceiling p_tower; do
  echo "== replay $r"
  rm -rf "$W"; export VVVVVV_SAVEDIR="$W"
  $EXE --replay $H/replays/$r.txt --no-render --save-test write 2>&1 | grep 'save-test'
  $EXE --save-test verify 2>&1 | grep -v '^\[' || rc=1
done
exit $rc
