/* operator new/delete on top of the platform malloc (see amiga_libc.c). */
#include <stddef.h>
extern "C" void *malloc(size_t);
extern "C" void free(void *);
extern "C" void abort(void);

void *operator new(size_t n) { void *p = malloc(n ? n : 1); if(!p) abort(); return p; }
void *operator new[](size_t n) { void *p = malloc(n ? n : 1); if(!p) abort(); return p; }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }
extern "C" void __cxa_pure_virtual(void) { abort(); }
