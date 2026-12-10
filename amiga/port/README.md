# VVVVVV Amiga port — compat layer and headless host build (Phase 2)

Proves the architecture: the **original C++ game logic** from `desktop_version/src`
builds and runs headless on Linux against our own compat layer, and the same files
also compile (`-c`) with Bartman g++ for the 68000 with **zero soft-float symbols**.

## Build and run (host)
```
# fixed-point build (default) and float reference build
cmake -S amiga/port/host -B /tmp/b_fix  && cmake --build /tmp/b_fix -j
cmake -S amiga/port/host -B /tmp/b_flt -DVVV_VFLOAT_FLOAT=ON && cmake --build /tmp/b_flt -j

/tmp/b_fix/vvvvvv_host --replay amiga/port/host/replays/spacestation_walk.txt \
                       --ticks 1000 --trace /tmp/t_fix.txt
/tmp/b_flt/vvvvvv_host --replay ... --trace /tmp/t_flt.txt && diff /tmp/t_flt.txt /tmp/t_fix.txt
```
Configure step runs `tools/levels/extract_rooms.py` (level classes + `rooms.pak` into
`<build>/levels`) and `host/mkview.sh` (the "source view", see below). Re-run cmake after
adding files to `amiga/port/src`. Assets are read from `$VVVVVV_DATA`
(default `~/vvvvvv-data/data`), saves go to `$VVVVVV_SAVEDIR` (default `/tmp/vvvvvv_host_saves`),
`rooms.pak` from `$VVV_ROOMS_PAK` (default: the build dir copy).

