#ifndef DCYC_BOOTLOG_H
#define DCYC_BOOTLOG_H
#include "types.h"
/* The boot screen: lines of what the kernel is really doing run up the left side, the ASCII logo draws itself on the right.
 * Lines are kept from the very start (bootlog_line); bootlog_begin shows them (one after another, so they can be read) once the
 * timer runs and /DARCY.CFG has been read; after that every new line appears at once. bootlog_finish waits until the screen has been
 * up for about 1.5 seconds (a key skips) and leaves the screen black for the desktop.
 * "bootlog=off" in /DARCY.CFG (Darsset: Boot log) shows nothing and waits for nothing. */
enum { BL_OK, BL_INFO, BL_WARN, BL_FAIL };

void bootlog_line(int status, const char *text);                         /* text is copied, cut to 60 characters */
void bootlog_printf(int status, const char *fmt, ...);                   /* %d (an int), %s (a string) and %% */
void bootlog_begin(int enabled);                                         /* after the timer runs; shows what was kept so far */
void bootlog_finish(void);                                               /* "desktop ready" has been logged: wait for the minimum time */
int  bootlog_enabled(void);                                              /* the setting (also valid when no screen was shown) */
void bootlog_set_enabled(int on);                                        /* Darsset: remembers it in /DARCY.CFG */
int  bootlog_load_setting(void);                                         /* reads "bootlog=" from /DARCY.CFG (default on); returns it */

int  bootlog_count(void);                                                /* how many lines are kept */
const char *bootlog_text(int i);                                         /* line i (0 = the first), or "" */
int  bootlog_status(int i);                                              /* BL_* of line i */

/* for the tests and previews: draw the screen as it is now (no waiting) */
void bootlog_draw(void);
void bootlog_reset(void);
#endif
