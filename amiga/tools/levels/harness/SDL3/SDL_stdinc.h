#include <string.h>
#define SDL_memset memset
#define SDL_memcpy memcpy
#ifndef SDL_arraysize
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#endif
