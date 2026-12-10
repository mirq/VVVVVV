/* A500 graphics bring-up, not gameplay: original room tiles + mono mask bob.
 * 320x256 PAL, 5 planes, 384px storage, double-buffer + immutable room image.
 * Binary fields are decoded bytewise; no host-endian casts or packed structs.
 */
#include <ace/generic/main.h>
#include <ace/managers/key.h>
#include <ace/managers/joy.h>
#include <ace/managers/viewport/simplebuffer.h>
#include <ace/utils/disk_file.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>
#include "roompack.h"

#define WIDTH 384
#define HEIGHT 256
#define MARGIN 32
#define BPP 5
#define PLANE_ROW (WIDTH / 8)
#define STRIDE (PLANE_ROW * BPP)
#define TILE_LIMIT 1200
#define ROOM_LIMIT 426
#define RG_FIXED 84

typedef struct {
	UBYTE *data;
	ULONG size;
} Asset;
typedef struct {
	tBitMap *bitmap;
	UWORD x, y, width;
	UBYTE valid;
} Page;

static tView *s_view;
static tVPort *s_vport;
static tSimpleBufferManager *s_buffer;
static tBitMap *s_pristine;
static Asset s_rooms, s_gfx, s_tiles[3], s_sprite, s_font;
static Page s_pages[2];
static const UBYTE *s_record;
static const UBYTE *s_tilePointers[TILE_LIMIT];
static UWORD s_lines[ROOM_LIMIT], s_copyLines, s_roomCount, s_room;
static WORD s_spriteX = 144, s_spriteY = 176;
static UBYTE s_osUnused, s_ready, s_inputReady, s_tick, s_memoryOverlay;
static ULONG s_chipUsed, s_otherUsed, s_chipFree, s_otherFree;
static ULONG s_chipBefore, s_otherBefore;

static UWORD be16(const UBYTE *p) {
	return ((UWORD)p[0] << 8) | p[1];
}
static ULONG be32(const UBYTE *p) {
	return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3];
}
static const UBYTE *roomRecord(UWORD id) {
	return s_gfx.data + be32(s_gfx.data + 8 + (ULONG)id * 4);
}

static UBYTE loadAsset(Asset *asset, const char *path, ULONG flags) {
	tFile *file = diskFileOpen(path, DISK_FILE_MODE_READ, 1);
	if(!file) return 0;
	LONG size = fileGetSize(file);
	if(size <= 0 || size > 200000) {
		fileClose(file);
		return 0;
	}
	/* Two zero bytes also make shifted mask blitter look-ahead safe. */
	asset->size = (ULONG)size;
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
	if(asset->data) memFree(asset->data, asset->size + 2);
	asset->data = 0;
}
static UBYTE header(const Asset *a, const char *magic) {
	return a->size >= 8 && !memcmp(a->data, magic, 4) && be16(a->data + 4) == 1;
}
static UBYTE validMask(const Asset *a, UWORD count, UWORD size) {
	return header(a, "V6MS") && a->size == 12 + (ULONG)count * size * size / 8 &&
		be16(a->data + 6) == count && be16(a->data + 8) == size && be16(a->data + 10) == size;
}
static UBYTE validateAssets(void) {
	if(roompack_init(s_rooms.data, s_rooms.size) != 0 || !header(&s_gfx, "V6RG")) return 0;
	s_roomCount = be16(s_gfx.data + 6);
	if(s_roomCount != roompack_count() || s_roomCount != ROOM_LIMIT ||
		s_gfx.size < 8 + (ULONG)s_roomCount * 4) return 0;
	for(UWORD i = 0; i < 3; ++i) {
		if(!header(&s_tiles[i], "V6TL") ||
			s_tiles[i].size != 8 + (ULONG)be16(s_tiles[i].data + 6) * 40) return 0;
	}
	for(UWORD i = 0; i < s_roomCount; ++i) {
		ULONG offset = be32(s_gfx.data + 8 + (ULONG)i * 4);
		ULONG end = i + 1 == s_roomCount ? s_gfx.size : be32(s_gfx.data + 12 + (ULONG)i * 4);
		if(offset < 8 + (ULONG)s_roomCount * 4 || offset > s_gfx.size ||
			end < offset || end > s_gfx.size || end - offset < RG_FIXED) return 0;
		const UBYTE *r = s_gfx.data + offset;
		UWORD count = be16(r + 8), flags = be16(r + 2), colours = be16(r + 10);
		if(r[0] > 5 || r[1] > 2 || flags > 3 || end - offset != RG_FIXED + (ULONG)count * 4 ||
			r[83] != 0 || (!(flags & 1) && colours > 15) || ((flags & 1) && count)) return 0;
		for(UWORD c = 0; c < 16; ++c) if(be16(r + 12 + c * 2) > 0xFFF) return 0;
		for(UWORD p = 0; p < count; ++p) {
			const UBYTE *pair = r + RG_FIXED + p * 4;
			if(be16(pair) >= TILE_LIMIT || be16(pair + 2) >= be16(s_tiles[r[1]].data + 6)) return 0;
		}
	}
	return validMask(&s_sprite, 192, 32) && validMask(&s_font, 256, 8);
}

