/* Amiga implementation of the SDL3-shim backend interface (compat/SDL3/SDL.h): the retained-mode
 * renderer. The game still issues its original SDL render calls; this file maps them:
 *  - `foreground` target: tile draws are recorded as a 40x30 cell map (original tile ids). When the map
 *    (or the room's graphics record) changed by the time it is copied to the screen, the pristine layer
 *    and the tile-opacity mask are rebuilt (hwRebuildPristine).
 *  - gameplay / game / menu targets are all "the screen": ops paint straight onto the back page as masks
 *    or filled rectangles in dynamic colour slots; ops before the foreground copy are "behind".
 *  - every other target (window, scrolling backgrounds, shake, ghost...) is ignored; copies between
 *    targets are no-ops (presenting = page flip).
 * Tower maps use a batched immutable-map description and a scrolled pristine; warp backgrounds
 * are baked patterns with four cycling pens. Tower/title parallax, shake and flip mode are dropped. */
#include "SDL3/SDL.h"
#include "KeyPoll.h"
#include "hw.h"
#include <bartman/gcc8_c_support.h>
#ifdef VVV_DEBUG_LOG
#define DBG(...) KPrintF(__VA_ARGS__)
#else
#define DBG(...) do { } while (0)
#endif
#include <stdlib.h>
#include <string.h>

enum Kind {
    K_OTHER, K_WINDOW, K_FOREGROUND, K_GAMEPLAY, K_GAME, K_MENU,
    K_TILES0, K_TILES1, K_TILES2, K_SPRITES, K_FLIPSPRITES, K_FONT, K_IMAGE, K_COVERED, K_ENTCOL
};

struct SDL_Texture {
    int w, h; SDL_PixelFormat fmt; SDL_TextureAccess access; unsigned id;
    Uint8 cr, cg, cb, ca; SDL_BlendMode blend;
    char name[24];
    Kind kind;
    bool tinted; /* name ends in /w or /g: pure mask tinted by the colour mod */
    UWORD gridW, gridCols; /* draw_grid_tile cache: tile width -> tiles per row */
};
struct SDL_Renderer { int dummy; };

/* 16x16 -> 32 unsigned multiply: one mulu.w instead of a __mulsi3 call */
static inline __attribute__((always_inline)) ULONG mulu16(UWORD a, UWORD b)
{
#ifdef __mc68000__
    ULONG r = a;
    __asm__("mulu.w %1,%0" : "+d"(r) : "dmi"(b));
    return r;
#else
    return (ULONG)a * b;
#endif
}



static SDL_Renderer s_renderer;
SDL_Renderer* vvv_renderer = &s_renderer;
unsigned vvv_rng_state = 2463534242u;

#define MAXTEX 64
static SDL_Texture* s_tex_by_id[MAXTEX];
static unsigned s_next_id = 2;
static SDL_Texture* s_target = NULL;
static Uint8 s_dr = 0, s_dg = 0, s_db = 0, s_da = 255;
static SDL_BlendMode s_dblend = SDL_BLENDMODE_NONE;
static char s_err[1] = "";

/* ------------------------------------------------------------------ frame / room state */
static UWORD s_cells[1200], s_staging[1200];
static bool s_cellsKnown = false;
/* Number of cells where s_staging differs from s_cells (the map the pristine was built from),
 * kept up to date on every write so no per-frame 2400-byte compare is needed. */
static UWORD s_cellDiff, s_cellsNonZero;
static inline void stageCell(UWORD i, UWORD v)
{
    UWORD before = s_staging[i] != s_cells[i];
    s_staging[i] = v;
    UWORD after = v != s_cells[i];
    s_cellDiff = (UWORD)(s_cellDiff + after - before);
}
static UWORD s_lastRoomUsed = 0xFFFF;
static bool s_behind = false;
static UBYTE s_frameBase = HW_BASE_BLACK;
static UWORD s_drawn = 0;
static UBYTE s_warpRequest, s_warpColour, s_warpPhase;
extern "C" UWORD vvvLastRoomId; /* set by the roompack wrappers (amiga_main.c) */
extern "C" void vvvPresent(void);
extern "C" void vvvPresentSkipped(void);

static inline __attribute__((always_inline)) bool isScreen(const SDL_Texture* t) { return t && (t->kind == K_GAME || t->kind == K_GAMEPLAY || t->kind == K_MENU); }

static bool s_pendingClear;

/* ---- static-frame skipping ----
 * Menus, the map and the title (frames that start from black) are often identical from frame
 * to frame, and redrawing them is expensive (the map is ~400 boxes). Every draw call is
 * hashed; after two identical frames in a row both pages hold that image, so later frames
 * only hash their calls and flip. If a skipped frame turns out different, the stale page is
 * shown once and the next frame is drawn in full (a one-frame delay on change). */
static ULONG s_frameHash, s_lastHash;
/* flip mode (graphics.flipmode): the display is flipped by hw; text and text-box portraits are
 * drawn mirrored so that they read upright, like the original's per-glyph negative scale */
static bool s_flip;
static UBYTE s_stableFrames;
static bool s_skip, s_frameOpen;
static inline __attribute__((always_inline)) void hashMix(ULONG v)
{
    /* rotate + xor + add: no 32-bit multiply (that is a __mulsi3 call on the 68000) */
    const ULONG h = (s_frameHash << 5) | (s_frameHash >> 27);
    s_frameHash = (h ^ v) + 0x9E3779B9UL;
}
static inline __attribute__((always_inline)) void hash4(ULONG a, ULONG b, ULONG c, ULONG d)
{
    hashMix(a); hashMix(b); hashMix(c); hashMix(d);
}

static void ensureFrame(const SDL_Texture* target)
{
    if (s_frameOpen) return;
    s_frameOpen = true;
    s_pendingClear = false;
    s_frameHash = 2166136261UL;
    s_frameBase = target->kind == K_GAMEPLAY ? HW_BASE_PRISTINE : HW_BASE_BLACK;
    s_behind = s_frameBase == HW_BASE_PRISTINE;
    s_drawn = 0;
    s_skip = s_frameBase == HW_BASE_BLACK && s_stableFrames >= 2;
    if (s_skip) hwBeginPensOnly();
    else hwFrameBegin(s_frameBase);
}

/* a call that cannot be skipped (tile layer, stars, tower...) ends skipping for this frame */
static void needRealFrame(void)
{
    if (!s_skip) return;
    s_skip = false;
    s_stableFrames = 0;
    hwFrameBegin(s_frameBase);
}

static void rebuildIfNeeded(void)
{
    bool room = vvvLastRoomId != 0xFFFF && vvvLastRoomId != s_lastRoomUsed;
    bool changed = !s_cellsKnown || s_cellDiff != 0;
    if (room) { hwSetRoom(vvvLastRoomId); s_lastRoomUsed = vvvLastRoomId; }
    bool background = hwWarpConfig(s_warpRequest, s_warpColour, s_warpPhase);
    if (!room && !changed && !background) return;
    DBG("vvv: rebuild room=%ld changed=%ld\n", (long)vvvLastRoomId, (long)changed);
    memcpy(s_cells, s_staging, sizeof(s_cells));
    s_cellsKnown = true;
    s_cellDiff = 0;
    s_cellsNonZero = 0;
    for (UWORD i = 0; i < 1200; i++) if (s_cells[i]) s_cellsNonZero++;
    hwRebuildPristine(s_cells);
}

/* ------------------------------------------------------------------ texture names -> kinds */
static Kind kindOf(const char* n, bool* tinted)
{
    char base[24]; unsigned i = 0;
    while (n[i] && n[i] != '/' && i < sizeof(base) - 1) { base[i] = n[i]; i++; }
    base[i] = 0;
    *tinted = n[i] == '/';
    if (!strcmp(base, "tiles")) return K_TILES0;
    if (!strcmp(base, "tiles2")) return K_TILES1;
    if (!strcmp(base, "tiles3")) return K_TILES2;
    if (!strcmp(base, "sprites")) return K_SPRITES;
    if (!strcmp(base, "flipsprites")) return K_FLIPSPRITES;
    if (!strcmp(base, "font")) return K_FONT;
    if (!strcmp(base, "covered")) return K_COVERED;
    if (!strcmp(base, "entcolours")) return K_ENTCOL;
    if (!strcmp(base, "foreground")) return K_FOREGROUND;
    if (!strcmp(base, "gameplay")) return K_GAMEPLAY;
    if (!strcmp(base, "game")) return K_GAME;
    if (!strcmp(base, "menu")) return K_MENU;
    if (!strcmp(base, "teleporter") || !strcmp(base, "levelcomplete") || !strcmp(base, "minimap") ||
        !strcmp(base, "elephant") || !strcmp(base, "gamecomplete") || !strcmp(base, "fliplevelcomplete") ||
        !strcmp(base, "flipgamecomplete") || !strcmp(base, "ending")) return K_IMAGE;
    return K_OTHER;
}

