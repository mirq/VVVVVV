/* Host pixel backend for the SDL3-shim interface (compat/SDL3/SDL.h).
 * REFERENCE renderer: every texture and surface is an RGBA8 buffer (bytes
 * R,G,B,A; the nominal SDL_PixelFormat is ignored). Implements what
 * Graphics.cpp/Render.cpp/GraphicsUtil.cpp actually call: render targets, copy
 * with colour/alpha mod + blend (NONE/BLEND/ADD/MOD) + flips, fill/draw rect,
 * lines, points, clear, surface blit/convert/pixel access, read-back.
 * Also counts the draw calls per (target texture, source texture, kind). */
#include "SDL3/SDL.h"
#include "backend_host.h"
#include <map>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct SDL_Texture {
    int w, h; SDL_PixelFormat fmt; SDL_TextureAccess access; unsigned id;
    Uint8* px;
    Uint8 cr, cg, cb, ca; SDL_BlendMode blend;
    char name[24];
};
struct SDL_Renderer { int dummy; };

static SDL_Renderer s_renderer;
SDL_Renderer* vvv_renderer = &s_renderer;
unsigned vvv_rng_state = 2463534242u;
unsigned long vvv_draw_calls = 0;

#define MAXTEX 1024
static SDL_Texture* s_tex_by_id[MAXTEX];
static unsigned s_next_id = 2;      /* id 1 = window */
static SDL_Texture* s_target = NULL; /* NULL = window */
static SDL_Texture s_window;
static bool s_window_init = false;
static Uint8 s_dr = 0, s_dg = 0, s_db = 0, s_da = 255;
static SDL_BlendMode s_dblend = SDL_BLENDMODE_NONE;
static char s_err[1] = "";

/* ---------------- stats ---------------- */
enum Kind { K_COPY, K_FILL, K_RECT, K_LINE, K_POINTS, K_CLEAR, K_BLIT, K_UPDATE, K_READ, K_NKINDS };
static const char* kind_name[K_NKINDS] = { "copy", "fill", "rect", "line", "points", "clear", "blit", "update", "read" };
struct Rec { unsigned long n, area; };
static std::map<unsigned, Rec> s_stats;
static unsigned long s_targets_set = 0;
static void stat(unsigned tgt, unsigned src, Kind k, long area)
{
    unsigned key = (tgt << 20) | (src << 4) | (unsigned)k;
    Rec& r = s_stats[key];
    r.n++; r.area += area > 0 ? area : 0;
    vvv_draw_calls++;
}

static void ensure_window(void)
{
    if (s_window_init) return;
    s_window_init = true;
    s_window.w = 320; s_window.h = 240; s_window.id = 1;
    s_window.px = (Uint8*)calloc(320 * 240, 4);
    s_window.cr = s_window.cg = s_window.cb = s_window.ca = 255;
    s_window.blend = SDL_BLENDMODE_NONE;
    strcpy(s_window.name, "window");
    s_tex_by_id[1] = &s_window;
}
static SDL_Texture* tgt(void) { ensure_window(); return s_target ? s_target : &s_window; }

