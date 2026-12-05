#ifndef DCYC_GUARD_H
#define DCYC_GUARD_H
#include "types.h"
/* Stack guard. The kernel stack starts at 0x9F000 (boot/stage2.S) and grows down towards the end of the kernel's bss. 16 bytes of canary sit
 * right under the lowest address the stack may use; a stack that grows into them (a runaway recursion, a huge local array) would otherwise
 * overwrite kernel variables silently. guard_check() runs in the main loops and in the exception handler: a damaged canary stops the
 * system with a clear message instead. */
#define GUARD_BYTES 16
void guard_init(void);                     /* after the bss is cleared */
int  guard_ok(void);                       /* 1 = the canary is intact */
void guard_check(void);                    /* stops the system (panic screen) if it is not */
unsigned long guard_stack_free(unsigned long esp);            /* bytes between esp and the canary (0 if already below it) */
#endif
