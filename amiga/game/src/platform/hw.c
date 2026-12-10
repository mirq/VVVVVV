/* Amiga display + drawing primitives. See hw.h. Design notes:
 *  - Two interleaved 384x256x5 pages (ACE simple buffer, copper double buffering) and a pristine
 *    bitmap holding the current room's tile layer (palette entries 0-15, bitplane 4 = 0).
 *  - Everything else the game draws is a 1bpp mask or a filled rectangle painted in one pen of the
 *    dynamic colour slots 16-31 (plane 4 = 1), so all five planes of the covered pixels are replaced.
 *  - Each draw on a page records a dirty rectangle; at the start of the next frame on that page the
 *    rectangles are restored from the pristine layer (or cleared when the frame base is black).
 *  - "behind" draws (starfield, lab boxes: drawn before the game copies the foreground layer) are
 *    only painted where the tile-opacity mask is clear.
 * Binary files are decoded bytewise (big-endian). */
#include <stdlib.h>
#include <ace/types.h>
#include <ace/managers/system.h>
#include <ace/managers/memory.h>
#include <ace/managers/log.h>
#include <ace/managers/timer.h>
#include <ace/managers/blit.h>
#include <ace/managers/copper.h>
#include <ace/managers/key.h>
#include <ace/managers/joy.h>
#include <ace/managers/viewport/simplebuffer.h>
#include <ace/utils/disk_file.h>
#include <proto/exec.h>
#include <string.h>
#include <bartman/gcc8_c_support.h>
#include "hw.h"

#define WIDTH 384
#define HEIGHT 256
#define MARGIN 32
#define BPP 5
#define PLANE_ROW (WIDTH / 8)
#define STRIDE (PLANE_ROW * BPP)
/* y * STRIDE and y * PLANE_ROW as tables: a variable 32-bit multiply is a __mulsi3 call
 * (hundreds of cycles) on the 68000, and paintByte runs per byte painted. */
static ULONG s_rowOffs[HEIGHT];
static UWORD s_maskOffs[HEIGHT];
#define ROW(y) s_rowOffs[(y)]
#define MROW(y) s_maskOffs[(y)]
#define TILE_LIMIT 1200
#define RG_FIXED 84
#define MAX_DIRTY 256
#define GAME_W 320
#define GAME_H 240

typedef struct {
	UBYTE *data;
	ULONG size;
} Asset;

typedef struct {
	UWORD xw0, xw1, y0, y1; /* word columns (inclusive) and rows [y0,y1) in bitmap coordinates */
} Dirty;

#define MAX_STARS 64
typedef struct {
	tBitMap *bm;
	Dirty dirty[MAX_DIRTY];
	UWORD nDirty;
	/* stars drawn on this page: byte offset of the top-left byte (row 0); restored with the
	 * byte to its right, for 2 rows x 5 planes */
	ULONG starOffs[MAX_STARS];
	UWORD nStars;
	UBYTE full;  /* whole page must be restored */
	UBYTE base;  /* HW_BASE_* of the last frame drawn on it */
	UBYTE gen;   /* pristine generation it was last refreshed from */
} Page;

static tView *s_view;
static tVPort *s_vport;
static tSimpleBufferManager *s_buffer;
static tBitMap *s_pristine;
static UBYTE *s_tmask; /* 1 plane, HEIGHT rows x PLANE_ROW bytes, chip */
static Page s_pages[2];
static Page *s_page;   /* page being drawn this frame */
static UBYTE s_frameActive, s_gen = 1;
static Asset s_gfx, s_tiles[3], s_tmasks[3], s_sprites[2], s_font, s_images[10], s_tower, s_finalPal;
/* final stretch colour step wanted (Map::final_mapcol, 0 = the room's own colours) */
static UBYTE s_finalCol;
static const char *const s_imageNames[10] = {"teleporter", "levelcomplete", "minimap", "elephant",
	"gamecomplete", "fliplevelcomplete", "flipgamecomplete", "ending", "", ""};
static UBYTE *s_fontW, *s_tileW[2]; /* chip, word-expanded masks */
static UWORD s_fontCount; /* glyphs in font.bin */
static const UBYTE *s_record;
static UWORD s_roomId;
static const UBYTE *s_tilePtr[TILE_LIMIT];
static UWORD s_roomPal[16];
static UWORD s_dynPal[16];
static UBYTE s_nDyn;
/* dynamic slots holding the sprite stars' colours this frame (bits 1,2,5,6 = COLOR17/18/21/22) */
static UWORD s_starSlots;
/* COLOR31 holds the baked room name's (glowing) colour while the clean page carries it */
static UBYTE s_nameOn;
#define RESERVED_SLOTS ((UWORD)(s_starSlots | (s_nameOn ? 0x8000u : 0u)))
static UBYTE s_dim;
static UBYTE s_minterm[2][2]; /* [penbit][behind] -> blitter minterm */
static UBYTE s_ready;
static ULONG s_chipBefore, s_otherBefore;
static UBYTE s_warpType, s_warpColour, s_warpPhase;
static UBYTE s_towerValid;
static const WORD *s_towerSource;
static UWORD s_towerRows, s_towerCamera, s_towerKey;

static UWORD be16(const UBYTE *p) {
	return ((UWORD)p[0] << 8) | p[1];
}
static ULONG be32(const UBYTE *p) {
	return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3];
}

static UBYTE loadAsset(Asset *asset, const char *path, ULONG flags) {
	tFile *file = diskFileOpen(path, DISK_FILE_MODE_READ, 1);
	if(!file) {
		return 0;
	}
	LONG size = fileGetSize(file);
	if(size <= 0) {
		fileClose(file);
		return 0;
	}
	asset->size = (ULONG)size;
	/* two zero bytes of slack: shifted mask look-ahead reads one byte past the end */
	asset->data = memAlloc(asset->size + 2, flags | MEMF_CLEAR);
	if(!asset->data) {
		fileClose(file);
		return 0;
	}
	ULONG read = fileReadBytes(file, asset->data, asset->size);
	fileClose(file);
	return read == asset->size;
}
static void freeAsset(Asset *asset) {
	if(asset->data) {
		memFree(asset->data, asset->size + 2);
	}
	asset->data = 0;
}

/* per-frame profiling (raster lines spent in each primitive) */
ULONG g_hwProf[6]; /* 0 begin, 1 present, 2 fill, 3 mask, 4 rebuild, 5 other */
/* Per-primitive timing (VVV_HW_PROF): costs a raster read per call, so it is off by default. */
#ifdef VVV_HW_PROF
#define PROF_T0() ULONG t0 = hwRasterStamp()
#define PROF_ADD(i) (g_hwProf[i] += hwRasterDelta(t0))
#else
#define PROF_T0() do { } while(0)
#define PROF_ADD(i) do { } while(0)
#endif
UWORD g_hwProfN[3];
/* per frame: full restores/clears, dirty rects restored, page base switches */
UWORD g_hwFull, g_hwRects, g_hwBaseSwitch, g_hwBegins, g_hwWaitLines;


ULONG hwRasterStamp(void) {
	UWORD before, after, y;
	do {
		before = g_sTimerManager.uwFrameCounter;
		y = getRayPos().bfPosY;
		after = g_sTimerManager.uwFrameCounter;
	} while(before != after || y < 8);
	return (ULONG)after * 312 + y;
}
UWORD hwRasterDelta(ULONG start) {
	ULONG end = hwRasterStamp();
	return (UWORD)(end >= start ? end - start : 65536UL * 312 - start + end);
}
ULONG hwChipFree(void) { return AvailMem(MEMF_CHIP); }
ULONG hwOtherFree(void) { return AvailMem(MEMF_ANY) - AvailMem(MEMF_CHIP); }

/* ------------------------------------------------------------------ assets */

const UBYTE *hwSprites(UBYTE flipped) { return s_sprites[flipped & 1].data; }
const UBYTE *hwFont(void) { return s_font.data; }
const UBYTE *hwFontW(void) { return s_fontW; }
UWORD hwFontCount(void) { return s_fontCount; }
const UBYTE *hwTileMaskW(UBYTE set) { return s_tileW[set & 1]; }
void hwBlitIdle(void) { blitWait(); }
const UBYTE *hwTileMask(UBYTE set) { return s_tmasks[set % 3].data; }
const UBYTE *hwImage(const char *name, ULONG *size) {
	for(UBYTE i = 0; i < 8; ++i) {
		if(s_images[i].data && !strcmp(s_imageNames[i], name)) {
			if(size) {
				*size = s_images[i].size;
			}
			return s_images[i].data;
		}
	}
	return 0;
}

static UBYTE s_ocsLevel[256];
static void hwWaitFlip(void);
/* backdrop colour for this frame (a full-screen fill behind the tiles, e.g. the lab's): colour
 * register 0 instead of a full-screen blit; -1 = the room's black */
static WORD s_backdrop = -1;
void hwBackdrop(UBYTE r, UBYTE g, UBYTE b) {
	s_backdrop = (WORD)((s_ocsLevel[r] << 8) | (s_ocsLevel[g] << 4) | s_ocsLevel[b]);
}
static volatile UBYTE s_flipPending;
/* Starfield in hardware sprites (channels 0-3): free to display, behind the playfield (shows
 * through colour 0). Double-buffered lists; the vertical-blank handler points the sprite DMA at
 * the list of the page on screen. */
#define SPR_CH 4
#define SPR_PER_CH 48
#define SPR_WORDS 470 /* stars: SPR_PER_CH * 6 + 2 = 290; lines: 2 + 230 * 2 + 2 = 464 */
static UWORD *s_sprBuf[2][SPR_CH], *s_sprBlank;
static UBYTE s_sprBack, s_sprReady;
static UBYTE s_sprMode[2]; /* buffer content: 0 star segments, 1/2 line data (flip off/on) */
static volatile UBYTE s_sprShow = 0xFF, s_sprNext = 0xFF;
/* Flip mode: the whole picture upside down, as the original's final vertical flip. The display
 * starts at the page's last row and a negative modulo walks the rows upwards: no drawing cost.
 * The game area (rows 8-247 of 256) maps onto itself. */
static UBYTE s_displayFlip;
void hwSetFlip(UBYTE on) { s_displayFlip = on ? 1 : 0; }
static void applyFlip(void); /* a flip is queued for the next vertical blank */
static UWORD s_palNext[32];          /* colours the vertical-blank handler writes with it */

/* ------------------------------------------------------------------ blitter helpers */

/* minterm for D = f(A,B,C); A = shape (constant 1 + word masks), B = tile opacity, C = destination */
static UBYTE makeMinterm(UBYTE penBit, UBYTE behind) {
	UBYTE m = 0;
	for(UBYTE idx = 0; idx < 8; ++idx) {
		UBYTE a = (idx >> 2) & 1, b = (idx >> 1) & 1, c = idx & 1;
		UBYTE d;
		if(behind) {
			UBYTE cover = a && !b;
			d = penBit ? (c | cover) : (c && !cover);
		}
		else {
			d = a ? penBit : c;
		}
		m |= d << idx;
	}
	return m;
}

