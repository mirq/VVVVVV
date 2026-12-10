# Graphics packs, version 1

All multibyte integers are **big-endian**, read bytewise. No C structure images,
pointer fixups, floating point, or native-endian casts. Pixel bit 7 is leftmost.
Generated binaries and original PNGs are build inputs/outputs, **not git assets**.
Tools use `$VVVVVV_DATA`, default `~/vvvvvv-data/data`; Python 3 + Pillow required.

Generate `levels/` first with `tools/levels/extract_rooms.py`. Its rewritten
sources and `rooms.json` are inputs to `room_assets.py`, which associates each
`roompack_get()` with its enclosing case and `roomtileset`. The original room
pack and `game/src/core/roompack.*` are unchanged.

## Palette measurement / exceptions

`colour_report.py` writes the complete `colour_report.txt`. Channels round by
`(channel + 8) // 17`; only alpha 255 contributes to opaque colour counts.
Transparent pixels and opaque black both render black on the skeleton's black
backdrop, but a separate tile opacity mask preserves their distinction.

**424/426 entries fit** black + 15 nonblack tile colours exactly. The
exceptions are Lab entries **337 (105,101), Anomaly**, and **338 (106,101),
Purest Unobtainium**, 29 nonblack each (one shared exact 29-colour set).

**Reduction (rooms 337/338 only).** `reduce_palette()` in `room_assets.py`
runs when a room needs more than 15 nonblack colours — no other room qualifies.
It repeatedly merges the two closest colours (Euclidean RGB distance on the
n*17 channels; distance ties keep the lowest-index pair), the merged colour
being the pixel-count-weighted average of the pair rounded to the nearest
n*17 (halves up, like `ocs()`). The weight counts each opaque source pixel of
the room's used tiles (`tile_pixel_counts()`), so room-filling hues survive
and single-tile accents merge first. A merged colour equal to a surviving
cluster joins it; clusters stay sorted by colour; black stays slot 0 and
never clusters. Every pixel of those rooms' tiles then maps to its cluster
colour. Results: **337: 29 -> 15 colours, max error 61; 338: 29 -> 15, max
error 76** (8-bit RGB Euclidean distance). The rooms reduce independently, so
they no longer share a palette. `make_tiles.py` prints one line per reduced
room; `validate_gfx.py` recomputes the reduction from source pixels and
checks the emitted palette and every pixel against it. V6RG flag bit 0 is
retired: after this change every room converts, nothing is flagged.

## `tiles0.bin`, `tiles1.bin`, `tiles2.bin` — V6TL

8-byte header: magic `"V6TL"`, u16 version=1, u16 variant_count.

Each 40-byte record is one 8x8 tile:

* bytes 0..31: four colour planes, plane 0 (least significant) first,
  eight row bytes per plane, top to bottom;
* bytes 32..39: eight 1bpp opacity rows. This is **not** colour plane 4;
  that display plane remains zero for tiles.

Variants are deduplicated **after room palette remapping**, independently per
original tileset (0=tiles.png, 1=tiles2.png, 2=tiles3.png). Variant zero is an
empty, transparent tile. CPU row-byte copies suit 8px tiles better than 1,200
tiny blitter setups. Tile files can reside in other RAM; only display buffers
and sprite masks require chip RAM.

## `roomgfx.pak` — V6RG

Header: `"V6RG"`, u16 version=1, u16 count=426; then count u32 record offsets
from file start. Entries correspond exactly to `rooms.pak` IDs.

Each record:

| Offset | Type | Meaning |
|---|---|---|
| 0 | u8 | Area: 0 station, 1 other/world, 2 lab, 3 warp, 4 final, 5 tower |
| 1 | u8 | Tileset (0..2) |
| 2 | u16 | Flags: bit 1 tower background; bit 0 retired (was the unsupported marker) |
| 4,6 | s16,s16 | Game room x,y; -32768,-32768 for defaults/tower maps |
| 8 | u16 | Number of sparse remap pairs |
| 10 | u16 | Nonblack palette slots used (reduced rooms store their 15-slot result) |
| 12 | 16 u16 | Room palette; slot 0 black, other colours sorted numerically; unused slots zero |
| 44 | char[40] | First literal room name, ASCII fallback `?`, max 39 chars + NUL |
| 84 | pair[count] | Each pair: u16 original tile ID, u16 V6TL variant ID |

