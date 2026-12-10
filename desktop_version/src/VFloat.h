#ifndef VFLOAT_SRC_H
#define VFLOAT_SRC_H
/* Gameplay "float": plain float on desktop; vfloat (fixed point or float,
 * see amiga/port/compat/vfloat.h) in the Amiga port. */
#ifdef VVV_PORT
#include "vfloat.h"
#else
typedef float vfloat;
static inline vfloat vf_frac16(unsigned r) { return (vfloat) r / 65536.0f; }
#endif
#endif
