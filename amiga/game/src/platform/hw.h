/* Amiga display + drawing primitives for the retained-mode renderer (see sdl_amiga.cpp).
 * 384x256x5 interleaved pages (game area at x+32, y+8), a pristine copy holding the room's tile
 * layer, a 1-plane tile-opacity mask, and dynamic colour slots 16-31. Coordinates passed to the
 * hwXxx drawing calls are GAME coordinates: x 0..319, y 0..239. */
#ifndef VVV_HW_H
#define VVV_HW_H

#include <ace/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HW_BASE_PRISTINE 0 /* frame starts as the room's tile layer */
#define HW_BASE_BLACK 1    /* frame starts black (title, menus, map) */

UBYTE hwCreate(void);   /* 0 = ok. Loads data/*.bin, creates view + pages. */
void hwDestroy(void);

/* Assets (valid after hwCreate) */
const UBYTE *hwSprites(UBYTE flipped); /* V6MS, 192 frames 32x32 */
const UBYTE *hwFont(void);             /* V6MS, hwFontCount() frames 8x8 */
const UBYTE *hwTileMask(UBYTE set);    /* V6TM (set 0..2) */
/* V6IM image by name ("teleporter", "levelcomplete", ...), or 0. */
const UBYTE *hwImage(const char *name, ULONG *size);

/* Room graphics: palette, tile variants and remap for roompack entry `id`. */
void hwSetRoom(UWORD id);
UWORD hwRoomId(void);
/* Rebuilds the pristine tile layer + opacity mask from cells (1200 entries: original tile id, 0 = none)
 * and refreshes both pages. Blanks the display for the duration. */
void hwRebuildPristine(const UWORD *cells);
/* Immutable 40-column tower map: only newly exposed scanlines are decoded on camera motion.
 * key distinguishes the two minitowers (which share the same source array). */
void hwTowerMap(const WORD *cells, UWORD rows, UWORD camera, UWORD colour, UWORD key);
void hwTowerSpikes(WORD top, WORD bottom);
void hwTowerTile(UWORD tile, WORD x, WORD y, UWORD height);
/* Four spare room pens (12..15), never dynamic pens. Returns true if the baked pattern changed. */
UBYTE hwWarpConfig(UBYTE type, UBYTE colour, UBYTE phase);

/* Frame handling */
void hwFrameBegin(UBYTE base);
UBYTE hwFrameActive(void);
void hwWaitFrame(void); /* wait for the next vertical blank */
void hwFramePresent(void);
/* flip to the other page without drawing (both pages hold the same image) */
void hwPresentUnchanged(void);
/* no flip, no palette change: just wait for the end of the frame */
void hwPresentNothing(void);
/* reset the per-frame colour slots/dim without touching the page (skipped frames) */
void hwBeginPensOnly(void);
void hwDim(UBYTE amount); /* 0..255: whole-screen fade towards black (palette scaling) */

/* Colours: returns a pen (palette index) for an RGB (8-bit channels). Valid for this frame only. */
UBYTE hwPen(UBYTE r, UBYTE g, UBYTE b);

/* Primitives. `behind` = draw only where the tile layer is transparent. */
/* two-colour vertical stripes (even/odd columns), map fog; never behind the tile layer */
/* wait until the blitter is idle (before rewriting a chip buffer a blit may still read) */
void hwBlitIdle(void);
/* this frame's colour 0 (backdrop behind the tiles) */
/* flip mode: show the pages upside down (copper, no drawing cost) */
void hwSetFlip(UBYTE on);
/* starfield as hardware sprites (bright[i] != 0: light grey); 0 = not possible, use hwStars */
/* background lines instead of stars (VVV_STAR_LINES): 0 = not possible */
UBYTE hwLineSprites(void);
UBYTE hwStarSprites(UWORD n, const WORD *xs, const WORD *ys, const UBYTE *bright);
/* baked room name: draw into the clean page, its generation, tower state, and its colour slot */
void hwDrawToPristine(UBYTE on);
UBYTE hwPristineGen(void);
UBYTE hwTowerActive(void);
UBYTE hwNameColour(UBYTE on, UBYTE r, UBYTE g, UBYTE b);
/* outlined text in one blit per plane (text pen + black outline); 0 = off the bitmap */
UBYTE hwMask2Blit(const UBYTE *text, const UBYTE *outline, UWORD rowBytes, UWORD w, UWORD h, WORD dx, WORD dy, UBYTE pen);
/* final stretch colour step 0-5 (Map::final_mapcol): swaps the room palette */
void hwFinalColour(UBYTE col);
/* 32x32 sprite frame (rows of 4 bytes) as one interleaved bob blit; 0 = off the bitmap */
UBYTE hwBobBlit(const UBYTE *mask32, WORD dx, WORD dy, UBYTE pen);
void hwBackdrop(UBYTE r, UBYTE g, UBYTE b);
void hwFillStripes(WORD x, WORD y, WORD w, WORD h, UBYTE penEven, UBYTE penOdd);
void hwFill(WORD x, WORD y, WORD w, WORD h, UBYTE pen, UBYTE behind);
void hwPixel(WORD x, WORD y, UBYTE pen, UBYTE behind);
/* n 2x2 stars at game coordinates, restored automatically at the next frame start */
void hwStars(UWORD n, const WORD *xs, const WORD *ys, const UBYTE *pens, UBYTE behind);
/* Blitter mask draw. `mask` must be in CHIP RAM, word aligned, rowBytes a multiple of 2, source
 * x offset 0 and `w` <= rowBytes*8. Returns 0 (and draws nothing) if the destination is not fully
 * inside the bitmap; the caller then falls back to hwMask. */
UBYTE hwMaskBlit(const UBYTE *mask, UWORD rowBytes, UWORD w, UWORD h, WORD dx, WORD dy, UBYTE pen, UBYTE behind);
/* word-expanded (16 px wide rows, chip) copies of the 8x8 font and tile masks for hwMaskBlit */
const UBYTE *hwFontW(void);              /* glyph g at +g*16 */
/* glyphs in font.bin (352: 0x00-0x7F, 0xA0-0x17F) */
UWORD hwFontCount(void);
const UBYTE *hwTileMaskW(UBYTE set);     /* tile t at +t*16, set 0/1 */
/* 1bpp mask (rowBytes per row), source rect srcX/srcY/w/h, integer scale >= 1. */
void hwMask(const UBYTE *mask, UWORD rowBytes, UWORD srcX, UWORD srcY, UWORD w, UWORD h,
	WORD dx, WORD dy, UBYTE scale, UBYTE pen, UBYTE behind);
/* 4bpp planar image (V6IM kind 1): rows of 4 plane words; copies colours as palette entries 0-15. */
void hwPlanar(const UBYTE *pixels, UWORD w, UWORD h, WORD dx, WORD dy);

/* Chip RAM for renderer scratch buffers (freed at hwDestroy). */
void *hwAllocChip(ULONG size);

/* Perf counters (PAL raster lines) */
ULONG hwRasterStamp(void);
UWORD hwRasterDelta(ULONG start);
ULONG hwChipFree(void);
ULONG hwOtherFree(void);

#ifdef __cplusplus
}
#endif

#endif
