#!/bin/sh
# Assemble and pack an Amiga release of the VVVVVV port.
#
# Usage: amiga/tools/dist.sh <cmake build dir> [out dir] [--no-music]
#   out dir defaults to <build>/dist. Produces:
#     <out>/VVVVVV/          vvvvvv.exe, data/ (rooms, gfx, sfx, music), saves/, README
#     <out>/VVVVVV.lha       hard-disk release (with music unless --no-music)
#     <out>/VVVVVV.zip       same, for emulator users
# Game data comes from $VVVVVV_DATA (default ~/vvvvvv-data/data), the free
# Make and Play data.zip; it is converted here, never committed.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
BUILD=${1:?usage: dist.sh <build dir> [out dir] [--no-music]}
OUT=${2:-$BUILD/dist}
MUSIC=1
for a in "$@"; do [ "$a" = "--no-music" ] && MUSIC=0; done
DATA=${VVVVVV_DATA:-$HOME/vvvvvv-data/data}

[ -f "$BUILD/vvvvvv.exe" ] || { echo "no $BUILD/vvvvvv.exe; build first" >&2; exit 1; }
D=$OUT/VVVVVV
rm -rf "$D" "$OUT/VVVVVV.lha" "$OUT/VVVVVV.zip"
mkdir -p "$D/data" "$D/saves"
cp "$BUILD/vvvvvv.exe" "$D/"
chmod +x "$D/vvvvvv.exe"
# Runtime assets only (no host manifests/reports).
cp "$BUILD/data/"*.pak "$BUILD/data/"*.bin "$D/data/"
python3 -I "$ROOT/amiga/tools/audio/make_sfx.py" --data "$DATA" --out "$D/data" >/dev/null
rm -f "$D/data/sfx/manifest.txt"
if [ "$MUSIC" = 1 ]; then
    python3 -I "$ROOT/amiga/tools/audio/make_music.py" --data "$DATA" --out "$D/data" >/dev/null
fi
cp "$ROOT/amiga/tools/dist-README.txt" "$D/README.txt"
cp "$ROOT/LICENSE.md" "$D/LICENSE.txt"
cp "$ROOT/License exceptions.md" "$D/LICENSE-EXCEPTIONS.txt"

# Hunk magic and exec bit.
MAGIC=$(od -An -tx1 -N4 "$D/vvvvvv.exe" | tr -d ' \n')
[ "$MAGIC" = "000003f3" ] || { echo "FAIL: vvvvvv.exe is not a hunk executable" >&2; exit 1; }
echo "dist: $(du -sk "$D" | cut -f1) K in $D (music: $MUSIC)"
du -sk "$D/data"/* 2>/dev/null | sed 's/^/  /'

(cd "$OUT" && lha aq VVVVVV.lha VVVVVV >/dev/null && zip -rq VVVVVV.zip VVVVVV)
ls -la "$OUT"/VVVVVV.lha "$OUT"/VVVVVV.zip