Sparse remaps expand once per room into a bounded 1,200-entry pointer table.
This avoids a lookup search per tile and requires no per-frame allocations.
Absent mappings mean transparent black; nonpositive map tiles are skipped,
except in the tower background.

Measured build sizes: **486/449/30** tile variants; tile files **38,624 bytes**
including headers; room graphics pack **59,596 bytes**, **5,525** remap pairs.
The tiles2 set grew from 388 to 449 variants because Lab rooms 337/338 now
emit their reduced-palette tiles instead of flagged empty records, and their
independently reduced palettes do not share variants with each other.
Shared variant data + sparse remaps: **60,700 bytes**, versus **232,050
bytes** for per-room tile data + original-ID keys. Dense u16 remap arrays
through each room's largest ID alone would cost **503,412 bytes**. Shared
sparse remapping is substantially smaller, not just a theoretical choice.

Tower entries 422..425 use tiles3.png, NOT tiles2.png: `drawtowermap`,
`updatetowerbackground`, and `drawtile3` select `tile + colstate*30`. These
packs hold **colstate 0**; the report also checks all 30 states, including
foreground+background combined (six nonblack colours). The scrolling renderer
uses the supplemental V6TW asset below for a shared, cycling palette. It must
not call `roompack_get()` for tower maps; use `roompack_load()` with their
actual 4,000/4,000/4,800/28,000 lengths.

Finalclass is **raw, unshifted** artwork. The final stretch's `Map::finalat` colour steps
are a palette swap at runtime: `finalpal.bin` (V6FP: u16 version 1, u16 count, then per room
u16 room id + 5 x 16 u16 palettes for final_mapcol 1..5, slot order as the V6RG palette). One-way recolouring, animated backgrounds, conditional names and
entity/platform tile changes also remain gameplay-renderer work.

## `tower.bin` — V6TW

The room-local V6RG palettes of tower entries 422..425 are intentionally
unchanged (Panic Room, Final Challenge, background, main tower). Scrolling
gameplay instead needs one consistent palette for all tower tiles and spikes.

* Header: `"V6TW"`, u16 version=1, u16 colour_states=30.
* Offset 8: 30 palettes of 16 big-endian OCS u16 words (960 bytes).
* Offset 968: 30 base tiles, each the same 40-byte layout as V6TL.
* Total: **2,168 bytes**, in any RAM. No additional chip bitmap is needed.

Slot 0 is black; slots 1..6 are the six sorted nonblack colours of the whole
colstate-0 tiles3 row. Their *roles*, not their numeric sort order, remain
fixed in the other 29 palettes. The converter verifies that each original
colour maps consistently to one colour in every other state, with identical
opacity. `validate_gfx.py` decodes all **30 states x 30 tiles** and compares
every pixel and mask against `tiles3.png`. Palette changes alone therefore
reproduce the original tower foreground's colour cycling. The runtime drops
the parallax backdrop (black), and treats map tile 0 as empty, not the opaque
background tile stored at V6TW tile 0.

## `sprites.bin`, `flipsprites.bin`, `font.bin` — V6MS

12-byte header: `"V6MS"`, u16 version=1, u16 count, u16 width, u16 height.
Frames follow in PNG grid order, left to right then top to bottom.
Each is row-major 1bpp, no row/plane padding:

* sprites/flipsprites: count=192, width=height=32, 128 bytes/frame;
  **24,588 bytes** per file.
* font: count=256, width=height=8, 8 bytes/glyph; **2,060 bytes**.
  Original default font maps ASCII directly to the grid index, not ASCII-32.