extern "C" {

void vvv_assert_fail(const char* expr, const char* file, int line)
{
    fprintf(stderr, "ASSERT FAILED: %s (%s:%d)\n", expr, file, line);
    abort();
}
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
int SDL_strcasecmp(const char* a, const char* b) { return strcasecmp(a, b); }
Uint64 SDL_GetTicks(void) { return 0; }
const char* SDL_GetError(void) { return s_err; }
bool SDL_GetHintBoolean(const char*, bool d) { return d; }
char* SDL_GetClipboardText(void) { return strdup(""); }
void SDL_MinimizeWindow(SDL_Window*) {}
bool SDL_ShowSimpleMessageBox(Uint32, const char* t, const char* m, SDL_Window*) { fprintf(stderr, "%s: %s\n", t, m); return true; }

/* ---------------- blending ---------------- */
static inline void put(Uint8* d, int sr, int sg, int sb, int sa, SDL_BlendMode m)
{
    switch (m)
    {
    case SDL_BLENDMODE_NONE: d[0] = sr; d[1] = sg; d[2] = sb; d[3] = sa; break;
    case SDL_BLENDMODE_BLEND:
        if (sa == 255) { d[0] = sr; d[1] = sg; d[2] = sb; d[3] = 255; }
        else if (sa) {
            d[0] = (sr * sa + d[0] * (255 - sa) + 127) / 255;
            d[1] = (sg * sa + d[1] * (255 - sa) + 127) / 255;
            d[2] = (sb * sa + d[2] * (255 - sa) + 127) / 255;
            d[3] = sa + (d[3] * (255 - sa) + 127) / 255;
        }
        break;
    case SDL_BLENDMODE_ADD: {
        int r = d[0] + (sr * sa + 127) / 255, g = d[1] + (sg * sa + 127) / 255, b = d[2] + (sb * sa + 127) / 255;
        d[0] = r > 255 ? 255 : r; d[1] = g > 255 ? 255 : g; d[2] = b > 255 ? 255 : b; break; }
    case SDL_BLENDMODE_MOD:
        d[0] = (sr * d[0] + 127) / 255; d[1] = (sg * d[1] + 127) / 255; d[2] = (sb * d[2] + 127) / 255; break;
    }
}

/* ---------------- surfaces ---------------- */
SDL_Surface* SDL_CreateSurface(int w, int h, SDL_PixelFormat f)
{
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    s->w = w; s->h = h; s->format = f; s->pitch = w * 4;
    s->pixels = calloc((size_t)(w > 0 ? w : 1) * (h > 0 ? h : 1), 4);
    s->flags = SDL_BLENDMODE_BLEND; /* SDL: surfaces with alpha default to BLEND */
    return s;
}
SDL_Surface* SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat f, void* p, int pitch)
{
    SDL_Surface* s = SDL_CreateSurface(w, h, f);
    for (int y = 0; y < h; y++) memcpy((Uint8*)s->pixels + y * s->pitch, (Uint8*)p + y * pitch, (size_t)w * 4);
    return s;
}
SDL_Surface* SDL_ConvertSurface(SDL_Surface* s, SDL_PixelFormat f)
{
    if (!s) return NULL;
    SDL_Surface* n = SDL_CreateSurface(s->w, s->h, f);
    memcpy(n->pixels, s->pixels, (size_t)s->w * s->h * 4);
    n->flags = s->flags;
    return n;
}
void SDL_DestroySurface(SDL_Surface* s) { if (s) { free(s->pixels); free(s); } }
bool SDL_LockSurface(SDL_Surface*) { return true; }
void SDL_UnlockSurface(SDL_Surface*) {}
bool SDL_SetSurfaceBlendMode(SDL_Surface* s, SDL_BlendMode m) { s->flags = m; return true; }
bool SDL_GetSurfaceBlendMode(SDL_Surface* s, SDL_BlendMode* m) { *m = (SDL_BlendMode)s->flags; return true; }

static bool blit_px(SDL_Surface* src, const SDL_Rect* sr, SDL_Surface* dst, SDL_Rect* dr)
{
    SDL_Rect s = sr ? *sr : SDL_Rect{0, 0, src->w, src->h};
    int dx = dr ? dr->x : 0, dy = dr ? dr->y : 0;
    SDL_BlendMode m = (SDL_BlendMode)src->flags;
    for (int y = 0; y < s.h; y++)
    {
        int sy = s.y + y, ty = dy + y;
        if (sy < 0 || sy >= src->h || ty < 0 || ty >= dst->h) continue;
        for (int x = 0; x < s.w; x++)
        {
            int sx = s.x + x, tx = dx + x;
            if (sx < 0 || sx >= src->w || tx < 0 || tx >= dst->w) continue;
            const Uint8* sp = (Uint8*)src->pixels + sy * src->pitch + sx * 4;
            Uint8* dp = (Uint8*)dst->pixels + ty * dst->pitch + tx * 4;
            put(dp, sp[0], sp[1], sp[2], sp[3], m);
        }
    }
    return true;
}
bool SDL_BlitSurface(SDL_Surface* src, const SDL_Rect* sr, SDL_Surface* dst, SDL_Rect* dr)
{
    stat(0, 0, K_BLIT, sr ? sr->w * sr->h : src->w * src->h);
    return blit_px(src, sr, dst, dr);
}
bool SDL_BlitSurfaceScaled(SDL_Surface* src, const SDL_Rect* sr, SDL_Surface* dst, SDL_Rect* dr, SDL_ScaleMode)
{
    stat(0, 0, K_BLIT, 0);
    SDL_Rect s = sr ? *sr : SDL_Rect{0, 0, src->w, src->h};
    SDL_Rect d = dr ? *dr : SDL_Rect{0, 0, dst->w, dst->h};
    if (d.w <= 0 || d.h <= 0) return true;
    SDL_BlendMode m = (SDL_BlendMode)src->flags;
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++)
        {
            int sx = s.x + x * s.w / d.w, sy = s.y + y * s.h / d.h, tx = d.x + x, ty = d.y + y;
            if (sx < 0 || sx >= src->w || sy < 0 || sy >= src->h || tx < 0 || tx >= dst->w || ty < 0 || ty >= dst->h) continue;
            const Uint8* sp = (Uint8*)src->pixels + sy * src->pitch + sx * 4;
            put((Uint8*)dst->pixels + ty * dst->pitch + tx * 4, sp[0], sp[1], sp[2], sp[3], m);
        }
    return true;
}
bool SDL_ReadSurfacePixel(SDL_Surface* s, int x, int y, Uint8* r, Uint8* g, Uint8* b, Uint8* a)
{
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return false;
    const Uint8* p = (Uint8*)s->pixels + y * s->pitch + x * 4;
    *r = p[0]; *g = p[1]; *b = p[2]; *a = p[3];
    return true;
}
bool SDL_WriteSurfacePixel(SDL_Surface* s, int x, int y, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return false;
    Uint8* p = (Uint8*)s->pixels + y * s->pitch + x * 4;
    p[0] = r; p[1] = g; p[2] = b; p[3] = a;
    return true;
}

