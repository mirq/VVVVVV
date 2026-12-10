# VVVVVV for the Amiga 500 (ACE) — plan and progress

Branch `amiga-port` of https://github.com/mirq/VVVVVV. Everything Amiga-specific lives
under `amiga/`; changes to `desktop_version/src` are kept small and behind `VVV_AMIGA` /
`VVV_PORT` defines so the desktop build is untouched.

Status legend: `[x]` done and verified, `[~]` in progress, `[ ]` not started.
The progress log at the bottom records what was done, by whom, and how it was verified.

## Target and assumptions
- A500: 68000 at 7 MHz, no FPU, OCS/ECS, PAL. Budget: 1 MB chip + at least 1 MB fast/slow.
  A 512K-chip variant stays possible but is not the first goal.
- One logic tick per two PAL frames: 25 Hz, game runs at 83% of original speed (logic unchanged).
- Hard-disk install first, floppy later.
- Main game only. Dropped: level editor, custom levels, localisation (English only), level
  debugger, over-30-fps interpolation, glitchrunner modes, Steam/GOG, controller glyphs.
- Assets: the free Make and Play `data.zip` (graphics, sounds, music blob). The licence
  exception for ports to platforms without an official build allows distributing them.
  `data.zip` is never committed; tools read it from `$VVVVVV_DATA` (default `~/vvvvvv-data/data`).

## Architecture (decided 2026-12-10)

The first plan was a C rewrite of the game logic. Measured facts changed that:
- Bartman GCC 15.1 includes `cc1plus`, so C++ compiles for the 68000
  (`-ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics`).
- It ships no libgcc: any float operation fails to link (`__mulsf3`, `__fixsfsi`).
- Floats in gameplay code are few (Entity 43 lines, Map 20, Game 22, Logic 6, Script 5).

So the port **compiles the original C++ game logic** instead of rewriting it:

| Layer | Where | What |
|---|---|---|
| Original logic | `desktop_version/src` | Ent, Entity, Map, Logic, Game, Script, Scripts, TerminalScripts, Input, Textbox, Tower, BlockV, UtilityClass, Render, most of Graphics. Edited only behind `VVV_PORT` ifdefs. |
| Generated level code | build dir | Level classes with tile arrays moved to `rooms.pak` (`amiga/tools/levels`). |
| Compat layer | `amiga/port/compat` | SDL3 header shim (types, `SDL_strcmp`, `SDL_Rect`, ...), small `std::vector`/`std::string`/`std::map`, `vfloat` fixed-point type. Same code on host and Amiga. |
| Platform layer | `amiga/port/host`, `amiga/game/src/amiga` | Graphics backend, input, audio, files, saves. Host = headless (PNG frame dumps, input replay). Amiga = ACE. |
| Host tools | `amiga/tools` | Python/C++ converters for levels, graphics, fonts, audio. |

Fixed point: `vfloat` is `float` in the host reference build and a 16.16 class with operator
overloads in the port build, so the physics code stays textually the original. Host traces
of both builds are compared tick by tick.

Endianness: all packs and saves are big-endian, read byte by byte (never struct casts),
because the same code also runs on little-endian Linux.

## Display design
- 320x256 lores PAL, **5 bitplanes (32 colours)**, ACE simpleBuffer double buffered plus a
  pristine buffer. 320x240 game area centred (8 px borders top and bottom).
- Bitmaps carry a 32 px margin on each side so sprites can cross screen edges without the
  blitter writing out of bounds.
- Retained-mode renderer behind the original drawing calls: background + room tiles go to
  the pristine buffer when the game redraws its map; everything drawn later in a frame
  (entities, text boxes, HUD) goes to the back buffer and its rectangle is recorded, so the
  next frame on that buffer restores only those rectangles.
- Colour: palette 0-15 for room tiles/background, 16-31 dynamic. Single-colour sprites and
  text are drawn as 1bpp masks into the planes that form a dynamic colour slot; slots are
  assigned per frame from the RGB the game asks for (glow/flash become palette writes).