The raw sprite PNGs are **not white**: almost all populated frames are
uniformly coloured; frames 80, 93 and 95 contain multiple RGB values.
However `GraphicsResources::LoadSprites` deliberately whitens them with
`TEX_WHITE` before tinting, so alpha-only masks are correct. Alpha >=128 is
opaque. The normal sheet's **33 partial-alpha pixels (247..254)** become fully
opaque; this tiny alpha loss is explicit. Flipped sprites and font have binary
alpha; the font is genuinely white.

The blitter loader allocates two zero pad bytes beyond each file to make its
final-row word look-ahead safe. Source words are aligned; shifted mask blits
use a zero final word mask and negative source modulo. Destination pixels
under the mask are **replaced in all five planes**, not ORed with room colours.

## `teleporter.bin`, `minimap.bin`, completion banners, `ending.bin`, `elephant.bin` — V6IM

14-byte header: magic `"V6IM"`, u16 version=1, u16 kind, u16 width, u16
height, u16 frame count. Kind **0** is a 1bpp alpha mask: bit set = opaque
(alpha >= 128), bit 7 leftmost, RGB dropped because the original tints these
at runtime (teleporter like the sprites, elephant via `drawimagecol`, the
completion banners at a fixed colour). Kind **1** is 4bpp planar art: 32
bytes of 16 u16 OCS 0x0RGB words follow the header (slot 0 black, unused
slots zero) and pixels are 4-bit palette indices.

Data is frame-sequential in sheet order (left to right, top to bottom), then
row-major. **Every row is padded to a multiple of 16 pixels** (blitter word
alignment; padding bits zero), so a plane row is whole words. Planar rows are
plane-sequential per row: row 0 emits planes 0..3 back to back, then row 1,
...; plane p carries bit p of each pixel's palette index. All eight source
sheets have widths that are multiples of 16, so the padding rule currently
adds no bytes — it exists so a later odd-width image cannot misalign blits.

Measured files (emitted by `make_images.py`):

| File | Kind | Frames x WxH | Bytes | Source facts |
|---|---|---|---|---|
| `teleporter.bin` | mask | 10 x 96x96 | 11,534 | binary alpha, 2 opaque colours (0x114, 0x8AE) |
| `minimap.bin` | planar | 1 x 240x180 | 21,646 | 21 nonblack + black, **reduced to 15 + black** (same `reduce_palette()`, max cluster error 63) |
| `gamecomplete.bin`, `flipgamecomplete.bin` | mask | 1 x 320x48 | 1,934 each | single opaque colour 0xCCE |
| `levelcomplete.bin`, `fliplevelcomplete.bin` | mask | 1 x 320x48 | 1,934 each | single opaque colour 0xAAF |
| `ending.bin` | planar | 1 x 320x240 | 38,446 | own palette, 12 nonblack + black, fits unchanged |
| `elephant.bin` | mask | 1 x 464x320 | 18,574 | single opaque colour 0xE20 |

These sheets contain binary alpha only (0 or 255), so unlike sprites there is
no partial-alpha caveat; `make_images.py` refuses partial alpha instead of
guessing a threshold. The minimap reduction line: **21 -> 15 colours, max
colour error 63**. Against the original 24-bit PNGs the decoded pixels
differ by at most **69/255** (minimap, one pixel, OCS rounding + reduction
combined) and **13/255** (ending, pure OCS rounding).

## Verification / references

`make_tiles.py` checks every tile after encoding. `validate_gfx.py` separately
reads the actual emitted packs, validates all 426 metadata records and 5,525
room/tile mappings against rounded source PNG pixels (recomputing the
337/338 reduction from source), plus all **640** masks. Run it after
conversion. `make_images.py` decodes every V6IM file it writes and re-checks
all pixels (`--preview DIR` also writes decoded-back PNGs and prints the max
per-pixel error versus the originals). No bitmap_conv/GPL/generated-PNG
intermediate exists, so `check_png.py` is not applicable; these
byte-for-byte checks replace it.

`render_room.py --id N --ocs --browser --out reference.png` composites directly
from original PNGs and `rooms.pak`, never from converted files. The browser
option adds 8px borders, original-font room name and player mask tinted 0xAEE.
Without `--ocs`, original 24-bit RGB is retained. It is a **tile-only reference**,
not a screenshot of running desktop gameplay.
