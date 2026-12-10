#!/bin/sh
# Build the m68kprof host tool. Musashi (MIT-style licence) is fetched separately:
#   git clone https://github.com/kstenerud/Musashi "$MUSASHI_DIR"
# usage: build.sh <out dir>   (MUSASHI_DIR defaults to ~/vvvvvv-data/tools/Musashi)
set -eu
HERE=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
OUT=${1:?usage: build.sh <out dir>}
M=${MUSASHI_DIR:-$HOME/vvvvvv-data/tools/Musashi}
[ -f "$M/m68kcpu.c" ] || { echo "Musashi not found in $M" >&2; exit 1; }
mkdir -p "$OUT/gen"
# m68kmake generates m68kops.c/h from m68k_in.c
cc -O2 -o "$OUT/m68kmake" "$M/m68kmake.c"
(cd "$OUT/gen" && "$OUT/m68kmake" "$OUT/gen" "$M/m68k_in.c" >/dev/null)
DEFS="-DM68K_INSTRUCTION_HOOK=M68K_OPT_SPECIFY_HANDLER -DM68K_INSTRUCTION_CALLBACK(pc)=your_instruction_hook_function(pc) -DM68K_EMULATE_010=M68K_OPT_OFF \
 -DM68K_EMULATE_EC020=M68K_OPT_OFF -DM68K_EMULATE_020=M68K_OPT_OFF -DM68K_EMULATE_030=M68K_OPT_OFF \
 -DM68K_EMULATE_040=M68K_OPT_OFF"
cc -O2 -w $DEFS -I"$M" -I"$OUT/gen" -o "$OUT/m68kprof" "$HERE/m68kprof.c" \
    "$M/m68kcpu.c" "$M/m68kdasm.c" "$OUT/gen/m68kops.c" "$M/softfloat/softfloat.c" -lm
echo "$OUT/m68kprof"
