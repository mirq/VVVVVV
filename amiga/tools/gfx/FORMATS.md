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

**424/426 entries fit** black + 15 nonblack tile colours. Maximum is **29
nonblack**: Lab entries **337 (105,101), Anomaly**, and **338 (106,101), Purest
Unobtainium**. There are **152 distinct exact fitting palette sets**, and one
additional 29-colour set shared by those two exceptions. This is exact-set
deduplication, not a claim about a minimum palette-set-cover solution.

`make_tiles.py` fails by default on overflow. `--allow-unsupported` is an
explicit **browser-only** mode: those records carry flag 1, no tile mappings
and an empty palette. The browser displays a warning, not inaccurate artwork.
CMake enables this option with a conspicuous configure warning; use
`-DVVV_ALLOW_UNSUPPORTED_ROOMS=OFF` to enforce the full-art gate.

**Proposed fix requiring design approval:** a deterministic, room-local
29-to-15 reduction for these two rainbow rooms, preserving each hue family
with two shades and using the remaining slots for important accents. Do not
silently apply it globally. An alternative is allocating 30 tile colours plus
two dynamic slots just in these rooms, but that breaks the binding 16+16
contract and the mono renderer's slot assumptions. Neither fix is implemented.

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
| 2 | u16 | Flags: bit 0 palette overflow/unsupported, bit 1 tower background |
| 4,6 | s16,s16 | Game room x,y; -32768,-32768 for defaults/tower maps |
| 8 | u16 | Number of sparse remap pairs |
| 10 | u16 | Actual number of nonblack OCS colours (even when unsupported) |
| 12 | 16 u16 | Room palette; slot 0 black, other colours sorted numerically; unused slots zero |
| 44 | char[40] | First literal room name, ASCII fallback `?`, max 39 chars + NUL |
| 84 | pair[count] | Each pair: u16 original tile ID, u16 V6TL variant ID |

Sparse remaps expand once per room into a bounded 1,200-entry pointer table.
This avoids a lookup search per tile and requires no per-frame allocations.
Absent mappings mean transparent black; nonpositive map tiles are skipped,
except in the tower background.

Measured build sizes: **486/388/30** tile variants; tile files **36,184 bytes**
including headers; room graphics pack **59,088 bytes**, **5,398** remap pairs.
Shared variant data + sparse remaps: **57,752 bytes**, versus **226,716 bytes**
for per-room tile data + original-ID keys. Dense u16 remap arrays through
each room's largest ID alone would cost **503,412 bytes**. Shared sparse
remapping is substantially smaller, not just a theoretical choice.

Tower entries 422..425 use tiles3.png, NOT tiles2.png: `drawtowermap`,
`updatetowerbackground`, and `drawtile3` select `tile + colstate*30`. These
packs hold **colstate 0**; the report also checks all 30 states, including
foreground+background combined (six nonblack colours). A future tower
renderer must supply cycling palettes and combine masks/backgrounds. It must
not call `roompack_get()` for tower maps; use `roompack_load()` with their
actual 4,000/4,000/4,800/28,000 lengths.

Finalclass is **raw, unshifted** artwork: `Map::changefinalcol/finalat` is not
simulated. One-way recolouring, animated backgrounds, conditional names and
entity/platform tile changes also remain gameplay-renderer work.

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

## Verification / references

`make_tiles.py` checks every tile after encoding. `validate_gfx.py` separately
reads the actual emitted packs, validates all 426 metadata records and 5,398
room/tile mappings against rounded source PNG pixels, plus all **640** masks.
Run it after conversion. No bitmap_conv/GPL/generated-PNG intermediate exists,
so `check_png.py` is not applicable; these byte-for-byte checks replace it.

`render_room.py --id N --ocs --browser --out reference.png` composites directly
from original PNGs and `rooms.pak`, never from converted files. The browser
option adds 8px borders, original-font room name and player mask tinted 0xAEE.
Without `--ocs`, original 24-bit RGB is retained. It is a **tile-only reference**,
not a screenshot of running desktop gameplay.
