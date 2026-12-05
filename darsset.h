#ifndef DCYC_DARSSET_H
#define DCYC_DARSSET_H
#include "kbd.h"
/* Darsset: the system settings program ("Darsset" in the right-click list). Wallpaper: a click on a name (or Up/Down and Enter)
 * applies it at once and remembers the choice; the list comes from wallpaper.c. Below the list: "Scaling:" (click or Tab) and
 * "Screen:" (click or S): the size the NEXT start uses (kernel/bootcfg.c); the bottom line then offers a restart (click it, or R). */
void darsset_set_restart(void (*restart)(void));          /* what "restart now" does (saves the disk, reboots) */
void darsset_set_clock(int (*get)(void), void (*next)(void));   /* the Clock row: the face now in use, and "switch to the next face" (kmain.c remembers it) */
void darsset_set_theme(int (*get)(void), void (*toggle)(void)); /* the Theme row: 1 = dark now, and "switch" (kmain.c programs the palette and remembers it) */
void darsset_init(void);                                     /* cursor on the wallpaper in use */
void darsset_draw(int x, int y, int w, int h);               /* draw into the tile's client rectangle */
int  darsset_click(int rx, int ry);                          /* click relative to that rectangle; 1 = redraw needed */
int  darsset_key(const struct key_event *e);                 /* 1 = redraw needed */
#endif
