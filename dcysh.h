#ifndef DCYC_DCYSH_H
#define DCYC_DCYSH_H
#include "kbd.h"
/* dcysh - Darcy Shell: the terminal tile.
 *   file view system        every file and folder, with sizes
 *   file view <name>        information and contents of a file (or folder)
 *   program open <name>     open a program in a tile
 *   program close <name>    close it
 *   where am i              the folder the shell is in (like pwd)
 *   folder open <name> | back | home | list     move between folders; "file view <name>" looks in this folder first
 *   about darcy!            version, build, kernel, CPU, screen, memory, disk
 *   file delete <name>      delete a file or an empty folder; a system file first asks "why?" and needs a "yes"
 *   shutdown <seconds>      power off after that time (0 or now: at once; "shutdown cancel" stops a scheduled one)
 *   reboot <seconds>        the same for a restart
 *   tretrck                 processor load, memory used and free, and who holds the memory
 *   program list, help, clear */
void dcysh_init(void);                              /* banner */
void dcysh_draw(int x, int y, int w, int h);        /* draw into the tile's client rectangle */
int  dcysh_key(const struct key_event *e);          /* a key for the focused terminal; 1 = redraw */
void dcysh_run(const char *line);                   /* run one command line (output goes to the terminal) */

/* What the shell needs from the rest of the system (M35); kmain gives it once. Without it shutdown / reboot say "not available here". */
struct dcysh_host {
    void (*power)(int reboot);                      /* power off (0) or restart (1) now; does not return when it works */
    u32  (*now_ms)(void);                           /* a millisecond clock (for the countdown) */
    void (*fs_changed)(void);                       /* files were deleted: other tiles (Files) should read the disk again */
};
void dcysh_set_host(const struct dcysh_host *h);
int  dcysh_tick(void);                              /* call every pass of the main loop: counts down a scheduled shutdown / reboot. 1 = something was written (redraw) */
#endif
