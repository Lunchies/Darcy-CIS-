#ifndef DCYC_CPULOAD_H
#define DCYC_CPULOAD_H
#include "types.h"
/* How busy the processor is (M35, shown by tretrck in dcysh). The main loop sleeps (hlt) whenever there is nothing to do, so the load is the part of the
 * time that it was NOT asleep: cpuload_idle_enter() just before hlt, cpuload_idle_leave() right after. The clock is a free-running counter that the
 * caller supplies (the PIT: timer_clock(), 1193182 units per second), so the code needs no hardware and can be tested with a made-up clock.
 * The load is figured over windows of two seconds. The time an interrupt handler takes right after the wake-up counts as sleeping (the handler runs
 * inside hlt's wake-up); the result is a good estimate, not an exact figure. */
void cpuload_init(u32 (*clock)(void), u32 units_per_second);   /* starts measuring now */
void cpuload_idle_enter(void);
void cpuload_idle_leave(void);
int  cpuload_percent(void);        /* busy % over the last whole window (0..100); -1 while the first window is still running */
int  cpuload_average(void);        /* busy % since cpuload_init; -1 if no time has passed */
u32  cpuload_uptime_seconds(void); /* seconds since cpuload_init */
#endif
