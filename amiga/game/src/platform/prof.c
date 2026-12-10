/* Sampling profiler (build with -DVVV_PROFILE=ON).
 *
 * A vertical-blank interrupt server looks up the exception frame of the interrupted code on
 * the supervisor stack and counts its program counter in 16-byte buckets of our code segment.
 * profWrite() saves the histogram as "profile.bin":
 *     char magic[4] "V6PF"; u32 code size; u32 bucket shift; u32 bucket count;
 *     u32 samples; u32 outside (samples not in our code: OS, ROM, waiting);
 *     u16 counts[bucket count]
 * all big-endian. amiga/tools/prof_report.py maps buckets to functions with the .elf
 * (.text starts at address 0, so a bucket offset is an ELF address).
 */
#include "prof.h"
#ifdef VVV_PROFILE
#include <exec/interrupts.h>
#include <hardware/intbits.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <ace/managers/memory.h>
#include <ace/utils/disk_file.h>
#include <ace/utils/file.h>

#define BUCKET_SHIFT 4

static struct Interrupt s_int;
static UWORD *s_counts;
static ULONG s_codeStart, s_codeSize, s_buckets, s_samples, s_outside;
static UBYTE s_active;

/* Called by exec with a1 = is_Data. Scans a few longs up the stack for the first value that
 * points into our code: exec's dispatcher saves registers and a return address before the
 * 68000 exception frame (SR, PC), so the first in-range long above our own frame is the PC
 * of the interrupted instruction in nearly every case. */
__attribute__((used, noinline, externally_visible)) void profServerC(void) {
	ULONG *sp;
	__asm__ volatile("move.l %%sp,%0" : "=r"(sp));
	for(UWORD i = 0; i < 40; ++i) {
		ULONG v = sp[i];
		/* SR word before the PC: trace bits and the unused bits 5-7 clear. */
		if(v - s_codeStart < s_codeSize && (v & 1) == 0) {
			UWORD sr = ((UWORD *)&sp[i])[-1];
			if((sr & 0xC0E0) == 0) {
				ULONG b = (v - s_codeStart) >> BUCKET_SHIFT;
				if(s_counts[b] != 0xFFFF) {
					++s_counts[b];
				}
				++s_samples;
				return;
			}
		}
	}
	++s_outside;
}

/* Assembly wrapper in prof_isr.c (sets the Z flag exec needs on return). */
void profServer(void);

void profStart(void) {
	struct Process *proc = (struct Process *)FindTask(0);
	struct CommandLineInterface *cli = (struct CommandLineInterface *)BADDR(proc->pr_CLI);
	BPTR seg;
	ULONG *pSeg;
	if(s_active || !cli) {
		return;
	}
	seg = cli->cli_Module;
	if(!seg) {
		return;
	}
	pSeg = (ULONG *)BADDR(seg);
	/* Segment: size (long before the BPTR target), next BPTR, then the code. */
	s_codeSize = pSeg[-1] - 8;
	s_codeStart = (ULONG)(pSeg + 1);
	s_buckets = (s_codeSize >> BUCKET_SHIFT) + 1;
	s_counts = memAllocFastClear(s_buckets * 2);
	if(!s_counts) {
		return;
	}
	s_int.is_Node.ln_Type = NT_INTERRUPT;
	s_int.is_Node.ln_Pri = 127;
	s_int.is_Node.ln_Name = (char *)"vvvprof";
	s_int.is_Data = 0;
	s_int.is_Code = (void (*)(void))profServer;
	AddIntServer(INTB_VERTB, &s_int);
	s_active = 1;
}

static void put32(UBYTE *p, ULONG v) {
	p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

void profWrite(void) {
	UBYTE header[24];
	tFile *file;
	if(!s_active) {
		return;
	}
	file = diskFileOpen("profile.bin", DISK_FILE_MODE_WRITE, 1);
	if(!file) {
		return;
	}
	header[0] = 'V'; header[1] = '6'; header[2] = 'P'; header[3] = 'F';
	put32(header + 4, s_codeSize);
	put32(header + 8, BUCKET_SHIFT);
	put32(header + 12, s_buckets);
	put32(header + 16, s_samples);
	put32(header + 20, s_outside);
	fileWriteBytes(file, header, sizeof(header));
	/* counts are native big-endian UWORDs on the Amiga; small chunks, because large single
	 * writes to a host-directory volume have crashed FS-UAE */
	for(ULONG done = 0; done < s_buckets * 2;) {
		ULONG n = s_buckets * 2 - done;
		if(n > 512) {
			n = 512;
		}
		fileWriteBytes(file, (UBYTE *)s_counts + done, n);
		done += n;
	}
	fileClose(file);
}

void profReset(void) {
	if(s_active) {
		for(ULONG i = 0; i < s_buckets; ++i) {
			s_counts[i] = 0;
		}
		s_samples = s_outside = 0;
	}
}

unsigned profTop(unsigned n, unsigned long *addr, unsigned short *count) {
	unsigned found = 0;
	if(!s_active) {
		return 0;
	}
	for(unsigned k = 0; k < n; ++k) {
		count[k] = 0;
	}
	for(ULONG b = 0; b < s_buckets; ++b) {
		UWORD c = s_counts[b];
		if(!c || (found == n && c <= count[n - 1])) {
			continue;
		}
		unsigned pos = found < n ? found++ : n - 1;
		while(pos > 0 && count[pos - 1] < c) {
			count[pos] = count[pos - 1];
			addr[pos] = addr[pos - 1];
			--pos;
		}
		count[pos] = c;
		addr[pos] = b << BUCKET_SHIFT;
	}
	return found;
}

unsigned long profSamples(void) {
	return s_active ? s_samples : 0xFFFFFFFFUL;
}

unsigned long profOutside(void) {
	return s_outside;
}

void profStop(void) {
	if(s_active) {
		RemIntServer(INTB_VERTB, &s_int);
		memFree(s_counts, s_buckets * 2);
		s_active = 0;
	}
}
#endif