/* ---------------- textures ---------------- */
SDL_Texture* SDL_CreateTexture(SDL_Renderer*, SDL_PixelFormat f, SDL_TextureAccess a, int w, int h)
{
    SDL_Texture* t = (SDL_Texture*)calloc(1, sizeof(SDL_Texture));
    t->w = w; t->h = h; t->fmt = f; t->access = a;
    t->px = (Uint8*)calloc((size_t)w * h, 4);
    t->cr = t->cg = t->cb = t->ca = 255;
    t->blend = SDL_BLENDMODE_NONE;
    t->id = s_next_id++;
    snprintf(t->name, sizeof t->name, "tex%u", t->id);
    if (t->id < MAXTEX) s_tex_by_id[t->id] = t;
    return t;
}
SDL_Texture* SDL_CreateTextureFromSurface(SDL_Renderer* r, SDL_Surface* s)
{
    SDL_Texture* t = SDL_CreateTexture(r, s->format, SDL_TEXTUREACCESS_STATIC, s->w, s->h);
    for (int y = 0; y < s->h; y++) memcpy(t->px + (size_t)y * s->w * 4, (Uint8*)s->pixels + y * s->pitch, (size_t)s->w * 4);
    t->blend = (SDL_BlendMode)s->flags;
    return t;
}
void SDL_DestroyTexture(SDL_Texture* t)
{
    if (!t) return;
    if (t->id < MAXTEX) s_tex_by_id[t->id] = NULL;
    if (s_target == t) s_target = NULL;
    free(t->px); free(t);
}
bool SDL_UpdateTexture(SDL_Texture* t, const SDL_Rect* r, const void* pixels, int pitch)
{
    stat(t->id, 0, K_UPDATE, r ? r->w * r->h : t->w * t->h);
    SDL_Rect rr = r ? *r : SDL_Rect{0, 0, t->w, t->h};
    for (int y = 0; y < rr.h; y++)
        memcpy(t->px + ((size_t)(rr.y + y) * t->w + rr.x) * 4, (const Uint8*)pixels + y * pitch, (size_t)rr.w * 4);
    return true;
}
SDL_PropertiesID SDL_GetTextureProperties(SDL_Texture* t) { return t ? t->id : 0; }
Sint64 SDL_GetNumberProperty(SDL_PropertiesID p, const char* name, Sint64 def)
{
    ensure_window();
    SDL_Texture* t = p < MAXTEX ? s_tex_by_id[p] : NULL;
    if (!t) return def;
    if (!strcmp(name, SDL_PROP_TEXTURE_WIDTH_NUMBER)) return t->w;
    if (!strcmp(name, SDL_PROP_TEXTURE_HEIGHT_NUMBER)) return t->h;
    if (!strcmp(name, SDL_PROP_TEXTURE_FORMAT_NUMBER)) return t->fmt;
    if (!strcmp(name, SDL_PROP_TEXTURE_ACCESS_NUMBER)) return t->access;
    return def;
}
bool SDL_SetTextureScaleMode(SDL_Texture*, SDL_ScaleMode) { return true; }
bool SDL_SetTextureBlendMode(SDL_Texture* t, SDL_BlendMode m) { t->blend = m; return true; }
bool SDL_SetTextureColorMod(SDL_Texture* t, Uint8 r, Uint8 g, Uint8 b) { t->cr = r; t->cg = g; t->cb = b; return true; }
bool SDL_SetTextureAlphaMod(SDL_Texture* t, Uint8 a) { t->ca = a; return true; }
bool SDL_GetTextureColorMod(SDL_Texture* t, Uint8* r, Uint8* g, Uint8* b) { *r = t->cr; *g = t->cg; *b = t->cb; return true; }
bool SDL_GetTextureAlphaMod(SDL_Texture* t, Uint8* a) { *a = t->ca; return true; }

