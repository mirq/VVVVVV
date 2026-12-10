/* VVVVVV on the A500: ACE generic main glue. The original game logic runs one tick per two PAL frames
 * (25 Hz); the retained-mode renderer (sdl_amiga.cpp + hw.c) paints on the back page during the tick
 * and the page flips when the game presents. OS policy: the OS stays ALIVE (no systemUnuse): music
 * streams from disk through ACE's file API. */
/* ACE's generic main() is renamed so main() below can run it on a bigger stack */
#define main vvvAceMain
#include <ace/generic/main.h>
#undef main
#include <ace/managers/key.h>
#include <ace/managers/joy.h>
#include <ace/utils/disk_file.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>
#include "hw.h"
#include "paula.h"
#include "roompack.h"
#include "prof.h"
UBYTE *vvvFsLoad(const char *path, ULONG *len);
void free(void *p);
#include <bartman/gcc8_c_support.h>
/* KPrintF goes to the serial port character by character with busy waits when not running
 * under Bartman's UAE: a few lines per frame cost thousands of raster lines. Debug only. */
#ifdef VVV_DEBUG_LOG
#define DBG(...) KPrintF(__VA_ARGS__)
#else
#define DBG(...) do { } while(0)
#endif

/* C++ side (port/src/main.cpp, sdl_amiga.cpp) */
extern UBYTE vvv_port_init(void);
extern void vvv_port_tick(UBYTE render);
extern void vvv_port_shutdown(void);
extern void vvv_set_key(unsigned code, int down);

UWORD vvvLastRoomId = 0xFFFF;

/* Level classes are compiled with -Droompack_get=vvv_roompack_get: the last room requested while a room
 * loads identifies its graphics record. Tower maps use roompack_load and keep the last room id. */
const short *vvv_roompack_get(int id) {
	vvvLastRoomId = (UWORD)id;
	return roompack_get(id);
}
void vvv_roompack_load(int id, short *dst, unsigned long n) {
	roompack_load(id, dst, n);
}

/* ---- audio hooks used by port/src/Music.cpp ---- */
static UBYTE s_audio;
void vvv_music_play(int song) {
	if(!s_audio) {
		return;
	}
	char path[40];
	snprintf(path, sizeof(path), "data/music/%02d.v6m", song);
	paulaMusicPlay(path); /* missing file: stay silent */
}
void vvv_music_stop(void) {
	if(s_audio) {
		paulaMusicStop();
	}
}
void vvv_music_volume(int volume) {
	/* game volume 0..256 -> Paula 0..64 */
	if(s_audio) {
		paulaMusicSetVolume((UBYTE)(volume < 0 ? 0 : volume > 256 ? 64 : volume >> 2));
	}
}
void vvv_sfx_play(int sfx) {
	if(s_audio) {
		paulaSfxPlay((UBYTE)sfx, 64);
	}
}

/* ---- perf (PAL raster lines) ---- */
static ULONG s_tStart, s_tLogic;
static UWORD s_logicLines, s_renderLines, s_tickLines, s_maxTick, s_ticks;
#ifndef VVV_MAX_SKIP
#define VVV_MAX_SKIP 2 /* logic-only ticks in a row before a frame is drawn regardless */
#endif
static ULONG s_skippedTotal;
static ULONG s_overlaySum;
static UBYTE s_tickRenders = 1; /* the current tick draws a frame */
static ULONG s_sumTick, s_sumLogic, s_sumRender;
static UWORD s_lastTick, s_lastLogic, s_lastRender;
#ifndef VVV_OVERLAY_DEFAULT
#define VVV_OVERLAY_DEFAULT 0
#endif
static UBYTE s_overlay = VVV_OVERLAY_DEFAULT, s_f10Held;
static UWORD s_overlayLines;
static ULONG s_fnStart, s_fnSum[16];
void vvv_perf_mark(int what) {
	if(what >= 200) {
		UWORD l = hwRasterDelta(s_fnStart);
		if(what - 200 < 16) s_fnSum[what - 200] += l;
		return;
	}
	if(what >= 100) {
		s_fnStart = hwRasterStamp();
		return;
	}
	if(what == 0) {
		s_tStart = hwRasterStamp();
	}
	else if(what == 1) {
		s_logicLines = hwRasterDelta(s_tStart);
		s_tLogic = hwRasterStamp();
	}
	else {
		s_renderLines = hwRasterDelta(s_tLogic);
		s_tickLines = hwRasterDelta(s_tStart);
		if(s_overlay) {
			/* the overlay's own cost (drawn in this tick's present, if any) */
			s_renderLines -= s_overlayLines < s_renderLines ? s_overlayLines : s_renderLines;
			s_tickLines -= s_overlayLines < s_tickLines ? s_overlayLines : s_tickLines;
			s_overlaySum += s_overlayLines;
			s_overlayLines = 0;
		}
		if(s_tickRenders) {
			/* the overlay shows drawn ticks only (logic-only ticks are cheap) */
			s_lastTick = s_tickLines; s_lastLogic = s_logicLines; s_lastRender = s_renderLines;
		}
		++s_ticks;
		s_sumTick += s_tickLines; s_sumLogic += s_logicLines; s_sumRender += s_renderLines;
		if(s_tickLines > s_maxTick) {
			s_maxTick = s_tickLines;
		}
	}
}