extern "C" {

void vvv_assert_fail(const char*, const char*, int) { for (;;) {} }
size_t SDL_strlcpy(char* dst, const char* src, size_t n)
{
    size_t l = strlen(src);
    if (n) { size_t c = l >= n ? n - 1 : l; memcpy(dst, src, c); dst[c] = 0; }
    return l;
}
size_t SDL_strlcat(char* dst, const char* src, size_t n)
{
    size_t dl = strlen(dst);
    if (dl >= n) return n + strlen(src);
    return dl + SDL_strlcpy(dst + dl, src, n - dl);
}
int SDL_strcasecmp(const char* a, const char* b)
{
    for (;; a++, b++) {
        int ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
}
Uint64 SDL_GetTicks(void) { return 0; }
const char* SDL_GetError(void) { return s_err; }
bool SDL_GetHintBoolean(const char*, bool d) { return d; }
char* SDL_GetClipboardText(void) { return strdup(""); }
void SDL_MinimizeWindow(SDL_Window*) {}
bool SDL_ShowSimpleMessageBox(Uint32, const char*, const char*, SDL_Window*) { return true; }

/* ---------------- surfaces: only the sprite collision masks are real ---------------- */
#define SURF_MASK 0x4000
SDL_Surface* SDL_CreateSurface(int w, int h, SDL_PixelFormat f)
{
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    s->w = w; s->h = h; s->format = f; s->pitch = w * 4;
    s->pixels = NULL; /* pixel storage is not provided on the Amiga */
    return s;
}
SDL_Surface* SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat f, void*, int) { return SDL_CreateSurface(w, h, f); }
SDL_Surface* SDL_ConvertSurface(SDL_Surface* s, SDL_PixelFormat f) { return SDL_CreateSurface(s->w, s->h, f); }
void SDL_DestroySurface(SDL_Surface* s) { if (s) free(s); }
bool SDL_LockSurface(SDL_Surface*) { return true; }
void SDL_UnlockSurface(SDL_Surface*) {}
bool SDL_BlitSurface(SDL_Surface*, const SDL_Rect*, SDL_Surface*, SDL_Rect*) { return true; }
bool SDL_BlitSurfaceScaled(SDL_Surface*, const SDL_Rect*, SDL_Surface*, SDL_Rect*, SDL_ScaleMode) { return true; }
bool SDL_SetSurfaceBlendMode(SDL_Surface*, SDL_BlendMode) { return true; }
bool SDL_GetSurfaceBlendMode(SDL_Surface*, SDL_BlendMode* m) { *m = SDL_BLENDMODE_NONE; return true; }
bool SDL_ReadSurfacePixel(SDL_Surface* s, int x, int y, Uint8* r, Uint8* g, Uint8* b, Uint8* a)
{
    *r = *g = *b = 0; *a = 255;
    if (!(s->flags & SURF_MASK) || x < 0 || y < 0 || x >= s->w || y >= s->h) return false;
    const Uint8* row = (const Uint8*)s->pixels + y * s->pitch;
    if (row[x >> 3] & (0x80 >> (x & 7))) *r = *g = *b = 255;
    return true;
}
bool SDL_WriteSurfacePixel(SDL_Surface*, int, int, Uint8, Uint8, Uint8, Uint8) { return true; }

/* sprite collision surface: points into the baked 1bpp mask of frame idx */
SDL_Surface* vvv_sprite_surface(int flipped, int idx)
{
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    s->w = s->h = 32; s->pitch = 4; s->flags = SURF_MASK;
    s->pixels = (void*)(hwSprites(flipped) + 12 + idx * 128);
    return s;
}

/* ---------------- textures ---------------- */
SDL_Texture* SDL_CreateTexture(SDL_Renderer*, SDL_PixelFormat f, SDL_TextureAccess a, int w, int h)
{
    SDL_Texture* t = (SDL_Texture*)calloc(1, sizeof(SDL_Texture));
    t->w = w; t->h = h; t->fmt = f; t->access = a;
    t->cr = t->cg = t->cb = t->ca = 255;
    t->blend = SDL_BLENDMODE_NONE;
    t->id = s_next_id++;
    t->kind = K_OTHER;
    if (t->id < MAXTEX) s_tex_by_id[t->id] = t;
    return t;
}
SDL_Texture* SDL_CreateTextureFromSurface(SDL_Renderer* r, SDL_Surface* s)
{
    return SDL_CreateTexture(r, s->format, SDL_TEXTUREACCESS_STATIC, s->w, s->h);
}
void SDL_DestroyTexture(SDL_Texture* t)
{
    if (!t) return;
    if (t->id < MAXTEX) s_tex_by_id[t->id] = NULL;
    if (s_target == t) s_target = NULL;
    free(t);
}
bool SDL_UpdateTexture(SDL_Texture*, const SDL_Rect*, const void*, int) { return true; }
SDL_PropertiesID SDL_GetTextureProperties(SDL_Texture* t) { return t ? t->id : 0; }
Sint64 SDL_GetNumberProperty(SDL_PropertiesID p, const char* name, Sint64 def)
{
    SDL_Texture* t = p < MAXTEX ? s_tex_by_id[p] : NULL;
    if (!t) return def;
    switch (name[12]) /* "SDL.texture.{width,height,format,access}" */
    {
    case 'w': return t->w;
    case 'h': return t->h;
    case 'f': return t->fmt;
    case 'a': return t->access;
    }
    return def;
}
bool SDL_SetTextureScaleMode(SDL_Texture*, SDL_ScaleMode) { return true; }
bool SDL_SetTextureBlendMode(SDL_Texture* t, SDL_BlendMode m) { t->blend = m; return true; }
bool SDL_SetTextureColorMod(SDL_Texture* t, Uint8 r, Uint8 g, Uint8 b) { t->cr = r; t->cg = g; t->cb = b; return true; }
bool SDL_SetTextureAlphaMod(SDL_Texture* t, Uint8 a) { t->ca = a; return true; }
bool SDL_GetTextureColorMod(SDL_Texture* t, Uint8* r, Uint8* g, Uint8* b) { *r = t->cr; *g = t->cg; *b = t->cb; return true; }
bool SDL_GetTextureAlphaMod(SDL_Texture* t, Uint8* a) { *a = t->ca; return true; }

void vvv_name_texture(SDL_Texture* t, const char* name)
{
    if (!t) return;
    strncpy(t->name, name, sizeof(t->name) - 1);
    t->kind = kindOf(name, &t->tinted);
}

/* ---------------- renderer ---------------- */
SDL_Texture* SDL_GetRenderTarget(SDL_Renderer*) { return s_target; }
bool SDL_SetRenderTarget(SDL_Renderer*, SDL_Texture* t) { s_target = t; return true; }
bool SDL_SetRenderDrawColor(SDL_Renderer*, Uint8 R, Uint8 G, Uint8 B, Uint8 A) { s_dr = R; s_dg = G; s_db = B; s_da = A; return true; }
bool SDL_SetRenderDrawBlendMode(SDL_Renderer*, SDL_BlendMode m) { s_dblend = m; return true; }

bool SDL_RenderClear(SDL_Renderer*)
{
    if (!s_target) return true;
    if (s_target->kind == K_FOREGROUND)
    {
        memset(s_staging, 0, sizeof(s_staging));
        s_cellDiff = s_cellsNonZero; /* every non-zero built cell now differs */
        return true;
    }
    /* Do not start the frame here: the first real draw decides whether it starts from the
     * room's tile layer (gameplay) or black (menus). Starting it from a clear of the 'game'
     * texture and then switching to the tile layer cost two full-page blits per frame. */
    if (isScreen(s_target) && !s_frameOpen) s_pendingClear = true;
    return true;
}

static void fillScreen(int x, int y, int w, int h, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    bool full = x <= 0 && y <= 0 && x + w >= 320 && y + h >= 240;
    if (full && s_dblend == SDL_BLENDMODE_BLEND && a < 255)
    {
        /* whole-screen fade overlay: dim the palette (the overlay colour is black in the game's fades) */
        hashMix(0xD1);
        hwDim(a);
        return;
    }
    /* hash the palette slot, not the colour: colour-only changes are palette updates */
    UBYTE pen = hwPen(r, g, b);
    hash4(0xF111, ((ULONG)(UWORD)x << 16) | (UWORD)y, ((ULONG)(UWORD)w << 16) | (UWORD)h, pen);
    if (s_skip) return;
    if (full && pen == 0 && s_drawn == 0) { s_drawn++; return; } /* clear of an already clean page */
    if (full && a == 255 && s_behind && s_frameBase == HW_BASE_PRISTINE && s_drawn == 0)
    {
        /* opaque backdrop behind the tiles as the frame's first draw (lab background): the
         * non-tile pixels are colour 0, so it is a colour register, not a 320x240 blit */
        s_drawn++;
        hwBackdrop(r, g, b);
        return;
    }
    s_drawn++;
    hwFill(x, y, w, h, pen, s_behind);
}

static unsigned s_dbgOps;
static void dbgOp(const char* what) { if (0) { DBG("vvv: op %s tgt=%s kind=%ld\n", what, s_target ? s_target->name : "window", (long)(s_target ? s_target->kind : -1)); s_dbgOps++; } }

bool SDL_RenderFillRect(SDL_Renderer*, const SDL_FRect* r)
{
    dbgOp("fill");
    if (!isScreen(s_target)) return true;
    ensureFrame(s_target);
    int x = r ? (int)r->x : 0, y = r ? (int)r->y : 0, w = r ? (int)r->w : 320, h = r ? (int)r->h : 240;
    fillScreen(x, y, w, h, s_dr, s_dg, s_db, s_da);
    return true;
}
bool SDL_RenderRect(SDL_Renderer*, const SDL_FRect* r)
{
    if (!isScreen(s_target)) return true;
    ensureFrame(s_target);
    int x = r ? (int)r->x : 0, y = r ? (int)r->y : 0, w = r ? (int)r->w : 320, h = r ? (int)r->h : 240;
    if (w <= 0 || h <= 0) return true;
    UBYTE pen = hwPen(s_dr, s_dg, s_db);
    hash4(0x5EC7, ((ULONG)(UWORD)x << 16) | (UWORD)y, ((ULONG)(UWORD)w << 16) | (UWORD)h, pen);
    if (s_skip) return true;
    s_drawn++;
    hwFill(x, y, w, 1, pen, s_behind);
    hwFill(x, y + h - 1, w, 1, pen, s_behind);
    hwFill(x, y + 1, 1, h - 2, pen, s_behind);
    hwFill(x + w - 1, y + 1, 1, h - 2, pen, s_behind);
    return true;
}
bool SDL_RenderLine(SDL_Renderer*, vfloat fx1, vfloat fy1, vfloat fx2, vfloat fy2)
{
    if (!isScreen(s_target)) return true;
    ensureFrame(s_target);
    int x1 = (int)fx1, y1 = (int)fy1, x2 = (int)fx2, y2 = (int)fy2;
    UBYTE pen = hwPen(s_dr, s_dg, s_db);
    hash4(0x1111, ((ULONG)(UWORD)x1 << 16) | (UWORD)y1, ((ULONG)(UWORD)x2 << 16) | (UWORD)y2, pen);
    if (s_skip) return true;
    s_drawn++;
    if (x1 == x2) { hwFill(x1, y1 < y2 ? y1 : y2, 1, (y1 < y2 ? y2 - y1 : y1 - y2) + 1, pen, s_behind); return true; }
    if (y1 == y2) { hwFill(x1 < x2 ? x1 : x2, y1, (x1 < x2 ? x2 - x1 : x1 - x2) + 1, 1, pen, s_behind); return true; }
    int dx = x2 > x1 ? x2 - x1 : x1 - x2, dy = y2 > y1 ? y2 - y1 : y1 - y2;
    int sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1, err = dx - dy;
    for (;;)
    {
        hwPixel(x1, y1, pen, s_behind);
        if (x1 == x2 && y1 == y2) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x1 += sx; }
        if (e2 < dx) { err += dx; y1 += sy; }
    }
    return true;
}
bool SDL_RenderPoints(SDL_Renderer*, const SDL_FPoint* pts, int n)
{
    if (!isScreen(s_target)) return true;
    ensureFrame(s_target);
    hashMix(0x9017 + (ULONG)n);
    for (int i = 0; i < n; i++) hashMix(((ULONG)(UWORD)(int)pts[i].x << 16) | (UWORD)(int)pts[i].y);
    UBYTE pen = hwPen(s_dr, s_dg, s_db);
    hashMix(pen);
    if (s_skip) return true;
    s_drawn++;
    for (int i = 0; i < n; i++) hwPixel((int)pts[i].x, (int)pts[i].y, pen, s_behind);
    return true;
}

