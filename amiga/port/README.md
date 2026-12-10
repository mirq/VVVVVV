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
`--dump-frames/--every` are accepted but ignored: the host backend has no pixels yet.

### Replay format
One directive per line, `#` comments: `<ticks> [ACTION ...]` = hold the actions for that many
ticks (RLE form). Actions: `L R U D FLIP ENTER ESC MAP RESTART BACKSPACE A D2 W S Z V`.
Menus accept with `FLIP` (space). Past the end nothing is pressed.
### Trace format
`tick gs=<gamestate> menu=<id>/<option> room=<rx>,<ry> p=<x>,<y> v=<vx*1000>,<vy*1000> ents=<n> deaths=<n>`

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

## Known gaps / risks
* Host backend has no framebuffer (no frame dumps); the renderer code runs but draws nothing.
* Saves: format implemented, only unlock.vvv exercised by the replay; quick/tele save not tested.
* Memory: `customlevelclass::contents` (1.9 MB) lives in the stubbed `cl`: needs a trimmed
  CustomLevels.h on the Amiga. Scripts.cpp builds `std::vector<std::string>` per script (heap use).
* Code size: ~770 KB text (-O2, 68000), see check output. Script.o 90 KB, Game.o 103 KB, Render.o 98 KB.
* `__mulsi3/__divsi3/__modsi3/__udivsi3/__umodsi3` are needed (libgcc-style integer helpers),
  as are `__cxa_atexit/__dso_handle` (global constructors) - the Amiga link must provide them.