/* Multi-frame timestamp in PAL raster lines. Avoid the VBL ISR latency window:
 * the counter may lag the physical wrap near line 0. No guessed modulo timer.
 * Endpoint waits add at most 8 raster lines. PAL OCS non-lace is 312 lines. */
static ULONG rasterStamp(void) {
	UWORD before, after, y;
	do {
		before = g_sTimerManager.uwFrameCounter;
		y = getRayPos().bfPosY;
		after = g_sTimerManager.uwFrameCounter;
	} while(before != after || y < 8);
	return (ULONG)after * 312 + y;
}
static UWORD rasterDelta(ULONG start) {
	ULONG end = rasterStamp();
	/* uwFrameCounter wraps after ~22 minutes. */
	return (UWORD)(end >= start ? end - start : 65536UL * 312 - start + end);
}

/* Original ASCII glyphs, CPU masked into all five planes, white dynamic slot16.
 * Only used on room/UI changes, never as per-frame text blits. */
static void drawText(tBitMap *bm, WORD x, UWORD y, const char *str) {
	blitWait();
	for(UWORD n = 0; str[n] && n < 40; ++n, x += 8) {
		if(x < 0 || x + 8 > WIDTH || y + 8 > HEIGHT) continue;
		const UBYTE *glyph = s_font.data + 12 + (UWORD)(UBYTE)str[n] * 8;
		for(UWORD row = 0; row < 8; ++row) {
			UWORD mask = (UWORD)glyph[row] << (8 - (x & 7));
			ULONG off = (ULONG)(y + row) * bm->BytesPerRow + (x >> 3);
			UBYTE hi = mask >> 8, lo = mask;
			for(UWORD plane = 0; plane < 5; ++plane) {
				UBYTE *dst = bm->Planes[plane] + off;
				if(plane == 4) {
					dst[0] |= hi;
					if(lo) dst[1] |= lo;
				}
				else {
					dst[0] &= (UBYTE)~hi;
					if(lo) dst[1] &= (UBYTE)~lo;
				}
			}
		}
	}
}

/* 1bpp mask + a constant colour; NOT OR-only drawing (that changes hue on tiles).
 * A=shifted mask, B=constant plane value, C=destination, D=(A&B)|(~A&C).
 * Every row has an explicit zero-masked extra word when shifted. */