static void colourOf(const SDL_Texture* S, UBYTE* pen)
{
    *pen = hwPen(S->cr, S->cg, S->cb);
}

static UWORD be16(const unsigned char* p) { return (UWORD)((p[0] << 8) | p[1]); }

extern ULONG g_hwProf[6];
static bool renderTextureImpl(SDL_Texture* S, const SDL_FRect* src, const SDL_FRect* dst);
bool SDL_RenderTextureRotated(SDL_Renderer*, SDL_Texture* S, const SDL_FRect* src, const SDL_FRect* dst,
                              vfloat, const SDL_FPoint*, SDL_FlipMode)
{
    return renderTextureImpl(S, src, dst);
}
static bool renderInts(SDL_Texture* S, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh);
static bool renderTextureImpl(SDL_Texture* S, const SDL_FRect* src, const SDL_FRect* dst)
{
    if (!S || !s_target) return true;
    return renderInts(S, src ? (int)src->x : 0, src ? (int)src->y : 0,
        src ? (int)src->w : S->w, src ? (int)src->h : S->h,
        dst ? (int)dst->x : 0, dst ? (int)dst->y : 0, dst ? (int)dst->w : 320, dst ? (int)dst->h : 240);
}

/* Fast path for Graphics::draw_grid_tile (Graphics.cpp, VVV_AMIGA): the original goes through
 * query_texture, two 32-bit divides, float rects and copy_texture for every glyph and sprite. */
bool vvv_grid_tile(SDL_Texture* S, int t, int x, int y, int w, int h, int scalex, int scaley)
{
    if (!S || !s_target || w <= 0 || h <= 0 || t < 0) return true;
    if (S->gridW != (UWORD)w)
    {
        S->gridW = (UWORD)w;
        S->gridCols = (UWORD)((UWORD)S->w / (UWORD)w);
        if (!S->gridCols) S->gridCols = 1;
    }
    const UWORD cols = S->gridCols;
    const UWORD row = (UWORD)((UWORD)t / cols), col = (UWORD)((UWORD)t % cols);
    const int ax = scalex < 0 ? -scalex : scalex, ay = scaley < 0 ? -scaley : scaley;
    /* vertically mirrored sprite (text-box portraits in flip mode): the flipped sprite sheet has
     * every frame mirrored in place */
    const Kind kind = S->kind;
    if (scaley < 0 && kind == K_SPRITES) S->kind = K_FLIPSPRITES;
    const bool r = renderInts(S, (int)mulu16(col, (UWORD)w), (int)mulu16(row, (UWORD)h), w, h, x, y,
        ax == 1 ? w : (int)mulu16((UWORD)w, (UWORD)ax), ay == 1 ? h : (int)mulu16((UWORD)h, (UWORD)ay));
    S->kind = kind;
    return r;
}

/* Starfield (Graphics::drawbackground case 1): stars are behind the tile layer. */
void vvv_warp_background(int type, int colour, int phase)
{
    if (!isScreen(s_target)) return;
    /* No drawing yet: foreground may not have been built for the new room. */
    s_warpRequest = (UBYTE)type;
    s_warpColour = (UBYTE)colour;
    s_warpPhase = (UBYTE)phase;
}

void vvv_tower_map(const short* cells, int rows, int camera, int colour, int key)
{
    if (!isScreen(s_target)) return;
    /* This replaces the 1,240 drawtile3 calls, NOT the game map or camera logic. Source
     * arrays are immutable until loadlevel; the key also distinguishes the two minitowers. */
    ensureFrame(s_target);
    needRealFrame();
    hwTowerMap(cells, (UWORD)rows, (UWORD)camera, (UWORD)colour, (UWORD)key);
    s_behind = false;
    s_drawn++;
    /* Returning to any normal room must reload its palette/remap and pristine, even if its
     * foreground texture survived a menu/tower transition without another roompack_get. */
    s_cellsKnown = false;
    s_lastRoomUsed = 0xFFFF;
}

/* Graphics::drawpixeltextbox border (tiles 40-47 of tiles/white, all in one colour): one hash and
 * one pen for the whole box, and each side drawn as one blit of the side's tile repeated (built
 * in a chip buffer) instead of up to ~100 separate 8x8 tile blits. The body fill is still drawn
 * by the caller (fill_rect). Returns false when the target is not the screen; the caller then
 * draws the tiles itself. */
