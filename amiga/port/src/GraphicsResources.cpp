/* Port replacement for GraphicsResources.cpp: images are placeholders whose
 * size comes from the PNG header (big-endian IHDR, read byte by byte). The
 * real pixels are the Phase 1 asset pipeline's job. */
#include "GraphicsResources.h"
#include "FileSystemUtils.h"
#include "Graphics.h"
#include "Screen.h"
#include "Vlogging.h"
#include <stdlib.h>

static bool png_size(const char* name, int* w, int* h)
{
    unsigned char* mem = NULL; size_t len = 0;
    FILESYSTEM_loadAssetToMemory(name, &mem, &len);
    if (mem == NULL || len < 24) { free(mem); return false; }
    *w = (mem[16] << 24) | (mem[17] << 16) | (mem[18] << 8) | mem[19];
    *h = (mem[20] << 24) | (mem[21] << 16) | (mem[22] << 8) | mem[23];
    free(mem);
    return true;
}

SDL_Surface* LoadImageSurface(const char* filename)
{
    int w = 1, h = 1;
    png_size(filename, &w, &h);
    return SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
}

SDL_Texture* LoadImage(const char* filename, TextureLoadType)
{
    int w = 1, h = 1;
    if (!png_size(filename, &w, &h)) vlog_warn("asset %s not found, using 1x1", filename);
    return SDL_CreateTexture(vvv_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
}

bool SaveImage(const SDL_Surface*, const char*) { return false; }
bool SaveScreenshot(void) { return false; }

void GraphicsResources::init_translations(void) { im_sprites_translated = NULL; im_flipsprites_translated = NULL; }

static void variants(const char* f, SDL_Texture** a, SDL_Texture** b, SDL_Texture** c)
{
    if (a) *a = LoadImage(f, TEX_COLOR);
    if (b) *b = LoadImage(f, TEX_WHITE);
    if (c) *c = LoadImage(f, TEX_GRAYSCALE);
}

void GraphicsResources::init(void)
{
    variants("graphics/tiles.png", &im_tiles, &im_tiles_white, &im_tiles_tint);
    variants("graphics/tiles2.png", &im_tiles2, NULL, &im_tiles2_tint);
    variants("graphics/entcolours.png", &im_entcolours, NULL, &im_entcolours_tint);
    im_sprites = LoadImage("graphics/sprites.png", TEX_COLOR);
    im_flipsprites = LoadImage("graphics/flipsprites.png", TEX_COLOR);
    im_sprites_surf = LoadImageSurface("graphics/sprites.png");
    im_flipsprites_surf = LoadImageSurface("graphics/flipsprites.png");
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
    SDL_zeroa(graphics.customminimaps);
}

void GraphicsResources::destroy(void) {}