static void clearBitmapRect(tBitMap *bm, UWORD xw0, UWORD xw1, UWORD y0, UWORD y1) {
	/* interleaved: rows*depth lines of (xw1-xw0+1) words; BLTSIZE height <= 1024 lines */
	UWORD words = xw1 - xw0 + 1;
	UWORD rows = y1 - y0;
	while(rows) {
		UWORD chunk = rows > 200 ? 200 : rows;
		blitWait();
		g_pCustom->bltcon0 = USED | 0x00;
		g_pCustom->bltcon1 = 0;
		g_pCustom->bltafwm = g_pCustom->bltalwm = 0xFFFF;
		g_pCustom->bltdmod = PLANE_ROW - 2 * words;
		g_pCustom->bltdpt = bm->Planes[0] + ROW(y0) + xw0 * 2;
		/* one blit covers chunk rows * BPP interleaved lines */
		g_pCustom->bltsize = ((chunk * BPP) << 6) | words;
		y0 += chunk;
		rows -= chunk;
	}
}

static void copyRect(tBitMap *src, tBitMap *dst, UWORD xw0, UWORD xw1, UWORD y0, UWORD y1) {
	UWORD words = xw1 - xw0 + 1;
	UWORD rows = y1 - y0;
	while(rows) {
		UWORD chunk = rows > 200 ? 200 : rows;
		blitWait();
		g_pCustom->bltcon0 = USEA | USED | 0xF0; /* D = A */
		g_pCustom->bltcon1 = 0;
		g_pCustom->bltafwm = g_pCustom->bltalwm = 0xFFFF;
		g_pCustom->bltamod = g_pCustom->bltdmod = PLANE_ROW - 2 * words;
		g_pCustom->bltapt = src->Planes[0] + ROW(y0) + xw0 * 2;
		g_pCustom->bltdpt = dst->Planes[0] + ROW(y0) + xw0 * 2;
		g_pCustom->bltsize = ((chunk * BPP) << 6) | words;
		y0 += chunk;
		rows -= chunk;
	}
}

/* ------------------------------------------------------------------ pages / dirty rects */

static Page *pageOf(tBitMap *bm) {
	return s_pages[0].bm == bm ? &s_pages[0] : &s_pages[1];
}

static void addDirty(WORD x0, WORD y0, WORD x1, WORD y1) {
	/* bitmap pixel coordinates, [x0,x1) x [y0,y1) */
	if(x0 < 0) x0 = 0;
	if(y0 < 0) y0 = 0;
	if(x1 > WIDTH) x1 = WIDTH;
	if(y1 > HEIGHT) y1 = HEIGHT;
	if(x1 <= x0 || y1 <= y0 || s_page->full) {
		return;
	}
	UWORD xw0 = x0 >> 4, xw1 = (x1 - 1) >> 4;
	/* merge with a recent rectangle when it overlaps or touches */
	UWORD from = s_page->nDirty > 6 ? s_page->nDirty - 6 : 0;
	for(UWORD i = s_page->nDirty; i-- > from;) {
		Dirty *d = &s_page->dirty[i];
		if(xw0 <= (UWORD)(d->xw1 + 1) && xw1 + 1 >= d->xw0 && y0 <= (WORD)d->y1 && y1 >= (WORD)d->y0) {
			UWORD nx0 = xw0 < d->xw0 ? xw0 : d->xw0, nx1 = xw1 > d->xw1 ? xw1 : d->xw1;
			UWORD ny0 = y0 < (WORD)d->y0 ? y0 : d->y0, ny1 = y1 > (WORD)d->y1 ? y1 : d->y1;
			/* avoid blowing up: only merge when the union stays reasonably tight */
			/* word columns <= 24 and rows <= 256: 16x16 multiplies (mulu.w), not __mulsi3 */
			ULONG areaNew = (ULONG)(UWORD)(nx1 - nx0 + 1) * (UWORD)(ny1 - ny0);
			ULONG areaOld = (ULONG)(UWORD)(d->xw1 - d->xw0 + 1) * (UWORD)(d->y1 - d->y0) +
				(ULONG)(UWORD)(xw1 - xw0 + 1) * (UWORD)(y1 - y0);
			if(areaNew <= areaOld * 2) {
				d->xw0 = nx0; d->xw1 = nx1; d->y0 = ny0; d->y1 = ny1;
				return;
			}
		}
	}
	if(s_page->nDirty >= MAX_DIRTY) {
		s_page->full = 1;
		return;
	}
	Dirty *d = &s_page->dirty[s_page->nDirty++];
	d->xw0 = xw0; d->xw1 = xw1; d->y0 = y0; d->y1 = y1;
}

void hwFrameBegin(UBYTE base) {
	PROF_T0();
	s_backdrop = -1;
	hwWaitFlip(); /* the back page is still on screen until the queued flip happens */
	tBitMap *bm = s_buffer->pBack;
	s_page = pageOf(bm);
	++g_hwBegins;
	if(s_page->base != base) {
		++g_hwBaseSwitch;
	}
	g_hwRects += s_page->nDirty;
	if(base == HW_BASE_PRISTINE) {
		if(s_page->full || s_page->base != HW_BASE_PRISTINE || s_page->gen != s_gen) {
			++g_hwFull;
			copyRect(s_pristine, bm, 0, WIDTH / 16 - 1, 0, HEIGHT);
		}
		else {
			blitWait();
			{
				const UBYTE *ps = s_pristine->Planes[0];
				UBYTE *pd = bm->Planes[0];
				for(UWORD i = 0; i < s_page->nStars; ++i) {
					ULONG o = s_page->starOffs[i];
					for(UWORD r = 0; r < 2 * BPP; ++r, o += PLANE_ROW) {
						pd[o] = ps[o];
						pd[o + 1] = ps[o + 1];
					}
				}
			}
			for(UWORD i = 0; i < s_page->nDirty; ++i) {
				Dirty *d = &s_page->dirty[i];
				UWORD words = d->xw1 - d->xw0 + 1, rows = d->y1 - d->y0;
				if(words <= 3 && rows <= 24) {
					/* small (stars, glyph rows, sprites' edges): a CPU copy is cheaper than a blit
					 * setup per plane; interleaved rows are STRIDE apart, planes PLANE_ROW apart */
					ULONG offs = ROW(d->y0) + d->xw0 * 2;
					const UWORD *src = (const UWORD *)(s_pristine->Planes[0] + offs);
					UWORD *dst = (UWORD *)(bm->Planes[0] + offs);
					for(UWORD r = 0; r < rows * BPP; ++r) {
						for(UWORD w = 0; w < words; ++w) {
							dst[w] = src[w];
						}
						src += PLANE_ROW / 2;
						dst += PLANE_ROW / 2;
					}
				}
				else {
					copyRect(s_pristine, bm, d->xw0, d->xw1, d->y0, d->y1);
				}
			}
		}
	}
	else {
		if(s_page->full || s_page->base != HW_BASE_BLACK) {
			++g_hwFull;
			clearBitmapRect(bm, 0, WIDTH / 16 - 1, 0, HEIGHT);
		}
		else {
			for(UWORD i = 0; i < s_page->nDirty; ++i) {
				Dirty *d = &s_page->dirty[i];
				clearBitmapRect(bm, d->xw0, d->xw1, d->y0, d->y1);
			}
		}
	}
	s_page->nDirty = 0;
	s_page->nStars = 0;
	s_page->full = 0;
	s_page->base = base;
	s_page->gen = s_gen;
	s_nDyn = 0;
	s_starSlots = 0;
	s_sprReady = 0;
	s_dim = 0;
	s_frameActive = 1;
	PROF_ADD(0);
}

UBYTE hwFrameActive(void) { return s_frameActive; }
void hwWaitFrame(void) { vPortWaitForEnd(s_vport); }

static UWORD dimWord(UWORD c) {
	if(!s_dim) {
		return c;
	}
	UWORD k = 255 - s_dim;
	UWORD r = (((c >> 8) & 15) * k + 127) / 255, g = (((c >> 4) & 15) * k + 127) / 255, b = ((c & 15) * k + 127) / 255;
	return (r << 8) | (g << 4) | b;
}

void hwDim(UBYTE amount) { s_dim = amount; }

static UWORD warpColour(UWORD slot) {
	/* Dark cyan/red/purple/blue/yellow/green/grey, like the source warp backgrounds.
	 * Four phase pens make the baked bands appear to travel; tile/sprite pens stay fixed. */
	static const UWORD bright[7] = {0x122, 0x211, 0x212, 0x112, 0x221, 0x121, 0x222};
	return ((slot + s_warpPhase) & 3) < 2 ? 0x111 : bright[s_warpColour];
}

/* Start of a frame that will not be drawn (static-frame skipping): only the per-frame colour
 * state is reset, so hwPen() hands out the same slots as when the pages were drawn. */
void hwBeginPensOnly(void) {
	s_backdrop = -1;
	s_nDyn = 0;
	s_starSlots = 0;
	s_sprReady = 0;
	s_dim = 0;
}

/* A skipped frame that turned out to differ: keep showing the current page with its palette
 * (the colour slots of the new frame may not match it) and only keep the frame pacing. */
void hwPresentNothing(void) {
	if(s_flipPending) {
		hwWaitFlip();
		return;
	}
	ULONG w0 = hwRasterStamp();
	vPortWaitForEnd(s_vport);
	g_hwWaitLines = hwRasterDelta(w0);
}

/* Flip without drawing a new frame: both pages already hold the same image (see the
 * static-frame skipping in sdl_amiga.cpp). Palette and dirty bookkeeping stay as they were. */
void hwPresentUnchanged(void) {
	s_frameActive = 1;
	hwFramePresent();
}

/* ---- deferred flip ----
 * hwFramePresent() queues the page flip (ACE swaps the copper list; the hardware picks it up
 * at the next vertical blank) and the palette, and returns at once: the next tick's logic
 * runs while the old page is still on screen. The vertical-blank handler writes the queued
 * colours (so page and colours change in the same blank) and clears s_flipPending.
 * hwWaitFlip() must be called before anything draws into a page or touches the copper list
 * again. */

static void vblankHandler(
	REGARG(volatile tCustom *pCustom, "a0"), REGARG(volatile void *pData, "a1")
) {
	(void)pData;
	if(s_flipPending) {
		for(UBYTE i = 0; i < 32; ++i) {
			pCustom->color[i] = s_palNext[i];
		}
		s_sprShow = s_sprNext;
		s_flipPending = 0;
	}
	if(s_sprBlank) {
		/* sprite DMA pointers advance while displaying: set them again every frame */
		const UBYTE show = s_sprShow;
		for(UBYTE c = 0; c < 8; ++c) {
			pCustom->sprpt[c] = (show != 0xFF && c < SPR_CH) ? (APTR)s_sprBuf[show][c] : (APTR)s_sprBlank;
		}
	}
}

