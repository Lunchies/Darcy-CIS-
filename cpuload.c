#include "cpuload.h"

static u32 (*clk)(void);
static u32 hz = 1;
static u32 t_start, win_start, win_idle, idle_from;
static int in_idle, last_pct = -1;
static u32 total_idle, total_wins_elapsed;       /* the idle and elapsed units of the windows that are finished */

static u32 span(u32 from, u32 to) { u32 d = to - from; return d > 0x80000000u ? 0 : d; }   /* a clock that went back a little (a tick still waiting): nothing */
static void scale_down(u32 *a, u32 *b) { while (*a > 40000000u) { *a >>= 1; *b >>= 1; } }

static void roll(u32 now)                         /* closes the window when two seconds are over */
{
    u32 win = 2u * hz;
    u32 el = span(win_start, now);
    if (el < win) return;
    u32 idle = win_idle;
    if (in_idle) { idle += span(idle_from, now); idle_from = now; }   /* asleep right now: the part up to now */
    if (idle > el) idle = el;
    total_idle += idle; total_wins_elapsed += el;
    u32 e2 = el, i2 = idle;
    scale_down(&e2, &i2);
    last_pct = (int)(((e2 - i2) * 100u + e2 / 2) / (e2 ? e2 : 1));
    if (last_pct > 100) last_pct = 100;
    win_start = now; win_idle = 0;
}

void cpuload_init(u32 (*clock)(void), u32 units_per_second)
{
    clk = clock; hz = units_per_second ? units_per_second : 1;
    t_start = win_start = clk(); win_idle = 0; in_idle = 0; last_pct = -1; total_idle = total_wins_elapsed = 0;
}

void cpuload_idle_enter(void) { if (!clk) return; roll(clk()); idle_from = clk(); in_idle = 1; }

void cpuload_idle_leave(void)
{
    if (!clk || !in_idle) return;
    u32 now = clk();
    u32 d = span(idle_from, now);
    win_idle += d > hz ? 0 : d;                                     /* an idle stretch is never longer than a second (the timer wakes us 100 times a second) */
    in_idle = 0;
    roll(now);
}

int cpuload_percent(void) { if (!clk) return -1; roll(clk()); return last_pct; }

int cpuload_average(void)
{
    if (!clk) return -1;
    u32 now = clk();
    roll(now);
    u32 el = total_wins_elapsed + span(win_start, now), idle = total_idle + win_idle + (in_idle ? span(idle_from, now) : 0);
    if (el == 0) return -1;
    if (idle > el) idle = el;
    scale_down(&el, &idle);
    return (int)(((el - idle) * 100u + el / 2) / el);
}

u32 cpuload_uptime_seconds(void) { if (!clk) return 0; return span(t_start, clk()) / hz; }
