/* SDL3 shim: stdint types, string/memory helpers, min/max/clamp.
 * Only what the reused VVVVVV files use. Same header on host and Amiga. */
#ifndef SDL_STDINC_H
#define SDL_STDINC_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include "../vvv_libc.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include "../vvv_libc.h"
#ifdef __cplusplus
#include "../vfloat.h"
#endif

typedef uint8_t Uint8; typedef int8_t Sint8;
typedef uint16_t Uint16; typedef int16_t Sint16;
typedef uint32_t Uint32; typedef int32_t Sint32;
typedef uint64_t Uint64; typedef int64_t Sint64;

#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_INLINE inline
#define SDL_NORETURN __attribute__((noreturn))
#define SDL_HAS_BUILTIN(x) 1
#define SDL_PRINTF_VARARG_FUNC(n) __attribute__((format(printf, n, n+1)))
#define SDL_PRINTF_FORMAT_STRING
#define SDL_BYTEORDER 4321
#define SDL_BIG_ENDIAN 4321
#define SDL_LIL_ENDIAN 1234
#define SDL_FALSE false
#define SDL_TRUE true

#define SDL_memset memset
#define SDL_memcpy memcpy
#define SDL_memmove memmove
#define SDL_memcmp memcmp
#define SDL_strlen strlen
#define SDL_strcmp strcmp
#define SDL_strncmp strncmp
#define SDL_strdup strdup
#define SDL_malloc malloc
#define SDL_calloc calloc
#define SDL_realloc realloc
#define SDL_free free
#define SDL_strtol strtol
#define SDL_strchr strchr
#define SDL_strrchr strrchr
#define SDL_strstr strstr
#define SDL_isdigit(c) ((c) >= '0' && (c) <= '9')
#define SDL_isxdigit(c) (((c) >= '0' && (c) <= '9') || ((c) >= 'a' && (c) <= 'f') || ((c) >= 'A' && (c) <= 'F'))
#define SDL_tolower(c) ((c) >= 'A' && (c) <= 'Z' ? (c) + 32 : (c))
#define SDL_toupper(c) ((c) >= 'a' && (c) <= 'z' ? (c) - 32 : (c))
#define SDL_snprintf snprintf
#define SDL_vsnprintf vsnprintf
#define SDL_zero(x) memset(&(x), 0, sizeof(x))
#define SDL_zerop(x) memset((x), 0, sizeof(*(x)))
#define SDL_zeroa(x) memset((x), 0, sizeof((x)))
#ifdef __cplusplus
/* templates so int/vfloat mixes work (a bare ?: is ambiguous for them) */
template<class A, class B> static inline auto vvv_min(A a, B b) -> decltype(a + b) { typedef decltype(a + b) R; return (a < b) ? (R)a : (R)b; }
template<class A, class B> static inline auto vvv_max(A a, B b) -> decltype(a + b) { typedef decltype(a + b) R; return (a > b) ? (R)a : (R)b; }
template<class X, class A, class B> static inline auto vvv_clamp(X x, A a, B b) -> decltype(x + a + b)
{ typedef decltype(x + a + b) R; return (x < a) ? (R)a : ((x > b) ? (R)b : (R)x); }
#define SDL_min(a, b) vvv_min((a), (b))
#define SDL_max(a, b) vvv_max((a), (b))
#define SDL_clamp(x, a, b) vvv_clamp((x), (a), (b))
#else
#define SDL_min(a, b) (((a) < (b)) ? (a) : (b))
#define SDL_max(a, b) (((a) > (b)) ? (a) : (b))
#define SDL_clamp(x, a, b) (((x) < (a)) ? (a) : (((x) > (b)) ? (b) : (x)))
#endif

#ifndef SDL_assert
#ifdef NDEBUG
#define SDL_assert(x) ((void)0)
#else
#define SDL_assert(x) ((x) ? (void)0 : vvv_assert_fail(#x, __FILE__, __LINE__))
#endif
#endif
#define SDL_assert_always SDL_assert
#define SDL_COMPILE_TIME_ASSERT(n, x) static_assert(x, #n)

#ifdef __cplusplus
extern "C" {
#endif
void vvv_assert_fail(const char *expr, const char *file, int line);
size_t SDL_strlcpy(char *dst, const char *src, size_t maxlen);
size_t SDL_strlcat(char *dst, const char *src, size_t maxlen);
int SDL_strcasecmp(const char *a, const char *b);
#ifdef __cplusplus
}

static inline int SDL_abs(int a) { return a < 0 ? -a : a; }
static inline vfloat SDL_abs(vfloat a) { return vf_abs(a); }
static inline vfloat SDL_fabsf(vfloat a) { return vf_abs(a); }
static inline vfloat SDL_ceilf(vfloat a) { return vf_ceil(a); }
static inline vfloat SDL_floor(vfloat a) { return vf_floor(a); }
#endif

#endif
