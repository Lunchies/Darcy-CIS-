#ifndef DCYC_IDT_H
#define DCYC_IDT_H
#include "types.h"

/* Register frame built by isr_common (see isr.S). */
struct regs {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, esp, ebx, edx, ecx, eax;   /* pushad */
    u32 int_no, err_code;
    u32 eip, cs, eflags;                          /* pushed by the CPU */
};

struct idt_entry {
    u16 off_lo, sel;
    u8  zero, flags;
    u16 off_hi;
} __attribute__((packed));

typedef void (*irq_fn)(void);

void idt_make_gate(struct idt_entry *e, u32 handler, u16 sel, u8 flags);
void idt_init(void);                       /* build and load the IDT */
void irq_install(int irq, irq_fn fn);      /* IRQ 0-15 */
#endif
