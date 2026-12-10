#ifndef XOSHIRO_H
#define XOSHIRO_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>

void xoshiro_seed(uint32_t s);

uint32_t xoshiro_next(void);

#ifdef VVV_PORT
/* no float: 16 random bits; C++ callers get xoshiro_rand() as a vfloat in [0,1) */
unsigned int xoshiro_rand16(void);
#else
float xoshiro_rand(void);
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif

#if defined(VVV_PORT) && defined(__cplusplus)
#include "VFloat.h"
static inline vfloat xoshiro_rand(void) { return vf_frac16(xoshiro_rand16()); }
#endif

#endif /* XOSHIRO_H */