static void boxTile(const unsigned char* tm, UWORD count, int x, int y, int t, UBYTE pen)
{
    if (t >= count) return;
    if (!hwMaskBlit(hwTileMaskW(0) + t * 16, 2, 8, 8, x, y, pen, s_behind))
        hwMask(tm + 12 + t * 8, 1, 0, 0, 8, 8, x, y, 1, pen, s_behind);
}
enum { STRIP_H_BYTES = 416, STRIP_V_BYTES = 512 };
static UBYTE* s_strips; /* chip: 2 horizontal strips, then 2 vertical ones */
/* n copies of tile t side by side (8 rows) or stacked (rowBytes 2); zero padded */
static void boxStrip(const unsigned char* tm, UWORD count, int x, int y, int t, int n, bool vertical,
    UBYTE* buf, UBYTE pen)
{
    if (n <= 0 || t >= count) return;
    const unsigned char* rows = tm + 12 + t * 8;
    if (!vertical)
    {
        const UWORD rowBytes = (UWORD)(((n * 8 + 15) >> 4) << 1);
        if (rowBytes * 8 > STRIP_H_BYTES) { for (int k = 0; k < n; k++) boxTile(tm, count, x + k * 8, y, t, pen); return; }
        for (int r = 0; r < 8; r++)
        {
            UBYTE* d = buf + r * rowBytes;
            for (int k = 0; k < n; k++) d[k] = rows[r];
            for (int k = n; k < rowBytes; k++) d[k] = 0;
        }
        if (!hwMaskBlit(buf, rowBytes, (UWORD)(n * 8), 8, x, y, pen, s_behind))
            for (int k = 0; k < n; k++) boxTile(tm, count, x + k * 8, y, t, pen);
    }
    else
    {
        const int h = n * 8;
        if (h * 2 > STRIP_V_BYTES) { for (int k = 0; k < n; k++) boxTile(tm, count, x, y + k * 8, t, pen); return; }
        for (int r = 0; r < h; r++) { buf[r * 2] = rows[r & 7]; buf[r * 2 + 1] = 0; }
        if (!hwMaskBlit(buf, 2, 8, (UWORD)h, x, y, pen, s_behind))
            for (int k = 0; k < n; k++) boxTile(tm, count, x, y + k * 8, t, pen);
    }
}
bool vvv_textbox_border(int x, int y, int w, int h, int r, int g, int b)
{
    if (!isScreen(s_target) || w < 16 || h < 16) return false;
    ensureFrame(s_target);
    const UBYTE pen = hwPen((Uint8)r, (Uint8)g, (Uint8)b);
    hash4(0xB0C5, ((ULONG)(UWORD)x << 16) | (UWORD)y, ((ULONG)(UWORD)w << 16) | (UWORD)h, pen);
    if (s_skip) return true;
    s_drawn++;
    const unsigned char* tm = hwTileMask(0);
    const UWORD count = be16(tm + 6);
    /* the whole frame as one mask, rebuilt only when the box size changes: one blit */
    if (w <= 320 && h <= 240 && count > 47)
    {
        /* two cached frames (the map screen draws two boxes per frame) */
        enum { FRAME_BYTES = 42 * 240 + 4 };
        static UBYTE* frames[2];
        static int fws[2] = {-1, -1}, fhs[2] = {-1, -1};
        static UWORD frows[2];
        static UBYTE next;
        int e = (fws[0] == w && fhs[0] == h) ? 0 : (fws[1] == w && fhs[1] == h) ? 1 : -1;
        const bool hit = e >= 0;
        if (!hit) { e = next; next ^= 1; }
        if (!frames[e]) frames[e] = (UBYTE*)hwAllocChip(FRAME_BYTES);
        UBYTE* const frame = frames[e];
        UWORD& frow = frows[e];
        if (frame)
        {
            if (!hit)
            {
                hwBlitIdle();
                frow = (UWORD)(((w + 15) >> 4) << 1);
                memset(frame, 0, (size_t)frow * h + 4);
                /* OR an 8x8 tile mask into the frame mask at pixel x, y */
                struct P {
                    static void put(UBYTE* f, UWORD rb, const unsigned char* rows, int x, int y)
                    {
                        const int sh = x & 7;
                        for (int r = 0; r < 8; r++)
                        {
                            UBYTE* d = f + (y + r) * rb + (x >> 3);
                            d[0] |= (UBYTE)(rows[r] >> sh);
                            if (sh) d[1] |= (UBYTE)(rows[r] << (8 - sh));
                        }
                    }
                };
                const unsigned char* t = tm + 12;
                for (int k = 0; k < w / 8 - 2; ++k)
                {
                    P::put(frame, frow, t + 41 * 8, 8 + k * 8, 0);
                    P::put(frame, frow, t + 46 * 8, 8 + k * 8, h - 8);
                }
                if (w & 7)
                {
                    P::put(frame, frow, t + 41 * 8, w - 16, 0);
                    P::put(frame, frow, t + 46 * 8, w - 16, h - 8);
                }
                for (int k = 0; k < h / 8 - 2; ++k)
                {
                    P::put(frame, frow, t + 43 * 8, 0, 8 + k * 8);
                    P::put(frame, frow, t + 44 * 8, w - 8, 8 + k * 8);
                }
                if (h & 7)
                {
                    P::put(frame, frow, t + 43 * 8, 0, h - 16);
                    P::put(frame, frow, t + 44 * 8, w - 8, h - 16);
                }
                P::put(frame, frow, t + 40 * 8, 0, 0);
                P::put(frame, frow, t + 42 * 8, w - 8, 0);
                P::put(frame, frow, t + 45 * 8, 0, h - 8);
                P::put(frame, frow, t + 47 * 8, w - 8, h - 8);
                fws[e] = w; fhs[e] = h;
            }
            if (hwMaskBlit(frame, frow, (UWORD)w, (UWORD)h, x, y, pen, s_behind)) return true;
        }
    }
    if (!s_strips) s_strips = (UBYTE*)hwAllocChip(2 * STRIP_H_BYTES + 2 * STRIP_V_BYTES);
    if (s_strips)
    {
        hwBlitIdle(); /* the strips of the previous box may still be read by the blitter */
        const int nh = w / 8 - 2, nv = h / 8 - 2;
        boxStrip(tm, count, x + 8, y, 41, nh, false, s_strips, pen);
        boxStrip(tm, count, x + 8, y + h - 8, 46, nh, false, s_strips + STRIP_H_BYTES, pen);
        boxStrip(tm, count, x, y + 8, 43, nv, true, s_strips + 2 * STRIP_H_BYTES, pen);
        boxStrip(tm, count, x + w - 8, y + 8, 44, nv, true, s_strips + 2 * STRIP_H_BYTES + STRIP_V_BYTES, pen);
    }
    else
    {
        for (int k = 0; k < w / 8 - 2; ++k)
        {
            boxTile(tm, count, x + 8 + k * 8, y, 41, pen);
            boxTile(tm, count, x + 8 + k * 8, y + h - 8, 46, pen);
        }
        for (int k = 0; k < h / 8 - 2; ++k)
        {
            boxTile(tm, count, x, y + 8 + k * 8, 43, pen);
            boxTile(tm, count, x + w - 8, y + 8 + k * 8, 44, pen);
        }
    }
    if (w & 7)
    {
        boxTile(tm, count, x + w - 16, y, 41, pen);
        boxTile(tm, count, x + w - 16, y + h - 8, 46, pen);
    }
    if (h & 7)
    {
        boxTile(tm, count, x, y + h - 16, 43, pen);
        boxTile(tm, count, x + w - 8, y + h - 16, 44, pen);
    }
    boxTile(tm, count, x, y, 40, pen);
    boxTile(tm, count, x + w - 8, y, 42, pen);
    boxTile(tm, count, x, y + h - 8, 45, pen);
    boxTile(tm, count, x + w - 8, y + h - 8, 47, pen);
    return true;
}

/* map fog rectangle (Render.cpp rendermapfog, merged unexplored cells): covered.png is
 * alternating columns of #404040 / #303030, drawn as one striped fill */
void vvv_map_fog(int x, int y, int w, int h)
{
    if (!isScreen(s_target) || w <= 0 || h <= 0) return;
    ensureFrame(s_target);
    const UBYTE even = hwPen(0x40, 0x40, 0x40), odd = hwPen(0x30, 0x30, 0x30);
    hash4(0xF06, ((ULONG)(UWORD)x << 16) | (UWORD)y, ((ULONG)(UWORD)w << 16) | (UWORD)h,
        ((ULONG)even << 8) | odd);
    if (s_skip) return;
    s_drawn++;
    if (s_behind) hwFill(x, y, w, h, even, s_behind);
    else hwFillStripes(x, y, w, h, even, odd);
}

void vvv_tower_spikes(int top, int bottom)
{
    if (!isScreen(s_target)) return;
    ensureFrame(s_target);
    needRealFrame();
    hwTowerSpikes((WORD)top, (WORD)bottom);
}