- Animated backgrounds: stars plotted where the map tile is empty; warp stripes by colour
  cycling; tower parallax simplified.

## Phases

### Phase 0 — Measurements and decisions
- [x] Obtain `data.zip` (Make and Play edition, 2026-04 release) into `~/vvvvvv-data`.
- [x] Confirm the C++ toolchain route (Bartman g++ freestanding, no libgcc).
- [x] Colours per room after 12-bit rounding (`amiga/tools/gfx/colour_report.txt`): 424 of 426
      maps fit black + 15 colours (average 4.1, Space Station max 9). Exceptions: secret-lab
      rooms 337/338 (Anomaly, Purest Unobtainium) need 29. Decision (lead): reduce those two
      rooms to 15 colours room-locally (two shades per hue family), keeping the 16+16 split.
- [ ] Reference traces from the host float build (replaces desktop SDL build traces).

### Phase 1 — Host asset pipeline
- [x] Room tile arrays to `rooms.pak` (RLE + copy-up, 1,094,400 -> 95,229 bytes) with
      rewritten level sources; verified against the originals (`run_check.sh`).
- [x] Graphics: tiles/tiles2/tiles3 to 4-plane tiles + opacity masks with per-room palettes
      (`roomgfx.pak`, `tilesN.bin`), sprites/flipsprites to 1bpp masks, font to 1bpp
      (`amiga/tools/gfx`, formats in `FORMATS.md`).
- [x] Teleporter, minimap, ending, banners, elephant (`make_images.py`, V6IM); rooms 337/338
      reduced 29 -> 15 colours (max error 61/76 of 255); every room now converts.
- [x] Sound effects to ptplayer .sfx v2 (`amiga/tools/audio/make_sfx.py`): 28 effects,
      11025 Hz (8000 Hz for 4 long jingles), 162,454 bytes chip total.
- [x] Music converter (`amiga/tools/audio/make_music.py`): 16 tracks to streamable 8-bit
      mono `.v6m` at 8 kHz, 19.9 MB total (hard-disk build only).

### Phase 2 — Compat layer and host build
- [x] SDL3 shim headers, mini STL, `vfloat` (`amiga/port/compat`).
- [x] Headless host build running the original logic (preloader -> title -> new game ->
      intro -> gameplay) with replaceable backends; binary big-endian saves (`GameSave.cpp`).
- [x] Input replay and per-tick traces; float vs fixed identical on `spacestation_walk`
      (1000 ticks). Weak test: little physics variety yet.
- [x] All reused logic compiles with Bartman for 68000: 44 objects, zero soft-float symbols,
      769 KB text (`amiga/port/host/check_m68k_compile.sh`).
- [x] Pixel-accurate host renderer (`--dump-frames`, `--draw-stats`); reference frames in
      `amiga/doc/ref`; analysis in `amiga/port/RENDER_NOTES.md`.
- [x] 21 physics replays (`compare_float_fixed.sh`): 18 identical every tick. 3 diverge by
      <= 4 px for 5-30 ticks then re-converge: a friction tie (|vx| == 1.1 exactly in fixed,
      just below in IEEE float). Accepted; exact match would need IEEE soft-float (~10x cost).
- [x] Memory: bss 2.07 MB -> 128 KB (trimmed custom-level stub); -Os text 439 KB.
- [x] Save round-trip test (telesave + quicksave, fresh process reload): PASS, 0 diffs.

### Phase 3 — First playable on the Amiga
- [x] ACE skeleton (CMake, Bartman, 68000), view, palettes, file loading: room browser
      `amiga/game` matches reference renders (screens in `amiga/doc/screens`).
- [~] Room draw speed: 2549 -> 1449 raster lines (~93 ms) for Outer Hull (765 tiles): display
      off while assembling, clear only drawn area, unrolled `move.b (a0)+,d16(a1)` (16 cycles
      per byte). The CPU floor is about 32 x 16 cycles per tile; further gains need fewer tiles
      written (e.g. diffing against the previous room) or fast RAM.