static ULONG s_profShow[6];
static UWORD s_lastKey, s_calRegs, s_calMem;
static UWORD s_profShowN[3];
extern UBYTE vvv_overlay_text(const UWORD *glyphs, int n, int x, int y, UBYTE r, UBYTE g, UBYTE b);
static void overlayLine(UWORD y, const char *line) {
	UWORD glyphs[40];
	int n = 0;
	UBYTE bg = hwPen(0, 0, 0);
	hwFill(0, y, 8 * (WORD)strlen(line) + 2, 10, bg, 0);
	for(; line[n] && n < 40; ++n) {
		glyphs[n] = (UBYTE)line[n];
	}
	vvv_overlay_text(glyphs, n, 1, y + 1, 255, 255, 0);
}
static void drawOverlay(void) {
	char line[48];
	snprintf(line, sizeof(line), "L%u R%u T%u A%lu M%u", s_lastLogic, s_lastRender, s_lastTick,
		s_ticks ? s_sumTick / s_ticks : 0UL, s_maxTick);
	overlayLine(200, line);
	/* renderer internals for the last frame: frame begin (restore), present, fills (count),
	 * masks (count), texture copies total */
	snprintf(line, sizeof(line), "B%lu P%lu F%lu/%u M%lu/%u C%lu", s_profShow[0], s_profShow[1],
		s_profShow[2], s_profShowN[0], s_profShow[3], s_profShowN[1], s_profShow[5]);
	overlayLine(210, line);
	{
		extern UWORD g_hwFull, g_hwRects, g_hwBaseSwitch, g_hwBegins, g_hwWaitLines;
		extern int vvv_port_debug_state(int what);
		/* S logic-only ticks, K ticks, V PAL frames (game speed = 2K/V), O overlay lines (its own
		 * cost, excluded from L/R/T), W wait for the flip, GS game state */
		snprintf(line, sizeof(line), "S%lu K%u V%u GS%d P%d,%d F%d", s_skippedTotal, s_ticks,
			g_sTimerManager.uwFrameCounter, vvv_port_debug_state(0), vvv_port_debug_state(10),
			vvv_port_debug_state(11), vvv_port_debug_state(12));
		g_hwFull = g_hwRects = g_hwBaseSwitch = g_hwBegins = 0;
	}
	overlayLine(220, line);
#ifdef VVV_PROFILE
	{
		/* top code addresses (ELF .text offsets, 16-byte buckets): map with prof_report.py --addr */
		static unsigned long s_addr[12];
		static unsigned short s_cnt[12];
		static UWORD s_refresh;
		if(++s_refresh >= 10) {
			s_refresh = 0;
			profTop(12, s_addr, s_cnt);
		}
		for(UWORD i = 0; i < 12; i += 3) {
			snprintf(line, sizeof(line), "%05lx %3u %05lx %3u %05lx %3u", s_addr[i], s_cnt[i],
				s_addr[i + 1], s_cnt[i + 1], s_addr[i + 2], s_cnt[i + 2]);
			overlayLine(150 + i / 3 * 10, line);
		}
	}
#endif
}

/* called from vvv_present() (C++) for a frame that was not drawn (static-frame skipping): keep the
 * overlay's colour slots allocated so its text keeps its colour on the reused pages */
void vvvPresentSkipped(void) {
	if(s_overlay) {
		(void)hwPen(0, 0, 0);
		(void)hwPen(255, 255, 0);
	}
}

