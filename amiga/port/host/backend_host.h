/* Host-only extras of the pixel backend (not part of the SDL shim interface). */
#ifndef BACKEND_HOST_H
#define BACKEND_HOST_H
#include <stdio.h>
#include "SDL3/SDL.h"

extern "C" {
/* name a texture (shown in draw stats); called by GraphicsResources/main */
void vvv_name_texture(SDL_Texture* t, const char* name);
/* RGBA pixels of a texture, or the window if t==NULL (final composed frame) */
const unsigned char* vvv_texture_pixels(SDL_Texture* t, int* w, int* h);
/* draw statistics: collect between begin/end, append one text line per frame */
void vvv_stats_begin_frame(void);
void vvv_stats_end_frame(FILE* f, int frame, const char* tag);
/* PNG (host: lodepng) */
unsigned char* vvv_png_decode(const unsigned char* in, size_t len, unsigned* w, unsigned* h);
int vvv_png_write(const char* path, const unsigned char* rgba, unsigned w, unsigned h);
}
#endif