static void hwWaitFlip(void) {
	if(!s_flipPending) {
		return;
	}
	ULONG w0 = hwRasterStamp();
	while(s_flipPending) {
	}
	g_hwWaitLines += hwRasterDelta(w0);
}

void hwFramePresent(void) {
	if(!s_frameActive) {
		return;
	}
	PROF_T0();
	hwWaitFlip();
	for(UBYTE i = 0; i < 16; ++i) {
		UWORD room = dimWord(s_warpType && i >= 12 ? warpColour(i - 12) :
			(i == 0 && s_backdrop >= 0) ? (UWORD)s_backdrop : s_roomPal[i]);
		UWORD dyn = dimWord((i < s_nDyn || (RESERVED_SLOTS >> i) & 1) ? s_dynPal[i] : 0);
		s_vport->pPalette[i] = room;
		s_vport->pPalette[16 + i] = dyn;
		s_palNext[i] = room;
		s_palNext[16 + i] = dyn;
	}
	blitWait();
	g_hwWaitLines = 0;
	viewProcessManagers(s_view);
	applyFlip();
	copProcessBlocks();
	if(s_sprReady) {
		s_sprNext = s_sprBack;
		s_sprBack ^= 1;
	}
	else {
		s_sprNext = 0xFF;
	}
	s_flipPending = 1;
	s_frameActive = 0;
	PROF_ADD(1);
}

/* Rewrite the simple buffer's copper block after simpleBufferProcess(): modulos [2,3], shift [4]
 * and the plane pointers of the page just finished (now pFront) for the current flip state. */
static void applyFlip(void) {
	tCopBlock *pBlock = s_buffer->pCopBlock;
	tCopList *pCopList = s_view->pCopList;
	if(!pBlock) {
		return;
	}
	const tBitMap *bm = s_buffer->pFront;
	const UWORD fetch = GAME_W / 8;
	const ULONG offs = (MARGIN / 16) * 2 + (s_displayFlip ? (ULONG)(HEIGHT - 1) * bm->BytesPerRow : 0);
	const UWORD mod = s_displayFlip ? (UWORD)(-(WORD)(bm->BytesPerRow + fetch)) : (UWORD)(bm->BytesPerRow - fetch);
	pBlock->uwCurrCount = 2;
	copMove(pCopList, pBlock, &g_pCustom->bpl1mod, mod);
	copMove(pCopList, pBlock, &g_pCustom->bpl2mod, mod);
	copMove(pCopList, pBlock, &g_pCustom->bplcon1, 0);
	for(UBYTE i = 0; i < BPP; ++i) {
		ULONG a = (ULONG)bm->Planes[i] + offs;
		copMove(pCopList, pBlock, &g_pBplFetch[i].uwHi, a >> 16);
		copMove(pCopList, pBlock, &g_pBplFetch[i].uwLo, a & 0xFFFF);
	}
}

/* ------------------------------------------------------------------ colours */

/* 8-bit channel -> nearest OCS 4-bit level ((c + 8) / 17), as a table: 3 divides per pen
 * lookup were __divsi3 calls (s_ocsLevel is declared above) */
UBYTE hwPen(UBYTE r, UBYTE g, UBYTE b) {
	UWORD rgb = (UWORD)((s_ocsLevel[r] << 8) | (s_ocsLevel[g] << 4) | s_ocsLevel[b]);
	for(UBYTE i = 0; i < (s_warpType ? 12 : 16); ++i) {
		if(s_roomPal[i] == rgb) {
			return i;
		}
	}
	for(UBYTE i = 0; i < 16; ++i) {
		if((i < s_nDyn || (RESERVED_SLOTS >> i) & 1) && s_dynPal[i] == rgb) {
			return 16 + i;
		}
	}
	while(s_nDyn < 16 && ((RESERVED_SLOTS >> s_nDyn) & 1)) {
		++s_nDyn; /* sprite star colours */
	}
	if(s_nDyn < 16) {
		s_dynPal[s_nDyn] = rgb;
		return 16 + s_nDyn++;
	}
	/* out of slots: nearest existing colour */
	ULONG best = 0xFFFFFFFF;
	UBYTE bestPen = 16;
	for(UBYTE i = 0; i < 32; ++i) {
		if(s_warpType && i >= 12 && i < 16) continue;
		UWORD c = i < 16 ? s_roomPal[i] : s_dynPal[i - 16];
		WORD dr = (WORD)((c >> 8) & 15) - (WORD)((rgb >> 8) & 15);
		WORD dg = (WORD)((c >> 4) & 15) - (WORD)((rgb >> 4) & 15);
		WORD db = (WORD)(c & 15) - (WORD)(rgb & 15);
		ULONG d = (ULONG)(dr * dr + dg * dg + db * db);
		if(d < best) {
			best = d;
			bestPen = i;
		}
	}
	return bestPen;
}

/* ------------------------------------------------------------------ primitives */

static inline void applyPen(UBYTE *d[BPP], UBYTE pen, UBYTE m) {
	for(UBYTE p = 0; p < BPP; ++p) {
		if(pen & (1 << p)) {
			*d[p] |= m;
		}
		else {
			*d[p] &= (UBYTE)~m;
		}
	}
}

/* paint mask byte m at bitmap row y, byte column bx, honouring "behind" */
static inline void paintByte(UWORD y, UWORD bx, UBYTE m, UBYTE pen, UBYTE behind) {
	if(behind) {
		m &= (UBYTE)~s_tmask[MROW(y) + bx];
	}
	if(!m) {
		return;
	}
	UBYTE *row = s_page->bm->Planes[0] + ROW(y) + bx;
	if(pen & 1) row[0] |= m; else row[0] &= (UBYTE)~m;
	if(pen & 2) row[PLANE_ROW] |= m; else row[PLANE_ROW] &= (UBYTE)~m;
	if(pen & 4) row[2 * PLANE_ROW] |= m; else row[2 * PLANE_ROW] &= (UBYTE)~m;
	if(pen & 8) row[3 * PLANE_ROW] |= m; else row[3 * PLANE_ROW] &= (UBYTE)~m;
	if(pen & 16) row[4 * PLANE_ROW] |= m; else row[4 * PLANE_ROW] &= (UBYTE)~m;
}

static void fillCpu(WORD bx0, WORD by0, WORD bx1, WORD by1, UBYTE pen, UBYTE behind) {
	blitWait();
	for(WORD y = by0; y < by1; ++y) {
		for(WORD byteX = bx0 >> 3; byteX <= (bx1 - 1) >> 3; ++byteX) {
			WORD s = bx0 - byteX * 8, e = bx1 - byteX * 8;
			if(s < 0) s = 0;
			if(e > 8) e = 8;
			UBYTE cov = (UBYTE)((0xFF >> s) & ~(0xFF >> e));
			paintByte((UWORD)y, (UWORD)byteX, cov, pen, behind);
		}
	}
}

/* masked fill of word columns [xw0, xw0 + words) (edge masks first/last), rows by0..by0+h */
static void fillBlitMasked(UWORD xw0, UWORD words, UWORD first, UWORD last, WORD by0, UWORD h, UBYTE pen, UBYTE behind) {
	ULONG offs = ROW(by0) + xw0 * 2;
	while(h) {
		UWORD chunk = h > 1000 ? 1000 : h;
		for(UBYTE p = 0; p < BPP; ++p) {
			UBYTE bit = (pen >> p) & 1;
			blitWait();
			g_pCustom->bltcon0 = USEC | USED | (behind ? USEB : 0) | s_minterm[bit][behind];
			g_pCustom->bltcon1 = 0;
			g_pCustom->bltafwm = first;
			g_pCustom->bltalwm = last;
			g_pCustom->bltadat = 0xFFFF;
			g_pCustom->bltbdat = bit ? 0xFFFF : 0;
			g_pCustom->bltcmod = g_pCustom->bltdmod = STRIDE - 2 * words;
			g_pCustom->bltbmod = PLANE_ROW - 2 * words;
			g_pCustom->bltbpt = s_tmask + MROW(by0) + xw0 * 2;
			g_pCustom->bltcpt = g_pCustom->bltdpt = s_page->bm->Planes[p] + offs;
			g_pCustom->bltsize = (chunk << 6) | words;
		}
		/* NOTE: the interleaved destination advances STRIDE per row; the next chunk starts below */
		by0 += chunk;
		offs += (ULONG)chunk * STRIDE;
		h -= chunk;
	}
}

/* whole words, not behind the tiles: D only (no read of the page). Black (and pen 31) is one
 * blit over all five interleaved planes, the other pens one blit per plane. */
static void fillBlitWords(UWORD xw0, UWORD words, WORD by0, UWORD h, UBYTE pen) {
	ULONG offs = ROW(by0) + xw0 * 2;
	if(pen == 0 || pen == (1 << BPP) - 1) {
		const UWORD value = pen ? 0xFF : 0x00;
		while(h) {
			UWORD chunk = h > 200 ? 200 : h; /* chunk * BPP rows <= 1024 */
			blitWait();
			g_pCustom->bltcon0 = USED | value;
			g_pCustom->bltcon1 = 0;
			g_pCustom->bltdmod = PLANE_ROW - 2 * words;
			g_pCustom->bltdpt = s_page->bm->Planes[0] + offs;
			g_pCustom->bltsize = ((chunk * BPP) << 6) | words;
			offs += (ULONG)chunk * STRIDE;
			h -= chunk;
		}
		return;
	}
	while(h) {
		UWORD chunk = h > 1000 ? 1000 : h;
		for(UBYTE p = 0; p < BPP; ++p) {
			blitWait();
			g_pCustom->bltcon0 = USED | (((pen >> p) & 1) ? 0xFF : 0x00);
			g_pCustom->bltcon1 = 0;
			g_pCustom->bltdmod = STRIDE - 2 * words;
			g_pCustom->bltdpt = s_page->bm->Planes[p] + offs;
			g_pCustom->bltsize = (chunk << 6) | words;
		}
		offs += (ULONG)chunk * STRIDE;
		h -= chunk;
	}
}

static void fillBlit(WORD bx0, WORD by0, WORD bx1, WORD by1, UBYTE pen, UBYTE behind) {
	UWORD xw0 = bx0 >> 4, xw1 = (bx1 - 1) >> 4, words = xw1 - xw0 + 1;
	UWORD first = 0xFFFF >> (bx0 & 15);
	UWORD lastBits = bx1 - xw1 * 16; /* 1..16 pixels used in the last word */
	UWORD last = (UWORD)(0xFFFF << (16 - lastBits));
	UWORD h = by1 - by0;
	if(!behind && words >= 3) {
		/* partial edge words keep the masked (read-modify-write) blit, the rest is D only */
		const UWORD left = first != 0xFFFF, right = last != 0xFFFF;
		const UWORD mid = words - left - right;
		if(left) fillBlitMasked(xw0, 1, first, 0xFFFF, by0, h, pen, 0);
		if(right) fillBlitMasked(xw1, 1, 0xFFFF, last, by0, h, pen, 0);
		fillBlitWords(xw0 + left, mid, by0, h, pen);
		return;
	}
	fillBlitMasked(xw0, words, first, last, by0, h, pen, behind);
}