/* bright: speed > brightAbove (6 for background 1, 8 for the final starfield, background 6) */
void vvv_stars(const SDL_Rect* stars, const int* speeds, int n, int brightAbove)
{
    if (!isScreen(s_target)) return;
    ensureFrame(s_target);
    needRealFrame();
#ifdef VVV_NO_STARFIELD
    /* port option (default): no moving background, the room stays plain black behind */
    s_drawn++;
    return;
#endif
#ifdef VVV_STAR_LINES
    /* port option: sliding vertical lines on hardware sprites instead of the starfield */
    if (hwLineSprites()) { s_drawn++; return; }
#endif
    /* hardware sprites first (no drawing, no restore); blitter stars if that is not possible */
    {
        WORD sx[64], sy[64];
        UBYTE br[64];
        UWORD k = 0;
        bool plain = true;
        for (int i = 0; i < n && k < 64; i++)
        {
            if (stars[i].w != 2 || stars[i].h != 2) { plain = false; break; }
            sx[k] = (WORD)stars[i].x; sy[k] = (WORD)stars[i].y; br[k++] = speeds[i] > brightAbove;
        }
        if (plain && hwStarSprites(k, sx, sy, br)) { s_drawn++; return; }
    }
    const UBYTE dim = hwPen(0x22, 0x22, 0x22), bright = hwPen(0x55, 0x55, 0x55);
    WORD xs[64], ys[64];
    UBYTE pens[64];
    UWORD m = 0;
    for (int i = 0; i < n && m < 64; i++)
    {
        if (stars[i].w != 2 || stars[i].h != 2)
        {
            hwFill((WORD)stars[i].x, (WORD)stars[i].y, (WORD)stars[i].w, (WORD)stars[i].h,
                speeds[i] <= brightAbove ? dim : bright, s_behind);
            continue;
        }
        xs[m] = (WORD)stars[i].x;
        ys[m] = (WORD)stars[i].y;
        pens[m++] = speeds[i] <= brightAbove ? dim : bright;
    }
    hwStars(m, xs, ys, pens, s_behind);
    s_drawn++;
}

/* ---------------- string-level text ----------------
 * font::print (amiga/port/src/Font.cpp) hands over a whole 1x string: the glyph masks are
 * packed into a 1bpp line buffer by the CPU (glyphs sit on 8-pixel steps, so 8 byte moves each)
 * and drawn with ONE masked blit per plane for the whole string, instead of 5 blits per glyph.
 * Outlined text (PR_BOR / PR_FULLBOR) becomes a dilated mask drawn in black first. */
#define TEXT_MAX 40
#define TEXT_ROWBYTES 48 /* (TEXT_MAX + 2) bytes, rounded up to whole words */
#define TEXT_ROWS 10     /* 8 glyph rows + 1 outline row above and below */

/* [0] = 4-neighbour (PR_BOR), [1] = 8-neighbour (PR_FULLBOR) dilated glyphs, count x 30 bytes */
static UBYTE* s_outlineGlyphs[2];
static void buildOutlineGlyphs(int full)
{
    const int count = hwFontCount();
    UBYTE* t = (UBYTE*)malloc((size_t)count * 30);
    if (!t) return;
    const UBYTE* font = hwFont() + 12;
    for (int g = 0; g < count; g++)
    {
        /* glyph rows as 24-bit values: bits 23..16 left byte, 15..8 glyph, 7..0 right byte */
        ULONG rows[TEXT_ROWS];
        for (int r = 0; r < TEXT_ROWS; r++)
            rows[r] = (r >= 1 && r <= 8) ? ((ULONG)font[g * 8 + r - 1] << 8) : 0;
        for (int r = 0; r < TEXT_ROWS; r++)
        {
            ULONG v = (rows[r] << 1) | (rows[r] >> 1);
            if (r > 0) v |= rows[r - 1];
            if (r + 1 < TEXT_ROWS) v |= rows[r + 1];
            if (full)
            {
                if (r > 0) v |= (rows[r - 1] << 1) | (rows[r - 1] >> 1);
                if (r + 1 < TEXT_ROWS) v |= (rows[r + 1] << 1) | (rows[r + 1] >> 1);
            }
            t[g * 30 + r * 3 + 0] = (UBYTE)(v >> 16);
            t[g * 30 + r * 3 + 1] = (UBYTE)(v >> 8);
            t[g * 30 + r * 3 + 2] = (UBYTE)v;
        }
    }
    s_outlineGlyphs[full] = t;
}

static void clearTextRows(UBYTE* buf, UWORD bytes)
{
    for (UWORD r = 0; r < TEXT_ROWS; r++) memset(buf + r * TEXT_ROWBYTES, 0, bytes);
}
/* mirror the TEXT_ROWS rows top to bottom (glyph cell + 1 outline row each side) */
static void flipTextRows(UBYTE* buf, UWORD bytes)
{
    for (UWORD a = 0, b = TEXT_ROWS - 1; a < b; a++, b--)
    {
        UBYTE* ra = buf + a * TEXT_ROWBYTES;
        UBYTE* rb = buf + b * TEXT_ROWBYTES;
        for (UWORD i = 0; i < bytes; i++) { const UBYTE t = ra[i]; ra[i] = rb[i]; rb[i] = t; }
    }
}

static UBYTE s_forcePen; /* text colour slot while baking the room name (COLOR31) */
static bool textGlyphs(const UWORD* glyphs, int n, int x, int y, Uint8 r, Uint8 g, Uint8 b, int outline, int scale = 1);
/* scale 1-4 (PR_2X.. PR_4X); false: the caller draws glyph by glyph */
bool vvv_text_glyphs(const UWORD* glyphs, int n, int x, int y, Uint8 r, Uint8 g, Uint8 b, int outline, int scale)
{
    if (!isScreen(s_target) || n <= 0) return n <= 0;
    if (scale < 1 || scale > 4 || (n + 2) * 8 * scale > 352) return false;
    ensureFrame(s_target);
    if (outline) (void)hwPen(0, 0, 0); /* same slot order as textGlyphs: black first */
    hash4(0x7E47 + (ULONG)scale, ((ULONG)(UWORD)x << 16) | (UWORD)y, ((ULONG)hwPen(r, g, b) << 8) | (UBYTE)outline, (ULONG)n);
    for (int i = 0; i < n; i++) hashMix(glyphs[i]);
    if (s_skip) return true;
    return textGlyphs(glyphs, n, x, y, r, g, b, outline, scale);
}

/* ---- scaled text: the 1x glyph and outline masks enlarged by whole pixels ----
 * The original's scaled outline is the glyph drawn at offsets of +-scale pixels, which is the
 * 1x outline enlarged, so both masks are built at 1x and then scaled. */
