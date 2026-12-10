#!/bin/sh
# Build the "source view" used by both the host build and the m68k check:
#   <view>/  = symlinks to every desktop_version/src file, then overridden by
#              amiga/port/src/* (replaced platform files) and by the generated
#              level sources (<gen>/src/*.cpp from extract_rooms.py).
# GCC resolves "quoted" includes relative to the includer's directory as written
# (symlinks are not resolved), so replacing a header here also replaces it for
# the original .cpp files.
# usage: mkview.sh <repo-root> <view-dir> <gen-dir> [overlay-dir ...]
# Overlay dirs (e.g. the Amiga platform overrides) win over amiga/port/src.
set -e
ROOT=$(cd "$1" && pwd); VIEW=$2; GEN=$3; shift 3
rm -rf "$VIEW"; mkdir -p "$VIEW"
for f in "$ROOT"/desktop_version/src/*; do ln -s "$f" "$VIEW/$(basename "$f")"; done
for f in "$ROOT"/amiga/port/src/*; do ln -sf "$f" "$VIEW/$(basename "$f")"; done
if [ -d "$GEN/src" ]; then for f in "$GEN"/src/*.cpp; do ln -sf "$f" "$VIEW/$(basename "$f")"; done; fi
for d in "$@"; do for f in "$d"/*; do [ -f "$f" ] && ln -sf "$(cd "$d" && pwd)/$(basename "$f")" "$VIEW/$(basename "$f")"; done; done
