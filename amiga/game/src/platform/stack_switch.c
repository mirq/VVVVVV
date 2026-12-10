/* int vvvCallOnStack(void *top, int (*fn)(void)): call fn with the stack pointer at top, then
 * return on the original stack (KS 1.3 has no StackSwap). Top-level asm, so this file is built
 * without LTO (see CMakeLists.txt). */
__asm__(
	"	.text\n"
	"	.even\n"
	"	.globl vvvCallOnStack\n"
	"vvvCallOnStack:\n"
	"	move.l 4(%sp),%a0\n"      /* new stack top */
	"	move.l 8(%sp),%a1\n"      /* function */
	"	move.l %sp,%d1\n"
	"	move.l %a0,%sp\n"
	"	move.l %d1,-(%sp)\n"      /* old stack pointer on the new stack */
	"	movem.l %d2-%d7/%a2-%a6,-(%sp)\n"
	"	jsr (%a1)\n"
	"	movem.l (%sp)+,%d2-%d7/%a2-%a6\n"
	"	move.l (%sp)+,%sp\n"
	"	rts\n");
