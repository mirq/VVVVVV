/* Extra libc declarations the compat layer needs on the Amiga build, where
 * ACE's mini_std headers are minimal. On other targets the real headers are
 * used. The Amiga platform layer provides these functions (malloc family on
 * top of AllocVec/exec, the rest from a small libc or hand-written). */
#ifndef VVV_LIBC_H
#define VVV_LIBC_H
#if defined(__m68k__)
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* mini_std headers have no extern "C": include them inside one */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
long strtol(const char *s, char **end, int base);
char *strdup(const char *s);
int rand(void);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
int strncmp(const char *a, const char *b, size_t n);
#ifdef __cplusplus
}
#endif
#endif
#endif