#define BIG_ROWBYTES 48 /* (n + 2) * 8 * scale <= 352 pixels, + one word for shifted blits */
#define BIG_ROWS (TEXT_ROWS * 4)
static UBYTE* s_bigBuf; /* chip: [0] text, [1] outline */
static ULONG* s_expand[5]; /* [scale][byte]: each bit repeated scale times, MSB first */
static const ULONG* expandTable(int scale)
{
    if (s_expand[scale]) return s_expand[scale];
    ULONG* t = (ULONG*)malloc(256 * sizeof(ULONG));
    if (!t) return 0;
    for (int v = 0; v < 256; v++)
    {
        ULONG o = 0;
        for (int bit = 7; bit >= 0; bit--)
            for (int k = 0; k < scale; k++) o = (o << 1) | ((v >> bit) & 1);
        t[v] = o << (32 - 8 * scale); /* left-aligned in the long */
    }
    s_expand[scale] = t;
    return t;
}
/* src: TEXT_ROWS rows of `bytes` bytes (stride TEXT_ROWBYTES) -> dst rows of bytes * scale bytes */
static void scaleMask(const UBYTE* src, UWORD bytes, UBYTE* dst, int scale, const ULONG* tab)
{
    const UWORD outBytes = (UWORD)(bytes * scale);
    for (int r = 0; r < TEXT_ROWS; r++)
    {
        UBYTE* d = dst + (r * scale) * BIG_ROWBYTES;
        const UBYTE* sr = src + r * TEXT_ROWBYTES;
        UBYTE* o = d;
        for (UWORD i = 0; i < bytes; i++)
        {
            const ULONG e = tab[sr[i]];
            o[0] = (UBYTE)(e >> 24);
            if (scale > 1) o[1] = (UBYTE)(e >> 16);
            if (scale > 2) o[2] = (UBYTE)(e >> 8);
            if (scale > 3) o[3] = (UBYTE)e;
            o += scale;
        }
        for (UWORD i = outBytes; i < BIG_ROWBYTES; i++) d[i] = 0;
        for (int k = 1; k < scale; k++) memcpy(d + k * BIG_ROWBYTES, d, BIG_ROWBYTES);
    }
}
/* the perf overlay draws on the finished frame, after the game's last render target change */
bool vvv_overlay_text(const UWORD* glyphs, int n, int x, int y, Uint8 r, Uint8 g, Uint8 b)
{
    if (s_skip || !hwFrameActive() || n <= 0) return false;
    return textGlyphs(glyphs, n, x, y, r, g, b, 0);
}
static bool textGlyphs(const UWORD* glyphs, int n, int x, int y, Uint8 r, Uint8 g, Uint8 b, int outline, int scale)
{
    const ULONG* tab = 0;
    if (scale > 1)
    {
        if (!s_bigBuf) s_bigBuf = (UBYTE*)hwAllocChip(2 * BIG_ROWBYTES * BIG_ROWS + 4);
        tab = expandTable(scale);
        if (!s_bigBuf || !tab) return false;
    }
    if (n > TEXT_MAX) n = TEXT_MAX;
    const UWORD used = (UWORD)((n + 2 + 1) & ~1); /* bytes per row touched, even */
    /* built glyph/outline masks are cached (4 strings): most strings repeat every frame */
    struct TextCache { UBYTE* text; UBYTE* outl; UWORD g[TEXT_MAX]; UBYTE n, outline, flip, valid; };
    static TextCache s_tc[4];
    static UBYTE s_tcNext;
    TextCache* e = 0;
    for (int k = 0; k < 4; k++)
    {
        TextCache* c = &s_tc[k];
        if (c->valid && c->n == n && c->outline == (UBYTE)outline && c->flip == (UBYTE)s_flip &&
            !memcmp(c->g, glyphs, (size_t)n * 2))
        {
            e = c;
            break;
        }
    }
    if (!e)
    {
        e = &s_tc[s_tcNext];
        s_tcNext = (UBYTE)((s_tcNext + 1) & 3);
        if (!e->text)
        {
            e->text = (UBYTE*)hwAllocChip(TEXT_ROWBYTES * TEXT_ROWS * 2 + 4); /* +4: shifted blits read one word past a row */
            if (!e->text) return false;
            e->outl = e->text + TEXT_ROWBYTES * TEXT_ROWS;
        }
        e->valid = 0;
        hwBlitIdle(); /* the entry may still be read by a blit */
        clearTextRows(e->text, used);
        const UBYTE* font = hwFont() + 12;
        for (int i = 0; i < n; i++)
        {
            const UBYTE* src = font + ((glyphs[i] < hwFontCount() ? glyphs[i] : '?') << 3);
            UBYTE* dst = e->text + TEXT_ROWBYTES + 1 + i; /* row 1, byte column i + 1 */
            dst[0] = src[0]; dst[TEXT_ROWBYTES] = src[1]; dst[2 * TEXT_ROWBYTES] = src[2];
            dst[3 * TEXT_ROWBYTES] = src[3]; dst[4 * TEXT_ROWBYTES] = src[4];
            dst[5 * TEXT_ROWBYTES] = src[5]; dst[6 * TEXT_ROWBYTES] = src[6];
            dst[7 * TEXT_ROWBYTES] = src[7];
        }
        if (s_flip) flipTextRows(e->text, used);
        if (outline)
        {
            /* OR each glyph's pre-dilated mask (10 rows x 3 bytes: the pixel left of the glyph,
             * the glyph byte, the pixel right of it) into the outline buffer */
            if (!s_outlineGlyphs[outline - 1]) buildOutlineGlyphs(outline - 1);
            const UBYTE* og = s_outlineGlyphs[outline - 1];
            if (!og) return false;
            /* + one word: the one-pass text blit (hwMask2Blit) fetches the word after the string
             * through B, which has no last-word mask, so it must be empty */
            clearTextRows(e->outl, (UWORD)(used + 2 <= TEXT_ROWBYTES ? used + 2 : TEXT_ROWBYTES));
            for (int i = 0; i < n; i++)
            {
                const UBYTE* src = og + (glyphs[i] < hwFontCount() ? glyphs[i] : '?') * 30;
                UBYTE* dst = e->outl + i; /* byte i = left neighbour of glyph byte i + 1 */
                for (UWORD row = 0; row < TEXT_ROWS; row++, src += 3, dst += TEXT_ROWBYTES)
                {
                    dst[0] |= src[0];
                    dst[1] |= src[1];
                    dst[2] |= src[2];
                }
            }
            if (s_flip) flipTextRows(e->outl, used);
        }
        memcpy(e->g, glyphs, (size_t)n * 2);
        e->n = (UBYTE)n;
        e->outline = (UBYTE)outline;
        e->flip = (UBYTE)s_flip;
        e->valid = 1;
    }
    s_drawn++;
    const int dx = x - 8 * scale, dy = y - scale, w = (n + 2) * 8 * scale;
    const UWORD rowBytes = scale > 1 ? BIG_ROWBYTES : TEXT_ROWBYTES, rows = (UWORD)(TEXT_ROWS * scale);
    UBYTE* const textMask = scale > 1 ? s_bigBuf : e->text;
    UBYTE* const outlineMask = scale > 1 ? s_bigBuf + BIG_ROWBYTES * BIG_ROWS : e->outl;
    if (scale > 1)
    {
        hwBlitIdle(); /* the big buffers may still be read by the previous string's blit */
        scaleMask(e->text, (UWORD)(n + 2), s_bigBuf, scale, tab);
    }
    if (outline)
    {
        if (scale > 1) scaleMask(e->outl, (UWORD)(n + 2), outlineMask, scale, tab);
        const UBYTE black = hwPen(0, 0, 0);
        /* outline (black = colour 0) and text in one pass per plane */
        if (!s_behind && black == 0)
        {
            const UBYTE pen1 = s_forcePen ? s_forcePen : hwPen(r, g, b);
            if (hwMask2Blit(textMask, outlineMask, rowBytes, (UWORD)w, rows, (WORD)dx, (WORD)dy, pen1))
                return true;
        }
        if (!hwMaskBlit(outlineMask, rowBytes, (UWORD)w, rows, (WORD)dx, (WORD)dy, black, s_behind))
            hwMask(outlineMask, rowBytes, 0, 0, (UWORD)w, rows, (WORD)dx, (WORD)dy, 1, black, s_behind);
    }
    const UBYTE pen = s_forcePen ? s_forcePen : hwPen(r, g, b);
    if (!hwMaskBlit(textMask, rowBytes, (UWORD)w, rows, (WORD)dx, (WORD)dy, pen, s_behind))
        hwMask(textMask, rowBytes, 0, 0, (UWORD)w, rows, (WORD)dx, (WORD)dy, 1, pen, s_behind);
    return true;
}

/* Same with a temporary colour and alpha mod (the original sets them, draws, then restores
 * white/opaque through four wrapper calls). */
bool vvv_grid_tile_col(SDL_Texture* S, int t, int x, int y, int w, int h,
    int r, int g, int b, int a, int scalex, int scaley)
{
    if (!S) return true;
    S->cr = (Uint8)r; S->cg = (Uint8)g; S->cb = (Uint8)b; S->ca = (Uint8)a;
    bool result = vvv_grid_tile(S, t, x, y, w, h, scalex, scaley);
    S->cr = S->cg = S->cb = S->ca = 255;
    return result;
}

/* x / 255 for 0 <= x <= 65534, exact, without a library divide */
static inline __attribute__((always_inline)) UBYTE div255(ULONG x) { return (UBYTE)((x + 1 + (x >> 8)) >> 8); }

