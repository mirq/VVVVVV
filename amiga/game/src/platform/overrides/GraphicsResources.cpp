/* Amiga GraphicsResources: no PNGs. Every image is an opaque texture HANDLE with the size of
 * the original PNG (the game computes tile grids from texture sizes) and a name; the
 * renderer (sdl_amiga.cpp) maps the name to the baked data in data/*.bin. */
#include "GraphicsResources.h"
#include "Graphics.h"
#include "Screen.h"
#include <string.h>
#include <stdio.h>

extern "C" void vvv_name_texture(SDL_Texture* t, const char* name);

struct ImgInfo { const char* file; int w, h; };
static const ImgInfo s_images[] = {
    {"graphics/tiles.png", 320, 240},        {"graphics/tiles2.png", 320, 240},
    {"graphics/tiles3.png", 240, 240},       {"graphics/entcolours.png", 96, 480},
    {"graphics/sprites.png", 384, 512},      {"graphics/flipsprites.png", 384, 512},
    {"graphics/teleporter.png", 960, 96},    {"graphics/levelcomplete.png", 320, 48},
    {"graphics/minimap.png", 240, 180},      {"graphics/covered.png", 12, 9},
    {"graphics/elephant.png", 464, 320},     {"graphics/gamecomplete.png", 320, 48},
    {"graphics/fliplevelcomplete.png", 320, 48}, {"graphics/flipgamecomplete.png", 320, 48},
    {"graphics/site.png", 121, 5},           {"graphics/site2.png", 64, 5},
    {"graphics/site3.png", 81, 5},           {"graphics/ending.png", 320, 240},
    {"graphics/site4.png", 121, 5},          {"graphics/font.png", 128, 128},
};

static SDL_Texture* make(const char* filename, TextureLoadType type)
{
    int w = 1, h = 1;
    for (unsigned i = 0; i < sizeof(s_images) / sizeof(s_images[0]); i++)
        if (!strcmp(s_images[i].file, filename)) { w = s_images[i].w; h = s_images[i].h; }
    SDL_Texture* t = SDL_CreateTexture(vvv_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    const char* base = strrchr(filename, '/');
    char nm[24];
    snprintf(nm, sizeof nm, "%s%s", base ? base + 1 : filename, type == TEX_WHITE ? "/w" : type == TEX_GRAYSCALE ? "/g" : "");
    char* dot = strstr(nm, ".png"); if (dot) memmove(dot, dot + 4, strlen(dot + 4) + 1);
    vvv_name_texture(t, nm);
    return t;
}

SDL_Surface* LoadImageSurface(const char*) { return SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_ARGB8888); }
SDL_Texture* LoadImage(const char* filename, TextureLoadType type) { return make(filename, type); }
bool SaveImage(const SDL_Surface*, const char*) { return false; }
bool SaveScreenshot(void) { return false; }

void GraphicsResources::init_translations(void) { im_sprites_translated = NULL; im_flipsprites_translated = NULL; }

static void variants(const char* f, SDL_Texture** a, SDL_Texture** b, SDL_Texture** c)
{
    if (a) *a = make(f, TEX_COLOR);
    if (c) *c = make(f, TEX_GRAYSCALE);
    if (b) *b = make(f, TEX_WHITE);
}

void GraphicsResources::init(void)
{
    variants("graphics/tiles.png", &im_tiles, &im_tiles_white, &im_tiles_tint);
    variants("graphics/tiles2.png", &im_tiles2, NULL, &im_tiles2_tint);
    variants("graphics/entcolours.png", &im_entcolours, NULL, &im_entcolours_tint);
    im_sprites = make("graphics/sprites.png", TEX_WHITE);
    im_flipsprites = make("graphics/flipsprites.png", TEX_WHITE);
    im_sprites_surf = SDL_CreateSurface(384, 512, SDL_PIXELFORMAT_ARGB8888);
    im_flipsprites_surf = SDL_CreateSurface(384, 512, SDL_PIXELFORMAT_ARGB8888);
    im_tiles3 = make("graphics/tiles3.png", TEX_COLOR);
    im_teleporter = make("graphics/teleporter.png", TEX_WHITE);
    im_image0 = make("graphics/levelcomplete.png", TEX_COLOR);
    im_image1 = make("graphics/minimap.png", TEX_COLOR);
    im_image2 = make("graphics/covered.png", TEX_COLOR);
    im_image3 = make("graphics/elephant.png", TEX_WHITE);
    im_image4 = make("graphics/gamecomplete.png", TEX_COLOR);
    im_image5 = make("graphics/fliplevelcomplete.png", TEX_COLOR);
    im_image6 = make("graphics/flipgamecomplete.png", TEX_COLOR);
    im_image7 = make("graphics/site.png", TEX_WHITE);
    im_image8 = make("graphics/site2.png", TEX_WHITE);
    im_image9 = make("graphics/site3.png", TEX_WHITE);
    im_image10 = make("graphics/ending.png", TEX_COLOR);
    im_image11 = make("graphics/site4.png", TEX_WHITE);
    im_sprites_translated = NULL;
    im_flipsprites_translated = NULL;
    im_image12 = SDL_CreateTexture(vvv_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 240, 180);
    vvv_name_texture(im_image12, "minimap-target");
    SDL_zeroa(graphics.customminimaps);
}

void GraphicsResources::destroy(void) {}
