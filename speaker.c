#include "speaker.h"
#include "timer.h"                         /* TIMER_HZ */

#ifdef HOST_TEST                           /* host tests supply a model of ports 0x42/0x43/0x61 */
extern void spk_outb(u16 port, u8 v);
extern u8   spk_inb(u16 port);
#define OUTB(p, v) spk_outb((p), (v))
#define INB(p)     spk_inb(p)
#define IRQ_SAVE()      0u
#define IRQ_RESTORE(f)  ((void)(f))
#else
#include "io.h"
#define OUTB(p, v) outb((p), (v))
#define INB(p)     inb(p)
static inline u32 irq_save(void)
{
    u32 f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}
static inline void irq_restore(u32 f)
{
    __asm__ volatile("push %0; popf" : : "r"(f) : "memory", "cc");
}
#define IRQ_SAVE()      irq_save()
#define IRQ_RESTORE(f)  irq_restore(f)
#endif

#define MAXN 16
static struct note q[MAXN];
static volatile int qn, qi, remaining, active, muted;
static const struct sound_backend *backend;         /* a sound card, if there is one (M32) */

void speaker_set_backend(const struct sound_backend *b) { backend = b; }

static void hw_on(unsigned hz)
{
    if (hz < 20) hz = 20;                              /* the divisor must fit in 16 bits */
    if (hz > 20000) hz = 20000;
    u32 div = (1193182u + hz / 2) / hz;
    OUTB(0x43, 0xB6);                                  /* channel 2, lobyte/hibyte, square wave */
    OUTB(0x42, (u8)(div & 0xFF));
    OUTB(0x42, (u8)(div >> 8));
    OUTB(0x61, (u8)(INB(0x61) | 0x03));                /* gate + speaker on */
}

static void hw_off(void)
{
    OUTB(0x61, (u8)(INB(0x61) & 0xFC));
}

static int ticks_for(u16 ms)
{
    int t = (int)(((u32)ms * TIMER_HZ + 999) / 1000);
    return t < 1 ? 1 : t;
}

static void start_note(int i)
{
    if (q[i].hz == 0) hw_off(); else hw_on(q[i].hz);
    remaining = ticks_for(q[i].ms);
}

void speaker_init(void)
{
    active = 0; muted = 0;
    hw_off();
}

void speaker_play(const struct note *seq, int n)
{
    if (muted || n <= 0) return;
    if (n > MAXN) n = MAXN;
    if (backend && backend->play(seq, n)) {             /* the sound card has it: the PC speaker stays quiet */
        u32 g = IRQ_SAVE(); active = 0; hw_off(); IRQ_RESTORE(g);
        return;
    }
    u32 f = IRQ_SAVE();
    for (int i = 0; i < n; i++) q[i] = seq[i];
    qn = n; qi = 0; active = 1;
    start_note(0);
    IRQ_RESTORE(f);
}

void speaker_beep(u16 hz, u16 ms)
{
    struct note n = { hz, ms };
    speaker_play(&n, 1);
}

void speaker_stop(void)
{
    u32 f = IRQ_SAVE();
    active = 0;
    hw_off();
    IRQ_RESTORE(f);
    if (backend) backend->stop();
}

int  speaker_busy(void)  { return active || (backend && backend->busy()); }
int  speaker_muted(void) { return muted; }

void speaker_set_muted(int m)
{
    muted = m ? 1 : 0;
    if (muted) speaker_stop();
}

void speaker_tick(void)
{
    if (!active) return;
    if (--remaining > 0) return;
    qi++;
    if (qi >= qn) { active = 0; hw_off(); }
    else start_note(qi);
}

/* ---------- the sounds ---------- */

void sound_play(int id)
{
    static const struct note startup[]  = { {523, 70}, {659, 70}, {784, 70}, {1047, 140} };
    static const struct note warning[]  = { {660, 80}, {0, 40}, {660, 80}, {440, 160} };
    static const struct note locked[]   = { {130, 110} };                  /* low buzz: "that place is locked" */
    static const struct note shutdown[] = { {784, 100}, {659, 100}, {523, 160} };
    static const struct note unmute[]   = { {880, 60} };
    switch (id) {
    case SND_STARTUP:  speaker_play(startup,  4); break;
    case SND_WARNING:  speaker_play(warning,  4); break;
    case SND_LOCKED:   speaker_play(locked,   1); break;
    case SND_SHUTDOWN: speaker_play(shutdown, 3); break;
    case SND_UNMUTE:   speaker_play(unmute,   1); break;
    }
}