- [x] Full game links for the 68000 (`vvvvvv.exe`, 584 KB) from the original C++ logic +
      compat + Amiga platform layer (`amiga/game/src/platform`); room browser kept as
      `roombrowser.exe`.
- [x] Retained-mode renderer behind the SDL interface (`sdl_amiga.cpp`, `hw.c`): tile layer
      from a 40x30 cell map, 1bpp masks for sprites/glyphs in dynamic colour slots 16-31,
      dirty-rect restore, palette dimming for fades.
- [x] In FS-UAE: title, main menu, new game, intro room with crew and text boxes render
      like the host reference (`amiga/doc/screens/game-*.png`).
- [ ] **Speed (blocking, needs a target decision)**: measured on the emulated A500 with the
      overlay (`-DVVV_PERF_OVERLAY=ON`), in raster lines per logic tick (budget 624 for 25 Hz):
      | scene | logic | render | total |
      |---|---|---|---|
      | title, 68000, 1 MB chip + 1 MB slow | 114 | 3332 | 3448 |
      | intro room, same | 1092 | 3035 | 4128 |
      | intro room, 68000 + 2 MB fast RAM | 952 | 2776 | 3730 |
      Fast RAM gains only ~10%: the cost is CPU work in the original C++ code (logic and the
      text/sprite path through Graphics/font/SDL calls), not bus contention. About 6x over the
      25 Hz budget on a stock 68000.
- [x] Gameplay runs on the emulated A500: walking, gravity flips, room name, starfield
      (`amiga/doc/screens/game-welcome-aboard.png`, `game-walk.png`, `game-flip.png`).
      Fixed on the way: KS 1.3's 4 KB default stack (the exe now switches to its own 64 KB
      stack) and ACE's diskFileWrite byte count for writes >= 512 bytes (saves reported failure).
- [ ] Speed: simple room ~1,050-1,175 lines per tick (25 Hz needs 624); the display side
      (blits/restores competing with 5-plane DMA, room name redrawn every frame) is now larger
      than the C++ side there.

Decision (owner, 2026-12-10): **stock A500, optimise hard.**

#### Optimisation log (profiler cycles per tick; target ~218k; see `amiga/tools/m68kprof`)
Tools: `amiga/tools/m68kprof` (Musashi-based exact 68000 cycle profiler running the real game
code; calibrated against the emulated A500: x1.2-1.3), perf overlay with per-primitive timers
(`-DVVV_PERF_OVERLAY=ON -DVVV_HW_PROF=ON`).

| scene | start | now |
|---|---|---|
| intro cutscene (3 crew, text boxes) | 1,558k | 366k |
| enemies room (113,106) | 553k | 351k |
| moving platforms room (110,106) | 734k | 380k |
| random walk (108,108) | 204k | 169k |

Changes so far (all host replays still identical tick by tick, 25/25):
- renderer: draw_grid_tile fast path (no query_texture/32-bit divides/float rects per glyph),
  whole-string text drawing (one blit per plane per string, pre-dilated outline glyphs),
  stars in one tight loop with their own restore, no per-frame 2400-byte tile-map compare,
  row-offset and colour-level tables instead of software multiply/divide, blits sized to the
  used width (strings were falling back to the CPU path), lazy frame start.
- logic: collide() table lookup; checkwall probes read a padded per-room solid map rebuilt
  on loadlevel/settile; KeyPoll fast key table and vector by reference; rect intersection by reference
  (was two struct copies per test), filtered block lists for checkblocks/checkdamage,
  lerp short-cut (alpha is always 1), input polling only for changed keys.
- emulated A500 (intro, raster lines per tick): logic 1,092 -> 780-814, render work
  ~2,800 -> ~1,160.

