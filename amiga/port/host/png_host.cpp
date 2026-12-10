/* lodepng wrapper (compiled with normal libstdc++, separate from the game code). */
#include "lodepng.h"
#include <stdlib.h>
extern "C" {
unsigned char* vvv_png_decode(const unsigned char* in, size_t len, unsigned* w, unsigned* h)
{
    unsigned char* out = NULL;
    if (lodepng_decode32(&out, w, h, in, len) != 0) return NULL;
    return out;
}
int vvv_png_write(const char* path, const unsigned char* rgba, unsigned w, unsigned h)
{
    return lodepng_encode32_file(path, rgba, w, h) == 0;
}
}
