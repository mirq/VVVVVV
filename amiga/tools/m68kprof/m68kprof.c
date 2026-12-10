/* m68kprof: run a bare-metal 68000 ELF (the VVVVVV bench build) in Musashi and attribute
 * every executed cycle to its program counter.
 *
 * usage: m68kprof <bench.elf> (entry: _start) [--root DIR] [--out prof.bin] [--quiet]
 *        [--callers HEXADDR,...]  also writes prof.bin.callers: fn ret count
 *
 * Memory: 16 MB flat RAM at 0 (the ELF is linked at address 0; PT_LOAD segments are copied
 * to their VMAs). Host port at 0xF00000 (see bench_port.h for the commands): file access
 * relative to --root, tick marks, debug output, exit. Misaligned word/long accesses (an
 * address error on a real 68000) stop the run with a report.
 *
 * Output: prof.bin = u32 count, then count x { u32 pc, u32 cycles } (big-endian), plus a
 * per-tick cycle log on stdout. Cycles are ideal 68000 timings: no DMA contention or wait
 * states; on a stock A500 with a 5-plane display expect real time to be somewhat higher.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m68k.h"

#define RAM_SIZE (16u << 20)
#define PORT_BASE 0xF00000u
#define PORT_SIZE 0x100u
#define RETURN_MAGIC 0xFFFF00u

static uint8_t *ram;
static uint32_t *cycles_at;     /* per word address (pc >> 1) */
static uint32_t last_pc;
static int last_cycles;
static uint64_t total_cycles, tick_start;
static int running = 1, quiet;
static const char *root = ".";
static uint32_t port_regs[PORT_SIZE / 4];
static FILE *files[16];
static unsigned tick_no;
static uint64_t sum_by_tag[16];
/* --callers ADDR[,ADDR...]: count return addresses when execution enters these functions */
#define MAX_WATCH 8
static uint32_t watch[MAX_WATCH];
static int nwatch;
typedef struct { uint32_t fn, ret, count; } CallerRec;
static CallerRec *callers;
static int ncallers, capcallers;
static void note_caller(uint32_t fn, uint32_t ret) {
	for(int i = 0; i < ncallers; ++i) if(callers[i].fn == fn && callers[i].ret == ret) { ++callers[i].count; return; }
	if(ncallers == capcallers) { capcallers = capcallers ? capcallers * 2 : 256; callers = realloc(callers, capcallers * sizeof *callers); }
	callers[ncallers].fn = fn; callers[ncallers].ret = ret; callers[ncallers].count = 1; ++ncallers;
}

static void fail(const char *what, uint32_t addr) {
	fprintf(stderr, "m68kprof: %s at 0x%08x (pc 0x%08x)\n", what, addr, m68k_get_reg(NULL, M68K_REG_PPC));
	running = 0;
	m68k_end_timeslice();
}

static uint32_t rd8(uint32_t a) { return a < RAM_SIZE ? ram[a] : 0; }

static void port_command(uint32_t cmd);

unsigned int m68k_read_memory_8(unsigned int a) {
	a &= 0xFFFFFF;
	if(a >= PORT_BASE && a < PORT_BASE + PORT_SIZE) return 0;
	if(a >= RAM_SIZE) { fail("read8 outside RAM", a); return 0; }
	return ram[a];
}
unsigned int m68k_read_memory_16(unsigned int a) {
	a &= 0xFFFFFF;
	if(a & 1) { fail("misaligned read16", a); return 0; }
	if(a >= PORT_BASE && a < PORT_BASE + PORT_SIZE) return 0;
	if(a >= 0xDF0000 && a < 0xE00000) return 0; /* custom chips: DMACONR etc. read as idle */
	if(a >= 0xBF0000 && a < 0xC00000) return 0; /* CIAs */
	if(a + 1 >= RAM_SIZE) { fail("read16 outside RAM", a); return 0; }
	return (ram[a] << 8) | ram[a + 1];
}
unsigned int m68k_read_memory_32(unsigned int a) {
	a &= 0xFFFFFF;
	if(a & 1) { fail("misaligned read32", a); return 0; }
	if(a >= PORT_BASE && a < PORT_BASE + PORT_SIZE) return port_regs[(a - PORT_BASE) / 4];
	if(a + 3 >= RAM_SIZE) { fail("read32 outside RAM", a); return 0; }
	return ((uint32_t)ram[a] << 24) | (ram[a + 1] << 16) | (ram[a + 2] << 8) | ram[a + 3];
}
void m68k_write_memory_8(unsigned int a, unsigned int v) {
	a &= 0xFFFFFF;
	if(a >= 0xDF0000 && a < 0xE00000) return;
	if(a >= 0xBF0000 && a < 0xC00000) return;
	if(a >= RAM_SIZE) { fail("write8 outside RAM", a); return; }
	ram[a] = (uint8_t)v;
}
void m68k_write_memory_16(unsigned int a, unsigned int v) {
	a &= 0xFFFFFF;
	if(a & 1) { fail("misaligned write16", a); return; }
	if(a >= 0xDF0000 && a < 0xE00000) return;
	if(a >= 0xBF0000 && a < 0xC00000) return;
	if(a + 1 >= RAM_SIZE) { fail("write16 outside RAM", a); return; }
	ram[a] = (uint8_t)(v >> 8); ram[a + 1] = (uint8_t)v;
}
void m68k_write_memory_32(unsigned int a, unsigned int v) {
	a &= 0xFFFFFF;
	if(a & 1) { fail("misaligned write32", a); return; }
	if(a >= PORT_BASE && a < PORT_BASE + PORT_SIZE) {
		uint32_t r = (a - PORT_BASE) / 4;
		port_regs[r] = v;
		if(r == 0) port_command(v);
		return;
	}
	if(a >= 0xDF0000 && a < 0xE00000) return;
	if(a + 3 >= RAM_SIZE) { fail("write32 outside RAM", a); return; }
	ram[a] = v >> 24; ram[a + 1] = v >> 16; ram[a + 2] = v >> 8; ram[a + 3] = v;
}
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }

