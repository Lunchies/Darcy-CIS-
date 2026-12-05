#include "ps2.h"
#include "io.h"
#include "kbd.h"
#include "mouse.h"

#define PS2_DATA 0x60
#define PS2_CMD  0x64

static int wait_write(void)
{
    for (int i = 0; i < 100000; i++) if (!(inb(PS2_CMD) & 0x02)) return 1;
    return 0;
}

static int wait_read(void)
{
    for (int i = 0; i < 100000; i++) if (inb(PS2_CMD) & 0x01) return 1;
    return 0;
}

static void flush(void)
{
    for (int i = 0; i < 32 && (inb(PS2_CMD) & 0x01); i++) inb(PS2_DATA);
}

/* send one command byte to the mouse, wait for ACK (0xFA) */
static int mouse_cmd(u8 c)
{
    if (!wait_write()) return 0;
    outb(PS2_CMD, 0xD4);                 /* next byte goes to the mouse */
    if (!wait_write()) return 0;
    outb(PS2_DATA, c);
    if (!wait_read()) return 0;
    return inb(PS2_DATA) == 0xFA;
}

void ps2_init(void)
{
    flush();
    if (wait_write()) outb(PS2_CMD, 0xA8);   /* enable the mouse port */
    if (wait_write()) outb(PS2_CMD, 0x20);       /* read controller config byte */
    if (wait_read()) {
        u8 cfg = inb(PS2_DATA);
        cfg |= 0x03;                             /* enable keyboard + mouse IRQs */
        cfg &= (u8)~0x30;                        /* make sure both port clocks are on */
        if (wait_write()) outb(PS2_CMD, 0x60);
        if (wait_write()) outb(PS2_DATA, cfg);
    }
    int ok = mouse_cmd(0xF6)                 /* set defaults */
          && mouse_cmd(0xF4);                /* enable data reporting */
    mouse_set_present(ok);
    flush();
}

void ps2_service(void)
{
    for (int i = 0; i < 32; i++) {
        u8 st = inb(PS2_CMD);
        if (!(st & 0x01)) break;
        u8 b = inb(PS2_DATA);
        if (st & 0x20) mouse_feed(b);
        else           kbd_feed(b);
    }
}