/* ---------------- renderer ---------------- */
SDL_Texture* SDL_GetRenderTarget(SDL_Renderer*) { return s_target; }
bool SDL_SetRenderTarget(SDL_Renderer*, SDL_Texture* t) { s_target = t; return true; }
bool SDL_SetRenderDrawColor(SDL_Renderer*, Uint8 R, Uint8 G, Uint8 B, Uint8 A) { s_dr = R; s_dg = G; s_db = B; s_da = A; return true; }
bool SDL_SetRenderDrawBlendMode(SDL_Renderer*, SDL_BlendMode m) { s_dblend = m; return true; }

bool SDL_RenderClear(SDL_Renderer*)
{
    SDL_Texture* T = tgt();
    stat(T->id, 0, K_CLEAR, T->w * T->h);
    for (int i = 0; i < T->w * T->h; i++) { Uint8* p = T->px + i * 4; p[0] = s_dr; p[1] = s_dg; p[2] = s_db; p[3] = s_da; }
    return true;
}
static void fillrect(SDL_Texture* T, int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > T->w) x1 = T->w;
    if (y1 > T->h) y1 = T->h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) put(T->px + ((size_t)y * T->w + x) * 4, s_dr, s_dg, s_db, s_da, s_dblend);
}
bool SDL_RenderFillRect(SDL_Renderer*, const SDL_FRect* r)
{
    SDL_Texture* T = tgt();
    int x = r ? (int)r->x : 0, y = r ? (int)r->y : 0, w = r ? (int)r->w : T->w, h = r ? (int)r->h : T->h;
    stat(T->id, 0, K_FILL, (long)w * h);
    fillrect(T, x, y, x + w, y + h);
    return true;
}
bool SDL_RenderRect(SDL_Renderer*, const SDL_FRect* r)
{
    SDL_Texture* T = tgt();
    int x = r ? (int)r->x : 0, y = r ? (int)r->y : 0, w = r ? (int)r->w : T->w, h = r ? (int)r->h : T->h;
    stat(T->id, 0, K_RECT, 2L * (w + h));
    if (w <= 0 || h <= 0) return true;
    fillrect(T, x, y, x + w, y + 1);
    fillrect(T, x, y + h - 1, x + w, y + h);
    fillrect(T, x, y + 1, x + 1, y + h - 1);
    fillrect(T, x + w - 1, y + 1, x + w, y + h - 1);
    return true;
}
bool SDL_RenderLine(SDL_Renderer*, vfloat fx1, vfloat fy1, vfloat fx2, vfloat fy2)
{
    SDL_Texture* T = tgt();
    int x1 = (int)fx1, y1 = (int)fy1, x2 = (int)fx2, y2 = (int)fy2;
    int dx = x2 > x1 ? x2 - x1 : x1 - x2, dy = y2 > y1 ? y2 - y1 : y1 - y2;
    stat(T->id, 0, K_LINE, (dx > dy ? dx : dy) + 1);
    int sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1, err = dx - dy;
    for (;;)
    {
        fillrect(T, x1, y1, x1 + 1, y1 + 1);
        if (x1 == x2 && y1 == y2) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x1 += sx; }
        if (e2 < dx) { err += dx; y1 += sy; }
    }
    return true;
}
bool SDL_RenderPoints(SDL_Renderer*, const SDL_FPoint* pts, int n)
{
    SDL_Texture* T = tgt();
    stat(T->id, 0, K_POINTS, n);
    for (int i = 0; i < n; i++) { int x = (int)pts[i].x, y = (int)pts[i].y; fillrect(T, x, y, x + 1, y + 1); }
    return true;
}
bool SDL_RenderTextureRotated(SDL_Renderer*, SDL_Texture* S, const SDL_FRect* src, const SDL_FRect* dst,
                              vfloat, const SDL_FPoint*, SDL_FlipMode flip)
{
    SDL_Texture* T = tgt();
    int sx0 = src ? (int)src->x : 0, sy0 = src ? (int)src->y : 0, sw = src ? (int)src->w : S->w, sh = src ? (int)src->h : S->h;
    int dx0 = dst ? (int)dst->x : 0, dy0 = dst ? (int)dst->y : 0, dw = dst ? (int)dst->w : T->w, dh = dst ? (int)dst->h : T->h;
    stat(T->id, S->id, K_COPY, (long)dw * dh);
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return true;
    int cr = S->cr, cg = S->cg, cb = S->cb, ca = S->ca;
    for (int y = 0; y < dh; y++)
    {
        int ty = dy0 + y; if (ty < 0 || ty >= T->h) continue;
        int fy = (flip & SDL_FLIP_VERTICAL) ? dh - 1 - y : y;
        int sy = sy0 + (int)(((long)fy * sh) / dh);
        if (sy < 0 || sy >= S->h) continue;
        for (int x = 0; x < dw; x++)
        {
            int tx = dx0 + x; if (tx < 0 || tx >= T->w) continue;
            int fx = (flip & SDL_FLIP_HORIZONTAL) ? dw - 1 - x : x;
            int sx = sx0 + (int)(((long)fx * sw) / dw);
            if (sx < 0 || sx >= S->w) continue;
            const Uint8* sp = S->px + ((size_t)sy * S->w + sx) * 4;
            int r = cr == 255 ? sp[0] : (sp[0] * cr + 127) / 255;
            int g = cg == 255 ? sp[1] : (sp[1] * cg + 127) / 255;
            int b = cb == 255 ? sp[2] : (sp[2] * cb + 127) / 255;
            int a = ca == 255 ? sp[3] : (sp[3] * ca + 127) / 255;
            put(T->px + ((size_t)ty * T->w + tx) * 4, r, g, b, a, S->blend);
        }
    }
    return true;
}
bool SDL_RenderTexture(SDL_Renderer* r, SDL_Texture* t, const SDL_FRect* src, const SDL_FRect* dst)
{
    return SDL_RenderTextureRotated(r, t, src, dst, 0, NULL, SDL_FLIP_NONE);
}
SDL_Surface* SDL_RenderReadPixels(SDL_Renderer*, const SDL_Rect* rect)
{
    SDL_Texture* T = tgt();
    stat(T->id, 0, K_READ, T->w * T->h);
    SDL_Rect r = rect ? *rect : SDL_Rect{0, 0, T->w, T->h};
    SDL_Surface* s = SDL_CreateSurface(r.w, r.h, SDL_PIXELFORMAT_ARGB8888);
    for (int y = 0; y < r.h; y++)
        for (int x = 0; x < r.w; x++)
        {
            int sx = r.x + x, sy = r.y + y;
            if (sx < 0 || sy < 0 || sx >= T->w || sy >= T->h) continue;
            memcpy((Uint8*)s->pixels + (y * r.w + x) * 4, T->px + ((size_t)sy * T->w + sx) * 4, 4);
        }
    return s;
}