static void monoBob(tBitMap *bm, WORD screenX, WORD screenY, UBYTE colour) {
	UWORD x = (UWORD)(screenX + MARGIN), y = (UWORD)(screenY + 8);
	UWORD shift = x & 15, words = shift ? 3 : 2;
	ULONG off = (ULONG)y * bm->BytesPerRow + ((x >> 4) << 1);
	for(UWORD plane = 0; plane < BPP; ++plane) {
		blitWait();
		g_pCustom->bltcon0 = (shift << 12) | USEA | USEC | USED | MINTERM_COOKIE;
		g_pCustom->bltcon1 = 0;
		g_pCustom->bltafwm = 0xFFFF;
		g_pCustom->bltalwm = shift ? 0 : 0xFFFF;
		g_pCustom->bltamod = 4 - words * 2;
		g_pCustom->bltcmod = g_pCustom->bltdmod = bm->BytesPerRow - words * 2;
		g_pCustom->bltbdat = (colour & (1 << plane)) ? 0xFFFF : 0;
		g_pCustom->bltapt = s_sprite.data + 12;
		g_pCustom->bltcpt = g_pCustom->bltdpt = bm->Planes[plane] + off;
		g_pCustom->bltsize = (32 << 6) | words;
	}
}
static void drawPlayer(Page *page) {
	if(page->valid) {
		/* Word-expanded rect, same src/dst coords: restore neighbour bits too. */
		blitCopyAligned(s_pristine, page->x, page->y, page->bitmap,
			page->x, page->y, page->width, 32);
	}
	monoBob(page->bitmap, s_spriteX, s_spriteY, 17);
	page->x = (s_spriteX + MARGIN) & ~15;
	page->y = s_spriteY + 8;
	page->width = ((s_spriteX + MARGIN) & 15) ? 48 : 32;
	page->valid = 1;
}
static void copyRoom(tBitMap *dst) {
	/* BLTSIZE height is 10 bits. 256*5 overflows, 128*5 does not. */
	blitCopyAligned(s_pristine, 0, 0, dst, 0, 0, WIDTH, 128);
	blitCopyAligned(s_pristine, 0, 128, dst, 0, 128, WIDTH, 128);
}
static void drawStatus(void) {
	char status[64];
	if(s_memoryOverlay) {
		snprintf(status, sizeof(status), "CHIP %luK OTHER %luK FREE %luK/%luK",
			s_chipUsed >> 10, s_otherUsed >> 10, s_chipFree >> 10, s_otherFree >> 10);
	}
	else {
		snprintf(status, sizeof(status), "#%u %d,%d DRAW %u L",
			s_room, (WORD)be16(s_record + 4), (WORD)be16(s_record + 6), s_lines[s_room]);
	}
	drawText(s_pristine, MARGIN, 0, status);
}

