#include "sb16.h"

#ifdef HOST_TEST                           /* host tests supply a model of the card and of the DMA controller */
extern void sb_outb(u16 port, u8 v);
extern u8   sb_inb(u16 port);
#define OUTB(p, v) sb_outb((p), (v))
#define INB(p)     sb_inb(p)
#define DELAY()    ((void)0)
extern s16 *sb_host_ptr(u32 phys);          /* the host test maps the DMA buffer's "physical" address to real memory */
#define DMA_PTR(phys) sb_host_ptr(phys)
#else
#include "io.h"
#define OUTB(p, v) outb((p), (v))
#define INB(p)     inb(p)
#define DELAY()    outb(0x80, 0)           /* about a microsecond */
#define DMA_PTR(phys) ((s16 *)(unsigned long)(phys))
#endif

static struct sb16_info card;
static int found, ready, busy, volume = SB16_VOLUME_DEF;
static u32 dma_buf;                        /* physical address of the DMA buffer */

/* ---------- the DSP and the mixer ---------- */

static int dsp_reset(u16 base)
{
    OUTB(base + 6, 1);
    for (int i = 0; i < 10; i++) DELAY();                       /* the reset line must stay high for at least 3 microseconds */
    OUTB(base + 6, 0);
    for (int i = 0; i < 3000; i++) {                            /* the card answers within 100 microseconds: data ready, then 0xAA */
        if (INB(base + 0xE) & 0x80) return INB(base + 0xA) == 0xAA;
        DELAY();
    }
    return 0;
}

static void dsp_write(u8 v)
{
    for (int i = 0; i < 100000; i++) { if (!(INB(card.base + 0xC) & 0x80)) break; DELAY(); }
    OUTB(card.base + 0xC, v);
}

static int dsp_read(void)
{
    for (int i = 0; i < 100000; i++) { if (INB(card.base + 0xE) & 0x80) return INB(card.base + 0xA); DELAY(); }
    return -1;
}

static void mixer_write(u8 reg, u8 v) { OUTB(card.base + 4, reg); OUTB(card.base + 5, v); }
static u8   mixer_read(u8 reg)        { OUTB(card.base + 4, reg); return INB(card.base + 5); }

void sb16_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    volume = percent;
    if (!found) return;
    u8 v = (u8)(((percent * 31 + 50) / 100) << 3);                /* 5 bits, in the top of the register */
    mixer_write(0x30, v); mixer_write(0x31, v);                   /* master left / right */
    mixer_write(0x32, v); mixer_write(0x33, v);                   /* voice (what the DSP plays) left / right */
}

int sb16_volume(void) { return volume; }

int sb16_probe(void)
{
    static const u16 ports[] = { 0x220, 0x240, 0x260, 0x280 };
    found = ready = busy = 0;
    for (int i = 0; i < 4; i++) {
        if (!dsp_reset(ports[i])) continue;
        card.base = ports[i];
        dsp_write(0xE1);                                          /* DSP version */
        int maj = dsp_read(), min = dsp_read();
        if (maj < 4 || min < 0) continue;                         /* older cards (SB 1.x, 2.0, Pro) have no 16-bit DMA: not a SB16 */
        card.major = (u8)maj; card.minor = (u8)min;
        u8 m = mixer_read(0x80);                                  /* the jumpers: IRQ */
        card.irq = (m & 2) ? 5 : (m & 4) ? 7 : (m & 8) ? 10 : (m & 1) ? 2 : 5;
        u8 d = mixer_read(0x81);                                  /* the jumpers: DMA (low bits: 8-bit channel, bits 5..7: the 16-bit one) */
        card.dma16 = (d & 0x20) ? 5 : (d & 0x40) ? 6 : (d & 0x80) ? 7 : 5;
        found = 1;
        mixer_write(0x00, 0);                                     /* mixer reset: the card's default levels */
        sb16_set_volume(volume);
        dsp_write(0xD1);                                          /* speaker on */
        return 1;
    }
    return 0;
}

int sb16_found(void) { return found; }
const struct sb16_info *sb16_info(void) { return &card; }

int sb16_set_buffer(u32 phys, u32 bytes)
{
    if (!found) return 0;
    if (phys & (SB16_BUF_BYTES - 1)) return 0;                    /* a 16-bit transfer must not cross a 128 KB line: start on one */
    if (bytes < SB16_BUF_BYTES) return 0;
    if ((u32)phys + SB16_BUF_BYTES > 0x1000000u) return 0;        /* ISA DMA reaches 16 MB */
    dma_buf = phys;
    ready = 1;
    return 1;
}

int sb16_ready(void) { return found && ready; }

/* ---------- notes -> samples ---------- */