/* 2x2 stars (Graphics::drawbackground case 1) in one tight loop; positions are kept per page
 * and restored from the pristine layer at the next frame start (no dirty rectangles). */
/* 2x2 stars as sprite segments: n stars at game x/y, bright[i] = light grey. Returns 0 when the
 * sprites cannot be used this frame (buffers missing, or the colour slots are already taken),
 * the caller then draws them with hwStars. */
/* Background lines (VVV_STAR_LINES, instead of the starfield): four 2-pixel vertical lines on
 * sprites 0-3 over the game area, sliding left at different speeds behind the playfield. The
 * line data is written once per buffer; each frame only the two control words change. */
UBYTE hwLineSprites(void) {
	if(!s_frameActive || !s_sprBlank) {
		return 0;
	}
	static const UBYTE slots[4] = {1, 2, 5, 6};
	for(UBYTE k = 0; k < 4; ++k) {
		if(slots[k] < s_nDyn) {
			return 0;
		}
	}
	s_starSlots = (1 << 1) | (1 << 2) | (1 << 5) | (1 << 6);
	s_dynPal[1] = s_dynPal[5] = 0x222;
	s_dynPal[2] = s_dynPal[6] = 0x555;
	/* game rows 0..229 (the room-name bar below stays clear), mirrored in flip mode */
	const WORD top = (WORD)s_view->ubPosY + (WORD)s_vport->uwOffsY;
	WORD r0 = 8, r1 = 8 + 229;
	if(s_displayFlip) {
		WORD a = (HEIGHT - 1) - r1, b = (HEIGHT - 1) - r0;
		r0 = a; r1 = b;
	}
	const UWORD vstart = (UWORD)(top + r0), vstop = (UWORD)(top + r1 + 1), lines = (UWORD)(r1 - r0 + 1);
	const UBYTE mode = s_displayFlip ? 2 : 1;
	if(s_sprMode[s_sprBack] != mode) {
		for(UBYTE c = 0; c < SPR_CH; ++c) {
			UWORD *p = s_sprBuf[s_sprBack][c] + 2;
			/* channels 0/1: dim (colour 1 = COLOR17/21), 2/3: bright (colour 2 = COLOR18/22) */
			const UWORD a = c < 2 ? 0xC000 : 0, b = c < 2 ? 0 : 0xC000;
			for(UWORD i = 0; i < lines; ++i) {
				*p++ = a;
				*p++ = b;
			}
			*p++ = 0;
			*p = 0;
		}
		s_sprMode[s_sprBack] = mode;
	}
	static WORD s_lineX[SPR_CH] = {40, 120, 200, 280};
	static const BYTE s_lineSpeed[SPR_CH] = {1, 2, 3, 4};
	for(UBYTE c = 0; c < SPR_CH; ++c) {
		WORD x = (WORD)(s_lineX[c] - s_lineSpeed[c]);
		if(x < 0) x += GAME_W;
		s_lineX[c] = x;
		const UWORD h = (UWORD)(128 + x);
		UWORD *p = s_sprBuf[s_sprBack][c];
		p[0] = (UWORD)(((vstart & 0xFF) << 8) | ((h >> 1) & 0xFF));
		p[1] = (UWORD)(((vstop & 0xFF) << 8) | ((vstart >> 8) & 1) << 2 | ((vstop >> 8) & 1) << 1 | (h & 1));
	}
	s_sprReady = 1;
	return 1;
}

UBYTE hwStarSprites(UWORD n, const WORD *xs, const WORD *ys, const UBYTE *bright) {
	if(!s_frameActive || !s_sprBlank) {
		return 0;
	}
	/* COLOR17/18 (sprites 0/1) and COLOR21/22 (sprites 2/3) */
	static const UBYTE slots[4] = {1, 2, 5, 6};
	for(UBYTE k = 0; k < 4; ++k) {
		if(slots[k] < s_nDyn) {
			return 0;
		}
	}
	s_starSlots = (1 << 1) | (1 << 2) | (1 << 5) | (1 << 6);
	s_dynPal[1] = s_dynPal[5] = 0x222;
	s_dynPal[2] = s_dynPal[6] = 0x555;
	/* order by screen line: the stars keep their line and only move sideways, so last frame's
	 * order is kept and re-sorted (nearly sorted: about one compare per star). Stars that are
	 * off the game area get the line 0x7FFF and are skipped. */
	static UBYTE s_order[64];
	static UWORD s_orderN;
	WORD line[64];
	if(n > 64) n = 64;
	const WORD top = (WORD)s_view->ubPosY + (WORD)s_vport->uwOffsY;
	for(UWORD i = 0; i < n; ++i) {
		/* rows 230+ are the room-name bar: an opaque black fill in the original, colour 0 here,
		 * which sprites would show through */
		if(xs[i] < 0 || xs[i] > GAME_W - 2 || ys[i] < 0 || ys[i] > 228) {
			line[i] = 0x7FFF;
			continue;
		}
		WORD row = ys[i] + 8;
		if(s_displayFlip) {
			row = (HEIGHT - 1) - row - 1;
		}
		line[i] = top + row;
	}
	if(s_orderN != n) {
		for(UWORD i = 0; i < n; ++i) s_order[i] = (UBYTE)i;
		s_orderN = n;
	}
	for(UWORD k = 1; k < n; ++k) {
		const UBYTE id = s_order[k];
		const WORD v = line[id];
		UWORD j = k;
		while(j > 0 && line[s_order[j - 1]] > v) {
			s_order[j] = s_order[j - 1];
			--j;
		}
		s_order[j] = id;
	}
	UWORD m = n;
	while(m > 0 && line[s_order[m - 1]] == 0x7FFF) {
		--m;
	}
	s_sprMode[s_sprBack] = 0; /* star segments overwrite line data */
	UWORD *w[SPR_CH];
	WORD freeFrom[SPR_CH];
	UBYTE count[SPR_CH];
	for(UBYTE c = 0; c < SPR_CH; ++c) {
		w[c] = s_sprBuf[s_sprBack][c];
		freeFrom[c] = 0;
		count[c] = 0;
	}
	UBYTE c = 0;
	for(UWORD k = 0; k < m; ++k) {
		const WORD v = line[s_order[k]];
		/* a channel whose previous star ended (one free line for the control words) */
		UBYTE tries = 0;
		while(tries < SPR_CH && (freeFrom[c] > v || count[c] >= SPR_PER_CH)) {
			c = (UBYTE)((c + 1) & (SPR_CH - 1));
			++tries;
		}
		if(tries == SPR_CH) {
			continue; /* no channel free on this line: the star is not shown this frame */
		}
		const UBYTE i = s_order[k];
		const UWORD h = (UWORD)(128 + xs[i]);
		const UWORD vstop = (UWORD)(v + 2);
		UWORD *p = w[c];
		*p++ = (UWORD)(((v & 0xFF) << 8) | ((h >> 1) & 0xFF));
		*p++ = (UWORD)(((vstop & 0xFF) << 8) | (((UWORD)v >> 8) & 1) << 2 | ((vstop >> 8) & 1) << 1 | (h & 1));
		const UWORD a = bright[i] ? 0 : 0xC000, b = bright[i] ? 0xC000 : 0;
		*p++ = a; *p++ = b;
		*p++ = a; *p++ = b;
		w[c] = p;
		freeFrom[c] = (WORD)(vstop + 1);
		++count[c];
		c = (UBYTE)((c + 1) & (SPR_CH - 1));
	}
	for(UBYTE ch = 0; ch < SPR_CH; ++ch) {
		w[ch][0] = 0;
		w[ch][1] = 0;
	}
	s_sprReady = 1;
	return 1;
}

void hwStars(UWORD n, const WORD *xs, const WORD *ys, const UBYTE *pens, UBYTE behind) {
	if(!s_frameActive) {
		return;
	}
	blitWait();
	UBYTE *base = s_page->bm->Planes[0];
	for(UWORD i = 0; i < n; ++i) {
		WORD bx = xs[i] + MARGIN, by = ys[i] + 8;
		if(bx < 0 || bx > WIDTH - 9 || by < 8 || by > 8 + GAME_H - 2) {
			continue; /* stars never leave the game area in practice */
		}
		if(s_page->nStars >= MAX_STARS) {
			break;
		}
		UWORD col = (UWORD)bx >> 3;
		UWORD bits = (UWORD)(0xC000u >> (bx & 7));
		ULONG o = ROW(by) + col;
		s_page->starOffs[s_page->nStars++] = o;
		UBYTE pen = pens[i];
		for(UWORD r = 0; r < 2; ++r) {
			UBYTE m0 = (UBYTE)(bits >> 8), m1 = (UBYTE)bits;
			if(behind) {
				const UBYTE *tm = s_tmask + MROW(by + r) + col;
				m0 &= (UBYTE)~tm[0];
				m1 &= (UBYTE)~tm[1];
			}
			UBYTE *d = base + o + (r ? STRIDE : 0);
			for(UBYTE p = 0; p < BPP; ++p, d += PLANE_ROW) {
				if(pen & (1 << p)) {
					d[0] |= m0;
					d[1] |= m1;
				}
				else {
					d[0] &= (UBYTE)~m0;
					d[1] &= (UBYTE)~m1;
				}
			}
		}
	}
}

void hwFill(WORD x, WORD y, WORD w, WORD h, UBYTE pen, UBYTE behind) {
	if(!s_frameActive) {
		return;
	}
	PROF_T0();
	++g_hwProfN[0];
	WORD x1 = x + w, y1 = y + h;
	if(x < 0) x = 0;
	if(y < 0) y = 0;
	if(x1 > GAME_W) x1 = GAME_W;
	if(y1 > GAME_H) y1 = GAME_H;
	if(x1 <= x || y1 <= y) {
		return;
	}
	WORD bx0 = x + MARGIN, by0 = y + 8, bx1 = x1 + MARGIN, by1 = y1 + 8;
	addDirty(bx0, by0, bx1, by1);
	if((bx1 - bx0) < 24 && (by1 - by0) < 16) {
		fillCpu(bx0, by0, bx1, by1, pen, behind);
	}
	else {
		fillBlit(bx0, by0, bx1, by1, pen, behind);
	}
	PROF_ADD(2);
}

/* Rectangle in a 1-pixel vertical stripe pattern: even bitmap columns penEven, odd ones penOdd
 * (the map's "covered" fog). One blit per plane: D = A ? B : C, with the edge masks on A and the
 * stripe word in B's data register. Not for "behind" drawing (the map has no tile layer). */