static void showRoom(UWORD id) {
	s_room = id;
	s_record = roomRecord(id);
	const short *room = roompack_get(id);
	UWORD count = be16(s_record + 8);
	const UBYTE *tiles = s_tiles[s_record[1]].data + 8;
	for(UWORD i = 0; i < TILE_LIMIT; ++i) s_tilePointers[i] = tiles; /* blank */
	for(UWORD i = 0; i < count; ++i) {
		const UBYTE *pair = s_record + RG_FIXED + i * 4;
		s_tilePointers[be16(pair)] = tiles + (ULONG)be16(pair + 2) * 40;
	}
	/* Measure full clear + static room assembly, with display DMA still on.
	 * Pack decoding, labels, two-page copies, and VBL waits are excluded. */
	/* Bitplane DMA off while assembling: with 5 lores planes the display steals CPU
	 * cycles, and without fast RAM all code and data share that bus. */
	viewLoad(0);
	ULONG start = rasterStamp();
	/* Only the parts that are ever drawn: status row, 320x240 room area, name row. */
	blitRect(s_pristine, MARGIN, 0, 320, HEIGHT, 0);
	blitWait();
	if(!(be16(s_record + 2) & 1)) {
		/* Interleaved bitmap: plane p of row r is at r * STRIDE + p * PLANE_ROW, so every
		 * byte of a tile has a constant offset from its top-left byte. The source is
		 * plane-major (8 rows of plane 0, then plane 1...), read sequentially. */
		const WORD *pTile = room;
		UBYTE *pRow = s_pristine->Planes[0] + 8 * STRIDE + MARGIN / 8;
		for(UWORD ty = 0; ty < 30; ++ty, pRow += 8 * STRIDE) {
			UBYTE *dst = pRow;
			for(UWORD tx = 0; tx < 40; ++tx, ++dst) {
				WORD tile = *pTile++;
				if(tile <= 0) continue;
				if(tile >= TILE_LIMIT) roompack_fatal("tile index", id);
				const UBYTE *src = s_tilePointers[tile];
				/* move.b (a1)+,d16(a0): 16 cycles per byte vs 20 for the d16(a1) form
				 * GCC picks. Offsets: r * STRIDE + p * PLANE_ROW. */
#define TB(p, r) "move.b (%0)+," #r "*240+" #p "*48(%1)\n\t"
#define TP(p) TB(p, 0) TB(p, 1) TB(p, 2) TB(p, 3) TB(p, 4) TB(p, 5) TB(p, 6) TB(p, 7)
				_Static_assert(STRIDE == 240 && PLANE_ROW == 48, "tile asm offsets");
				__asm__ volatile(TP(0) TP(1) TP(2) TP(3)
					: "+a"(src) : "a"(dst) : "memory");
#undef TP
#undef TB
			}
		}
	}
	s_lines[id] = rasterDelta(start);
	if(be16(s_record + 2) & 1) {
		drawText(s_pristine, MARGIN + 16, 104, "29 TILE COLOURS EXCEED 15 SLOTS");
		drawText(s_pristine, MARGIN + 16, 120, "UNSUPPORTED - NO SILENT QUANTIZE");
	}
	drawStatus();
	const char *name = (const char *)s_record + 44;
	drawText(s_pristine, MARGIN + (320 - strlen(name) * 8) / 2, 248, name);

	/* Old room stays intact while pristine is assembled. Blank only for the
	 * two-page refresh/palette handover, never paint on a displayed page. */
	viewLoad(0);
	start = rasterStamp();
	for(UWORD i = 0; i < 2; ++i) {
		copyRoom(s_pages[i].bitmap);
		s_pages[i].valid = 0;
		drawPlayer(&s_pages[i]);
	}
	blitWait();
	s_copyLines = rasterDelta(start);
	for(UWORD i = 0; i < 16; ++i) s_vport->pPalette[i] = be16(s_record + 12 + i * 2);
	s_vport->pPalette[16] = 0xFFF;
	s_vport->pPalette[17] = 0xAEE;
	viewProcessManagers(s_view);
	copProcessBlocks();
	viewLoad(s_view);
	vPortWaitForEnd(s_vport);
	logWrite("Room %u: draw %u lines, both pages+bobs %u lines\n", id, s_lines[id], s_copyLines);
}

static void moveRoom(WORD dx, WORD dy) {
	WORD x = (WORD)be16(s_record + 4) + dx, y = (WORD)be16(s_record + 6) + dy;
	for(UWORD id = 0; id < s_roomCount; ++id) {
		const UBYTE *r = roomRecord(id);
		if(r[0] == s_record[0] && (WORD)be16(r + 4) == x && (WORD)be16(r + 6) == y) {
			showRoom(id);
			return;
		}
	}
}
static void cycleArea(void) {
	UBYTE area = (s_record[0] + 1) % 5;
	for(UWORD id = 0; id < s_roomCount; ++id) {
		const UBYTE *r = roomRecord(id);
		if(r[0] == area && (WORD)be16(r + 4) != -32768) {
			showRoom(id);
			return;
		}
	}
}

