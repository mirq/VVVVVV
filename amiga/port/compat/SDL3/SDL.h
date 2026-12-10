/* SDL3 shim. The rendering part (SDL_Render*, SDL_Texture, SDL_Surface calls)
 * is the BACKEND INTERFACE: the host implements it as stubs / a small 8-bit
 * framebuffer (amiga/port/host/sdl_backend.cpp); the Amiga build implements it
 * on top of ACE. All declarations are plain C. */
#ifndef SDL_H
#define SDL_H

#include "SDL_stdinc.h"
#include "SDL_timer.h"

typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
typedef struct SDL_FRect { vfloat x, y, w, h; } SDL_FRect;
typedef struct SDL_Point { int x, y; } SDL_Point;
typedef struct SDL_FPoint { vfloat x, y; } SDL_FPoint;
typedef struct SDL_Color { Uint8 r, g, b, a; } SDL_Color;

#define SDL_PLATFORM_ANDROID 0

typedef Uint32 SDL_Keycode;
typedef Uint32 SDL_JoystickID;
typedef Uint32 SDL_PropertiesID;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Gamepad SDL_Gamepad;
typedef struct SDL_IOStream SDL_IOStream;

typedef enum { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND, SDL_BLENDMODE_ADD, SDL_BLENDMODE_MOD } SDL_BlendMode;
typedef enum { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR } SDL_ScaleMode;
typedef enum { SDL_FLIP_NONE = 0, SDL_FLIP_HORIZONTAL = 1, SDL_FLIP_VERTICAL = 2 } SDL_FlipMode;
typedef enum {
    SDL_PIXELFORMAT_UNKNOWN, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888,
    SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_RGB24
} SDL_PixelFormat;
typedef enum { SDL_TEXTUREACCESS_STATIC, SDL_TEXTUREACCESS_STREAMING, SDL_TEXTUREACCESS_TARGET } SDL_TextureAccess;

typedef enum {
    SDL_GAMEPAD_BUTTON_INVALID = -1,
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
    SDL_GAMEPAD_BUTTON_COUNT
} SDL_GamepadButton;

typedef struct SDL_Surface {
    Uint32 flags;
    SDL_PixelFormat format;
    int w, h, pitch;
    void *pixels;
} SDL_Surface;

#define SDL_PROP_TEXTURE_FORMAT_NUMBER "SDL.texture.format"
#define SDL_PROP_TEXTURE_ACCESS_NUMBER "SDL.texture.access"
#define SDL_PROP_TEXTURE_WIDTH_NUMBER "SDL.texture.width"
#define SDL_PROP_TEXTURE_HEIGHT_NUMBER "SDL.texture.height"

#ifdef __cplusplus
extern "C" {
#endif

const char *SDL_GetError(void);
bool SDL_GetHintBoolean(const char *name, bool def);
char *SDL_GetClipboardText(void);
void SDL_MinimizeWindow(SDL_Window *w);

/* surfaces */
SDL_Surface *SDL_CreateSurface(int w, int h, SDL_PixelFormat f);
SDL_Surface *SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat f, void *pixels, int pitch);
SDL_Surface *SDL_ConvertSurface(SDL_Surface *s, SDL_PixelFormat f);
void SDL_DestroySurface(SDL_Surface *s);
bool SDL_LockSurface(SDL_Surface *s);
void SDL_UnlockSurface(SDL_Surface *s);
bool SDL_BlitSurface(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr);
bool SDL_BlitSurfaceScaled(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr, SDL_ScaleMode m);
bool SDL_SetSurfaceBlendMode(SDL_Surface *s, SDL_BlendMode m);
bool SDL_GetSurfaceBlendMode(SDL_Surface *s, SDL_BlendMode *m);
bool SDL_ReadSurfacePixel(SDL_Surface *s, int x, int y, Uint8 *r, Uint8 *g, Uint8 *b, Uint8 *a);
bool SDL_WriteSurfacePixel(SDL_Surface *s, int x, int y, Uint8 r, Uint8 g, Uint8 b, Uint8 a);

/* textures / renderer */
extern SDL_Renderer *vvv_renderer; /* the single renderer */
SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, SDL_PixelFormat f, SDL_TextureAccess a, int w, int h);
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s);
void SDL_DestroyTexture(SDL_Texture *t);
bool SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *r, const void *pixels, int pitch);
SDL_PropertiesID SDL_GetTextureProperties(SDL_Texture *t);
Sint64 SDL_GetNumberProperty(SDL_PropertiesID p, const char *name, Sint64 def);
bool SDL_SetTextureScaleMode(SDL_Texture *t, SDL_ScaleMode m);
bool SDL_SetTextureBlendMode(SDL_Texture *t, SDL_BlendMode m);
bool SDL_SetTextureColorMod(SDL_Texture *t, Uint8 r, Uint8 g, Uint8 b);
bool SDL_SetTextureAlphaMod(SDL_Texture *t, Uint8 a);
bool SDL_GetTextureColorMod(SDL_Texture *t, Uint8 *r, Uint8 *g, Uint8 *b);
bool SDL_GetTextureAlphaMod(SDL_Texture *t, Uint8 *a);
SDL_Texture *SDL_GetRenderTarget(SDL_Renderer *r);
bool SDL_SetRenderTarget(SDL_Renderer *r, SDL_Texture *t);
bool SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 R, Uint8 G, Uint8 B, Uint8 A);
bool SDL_SetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode m);
bool SDL_RenderClear(SDL_Renderer *r);
bool SDL_RenderFillRect(SDL_Renderer *r, const SDL_FRect *rect);
bool SDL_RenderRect(SDL_Renderer *r, const SDL_FRect *rect);
bool SDL_RenderLine(SDL_Renderer *r, vfloat x1, vfloat y1, vfloat x2, vfloat y2);
bool SDL_RenderPoints(SDL_Renderer *r, const SDL_FPoint *pts, int n);
bool SDL_RenderTexture(SDL_Renderer *r, SDL_Texture *t, const SDL_FRect *src, const SDL_FRect *dst);
bool SDL_RenderTextureRotated(SDL_Renderer *r, SDL_Texture *t, const SDL_FRect *src, const SDL_FRect *dst,
                              vfloat angle, const SDL_FPoint *center, SDL_FlipMode flip);
SDL_Surface *SDL_RenderReadPixels(SDL_Renderer *r, const SDL_Rect *rect);
#ifdef __cplusplus
}

static inline bool SDL_PointInRect(const SDL_Point *p, const SDL_Rect *r)
{
    return p->x >= r->x && p->x < r->x + r->w && p->y >= r->y && p->y < r->y + r->h;
}
static inline bool SDL_HasRectIntersection(const SDL_Rect *a, const SDL_Rect *b)
{
    return !(a->w <= 0 || a->h <= 0 || b->w <= 0 || b->h <= 0 ||
             a->x >= b->x + b->w || b->x >= a->x + a->w ||
             a->y >= b->y + b->h || b->y >= a->y + a->h);
}
static inline void SDL_RectToFRect(const SDL_Rect *r, SDL_FRect *f)
{
    f->x = r->x; f->y = r->y; f->w = r->w; f->h = r->h;
}
#endif

#endif
