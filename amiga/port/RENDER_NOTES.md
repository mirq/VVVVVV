# Reference renderer notes (host pixel backend)

`vvvvvv_host` now has a real software renderer behind the SDL3-shim backend interface
(`host/sdl_backend.cpp`): every texture/surface is an RGBA8 buffer, PNGs come from
`$VVVVVV_DATA/graphics` (lodepng, `host/png_host.cpp`; the submodule `third_party/lodepng` is
empty in this checkout, CMake falls back to `$LODEPNG_DIR` or `~/ace/ACE/tools/src/common`).
Text uses `graphics/font.png` through the original `Graphics::draw_grid_tile`
(`src/Font.cpp`, 8x8 only, ASCII + Latin-1/Ext-A). It is the REFERENCE the Amiga renderer is
compared against: `--dump-frames DIR --every K` writes the final composed 320x240 frame
(the "window" target) as PNG; `--draw-stats FILE` writes one line per tick.

```
vvvvvv_host --start 113,105,60,161,0 --ticks 100 --dump-frames out --every 20 --draw-stats out/stats.txt
host/run_render_scenarios.sh <exe> <outdir>     # all scenarios below
host/analyze_stats.py stats.txt [first last]    # means per frame range
```
Stats line: `F<tick> gs=.. menu=.. room=.. tower=.. | [target] kind:source=calls(pixels) ...`
(`pixels` = destination area touched). Kinds: copy (RenderTexture), fill, rect, line,
points, clear, blit (surface), update (UpdateTexture), read (RenderReadPixels).
Reference frames: `amiga/doc/ref/*.png`.

## Backend calls referenced by the reused code (undefined `SDL_*` in the m68k objects)
Renderer/targets: `SDL_SetRenderTarget` `SDL_GetRenderTarget` `SDL_RenderClear`
`SDL_SetRenderDrawColor` `SDL_SetRenderDrawBlendMode` `SDL_RenderFillRect` `SDL_RenderRect`
`SDL_RenderLine` `SDL_RenderPoints` `SDL_RenderTexture` `SDL_RenderTextureRotated`
(angle is always 0; only the flips are used: vertical for flip mode and flipped sprites,
horizontal for mirrored sprites) `SDL_RenderReadPixels` (screenshots/filter only).
Textures: `SDL_CreateTexture` (all ARGB8888 targets) `SDL_CreateTextureFromSurface`
`SDL_DestroyTexture` `SDL_UpdateTexture` (only the bad-signal filter) `SDL_SetTextureColorMod`
`SDL_GetTextureColorMod` `SDL_SetTextureAlphaMod` `SDL_GetTextureAlphaMod`
`SDL_SetTextureBlendMode` `SDL_SetTextureScaleMode` (ignored) `SDL_GetTextureProperties` +
`SDL_GetNumberProperty` (size query only).
Surfaces (sprites are also kept as a surface for pixel-perfect collision reads, plus a few
effects): `SDL_CreateSurface` `SDL_CreateSurfaceFrom` `SDL_ConvertSurface` `SDL_DestroySurface`
`SDL_BlitSurface` `SDL_BlitSurfaceScaled` `SDL_SetSurfaceBlendMode` `SDL_GetSurfaceBlendMode`
`SDL_ReadSurfacePixel` `SDL_WriteSurfacePixel`.
Blend modes actually set: NONE (default for targets and the draw colour) and BLEND
(foreground texture, translucent fills, text boxes, fades). ADD/MOD are not used by the game.
Colour mod is used for every coloured sprite/glyph/tile (sprites, flipsprites, font and
teleporter are loaded as WHITE masks and tinted); alpha mod for fades and ghost/translucent
images. Hence on the Amiga: 1-colour masks tinted at draw time, as planned.