Speed round 3 (2026-12-10, measured on the emulated A500 with the overlay's own cost removed):
- Frame skipping: when a whole tick behind, logic runs without drawing (at most 2 ticks in a
  row), so game speed holds and the display rate drops instead.
- Deferred flip: present queues the page flip and palette; a vertical-blank handler writes the
  colours; the wait moved to the next frame start, so the next tick's logic overlaps it
  (present 326 -> ~35 lines).
- Simple room: ~1,450 lines/tick (game at ~43% speed) -> ~606 lines/tick (full 25 Hz logic,
  ~10 drawn frames/s).
- Text: Font.cpp's whole-string path tested the byte after the string's terminator, so most
  strings fell back to per-glyph drawing (x5 with outlines). Intro 435k -> 293k cycles/tick.
- Text-box borders: one hash/pen per box and one blit per side (strip buffer) instead of
  ~100 tile calls; map frame mask blits 214 -> 38.
- Map: fog rectangles cached; map render (logic side) 1.18M -> 190k cycles/tick.
- Key presses latched between polls (a tap during a slow frame is no longer lost).
- Bench fix: ENTER and MAP share key 13 and the later one released it every tick.

- Block collisions (2026-12-10): checkblocks() reads packed short rectangles with a kind
  byte (no 82-byte blockclass stride, no per-test multiply); moving platforms patch their
  rectangle in place instead of rebuilding the list every tick; untinted tile colours use an
  exact /255 without __divsi3. Profiler: platforms 415k -> 383k, enemies 332k -> 317k
  cycles/tick. Tried and dropped: a per-band rectangle index (slower in every room).
- Platforms/conveyors drawn as one blit of the tile repeated (vvv_tile_run) instead of 4-8
  tile calls; checkwall's solid-map probes taken row by row with a row-offset table (no muls
  per probe). Profiler: replay p_conveyors (rooms 116-117,108-109) 957k -> 685k,
  platforms 383k -> 334k, enemies 317k -> 291k, random walk 177k -> 172k cycles/tick.
- Frame skipping was defeated in heavy rooms: a drawn frame longer than 8 frames triggered
  the 'far behind' resync every tick. The resync threshold is now 25 frames.
- Still over budget (budget ~218k): p_conveyors 685k (~120 checkwall calls/tick from
  entity floor/roof tests), platforms 334k, enemies 291k, tower 522k.

- Starfield in hardware sprites (2026-12-10): channels 0-3 carry the stars as chained 2-line
  segments, double-buffered, pointers set by the vertical-blank handler; BPLCON2 = 0 puts the
  playfield in front, so stars show through colour 0 only (also through pure-black tile pixels,
  accepted). Star colours take COLOR17/18/21/22 when free (blitter stars otherwise). Empty
  starfield room: render ~940 -> ~650 raster lines per drawn frame; restore 142 -> ~30.
  (Measured breakdown before: stars were half the frame.)

- Room name baked into the clean page once per room (bar + outlined text, colour in COLOR31
  updated per frame for the glow); not in the tower (its clean page scrolls). Empty starfield
  room: render ~650 -> ~410 lines, whole drawn tick ~590 lines (budget 624).

- Text-box frames as one mask blit (whole frame built once per box size, two cached sizes)
  instead of 4 strips + 4 corners; checked on the map screen and intermission dialogue.

- Outlined text in one blit per plane (hwMask2Blit: A = text, B = outline, C = page; minterms
  0xF2/0x02 by pen bit) instead of an outline pass + a text pass. Warp-zone time trial (HUD
  text): masks 21 -> 13, render ~1,620 -> ~1,450 lines. Warp stripes are already free per
  frame (clean page + colour cycling); copper stripes would only free colours 12-15.