void genericCreate(void) {
	s_chipBefore = AvailMem(MEMF_CHIP);
	s_otherBefore = AvailMem(MEMF_FAST);
	if(!systemIsPal()) {
		PutStr((CONST_STRPTR)"VVVVVV browser requires PAL.\n");
		gameExit();
		return;
	}
	if(!loadAsset(&s_rooms, "data/rooms.pak", MEMF_ANY) ||
		!loadAsset(&s_gfx, "data/roomgfx.pak", MEMF_ANY) ||
		!loadAsset(&s_tiles[0], "data/tiles0.bin", MEMF_ANY) ||
		!loadAsset(&s_tiles[1], "data/tiles1.bin", MEMF_ANY) ||
		!loadAsset(&s_tiles[2], "data/tiles2.bin", MEMF_ANY) ||
		!loadAsset(&s_sprite, "data/sprites.bin", MEMF_CHIP) ||
		!loadAsset(&s_font, "data/font.bin", MEMF_ANY) || !validateAssets()) {
		PutStr((CONST_STRPTR)"VVVVVV: missing, corrupt or incompatible data/ assets.\n");
		gameExit();
		return;
	}
	keyCreate();
	joyOpen();
	s_inputReady = 1;
	s_view = viewCreate(0, TAG_VIEW_GLOBAL_PALETTE, 1, TAG_VIEW_WINDOW_HEIGHT, HEIGHT, TAG_DONE);
	if(!s_view) { gameExit(); return; }
	s_vport = vPortCreate(0, TAG_VPORT_VIEW, s_view, TAG_VPORT_BPP, BPP,
		TAG_VPORT_WIDTH, 320, TAG_VPORT_HEIGHT, HEIGHT, TAG_DONE);
	if(!s_vport) { gameExit(); return; }
	s_buffer = simpleBufferCreate(0, TAG_SIMPLEBUFFER_VPORT, s_vport,
		TAG_SIMPLEBUFFER_BOUND_WIDTH, WIDTH, TAG_SIMPLEBUFFER_BOUND_HEIGHT, HEIGHT,
		TAG_SIMPLEBUFFER_BITMAP_FLAGS, BMF_CLEAR | BMF_INTERLEAVED,
		TAG_SIMPLEBUFFER_IS_DBLBUF, 1, TAG_SIMPLEBUFFER_USE_X_SCROLLING, 0, TAG_DONE);
	s_pristine = bitmapCreate(WIDTH, HEIGHT, BPP, BMF_CLEAR | BMF_INTERLEAVED);
	if(!s_buffer || !s_pristine) { gameExit(); return; }
	cameraSetCoord(s_buffer->pCamera, MARGIN, 0);
	s_pages[0].bitmap = s_buffer->pBack;
	s_pages[1].bitmap = s_buffer->pFront;
	viewProcessManagers(s_view);
	copProcessBlocks();
	viewLoad(s_view);
	s_chipFree = AvailMem(MEMF_CHIP);
	s_otherFree = AvailMem(MEMF_FAST);
	s_chipUsed = s_chipBefore - s_chipFree;
	s_otherUsed = s_otherBefore - s_otherFree;
	systemUnuse();
	s_osUnused = 1;
	s_ready = 1;
	showRoom(0); /* Spacestation2 rn(50,50) => (112,114), Outer Hull. */
}