## Render targets (all 320x240 unless noted)
| target | size | created | redrawn |
|---|---|---|---|
| `window` | 320x240 | implicit | `clear` + one `copy:game` every frame (final present) |
| `game` | 320x240 | create_buffers | composed every frame: `copy:gameplay` or `copy:menu` + HUD/title text |
| `gameplay` | 320x240 | create_buffers | cleared/redrawn every gameplay frame: foreground + background + entities + room name + text boxes |
| `menu` | 320x240 | create_buffers | cleared and redrawn every frame on the map/menu screens |
| `foreground` | 320x240 | create_buffers | **only on room load** (cleared once, ~1000 tile copies = 66 k px), then just copied into `gameplay` each frame |
| `background` | 336x336 | create_buffers | warp rooms: scrolled every frame via `tempscroll` (clear + copy + copy back) and the exposed row/column of tiles2 redrawn (120-170 tile copies/frame); other room types draw the background with fills straight into `gameplay` |
| `tempscroll` | 336x336 | create_buffers | scratch for `scroll_texture`: cleared/copied every frame when a scrolling background (warp, tower, title) is active |
| `towerbg` | 336x336 | create_buffers | tower parallax: scrolled when the camera moves (55 of 60 frames), ~180 tiles3 tiles redrawn per scroll |
| `titlebg` | 336x336 | create_buffers | title/menu scrolling background, scrolled every frame (80 tiles3 copies) |
| `shake`, `ghost` | 320x240 | create_buffers | `shake` only on screen-shake frames (game -> shake -> window); `ghost` editor only |
| `minimap-target` | 240x180 | GraphicsResources | map screen (not drawn in the scenarios above except via `copy:minimap`) |
Total target memory as ARGB8888: 6 x 307 KB + 4 x 451 KB (3.6 MB): far too big for chip RAM as-is,
so the Amiga design must not mirror these buffers one to one.

## Draw counts per frame (steady state, this build; `calls/frame (px/frame)`)
| scene | main costs |
|---|---|
| **title menu** (gs=1) | `titlebg`: 80 tiles3 (5 k px) + scroll (tempscroll clear+copy+copy 113 k px each); `game`: clear, 42 font glyphs, 6 sprites (logo, 6 k px) |
| **normal room, bg 1 starfield** (113,105) | `gameplay`: `copy:foreground` 76.8 k px, ~52 fills (50 stars 2x2 + bars; 80 k px), 70 font glyphs (room name x5 for the outline = 14 chars), 1 sprite (player); foreground rebuilt once at room load |
| **warp zone bg 3/4** (115,101 / 114,101; scrolling stripes) | `background`: 120/168 tiles2 + scroll copy (113 k px); `gameplay`: clear, copy background (76.8 k) + foreground (76.8 k), 85 glyphs, 1-2 sprites, 1 fill |
| **warp zone bg 5** (115,100; both axes) | no background texture: ~12 fills of nested rects (~455 k px overdraw!) + `teleporter/w` 2 copies (18 k px), 95 glyphs, foreground copy |
| **tower** (109,110) | no foreground texture: **1254 tiles3 copies per frame** (77.7 k px) straight into `gameplay`, `towerbg` copy (+183 tiles on scroll frames), 21 sprites (platforms/enemies; 21 k px), 45 glyphs |
| **lab** (104,103, bg 2) | `gameplay`: foreground copy, ~38 fills (backboxes, 92 k px), 25 glyphs, 1 sprite. No background texture |
| **text box on screen** (intro, 104,110) | as normal room + box: `tiles/w` 22 copies (box frame/arrow, 1.4 k px), glyphs 8 in `gameplay` and 130 in `game` (cutscene bars text + title lines with outline), 7 sprites (crew) |
| **map screen** (gs=2) | `menu`: clear, **399 `covered` copies** (unexplored mask tiles, 43 k px) + 196 tiles/w (legend/teleporter dots) + minimap copy (43 k px) + 27 glyphs + 3 fills (132 k px); mostly static: only the cursor/glow changes |

Observations for the retained-mode renderer:
* Gameplay frames do not rebuild tiles in normal rooms: tiles are one `foreground` copy; only
  entities (1-21 sprites), the room-name text (14 glyphs x 5 with outline) and background
  change. Rebuild of the foreground happens on room load (~1000 `tiles` copies, 8x8 each).
* Backgrounds are the expensive per-frame part: starfield 50 small fills, lab boxes ~20-38
  fills, warp stripes need a full-screen scroll + a row/column of tiles, warp bg 5 is nested
  full-screen rect fills (cheap to replace by palette/copper tricks), tower redraws ~1250
  tiles every frame (scrolls with the camera) plus the parallax texture.
* Every frame ends with `game` <- `gameplay`/`menu` and `window` <- `game` full copies and 2 full
  clears of the window: pure overhead of the SDL design, not needed on the Amiga.
* Text is the largest *call* count (25-130 glyph copies/frame, 8x8 each, outlined text = 5x).
* Fades (`fadebars`, `fade_rect`) and flash use fills over the whole screen (see `fill` px counts).
