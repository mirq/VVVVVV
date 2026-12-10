/* VERTB interrupt server wrapper for the sampling profiler (prof.c).
 * exec (KS 1.3) stops calling the rest of the VERTB server chain unless the Z flag is set on
 * return, and GCC gives no guarantee about flags at rts, so the C body is called from here and
 * the wrapper ends with moveq #0,d0. Compiled without LTO (see CMakeLists.txt): LTO cannot see
 * into top-level asm. Only built into profiling builds. */
#ifdef VVV_PROFILE
__asm__(
	"	.text\n"
	"	.even\n"
	"	.globl profServer\n"
	"profServer:\n"
	"	movem.l %d2-%d7/%a2-%a4,-(%sp)\n"
	"	jsr profServerC\n"
	"	movem.l (%sp)+,%d2-%d7/%a2-%a4\n"
	"	moveq #0,%d0\n"
	"	rts\n");
#endif