/* called from vvv_present() (C++): last chance to draw on the finished frame, then flip */
extern ULONG g_hwProf[6]; extern UWORD g_hwProfN[3]; extern ULONG g_mallocCount, g_freeCount;
void vvvPresent(void) {
	{ static UWORD n; if(n < 8 || (n % 25) == 0) DBG("vvv: fn %ld %ld %ld %ld %ld %ld render=%ld\n", (long)s_fnSum[0], (long)s_fnSum[1], (long)s_fnSum[2], (long)s_fnSum[3], (long)s_fnSum[4], (long)s_fnSum[5], (long)s_fnSum[15]); memset(s_fnSum, 0, sizeof(s_fnSum)); DBG("vvv: malloc=%ld free=%ld\n", (long)g_mallocCount, (long)g_freeCount); g_mallocCount = g_freeCount = 0; DBG("vvv: prof begin=%ld present=%ld fill=%ld(%ld) mask=%ld(%ld) sdlcopy=%ld\n", (long)g_hwProf[0], (long)g_hwProf[1], (long)g_hwProf[2], (long)g_hwProfN[0], (long)g_hwProf[3], (long)g_hwProfN[1], (long)g_hwProf[5]); ++n; memcpy(s_profShow, g_hwProf, sizeof(s_profShow)); memcpy(s_profShowN, g_hwProfN, sizeof(s_profShowN)); memset(g_hwProf, 0, sizeof(g_hwProf)); memset(g_hwProfN, 0, sizeof(g_hwProfN)); }
	{ static UWORD n; if(n < 12 || (n % 100) == 0) DBG("vvv: present #%ld active=%ld L%ld R%ld\n", (long)n, (long)hwFrameActive(), (long)s_logicLines, (long)s_renderLines); ++n; }
	if(s_overlay && hwFrameActive()) {
		/* keep the overlay's own cost out of the render figure */
		ULONG t0 = hwRasterStamp();
		drawOverlay();
		s_overlayLines = hwRasterDelta(t0);
	}
	hwFramePresent();
}

/* ---- input ---- */
typedef struct { UBYTE ace; UWORD sdl; } KeyMap;
#define SDLK_LEFT_ 0x40000050u
#define SDLK_RIGHT_ 0x4000004fu
#define SDLK_UP_ 0x40000052u
#define SDLK_DOWN_ 0x40000051u
static const struct { UBYTE ace; ULONG sdl; } s_keys[] = {
	{KEY_LEFT, SDLK_LEFT_}, {KEY_RIGHT, SDLK_RIGHT_}, {KEY_UP, SDLK_UP_}, {KEY_DOWN, SDLK_DOWN_},
	{KEY_SPACE, 32}, {KEY_RETURN, 13}, {KEY_ESCAPE, 27}, {KEY_BACKSPACE, 8}, {KEY_TAB, 9},
	{KEY_A, 'a'}, {KEY_B, 'b'}, {KEY_C, 'c'}, {KEY_D, 'd'}, {KEY_E, 'e'}, {KEY_F, 'f'}, {KEY_G, 'g'},
	{KEY_H, 'h'}, {KEY_I, 'i'}, {KEY_J, 'j'}, {KEY_K, 'k'}, {KEY_L, 'l'}, {KEY_M, 'm'}, {KEY_N, 'n'},
	{KEY_O, 'o'}, {KEY_P, 'p'}, {KEY_Q, 'q'}, {KEY_R, 'r'}, {KEY_S, 's'}, {KEY_T, 't'}, {KEY_U, 'u'},
	{KEY_V, 'v'}, {KEY_W, 'w'}, {KEY_X, 'x'}, {KEY_Y, 'y'}, {KEY_Z, 'z'},
};
/* Key presses are latched until the next poll: ACE only keeps the current state, so a tap that
 * starts and ends while a slow frame is drawn would otherwise never reach the game. */
extern void onRawKeyInput(UBYTE ubRawKey); /* ACE's handler (key.c) */
static volatile UBYTE s_keyLatch[128];
static void latchingKeyInput(UBYTE ubRawKey) {
	if(!(ubRawKey & 0x80)) {
		s_keyLatch[ubRawKey & 0x7F] = 1;
	}
	onRawKeyInput(ubRawKey);
}