- Floor/roof wall tests skipped for non-humanoid entities (onground/onroof and the visual
  variants are only read for the player and crew; checked by grep and host replays 25/25):
  profiler platforms 334k -> 258k, enemies 291k -> 214k (in budget), conveyor replay
  685k -> 486k, tower 522k -> 357k cycles/tick. Platform/conveyor strips cached (16 slots):
  platforms -> 251k, conveyors -> 456k. FS-UAE logic per tick: platforms ~650 -> ~527 lines,
  enemies ~300 -> ~172.

- Wide fills split: partial edge words keep the masked read-modify-write blit, the whole words
  are D-only (black/pen 31: one blit over all five interleaved planes). Enemies room with its
  entry dialogue (FS-UAE, clean run): fills ~260 -> ~143 lines; render ~1,620 -> ~1,570.
  What remains there: restore ~250 (area of last frame's text box, enemies, player) and 12
  mask blits ~380 - both only shrink with redraw-only-what-changed (awaiting decision).

- Tower collisions through a 42x700-byte tower solid map (built once per tower, same values
  as probe_tower; replays 25/25): checkwall 72k -> 65k. Text masks cached (4 strings, keyed
  by glyphs/outline/flip; rebuilt only on a miss, after the blitter is idle - this also
  removes a race where the shared buffer was rewritten during a blit): tower 363k -> 335k,
  intro 293k -> 232k cycles/tick; intermission dialogue render ~1,170-1,325 -> ~1,100 lines.
  hwAllocChip slots 8 -> 16 (with the text cache the renderer's chip buffers exceeded 8; an
  intermission run before the change showed garbage at the bottom of the screen).

- User request (2026-12-10): no moving background (VVV_NO_STARFIELD, default ON; the
  starfield and the sliding-lines variant VVV_STAR_LINES stay as options) and player/enemies
  as real interleaved bobs: each 32x32 sprite frame in its pen is cached (16 slots, chip) as a
  5-plane image + repeated mask and drawn with ONE blit (D = A ? B : C) instead of 5 masked
  blits. 'Traffic Jam' (115,103), FS-UAE: render 618-677 -> 420-423 lines (objects 220 ->
  133), whole tick 933-993 -> 745-758, game speed ~71% -> ~80%. Fixed-point arithmetic is not
  the problem there: vfloat ops + software mul/div are ~9,300 of ~168,000 CPU cycles per tick
  (5.5%); the frame time is mostly blitter/display DMA.

### Phase 4 — Story and UI
- [x] Scripts and cutscenes (intro), text boxes, outlined room names, quick/tele saves.
- [x] Map screen: striped 'covered' fog as merged rectangles (one blit per plane each),
      minimap by blitter from chip RAM, static-frame skipping for black-base screens (frames
      hashed; after two identical frames only the flip is done). A changed map frame went from
      ~47,000 to ~3,100-10,600 raster lines; unchanged frames cost nothing
      (`amiga/doc/screens/map-fog.png`).
- [x] Input: key presses are latched between polls (taps during slow frames reach the game).
- [x] Key labels in prompts ("[ Press ACTION to Start ]", ENTER/ESC/R) from the port's
      ButtonGlyphs; the "levels" main-menu item is hidden (custom levels dropped).
- [x] Teleporter: room teleporter prompt and the teleporter screen (frame, fog, target
      names) checked in FS-UAE (start 102,111).

### Phase 5 — Special zones
- [x] Tower renders (scrolling tiles3 layer, spikes, colour cycling through 30 palettes;
      `tower.bin` V6TW), parallax backdrop dropped (`amiga/doc/screens/tower-*.png`).
- [x] Warp-zone backgrounds 3/4/5 as palette-phase look-alikes (`warp-*.png`).
- [x] Tower logic: POS_MOD fast path, single tower.at() per collide, inline tower probes in
      checkwall: profiler 1,584k -> 522k cycles/tick; emulated A500 logic 6,818 -> 1,458 lines.
- [x] Lab background: the full-screen backdrop fill is colour register 0 for the frame
      (hwBackdrop), each moving box is one outline mask blit (interior = backdrop, already on
      the restored page; overlapping boxes show each other's outline). Lab render
      ~2,400-2,700 -> ~1,750-2,200 lines/frame.
- [x] Mode starts checked in FS-UAE via debugstart.txt "mode N": final-level time trial
      (countdown, Go!), intermission 1 (Vitellary text boxes), lab and warp-zone time trials;
      Super Gravitron entrance (119,108) renders.
- [x] Super Gravitron plays (start 119,108): enemies, timer, colour-cycling background
      (`amiga/doc/screens/gravitron.png`). It was ~34,700 render lines/frame because scaled
      text (PR_2X..4X, titles and the timer) went glyph by glyph through the CPU scaler; the
      whole-string path now scales the 1x glyph/outline masks by tables and draws one blit
      each: ~2,500 lines/frame.
- [x] Credits pages (`credits.png`). The font is now the game's own fonts/font.png (352 glyphs:
      0x00-0x7F, 0xA0-0x17F) instead of data.zip's ASCII-only graphics/font.png: 'Pålsson'
      and other accented names were blank.
- [x] Intermission 2 (mode 16): Vitellary dialogue and rooms (`intermission2.png`).
- [x] Final stretch colour cycling: Map::finalat() shifts tiles >= 80 by -3 per colour step,
      and every shifted tile is the same artwork recoloured (checked: 55 rooms x 5 steps, no
      inconsistency), so the Amiga stages the unshifted tiles and swaps the room palette from
      finalpal.bin (V6FP, 8.9 KB); finalat() is still called so the random numbers match.
      debugstart.txt "mode 8 fcol" shows it (`final-colours.png`).
- [x] Final stretch background 6 (vertical starfield) in hardware sprites, like background 1
      (`final-stretch.png`). The colour mode's redraw every 2 ticks no longer re-stages the
      1,200 unchanged tiles (only finalat()'s random draws are repeated): render
      ~4,300 -> ~1,600 lines. Tile 740 (the final level's grey background) stays unanimated
      by choice: its 4 frames per colour step have 4-10 distinct per-pixel colour sequences
      with a different grouping per step (step 1: random per-tile flashing), so neither a
      palette cycle nor a per-frame redraw of up to 884 cells is affordable.
- [x] Flip mode: the display is flipped by the copper (pages shown bottom-up with a negative
      modulo, no drawing cost); text and text-box portraits are drawn mirrored, print_wrap
      stacks lines upwards as the original. Room, player, text, map screen and intermission
      text boxes checked; debugstart.txt "flip" enables it. (The earlier 'mirrored player'
      was a run where the player had moved; the overlay now shows P x,y and F flip state.)

### Phase 6 — Audio
Decision (2026-12-10): ProTracker arrangements cannot be generated automatically, and
minutes of music cannot sit in RAM, so music is **streamed from hard disk** as 8-bit mono
8 kHz (8 KB/s), double-buffered in chip RAM, played on Paula channels 0 and 3 (left and
right); sound effects use channels 1 and 2. This needs the OS alive for file reads, so the
port keeps the OS running (amiga-pool policy) instead of `systemUnuse()`. A floppy build
plays effects only. Hand-made MODs can replace streaming later.
- [~] Paula driver `amiga/game/src/audio/paula.c`: streaming music (ch 0/3, 2 x 8 KB chip
      double buffer, 2 KB disk read per frame) + one-shot effects (ch 1/2). Compiles clean
      for 68000; not yet run in the emulator.
- [x] Game's Music interface hooked onto Paula: music streams in game (overlay `MUS1` in
      'Welcome Aboard'), effects via paulaSfxPlay. Fixed: resume() after pause restarts the
      stream; the music volume option now sets Paula volume.
- [x] Music fades as the original (Music.cpp FadeState stepping: 3 s in, 0.5 s / 2 s out,
      song changes queued behind a fade-out); the fade level times the user volume reaches
      Paula every frame through updatemutestate(). Host check: volume 0 -> 128 in ~90 ticks;
      replays 25/25 identical.

### Phase 7 — Menus, modes, release
- [x] Title, options, time trials, credits checked. Quit from the main menu now goes through
      the full ACE teardown (VVV_exit -> vvv_platform_exit): before, exit() left a dead black
      screen; now it returns to the CLI and writes metrics.txt.
- [x] Memory audit (stock emulated A500, 1 MB chip + 1 MB slow, no fast): after init
      chip free 393,736 bytes, other free 1,552 bytes (slow RAM effectively full, later
      allocations come from chip). Exe sections: see the progress log. A 512 KB-chip
      machine is out of reach without moving assets out of RAM (not planned).
- [x] Hard-disk release script `amiga/tools/dist.sh` (+ `dist-README.txt` with the licence
      notice): assembles exe, data, sfx, music, saves/, LHA + ZIP. Real game release build:
      VVVVVV.lha 16.9 MB (72 files, with music), unpacks to a byte-identical exe.
- [ ] Floppy ADF: exe 639 KB + data without music 538 KB = 1.18 MB > 837 KB usable.
      Bartman's Shrinkler crashes on this exe (all modes). Options: a working packer, or two
      disks with data on a second volume. Not done.

## Risks
- Fixed-point physics: rare 2-4 px transient drift at a friction tie (see Phase 2).
- Executable size of the original logic on the 68000 (measure in Phase 3).
- Rooms needing more colours than the slot table.
- Room-change hitch (estimated 0.15-0.25 s).
- 83% speed changing difficulty.
- Tower scrolling with bobs.
- Music.

## How to verify
- Room pack: `amiga/tools/levels/harness/run_check.sh <repo> <workdir>` must print `PASS`.

## Progress log
| Date | What | Who | Evidence |
|---|---|---|---|
| 2026-12-10 | Feasibility analysis and plan | lead (Claude) | this file |
| 2026-12-10 | Make and Play `data.zip` fetched to `~/vvvvvv-data` (not in git) | lead | 21 PNGs, 29 WAVs, `vvvvvvmusic.vvv` |
| 2026-12-10 | Bartman g++ freestanding compile test; found no libgcc (soft float missing) | lead | `__mulsf3` undefined in test object |
| 2026-12-10 | `extract_rooms.py`, `roompack.c`, verification harness | lead | `PASS: 746014 dump lines identical`, all 426 entries requested |
| 2026-12-10 | `make_music.py` music converter; music streaming decision | lead | 16 `.v6m` files, 19,900,672 bytes, header `V6MU 0001 1f40` (v1, 8000 Hz) |
| 2026-12-10 | Phase 2 compat layer + host build (commit 09c154c9) | amiga-mid-dev (Sonnet 5.5 via venice; first attempt on the default provider failed with ECONNREFUSED) | lead re-ran: both builds OK, `cmp` traces IDENTICAL, m68k check 769177 text / no soft-float |
| 2026-12-10 | Gfx converters, colour report, ACE room browser (commit 6e1384bb) | amiga-code-expert-astra (stopped at its usage limit before writing its README) | lead rebuilt with Bartman 68000 (exe 39 KB), booted in FS-UAE: Space Station room identical to reference |
| 2026-12-10 | Lab-room colour reduction, V6IM image converter | amiga-junior-dev | lead rebuilt: all gfx round-trip PASS, `PASS: 426 room metadata records`, exe builds |
| 2026-12-10 | Host pixel renderer, 21 physics replays, memory trim, save test | amiga-mid-dev (Sonnet 5.5 via venice) | lead re-ran: 18/21 IDENTICAL (3 known ties), `SAVE TEST PASS`, -Os 439467 text / 128012 bss, no soft-float |
| 2026-12-10 | Room draw 2549 -> 1449 lines | lead | FS-UAE A500 status line `DRAW 1449 L`, picture identical |
| 2026-12-10 | Phase 3 full-game link started; agent moved from venice (out of credits) to anthropic/claude-sonnet-5, same session | amiga-mid-dev | partial platform layer in tree (amiga/game/src/platform) |
| 2026-12-10 | Phase 3: full game boots on the A500 (agent's platform layer finished by lead after the agent's providers failed); overlay timing; KPrintF serial logging removed from release paths | amiga-mid-dev (venice, then failed on anthropic and default provider), lead | FS-UAE screenshots `game-*.png`; timings table above |
| 2026-12-10 | Final colour cycling, intermission 2, music fades, quit fix, memory audit | lead | FS-UAE screenshots; host fade check; metrics.txt: chip free 393,736 / other free 1,552 |
| 2026-12-10 | One-pass outlined text, one-blit text-box frames, flip mode verified | lead | FS-UAE time trial HUD clean, masks 21 -> 13 |
| 2026-12-10 | Room name baked into the clean page | lead | FS-UAE: names correct in tower, room changes; empty room render 650 -> 410 |
| 2026-12-10 | Sprite starfield | lead | FS-UAE: stars behind walls, none on the map; simple room render 940 -> 650 lines |
| 2026-12-10 | Scaled text in one blit (Gravitron 34,700 -> 2,500 lines), full font, Gravitron + credits checked | lead | FS-UAE screenshots; validate_gfx PASS (352 glyphs) |
| 2026-12-10 | Frame-skip resync fix, lab backdrop/boxes, teleporter + mode starts checked | lead | host replays 25/25; FS-UAE lab 17% -> ~36% game speed, title/room/lab/Gravitron/teleporter/time trials/intermission screenshots |
| 2026-12-10 | Platform strips in one blit, row-table wall probes | lead | host replays 25/25; FS-UAE platform room OK |
| 2026-12-10 | Packed block rectangles, in-place platform updates, divide-free tile colours | lead | host replays 25/25; FS-UAE moving-platform room OK; platforms 415k -> 383k |
| 2026-12-10 | Speed round 3: frame skipping, deferred flip, text fast-path fix, box borders, map caching, key latch | lead | host replays 25/25; FS-UAE title/menu/intro/gameplay/map; simple room ~1,450 -> ~606 lines/tick |
| 2026-12-10 | Button labels, levels menu item hidden | lead | FS-UAE title/menu screenshots; host replays identical apart from the menu-cursor field |
| 2026-12-10 | Map screen speed + fog pattern, static-frame skipping | lead | FS-UAE: title, menu, gameplay, map open/close OK; overlay R 47,204 -> 3,141 |
| 2026-12-10 | Tower + warp rendering | amiga-code-expert-astra (stopped at its usage limit before reporting; work verified by lead) | lead: build OK, host replays 25/25, FS-UAE tower + normal room screenshots |
| 2026-12-10 | Tower logic speed-ups | lead | profiler 1,584k -> 522k; overlay L 6818 -> 1458 |
| 2026-12-10 | Audio verified (stream running in game), resume/volume fixes, -O2 for hot logic files (+5-8%, exe 639 KB) | lead | overlay MUS1; profiler platforms 580M->534M cycles |
| 2026-12-10 | Gameplay verified in FS-UAE; stack switch; save write fix; debugstart.txt test hook | lead | screenshots game-welcome-aboard/walk/flip; overlay GS0 113,105 |
| 2026-12-10 | Optimisation round 1 + m68kprof profiler | lead | profiler table above; host replays 25/25 identical; FS-UAE overlay numbers |
| 2026-12-10 | Release script + install README | lead | `dist.sh` produced VVVVVV.lha (207 KB, 52 files) |
| 2026-12-10 | Paula audio driver (compile-only) | lead | Bartman -Wall -Wextra clean; .text 0x8ae bytes |
| 2026-12-10 | `make_sfx.py` sound effect converter | lead | manifest: 28 files, 162,454 bytes; `00.sfx` header = v2, 517 words, 11025 Hz, raw, first word 0 |