/* Instruction hook: charge the cycles since the previous hook to the previous instruction. */
void your_instruction_hook_function(unsigned int pc) {
	int now = m68k_cycles_run();
	int spent = now - last_cycles;
	last_cycles = now;
	if(spent > 0) {
		total_cycles += (uint64_t)spent;
		if(last_pc < RAM_SIZE) cycles_at[last_pc >> 1] += (uint32_t)spent;
	}
	last_pc = pc & 0xFFFFFF;
	for(int i = 0; i < nwatch; ++i) if(last_pc == watch[i]) {
		uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
		note_caller(last_pc, m68k_read_memory_32(sp));
	}
	if(last_pc == RETURN_MAGIC) {
		running = 0;
		m68k_end_timeslice();
	}
}

static void guest_string(uint32_t p, char *out, size_t n) {
	size_t i = 0;
	while(i + 1 < n && rd8(p + i)) { out[i] = (char)rd8(p + i); ++i; }
	out[i] = 0;
}

/* Port registers (u32): 0 cmd, 1 arg0, 2 arg1, 3 arg2, 4 result */
static void port_command(uint32_t cmd) {
	uint32_t *r = port_regs;
	char path[512], full[1024];
	switch(cmd) {
	case 1: { /* open(path) -> handle or 0xFFFFFFFF, size in arg2 */
		guest_string(r[1], path, sizeof path);
		snprintf(full, sizeof full, "%s/%s", root, path);
		r[4] = 0xFFFFFFFF;
		for(int h = 0; h < 16; ++h) if(!files[h]) {
			files[h] = fopen(full, "rb");
			if(files[h]) { fseek(files[h], 0, SEEK_END); r[3] = (uint32_t)ftell(files[h]); fseek(files[h], 0, SEEK_SET); r[4] = (uint32_t)h; }
			break;
		}
		break;
	}
	case 2: { /* read(handle, dst, len) -> bytes */
		uint32_t h = r[1], dst = r[2], len = r[3];
		r[4] = 0;
		if(h < 16 && files[h] && dst + len <= RAM_SIZE) r[4] = (uint32_t)fread(ram + dst, 1, len, files[h]);
		break;
	}
	case 3: /* close(handle) */
		if(r[1] < 16 && files[r[1]]) { fclose(files[r[1]]); files[r[1]] = 0; }
		break;
	case 4: { /* tick mark(tag): print cycles since the previous mark with tag 0 */
		uint64_t now = total_cycles;
		uint32_t tag = r[1];
		if(tag < 16) sum_by_tag[tag] += now - tick_start;
		if(!quiet) printf("tick %u tag %u cycles %llu\n", tick_no, tag, (unsigned long long)(now - tick_start));
		tick_start = now;
		if(tag == 0) ++tick_no;
		break;
	}
	case 5: /* exit(code) */
		running = 0;
		m68k_end_timeslice();
		break;
	case 6: /* puts(ptr) */
		guest_string(r[1], path, sizeof path);
		fprintf(stderr, "guest: %s\n", path);
		break;
	case 7: /* reset profile counters */
		memset(cycles_at, 0, (RAM_SIZE / 2) * sizeof(uint32_t));
		ncallers = 0;
		for(int i = 0; i < 16; ++i) sum_by_tag[i] = 0;
		break;
	}
}

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