static void pollInput(void) {
	keyProcess();
	joyProcess();
	/* The game's key map is a std::map: only pass on keys whose state changed. */
	static UBYTE s_prev[sizeof(s_keys) / sizeof(s_keys[0])];
	UBYTE joyL = joyCheck(JOY1_LEFT), joyR = joyCheck(JOY1_RIGHT), joyU = joyCheck(JOY1_UP);
	UBYTE joyD = joyCheck(JOY1_DOWN), joyF = joyCheck(JOY1_FIRE), joyF2 = joyCheck(JOY1_FIRE2);
	for(UBYTE i = 0; i < sizeof(s_keys) / sizeof(s_keys[0]); ++i) {
		/* joystick (port 2): directions = cursors, fire = flip/action (space), fire 2 = map (enter) */
		UBYTE down = keyCheck(s_keys[i].ace) | s_keyLatch[s_keys[i].ace];
		s_keyLatch[s_keys[i].ace] = 0;
		switch(s_keys[i].sdl) {
			case SDLK_LEFT_: down |= joyL; break;
			case SDLK_RIGHT_: down |= joyR; break;
			case SDLK_UP_: down |= joyU; break;
			case SDLK_DOWN_: down |= joyD; break;
			case 32: down |= joyF; break;
			case 13: down |= joyF2; break;
			default: break;
		}
		if(down != s_prev[i]) {
			s_prev[i] = down;
			vvv_set_key(s_keys[i].sdl, down);
		}
	}
}

/* ---- startup ---- */
static UBYTE *s_rooms;
static ULONG s_roomsSize;
static UBYTE s_hwReady, s_inputReady, s_gameReady;
static ULONG s_nextTick;
static ULONG s_chipAfter, s_otherAfter;

static UBYTE loadRooms(void) {
	tFile *f = diskFileOpen("data/rooms.pak", DISK_FILE_MODE_READ, 1);
	if(!f) {
		return 0;
	}
	s_roomsSize = (ULONG)fileGetSize(f);
	s_rooms = memAlloc(s_roomsSize, MEMF_ANY);
	UBYTE ok = s_rooms && fileReadBytes(f, s_rooms, s_roomsSize) == s_roomsSize;
	fileClose(f);
	return ok && roompack_init(s_rooms, s_roomsSize) == 0;
}