void hwFillStripes(WORD x, WORD y, WORD w, WORD h, UBYTE penEven, UBYTE penOdd) {
	if(!s_frameActive) {
		return;
	}
	PROF_T0();
	++g_hwProfN[0];
	WORD x1 = x + w, y1 = y + h;
	if(x < 0) x = 0;
	if(y < 0) y = 0;
	if(x1 > GAME_W) x1 = GAME_W;
	if(y1 > GAME_H) y1 = GAME_H;
	if(x1 <= x || y1 <= y) {
		return;
	}
	WORD bx0 = x + MARGIN, by0 = y + 8, bx1 = x1 + MARGIN, by1 = y1 + 8;
	addDirty(bx0, by0, bx1, by1);
	UWORD xw0 = bx0 >> 4, xw1 = (bx1 - 1) >> 4, words = xw1 - xw0 + 1;
	UWORD first = 0xFFFF >> (bx0 & 15);
	UWORD last = (UWORD)(0xFFFF << (16 - (bx1 - xw1 * 16)));
	ULONG offs = ROW(by0) + xw0 * 2;
	for(UBYTE p = 0; p < BPP; ++p) {
		UWORD pattern = (((penEven >> p) & 1) ? 0xAAAA : 0) | (((penOdd >> p) & 1) ? 0x5555 : 0);
		blitWait();
		g_pCustom->bltcon0 = USEC | USED | 0xCA;
		g_pCustom->bltcon1 = 0;
		g_pCustom->bltafwm = first;
		g_pCustom->bltalwm = last;
		g_pCustom->bltadat = 0xFFFF;
		g_pCustom->bltbdat = pattern;
		g_pCustom->bltcmod = g_pCustom->bltdmod = STRIDE - 2 * words;
		g_pCustom->bltcpt = g_pCustom->bltdpt = s_page->bm->Planes[p] + offs;
		g_pCustom->bltsize = ((UWORD)(by1 - by0) << 6) | words;
	}
	PROF_ADD(2);
}

void hwPixel(WORD x, WORD y, UBYTE pen, UBYTE behind) {
	hwFill(x, y, 1, 1, pen, behind);
}

/* up to 8 source bits starting at bit position pos (MSB first); pos may be negative (zeros) */
static inline UBYTE fetch8(const UBYTE *row, WORD pos) {
	if(pos < 0) {
		if(pos <= -8) {
			return 0;
		}
		return (UBYTE)(row[0] >> (-pos));
	}
	UWORD q = pos >> 3, sh = pos & 7;
	return (UBYTE)((((UWORD)row[q] << 8) | row[q + 1]) >> (8 - sh));
}

void hwMask(const UBYTE *mask, UWORD rowBytes, UWORD srcX, UWORD srcY, UWORD w, UWORD h,
	WORD dx, WORD dy, UBYTE scale, UBYTE pen, UBYTE behind) {
	if(!s_frameActive || !w || !h) {
		return;
	}
	PROF_T0();
	++g_hwProfN[1];
	if(scale < 1) scale = 1;
	UWORD W = w * scale, H = h * scale;
	if(W > 480) {
		return;
	}
	WORD destX0 = dx + MARGIN;
	if(destX0 + (WORD)W <= 0 || destX0 >= WIDTH || dy + (WORD)H <= 0 || dy >= GAME_H) {
		return;
	}
	addDirty(destX0, dy + 8, destX0 + W, dy + 8 + H);
	blitWait();
	UBYTE tmp[64 + 2];
	for(UWORD row = 0; row < H; ++row) {
		WORD y = dy + (WORD)row;
		if(y < 0 || y >= GAME_H) {
			continue;
		}
		const UBYTE *src = mask + (ULONG)(srcY + row / scale) * rowBytes;
		WORD srcBase = srcX;
		if(scale > 1) {
			memset(tmp, 0, sizeof(tmp));
			UWORD i = 0;
			for(UWORD sp = srcX; sp < srcX + w; ++sp) {
				UBYTE on = src[sp >> 3] & (0x80 >> (sp & 7));
				for(UBYTE r = 0; r < scale; ++r, ++i) {
					if(on) {
						tmp[i >> 3] |= 0x80 >> (i & 7);
					}
				}
			}
			src = tmp;
			srcBase = 0;
		}
		WORD bx0 = destX0 < 0 ? 0 : destX0;
		WORD bx1 = destX0 + (WORD)W > WIDTH ? WIDTH : destX0 + (WORD)W;
		for(WORD byteX = bx0 >> 3; byteX <= (bx1 - 1) >> 3; ++byteX) {
			WORD s = destX0 - byteX * 8, e = destX0 + (WORD)W - byteX * 8;
			if(s < 0) s = 0;
			if(e > 8) e = 8;
			UBYTE cov = (UBYTE)((0xFF >> s) & ~(0xFF >> e));
			UBYTE m = fetch8(src, srcBase + (byteX * 8 - destX0)) & cov;
			paintByte((UWORD)(y + 8), (UWORD)byteX, m, pen, behind);
		}
	}
	PROF_ADD(3);
}

UBYTE hwMaskBlit(const UBYTE *mask, UWORD rowBytes, UWORD w, UWORD h, WORD dx, WORD dy, UBYTE pen, UBYTE behind) {
	if(!s_frameActive) {
		return 1;
	}
	WORD bx = dx + MARGIN, by = dy + 8;
	UWORD shift = bx & 15;
	/* only the words that hold the w pixels; the source row may be longer (rowBytes) */
	UWORD srcWords = (w + 15) >> 4;
	if(srcWords > (rowBytes >> 1)) {
		srcWords = rowBytes >> 1;
	}
	UWORD words = srcWords + (shift ? 1 : 0);
	WORD x0 = bx & ~15;
	if(bx < 0 || x0 + (WORD)(words * 16) > WIDTH || by < 0 || by + (WORD)h > HEIGHT) {
		return 0;
	}
	PROF_T0();
	++g_hwProfN[1];
	addDirty(bx, by, bx + w, by + h);
	ULONG offs = ROW(by) + (x0 >> 3);
	UWORD alwm = shift ? 0 : 0xFFFF;
	for(UBYTE p = 0; p < BPP; ++p) {
		UBYTE bit = (pen >> p) & 1;
		blitWait();
		g_pCustom->bltcon0 = (shift << 12) | USEA | USEC | USED | (behind ? USEB : 0) | s_minterm[bit][behind];
		g_pCustom->bltcon1 = 0;
		g_pCustom->bltafwm = 0xFFFF;
		g_pCustom->bltalwm = alwm;
		g_pCustom->bltamod = (WORD)rowBytes - (WORD)(words * 2);
		g_pCustom->bltbmod = PLANE_ROW - words * 2;
		g_pCustom->bltcmod = g_pCustom->bltdmod = STRIDE - words * 2;
		g_pCustom->bltapt = (APTR)mask;
		g_pCustom->bltbpt = s_tmask + MROW(by) + (x0 >> 3);
		g_pCustom->bltcpt = g_pCustom->bltdpt = s_page->bm->Planes[p] + offs;
		g_pCustom->bltsize = (h << 6) | words;
	}
	PROF_ADD(3);
	return 1;
}

/* Outlined text in one pass per plane: A = text mask, B = outline mask (same layout), C = page.
 * Text pixels get the pen, outline pixels colour 0 (black), the rest is kept. Never "behind".
 * Returns 0 (nothing drawn) when the rectangle is not fully inside the bitmap. */
UBYTE hwMask2Blit(const UBYTE *text, const UBYTE *outline, UWORD rowBytes, UWORD w, UWORD h,
	WORD dx, WORD dy, UBYTE pen) {
	if(!s_frameActive) {
		return 1;
	}
	WORD bx = dx + MARGIN, by = dy + 8;
	UWORD shift = bx & 15;
	UWORD srcWords = (w + 15) >> 4;
	if(srcWords > (rowBytes >> 1)) {
		srcWords = rowBytes >> 1;
	}
	UWORD words = srcWords + (shift ? 1 : 0);
	WORD x0 = bx & ~15;
	if(bx < 0 || x0 + (WORD)(words * 16) > WIDTH || by < 0 || by + (WORD)h > HEIGHT) {
		return 0;
	}
	PROF_T0();
	++g_hwProfN[1];
	addDirty(bx, by, bx + w, by + h);
	ULONG offs = ROW(by) + (x0 >> 3);
	UWORD alwm = shift ? 0 : 0xFFFF;
	for(UBYTE p = 0; p < BPP; ++p) {
		/* minterm index = A<<2 | B<<1 | C: pen bit 1 -> A | (!B & C), 0 -> !A & !B & C */
		const UBYTE mt = ((pen >> p) & 1) ? 0xF2 : 0x02;
		blitWait();
		g_pCustom->bltcon0 = (shift << 12) | USEA | USEB | USEC | USED | mt;
		g_pCustom->bltcon1 = (UWORD)(shift << 12);
		g_pCustom->bltafwm = 0xFFFF;
		g_pCustom->bltalwm = alwm;
		g_pCustom->bltamod = g_pCustom->bltbmod = (WORD)rowBytes - (WORD)(words * 2);
		g_pCustom->bltcmod = g_pCustom->bltdmod = STRIDE - words * 2;
		g_pCustom->bltapt = (APTR)text;
		g_pCustom->bltbpt = (APTR)outline;
		g_pCustom->bltcpt = g_pCustom->bltdpt = s_page->bm->Planes[p] + offs;
		g_pCustom->bltsize = (h << 6) | words;
	}
	PROF_ADD(3);
	return 1;
}

/* ---- interleaved bobs for 32x32 sprites ----
 * A sprite frame in one pen as a classic interleaved bob: B = the coloured image (5 plane rows
 * per pixel row), A = its mask repeated for each plane row, C/D = the interleaved page, one blit
 * (D = A ? B : C) instead of one masked blit per plane. Built on demand per (frame, pen) and
 * kept in a small cache; each row has a zero third word for shifted blits. */
