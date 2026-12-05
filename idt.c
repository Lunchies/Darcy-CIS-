#include "idt.h"
#include "io.h"
#include "pic.h"
#include "panic.h"

extern u32 isr_stub_table[48];

static struct idt_entry idt[256];
static irq_fn handlers[16];

void idt_make_gate(struct idt_entry *e, u32 handler, u16 sel, u8 flags)
{
    e->off_lo = (u16)(handler & 0xFFFF);
    e->sel    = sel;
    e->zero   = 0;
    e->flags  = flags;                 /* 0x8E = present, ring 0, 32-bit interrupt gate */
    e->off_hi = (u16)(handler >> 16);
}

#ifndef HOST_TEST
void idt_init(void)
{
    for (int i = 0; i < 48; i++)
        idt_make_gate(&idt[i], isr_stub_table[i], 0x08, 0x8E);

    struct { u16 limit; u32 base; } __attribute__((packed)) d =
        { (u16)(sizeof idt - 1), (u32)idt };
    __asm__ volatile("lidt %0" : : "m"(d));
}
#endif

void irq_install(int irq, irq_fn fn)
{
    if (irq >= 0 && irq < 16) handlers[irq] = fn;
}

/* Called from isr_common with a pointer to the saved registers. */
void isr_handler(struct regs *r)
{
    if (r->int_no < 32) {              /* CPU exception: show the panic screen and stop */
        panic_exception(r);
        return;
    }

    int irq = (int)r->int_no - 32;

    if (irq == 7) {                    /* spurious IRQ7: no EOI */
        outb(0x20, 0x0B);
        if (!(inb(0x20) & 0x80)) return;
    } else if (irq == 15) {            /* spurious IRQ15: EOI to master only */
        outb(0xA0, 0x0B);
        if (!(inb(0xA0) & 0x80)) { outb(0x20, 0x20); return; }
    }

    if (handlers[irq]) handlers[irq]();
    pic_eoi(irq);
}