/* Load PT_LOAD segments; return the address of symbol `entry`. */
static uint32_t load_elf(const char *path, const char *entry) {
	FILE *f = fopen(path, "rb");
	if(!f) { perror(path); exit(1); }
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *d = malloc((size_t)n);
	if(fread(d, 1, (size_t)n, f) != (size_t)n) { perror("read"); exit(1); }
	fclose(f);
	if(memcmp(d, "\x7f" "ELF", 4) || d[4] != 1 || d[5] != 2) { fprintf(stderr, "not a 32-bit big-endian ELF\n"); exit(1); }
	uint32_t phoff = be32(d + 28), shoff = be32(d + 32);
	uint16_t phentsize = be16(d + 42), phnum = be16(d + 44), shentsize = be16(d + 46), shnum = be16(d + 48);
	for(int i = 0; i < phnum; ++i) {
		const uint8_t *ph = d + phoff + i * phentsize;
		if(be32(ph) != 1) continue;
		uint32_t off = be32(ph + 4), vaddr = be32(ph + 8), filesz = be32(ph + 16), memsz = be32(ph + 20);
		if(vaddr + memsz > RAM_SIZE) { fprintf(stderr, "segment too big\n"); exit(1); }
		memcpy(ram + vaddr, d + off, filesz);
		memset(ram + vaddr + filesz, 0, memsz - filesz);
	}
	uint32_t found = 0xFFFFFFFF;
	for(int i = 0; i < shnum; ++i) {
		const uint8_t *sh = d + shoff + i * shentsize;
		if(be32(sh + 4) != 2) continue; /* SHT_SYMTAB */
		const uint8_t *sym = d + be32(sh + 16);
		uint32_t size = be32(sh + 20), entsize = be32(sh + 36);
		const uint8_t *strsh = d + shoff + be32(sh + 24) * shentsize;
		const char *strtab = (const char *)d + be32(strsh + 16);
		for(uint32_t k = 0; k < size / entsize; ++k) {
			const uint8_t *s = sym + k * entsize;
			if(!strcmp(strtab + be32(s), entry)) found = be32(s + 4);
		}
	}
	free(d);
	if(found == 0xFFFFFFFF) { fprintf(stderr, "symbol %s not found\n", entry); exit(1); }
	return found;
}

int main(int argc, char **argv) {
	const char *elf = 0, *out = "prof.bin";
	for(int i = 1; i < argc; ++i) {
		if(!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
		else if(!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
		else if(!strcmp(argv[i], "--quiet")) quiet = 1;
		else if(!strcmp(argv[i], "--callers") && i + 1 < argc) {
			for(char *t = strtok(argv[++i], ","); t && nwatch < MAX_WATCH; t = strtok(0, ","))
				watch[nwatch++] = (uint32_t)strtoul(t, 0, 16);
		}
		else elf = argv[i];
	}
	if(!elf) { fprintf(stderr, "usage: m68kprof bench.elf [--root DIR] [--out prof.bin] [--quiet]\n"); return 1; }
	ram = calloc(1, RAM_SIZE);
	cycles_at = calloc(RAM_SIZE / 2, sizeof(uint32_t));
	uint32_t entry = load_elf(elf, "_start");

	m68k_init();
	m68k_set_cpu_type(M68K_CPU_TYPE_68000);
	m68k_pulse_reset();
	m68k_set_reg(M68K_REG_SR, 0x2700);
	/* _start returns to RETURN_MAGIC when main() returns; the hook stops there. */
	m68k_write_memory_32(RAM_SIZE - 16, RETURN_MAGIC);
	m68k_set_reg(M68K_REG_SP, RAM_SIZE - 16);
	m68k_set_reg(M68K_REG_PC, entry);
	last_pc = entry;
	while(running) {
		last_cycles = 0;
		m68k_execute(1000000);
		int now = m68k_cycles_run();
		(void)now;
	}

	FILE *o = fopen(out, "wb");
	uint32_t count = 0;
	for(uint32_t i = 0; i < RAM_SIZE / 2; ++i) if(cycles_at[i]) ++count;
	uint8_t b[8];
	b[0] = count >> 24; b[1] = count >> 16; b[2] = count >> 8; b[3] = count;
	fwrite(b, 1, 4, o);
	for(uint32_t i = 0; i < RAM_SIZE / 2; ++i) if(cycles_at[i]) {
		uint32_t pc = i << 1, c = cycles_at[i];
		b[0] = pc >> 24; b[1] = pc >> 16; b[2] = pc >> 8; b[3] = pc;
		b[4] = c >> 24; b[5] = c >> 16; b[6] = c >> 8; b[7] = c;
		fwrite(b, 1, 8, o);
	}
	fclose(o);
	if(nwatch) {
		char cpath[1024];
		snprintf(cpath, sizeof cpath, "%s.callers", out);
		FILE *c = fopen(cpath, "w");
		for(int i = 0; i < ncallers; ++i) fprintf(c, "%06x %06x %u\n", callers[i].fn, callers[i].ret, callers[i].count);
		fclose(c);
	}
	fprintf(stderr, "m68kprof: %llu cycles total, %u ticks; tag sums:", (unsigned long long)total_cycles, tick_no);
	for(int i = 0; i < 4; ++i) fprintf(stderr, " %d=%llu", i, (unsigned long long)sum_by_tag[i]);
	fprintf(stderr, "\n");
	return 0;
}
