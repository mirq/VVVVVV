/* Host implementation of the SDL3-shim backend interface (compat/SDL3/SDL.h):
 * headless, no pixels. Textures/surfaces carry only their size so the original
 * Graphics code can run. All drawing calls are counted (see backend_stats) so a
 * run can show the renderer is being exercised. */
#include "SDL3/SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct SDL_Texture { int w, h; SDL_PixelFormat fmt; SDL_TextureAccess access; unsigned id; };
struct SDL_Renderer { int dummy; };

static SDL_Renderer s_renderer;
SDL_Renderer* vvv_renderer = &s_renderer;
unsigned vvv_rng_state = 2463534242u;
unsigned long vvv_draw_calls = 0;

static SDL_Texture* s_target = NULL;
static SDL_Texture* s_tex_by_id[1024];
static unsigned s_next_id = 1;
static char s_err[1] = "";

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

SDL_Surface* SDL_CreateSurface(int w, int h, SDL_PixelFormat f)
{
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    s->w = w; s->h = h; s->format = f; s->pitch = w * 4;
    s->pixels = calloc((size_t)(w > 0 ? w : 1) * (h > 0 ? h : 1), 4);
    return s;
}
SDL_Surface* SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat f, void* p, int pitch)
{
    SDL_Surface* s = SDL_CreateSurface(0, 0, f);
    free(s->pixels); s->w = w; s->h = h; s->pixels = p; s->pitch = pitch;
    return s;
}
SDL_Surface* SDL_ConvertSurface(SDL_Surface* s, SDL_PixelFormat f)
{
    SDL_Surface* n = SDL_CreateSurface(s->w, s->h, f);
    return n;
}
void SDL_DestroySurface(SDL_Surface* s) { if (s) { free(s->pixels); free(s); } }
bool SDL_LockSurface(SDL_Surface*) { return true; }
void SDL_UnlockSurface(SDL_Surface*) {}
bool SDL_BlitSurface(SDL_Surface*, const SDL_Rect*, SDL_Surface*, SDL_Rect*) { vvv_draw_calls++; return true; }
bool SDL_BlitSurfaceScaled(SDL_Surface*, const SDL_Rect*, SDL_Surface*, SDL_Rect*, SDL_ScaleMode) { vvv_draw_calls++; return true; }
bool SDL_SetSurfaceBlendMode(SDL_Surface*, SDL_BlendMode) { return true; }
bool SDL_GetSurfaceBlendMode(SDL_Surface*, SDL_BlendMode* m) { *m = SDL_BLENDMODE_NONE; return true; }
bool SDL_ReadSurfacePixel(SDL_Surface*, int, int, Uint8* r, Uint8* g, Uint8* b, Uint8* a) { *r = *g = *b = 0; *a = 255; return true; }
bool SDL_WriteSurfacePixel(SDL_Surface*, int, int, Uint8, Uint8, Uint8, Uint8) { return true; }

SDL_Texture* SDL_CreateTexture(SDL_Renderer*, SDL_PixelFormat f, SDL_TextureAccess a, int w, int h)
{
    SDL_Texture* t = (SDL_Texture*)calloc(1, sizeof(SDL_Texture));
    t->w = w; t->h = h; t->fmt = f; t->access = a;
    t->id = s_next_id++;
    if (t->id < 1024) s_tex_by_id[t->id] = t;
    return t;
}
SDL_Texture* SDL_CreateTextureFromSurface(SDL_Renderer* r, SDL_Surface* s)
{
    return SDL_CreateTexture(r, s->format, SDL_TEXTUREACCESS_STATIC, s->w, s->h);
}
void SDL_DestroyTexture(SDL_Texture* t)
{
    if (!t) return;
    if (t->id < 1024) s_tex_by_id[t->id] = NULL;
    free(t);
}
bool SDL_UpdateTexture(SDL_Texture*, const SDL_Rect*, const void*, int) { return true; }
SDL_PropertiesID SDL_GetTextureProperties(SDL_Texture* t) { return t ? t->id : 0; }
Sint64 SDL_GetNumberProperty(SDL_PropertiesID p, const char* name, Sint64 def)
{
    SDL_Texture* t = p < 1024 ? s_tex_by_id[p] : NULL;
    if (!t) return def;
    if (!strcmp(name, SDL_PROP_TEXTURE_WIDTH_NUMBER)) return t->w;
    if (!strcmp(name, SDL_PROP_TEXTURE_HEIGHT_NUMBER)) return t->h;
    if (!strcmp(name, SDL_PROP_TEXTURE_FORMAT_NUMBER)) return t->fmt;
    if (!strcmp(name, SDL_PROP_TEXTURE_ACCESS_NUMBER)) return t->access;
    return def;
}
bool SDL_SetTextureScaleMode(SDL_Texture*, SDL_ScaleMode) { return true; }
bool SDL_SetTextureBlendMode(SDL_Texture*, SDL_BlendMode) { return true; }
bool SDL_SetTextureColorMod(SDL_Texture*, Uint8, Uint8, Uint8) { return true; }
bool SDL_SetTextureAlphaMod(SDL_Texture*, Uint8) { return true; }
bool SDL_GetTextureColorMod(SDL_Texture*, Uint8* r, Uint8* g, Uint8* b) { *r = *g = *b = 255; return true; }
bool SDL_GetTextureAlphaMod(SDL_Texture*, Uint8* a) { *a = 255; return true; }
SDL_Texture* SDL_GetRenderTarget(SDL_Renderer*) { return s_target; }
bool SDL_SetRenderTarget(SDL_Renderer*, SDL_Texture* t) { s_target = t; return true; }
bool SDL_SetRenderDrawColor(SDL_Renderer*, Uint8, Uint8, Uint8, Uint8) { return true; }
bool SDL_SetRenderDrawBlendMode(SDL_Renderer*, SDL_BlendMode) { return true; }
bool SDL_RenderClear(SDL_Renderer*) { vvv_draw_calls++; return true; }
bool SDL_RenderFillRect(SDL_Renderer*, const SDL_FRect*) { vvv_draw_calls++; return true; }
bool SDL_RenderRect(SDL_Renderer*, const SDL_FRect*) { vvv_draw_calls++; return true; }
bool SDL_RenderLine(SDL_Renderer*, vfloat, vfloat, vfloat, vfloat) { vvv_draw_calls++; return true; }
bool SDL_RenderPoints(SDL_Renderer*, const SDL_FPoint*, int) { vvv_draw_calls++; return true; }
bool SDL_RenderTexture(SDL_Renderer*, SDL_Texture*, const SDL_FRect*, const SDL_FRect*) { vvv_draw_calls++; return true; }
bool SDL_RenderTextureRotated(SDL_Renderer*, SDL_Texture*, const SDL_FRect*, const SDL_FRect*, vfloat, const SDL_FPoint*, SDL_FlipMode) { vvv_draw_calls++; return true; }
SDL_Surface* SDL_RenderReadPixels(SDL_Renderer*, const SDL_Rect* r)
{
    return SDL_CreateSurface(r ? r->w : 320, r ? r->h : 240, SDL_PIXELFORMAT_ARGB8888);
}

/* hooks used by the replaced Font/Music files */
void vvv_font_print(unsigned, int, int, const char*, int, int, int) { vvv_draw_calls++; }
void vvv_music_play(int) {}
void vvv_music_stop(void) {}
void vvv_sfx_play(int) {}

} /* extern "C" */
