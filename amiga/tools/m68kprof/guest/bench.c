/* Bare-metal 68000 bench for m68kprof: the VVVVVV game (original logic + Amiga renderer front
 * end) without AmigaOS or ACE hardware. Display primitives are stubs, files and timing marks go
 * through the m68kprof host port.
 *
 * Replay: data/bench_replay.txt in the --root directory, the host replay format
 * (amiga/port/host/replays): "<ticks> [L R U D FLIP ENTER ESC MAP]" lines, "#" comments,
 * "@ticks N" sets the run length, "@reset" clears the profile at that point. Tick marks: tag 1 = logic done, tag 2 = render done,
 * tag 0 = end of tick.
 */
#include <stddef.h>
#include <string.h>
#include "hw.h"
#include "roompack.h"

/* ---------------------------------------------------------------- host port */
#define PORT ((volatile unsigned long *)0xF00000)
static unsigned long portCall(unsigned long cmd, unsigned long a, unsigned long b, unsigned long c) {
	PORT[1] = a; PORT[2] = b; PORT[3] = c;
	PORT[0] = cmd;
	return PORT[4];
}
static void portPuts(const char *s) { portCall(6, (unsigned long)s, 0, 0); }
static void portMark(unsigned long tag) { portCall(4, tag, 0, 0); }
static void portExit(void) { portCall(5, 0, 0, 0); for(;;) {} }