#define BOB_SLOTS 16
#define BOB_ROWBYTES 6
#define BOB_BYTES (32 * BPP * BOB_ROWBYTES)
static UBYTE *s_bobImg[BOB_SLOTS], *s_bobMask[BOB_SLOTS];
static const UBYTE *s_bobKeyMask[BOB_SLOTS];
static UBYTE s_bobKeyPen[BOB_SLOTS], s_bobNext;
UBYTE hwBobBlit(const UBYTE *mask32, WORD dx, WORD dy, UBYTE pen) {
	if(!s_frameActive) {
		return 1;
	}
	WORD bx = dx + MARGIN, by = dy + 8;
	WORD x0 = bx & ~15;
	if(bx < 0 || x0 + 48 > WIDTH || by < 0 || by + 32 > HEIGHT) {
		return 0;
	}
	UBYTE slot = 0xFF;
	for(UBYTE i = 0; i < BOB_SLOTS; ++i) {
		if(s_bobKeyMask[i] == mask32 && s_bobKeyPen[i] == pen && s_bobImg[i]) {
			slot = i;
			break;
		}
	}
	if(slot == 0xFF) {
		slot = s_bobNext;
		s_bobNext = (UBYTE)((s_bobNext + 1) & (BOB_SLOTS - 1));
		if(!s_bobImg[slot]) {
			s_bobImg[slot] = memAllocChip(BOB_BYTES);
			s_bobMask[slot] = memAllocChip(BOB_BYTES);
			if(!s_bobImg[slot] || !s_bobMask[slot]) {
				if(s_bobImg[slot]) memFree(s_bobImg[slot], BOB_BYTES);
				if(s_bobMask[slot]) memFree(s_bobMask[slot], BOB_BYTES);
				s_bobImg[slot] = s_bobMask[slot] = 0;
				return 0;
			}
		}
		blitWait(); /* the slot may still be read by a blit */
		UWORD *mi = (UWORD *)s_bobMask[slot], *im = (UWORD *)s_bobImg[slot];
		for(UWORD r = 0; r < 32; ++r) {
			const UWORD m0 = (UWORD)((mask32[r * 4] << 8) | mask32[r * 4 + 1]);
			const UWORD m1 = (UWORD)((mask32[r * 4 + 2] << 8) | mask32[r * 4 + 3]);
			for(UBYTE p = 0; p < BPP; ++p) {
				*mi++ = m0; *mi++ = m1; *mi++ = 0;
				if((pen >> p) & 1) {
					*im++ = m0; *im++ = m1; *im++ = 0;
				}
				else {
					*im++ = 0; *im++ = 0; *im++ = 0;
				}
			}
		}
		s_bobKeyMask[slot] = mask32;
		s_bobKeyPen[slot] = pen;
	}
	PROF_T0();
	++g_hwProfN[1];
	addDirty(bx, by, bx + 32, by + 32);
	const UWORD shift = bx & 15;
	blitWait();
	g_pCustom->bltcon0 = (shift << 12) | USEA | USEB | USEC | USED | 0xCA;
	g_pCustom->bltcon1 = (UWORD)(shift << 12);
	g_pCustom->bltafwm = 0xFFFF;
	g_pCustom->bltalwm = 0xFFFF; /* the third source word is zero */
	g_pCustom->bltamod = g_pCustom->bltbmod = 0;
	g_pCustom->bltcmod = g_pCustom->bltdmod = PLANE_ROW - 6;
	g_pCustom->bltapt = s_bobMask[slot];
	g_pCustom->bltbpt = s_bobImg[slot];
	g_pCustom->bltcpt = g_pCustom->bltdpt = s_page->bm->Planes[0] + ROW(by) + (x0 >> 3);
	g_pCustom->bltsize = ((32 * BPP) << 6) | 3;
	PROF_ADD(3);
	return 1;
}

void hwPlanar(const UBYTE *pixels, UWORD w, UWORD h, WORD dx, WORD dy) {
	/* rows: plane 0..3, each rowBytes (rows padded to 16 px). Colours = palette entries 0-15.
	 * Only byte-aligned, fully visible columns are drawn (the minimap is placed on 8). */
	if(!s_frameActive) {
		return;
	}
	PROF_T0();
	const UWORD rowBytes = ((w + 15) & ~15) >> 3;
	WORD destPix = dx + MARGIN;
	if(destPix & 7) {
		return;
	}
	/* visible byte columns [c0, c1) of the source */
	WORD c0 = destPix < 0 ? (WORD)((-destPix) >> 3) : 0;
	WORD c1 = (WORD)rowBytes;
	if(destPix + c1 * 8 > WIDTH) {
		c1 = (WORD)((WIDTH - destPix) >> 3);
	}
	if(c1 <= c0) {
		return;
	}
	const UWORD cols = (UWORD)(c1 - c0);
	addDirty(destPix + c0 * 8, dy + 8, destPix + c1 * 8, dy + 8 + h);
	if(c0 == 0 && cols == rowBytes && dy >= 0 && dy + (WORD)h <= GAME_H && h <= 1024 &&
		s_images[2].data && pixels >= s_images[2].data && pixels < s_images[2].data + s_images[2].size) {
		/* (the minimap asset, loaded into chip RAM) */
		/* blitter: D = A ? B : C, A = constant 1 with the edge masks, B = the source plane shifted
		 * into place, C = destination (keeps the pixels left/right of the image) */
		const UWORD xw0 = (UWORD)destPix >> 4, xw1 = (UWORD)(destPix + w - 1) >> 4;
		const UWORD words = xw1 - xw0 + 1, sh = (UWORD)destPix & 15;
		const UWORD first = 0xFFFF >> sh;
		const UWORD last = (UWORD)(0xFFFF << (15 - ((destPix + w - 1) & 15)));
		UBYTE *dst = s_page->bm->Planes[0] + ROW(dy + 8) + xw0 * 2;
		for(UBYTE p = 0; p < BPP; ++p, dst += PLANE_ROW) {
			blitWait();
			g_pCustom->bltafwm = first;
			g_pCustom->bltalwm = words == 1 ? (UWORD)(first & last) : last;
			g_pCustom->bltadat = 0xFFFF;
			g_pCustom->bltcmod = g_pCustom->bltdmod = STRIDE - 2 * words;
			if(p < 4) {
				g_pCustom->bltcon0 = USEB | USEC | USED | 0xCA;
				g_pCustom->bltcon1 = (UWORD)(sh << 12);
				g_pCustom->bltbmod = (WORD)(rowBytes * 4) - (WORD)(2 * words);
				g_pCustom->bltbpt = (UBYTE *)pixels + p * rowBytes;
			}
			else {
				/* plane 4 = 0: room-palette half */
				g_pCustom->bltcon0 = USEC | USED | 0x0A;
				g_pCustom->bltcon1 = 0;
			}
			g_pCustom->bltcpt = g_pCustom->bltdpt = dst;
			g_pCustom->bltsize = (h << 6) | words;
		}
		PROF_ADD(5);
		return;
	}
	blitWait();
	for(UWORD row = 0; row < h; ++row) {
		WORD y = dy + (WORD)row;
		if(y < 0 || y >= GAME_H) {
			continue;
		}
		const UBYTE *src = pixels + (ULONG)row * (rowBytes * 4) + c0;
		UBYTE *d = s_page->bm->Planes[0] + ROW(y + 8) + ((destPix >> 3) + c0);
		for(UBYTE p = 0; p < 4; ++p, src += rowBytes, d += PLANE_ROW) {
			const UBYTE *ss = src;
			UBYTE *dd = d;
			for(UWORD c = cols; c; --c) {
				*dd++ = *ss++;
			}
		}
		for(UWORD c = cols; c; --c) {
			*d++ = 0; /* plane 4: room-palette half */
		}
	}
	PROF_ADD(5);
}

/* ------------------------------------------------------------------ room graphics / pristine */

UWORD hwRoomId(void) { return s_roomId; }

static void applyFinalColour(void);
void hwSetRoom(UWORD id) {
	s_roomId = id;
	s_record = s_gfx.data + be32(s_gfx.data + 8 + (ULONG)id * 4);
	const UBYTE *tiles = s_tiles[s_record[1]].data + 8;
	UWORD count = be16(s_record + 8);
	for(UWORD i = 0; i < TILE_LIMIT; ++i) {
		s_tilePtr[i] = tiles; /* variant 0: blank */
	}
	for(UWORD i = 0; i < count; ++i) {
		const UBYTE *pair = s_record + RG_FIXED + i * 4;
		s_tilePtr[be16(pair)] = tiles + (ULONG)be16(pair + 2) * 40;
	}
	for(UBYTE i = 0; i < 16; ++i) {
		s_roomPal[i] = be16(s_record + 12 + i * 2);
	}
	applyFinalColour();
}

/* Final stretch: the room's palette for colour step s_finalCol from finalpal.bin (V6FP), or the
 * room's own colours. The tiles stay the unshifted ones (Map::finalat is a pure recolouring). */
static void applyFinalColour(void) {
	if(!s_record) {
		return;
	}
	const UBYTE *pal = s_record + 12;
	if(s_finalCol && s_finalPal.data) {
		const UBYTE *p = s_finalPal.data + 8;
		const UWORD count = be16(s_finalPal.data + 6);
		for(UWORD i = 0; i < count; ++i, p += 2 + 5 * 32) {
			if(be16(p) == s_roomId) {
				pal = p + 2 + (ULONG)(s_finalCol - 1) * 32;
				break;
			}
		}
	}
	for(UBYTE i = 0; i < 16; ++i) {
		s_roomPal[i] = be16(pal + i * 2);
	}
}
void hwFinalColour(UBYTE col) {
	if(col > 5) col = 0;
	if(col == s_finalCol) {
		return;
	}
	s_finalCol = col;
	applyFinalColour();
}

#define TB(p, r) "move.b (%0)+," #r "*240+" #p "*48(%1)\n\t"
#define TP(p) TB(p, 0) TB(p, 1) TB(p, 2) TB(p, 3) TB(p, 4) TB(p, 5) TB(p, 6) TB(p, 7)
_Static_assert(STRIDE == 240 && PLANE_ROW == 48, "tile asm offsets");

static inline __attribute__((always_inline)) void copyTile8(const UBYTE *src, UBYTE *dst) {
#ifdef __mc68000__
	__asm__ volatile(TP(0) TP(1) TP(2) TP(3) : "+a"(src) : "a"(dst) : "memory");
#else
	/* Also used by the host special-layer regression harness. */
	for(UWORD p = 0; p < 4; ++p)
		for(UWORD r = 0; r < 8; ++r) dst[p * PLANE_ROW + r * STRIDE] = src[p * 8 + r];
#endif
}

static void nextGeneration(void) {
	if(!++s_gen) s_gen = 1;
}

/* ---- drawing into the clean page (baked room name) ---- */
static Page s_pristinePage, *s_savedPage;
UBYTE hwPristineGen(void) { return s_gen; }
UBYTE hwTowerActive(void) { return s_towerValid; }
/* on: the drawing primitives write into the clean page (no dirty tracking); off: back to the
 * screen page, and both screen pages are refreshed from the clean page at their next frame */
