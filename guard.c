#include "guard.h"
#include "panic.h"

extern u8 __bss_end[];
#define CANARY 0xDA2C0DE5u
static volatile u32 *word(int i) { return (volatile u32 *)(((unsigned long)__bss_end + 15ul) & ~15ul) + i; }

void guard_init(void) { for (int i = 0; i < GUARD_BYTES / 4; i++) *word(i) = CANARY ^ (u32)i; }
int guard_ok(void) { for (int i = 0; i < GUARD_BYTES / 4; i++) if (*word(i) != (CANARY ^ (u32)i)) return 0; return 1; }
void guard_check(void) { if (!guard_ok()) panic_message("Kernel stack overflow"); }
unsigned long guard_stack_free(unsigned long esp) { unsigned long lim = (unsigned long)word(0) + GUARD_BYTES; return esp > lim ? esp - lim : 0; }