void genericCreate(void) {
	ULONG chipBefore = AvailMem(MEMF_CHIP), anyBefore = AvailMem(MEMF_ANY);
	if(!systemIsPal()) {
		PutStr((CONST_STRPTR)"VVVVVV requires PAL.\n");
		gameExit();
		return;
	}
	DBG("vvv: genericCreate\n");
	if(!loadRooms()) {
		PutStr((CONST_STRPTR)"VVVVVV: data/rooms.pak missing or corrupt.\n");
		gameExit();
		return;
	}
	keyCreate();
	systemSetKeyInputHandler(latchingKeyInput);
	joyOpen();
	s_inputReady = 1;
	DBG("vvv: rooms ok\n");
	UBYTE err = hwCreate();
	DBG("vvv: hwCreate=%d\n", err);
	if(err) {
		PutStr((CONST_STRPTR)"VVVVVV: missing or corrupt data/ graphics (see README).\n");
		gameExit();
		return;
	}
	s_hwReady = 1;
	if(paulaCreate() == 0) {
		s_audio = 1;
		for(UBYTE i = 0; i < 28; ++i) {
			char path[32];
			snprintf(path, sizeof(path), "data/sfx/%02u.sfx", i);
			paulaSfxLoad(i, path);
		}
	}
	DBG("vvv: audio done\n");
	if(!vvv_port_init()) {
		PutStr((CONST_STRPTR)"VVVVVV: game init failed.\n");
		gameExit();
		return;
	}
	DBG("vvv: game init done\n");
	s_gameReady = 1;
	s_chipAfter = AvailMem(MEMF_CHIP);
	s_otherAfter = AvailMem(MEMF_ANY) - s_chipAfter;
	(void)chipBefore; (void)anyBefore;
	s_nextTick = g_sTimerManager.uwFrameCounter;
	profStart();
	{
		/* Testing aid: debugstart.txt next to the exe ("rx,ry,x,y[,gravity]" or "mode N") starts a new game
		 * there instead of showing the title. Never shipped in release packages. */
		extern UBYTE vvv_port_start_at(int rx, int ry, int x, int y, int g);
		ULONG len = 0;
		UBYTE *spec = vvvFsLoad("debugstart.txt", &len);
		extern UBYTE vvv_port_start_mode(int mode);
		extern void vvv_port_set_flipmode(int on);
		/* "flip" anywhere in the file: start in flip mode */
		for(ULONG i = 0; spec && i + 4 <= len; ++i) {
			if(spec[i] == 'f' && spec[i + 1] == 'l' && spec[i + 2] == 'i' && spec[i + 3] == 'p') {
				vvv_port_set_flipmode(1);
				break;
			}
		}
		UBYTE finalColour = 0;
		for(ULONG i = 0; spec && i + 4 <= len; ++i) {
			if(spec[i] == 'f' && spec[i + 1] == 'c' && spec[i + 2] == 'o' && spec[i + 3] == 'l') {
				finalColour = 1;
				break;
			}
		}
		if(spec && len > 0 && spec[0] == 'm' && len > 1 && spec[1] == 'o') {
			/* "mode N": a StartMode (time trial, intermission, secret lab...) */
			int n = 0;
			for(ULONG i = 0; i < len; ++i) if(spec[i] >= '0' && spec[i] <= '9') n = n * 10 + (spec[i] - '0');
			free(spec);
			spec = 0;
			vvv_port_start_mode(n);
			if(finalColour) {
				extern void vvv_port_debug_finalcolour(void);
				vvv_port_debug_finalcolour();
			}
		}
		if(spec) {
			int v[5] = {0, 0, 0, 0, 0}, k = 0, neg = 0, have = 0;
			for(ULONG i = 0; i < len && k < 5; ++i) {
				char c = (char)spec[i];
				if(c == '-') neg = 1;
				else if(c >= '0' && c <= '9') { v[k] = v[k] * 10 + (c - '0'); have = 1; }
				else if(have) { if(neg) v[k] = -v[k]; ++k; neg = 0; have = 0; }
			}
			if(have && k < 5) { if(neg) v[k] = -v[k]; ++k; }
			free(spec);
			if(k >= 4) {
				vvv_port_start_at(v[0], v[1], v[2], v[3], v[4]);
			}
		}
	}
#ifdef VVV_OVERLAY_DEFAULT
	/* calibration: 10000 x dbra (10 cycles taken) = 100000 CPU cycles = 220 PAL lines when the
	 * CPU is not slowed by DMA; and the same amount of memory reads from the code's RAM */
	{
		ULONG t0 = hwRasterStamp();
		__asm__ volatile("move.w #9999,%%d0\n1: dbra %%d0,1b" ::: "d0");
		s_calRegs = hwRasterDelta(t0);
		static volatile ULONG s_calBuf[64];
		t0 = hwRasterStamp();
		/* 2500 x (8 longword reads + dbra) ~ 2500 * (8 * 12 + 10) = 265000 cycles */
		__asm__ volatile(
			"lea %0,%%a0\n"
			"move.w #2499,%%d0\n"
			"1: move.l (%%a0),%%d1\n move.l (%%a0),%%d1\n move.l (%%a0),%%d1\n move.l (%%a0),%%d1\n"
			"move.l (%%a0),%%d1\n move.l (%%a0),%%d1\n move.l (%%a0),%%d1\n move.l (%%a0),%%d1\n"
			"dbra %%d0,1b" :: "m"(s_calBuf) : "d0", "d1", "a0");
		s_calMem = hwRasterDelta(t0);
	}
#endif
}