void hwDrawToPristine(UBYTE on) {
	if(on) {
		if(s_savedPage || !s_frameActive) {
			return;
		}
		blitWait();
		s_savedPage = s_page;
		s_pristinePage.bm = s_pristine;
		s_pristinePage.full = 1; /* addDirty() ignores full pages */
		s_pristinePage.nDirty = 0;
		s_pristinePage.nStars = 0;
		s_page = &s_pristinePage;
	}
	else if(s_savedPage) {
		blitWait();
		s_page = s_savedPage;
		s_savedPage = 0;
		nextGeneration();
	}
}
/* the baked name's colour (COLOR31), set every frame (it glows); off when the room has none */
UBYTE hwNameColour(UBYTE on, UBYTE r, UBYTE g, UBYTE b) {
	if(!on) {
		s_nameOn = 0;
		return 0;
	}
	if(!s_nameOn && s_nDyn > 15) {
		return 0; /* slot already taken this frame */
	}
	s_nameOn = 1;
	s_dynPal[15] = (UWORD)((s_ocsLevel[r] << 8) | (s_ocsLevel[g] << 4) | s_ocsLevel[b]);
	return 31;
}

UBYTE hwWarpConfig(UBYTE type, UBYTE colour, UBYTE phase) {
	/* Never steal a tile colour in a palette-heavy room. Current warp/final rooms fit. */
	if(type < 3 || type > 5 || !s_record || be16(s_record + 10) > 11) type = 0;
	UBYTE changed = type != s_warpType;
	s_warpType = type;
	s_warpColour = colour < 7 ? colour : 6;
	s_warpPhase = (type == 5 ? -phase : phase) & 3;
	return changed;
}

static void bakeWarp(void) {
	if(!s_warpType) return;
	/* Only transparent pixels get the pattern: opaque black tiles remain opaque black.
	 * Four-bit pens 12..15 keep plane 4 clear, leaving all 16 sprite/text pens available. */
	for(UWORD y = 0; y < GAME_H; ++y) {
		UBYTE *dst = s_pristine->Planes[0] + ROW(y + 8) + MARGIN / 8;
		const UBYTE *mask = s_tmask + MROW(y + 8) + MARGIN / 8;
		for(UWORD x = 0; x < GAME_W / 8; ++x, ++dst) {
			UBYTE m = (UBYTE)~mask[x], b0, b1;
			if(s_warpType == 3) {
				b0 = 0x0F; /* 4-pixel vertical bands, moving horizontally */
				b1 = (x & 1) ? 0xFF : 0;
			}
			else {
				UWORD band;
				if(s_warpType == 4) band = y >> 2;
				else {
					/* Square rings, matching the central warp's nested rectangles. */
					UWORD ax = x < 20 ? 19 - x : x - 20;
					UWORD ay = y < 120 ? (119 - y) >> 3 : (y - 120) >> 3;
					band = ax > ay ? ax : ay;
				}
				b0 = (band & 1) ? 0xFF : 0;
				b1 = (band & 2) ? 0xFF : 0;
			}
			dst[0] |= b0 & m;
			dst[PLANE_ROW] |= b1 & m;
			dst[2 * PLANE_ROW] |= m;
			dst[3 * PLANE_ROW] |= m;
		}
	}
}

/* In-place memmove of the visible tower bitmap. OCS BLTSIZE cannot hold 240*5
 * interleaved rows, so split into at most two blits, in overlap-safe order.
 * A/D only, word aligned, no shift or cookie read of the destination. */
static void scrollTower(WORD delta) {
	UWORD distance = delta < 0 ? -delta : delta;
	UWORD left = GAME_H - distance;
	UWORD srcY = delta > 0 ? 8 + distance : 8 + GAME_H - distance - 1;
	UWORD dstY = delta > 0 ? 8 : 8 + GAME_H - 1;
	while(left) {
		UWORD n = left > 200 ? 200 : left;
		ULONG src = ROW(srcY) + MARGIN / 8, dst = ROW(dstY) + MARGIN / 8;
		if(delta < 0) {
			src += (BPP - 1) * PLANE_ROW + GAME_W / 8 - 2;
			dst += (BPP - 1) * PLANE_ROW + GAME_W / 8 - 2;
		}
		blitWait();
		g_pCustom->bltcon0 = USEA | USED | 0xF0;
		g_pCustom->bltcon1 = delta < 0 ? 2 : 0; /* descending when moving down */
		g_pCustom->bltafwm = g_pCustom->bltalwm = 0xFFFF;
		g_pCustom->bltamod = g_pCustom->bltdmod = PLANE_ROW - GAME_W / 8;
		g_pCustom->bltapt = s_pristine->Planes[0] + src;
		g_pCustom->bltdpt = s_pristine->Planes[0] + dst;
		g_pCustom->bltsize = ((n * BPP) << 6) | (GAME_W / 16);
		srcY += delta > 0 ? n : -n;
		dstY += delta > 0 ? n : -n;
		left -= n;
	}
}

/* CPU tile drawer for any screen y (including partial first/last rows). Map arrays
 * are immutable between room loads, so no 1,240-cell compare/copy is needed per frame. */
static void towerRows(const WORD *cells, UWORD rows, UWORD camera, UWORD y0, UWORD y1) {
	static const UBYTE blank[40] = {0};
	UWORD world = camera + y0;
	UWORD row = (world >> 3) % rows, skip = world & 7;
	const UBYTE *tiles = s_tower.data + 968;
	blitWait();
	while(y0 < y1) {
		UWORD n = 8 - skip;
		if(n > y1 - y0) n = y1 - y0;
		const WORD *cell = cells + (ULONG)row * 40;
		UBYTE *dst = s_pristine->Planes[0] + ROW(y0 + 8) + MARGIN / 8;
		for(UWORD x = 0; x < 40; ++x, ++dst) {
			UWORD id = (UWORD)cell[x];
			const UBYTE *src = id && id < 30 ? tiles + id * 40 : blank;
			if(!skip && n == 8) {
				copyTile8(src, dst);
			}
			else {
				UBYTE *d = dst;
				src += skip;
				for(UWORD r = 0; r < n; ++r, ++src, d += STRIDE) {
					d[0] = src[0]; d[PLANE_ROW] = src[8];
					d[2 * PLANE_ROW] = src[16]; d[3 * PLANE_ROW] = src[24];
				}
			}
		}
		y0 += n;
		skip = 0;
		if(++row == rows) row = 0;
	}
}

void hwTowerMap(const WORD *cells, UWORD rows, UWORD camera, UWORD colour, UWORD key) {
	PROF_T0();
	if(!rows || !cells) return;
	UBYTE fresh = !s_towerValid || cells != s_towerSource || rows != s_towerRows || key != s_towerKey;
	WORD delta = (WORD)camera - (WORD)s_towerCamera;
	s_warpType = 0; /* tower parallax is deliberately dropped: black behind the tile art */
	if(fresh || delta >= GAME_H || delta <= -GAME_H) {
		clearBitmapRect(s_pristine, 0, WIDTH / 16 - 1, 0, HEIGHT);
		blitWait();
		memset(s_tmask, 0, (ULONG)HEIGHT * PLANE_ROW);
		towerRows(cells, rows, camera, 0, GAME_H);
		nextGeneration();
	}
	else if(delta) {
		scrollTower(delta);
		towerRows(cells, rows, camera, delta > 0 ? GAME_H - delta : 0,
			delta > 0 ? GAME_H : -delta);
		nextGeneration();
	}
	s_towerValid = 1;
	s_towerSource = cells;
	s_towerRows = rows;
	s_towerCamera = camera;
	s_towerKey = key;
	const UBYTE *palette = s_tower.data + 8 + (colour % 30) * 32;
	for(UWORD i = 0; i < 16; ++i) s_roomPal[i] = be16(palette + i * 2);
	PROF_ADD(4);
}

static void towerTileSpan(UWORD tile, WORD x, WORD y, UWORD height, UWORD columns) {
	if(!s_frameActive || tile >= 30 || (x & 7) || x < 0 || x + columns * 8 > GAME_W) return;
	WORD end = y + (height > 8 ? 8 : height);
	UWORD skip = y < 0 ? -y : 0;
	if(y < 0) y = 0;
	if(end > GAME_H) end = GAME_H;
	if(y >= end) return;
	addDirty(x + MARGIN, y + 8, x + MARGIN + columns * 8, end + 8);
	const UBYTE *src = s_tower.data + 968 + tile * 40 + skip;
	blitWait();
	for(; y < end; ++y, ++src) {
		UBYTE *dst = s_page->bm->Planes[0] + ROW(y + 8) + (x + MARGIN) / 8;
		UBYTE mask = src[32], keep = (UBYTE)~mask;
		for(UWORD c = 0; c < columns; ++c, ++dst) {
			dst[0] = (dst[0] & keep) | src[0];
			dst[PLANE_ROW] = (dst[PLANE_ROW] & keep) | src[8];
			dst[2 * PLANE_ROW] = (dst[2 * PLANE_ROW] & keep) | src[16];
			dst[3 * PLANE_ROW] = (dst[3 * PLANE_ROW] & keep) | src[24];
			dst[4 * PLANE_ROW] &= keep;
		}
	}
}

void hwTowerTile(UWORD tile, WORD x, WORD y, UWORD height) {
	towerTileSpan(tile, x, y, height, 1);
}

void hwTowerSpikes(WORD top, WORD bottom) {
	/* drawtile3's height_subtract crops the bottom of the source; top clips at screen y=0. */
	towerTileSpan(9, 0, -8 + top, 8, 40);
	if(bottom > 0) towerTileSpan(8, 0, 230 - bottom, bottom, 40);
}

void hwRebuildPristine(const UWORD *cells) {
	s_towerValid = 0;
	s_nameOn = 0;
	/* display DMA off: with five lores planes the bitmap fetch steals most of the bus */
	g_pCustom->dmacon = DMAF_RASTER;
	blitWait();
	clearBitmapRect(s_pristine, 0, WIDTH / 16 - 1, 0, HEIGHT);
	blitWait();
	memset(s_tmask, 0, (ULONG)HEIGHT * PLANE_ROW);
	if(s_record) {
		UBYTE *pRow = s_pristine->Planes[0] + 8 * STRIDE + MARGIN / 8;
		UBYTE *mRow = s_tmask + 8 * PLANE_ROW + MARGIN / 8;
		const UWORD *c = cells;
		for(UWORD ty = 0; ty < 30; ++ty, pRow += 8 * STRIDE, mRow += 8 * PLANE_ROW) {
			UBYTE *dst = pRow;
			UBYTE *mdst = mRow;
			for(UWORD tx = 0; tx < 40; ++tx, ++dst, ++mdst) {
				UWORD tile = *c++;
				if(!tile || tile >= TILE_LIMIT) {
					continue;
				}
				const UBYTE *src = s_tilePtr[tile];
				mdst[0 * PLANE_ROW] = src[32];
				mdst[1 * PLANE_ROW] = src[33];
				mdst[2 * PLANE_ROW] = src[34];
				mdst[3 * PLANE_ROW] = src[35];
				mdst[4 * PLANE_ROW] = src[36];
				mdst[5 * PLANE_ROW] = src[37];
				mdst[6 * PLANE_ROW] = src[38];
				mdst[7 * PLANE_ROW] = src[39];
				copyTile8(src, dst);
			}
		}
	}
	bakeWarp();
	nextGeneration();
	/* refresh both pages from the new layer (display is dark meanwhile) */
	for(UBYTE i = 0; i < 2; ++i) {
		copyRect(s_pristine, s_pages[i].bm, 0, WIDTH / 16 - 1, 0, HEIGHT);
		s_pages[i].nDirty = 0;
		s_pages[i].full = 0;
		s_pages[i].base = HW_BASE_PRISTINE;
		s_pages[i].gen = s_gen;
	}
	blitWait();
	if(s_frameActive && s_page) {
		/* the frame in progress continues on a clean page */
		s_nDyn = 0;
	}
	for(UBYTE i = 0; i < 16; ++i) {
		s_vport->pPalette[i] = s_roomPal[i];
	}
	g_pCustom->dmacon = DMAF_SETCLR | DMAF_RASTER;
}