static bool renderInts(SDL_Texture* S, const int sx, const int sy, const int sw, const int sh,
    const int dx, const int dy, const int dw, const int dh)
{
    if (!S || !s_target) return true;

    /* the tile layer: record cells */
    if (s_target->kind == K_FOREGROUND)
    {
        if ((S->kind == K_TILES0 || S->kind == K_TILES1 || S->kind == K_TILES2) && sw == 8 && sh == 8)
        {
            int cols = S->w / 8;
            int cx = dx >> 3, cy = dy >> 3;
            if (cx >= 0 && cx < 40 && cy >= 0 && cy < 30)
                stageCell((UWORD)((cy << 5) + (cy << 3) + cx), (UWORD)((UWORD)(sy >> 3) * (UWORD)cols + (sx >> 3)));
        }
        return true;
    }
    if (!isScreen(s_target)) return true;
    /* Ignored intermediate copies must not begin a frame before the tower updates its base. */
    if (S->kind == K_OTHER || S->kind == K_ENTCOL) return true;
    ensureFrame(s_target);

    if (S->kind == K_FOREGROUND)
    {
        needRealFrame();
        if (s_frameBase == HW_BASE_BLACK)
        {
            hwFrameBegin(HW_BASE_PRISTINE); /* first op of the frame targeted a non-gameplay screen */
            s_frameBase = HW_BASE_PRISTINE;
        }
        rebuildIfNeeded();
        s_behind = false;
        return true;
    }
    if (S->kind == K_OTHER || S->kind == K_ENTCOL || isScreen(S)) return true; /* buffers, backgrounds, shake... */

    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return true;
    hash4(S->id, ((ULONG)(UWORD)sx << 16) | (UWORD)sy, ((ULONG)(UWORD)dx << 16) | (UWORD)dy,
        ((ULONG)(UWORD)dw << 16) | (UWORD)dh);
    /* The pen is chosen once, here, and used below: skipped frames then allocate colour slots
     * in exactly the same order as drawn frames, and the hash holds the slot, not the colour. */
    UBYTE hpen = 0;
    switch (S->kind)
    {
    case K_TILES0: case K_TILES1:
    {
        const unsigned char* tm = hwTileMask(S->kind == K_TILES0 ? 0 : 1);
        int tile = (int)mulu16((UWORD)(sy >> 3), (UWORD)(S->w >> 3)) + (sx >> 3);
        UWORD count = be16(tm + 6);
        if (tile >= count) return true;
        if (S->tinted) hpen = hwPen(S->cr, S->cg, S->cb);
        else
        {
            UWORD rgb = be16(tm + 12 + count * 8 + tile * 2);
            /* channel level (0-15) * 17 * mod / 255 without __divsi3: div255() is exact here */
            hpen = hwPen(div255(mulu16((UWORD)(((rgb >> 8) & 15) * 17), S->cr)),
                div255(mulu16((UWORD)(((rgb >> 4) & 15) * 17), S->cg)),
                div255(mulu16((UWORD)((rgb & 15) * 17), S->cb)));
        }
        break;
    }
    case K_SPRITES: case K_FLIPSPRITES: case K_FONT:
        hpen = hwPen(S->cr, S->cg, S->cb);
        break;
    case K_IMAGE:
        if (!strncmp(S->name, "levelcomplete", 13) || !strncmp(S->name, "fliplevelcomplete", 17)) hpen = hwPen(0xAA, 0xAA, 0xFF);
        else if (!strncmp(S->name, "gamecomplete", 12) || !strncmp(S->name, "flipgamecomplete", 16)) hpen = hwPen(0xCC, 0xCC, 0xEE);
        else if (strncmp(S->name, "minimap", 7) && strncmp(S->name, "ending", 6)) hpen = hwPen(S->cr, S->cg, S->cb);
        break;
    default:
        break;
    }
    hash4(hpen, (ULONG)sw, (ULONG)sh, S->ca);
    if (s_skip) return true;
    /* nearly always 1: avoid the software divide */
    UBYTE scale = dw == sw ? 1 : (UBYTE)(dw / sw);
    if (scale < 1) scale = 1;
    UBYTE pen;
    s_drawn++;

    switch (S->kind)
    {
    case K_TILES2:
    {
        UWORD tile = (UWORD)((UWORD)(sy >> 3) * (UWORD)(S->w >> 3) + (sx >> 3));
        if (sw == 8 && dw == 8 && sh == dh && !(sx & 7) && !(sy & 7))
            hwTowerTile(tile % 30, (WORD)dx, (WORD)dy, (UWORD)sh);
        break;
    }
    case K_TILES0: case K_TILES1:
    {
        const unsigned char* tm = hwTileMask(S->kind == K_TILES0 ? 0 : 1);
        int tile = (int)mulu16((UWORD)(sy >> 3), (UWORD)(S->w >> 3)) + (sx >> 3);
        UWORD count = be16(tm + 6);
        if (tile >= count) return true;
        pen = hpen;
        if (!(scale == 1 && sw == 8 && sh == 8 && !(sx & 7) && !(sy & 7) &&
              hwMaskBlit(hwTileMaskW(S->kind == K_TILES0 ? 0 : 1) + tile * 16, 2, 8, 8, dx, dy, pen, s_behind)))
            hwMask(tm + 12 + tile * 8, 1, sx & 7, sy & 7, sw, sh, dx, dy, scale, pen, s_behind);
        break;
    }
    case K_SPRITES: case K_FLIPSPRITES:
    {
        const unsigned char* sp = hwSprites(S->kind == K_FLIPSPRITES);
        int frame = (int)mulu16((UWORD)(sy >> 5), (UWORD)(S->w >> 5)) + (sx >> 5);
        if (frame >= 192) return true;
        pen = hpen;
        /* whole 32x32 frame on top of the tiles: one interleaved bob blit */
        if (scale == 1 && sw == 32 && sh == 32 && !(sx & 31) && !(sy & 31) && !s_behind &&
            hwBobBlit(sp + 12 + frame * 128, (WORD)dx, (WORD)dy, pen))
            break;
        if (!(scale == 1 && sw == 32 && sh == 32 && !(sx & 31) && !(sy & 31) &&
              hwMaskBlit(sp + 12 + frame * 128, 4, 32, 32, dx, dy, pen, s_behind)))
            hwMask(sp + 12 + frame * 128, 4, sx & 31, sy & 31, sw, sh, dx, dy, scale, pen, s_behind);
        break;
    }
    case K_FONT:
    {
        const unsigned char* fp = hwFont();
        int glyph = (sy >> 3) * 16 + (sx >> 3);
        if (glyph >= hwFontCount()) break;
        pen = hpen;
        if (!(scale == 1 && sw == 8 && sh == 8 && !(sx & 7) && !(sy & 7) &&
              hwMaskBlit(hwFontW() + glyph * 16, 2, 8, 8, dx, dy, pen, s_behind)))
            hwMask(fp + 12 + glyph * 8, 1, sx & 7, sy & 7, sw, sh, dx, dy, scale, pen, s_behind);
        break;
    }
    case K_COVERED:
        hwFill(dx, dy, dw, dh, 0, s_behind); /* unexplored map cells: black box */
        break;
    case K_IMAGE:
    {
        char base[24]; unsigned i = 0;
        while (S->name[i] && S->name[i] != '/') { base[i] = S->name[i]; i++; }
        base[i] = 0;
        unsigned long size = 0;
        const unsigned char* im = hwImage(base, &size);
        if (!im) return true;
        UWORD kind = be16(im + 6), iw = be16(im + 8), ih = be16(im + 10), frames = be16(im + 12);
        if (kind == 0)
        {
            UWORD rowBytes = ((iw + 15) & ~15) >> 3;
            UWORD fw = frames > 1 ? iw : iw;
            int frame = frames > 1 ? (sx / fw) + (sy / ih) * (S->w / fw) : 0;
            if (frames <= 1 && scale == 1 && sx == 0 && sy == 0 && sw == iw && sh == ih)
            {
                /* single-frame image drawn whole: no divides */
                pen = hpen;
                if (!hwMaskBlit(im + 14, rowBytes, iw, ih, dx, dy, pen, s_behind))
                    hwMask(im + 14, rowBytes, 0, 0, sw, sh, dx, dy, 1, pen, s_behind);
                break;
            }
            const unsigned char* fr = im + 14 + (unsigned long)frame * rowBytes * ih;
            /* banners have one baked colour; the others are tinted through the colour mod */
            pen = hpen;
            if (!(scale == 1 && !(sx % fw) && !(sy % ih) && sw == iw && sh == ih &&
                  hwMaskBlit(fr, rowBytes, iw, ih, dx, dy, pen, s_behind)))
                hwMask(fr, rowBytes, sx % fw, sy % ih, sw, sh, dx, dy, scale, pen, s_behind);
        }
        else
        {
            /* planar art (minimap, ending): own 16-colour palette in entries 0-15 */
            hwPlanar(im + 14 + 32, iw, ih, dx, dy);
        }
        break;
    }
    default: break;
    }
    return true;
}
/* Graphics::drawbackground lab boxes (32x12 or 12x32): the box interior is the backdrop colour,
 * which is colour 0 (hwBackdrop) and already on the restored page, so only the 1-pixel outline
 * is drawn, as one mask blit (the original fills the box twice: outline colour, then the
 * backdrop colour inside). Overlapping boxes show each other's outline. False: caller fills. */
