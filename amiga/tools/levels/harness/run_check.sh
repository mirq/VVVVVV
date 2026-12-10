#!/bin/sh
# Verifies rooms.pak + rewritten level sources against the original sources.
# usage: run_check.sh <repo-root> <work-dir>
set -e
ROOT=$(cd "$1" && pwd); W=$2
H=$ROOT/amiga/tools/levels/harness
SRC=$ROOT/desktop_version/src
FILES="Spacestation2 Otherlevel Labclass WarpClass Finalclass Tower"
mkdir -p "$W/orig" "$W/packed"
python3 "$ROOT/amiga/tools/levels/extract_rooms.py" --src "$SRC" --out "$W/gen"
for f in $FILES; do cp "$SRC/$f.cpp" "$SRC/$f.h" "$W/orig/"; cp "$W/gen/src/$f.cpp" "$SRC/$f.h" "$W/packed/"; done
CXX=${CXX:-g++}
FLAGS="-std=c++17 -O1 -w -I$H -I$SRC"
$CXX $FLAGS -DORIGINAL -o "$W/h_orig" "$H/harness.cpp" "$W"/orig/*.cpp
cc -O1 -c -I"$ROOT/amiga/game/src/core" -o "$W/roompack.o" "$ROOT/amiga/game/src/core/roompack.c"
$CXX $FLAGS -DPACKED -I"$ROOT/amiga/game/src/core" \
    -Droompack_get=harness_roompack_get -Droompack_load=harness_roompack_load \
    -include "$ROOT/amiga/game/src/core/roompack.h" \
    -c "$W"/packed/*.cpp
mv ./*.o "$W/" 2>/dev/null || true
$CXX $FLAGS -DPACKED -I"$ROOT/amiga/game/src/core" -o "$W/h_packed" "$H/harness.cpp" \
    "$W"/Spacestation2.o "$W"/Otherlevel.o "$W"/Labclass.o "$W"/WarpClass.o "$W"/Finalclass.o "$W"/Tower.o "$W/roompack.o"
"$W/h_orig" > "$W/orig.txt" 2> "$W/orig.err"
"$W/h_packed" "$W/gen/rooms.pak" > "$W/packed.txt" 2> "$W/packed.err"
cat "$W/packed.err"
if cmp -s "$W/orig.txt" "$W/packed.txt"; then
    echo "PASS: $(wc -l < "$W/orig.txt") dump lines identical"
else
    echo "FAIL: dumps differ"; diff "$W/orig.txt" "$W/packed.txt" | head -20; exit 1
fi
