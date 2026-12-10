/* Platform memory for vvv_alloc.c on the Amiga: chunks and large blocks from exec.
 * MEMF_ANY: other RAM first, then chip. Called from global constructors too; amiga_libc.c sets
 * SysBase early for that. The m68k profiler bench supplies its own version. */
#include <proto/exec.h>
#include <exec/memory.h>

void *vvvSysAlloc(unsigned long size) {
	return AllocMem(size, MEMF_ANY);
}

void vvvSysFree(void *p, unsigned long size) {
	FreeMem(p, size);
}