/* ---------------------------------------------------------------- memory (vvv_alloc.c) */
static unsigned char s_arena[6u << 20] __attribute__((aligned(4)));
static unsigned long s_arenaPos;
void *vvvSysAlloc(unsigned long size) {
	size = (size + 3) & ~3UL;
	if(s_arenaPos + size > sizeof(s_arena)) {
		portPuts("bench: out of arena memory");
		portExit();
	}
	void *p = s_arena + s_arenaPos;
	s_arenaPos += size;
	return p;
}
void vvvSysFree(void *p, unsigned long size) { (void)p; (void)size; }
void *malloc(size_t n);
int strncmp(const char *a, const char *b, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void free(void *p);

/* ---------------------------------------------------------------- files (amiga_fs.c API) */
static unsigned char *loadFile(const char *path, unsigned long *len) {
	unsigned long h = portCall(1, (unsigned long)path, 0, 0);
	*len = 0;
	if(h == 0xFFFFFFFFUL) {
		return 0;
	}
	unsigned long size = PORT[3];
	unsigned char *buf = (unsigned char *)malloc(size + 2);
	if(buf) {
		*len = portCall(2, h, (unsigned long)buf, size);
	}
	portCall(3, h, 0, 0);
	return buf;
}
void vvvFsInit(void) {}
unsigned char vvvFsExists(const char *path) {
	unsigned long h = portCall(1, (unsigned long)path, 0, 0);
	if(h == 0xFFFFFFFFUL) {
		return 0;
	}
	portCall(3, h, 0, 0);
	return 1;
}
/* saves live in memory (the host port is read-only) */
#define MEMFILES 8
static struct { char path[48]; unsigned char *data; unsigned long len; } s_memFiles[MEMFILES];
unsigned char vvvFsDelete(const char *path) {
	for(int i = 0; i < MEMFILES; ++i) if(s_memFiles[i].data && !strcmp(s_memFiles[i].path, path)) s_memFiles[i].data = 0;
	return 1;
}
unsigned char vvvFsSave(const char *path, const unsigned char *data, unsigned long len) {
	int slot = -1;
	for(int i = 0; i < MEMFILES; ++i) if(s_memFiles[i].data && !strcmp(s_memFiles[i].path, path)) slot = i;
	for(int i = 0; i < MEMFILES && slot < 0; ++i) if(!s_memFiles[i].data) slot = i;
	if(slot < 0 || strlen(path) >= sizeof(s_memFiles[0].path)) return 0;
	unsigned char *copy = (unsigned char *)malloc(len + 1);
	if(!copy) return 0;
	memcpy(copy, data, len);
	strcpy(s_memFiles[slot].path, path);
	s_memFiles[slot].data = copy;
	s_memFiles[slot].len = len;
	return 1;
}
unsigned char *vvvFsLoad(const char *path, unsigned long *len) {
	for(int i = 0; i < MEMFILES; ++i) if(s_memFiles[i].data && !strcmp(s_memFiles[i].path, path)) {
		unsigned char *copy = (unsigned char *)malloc(s_memFiles[i].len + 2);
		if(!copy) return 0;
		memcpy(copy, s_memFiles[i].data, s_memFiles[i].len);
		*len = s_memFiles[i].len;
		return copy;
	}
	return loadFile(path, len);
}

/* ---------------------------------------------------------------- display stubs (hw.h) */
typedef struct { unsigned char *data; unsigned long size; } Asset;
static Asset s_sprites[2], s_font, s_tmask[3], s_images[8];
static const char *const s_imageNames[8] = {"teleporter", "minimap", "gamecomplete", "levelcomplete",
	"flipgamecomplete", "fliplevelcomplete", "ending", "elephant"};
static unsigned char s_fontW[352 * 16], s_tileW[2][1200 * 16];
static UBYTE s_frameActive;
ULONG g_hwProf[6];
UWORD g_hwProfN[3];

static void load(Asset *a, const char *path) { a->data = loadFile(path, &a->size); }

UBYTE hwCreate(void) {
	char path[40];
	load(&s_sprites[0], "data/sprites.bin");
	load(&s_sprites[1], "data/flipsprites.bin");
	load(&s_font, "data/font.bin");
	for(int i = 0; i < 3; ++i) {
		strcpy(path, "data/tilemask0.bin");
		path[13] = (char)('0' + i);
		load(&s_tmask[i], path);
	}
	for(int i = 0; i < 8; ++i) {
		strcpy(path, "data/");
		strcat(path, s_imageNames[i]);
		strcat(path, ".bin");
		load(&s_images[i], path);
	}
	return (s_sprites[0].data && s_font.data && s_tmask[0].data) ? 0 : 1;
}
void hwDestroy(void) {}
const UBYTE *hwSprites(UBYTE flipped) { return s_sprites[flipped & 1].data; }
const UBYTE *hwFont(void) { return s_font.data; }
const UBYTE *hwTileMask(UBYTE set) { return s_tmask[set % 3].data; }
const UBYTE *hwImage(const char *name, ULONG *size) {
	for(int i = 0; i < 8; ++i) {
		if(s_images[i].data && !strcmp(s_imageNames[i], name)) {
			if(size) *size = s_images[i].size;
			return s_images[i].data;
		}
	}
	return 0;
}
static UWORD s_room;
void hwSetRoom(UWORD id) { s_room = id; }
UWORD hwRoomId(void) { return s_room; }
void hwRebuildPristine(const UWORD *cells) { (void)cells; }
void hwTowerMap(const WORD *cells, UWORD rows, UWORD camera, UWORD colour, UWORD key) {
	(void)cells; (void)rows; (void)camera; (void)colour; (void)key;
}
void hwTowerSpikes(WORD top, WORD bottom) { (void)top; (void)bottom; }
void hwTowerTile(UWORD tile, WORD x, WORD y, UWORD height) { (void)tile; (void)x; (void)y; (void)height; }
UBYTE hwWarpConfig(UBYTE type, UBYTE colour, UBYTE phase) {
	(void)type; (void)colour; (void)phase; return 0;
}
void hwFrameBegin(UBYTE base) { (void)base; s_frameActive = 1; }
UBYTE hwFrameActive(void) { return s_frameActive; }
void hwWaitFrame(void) {}
void hwFramePresent(void) { s_frameActive = 0; }
void hwPresentUnchanged(void) { s_frameActive = 0; }
void hwBeginPensOnly(void) {}
void hwPresentNothing(void) {}
void vvvPresentSkipped(void) {}
void hwDim(UBYTE amount) { (void)amount; }
UBYTE hwPen(UBYTE r, UBYTE g, UBYTE b) { return (UBYTE)(16 + ((r ^ g ^ b) & 15)); }
void hwFill(WORD x, WORD y, WORD w, WORD h, UBYTE pen, UBYTE behind) {
	(void)x; (void)y; (void)w; (void)h; (void)pen; (void)behind;
}
void hwPixel(WORD x, WORD y, UBYTE pen, UBYTE behind) { (void)x; (void)y; (void)pen; (void)behind; }
void hwBlitIdle(void) {}
void vvv_platform_exit(int code) { (void)code; portExit(); }
void hwFinalColour(UBYTE col) { (void)col; }
UBYTE hwMask2Blit(const UBYTE *t, const UBYTE *o, UWORD rb, UWORD w, UWORD h, WORD dx, WORD dy, UBYTE pen) { (void)t; (void)o; (void)rb; (void)w; (void)h; (void)dx; (void)dy; (void)pen; return 1; }
void hwDrawToPristine(UBYTE on) { (void)on; }
static UBYTE s_benchGen = 1;
UBYTE hwPristineGen(void) { return s_benchGen; }
UBYTE hwTowerActive(void) { return 0; }
UBYTE hwNameColour(UBYTE on, UBYTE r, UBYTE g, UBYTE b) { (void)r; (void)g; (void)b; return on ? 31 : 0; }
void hwSetFlip(UBYTE on) { (void)on; }
UBYTE hwStarSprites(UWORD n, const WORD *xs, const WORD *ys, const UBYTE *bright) { (void)n; (void)xs; (void)ys; (void)bright; return 1; }
UBYTE hwLineSprites(void) { return 1; }
UBYTE hwBobBlit(const UBYTE *m, WORD dx, WORD dy, UBYTE pen) { (void)m; (void)dx; (void)dy; (void)pen; return 1; }
void hwBackdrop(UBYTE r, UBYTE g, UBYTE b) { (void)r; (void)g; (void)b; }
void hwFillStripes(WORD x, WORD y, WORD w, WORD h, UBYTE penEven, UBYTE penOdd) { (void)x; (void)y; (void)w; (void)h; (void)penEven; (void)penOdd; }
void hwStars(UWORD n, const WORD *xs, const WORD *ys, const UBYTE *pens, UBYTE behind) { (void)n; (void)xs; (void)ys; (void)pens; (void)behind; }
UBYTE hwMaskBlit(const UBYTE *mask, UWORD rowBytes, UWORD w, UWORD h, WORD dx, WORD dy, UBYTE pen, UBYTE behind) {
	(void)mask; (void)rowBytes; (void)w; (void)h; (void)dx; (void)dy; (void)pen; (void)behind;
	return 1;
}
const UBYTE *hwFontW(void) { return s_fontW; }
UWORD hwFontCount(void) { return s_font.data ? (UWORD)((s_font.data[6] << 8) | s_font.data[7]) : 0; }
const UBYTE *hwTileMaskW(UBYTE set) { return s_tileW[set & 1]; }
void hwMask(const UBYTE *mask, UWORD rowBytes, UWORD srcX, UWORD srcY, UWORD w, UWORD h,
	WORD dx, WORD dy, UBYTE scale, UBYTE pen, UBYTE behind) {
	(void)mask; (void)rowBytes; (void)srcX; (void)srcY; (void)w; (void)h;
	(void)dx; (void)dy; (void)scale; (void)pen; (void)behind;
}
void hwPlanar(const UBYTE *pixels, UWORD w, UWORD h, WORD dx, WORD dy) {
	(void)pixels; (void)w; (void)h; (void)dx; (void)dy;
}
void *hwAllocChip(ULONG size) { return vvvSysAlloc(size); }
ULONG hwRasterStamp(void) { return 0; }
UWORD hwRasterDelta(ULONG start) { (void)start; return 0; }
ULONG hwChipFree(void) { return 0; }
ULONG hwOtherFree(void) { return 0; }

/* ---------------------------------------------------------------- amiga_main.c pieces */
extern UBYTE vvv_port_init(void);
extern void vvv_port_tick(UBYTE render);
extern void vvv_set_key(unsigned code, int down);
extern UBYTE vvv_port_start_at(int rx, int ry, int x, int y, int g);

UWORD vvvLastRoomId = 0xFFFF;
const short *vvv_roompack_get(int id) {
	vvvLastRoomId = (UWORD)id;
	return roompack_get(id);
}
void vvv_roompack_load(int id, short *dst, unsigned long n) { roompack_load(id, dst, n); }
void vvv_music_play(int song) { (void)song; }
void vvv_music_volume(int volume) { (void)volume; }
void vvv_music_stop(void) {}
void vvv_sfx_play(int sfx) { (void)sfx; }
void vvv_perf_mark(int what) {
	if(what == 1) portMark(1);       /* logic done */
	else if(what == 2) portMark(0);  /* tick done */
	else if(what == 115) portMark(3);/* render start: time since logic end = setup */
	else if(what == 215) portMark(2);/* render function done */
}
void vvvPresent(void) { hwFramePresent(); }
void roompack_fatal(const char *msg, int id) {
	(void)id;
	portPuts(msg);
	portExit();
}

/* ---------------------------------------------------------------- replay */
#define K_LEFT 0x40000050u
#define K_RIGHT 0x4000004fu
#define K_UP 0x40000052u
#define K_DOWN 0x40000051u
static const struct { const char *name; unsigned long code; } s_actions[] = {
	{"L", K_LEFT}, {"R", K_RIGHT}, {"U", K_UP}, {"D", K_DOWN}, {"FLIP", 32}, {"ENTER", 13},
	{"MAP", 13}, {"ESC", 27},
};
#define NACT (sizeof(s_actions) / sizeof(s_actions[0]))

int main(void) {
	unsigned long roomsLen, replayLen;
	unsigned char *rooms = loadFile("data/rooms.pak", &roomsLen);
	if(!rooms || roompack_init(rooms, roomsLen) != 0) {
		portPuts("bench: data/rooms.pak missing");
		portExit();
	}
	if(hwCreate() != 0) {
		portPuts("bench: graphics data missing");
		portExit();
	}
	if(!vvv_port_init()) {
		portPuts("bench: game init failed");
		portExit();
	}
	char *replay = (char *)loadFile("data/bench_replay.txt", &replayLen);
	if(!replay) {
		portPuts("bench: data/bench_replay.txt missing");
		portExit();
	}
	replay[replayLen] = 0;
	unsigned long maxTicks = 0x7FFFFFFF, tick = 0;
	portCall(7, 0, 0, 0); /* reset counters: init is not part of the profile */
	char *p = replay;
	while(*p && tick < maxTicks) {
		char *line = p;
		while(*p && *p != '\n') ++p;
		if(*p) *p++ = 0;
		char *hash = strchr(line, '#');
		if(hash) *hash = 0;
		while(*line == ' ' || *line == '\t') ++line;
		if(!*line) continue;
		if(!strncmp(line, "@ticks", 6)) {
			maxTicks = 0;
			for(char *q = line + 6; *q; ++q) if(*q >= '0' && *q <= '9') maxTicks = maxTicks * 10 + (unsigned long)(*q - '0');
			continue;
		}
		if(!strncmp(line, "@reset", 6)) {
			portCall(7, 0, 0, 0); /* profile only what follows */
			continue;
		}
		if(!strncmp(line, "@start", 6)) {
			/* @start rx,ry,x,y[,gravity] */
			int v[5] = {0, 0, 0, 0, 0}, k = 0, neg = 0, have = 0;
			for(char *q = line + 6; *q && k < 5; ++q) {
				if(*q == '-') neg = 1;
				else if(*q >= '0' && *q <= '9') { v[k] = v[k] * 10 + (*q - '0'); have = 1; }
				else if(*q == ',' && have) { if(neg) v[k] = -v[k]; ++k; neg = 0; have = 0; }
			}
			if(have && k < 5) { if(neg) v[k] = -v[k]; }
			if(!vvv_port_start_at(v[0], v[1], v[2], v[3], v[4])) {
				portPuts("bench: @start failed");
				portExit();
			}
			continue;
		}
		if(*line == '@') continue;
		unsigned long n = 0;
		while(*line >= '0' && *line <= '9') n = n * 10 + (unsigned long)(*line++ - '0');
		int held[NACT] = {0};
		for(char *tok = line; *tok;) {
			while(*tok == ' ' || *tok == '\t') ++tok;
			char *end = tok;
			while(*end && *end != ' ' && *end != '\t') ++end;
			char save = *end;
			*end = 0;
			for(unsigned a = 0; a < NACT; ++a) if(*tok && !strcmp(tok, s_actions[a].name)) held[a] = 1;
			*end = save;
			tok = end;
		}
		for(unsigned long t = 0; t < n && tick < maxTicks; ++t, ++tick) {
			/* ENTER and MAP share a key code: a key is down when any of its actions is held */
			for(unsigned a = 0; a < NACT; ++a) {
				int down = 0;
				for(unsigned b = 0; b < NACT; ++b) if(held[b] && s_actions[b].code == s_actions[a].code) down = 1;
				vvv_set_key(s_actions[a].code, down);
			}
			vvv_port_tick(1);
		}
	}
	portExit();
	return 0;
}

/* Entry: Bartman's _start (runs the constructors, then main). */