/* sine of a phase 0..65535 (one turn) as -32767..32767: a parabola per half wave, corrected (error under 1 %) */
static int sine16(u32 phase)
{
    int neg = 0;
    int s = (int)(phase & 0xFFFF);
    if (s >= 32768) { neg = 1; s -= 32768; }
    int y = (int)(((long long)s * (32768 - s)) >> 13);            /* 0..32768 (the top of the parabola is 1.0) */
    y = (int)(((long long)y * (25395 + (((long long)7373 * y) >> 15))) >> 15);   /* y * (0.775 + 0.225 * y) */
    if (y > 32767) y = 32767;
    return neg ? -y : y;
}

u32 sb16_render(const struct note *seq, int n, s16 *out, u32 max)
{
    const int AMP = 11000;                                        /* of 32767: the mixer sets the loudness; this leaves room */
    u32 at = 0;
    for (int i = 0; i < n && at < max; i++) {
        u32 len = ((u32)seq[i].ms * SB16_RATE) / 1000u;
        if (len > max - at) len = max - at;
        u32 step = ((u32)seq[i].hz << 16) / SB16_RATE;            /* phase added per sample */
        u32 phase = 0;
        u32 fade = SB16_RATE / 250u;                              /* 4 ms in and out; shorter notes fade over their half */
        if (fade > len / 2) fade = len / 2;
        for (u32 k = 0; k < len; k++) {
            int v = 0;
            if (seq[i].hz) {
                int e = 4096;                                     /* envelope 0..4096 */
                if (k < fade) e = (int)(k * 4096u / fade);
                else if (len - k <= fade) e = (int)((len - k - 1) * 4096u / fade);   /* the last sample is exactly 0 */
                v = (int)(((long long)sine16(phase) * AMP >> 15) * e >> 12);
                phase += step;
            }
            out[at + k] = (s16)v;
        }
        at += len;
    }
    return at;
}

/* ---------- playing ---------- */

static void dma_start(u32 phys, u32 words)                       /* 16-bit channel, single cycle, memory -> card */
{
    static const u16 page_port[4] = { 0x8F, 0x8B, 0x89, 0x8A };   /* the page registers of channels 4..7 */
    int ch = card.dma16 - 4;                                       /* 1..3 inside the slave controller */
    u16 addr = (u16)(0xC0 + 4 * ch), count = (u16)(0xC2 + 4 * ch);
    u32 w = phys >> 1;                                             /* the address counts words */
    OUTB(0xD4, (u8)(4 | ch));                                      /* mask the channel */
    OUTB(0xD8, 0);                                                 /* clear the flip-flop */
    OUTB(0xD6, (u8)(0x48 | ch));                                   /* single mode, read (memory -> device) */
    OUTB(addr, (u8)(w & 0xFF));  OUTB(addr, (u8)((w >> 8) & 0xFF));
    OUTB(page_port[ch], (u8)((phys >> 16) & 0xFF));
    OUTB(count, (u8)((words - 1) & 0xFF)); OUTB(count, (u8)(((words - 1) >> 8) & 0xFF));
    OUTB(0xD4, (u8)ch);                                            /* unmask */
}

int sb16_play(const struct note *seq, int n)
{
    if (!sb16_ready() || n <= 0) return 0;
    sb16_stop();
    u32 samples = sb16_render(seq, n, DMA_PTR(dma_buf), SB16_BUF_BYTES / 2);
    if (samples < 2) return 0;
    dma_start(dma_buf, samples);
    dsp_write(0x41); dsp_write((u8)(SB16_RATE >> 8)); dsp_write((u8)(SB16_RATE & 0xFF));     /* output sample rate */
    dsp_write(0xB0);                                               /* 16-bit, D/A, single cycle */
    dsp_write(0x10);                                               /* signed, mono */
    dsp_write((u8)((samples - 1) & 0xFF)); dsp_write((u8)(((samples - 1) >> 8) & 0xFF));
    busy = 1;
    return 1;
}

void sb16_stop(void)
{
    if (!found || !busy) return;
    dsp_write(0xD5);                                               /* halt the 16-bit DMA transfer */
    OUTB(0xD4, (u8)(4 | (card.dma16 - 4)));                        /* mask the channel */
    busy = 0;
}

int sb16_busy(void) { return busy; }

void sb16_irq(void)
{
    if (!found) return;
    u8 st = mixer_read(0x82);                                      /* which interrupt: bit 0 8-bit, bit 1 16-bit */
    if (st & 2) (void)INB(card.base + 0xF);                        /* reading this port acknowledges the 16-bit one */
    if (st & 1) (void)INB(card.base + 0xE);
    if (st & 2) busy = 0;
}

static int  be_play(const struct note *s, int n) { return sb16_play(s, n); }
static void be_stop(void) { sb16_stop(); }
static int  be_busy(void) { return sb16_busy(); }
const struct sound_backend sb16_backend = { be_play, be_stop, be_busy };
