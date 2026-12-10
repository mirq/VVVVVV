#!/bin/sh
# Compile the reused logic + compat with Bartman g++ for the 68000 (-c only),
# then list undefined symbols and flag soft-float ones.
# usage: check_m68k_compile.sh [workdir]   (default /tmp/vvvvvv_m68k_check)
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
W=${1:-/tmp/vvvvvv_m68k_check}
BIN=${BARTMAN_BIN:-$HOME/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux/opt/bin}
CC=$BIN/m68k-amiga-elf-gcc; CXX=$CC   # g++ driver is not shipped: gcc -x c++ (cc1plus is)
NM=$BIN/../m68k-amiga-elf/bin/nm; SIZE=${SIZE:-size}
ACE=${ACE_INC:-$HOME/ace/ACE/include/mini_std}
CORE=$ROOT/amiga/game/src/core
mkdir -p "$W"; rm -f "$W"/*.o "$W"/*.log
python3 "$ROOT/amiga/tools/levels/extract_rooms.py" --src "$ROOT/desktop_version/src" --out "$W/levels" >/dev/null || exit 1
sh "$HERE/mkview.sh" "$ROOT" "$W/view" "$W/levels" || exit 1
OPT=${OPT:--O2}   # e.g. OPT=-Os
COMMON="-mcpu=68000 $OPT -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics -w -DVVV_PORT -I$ROOT/amiga/port/compat -I$W/view -I$CORE -isystem $ACE"
CXXFLAGS="-x c++ -std=c++17 -nostdinc++ $COMMON"
LOGIC="CWrappers preloader Ent Entity Map Logic Game Script Scripts TerminalScripts Input Textbox BlockV UtilityClass Render RenderFixed Graphics GraphicsUtil Spacestation2 Otherlevel Labclass WarpClass Finalclass Tower"
PLAT="GameSave Music Localization Font CustomLevels Editor PortStubs GraphicsResources Screen KeyPoll ButtonGlyphs BinaryBlob main"
CFILES="UTF8 VFormat Xoshiro GlitchrunnerMode DeferCallbacks Network"  # Vlogging.c uses stdio streams: host only
fail=0
for f in $LOGIC $PLAT; do
    extra=""
    case $f in Spacestation2|Otherlevel|Labclass|WarpClass|Finalclass|Tower) extra="-include $CORE/roompack.h";; esac
    if ! $CXX $CXXFLAGS $extra -c "$W/view/$f.cpp" -o "$W/$f.o" 2> "$W/$f.log"; then
        echo "COMPILE FAIL: $f"; head -5 "$W/$f.log"; fail=1
    fi
done
for f in $CFILES; do
    if ! $CC -x c -std=gnu11 $COMMON -c "$W/view/$f.c" -o "$W/$f.o" 2> "$W/$f.log"; then
        echo "COMPILE FAIL: $f.c"; head -5 "$W/$f.log"; fail=1
    fi
done
$CC -x c -std=gnu11 $COMMON -c "$CORE/roompack.c" -o "$W/roompack.o" 2>>"$W/roompack.log" || { echo "COMPILE FAIL: roompack.c"; fail=1; }
echo "== objects: $(ls "$W"/*.o 2>/dev/null | wc -l)"
echo "== soft-float / 64-bit helper symbols (goal: none)"
$NM -u "$W"/*.o 2>/dev/null | awk '{print $2}' | sort -u | grep -E '^__.*(sf|df|tf)[0-9]|^__(float|fix)|^__(mul|div|mod|udiv|umod|ashl|ashr|lshr)di3' || echo "(none)"
echo "== undefined symbols (excluding C++ symbols defined in other objects)"
$NM -g --defined-only "$W"/*.o 2>/dev/null | awk 'NF==3{print $3}' | sort -u > "$W/defined.txt"
$NM -u "$W"/*.o 2>/dev/null | awk 'NF==2{print $2}' | sort -u > "$W/undef_all.txt"
comm -23 "$W/undef_all.txt" "$W/defined.txt" > "$W/undef.txt"
grep -v '^_Z' "$W/undef.txt" | tr '\n' ' '; echo
echo "== undefined C++ (mangled) not defined in any object: $(grep -c '^_Z' "$W/undef.txt")"
grep '^_Z' "$W/undef.txt" | head -20
echo "== top 15 bss/data symbols (objdump -t, size sorted)"
OBJDUMP=$BIN/../m68k-amiga-elf/bin/objdump
for o in "$W"/*.o; do $OBJDUMP -t "$o" 2>/dev/null | awk -v f="$(basename $o)" '$4==".bss"||$4==".data"||$4==".bss.*"||($4 ~ /^\.(bss|data)/) {printf "%d %s %s %s\n", strtonum("0x"$5), $4, $NF, f}'; done | sort -rn | head -15
echo "== size ($OPT)"
$SIZE -t "$W"/*.o | tail -1
$SIZE "$W"/*.o | sort -k1 -n -r | head -12
exit $fail
