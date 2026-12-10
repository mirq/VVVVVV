/* libc pieces the original game code needs on top of ACE's mini_std and Bartman's
 * gcc support (which provide memcpy/memset/memmove/strlen, str*cmp/cpy/chr, memcmp, snprintf,
 * exit, qsort, __mulsi3/__divsi3/__modsi3/__udivsi3/__umodsi3 and run .init_array before main).
 *
 * malloc/free are in vvv_alloc.c (size-class free lists); amiga_sys.c supplies its chunks via
 * exec AllocMem. That must work from global constructors, i.e. BEFORE ACE's systemCreate has set SysBase, so
 * a priority-101 constructor sets SysBase first. ACE's memAlloc is deliberately not used:
 * the game's heap churn (std::string/vector) would flood its debug book-keeping. */
#include <proto/exec.h>
#include <exec/memory.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

extern struct ExecBase *SysBase;

/* vvv_alloc.c (ACE mini_std has no malloc declarations) */
void *malloc(size_t n);
void free(void *p);

__attribute__((constructor(101))) static void vvvEarlySysBase(void) {
	if(!SysBase) {
		SysBase = *((struct ExecBase **)4UL);
	}
}

char *strdup(const char *s) {
	size_t n = strlen(s) + 1;
	char *d = (char *)malloc(n);
	if(d) {
		memcpy(d, s, n);
	}
	return d;
}

int strncmp(const char *a, const char *b, size_t n) {
	while(n--) {
		unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
		if(ca != cb) {
			return ca - cb;
		}
		if(!ca) {
			break;
		}
	}
	return 0;
}

char *strstr(const char *h, const char *n) {
	size_t nl = strlen(n);
	if(!nl) {
		return (char *)h;
	}
	for(; *h; ++h) {
		if(*h == *n && !strncmp(h, n, nl)) {
			return (char *)h;
		}
	}
	return 0;
}

long strtol(const char *s, char **end, int base) {
	long v = 0;
	int neg = 0;
	while(*s == ' ' || *s == '\t' || *s == '\n') {
		++s;
	}
	if(*s == '-') {
		neg = 1;
		++s;
	}
	else if(*s == '+') {
		++s;
	}
	if((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		s += 2;
		base = 16;
	}
	else if(base == 0) {
		base = (s[0] == '0') ? 8 : 10;
	}
	for(;; ++s) {
		int d;
		if(*s >= '0' && *s <= '9') {
			d = *s - '0';
		}
		else if(*s >= 'a' && *s <= 'z') {
			d = *s - 'a' + 10;
		}
		else if(*s >= 'A' && *s <= 'Z') {
			d = *s - 'A' + 10;
		}
		else {
			break;
		}
		if(d >= base) {
			break;
		}
		v = v * base + d;
	}
	if(end) {
		*end = (char *)s;
	}
	return neg ? -v : v;
}

static unsigned long s_rand = 12345;
void srand(unsigned seed) { s_rand = seed; }
int rand(void) {
	s_rand = s_rand * 1103515245UL + 12345UL;
	return (int)((s_rand >> 16) & 0x7FFF);
}

/* Global destructors are never run (the process exits through ACE). */
int atexit(void (*fn)(void)) { (void)fn; return 0; }
int __cxa_atexit(void (*fn)(void *), void *arg, void *dso) { (void)fn; (void)arg; (void)dso; return 0; }
void *__dso_handle = 0;
void abort(void) { exit(20); }
