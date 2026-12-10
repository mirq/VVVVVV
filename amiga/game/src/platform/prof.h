/* Sampling profiler, see prof.c. All calls are no-ops unless built with VVV_PROFILE. */
#ifndef VVV_PROF_H
#define VVV_PROF_H

#ifdef VVV_PROFILE
void profStart(void);
void profReset(void);
void profWrite(void);
void profStop(void);
unsigned long profSamples(void); /* in our code; ~0 if not active */
unsigned long profOutside(void); /* samples outside our code (OS, ROM) */
/* Top `n` code offsets (bucket start, ELF address) by sample count since the last reset. */
unsigned profTop(unsigned n, unsigned long *addr, unsigned short *count);
#else
static inline void profStart(void) {}
static inline void profReset(void) {}
static inline void profWrite(void) {}
static inline void profStop(void) {}
static inline unsigned long profSamples(void) { return 0; }
static inline unsigned long profOutside(void) { return 0; }
static inline unsigned profTop(unsigned n, unsigned long *a, unsigned short *c) { (void)n; (void)a; (void)c; return 0; }
#endif

#endif
