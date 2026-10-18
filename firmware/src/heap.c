/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
/* malloc-Grenze: _sbrk aus libnosys prueft nichts, der Heap wuchs still in
 * den Stack. Dieses _sbrk ersetzt es und laesst HEAP_STACK_GAP Bytes Abstand
 * zum aktuellen Stackzeiger, malloc liefert dann NULL. */
#include <errno.h>
#include <stdint.h>

#define HEAP_STACK_GAP 1024

extern char end[];
static char *brk = end;

void *_sbrk(intptr_t incr)
{
	char *sp, *prev = brk;
	asm volatile("mv %0, sp" : "=r"(sp));
	if (incr > 0 && brk + incr > sp - HEAP_STACK_GAP) {
		errno = ENOMEM;
		return (void *)-1;
	}
	brk += incr;
	return prev;
}