void genericProcess(void) {
	if(!s_ready) { gameExit(); return; }
	keyProcess();
	joyProcess();
	if(keyUse(KEY_ESCAPE)) { gameExit(); return; }
	if(keyUse(KEY_TAB)) cycleArea();
	if(keyUse(KEY_H)) {
		/* Actual new-game start, unlike this browser's Outer Hull default. */
		for(UWORD id = 0; id < s_roomCount; ++id) {
			const UBYTE *r = roomRecord(id);
			if(r[0] == 1 && be16(r + 4) == 104 && be16(r + 6) == 110) {
				showRoom(id);
				break;
			}
		}
	}
	if(keyUse(KEY_U)) {
		/* Diagnostics shortcut: first explicitly unsupported palette. */
		for(UWORD id = 0; id < 422; ++id) if(be16(roomRecord(id) + 2) & 1) {
			showRoom(id);
			break;
		}
	}
	if(keyUse(KEY_R)) { s_spriteX = 144; s_spriteY = 176; }
	if(keyUse(KEY_M)) {
		s_memoryOverlay ^= 1;
		showRoom(s_room);
	}
	/* N/PREV permit the disconnected test rooms and the palette exceptions. */
	if(keyUse(KEY_N) || keyUse(KEY_B)) {
		WORD step = keyCheck(KEY_B) ? -1 : 1;
		WORD id = s_room;
		do {
			id += step;
			if(id < 0) id = 421;
			if(id > 421) id = 0;
		} while((WORD)be16(roomRecord(id) + 4) == -32768);
		showRoom(id);
	}
	UBYTE fire = joyCheck(JOY1_FIRE);
	if(keyUse(KEY_LEFT) || keyUse(KEY_J) || (!fire && joyUse(JOY1_LEFT))) moveRoom(-1, 0);
	if(keyUse(KEY_RIGHT) || keyUse(KEY_L) || (!fire && joyUse(JOY1_RIGHT))) moveRoom(1, 0);
	if(keyUse(KEY_UP) || keyUse(KEY_I) || (!fire && joyUse(JOY1_UP))) moveRoom(0, -1);
	if(keyUse(KEY_DOWN) || keyUse(KEY_K) || (!fire && joyUse(JOY1_DOWN))) moveRoom(0, 1);
	/* Fixed 25Hz test-sprite update, 50Hz page presentation. No catch-up heap work. */
	s_tick ^= 1;
	if(s_tick) {
		WORD dx = keyCheck(KEY_P) - keyCheck(KEY_O);
		WORD dy = keyCheck(KEY_A) - keyCheck(KEY_Q);
		if(fire) {
			dx += joyCheck(JOY1_RIGHT) - joyCheck(JOY1_LEFT);
			dy += joyCheck(JOY1_DOWN) - joyCheck(JOY1_UP);
		}
		s_spriteX += dx * 2;
		s_spriteY += dy * 2;
		if(s_spriteX < -31) s_spriteX = -31;
		if(s_spriteX > 319) s_spriteX = 319;
		if(s_spriteY < 0) s_spriteY = 0;
		if(s_spriteY > 208) s_spriteY = 208;
	}
	Page *page = s_buffer->pBack == s_pages[0].bitmap ? &s_pages[0] : &s_pages[1];
	drawPlayer(page);
	blitWait();
	viewProcessManagers(s_view);
	copProcessBlocks();
	vPortWaitForEnd(s_vport);
}

void genericDestroy(void) {
	if(s_view) { blitWait(); viewLoad(0); }
	if(s_osUnused) { systemUse(); s_osUnused = 0; }
	/* Release build keeps measurement evidence without logging per frame. */
	if(s_ready) {
		tFile *file = diskFileOpen("metrics.txt", DISK_FILE_MODE_WRITE, 1);
		if(file) {
			char line[128];
			snprintf(line, sizeof(line),
				"Startup allocations: chip=%lu other=%lu; free chip=%lu other=%lu\n",
				s_chipUsed, s_otherUsed, s_chipFree, s_otherFree);
			fileWriteStr(file, line);
			snprintf(line, sizeof(line), "Last transition room %u: two page copies + bobs=%u lines\n",
				s_room, s_copyLines);
			fileWriteStr(file, line);
			fileWriteStr(file, "Room draw = clear+tile assembly, DMA active; excludes decode/text/page copies.\n");
			for(UWORD id = 0; id < s_roomCount; ++id) if(s_lines[id]) {
				snprintf(line, sizeof(line), "room %u: %u PAL raster lines\n", id, s_lines[id]);
				fileWriteStr(file, line);
			}
			fileClose(file);
		}
	}
	if(s_inputReady) { joyClose(); keyDestroy(); }
	if(s_pristine) bitmapDestroy(s_pristine);
	if(s_view) viewDestroy(s_view);
	s_view = 0;
	freeAsset(&s_font);
	freeAsset(&s_sprite);
	for(UWORD i = 0; i < 3; ++i) freeAsset(&s_tiles[i]);
	freeAsset(&s_gfx);
	freeAsset(&s_rooms);
}

void roompack_fatal(const char *msg, int id) {
	/* The reader's contract is noreturn. Restore the machine, not a Guru loop. */
	(void)id;
	genericDestroy();
	copDestroy();
	blitManagerDestroy();
	timerDestroy();
	memDestroy();
	logClose();
	systemDestroy();
	PutStr((CONST_STRPTR)"VVVVVV room pack error: ");
	PutStr((STRPTR)msg);
	PutStr((CONST_STRPTR)"\n");
	exit(20);
}