/* ------------------------------------------------------------------ create / destroy */

UBYTE hwCreate(void) {
	for(UWORD c = 0; c < 256; ++c) {
		s_ocsLevel[c] = (UBYTE)((c + 8) / 17);
	}
	for(UWORD y = 0; y < HEIGHT; ++y) {
		s_rowOffs[y] = (ULONG)y * STRIDE;
		s_maskOffs[y] = (UWORD)(y * PLANE_ROW);
	}
	s_chipBefore = AvailMem(MEMF_CHIP);
	for(UBYTE b = 0; b < 2; ++b) {
		for(UBYTE h = 0; h < 2; ++h) {
			s_minterm[b][h] = makeMinterm(b, h);
		}
	}
	if(!loadAsset(&s_gfx, "data/roomgfx.pak", MEMF_ANY) ||
		!loadAsset(&s_tower, "data/tower.bin", MEMF_ANY) ||
		!loadAsset(&s_tiles[0], "data/tiles0.bin", MEMF_ANY) ||
		!loadAsset(&s_tiles[1], "data/tiles1.bin", MEMF_ANY) ||
		!loadAsset(&s_tiles[2], "data/tiles2.bin", MEMF_ANY) ||
		!loadAsset(&s_tmasks[0], "data/tilemask0.bin", MEMF_ANY) ||
		!loadAsset(&s_tmasks[1], "data/tilemask1.bin", MEMF_ANY) ||
		!loadAsset(&s_tmasks[2], "data/tilemask2.bin", MEMF_ANY) ||
		!loadAsset(&s_sprites[0], "data/sprites.bin", MEMF_CHIP) ||
		!loadAsset(&s_sprites[1], "data/flipsprites.bin", MEMF_CHIP) ||
		!loadAsset(&s_font, "data/font.bin", MEMF_ANY)) {
		return 1;
	}
	if(s_tower.size != 2168 || memcmp(s_tower.data, "V6TW", 4) ||
		be16(s_tower.data + 4) != 1 || be16(s_tower.data + 6) != 30) return 1;
	/* word-expanded 16 px wide masks for the blitter (8 px glyphs/tiles) */
	s_fontCount = be16(s_font.data + 6);
	s_fontW = memAlloc((ULONG)s_fontCount * 16, MEMF_CHIP | MEMF_CLEAR);
	s_tileW[0] = memAlloc(1200 * 16, MEMF_CHIP | MEMF_CLEAR);
	s_tileW[1] = memAlloc(1200 * 16, MEMF_CHIP | MEMF_CLEAR);
	if(!s_fontW || !s_tileW[0] || !s_tileW[1]) {
		return 5;
	}
	for(UWORD g = 0; g < s_fontCount; ++g) {
		for(UBYTE r = 0; r < 8; ++r) {
			s_fontW[(ULONG)g * 16 + r * 2] = s_font.data[12 + (ULONG)g * 8 + r];
		}
	}
	for(UBYTE set = 0; set < 2; ++set) {
		UWORD count = be16(s_tmasks[set].data + 6);
		if(count > 1200) {
			count = 1200;
		}
		for(UWORD t = 0; t < count; ++t) {
			for(UBYTE r = 0; r < 8; ++r) {
				s_tileW[set][t * 16 + r * 2] = s_tmasks[set].data[12 + t * 8 + r];
			}
		}
	}
	if(!loadAsset(&s_finalPal, "data/finalpal.bin", MEMF_ANY)) {
		s_finalPal.data = 0; /* final stretch keeps the room colours */
	}
	/* optional V6IM images (missing ones are simply not drawn) */
	{
		static const char *const files[8] = {"data/teleporter.bin", "data/levelcomplete.bin",
			"data/minimap.bin", "data/elephant.bin", "data/gamecomplete.bin",
			"data/fliplevelcomplete.bin", "data/flipgamecomplete.bin", "data/ending.bin"};
		for(UBYTE i = 0; i < 8; ++i) {
			/* the ending is planar and only drawn by the CPU (any RAM); the minimap (21 KB) is in
			 * chip for the blitter, like the masks */
			if(!loadAsset(&s_images[i], files[i], i == 7 ? MEMF_ANY : MEMF_CHIP)) {
				s_images[i].data = 0;
			}
		}
	}
	s_view = viewCreate(0, TAG_VIEW_GLOBAL_PALETTE, 1, TAG_VIEW_WINDOW_HEIGHT, HEIGHT, TAG_DONE);
	if(!s_view) {
		return 2;
	}
	s_vport = vPortCreate(0, TAG_VPORT_VIEW, s_view, TAG_VPORT_BPP, BPP,
		TAG_VPORT_WIDTH, GAME_W, TAG_VPORT_HEIGHT, HEIGHT, TAG_DONE);
	if(!s_vport) {
		return 3;
	}
	s_buffer = simpleBufferCreate(0, TAG_SIMPLEBUFFER_VPORT, s_vport,
		TAG_SIMPLEBUFFER_BOUND_WIDTH, WIDTH, TAG_SIMPLEBUFFER_BOUND_HEIGHT, HEIGHT,
		TAG_SIMPLEBUFFER_BITMAP_FLAGS, BMF_CLEAR | BMF_INTERLEAVED,
		TAG_SIMPLEBUFFER_IS_DBLBUF, 1, TAG_SIMPLEBUFFER_USE_X_SCROLLING, 0, TAG_DONE);
	s_pristine = bitmapCreate(WIDTH, HEIGHT, BPP, BMF_CLEAR | BMF_INTERLEAVED);
	s_tmask = memAlloc((ULONG)HEIGHT * PLANE_ROW, MEMF_CHIP | MEMF_CLEAR);
	if(!s_buffer || !s_pristine || !s_tmask) {
		return 4;
	}
	cameraSetCoord(s_buffer->pCamera, MARGIN, 0);
	s_pages[0].bm = s_buffer->pBack;
	s_pages[1].bm = s_buffer->pFront;
	for(UBYTE i = 0; i < 2; ++i) {
		s_pages[i].base = 255; /* force a full refresh on the first frame */
	}
	for(UBYTE i = 0; i < 32; ++i) {
		s_vport->pPalette[i] = 0;
	}
	viewProcessManagers(s_view);
	copProcessBlocks();
	viewLoad(s_view);
	/* sprite star lists (chip) and a blank list for unused channels */
	s_sprBlank = memAllocChipClear(8);
	for(UBYTE b = 0; b < 2 && s_sprBlank; ++b) {
		for(UBYTE c = 0; c < SPR_CH; ++c) {
			s_sprBuf[b][c] = memAllocChipClear(SPR_WORDS * 2);
			if(!s_sprBuf[b][c]) {
				s_sprBlank = 0; /* (leaked on failure; sprites then simply stay off) */
			}
		}
	}
	systemSetInt(INTB_VERTB, vblankHandler, 0);
	if(s_sprBlank) {
		g_pCustom->dmacon = DMAF_SETCLR | DMAF_SPRITE;
	}
	/* playfield in front of all sprites (viewLoad sets 0x24: sprites in front): the sprite
	 * stars show only through colour 0, i.e. behind the tiles like the original's */
	g_pCustom->bplcon2 = 0;
	s_ready = 1;
	return 0;
}

/* chip scratch buffers handed out to the renderer front end, freed in hwDestroy */
#define CHIP_ALLOCS 16
static struct { void *p; ULONG size; } s_chipAllocs[CHIP_ALLOCS];
void *hwAllocChip(ULONG size) {
	for(UBYTE i = 0; i < CHIP_ALLOCS; ++i) {
		if(!s_chipAllocs[i].p) {
			s_chipAllocs[i].p = memAllocChipClear(size);
			s_chipAllocs[i].size = size;
			return s_chipAllocs[i].p;
		}
	}
	return 0;
}

void hwDestroy(void) {
	for(UBYTE i = 0; i < CHIP_ALLOCS; ++i) {
		if(s_chipAllocs[i].p) {
			memFree(s_chipAllocs[i].p, s_chipAllocs[i].size);
			s_chipAllocs[i].p = 0;
		}
	}
	if(s_ready) {
		systemSetInt(INTB_VERTB, 0, 0);
		s_flipPending = 0;
		g_pCustom->dmacon = DMAF_SPRITE;
		if(s_sprBlank) {
			for(UBYTE b = 0; b < 2; ++b) {
				for(UBYTE c = 0; c < SPR_CH; ++c) {
					memFree(s_sprBuf[b][c], SPR_WORDS * 2);
				}
			}
			memFree(s_sprBlank, 8);
			s_sprBlank = 0;
		}
	}
	if(s_view) {
		blitWait();
		viewLoad(0);
	}
	if(s_tmask) {
		memFree(s_tmask, (ULONG)HEIGHT * PLANE_ROW);
		s_tmask = 0;
	}
	if(s_pristine) {
		bitmapDestroy(s_pristine);
		s_pristine = 0;
	}
	if(s_view) {
		viewDestroy(s_view);
		s_view = 0;
	}
	for(UBYTE i = 0; i < 10; ++i) {
		freeAsset(&s_images[i]);
	}
	if(s_fontW) memFree(s_fontW, (ULONG)s_fontCount * 16);
	if(s_tileW[0]) memFree(s_tileW[0], 1200 * 16);
	if(s_tileW[1]) memFree(s_tileW[1], 1200 * 16);
	for(UBYTE i = 0; i < BOB_SLOTS; ++i) {
		if(s_bobImg[i]) memFree(s_bobImg[i], BOB_BYTES);
		if(s_bobMask[i]) memFree(s_bobMask[i], BOB_BYTES);
		s_bobImg[i] = s_bobMask[i] = 0;
	}
	freeAsset(&s_font);
	if(s_finalPal.data) freeAsset(&s_finalPal);
	freeAsset(&s_sprites[0]);
	freeAsset(&s_sprites[1]);
	for(UBYTE i = 0; i < 3; ++i) {
		freeAsset(&s_tiles[i]);
		freeAsset(&s_tmasks[i]);
	}
	freeAsset(&s_gfx);
	freeAsset(&s_tower);
	s_ready = 0;
}
