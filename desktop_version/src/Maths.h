#ifndef MATHGAME_H
#define MATHGAME_H

#include <stdlib.h>
#include "VFloat.h"

//// This header holds Maths functions that emulate the functionality of flash's


//random
//Returns 0..1
#ifdef VVV_PORT
/* Integer-based replacement: 16-bit random fraction (xorshift32, deterministic
 * on every platform), 0 <= r < 1. */
extern unsigned int vvv_rng_state;
static inline unsigned int vvv_rand16(void)
{
    unsigned int x = vvv_rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    vvv_rng_state = x;
    return (x >> 8) & 0xFFFF;
}
static inline vfloat fRandom(void)
{
    return vf_frac16(vvv_rand16());
}
#else
float inline fRandom(void)
{
    return ( float(rand()) / float(RAND_MAX)) ;
}
#endif

#endif /* MATHGAME_H */
