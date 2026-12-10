#ifndef UTILITYCLASS_H
#define UTILITYCLASS_H
#define INBOUNDS_VEC(index, vector) ((int) (index) >= 0 && (int) (index) < (int) (vector).size())
#ifndef SDL_arraysize
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define POS_MOD(a, b) (((a) % (b) + (b)) % (b))
#endif
