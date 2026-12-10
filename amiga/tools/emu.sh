#!/bin/sh
# VVVVVV A500 rig, adapted from amiga-xahball. Own isolated Xephyr :8 by default.
# emu.sh deploy | start | keys "tab sleep:1" | grab out.png | shot out.png | stop
# EMU_BUILD_DIR, EMU_DEV_DIR, EMU_DISPLAY, EMU_KICK, EMU_CD, FSUAE_BIN override defaults.
# Only this rig's PID files are stopped; never pkill shared desktop emulators.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
DPY=${EMU_DISPLAY:-:8}
BUILD=${EMU_BUILD_DIR:-$ROOT/amiga/build}
DEV=${EMU_DEV_DIR:-}
RUN=${XDG_RUNTIME_DIR:-/tmp/opencode}/vvvvvv-emu-$(printf '%s' "$DPY" | tr ':.' '__')
FSUAE=${FSUAE_BIN:-$HOME/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux/fs-uae/fs-uae}
KICK=${EMU_KICK:-$HOME/amiga/kick/kick13.rom}
mkdir -p "$RUN"
[ -n "$DEV" ] || DEV=$RUN/dev
case "${1:-}" in
 deploy)
    mkdir -p "$DEV/vvvvvv/data"
    cp "$BUILD/vvvvvv.exe" "$DEV/vvvvvv/"
    chmod +x "$DEV/vvvvvv/vvvvvv.exe"
    # Copy runtime assets only; host manifests/reports stay in the build dir.
    cp "$BUILD/data/"*.bin "$BUILD/data/"*.pak "$DEV/vvvvvv/data/"
    for d in sfx music; do
        [ -d "$BUILD/data/$d" ] && { mkdir -p "$DEV/vvvvvv/data/$d"; cp "$BUILD/data/$d/"*.sfx "$BUILD/data/$d/"*.v6m "$DEV/vvvvvv/data/$d/" 2>/dev/null || true; }
    done
    mkdir -p "$DEV/vvvvvv/saves"
    [ -f "$BUILD/roombrowser.exe" ] && { cp "$BUILD/roombrowser.exe" "$DEV/vvvvvv/"; chmod +x "$DEV/vvvvvv/roombrowser.exe"; }
    printf 'deployed %s\n' "$DEV/vvvvvv"
    ;;
 start)
    if [ -f "$RUN/fsuae.pid" ] && kill -0 "$(cat "$RUN/fsuae.pid")" 2>/dev/null; then
        echo "This display already has a running VVVVVV rig; stop it first." >&2; exit 1
    fi
    # Kickstart 1.3 does NOT have resident CD. Copy the user's local command
    # to the ephemeral boot volume; do not check Workbench binaries into git.
    mkdir -p "$RUN/dh0/s" "$RUN/dh0/c" "$RUN/shots"
    cp "${EMU_CD:-$HOME/amiga-xahball/tools/dh0-test/c/CD}" "$RUN/dh0/c/CD"
    chmod +x "$RUN/dh0/c/CD"
    printf 'cd dh1:vvvvvv\nvvvvvv.exe\n' > "$RUN/dh0/s/startup-sequence"
    # Memory (KB) can be overridden: EMU_CHIP, EMU_SLOW, EMU_FAST (default 1024/1024/0 = A500),
    # and the CPU: EMU_CPU (default 68000).
    python3 - "$ROOT/amiga/tools/a500-xephyr.fs-uae" "$RUN" "$DEV" "$KICK" \
        "${EMU_CHIP:-1024}" "${EMU_SLOW:-1024}" "${EMU_FAST:-0}" "${EMU_CPU:-68000}" <<'PY'
from pathlib import Path
import sys
template, run, dev, kick, chip, slow, fast, cpu = sys.argv[1:]
text = Path(template).read_text()
for key, value in dict(KICK=kick, BOOT=run+"/dh0", DEV=dev, SHOTS=run+"/shots",
                       CHIP=chip, SLOW=slow, FAST=fast, CPU=cpu).items():
    text = text.replace("@"+key+"@", value)
Path(run+"/a500.fs-uae").write_text(text)
PY
    if DISPLAY="$DPY" xdpyinfo >/dev/null 2>&1; then
        echo "Display $DPY already exists; choose an unused EMU_DISPLAY (isolated input required)." >&2; exit 1
    fi
    Xephyr "$DPY" -screen 1152x864 -ac -nolisten tcp >"$RUN/xephyr.log" 2>&1 &
    echo $! > "$RUN/xephyr.pid"
    sleep 2
    DISPLAY="$DPY" FSEMU_SCREENSHOTS_DIR="$RUN/shots" "$FSUAE" "$RUN/a500.fs-uae" >"$RUN/fsuae.log" 2>&1 &
    echo $! > "$RUN/fsuae.pid"
    echo "FS-UAE $(cat "$RUN/fsuae.pid"), display $DPY, log $RUN/fsuae.log"
    ;;
 keys)
    DISPLAY="$DPY" python3 "$ROOT/amiga/tools/emu_input.py" "$(cat "$RUN/fsuae.pid")" "$2"
    ;;
 shot)
    DISPLAY="$DPY" import -window root "$2"
    ;;
 grab)
    # The helper focuses only this Xephyr's emulator, then issues F12+S.
    DISPLAY="$DPY" python3 "$ROOT/amiga/tools/emu_input.py" "$(cat "$RUN/fsuae.pid")" \
        "f12+ s sleep:0.2 f12-"
    python3 - "$RUN/shots" "$2" <<'PY'
from pathlib import Path
from PIL import Image
import sys, time
shots, dest = Path(sys.argv[1]), Path(sys.argv[2])
for _ in range(20):
    files = sorted(shots.glob("*.png"), key=lambda p: p.stat().st_mtime)
    if files:
        break
    time.sleep(0.25)
else:
    raise SystemExit("FS-UAE produced no screenshot")
# FS-UAE may still be writing the file: wait until its size is stable.
last = -1
for _ in range(20):
    size = files[-1].stat().st_size
    if size == last and size > 0:
        break
    last = size
    time.sleep(0.2)
im = Image.open(files[-1]).convert("RGB")
if im.size != (754, 576):
    raise SystemExit(f"Unexpected FS-UAE frame {im.size}; inspect crop before using it")
dest.parent.mkdir(parents=True, exist_ok=True)
im.crop((74, 36, 714, 548)).resize((320, 256), Image.Resampling.NEAREST).save(dest)
for file in files:
    file.unlink()
print(dest)
PY
    ;;
 stop)
    for kind in fsuae xephyr; do
        if [ -f "$RUN/$kind.pid" ]; then
            kill "$(cat "$RUN/$kind.pid")" 2>/dev/null || true
            rm "$RUN/$kind.pid"
        fi
    done
    ;;
 *) sed -n '2,5p' "$0"; exit 1 ;;
esac
