/* Port replacement for GraphicsResources.cpp: PNGs are decoded by the platform
 * hook vvv_png_decode (host: lodepng) into RGBA bytes; textures/surfaces then
 * go through the SDL-shim backend. No translated sprites, no custom regions.
 * TEX_WHITE/TEX_GRAYSCALE variants are produced exactly like the original. */
#include "GraphicsResources.h"
#include "FileSystemUtils.h"
#include "Graphics.h"
#include "Screen.h"
#include "Vlogging.h"
#include <stdlib.h>
#include <string.h>

extern "C" unsigned char* vvv_png_decode(const unsigned char* in, size_t len, unsigned* w, unsigned* h);
extern "C" void vvv_name_texture(SDL_Texture* t, const char* name);

static SDL_Surface* LoadRaw(const char* filename)
{
    unsigned char* mem = NULL; size_t len = 0;
    FILESYSTEM_loadAssetToMemory(filename, &mem, &len);
    if (mem == NULL) { vlog_error("Image file missing: %s", filename); return NULL; }
    unsigned w, h;
    unsigned char* px = vvv_png_decode(mem, len, &w, &h);
    free(mem);
    if (px == NULL) { vlog_error("Could not decode %s", filename); return NULL; }
    SDL_Surface* s = SDL_CreateSurfaceFrom((int)w, (int)h, SDL_PIXELFORMAT_ABGR8888, px, (int)w * 4);
    free(px);
    return s;
}

SDL_Surface* LoadImageSurface(const char* filename)
{
    SDL_Surface* raw = LoadRaw(filename);
    if (raw == NULL) return SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface* s = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(raw);
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
    return s;
}

static SDL_Texture* TextureFromRaw(const char* filename, SDL_Surface* raw, TextureLoadType type)
{
    if (raw == NULL)
        return SDL_CreateTexture(vvv_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    SDL_Surface* s = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888); /* work on a copy */
    unsigned char* p = (unsigned char*)s->pixels;
    for (int i = 0; i < s->w * s->h; i++, p += 4)
    {
        if (type == TEX_WHITE) { p[0] = p[1] = p[2] = 255; }
        else if (type == TEX_GRAYSCALE)
        {
            unsigned char r = (unsigned char)(p[0] * 299 / 1000), g = (unsigned char)(p[1] * 587 / 1000), b = (unsigned char)(p[2] * 114 / 1000); /* integer form of *0.299 etc */
            unsigned char gray = (unsigned char)(r + g + b); /* original adds 0.5 and floors the integer sum: no-op */
            p[0] = p[1] = p[2] = gray;
        }
    }
    SDL_Texture* t = SDL_CreateTextureFromSurface(vvv_renderer, s);
    SDL_DestroySurface(s);
    const char* base = strrchr(filename, '/');
    char nm[24];
    snprintf(nm, sizeof nm, "%s%s", base ? base + 1 : filename, type == TEX_WHITE ? "/w" : type == TEX_GRAYSCALE ? "/g" : "");
    char* dot = strstr(nm, ".png"); if (dot) memmove(dot, dot + 4, strlen(dot + 4) + 1);
    vvv_name_texture(t, nm);
    return t;
}

SDL_Texture* LoadImage(const char* filename, TextureLoadType type)
{
    SDL_Surface* raw = LoadRaw(filename);
    SDL_Texture* t = TextureFromRaw(filename, raw, type);
    SDL_DestroySurface(raw);
    return t;
}

bool SaveImage(const SDL_Surface*, const char*) { return false; }
bool SaveScreenshot(void) { return false; }

void GraphicsResources::init_translations(void) { im_sprites_translated = NULL; im_flipsprites_translated = NULL; }

static void variants(const char* f, SDL_Texture** a, SDL_Texture** b, SDL_Texture** c)
{
    SDL_Surface* raw = LoadRaw(f);
    if (a) *a = TextureFromRaw(f, raw, TEX_COLOR);
    if (c) *c = TextureFromRaw(f, raw, TEX_GRAYSCALE);
    if (b) *b = TextureFromRaw(f, raw, TEX_WHITE);
    SDL_DestroySurface(raw);
}

void GraphicsResources::init(void)
{
    variants("graphics/tiles.png", &im_tiles, &im_tiles_white, &im_tiles_tint);
    variants("graphics/tiles2.png", &im_tiles2, NULL, &im_tiles2_tint);
    variants("graphics/entcolours.png", &im_entcolours, NULL, &im_entcolours_tint);
    {
        SDL_Surface* raw = LoadRaw("graphics/sprites.png");
        im_sprites_surf = raw ? SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888) : SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
        im_sprites = TextureFromRaw("graphics/sprites.png", raw, TEX_WHITE);
        SDL_DestroySurface(raw);
        raw = LoadRaw("graphics/flipsprites.png");
        im_flipsprites_surf = raw ? SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888) : SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
        im_flipsprites = TextureFromRaw("graphics/flipsprites.png", raw, TEX_WHITE);
        SDL_DestroySurface(raw);
    }
    im_tiles3 = LoadImage("graphics/tiles3.png", TEX_COLOR);
    im_teleporter = LoadImage("graphics/teleporter.png", TEX_WHITE);
    im_image0 = LoadImage("graphics/levelcomplete.png", TEX_COLOR);
    im_image1 = LoadImage("graphics/minimap.png", TEX_COLOR);
    im_image2 = LoadImage("graphics/covered.png", TEX_COLOR);
    im_image3 = LoadImage("graphics/elephant.png", TEX_WHITE);
    im_image4 = LoadImage("graphics/gamecomplete.png", TEX_COLOR);
    im_image5 = LoadImage("graphics/fliplevelcomplete.png", TEX_COLOR);
    im_image6 = LoadImage("graphics/flipgamecomplete.png", TEX_COLOR);
    im_image7 = LoadImage("graphics/site.png", TEX_WHITE);
    im_image8 = LoadImage("graphics/site2.png", TEX_WHITE);
    im_image9 = LoadImage("graphics/site3.png", TEX_WHITE);
    im_image10 = LoadImage("graphics/ending.png", TEX_COLOR);
    im_image11 = LoadImage("graphics/site4.png", TEX_WHITE);
    im_sprites_translated = NULL;
    im_flipsprites_translated = NULL;
    im_image12 = SDL_CreateTexture(vvv_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 240, 180);
    vvv_name_texture(im_image12, "minimap-target");
    SDL_zeroa(graphics.customminimaps);
}

void GraphicsResources::destroy(void) {}