void vvv_present(void) {}
void vvv_perf_mark(int) {}

/* hooks used by the replaced Music file */
void vvv_music_play(int) {}
void vvv_music_volume(int) {}
void vvv_music_stop(void) {}
void vvv_sfx_play(int) {}

/* ---------------- host extras ---------------- */
void vvv_name_texture(SDL_Texture* t, const char* name) { if (t) snprintf(t->name, sizeof t->name, "%s", name); }
const unsigned char* vvv_texture_pixels(SDL_Texture* t, int* w, int* h)
{
    if (!t) { ensure_window(); t = &s_window; }
    *w = t->w; *h = t->h;
    return t->px;
}
void vvv_stats_begin_frame(void) { s_stats.clear(); }
void vvv_stats_end_frame(FILE* f, int frame, const char* tag)
{
    fprintf(f, "F%d %s |", frame, tag);
    unsigned lasttgt = (unsigned)-1;
    for (std::map<unsigned, Rec>::iterator it = s_stats.begin(); it != s_stats.end(); ++it)
    {
        unsigned key = it->first, t = key >> 20, s = (key >> 4) & 0xFFFF, k = key & 15;
        if (t != lasttgt)
        {
            ensure_window();
            SDL_Texture* T = (t < MAXTEX) ? s_tex_by_id[t] : NULL;
            fprintf(f, " [%s]", T ? T->name : "?");
            lasttgt = t;
        }
        SDL_Texture* S = (s && s < MAXTEX) ? s_tex_by_id[s] : NULL;
        if (S) fprintf(f, " %s:%s=%lu(%lupx)", kind_name[k], S->name, it->second.n, it->second.area);
        else fprintf(f, " %s=%lu(%lupx)", kind_name[k], it->second.n, it->second.area);
    }
    fprintf(f, "\n");
}

} /* extern "C" */