static UBYTE* s_boxMask[2];
bool vvv_lab_box(int x, int y, int w, int h, int r, int g, int b)
{
    if (!isScreen(s_target) || !s_behind) return false;
    const int shape = (w == 32 && h == 12) ? 0 : (w == 12 && h == 32) ? 1 : -1;
    if (shape < 0) return false;
    const UWORD rowBytes = shape == 0 ? 4 : 2;
    if (!s_boxMask[shape])
    {
        UBYTE* m = (UBYTE*)hwAllocChip((ULONG)rowBytes * h + 4);
        if (!m) return false;
        for (int yy = 0; yy < h; yy++)
            for (int xx = 0; xx < w; xx++)
                if (yy == 0 || yy == h - 1 || xx == 0 || xx == w - 1)
                    m[yy * rowBytes + (xx >> 3)] |= (UBYTE)(0x80 >> (xx & 7));
        s_boxMask[shape] = m;
    }
    ensureFrame(s_target);
    const UBYTE pen = hwPen((Uint8)r, (Uint8)g, (Uint8)b);
    hash4(0xB0B0, ((ULONG)(UWORD)x << 16) | (UWORD)y, (ULONG)shape, pen);
    if (s_skip) return true;
    s_drawn++;
    if (hwMaskBlit(s_boxMask[shape], rowBytes, (UWORD)w, (UWORD)h, x, y, pen, s_behind)) return true;
    /* partly off the bitmap: the CPU mask path clips */
    hwMask(s_boxMask[shape], rowBytes, 0, 0, (UWORD)w, (UWORD)h, x, y, 1, pen, s_behind);
    return true;
}

/* Graphics::drawentity moving platforms/conveyors: n (4 or 8) copies of one 8x8 tile in a row,
 * drawn as one blit of a strip built in chip RAM instead of n tile calls. Returns false when it
 * cannot (the caller then draws the tiles one by one). */
/* ---- room name baked into the clean page (Graphics::render_roomname) ----
 * The bar and the outlined name are drawn into the clean page once per room; afterwards only
 * the name's colour register is updated (it glows). 0: draw normally, 1: nothing to draw,
 * 2: draw now (into the clean page), then call vvv_roomname_end(). */
static char s_bakedName[48];
static int s_bakedY = -1;
static UBYTE s_bakedGen, s_bakedFlip;
int vvv_roomname_begin(const char* name, int y, int r, int g, int b, int translucent)
{
    if (!isScreen(s_target) || translucent || s_behind || hwTowerActive() || strlen(name) >= sizeof(s_bakedName))
        return 0;
    ensureFrame(s_target);
    if (s_frameBase != HW_BASE_PRISTINE) return 0;
    const bool same = s_bakedY == y && s_bakedGen == hwPristineGen() && s_bakedFlip == (UBYTE)s_flip &&
        !strcmp(s_bakedName, name);
    const UBYTE pen = hwNameColour(1, (Uint8)r, (Uint8)g, (Uint8)b);
    if (!pen) return 0;
    if (same) return 1;
    s_forcePen = pen;
    hwDrawToPristine(1);
    strcpy(s_bakedName, name);
    s_bakedY = y;
    s_bakedFlip = (UBYTE)s_flip;
    return 2;
}
void vvv_roomname_end(void)
{
    s_forcePen = 0;
    hwDrawToPristine(0);
    s_bakedGen = hwPristineGen();
}

void vvv_set_flipmode(int on) { s_flip = on != 0; }
void vvv_final_colour(int col) { hwFinalColour((UBYTE)col); }

/* strip cache: conveyors and platforms reuse a few (tile, length) strips every frame */
enum { RUN_SLOTS = 16, RUN_BYTES = 8 * 10 + 4 };
static UBYTE* s_runBuf; /* chip, RUN_SLOTS x RUN_BYTES */
static UWORD s_runKey[RUN_SLOTS]; /* (set << 15) | (tile << 4) | n, 0 = empty */
static UBYTE s_runNext;
bool vvv_tile_run(SDL_Texture* S, int t, int x, int y, int n)
{
    if (!S || !isScreen(s_target) || n <= 0 || n > 8 || t < 0 || t > 2047) return false;
    if (S->kind != K_TILES0 && S->kind != K_TILES1) return false;
    const unsigned char* tm = hwTileMask(S->kind == K_TILES0 ? 0 : 1);
    const UWORD count = be16(tm + 6);
    if (t >= count) return true; /* renderInts draws nothing for these either */
    if (!s_runBuf) s_runBuf = (UBYTE*)hwAllocChip(RUN_SLOTS * RUN_BYTES);
    if (!s_runBuf) return false;
    ensureFrame(s_target);
    UBYTE pen;
    if (S->tinted) pen = hwPen(S->cr, S->cg, S->cb);
    else
    {
        const UWORD rgb = be16(tm + 12 + count * 8 + t * 2);
        pen = hwPen(div255(mulu16((UWORD)(((rgb >> 8) & 15) * 17), S->cr)),
            div255(mulu16((UWORD)(((rgb >> 4) & 15) * 17), S->cg)),
            div255(mulu16((UWORD)((rgb & 15) * 17), S->cb)));
    }
    hash4(0x7E55 ^ S->id, ((ULONG)(UWORD)x << 16) | (UWORD)y, ((ULONG)(UWORD)t << 8) | (UWORD)n, pen);
    if (s_skip) return true;
    s_drawn++;
    const UWORD rowBytes = (UWORD)(((n * 8 + 15) >> 4) << 1);
    const UWORD key = (UWORD)(((S->kind == K_TILES1) << 15) | (t << 4) | n);
    UBYTE slot = 0xFF;
    for (UBYTE i = 0; i < RUN_SLOTS; i++) if (s_runKey[i] == key) { slot = i; break; }
    if (slot == 0xFF)
    {
        slot = s_runNext;
        s_runNext = (UBYTE)((s_runNext + 1) & (RUN_SLOTS - 1));
        hwBlitIdle(); /* the slot being replaced may still be read by a blit */
        const unsigned char* rows = tm + 12 + t * 8;
        UBYTE* buf = s_runBuf + slot * RUN_BYTES;
        for (int r = 0; r < 8; r++)
        {
            UBYTE* d = buf + r * rowBytes;
            const UBYTE v = rows[r];
            int k = 0;
            for (; k < n; k++) d[k] = v;
            for (; k < rowBytes; k++) d[k] = 0;
        }
        s_runKey[slot] = key;
    }
    UBYTE* buf = s_runBuf + slot * RUN_BYTES;
    if (!hwMaskBlit(buf, rowBytes, (UWORD)(n * 8), 8, x, y, pen, s_behind))
    {
        /* off the bitmap edge: per-tile masks clip themselves */
        const unsigned char* rows = tm + 12 + t * 8;
        for (int k = 0; k < n; k++)
            hwMask(rows, 1, 0, 0, 8, 8, x + k * 8, y, 1, pen, s_behind);
    }
    return true;
}

bool SDL_RenderTexture(SDL_Renderer* r, SDL_Texture* t, const SDL_FRect* src, const SDL_FRect* dst)
{
    return SDL_RenderTextureRotated(r, t, src, dst, 0, NULL, SDL_FLIP_NONE);
}
SDL_Surface* SDL_RenderReadPixels(SDL_Renderer*, const SDL_Rect* rect)
{
    return SDL_CreateSurface(rect ? rect->w : 320, rect ? rect->h : 240, SDL_PIXELFORMAT_ARGB8888);
}

/* ---------------- present / input / audio hooks ---------------- */
void vvv_present(void)
{
    /* a frame that only cleared the screen still has to show black */
    if (s_pendingClear && !s_frameOpen)
    {
        s_frameBase = HW_BASE_BLACK;
        s_frameHash = 2166136261UL;
        s_frameOpen = true;
        s_skip = s_stableFrames >= 2;
        if (s_skip) hwBeginPensOnly();
        else hwFrameBegin(HW_BASE_BLACK);
        s_drawn = 0;
        s_pendingClear = false;
    }
    hashMix(s_warpRequest);
    hashMix(s_flip ? 0xF11Bu : 0u);
    hwSetFlip(s_flip);
    const bool same = s_frameHash == s_lastHash;
    s_lastHash = s_frameHash;
    s_frameOpen = false;
    if (s_skip)
    {
        s_skip = false;
        if (!same)
        {
            /* changed: keep the current picture and palette, draw the next frame in full */
            s_stableFrames = 0;
            hwPresentNothing();
            s_warpRequest = 0;
            return;
        }
        vvvPresentSkipped();
        hwPresentUnchanged();
        s_warpRequest = 0;
        return;
    }
    if (s_frameBase == HW_BASE_BLACK && same) { if (s_stableFrames < 255) s_stableFrames++; }
    else s_stableFrames = 0;
    { static unsigned n; if (n < 3 || (n % 20) == 0) DBG("vvv: present#%ld drawn=%ld base=%ld behind=%ld\n", (long)n, (long)s_drawn, (long)s_frameBase, (long)s_behind); n++; }
    vvvPresent();
    s_warpRequest = 0; /* next gameplay frame must opt in; menus do not bake a background */
}

void vvv_keypoll_set(unsigned int code, int down);
void vvv_set_key(unsigned code, int down) { vvv_keypoll_set(code, down); }

} /* extern "C" */