void genericProcess(void) {
	if(!s_gameReady) {
		gameExit();
		return;
	}
	keyProcess();
	if(keyUse(KEY_F10)) {
		s_overlay ^= 1;
	}
	/* Profiler: 9 resets, 0 writes profile.bin (FS-UAE keeps F-keys for itself and crashes on
	 * '[' from XTEST). */
	for(UWORD k = 0; k < 0x60; ++k) if(keyCheck(k)) s_lastKey = k;
#ifdef VVV_PROFILE
	{
		/* Reset once 30 s after start (boot noise); results show on the overlay. Writing
		 * profile.bin from the game has crashed FS-UAE's directory filesystem, so it is only
		 * done on request (key 0). */
		static UBYTE s_profState;
		static UWORD s_profStart;
		UWORD now = g_sTimerManager.uwFrameCounter;
		if(s_profState == 0) {
			s_profStart = now;
			s_profState = 1;
		}
		else if(s_profState == 1 && (UWORD)(now - s_profStart) >= 1500) {
			profReset();
			s_profState = 2;
		}

	}
#endif
	if(keyUse(KEY_9)) {
		profReset();
	}
	if(keyUse(KEY_0)) {
		profWrite();
	}
	if(keyUse(KEY_HELP)) {
		s_overlay ^= 1;
	}
	paulaUpdate();
	UWORD now = g_sTimerManager.uwFrameCounter;
	WORD late = (WORD)(now - (UWORD)s_nextTick);
	if(late >= 0) {
		/* Frame skipping: when a whole tick (2 frames) behind, run the logic without drawing, at
		 * most VVV_MAX_SKIP ticks in a row, so the game keeps its speed and the display rate
		 * drops instead. */
		static UBYTE s_skipped;
		UBYTE render = 1;
		if(late >= 2 && s_skipped < VVV_MAX_SKIP) {
			render = 0;
			++s_skipped;
			++s_skippedTotal;
		}
		else {
			s_skipped = 0;
		}
		s_tickRenders = render;
		pollInput();
		vvv_port_tick(render);
		/* 25 Hz: next tick two frames after this one was due; resynchronise only when far
		 * behind (loading, room rebuilds: half a second), so that skipped ticks can catch up
		 * even when one drawn frame takes several ticks' time (8 frames was too few: heavy
		 * rooms resynchronised every tick and never skipped) */
		s_nextTick = (UWORD)(s_nextTick + 2);
		if((WORD)(g_sTimerManager.uwFrameCounter - (UWORD)s_nextTick) > 25) {
			s_nextTick = g_sTimerManager.uwFrameCounter;
		}
	}
	else {
		hwWaitFrame();
	}
}

void genericDestroy(void) {
	if(s_gameReady) {
		/* metrics for the report */
		tFile *file = diskFileOpen("metrics.txt", DISK_FILE_MODE_WRITE, 1);
		if(file) {
			char line[160];
			snprintf(line, sizeof(line), "free after init: chip=%lu other=%lu\n", s_chipAfter, s_otherAfter);
			fileWriteStr(file, line);
			if(s_ticks) {
				snprintf(line, sizeof(line), "ticks=%u avg lines: logic=%lu render=%lu tick=%lu max tick=%u (312 lines per PAL frame, tick budget 624), logic-only ticks %lu\n",
					s_ticks, s_sumLogic / s_ticks, s_sumRender / s_ticks, s_sumTick / s_ticks, s_maxTick, s_skippedTotal);
				fileWriteStr(file, line);
			}
			fileClose(file);
		}
		vvv_port_shutdown();
	}
	profStop();
	if(s_audio) {
		paulaDestroy();
	}
	if(s_hwReady) {
		hwDestroy();
	}
	if(s_inputReady) {
		joyClose();
		keyDestroy();
	}
	if(s_rooms) {
		memFree(s_rooms, s_roomsSize);
		s_rooms = 0;
	}
}

/* The game's own exit (VVV_exit: the main menu's "quit"): the full ACE teardown, so the OS gets
 * its display, interrupts and memory back (plain exit() left a black, dead screen). */
void vvv_platform_exit(int code) {
	genericDestroy();
	copDestroy();
	blitManagerDestroy();
	timerDestroy();
	memDestroy();
	logClose();
	systemDestroy();
	exit(code);
}

void roompack_fatal(const char *msg, int id) {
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

/* ---- stack ----
 * The original C++ code needs more than the 4 KB a Kickstart 1.3 Shell gives by default (a
 * deep call chain while saving crashed with a Guru), and KS 1.3 has no StackSwap(), so main()
 * switches to its own stack unless the Shell already provides one this big. */
#define VVV_STACK_SIZE 65536UL
int vvvCallOnStack(void *top, int (*fn)(void)); /* stack_switch.c */
int main(void) {
	struct Task *task = FindTask(0);
	ULONG current = (ULONG)task->tc_SPUpper - (ULONG)task->tc_SPLower;
	if(current >= VVV_STACK_SIZE) {
		return vvvAceMain();
	}
	UBYTE *stack = AllocMem(VVV_STACK_SIZE, MEMF_ANY);
	if(!stack) {
		return vvvAceMain();
	}
	APTR oldLower = task->tc_SPLower, oldUpper = task->tc_SPUpper;
	task->tc_SPLower = stack;
	task->tc_SPUpper = stack + VVV_STACK_SIZE;
	int result = vvvCallOnStack(stack + VVV_STACK_SIZE, vvvAceMain);
	task->tc_SPLower = oldLower;
	task->tc_SPUpper = oldUpper;
	FreeMem(stack, VVV_STACK_SIZE);
	return result;
}