Options: `--replay F`, `--ticks N`, `--trace F`, `--no-render` (skip the render step).
`--dump-frames DIR --every K` (final 320x240 frames as PNG), `--draw-stats F` (per-frame draw-call summary), `--start rx,ry,x,y[,gravity]` (new game positioned there, through the game's own quicksave loader; a replay may carry it as `@start ...` / `@ticks N` lines), `--scan-rooms` (list rooms: area/background/warp/tower flags and entity counts), `--save-test write|verify`. See `RENDER_NOTES.md`.

### Replay format
One directive per line, `#` comments: `<ticks> [ACTION ...]` = hold the actions for that many
ticks (RLE form). Actions: `L R U D FLIP ENTER ESC MAP RESTART BACKSPACE A D2 W S Z V`.
Menus accept with `FLIP` (space). Past the end nothing is pressed.
### Trace format
`tick gs=<gamestate> menu=<id>/<option> room=<rx>,<ry> p=<x>,<y> v=<vx*100>,<vy*100> (rounded) ents=<n> deaths=<n>`

## Design
* **Source view** (`host/mkview.sh`): a directory of symlinks to every `desktop_version/src`
  file, overridden by `amiga/port/src/*` and the generated level `.cpp`. GCC resolves quoted
  includes relative to the includer's *path as written*, so replacing e.g. `Music.cpp` or
  `LocalizationStorage.h` there replaces it for the original files too, with no edits to them.
* **compat/** (same headers on host and Amiga):
  * `SDL3/SDL.h`, `SDL_stdinc.h`...: types, string/memory/min/max/clamp macros, key codes,
    and the *backend interface*: `SDL_Render*`, `SDL_Texture`, `SDL_Surface` calls are plain
    declarations. Host implements them as counting no-ops (`host/sdl_backend.cpp`); the
    Amiga retained-mode renderer (Phase 3) implements them on ACE. Graphics.cpp/Render.cpp
    stay original. `SDL_FRect`/`SDL_FPoint` use `vfloat`.
  * `vector`, `string`, `map`, `utility`, `new`, `algorithm`, `sstream`-free: only members the
    game uses. `map` is a sorted vector.
  * `vfloat.h`: `float` if `VVV_VFLOAT_FLOAT`, else 16.16 fixed. Literals fold at compile time
    (constexpr ctor), conversion to int truncates toward zero and is implicit (like float),
    mul uses 16x16 partial products (no `__muldi3`), div a 16-step loop. Mixed int/float/double
    overloads keep C semantics. **Gotcha:** `int op float-literal` is still built-in float
    arithmetic (e.g. `n / 8.0f`); such sites had to be rewritten (listed below).
  * `vvv_libc.h`: extra libc declarations for m68k (mini_std has no malloc/strtol/rand...).
  * `tinyxml2.h`: empty stub.
* `fRandom()` = xorshift32 16-bit fraction (deterministic everywhere, same in both builds);
  `xoshiro_rand()` = 16 random bits as vfloat.

## Original files
**Reused unchanged-or-lightly-edited (compiled for host and m68k):** Ent, Entity, Map, Logic,
Game, Script, Scripts, TerminalScripts, Input, Textbox, BlockV, UtilityClass, Render,
RenderFixed, Graphics, GraphicsUtil, preloader, CWrappers, UTF8.c, VFormat.c, Xoshiro.c,
GlitchrunnerMode.c, DeferCallbacks.c, level classes + Tower (generated, rooms.pak).
**Replaced (`amiga/port/src`):** main.cpp (original loop, init, per-tick entry points
`vvv_port_init/tick`), FileSystemUtils.cpp (stdio), Music.cpp (original song state machine, no
audio, fades instant), KeyPoll.cpp (platform writes `key.keymap`), Screen.cpp, Localization.cpp
+ LocalizationStorage.h (English passthrough), Font.cpp (8x8 metrics, wordwrap),
GraphicsResources.cpp (placeholder textures sized from PNG header), BinaryBlob.cpp, ButtonGlyphs.cpp,
CustomLevels.cpp, Editor.cpp, PortStubs.cpp (translator/level debugger/IME), Network.c,
Vlogging.c, **GameSave.cpp** (big-endian binary saves, format documented at its top).
**Not used:** XMLUtils, LevelDebugger, LocalizationMaint, RoomnameTranslator, FontBidi, IMERender,
lodepng_wrapper, Steam/GOG, SDL_uikit_main.

## Edits in `desktop_version/src`
* `float`/`double` -> `vfloat` (typedef `float` on desktop via new `VFloat.h`, so desktop is
  unchanged): Ent.h, Entity.h/.cpp, Map.h/.cpp, Game.h/.cpp, Textbox.h, Logic.cpp, Graphics.h/.cpp,
  GraphicsUtil.cpp, Render.cpp. Include of `VFloat.h` added in Ent.h, Game.h, Map.h, Textbox.h.
* `Maths.h:12` (`#ifdef VVV_PORT`) integer `fRandom`.
* `Xoshiro.h:15,26`, `Xoshiro.c:65`: no-float `xoshiro_rand`.
* `UtilityClass.cpp:5,115`: no `<sstream>`; `String(int)` via snprintf.
* `Game.cpp:4`: sstream include; `:114-141, :523-659, :661-722, :4670-5001, :5012-5104, :5125-5264,
  :5268-5297, :5308-5343, :5566-6141, :6157-6578`: tinyxml2 load/save code (summary, custom level
  stats, loadstats/savestats, serialize/deserialize/load/save settings, readmaingamesave,
  customloadquick, loadsummary, savetele/savequick, writemaingamesave, customsavequick, loadtele)
  `#ifndef VVV_PORT`, replaced by `GameSave.cpp`; `:332` `Game::init` calls `loadsummary()` instead of XML.
* `Game.h:254` (de/serializesettings hidden), `:315` (binary `readmaingamesave/writemaingamesave`).
* Int-math rewrites of float expressions (no ifdef; results equal or visually equivalent):
  `Game.cpp:763`, `Map.cpp:2131-2132,2352`, `Render.cpp:1968,1981-1983`,
  `Graphics.cpp:65,72,1939,2554,2569-2570,2624-2627,2980,3727-3730`, `GraphicsUtil.cpp:237-243`
  (bad-signal filter: `/1.2` -> `*5/6`, distX/distY integer).

## m68k compile check
`host/check_m68k_compile.sh [workdir]` — Bartman `gcc -x c++ -std=c++17 -ffreestanding -mcpu=68000 -O2
-fno-exceptions -fno-rtti -fno-threadsafe-statics -DVVV_PORT -c` for all reused logic + the
portable platform files, then undefined-symbol list and soft-float scan. (Bartman ships no `g++`
driver, so `gcc -x c++` is used; `nm` is from `m68k-amiga-elf/bin`, `size` is the host one.)

## Phase 2b additions
### Pixel backend (reference renderer)
`host/sdl_backend.cpp` implements the whole SDL-shim render interface on RGBA8 buffers (targets,
colour/alpha mod, NONE/BLEND/ADD/MOD, flips, fill/rect/line/points, surfaces, read-back),
PNGs via lodepng (`host/png_host.cpp`; CMake uses `third_party/lodepng` if present, else
`$LODEPNG_DIR`, else `~/ace/ACE/tools/src/common`, copied to the build dir). Text is real:
`src/Font.cpp` prints from `graphics/font.png` through the original `draw_grid_tile`.
`src/GraphicsResources.cpp` loads and tints (white/grayscale) the real PNGs. Analysis,
backend call list, render targets and per-scene draw counts: `RENDER_NOTES.md`; reference
frames: `amiga/doc/ref/`; scripts `host/run_render_scenarios.sh`, `host/analyze_stats.py`.

### Physics verification (float vs fixed)
`host/gen_replays.py` generates 21 replays `replays/p_*.txt` (flips floor/ceiling, ledges,
death+respawn, conveyors, moving + disappearing platforms, enemies, gravity lines, warp
wrap x / y / xy, tower, long multi-room walks with all four transition directions, map
screen, 6 random walks). `host/compare_float_fixed.sh <float-exe> <fixed-exe>` runs both builds
and reports the first diverging tick; `host/trace_drift.py` measures drift. Trace velocities are
printed in 1/100 px, rounded (float and 16.16 differ by ~1e-5 in value, never in game logic).
Result: **18 of 21 replays identical for all ticks (1200-2500 ticks each)**, 3 diverge late and
briefly (see below). Causes found and fixed:
* `SDL_abs(vx) >= 0.000001f` (Logic.cpp:824,852) - 1e-6 is below 16.16 resolution, so it became
  `>= 0` and **every moving platform was skipped**; now `> 0.0f` (float build unchanged).
* The original code does decimal arithmetic (3 - 1.1 - 1 - 1 ...) whose float rounding noise
  lands exactly on integers / ties. 16.16 constants carry ~1e-5 error, so `vfloat` now rounds
  constants to nearest and treats `(int)` conversion and comparisons with a tolerance of
  `VF_TOL` = 16 raw (2.4e-4 px): values that close to an integer snap to it, near-ties compare
  as equal. This fixed all but the cases below.
* Remaining: p_fuzz0 (tick 466), p_warp_x (652), p_transitions2 (2122). All are the same tie:
  reversing direction with 0.8 px/tick residual speed, `|vx| < xrate` where float's noise
  (1.1f is slightly above 1.1) decides "less" and a tie in fixed says "not less" - the player moves
  1-4 px differently for 5-30 ticks and re-converges (13/2000, 5/1500, 30/2500 ticks differ, max
  4 px, once a one-tick screen-wrap difference). Cannot be matched without emulating IEEE float.
* Checkpoint entity `para` holds ~442500 and overflows 16.16 (value unused for checkpoints).

Where the jump to room 113,105 comes from: not a bug. `spacestation_walk` never took control
before it: the intro cutscene (script `intro`, Scripts.cpp:197/249) runs in room 104,110 and ends
with `gotoroom(13,5)` = 113,105, the first room of Space Station 1. The "walking" seen in 104,110 was
the script moving Viridian; the replay's FLIPs advance the text boxes.

### Saves test
`host/run_save_test.sh <exe>`: process 1 plays a replay, sets distinctive state, telesaves and
quicksaves and dumps a snapshot (position, flags, 100 collect flags, 400 explored rooms, crew,
trinkets, time, deaths, flips, hardest room, teleport script...); a fresh process 2 loads
each save (loader alone must reproduce every field; then the real start path must put the player in
the right room at the saved position) and reads the summaries back. Output: `SAVE TEST PASS` x3.
Format gained `hardestroom_finalstretch`.

### Memory (m68k objects, `OPT=-Os host/check_m68k_compile.sh`)
| | text | data | bss | bss+data |
|---|---|---|---|---|
| before (-O2) | 774,149 | 23,357 | 2,071,948 | 2.1 MB |
| after (-O2) | 773,837 | 23,357 | 128,020 | 151 KB |
| after (-Os) | 439,483 | 23,357 | 128,012 | 151 KB |
`CustomLevels.h`: `contents` 1.9 MB -> 1,200 ints, `roomproperties` 400 -> 1 (VVV_PORT).
Largest remaining: `map` 89 KB (tower arrays 74 KB: back/contents/minitower shorts - could be
decoded on demand or narrowed), `music` 16 KB (two 128-entry blob tables, unused), `ed` 7 KB, `cl` 5 KB.
The script prints the top 15 bss/data symbols. Use `-Os` for the Amiga build (-43% text).
`GraphicsResources.cpp` grayscale now uses integer math (a double crept in under -Os).

## Known gaps / risks
* Reference renderer: 8x8 font only (ASCII + Latin-1/Ext-A, no bidi/CJK), no translated sprites,
  no screenshot/filter output; `SDL_RenderTextureRotated` ignores the angle (always 0).
* Draw stats count destination pixels, not blitter cost; text is counted per glyph.
* Saves: custom-level saves and settings beyond volumes/flip/slowdown/noflashing are not stored.
* Code size is still ~440 KB at -Os; Script/Game/Render/Graphics are the big objects.
* Needed by the Amiga link: `__mulsi3/__divsi3/__modsi3/__udivsi3/__umodsi3`, `__cxa_atexit`,
  `__dso_handle`, libc (see check output), the SDL backend interface, `vvv_png_decode`,
  `vvv_name_texture`, `vvv_music_*`, `vvv_sfx_play`, `FILESYSTEM_*`, `vlog_*`, `roompack_fatal`;
  `rooms.pak` must be loaded before global constructors run (towerclass loads in its constructor).
