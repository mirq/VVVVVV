/* malloc/free/calloc/realloc for the port: size-class free lists over large chunks.
 *
 * The original C++ code allocates and frees many small blocks per tick (std::string,
 * std::vector). exec AllocMem walks the system free list on every call and is far too slow
 * for that on a 68000, so small blocks (<= VVV_ALLOC_SMALL_MAX bytes) come from per-class
 * free lists filled from 16 KB chunks; larger blocks go to the platform allocator directly.
 *
 * Every block has a 4-byte header: the class index (small) or the total size | 1 (large).
 * Payloads are 4-byte aligned (68000 needs 2; std containers are happier with 4).
 *
 * The platform provides vvvSysAlloc/vvvSysFree (amiga_sys.c: AllocMem/FreeMem; the m68k
 * profiler bench: a static arena). They may be called from global constructors.
 */
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

void *vvvSysAlloc(unsigned long size);
void vvvSysFree(void *p, unsigned long size);

#define VVV_ALLOC_GRAIN 8UL
#define VVV_ALLOC_SMALL_MAX 512UL
#define VVV_ALLOC_CLASSES (VVV_ALLOC_SMALL_MAX / VVV_ALLOC_GRAIN)
#define VVV_ALLOC_CHUNK 16384UL

typedef struct FreeBlock {
	struct FreeBlock *next;
} FreeBlock;

static FreeBlock *s_free[VVV_ALLOC_CLASSES + 1];
static unsigned char *s_chunkPos, *s_chunkEnd;
unsigned long g_mallocCount, g_freeCount;

/* class c holds blocks of c * GRAIN bytes including the 4-byte header */
static unsigned long classOf(unsigned long n) {
	return (n + 4 + VVV_ALLOC_GRAIN - 1) / VVV_ALLOC_GRAIN;
}

static void *carve(unsigned long bytes) {
	if((unsigned long)(s_chunkEnd - s_chunkPos) < bytes) {
		/* The tail of the old chunk is simply abandoned (at most 511 bytes). */
		unsigned char *chunk = (unsigned char *)vvvSysAlloc(VVV_ALLOC_CHUNK);
		if(!chunk) {
			return 0;
		}
		s_chunkPos = chunk;
		s_chunkEnd = chunk + VVV_ALLOC_CHUNK;
	}
	void *p = s_chunkPos;
	s_chunkPos += bytes;
	return p;
}

void *malloc(size_t n) {
	++g_mallocCount;
	unsigned long c = classOf((unsigned long)n);
	if(c <= VVV_ALLOC_CLASSES) {
		unsigned long *h = (unsigned long *)s_free[c];
		if(h) {
			s_free[c] = ((FreeBlock *)h)->next;
		}
		else {
			h = (unsigned long *)carve(c * VVV_ALLOC_GRAIN);
			if(!h) {
				return 0;
			}
		}
		h[0] = c << 1;
		return h + 1;
	}
	unsigned long total = ((unsigned long)n + 4 + 3) & ~3UL;
	unsigned long *h = (unsigned long *)vvvSysAlloc(total);
	if(!h) {
		return 0;
	}
	h[0] = total | 1;
	return h + 1;
}

void free(void *p) {
	if(!p) {
		return;
	}
	++g_freeCount;
	unsigned long *h = (unsigned long *)p - 1;
	unsigned long tag = h[0];
	if(tag & 1) {
		vvvSysFree(h, tag & ~1UL);
		return;
	}
	unsigned long c = tag >> 1;
	((FreeBlock *)h)->next = s_free[c];
	s_free[c] = (FreeBlock *)h;
}

void *calloc(size_t n, size_t sz) {
	size_t bytes = n * sz;
	void *p = malloc(bytes);
	if(p) {
		memset(p, 0, bytes);
	}
	return p;
}

static unsigned long usable(void *p) {
	unsigned long tag = ((unsigned long *)p)[-1];
	return (tag & 1) ? (tag & ~1UL) - 4 : (tag >> 1) * VVV_ALLOC_GRAIN - 4;
}

void *realloc(void *p, size_t n) {
	if(!p) {
		return malloc(n);
	}
	unsigned long old = usable(p);
	if(n <= old) {
		return p;
	}
	void *q = malloc(n);
	if(q) {
		memcpy(q, p, old);
		free(p);
	}
	return q;
}
